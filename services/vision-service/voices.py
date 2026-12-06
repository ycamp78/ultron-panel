"""Google Gemini voices: the only voice engine of the desk app. Key: GEMINI_API_KEY.

Gemini speaks the language of the text it is given (Italian, English and many more).

Every function returns a 16 kHz mono 16-bit WAV (what the rest of Altheon plays), or raises.
"""
import base64
import io
import json
import os
import urllib.error
import urllib.request
import wave

from doorstep import wav_from_pcm16

UA = {"User-Agent": "Altheon/6.7"}
GEMINI_TTS_MODELS = ("gemini-3.8-flash-tts", "gemini-3.8-flash-lite-tts", "gemini-2.5-flash-preview-tts")

# Gemini's ready-made voices, one per character (female for Faye, Maya, Cassie); changeable on the setup page
GEMINI_VOICE = {"altheon": "Charon", "bob": "Algenib", "buddy": "Puck",
                "faye": "Aoede", "maya": "Kore", "cassie": "Leda"}
# all 30 voices with their character, and whether they sound like a man or a woman
GEMINI_VOICES = [
    ("Charon", "informative", "m"), ("Puck", "upbeat", "m"), ("Fenrir", "excitable", "m"), ("Orus", "firm", "m"),
    ("Enceladus", "breathy", "m"), ("Iapetus", "clear", "m"), ("Umbriel", "easy-going", "m"), ("Algieba", "smooth", "m"),
    ("Algenib", "gravelly", "m"), ("Rasalgethi", "informative", "m"), ("Alnilam", "firm", "m"), ("Schedar", "even", "m"),
    ("Achird", "friendly", "m"), ("Zubenelgenubi", "casual", "m"), ("Sadachbia", "lively", "m"), ("Sadaltager", "knowledgeable", "m"),
    ("Kore", "firm", "f"), ("Aoede", "breezy", "f"), ("Leda", "youthful", "f"), ("Zephyr", "bright", "f"),
    ("Callirrhoe", "easy-going", "f"), ("Autonoe", "bright", "f"), ("Despina", "smooth", "f"), ("Erinome", "clear", "f"),
    ("Laomedeia", "upbeat", "f"), ("Achernar", "soft", "f"), ("Gacrux", "mature", "f"), ("Pulcherrima", "forward", "f"),
    ("Vindemiatrix", "gentle", "f"), ("Sulafat", "warm", "f")]


def _req(url, data=None, headers=None, timeout=60):
    r = urllib.request.Request(url, data=data, headers={**UA, **(headers or {})},
                               method="POST" if data is not None else "GET")
    with urllib.request.urlopen(r, timeout=timeout) as resp:
        return resp.read()


def to_16k_wav(audio):
    """Any 16-bit WAV (any rate, mono or stereo) -> 16 kHz mono WAV."""
    with wave.open(io.BytesIO(audio), "rb") as w:
        ch, rate, width = w.getnchannels(), w.getframerate(), w.getsampwidth()
        frames = w.readframes(w.getnframes())
    if width != 2:
        raise ValueError(f"unexpected sample width {width}")
    import array
    s = array.array("h", frames)
    if ch > 1:
        s = array.array("h", (sum(s[i:i + ch]) // ch for i in range(0, len(s), ch)))
    if rate != 16000 and len(s):
        n = int(len(s) * 16000 / rate)
        step = rate / 16000.0
        out = array.array("h", [0]) * n
        for i in range(n):
            x = i * step
            j = int(x)
            f = x - j
            a = s[j]
            b = s[j + 1] if j + 1 < len(s) else a
            out[i] = int(a + (b - a) * f)
        s = out
    return wav_from_pcm16(s.tobytes(), 16000)


def reason(engine, e):
    """A short sentence for the screen."""
    if isinstance(e, urllib.error.HTTPError):
        try:
            body = (e.read() or b"")[:300].decode("utf-8", "replace").lower()
        except Exception:
            body = ""
        if e.code in (401, 403) and ("credit" in body or "balance" in body or "quota" in body):
            return f"{engine} has no credit left (top up)"
        if e.code == 402 or "balance" in body or "credit" in body:
            return f"{engine} has no credit left (top up)"
        if e.code in (401, 403):
            return f"{engine} refuses the key (wrong, expired or deleted): paste a new key on the setup page"
        if e.code == 429:
            return f"{engine} is busy or the free limit is reached: try again in a minute"
        if e.code == 404:
            return f"{engine}: voice not found (check the voice ID)"
        return f"{engine} error {e.code}"
    return f"{engine}: {e}"


# ── Gemini ────────────────────────────────────────────────────────────────
def _find_audio(obj):
    """The base64 audio anywhere in a Gemini answer."""
    if isinstance(obj, dict):
        for k in ("data",):
            v = obj.get(k)
            if isinstance(v, str) and len(v) > 200 and ("audio" in str(obj.get("mime_type") or obj.get("mimeType") or obj.get("type") or "audio")):
                return v, str(obj.get("mime_type") or obj.get("mimeType") or "")
        for v in obj.values():
            r = _find_audio(v)
            if r:
                return r
    elif isinstance(obj, list):
        for v in obj:
            r = _find_audio(v)
            if r:
                return r
    return None


def _gemini_pcm_to_wav(raw, mime):
    if raw[:4] == b"RIFF":
        return to_16k_wav(raw)
    rate = 24000
    if "rate=" in mime:
        try:
            rate = int(mime.split("rate=")[1].split(";")[0])
        except ValueError:
            pass
    return to_16k_wav(wav_from_pcm16(raw, rate))


def gemini_tts(text, voice="Kore"):
    key = os.environ.get("GEMINI_API_KEY")
    if not key:
        raise RuntimeError("no Gemini key")
    h = {"x-goog-api-key": key, "Content-Type": "application/json"}
    last = None
    for model in GEMINI_TTS_MODELS:
        try:
            if model.startswith("gemini-2.5"):
                body = {"contents": [{"parts": [{"text": text}]}],
                        "generationConfig": {"responseModalities": ["AUDIO"],
                                             "speechConfig": {"voiceConfig": {"prebuiltVoiceConfig": {"voiceName": voice}}}}}
                url = f"https://generativelanguage.googleapis.com/v1beta/models/{model}:generateContent"
            else:
                body = {"model": model,
                        "input": [{"type": "user_input", "content": [{"type": "text", "text": text}]}],
                        "response_format": {"type": "audio"},
                        "generation_config": {"speech_config": [{"voice": voice}]}}
                url = "https://generativelanguage.googleapis.com/v1beta/interactions"
            r = json.loads(_req(url, json.dumps(body).encode(), h))
            found = _find_audio(r)
            if not found:
                raise RuntimeError("Gemini gave no audio")
            return _gemini_pcm_to_wav(base64.b64decode(found[0]), found[1])
        except urllib.error.HTTPError as e:
            last = e
            if e.code in (400, 404):          # that model isn't available here: try the next one
                continue
            raise
    raise last or RuntimeError("Gemini voice unavailable")


# ── Own voices on this computer (no third party) ─────────────────────────
LOCAL_URL = "http://127.0.0.1:" + os.environ.get("ALTHEON_VOICE_PORT", "8098")


def local_ok():
    """Is the own-voice engine installed and running on this computer?"""
    try:
        return json.loads(_req(LOCAL_URL + "/health", timeout=2)).get("ok") is True
    except Exception:
        return False


def local_tts(text, lang, voice):
    """Speak with a recording of the owner's voice, made on this computer."""
    try:
        wav = _req(LOCAL_URL + "/speak", json.dumps({"text": text, "lang": lang or "en", "voice": voice}).encode(),
                   {"Content-Type": "application/json"}, timeout=180)
    except urllib.error.HTTPError as e:
        try:
            msg = json.loads(e.read() or b"{}").get("error") or f"error {e.code}"
        except Exception:
            msg = f"error {e.code}"
        raise RuntimeError(msg)
    except urllib.error.URLError:
        raise RuntimeError("the own-voice engine isn't running: install it with the 'voice' update line, then restart Altheon")
    return to_16k_wav(wav)
