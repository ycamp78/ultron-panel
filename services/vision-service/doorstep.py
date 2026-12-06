"""
Doorstep voice for the Altheon vision service: speak through a camera's speaker
and listen through its microphone.

  * say(camera, text, lang)      -> speech made with your own TTS key, played on
                                    the camera through go2rtc two-way audio
  * converse(camera, text, ...)  -> say, then record a few seconds from the
                                    camera's microphone and transcribe them

The panel decides WHAT to say (warning to an intruder, greeting to a visitor);
this module only turns text into sound on the camera and sound back into text.

Needs on the same machine: ffmpeg, and go2rtc (https://github.com/AlexxIT/go2rtc)
with your camera added as a stream that supports two-way audio (most ONVIF /
Tapo / Reolink / Hikvision / Dahua / Amcrest doorbells and cameras with a
speaker do).

Keys come from the environment (never from the panel): OPENAI_API_KEY and/or
ELEVENLABS_API_KEY.
"""

import io
import json
import os
import re
import secrets
import struct
import subprocess
import tempfile
import threading
import time
import urllib.parse
import urllib.error
import urllib.request
import wave

CLIP_TTL_S = 300


def wav_from_pcm16(pcm, rate=16000):
    """Wrap raw 16-bit mono PCM in a WAV header."""
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(pcm)
    return buf.getvalue()


def wav_seconds(data):
    """Length of a WAV file in seconds (0.0 if it can't be read)."""
    try:
        with wave.open(io.BytesIO(data), "rb") as w:
            return w.getnframes() / float(w.getframerate() or 1)
    except Exception:
        return 0.0


def multipart(fields, files):
    """Build a multipart/form-data body. files = {name: (filename, bytes, mime)}."""
    boundary = "----altheon" + secrets.token_hex(12)
    out = io.BytesIO()
    for k, v in fields.items():
        out.write(f"--{boundary}\r\nContent-Disposition: form-data; name=\"{k}\"\r\n\r\n{v}\r\n".encode())
    for k, (fn, data, mime) in files.items():
        out.write(f"--{boundary}\r\nContent-Disposition: form-data; name=\"{k}\"; filename=\"{fn}\"\r\n"
                  f"Content-Type: {mime}\r\n\r\n".encode())
        out.write(data)
        out.write(b"\r\n")
    out.write(f"--{boundary}--\r\n".encode())
    return out.getvalue(), f"multipart/form-data; boundary={boundary}"


class ClipStore:
    """Short-lived speech clips, served to go2rtc under unguessable names."""

    def __init__(self, ttl=CLIP_TTL_S):
        self.ttl = ttl
        self._clips = {}
        self._lock = threading.Lock()

    def put(self, data):
        name = secrets.token_hex(16)
        with self._lock:
            self._expire()
            self._clips[name] = (time.time(), data)
        return name

    def get(self, name):
        with self._lock:
            self._expire()
            item = self._clips.get(name)
        return item[1] if item else None

    def _expire(self):
        now = time.time()
        for k in [k for k, (t, _) in self._clips.items() if now - t > self.ttl]:
            del self._clips[k]


def _http(url, data=None, headers=None, timeout=30):
    req = urllib.request.Request(url, data=data, headers={"User-Agent": "Altheon/6.6", **(headers or {})}, method="POST" if data is not None else "GET")
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.read()


class Doorstep:
    def __init__(self, cfg, cameras):
        d = cfg.get("doorstep", {}) or {}
        self.go2rtc = (d.get("go2rtc_url") or "http://127.0.0.1:1984").rstrip("/")
        self.public = (d.get("public_url") or f"http://127.0.0.1:{cfg.get('port', 8099)}").rstrip("/")
        self.tts = d.get("tts", "auto")                 # auto | elevenlabs | openai
        self.el_voice = d.get("elevenlabs_voice", "JItBv0c3SHGKxlTNEGSy")   # the "altheon" voice
        self.oa_voice = d.get("openai_voice", "onyx")
        self.listen_max = int(d.get("listen_max_s", 12))
        self.cameras = {c["id"]: c for c in cameras}
        self.clips = ClipStore()
        self.speech_error, self.heard_lang = "", None
        self.busy = {}                                   # camera -> time a talk started
        self._lock = threading.Lock()

    # ── text -> speech (16 kHz mono WAV) ────────────────────────────────────
    def speech(self, text, lang="en", voice=None, strict=False, fish=None, gemini=None):
        """Text to speech. lang "auto": the engine works out the language from the text itself.
        strict: a character's own voice only (Fish Audio clone, or the exact ElevenLabs voice): never a stand-in.
        fish: the character's Fish Audio voice ID; gemini: the character's Gemini voice name."""
        import voices
        el_key, oa_key = os.environ.get("ELEVENLABS_API_KEY"), os.environ.get("OPENAI_API_KEY")
        fish_ok = bool(fish and os.environ.get("FISH_API_KEY"))
        gem_ok = bool(gemini and os.environ.get("GEMINI_API_KEY"))
        if strict:
            order = (["fish"] if fish_ok else []) + ["el"]
        else:
            order = {"elevenlabs": ["el"], "openai": ["oa"]}.get(self.tts, ["el", "fish", "gem", "oa"])
            if voice and fish_ok and voice == fish:
                order = ["fish"] + [o for o in order if o != "fish"]
        self.speech_error = ""
        errors = []
        for which in order:
            try:
                if which == "fish" and fish_ok:
                    return voices.fish_tts(text, fish, lang)
                if which == "gem" and gem_ok:
                    return voices.gemini_tts(text, gemini)
                if which == "el" and el_key:
                    vid = voice if voice and re.match(r"^[A-Za-z0-9]{10,40}$", voice) else self.el_voice
                    tries = [vid] if strict else [vid, self.el_voice, "JBFqnCBsd6RMkjVDRZzb"]
                    for v in dict.fromkeys(tries):   # chosen voice, then fallbacks
                        b = {"text": text, "model_id": "eleven_multilingual_v2",
                             "voice_settings": {"stability": 0.5, "similarity_boost": 0.75}}
                        if lang and lang != "auto":
                            b["language_code"] = lang[:2]
                        try:
                            pcm = _http(f"https://api.elevenlabs.io/v1/text-to-speech/{v}?output_format=pcm_16000",
                                        json.dumps(b).encode(), {"xi-api-key": el_key, "Content-Type": "application/json"})
                            if v != vid:
                                self.speech_error = f"voice {vid} isn't in this ElevenLabs account: used another voice"
                            return wav_from_pcm16(pcm)
                        except urllib.error.HTTPError as e:
                            body = (e.read() or b"")[:300].decode("utf-8", "replace")
                            if e.code in (400, 404) and "voice" in body.lower():
                                if strict:
                                    errors.append(f"his own voice {vid} isn't in this ElevenLabs account")
                                print(f"[doorstep] voice {v} not usable: {body[:120]}")
                                continue
                            errors.append(el_reason(e.code, body))
                            raise
                if which == "oa" and oa_key:
                    body = json.dumps({"model": "gpt-4o-mini-tts", "voice": self.oa_voice, "input": text,
                                       "response_format": "pcm"}).encode()
                    pcm = _http("https://api.openai.com/v1/audio/speech", body,
                                {"Authorization": f"Bearer {oa_key}", "Content-Type": "application/json"})
                    return wav_from_pcm16(resample_24k_to_16k(pcm))
            except Exception as e:  # try the next engine
                print(f"[doorstep] {which} speech failed: {e}")
                if which == "fish":
                    errors.append(voices.reason("Fish Audio", e))
                elif which == "gem":
                    errors.append(voices.reason("Gemini", e))
                elif which == "el" and not errors:
                    errors.append(f"ElevenLabs: {e}")
        if not errors:
            errors.append("no voice key (add Fish Audio, Gemini or ElevenLabs on the setup page)" if not strict
                          else "no Fish Audio voice and no ElevenLabs key")
        self.speech_error = "; ".join(dict.fromkeys(errors))
        return None

    # ── play on the camera ─────────────────────────────────────────────────
    def stream_name(self, camera):
        c = self.cameras.get(camera) or {}
        return c.get("go2rtc_stream") or camera

    def play(self, camera, wav):
        name = self.clips.put(wav)
        src = f"ffmpeg:{self.public}/clip/{name}.wav#audio=pcma#input=file"
        q = urllib.parse.urlencode({"dst": self.stream_name(camera), "src": src})
        _http(f"{self.go2rtc}/api/streams?{q}", b"", {}, timeout=10)
        return wav_seconds(wav)

    def say(self, camera, text, lang="en"):
        if camera not in self.cameras:
            return {"error": "unknown camera"}
        text = (text or "").strip()[:600]
        if not text:
            return {"error": "empty text"}
        wav = self.speech(text, lang)
        if not wav:
            return {"error": "no speech engine (set ELEVENLABS_API_KEY or OPENAI_API_KEY)"}
        try:
            secs = self.play(camera, wav)
        except Exception as e:
            return {"error": f"camera speaker not reachable via go2rtc: {e}"}
        return {"ok": True, "seconds": round(secs, 1)}

    # ── listen on the camera ───────────────────────────────────────────────
    def record(self, camera, seconds):
        c = self.cameras.get(camera) or {}
        url = c.get("audio_url") or f"rtsp://{urllib.parse.urlparse(self.go2rtc).hostname}:8554/{self.stream_name(camera)}"
        with tempfile.NamedTemporaryFile(suffix=".wav") as f:
            cmd = ["ffmpeg", "-loglevel", "error", "-y", "-rtsp_transport", "tcp", "-i", url,
                   "-t", str(seconds), "-vn", "-ac", "1", "-ar", "16000", f.name]
            subprocess.run(cmd, timeout=seconds + 15, check=True)
            return open(f.name, "rb").read()

    def transcribe(self, wav, lang="en", mime="audio/wav"):
        """Speech to text: Groq Whisper (free), then OpenAI, then ElevenLabs; the next one if one fails.
        lang "auto": the language is detected, and kept in self.heard_lang ("en", "it", ...)."""
        ext = {"audio/webm": "webm", "audio/mp4": "m4a", "audio/ogg": "ogg", "audio/mpeg": "mp3"}.get(mime, "wav")
        f = {"file": (f"audio.{ext}", wav, mime)}
        auto = not lang or lang == "auto"
        self.heard_lang = None if auto else lang[:2]
        tries = []
        if os.environ.get("GROQ_API_KEY"):
            fields = {"model": "whisper-large-v3-turbo", "response_format": "verbose_json"}
            if not auto: fields["language"] = lang[:2]
            tries.append(("groq", "https://api.groq.com/openai/v1/audio/transcriptions", fields,
                          {"Authorization": f"Bearer {os.environ['GROQ_API_KEY']}"}))
        if os.environ.get("OPENAI_API_KEY"):
            fields = {"model": "gpt-4o-mini-transcribe"}
            if not auto: fields["language"] = lang[:2]
            tries.append(("openai", "https://api.openai.com/v1/audio/transcriptions", fields,
                          {"Authorization": f"Bearer {os.environ['OPENAI_API_KEY']}"}))
        if os.environ.get("ELEVENLABS_API_KEY"):
            fields = {"model_id": "scribe_v1"}
            if not auto: fields["language_code"] = lang[:2]
            tries.append(("elevenlabs", "https://api.elevenlabs.io/v1/speech-to-text", fields,
                          {"xi-api-key": os.environ["ELEVENLABS_API_KEY"]}))
        for who, url, fields, auth in tries:
            try:
                body, ctype = multipart(fields, f)
                r = json.loads(_http(url, body, {**auth, "Content-Type": ctype}, timeout=60))
                if auto:
                    self.heard_lang = lang_code(r.get("language") or r.get("language_code") or "")
                return (r.get("text") or "").strip()
            except Exception as e:
                print(f"[doorstep] transcription with {who} failed: {e}")
        return ""

    def converse(self, camera, text, lang="en", listen_s=8):
        """Say text, wait for it to finish, then listen and return what was said."""
        listen_s = max(2, min(int(listen_s or 8), self.listen_max))
        r = self.say(camera, text, lang)
        if "error" in r:
            return r
        time.sleep(r["seconds"] + 0.4)
        try:
            heard = self.transcribe(self.record(camera, listen_s), lang)
        except Exception as e:
            return {"ok": True, "heard": "", "note": f"camera microphone not reachable: {e}"}
        return {"ok": True, "heard": heard[:500]}


LANG_CODES = {"english": "en", "eng": "en", "italian": "it", "ita": "it", "french": "fr", "fra": "fr", "fre": "fr",
              "spanish": "es", "spa": "es", "german": "de", "deu": "de", "ger": "de", "portuguese": "pt", "por": "pt",
              "greek": "el", "ell": "el", "gre": "el", "arabic": "ar", "ara": "ar", "chinese": "zh", "zho": "zh", "cmn": "zh",
              "japanese": "ja", "jpn": "ja", "russian": "ru", "rus": "ru", "korean": "ko", "kor": "ko"}


def lang_code(x):
    """'english' / 'eng' / 'en' -> 'en' (None if unknown)."""
    x = (x or "").strip().lower()
    if len(x) == 2:
        return x
    return LANG_CODES.get(x)


def el_reason(code, body):
    b = body.lower()
    # ElevenLabs also answers 401 when the credits are finished: check that first
    if "quota" in b or "credits" in b:
        return "ElevenLabs has no characters left this month (top up, or wait for the monthly renewal)"
    if "paid_plan_required" in b or "library voice" in b:
        return "this voice comes from the ElevenLabs Voice Library: it needs a paid plan and 'Add to my voices'"
    if code == 401 or "invalid_api_key" in b:
        return "ElevenLabs refuses the key (expired or deleted): paste a new key on the setup page (gear icon)"
    if code == 402:
        return "ElevenLabs needs a paid plan for this"
    if "unusual_activity" in b or "free tier" in b:
        return "ElevenLabs blocked the free plan for this connection (it needs a paid plan)"
    if "permission" in b or "missing_permissions" in b:
        return "this ElevenLabs key isn't allowed to speak (give it the Text to Speech permission)"
    return f"ElevenLabs error {code}: {body[:100]}"


def resample_24k_to_16k(pcm):
    """OpenAI 'pcm' is 24 kHz 16-bit mono; take 2 of every 3 samples (linear)."""
    n = len(pcm) // 2
    s = struct.unpack(f"<{n}h", pcm[:n * 2])
    out = []
    for i in range(0, n - 2, 3):
        out.append(s[i])
        out.append((s[i + 1] + s[i + 2]) // 2)
    return struct.pack(f"<{len(out)}h", *out)


class VisitorWatch:
    """Debounce 'stranger' events: one per camera per hold-off period."""

    def __init__(self, hold_s=90):
        self.hold_s = hold_s
        self.last = {}

    def should_fire(self, camera, now=None):
        now = time.time() if now is None else now
        if now - self.last.get(camera, -1e9) < self.hold_s:
            return False
        self.last[camera] = now
        return True
