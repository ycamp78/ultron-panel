"""
Simli: real-time talking faces (the whole face moves with the voice, like a video call).

The characters' own portraits become Simli avatars (built once, about 4 hours each on
Simli's side). Each time a character speaks, the page streams its ElevenLabs voice to
Simli and shows the live face that comes back. The API key stays on this computer:
the page only ever gets a short-lived session token.

Docs: https://docs.simli.com
"""

import json
import os
import threading
import time
import urllib.error
import urllib.request
import uuid
from pathlib import Path

API = "https://api.simli.ai"
UA = "Altheon/6.6"


def key():
    return os.environ.get("SIMLI_API_KEY", "")


def _req(method, path, body=None, headers=None, timeout=60):
    h = {"x-simli-api-key": key(), "User-Agent": UA, **(headers or {})}
    req = urllib.request.Request(API + path, data=body, headers=h, method=method)
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.status, dict(r.headers), r.read()


def _multipart(field, filename, data, mime):
    b = "----altheon" + uuid.uuid4().hex
    body = (f"--{b}\r\nContent-Disposition: form-data; name=\"{field}\"; filename=\"{filename}\"\r\n"
            f"Content-Type: {mime}\r\n\r\n").encode() + data + f"\r\n--{b}--\r\n".encode()
    return body, f"multipart/form-data; boundary={b}"


def session_token(face_id, max_len=600, max_idle=60):
    """A short-lived token for one live session with this face (the key never leaves this computer)."""
    cfg = {"faceId": face_id, "maxSessionLength": max_len, "maxIdleTime": max_idle, "handleSilence": True,
           "camera": {"zoom": 1.6}}   # head-and-shoulders: fits the round face on screen
    st, _, raw = _req("POST", "/compose/token", json.dumps(cfg).encode(), {"Content-Type": "application/json"}, timeout=20)
    return json.loads(raw).get("session_token")


def explain(e):
    code = getattr(e, "code", None)
    body = ""
    try:
        body = (e.read() or b"").decode("utf-8", "replace")[:200]
    except Exception:
        pass
    if code == 401:
        return "Simli refuses the key (wrong or deleted)."
    if code == 403:
        return "Simli: this plan has no avatar builds left (or the face belongs to another account)."
    if code == 429:
        return "Simli: too many sessions at once, or the free minutes are finished for this month."
    if code:
        return f"Simli error {code}: {body}"
    return f"Simli can't be reached: {e}"


class FaceBuilder:
    """Turns each character's portrait into a Simli avatar, one after another (Simli spaces builds ~10 min apart)."""

    def __init__(self, media_dir, settings_path, who):
        self.media, self.settings_path, self.who = Path(media_dir), Path(settings_path), who
        self.lock = threading.Lock()
        self.thread = None
        self.message = ""

    def _load(self):
        try:
            return json.loads(self.settings_path.read_text(encoding="utf-8"))
        except Exception:
            return {}

    def _save(self, upd):
        with self.lock:
            d = self._load()
            d.update(upd)
            self.settings_path.write_text(json.dumps(d), encoding="utf-8")

    def status(self):
        d = self._load()
        return {w: {"face": d.get(f"simli_face_{w}", ""), "state": d.get(f"simli_state_{w}", "")} for w in self.who}

    def ready_faces(self):
        return {w: s["face"] for w, s in self.status().items() if s["face"] and s["state"] in ("completed", "manual")}

    def start(self):
        if self.thread and self.thread.is_alive():
            return False
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()
        return True

    def _run(self):
        for w in self.who:
            s = self.status()[w]
            if s["state"] in ("completed", "manual"):
                continue
            if not s["face"] or s["state"] == "failed":
                face = self._build(w)
                if not face:
                    return
            self._save({f"simli_state_{w}": "building"})
        self._watch()

    def _build(self, w):
        for attempt in range(8):
            try:
                img = (self.media / f"{w}.jpg").read_bytes()
                body, ct = _multipart("image", f"{w}.jpg", img, "image/jpeg")
                st, hdr, framed = _req("POST", "/faces/trinity/preprocess", body, {"Content-Type": ct}, timeout=120)
                ratio = next((v for k, v in hdr.items() if k.lower() == "target-ratio"), "")
                body, ct = _multipart("image", f"{w}.png", framed, "image/png")
                st, _, raw = _req("POST", f"/faces/trinity?face_name=altheon_{w}", body,
                                  {"Content-Type": ct, "target-ratio": ratio}, timeout=120)
                face = json.loads(raw).get("face_id", "")
                if face:
                    self._save({f"simli_face_{w}": face, f"simli_state_{w}": "building"})
                    self.message = f"{w.title()}: avatar being built"
                    print(f"[simli] {w}: build started ({face})")
                    return face
            except urllib.error.HTTPError as e:
                why = explain(e)
                if e.code == 429 or "dispatch" in why.lower():
                    self.message = "Simli asks to wait between builds: next one in 10 minutes"
                    time.sleep(600)
                    continue
                self.message = why
                self._save({f"simli_state_{w}": "failed"})
                print(f"[simli] {w}: {why}")
                return ""
            except Exception as e:
                self.message = explain(e)
                time.sleep(60)
        return ""

    def _watch(self):
        """Check every 10 minutes until every build is done (about 4 hours on Simli's side)."""
        while True:
            pending = [w for w, s in self.status().items() if s["state"] == "building" and s["face"]]
            if not pending:
                self.message = "All avatars are ready."
                return
            for w in pending:
                try:
                    _, _, raw = _req("GET", f"/faces/trinity/generation_status?face_id={self.status()[w]['face']}", timeout=30)
                    st = (json.loads(raw).get("status") or "").lower()
                    if st in ("completed", "failed"):
                        self._save({f"simli_state_{w}": st})
                        print(f"[simli] {w}: {st}")
                except Exception as e:
                    print(f"[simli] status {w}: {e}")
            time.sleep(600)
