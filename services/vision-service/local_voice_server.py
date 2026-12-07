"""Altheon's own voices, made on this computer: no internet service, no third party.

Runs Kyutai Pocket TTS (MIT, CPU only) in its own Python environment and answers on 127.0.0.1 only:
    POST /speak   {"text": "...", "lang": "it", "voice": "altheon"}  ->  16 kHz mono WAV
    GET  /health  ->  {"ok": true, "languages": [...]}
Each voice is a recording in the voices folder (<name>.wav, 10-30 seconds of clean speech).
Started by the Altheon launcher; installed with:  update.sh ... | bash -s voice
"""
import io
import json
import os
import re
import sys
import threading
import wave
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PORT = int(os.environ.get("ALTHEON_VOICE_PORT", "8098"))
VOICES = os.environ.get("ALTHEON_VOICES") or os.path.join(os.path.expanduser("~"), ".config", "Altheon", "voices")
BIG = os.environ.get("ALTHEON_VOICE_BIG") == "1"          # the 24-layer models: better, slower
LANGS = {"it": "italian", "en": "english", "fr": "french", "de": "german",
         "pt": "portuguese", "es": "spanish", "nl": "dutch"}

_lock = threading.Lock()
_models = {}        # language -> model (at most two kept)
_states = {}        # (language, voice, mtime) -> voice state


SETTINGS = os.path.join(os.path.dirname(VOICES), "altheon_settings.json")
GATE_HELP = ("voice copying isn't unlocked yet: on huggingface.co open kyutai/pocket-tts and accept the terms, "
             "create a Read token (Settings → Access Tokens), paste it in the setup page (Hugging Face token) and Save")


def hf_token():
    """The Hugging Face token pasted on the setup page (needed once, to download the voice-copying model)."""
    try:
        t = (json.load(open(SETTINGS, encoding="utf-8")).get("HF_TOKEN") or "").strip()
    except Exception:
        t = ""
    if t:
        os.environ["HF_TOKEN"] = t
    return t


def diagnose():
    """Why Hugging Face won't give the voice-copying files, in one sentence the owner can act on."""
    import urllib.request, urllib.error
    t = hf_token()
    if not t:
        return GATE_HELP
    def get(url):
        r = urllib.request.Request(url, headers={"Authorization": f"Bearer {t}", "User-Agent": "Altheon"})
        with urllib.request.urlopen(r, timeout=20) as resp:
            return json.loads(resp.read() or b"{}")
    try:
        who = get("https://huggingface.co/api/whoami-v2")
    except urllib.error.HTTPError:
        return "Hugging Face refuses the token (wrong or deleted): create a new Read token and paste it on the setup page"
    except Exception as e:
        return f"can't reach Hugging Face to unlock voice copying ({e}): check the internet and try again"
    user = who.get("name", "your account")
    role = ((who.get("auth") or {}).get("accessToken") or {}).get("role", "")
    try:
        get("https://huggingface.co/api/models/kyutai/pocket-tts/tree/main")
    except urllib.error.HTTPError as e:
        if role == "fineGrained":
            return (f"the token of {user} is 'fine-grained' without access to gated models: make a new token of type 'Read' "
                    "and paste it on the setup page")
        return (f"{user} hasn't accepted the terms yet: open huggingface.co/kyutai/pocket-tts logged in as {user}, "
                "accept the conditions, then press Try again")
    except Exception:
        pass
    return ("Hugging Face access looks fine, but the voice-copying files didn't download: wait a minute and press Try again "
            "(if it keeps failing, restart Altheon)")


def model_for(lang):
    name = LANGS.get((lang or "en")[:2], "english")
    if BIG and name != "english":
        name += "_24l"
    if name not in _models:
        from pocket_tts import TTSModel
        if len(_models) >= 2:
            _models.pop(next(iter(_models)))
            for k in [k for k in _states if k[0] not in _models]:
                _states.pop(k, None)
        hf_token()
        _models[name] = TTSModel.load_model(language=name)
    return name, _models[name]


def voice_path(voice, lang=None):
    """<voice>_<lang>.wav when that language was recorded (e.g. altheon_it), else <voice>.wav (the default)."""
    if not re.match(r"^[a-z0-9_-]{1,32}$", voice or ""):
        raise ValueError("bad voice name")
    lg = (lang or "")[:2]
    for name in ([f"{voice}_{lg}"] if lg and "_" not in voice else []) + [voice]:
        p = os.path.join(VOICES, name + ".wav")
        if os.path.isfile(p):
            return p
    raise FileNotFoundError(f"no recording for {voice}: record it on the setup page")


def speak(text, lang, voice):
    import numpy as np
    with _lock:
        name, m = model_for(lang)
        p = voice_path(voice, lang)
        key = (name, p, os.path.getmtime(p))
        if key not in _states:
            for k in [k for k in _states if k[:2] == key[:2]]:
                _states.pop(k, None)
            try:
                _states[key] = m.get_state_for_audio_prompt(p, truncate=True)
            except Exception as e:
                if "voice cloning" not in str(e).lower() and "weights" not in str(e).lower():
                    raise
                # the model was loaded without its voice-copying part: load it again with the token, once
                _models.pop(name, None)
                if hf_token():
                    try:
                        name, m = model_for(lang)
                        _states[key] = m.get_state_for_audio_prompt(p, truncate=True)
                    except Exception as e2:
                        _models.pop(name, None)
                        print(f"[voice] still locked: {e2}", file=sys.stderr)
                        raise RuntimeError(diagnose())
                else:
                    raise RuntimeError(GATE_HELP)
        audio = m.generate_audio(_states[key], text)
        rate = m.sample_rate
    a = audio.detach().cpu().numpy().astype("float32").reshape(-1)
    if rate != 16000 and len(a):
        n = int(len(a) * 16000 / rate)
        a = np.interp(np.linspace(0, len(a) - 1, n), np.arange(len(a)), a)
    pcm = (np.clip(a, -1, 1) * 32767).astype("<i2").tobytes()
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(16000); w.writeframes(pcm)
    return buf.getvalue()


class H(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def _send(self, code, body, ctype="application/json"):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path == "/health":
            return self._send(200, json.dumps({"ok": True, "languages": sorted(LANGS)}).encode())
        self._send(404, b"{}")

    def do_POST(self):
        if self.path != "/speak" or self.client_address[0] not in ("127.0.0.1", "::1"):
            return self._send(404, b"{}")
        try:
            q = json.loads(self.rfile.read(min(int(self.headers.get("Content-Length", 0)), 20000)) or b"{}")
            text = (q.get("text") or "").strip()[:2000]
            if not text:
                raise ValueError("no text")
            self._send(200, speak(text, q.get("lang") or "en", q.get("voice") or ""), "audio/wav")
        except FileNotFoundError as e:
            self._send(404, json.dumps({"error": str(e)}).encode())
        except Exception as e:
            print(f"[voice] {e}", file=sys.stderr)
            self._send(500, json.dumps({"error": str(e)[:300]}).encode())


if __name__ == "__main__":
    os.makedirs(VOICES, exist_ok=True)
    if "--warmup" in sys.argv:                     # download the models once, at install time
        for lg in ("it", "en"):
            print("loading", model_for(lg)[0])
        sys.exit(0)
    print(f"[voice] own voices on 127.0.0.1:{PORT}, recordings in {VOICES}")
    ThreadingHTTPServer(("127.0.0.1", PORT), H).serve_forever()
