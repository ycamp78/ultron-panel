#!/usr/bin/env python3
"""
Altheon vision service.

Runs OFF the ESP32 (on a mini-PC, NAS, or Raspberry Pi) because robust face
recognition and fall detection are too heavy for the board. It:
  * reads your own RTSP/ONVIF cameras,
  * recognizes enrolled household members (and flags unknown faces in secured
    zones as possible intruders),
  * runs a simple fall heuristic in "care" zones,
  * exposes /events for the firmware to poll, and /enroll to learn a new face.

Event types match altheon_event_type_t on the firmware:
  0 FALL, 1 MEDICAL, 2 INTRUDER, 3 DISTRESS, 4 ASSISTANCE.
Plus a special {"type": "presence", "person_id": ...} so Altheon can adapt to
who is present.

This is an assistive aid, not a medical/security product. The fall heuristic in
particular is a placeholder — swap in a real pose model for production.
"""

import os
import time
import json
import secrets
import pickle
import threading
import queue
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import yaml  # pip install pyyaml

from doorstep import Doorstep, VisitorWatch
import hub
import stage

# Heavy deps imported lazily so the module imports even where they're absent.
try:
    import cv2
    import numpy as np
    import face_recognition  # pip install face_recognition (dlib)
    _HAVE_CV = True
except Exception:  # pragma: no cover
    _HAVE_CV = False

EVT_FALL, EVT_MEDICAL, EVT_INTRUDER, EVT_DISTRESS, EVT_ASSISTANCE = 0, 1, 2, 3, 4

CONFIG_PATH = os.environ.get("ALTHEON_VISION_CONFIG", "config.yaml")
GALLERY_PATH = os.environ.get("ALTHEON_GALLERY", "gallery.pkl")
TOKEN = os.environ.get("ALTHEON_VISION_TOKEN", "change-me")


class Gallery:
    """Known-face embeddings: {person_id: [encoding, ...]}."""

    def __init__(self, path):
        self.path = path
        self.lock = threading.Lock()
        self.data = {}
        if os.path.exists(path):
            with open(path, "rb") as f:
                self.data = pickle.load(f)

    def save(self):
        with self.lock, open(self.path, "wb") as f:
            pickle.dump(self.data, f)

    def add(self, person_id, encoding):
        with self.lock:
            self.data.setdefault(person_id, []).append(encoding)
        self.save()

    def identify(self, encoding, tolerance=0.5):
        """Return (person_id, distance) of the best match, or (None, None)."""
        best_id, best_d = None, None
        with self.lock:
            for pid, encs in self.data.items():
                for e in encs:
                    d = float(np.linalg.norm(e - encoding))
                    if best_d is None or d < best_d:
                        best_id, best_d = pid, d
        if best_d is not None and best_d <= tolerance:
            return best_id, best_d
        return None, best_d


class EventBus:
    """Thread-safe queue the HTTP /events endpoint drains."""

    def __init__(self, maxlen=256):
        self.q = queue.Queue(maxsize=maxlen)

    def push(self, evt):
        try:
            self.q.put_nowait(evt)
        except queue.Full:
            pass

    def drain(self):
        out = []
        while not self.q.empty():
            out.append(self.q.get_nowait())
        return out


def fall_heuristic(top, right, bottom, left, frame_h):
    """Very rough: a wide, low bounding box may be a person on the floor.
    Replace with a pose model (e.g. MoveNet/BlazePose) for real use."""
    w, h = right - left, bottom - top
    low_in_frame = bottom > 0.7 * frame_h
    return low_in_frame and w > 1.3 * h


_HOG = None
def people_count(frame):
    """How many bodies are visible (HOG people detector)."""
    global _HOG
    if _HOG is None:
        _HOG = cv2.HOGDescriptor(); _HOG.setSVMDetector(cv2.HOGDescriptor_getDefaultPeopleDetector())
    small = cv2.resize(frame, (640, int(640 * frame.shape[0] / frame.shape[1])))
    rects, _w = _HOG.detectMultiScale(small, winStride=(8, 8), padding=(8, 8), scale=1.05)
    return len(rects)


def people_in(frame):
    return people_count(frame) > 0


def snapshot_jpeg(frame, width=640, quality=80):
    """Latest camera picture as a JPEG, at most `width` pixels wide."""
    h, w = frame.shape[:2]
    if w > width:
        frame = cv2.resize(frame, (width, int(h * width / w)), interpolation=cv2.INTER_AREA)
    ok, jpg = cv2.imencode(".jpg", frame, [int(cv2.IMWRITE_JPEG_QUALITY), quality])
    return jpg.tobytes() if ok else None


def make_backdrop(frame, size=480):
    """Home backdrop for the panel: square, soft-focus, slightly dimmed JPEG.
    Heavily blurred on purpose: it gives the feel of the room, not its details."""
    h, w = frame.shape[:2]
    s = min(h, w); y0, x0 = (h - s) // 2, (w - s) // 2
    sq = cv2.resize(frame[y0:y0 + s, x0:x0 + s], (size, size), interpolation=cv2.INTER_AREA)
    sq = cv2.GaussianBlur(sq, (0, 0), sigmaX=size / 40)
    sq = cv2.convertScaleAbs(sq, alpha=0.85, beta=0)
    ok, jpg = cv2.imencode(".jpg", sq, [int(cv2.IMWRITE_JPEG_QUALITY), 82])
    return jpg.tobytes() if ok else None


class CameraWorker(threading.Thread):
    def __init__(self, cam, gallery, bus, cfg):
        super().__init__(daemon=True)
        self.cam = cam
        self.gallery = gallery
        self.bus = bus
        self.cfg = cfg
        self.last_capture = None  # latest frame, for enrollment
        self.last_empty = None    # latest frame with nobody in view, for the home backdrop
        self.last_empty_t = 0.0
        self.occ_count = -1       # people in view, for the heating (count only, no identity)
        self.occ_sent = 0.0
        self._lock = threading.Lock()
        self.stop_flag = False
        self.visitors = VisitorWatch(cfg.get("visitor_hold_s", 90))

    def run(self):
        if not _HAVE_CV:
            print(f"[{self.cam['id']}] OpenCV/face_recognition not installed; idle")
            return
        cap = cv2.VideoCapture(self.cam["url"])
        interval = self.cfg.get("process_interval_s", 0.5)
        while not self.stop_flag:
            ok, frame = cap.read()
            if not ok:
                time.sleep(1.0)
                cap = cv2.VideoCapture(self.cam["url"])  # reconnect
                continue
            with self._lock:
                self.last_capture = frame.copy()
            self._process(frame)
            time.sleep(interval)
        cap.release()

    def grab(self):
        with self._lock:
            return None if self.last_capture is None else self.last_capture.copy()

    def _process(self, frame):
        h = frame.shape[0]
        rgb = cv2.cvtColor(cv2.resize(frame, (0, 0), fx=0.5, fy=0.5), cv2.COLOR_BGR2RGB)
        locs = face_recognition.face_locations(rgb)
        encs = face_recognition.face_encodings(rgb, locs)

        saw_known = False
        for (top, right, bottom, left), enc in zip(locs, encs):
            pid, dist = self.gallery.identify(enc)
            if pid:
                saw_known = True
                conf = max(0.0, 1.0 - (dist or 0.0))
                self.bus.push({"type": "presence", "person_id": pid,
                               "camera_id": self.cam["id"], "confidence": round(conf, 2)})
            elif self.cam.get("entrance"):
                # Unknown face at the door: the panel greets them (or, when nobody
                # is home, treats it as an intruder). One event per hold-off period.
                if self.visitors.should_fire(self.cam["id"]):
                    self.bus.push({"type": "stranger", "camera_id": self.cam["id"],
                                   "zone": self.cam.get("zone", "")})
            elif self.cam.get("secured_zone"):
                self.bus.push({"type": EVT_INTRUDER, "confidence": 0.9,
                               "camera_id": self.cam["id"], "person_id": "",
                               "detail": "unrecognized face in secured zone"})
            if self.cam.get("care_zone") and fall_heuristic(top*2, right*2, bottom*2, left*2, h):
                self.bus.push({"type": EVT_FALL, "confidence": 0.8,
                               "camera_id": self.cam["id"], "person_id": pid or "",
                               "detail": "possible fall (heuristic)"})
        _ = saw_known
        bodies = people_count(frame)
        count = max(len(locs), bodies)
        now = time.time()
        if count != self.occ_count or now - self.occ_sent > 60:   # on change, plus a heartbeat
            self.bus.push({"type": "occupancy", "camera_id": self.cam["id"],
                           "zone": self.cam.get("zone", ""), "count": count})
            self.occ_count, self.occ_sent = count, now
        if not locs and not bodies:                       # nobody in view: keep it for the backdrop
            with self._lock:
                self.last_empty = frame.copy()
                self.last_empty_t = time.time()

    def backdrop(self):
        with self._lock:
            return None if self.last_empty is None else self.last_empty.copy()


class Handler(BaseHTTPRequestHandler):
    bus: EventBus = None
    gallery: Gallery = None
    workers: dict = {}
    backdrop_camera: str = ""
    doorstep: Doorstep = None
    bt: "hub.Bluetooth" = None
    cameras: list = []
    stage_bus: "stage.StageBus" = None
    stage_key: str = ""
    ear: "stage.BlinkEar" = None
    room_mic: str = "stage"            # stage (the screen's own mic) | blink | off
    desk = None                        # desk_agent.DeskAgent when running as the PC app (Altheon for Windows)
    desk_settings: str = ""
    phone_link: str = ""               # https link for phones (Tailscale), set by the Windows launcher
    simli = None                       # simli.FaceBuilder: live talking faces
    simli_last = 0.0

    def _stage_ok(self, q):
        k = q.get("k", [""])[0]
        return bool(Handler.stage_key) and secrets.compare_digest(k, Handler.stage_key)

    def stage_url(self):
        ds = Handler.doorstep
        base = ds.public if ds else ""
        return f"{base}/stage?k={Handler.stage_key}"

    def _transcribe_push(self, audio, lang, room="stage", mime="audio/wav"):
        ds = Handler.doorstep
        desk = Handler.desk
        text = ds.transcribe(audio, "auto" if desk is not None else lang, mime) if ds else ""   # the PC app hears any language
        if text:
            Handler.bus.push({"type": "utterance", "text": text[:500], "room": room})
            if desk is not None and (room != "student" or desk.lesson is not None):
                desk.on_heard(text, room, getattr(ds, "heard_lang", None))
        return text

    def _listen_after(self, seconds_before, lang, listen_s=8):
        """Altheon just spoke on the stage: hear the reply in that room."""
        def go():
            time.sleep(seconds_before + 0.3)
            if Handler.room_mic == "blink" and Handler.ear and Handler.ear.available():
                wav = Handler.ear.record(listen_s)
                if wav:
                    self._transcribe_push(wav, lang, "blink")
            elif Handler.room_mic == "stage":
                Handler.stage_bus.push({"type": "listen", "seconds": listen_s, "lang": lang})
        threading.Thread(target=go, daemon=True).start()

    def _frame_jpeg(self, cam_id):
        w = Handler.workers.get(cam_id)
        f = w.grab() if w is not None else None
        return snapshot_jpeg(f) if f is not None and _HAVE_CV else None

    def _jpeg(self, data):
        self.send_response(200)
        self.send_header("Content-Type", "image/jpeg")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(data)

    def _auth(self):
        return self.headers.get("Authorization", "") == f"Bearer {TOKEN}"

    def _json(self, code, obj):
        body = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path.startswith("/clip/") and self.path.endswith(".wav"):
            # Speech for a camera speaker, fetched by go2rtc (which can't send the
            # token): random 32-hex names that expire after 5 minutes.
            name = self.path[len("/clip/"):-4]
            data = Handler.doorstep.clips.get(name) if Handler.doorstep and len(name) == 32 else None
            if data is None:
                return self._json(404, {"error": "not found"})
            self.send_response(200)
            self.send_header("Content-Type", "audio/wav")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
            return
        from urllib.parse import urlparse as _up0, parse_qs as _pq0
        if _up0(self.path).path == "/desk/setup":
            return self._desk_setup(False)
        if _up0(self.path).path.startswith("/stage"):
            return self._stage_get(_up0(self.path).path, _pq0(_up0(self.path).query))
        if not self._auth():
            return self._json(401, {"error": "unauthorized"})
        if self.path == "/events":
            return self._json(200, {"events": Handler.bus.drain()})
        if self.path == "/health":
            return self._json(200, {"ok": True, "cv": _HAVE_CV})
        from urllib.parse import urlparse as _up, parse_qs as _pq
        route, q = _up(self.path).path, _pq(_up(self.path).query)
        if route == "/cameras":
            # every camera: where it is, whether Altheon can speak through it, whether it is live
            return self._json(200, {"cameras": [
                {"id": c["id"], "zone": c.get("zone", ""), "entrance": bool(c.get("entrance")),
                 "secured": bool(c.get("secured_zone")), "speaker": bool(c.get("go2rtc_stream") or c.get("speaker")),
                 "live": Handler.workers.get(c["id"]) is not None and Handler.workers[c["id"]].grab() is not None}
                for c in Handler.cameras]})
        if route == "/camera/snapshot":
            jpg = self._frame_jpeg(q.get("camera", [""])[0])
            return self._jpeg(jpg) if jpg else self._json(404, {"error": "no picture from that camera"})
        if route == "/bt/devices":
            if Handler.bt is None:
                return self._json(503, {"error": "bluetooth not available"})
            return self._json(200, Handler.bt.devices(scan=q.get("scan", ["0"])[0] == "1"))
        if self.path == "/backdrop" or self.path.startswith("/backdrop?"):
            # GET /backdrop[?camera=id]: blurred picture of the home with nobody in it
            from urllib.parse import urlparse, parse_qs
            want = parse_qs(urlparse(self.path).query).get("camera", [Handler.backdrop_camera or ""])[0]
            ws = [Handler.workers[want]] if want in Handler.workers else list(Handler.workers.values())
            frames = [w.backdrop() for w in ws]
            frame = next((f for f in frames if f is not None), None)
            if frame is None or not _HAVE_CV:
                return self._json(404, {"error": "no people-free picture yet"})
            jpg = make_backdrop(frame)
            if not jpg:
                return self._json(500, {"error": "encode failed"})
            self.send_response(200)
            self.send_header("Content-Type", "image/jpeg")
            self.send_header("Content-Length", str(len(jpg)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(jpg)
            return
        self._json(404, {"error": "not found"})

    def _desk_simli_build(self):
        relayed = any(self.headers.get(h) for h in ("X-Forwarded-For", "Tailscale-User-Login", "Forwarded", "X-Real-IP"))
        if Handler.desk is None or Handler.simli is None or self.client_address[0] not in ("127.0.0.1", "::1") or relayed:
            return self._json(404, {"error": "not found"})
        import desk_agent
        from urllib.parse import parse_qs
        n = min(int(self.headers.get("Content-Length", 0)), 20000)
        form = {k: v[0] for k, v in parse_qs(self.rfile.read(n).decode("utf-8", "replace")).items()}
        desk_agent.save_settings(Handler.desk_settings, form, Handler.desk)      # the same form: keep what was typed
        if os.environ.get("SIMLI_API_KEY"):
            Handler.simli.message = "Started: the avatars are being sent to Simli." if Handler.simli.start() else "Already working on it."
        else:
            Handler.simli.message = "Paste the Simli API key first."
        self.send_response(303)
        self.send_header("Location", "/desk/setup")
        self.end_headers()

    def _own_voices(self):
        import voices
        vd = getattr(Handler.desk, "voices_dir", None) or ""
        da = __import__("desk_agent")
        slots = list(da.WHO) + [f"{w}_{l}" for w in da.OWN_LANG_CHARS for l in da.OWN_LANGS]
        return {"engine": voices.local_ok(), "have": [w for w in slots if vd and os.path.isfile(os.path.join(vd, w + ".wav"))]}

    def _desk_voice(self, route, q):
        """The owner's own voices: save a recording, try it, or remove it. This computer only."""
        relayed = any(self.headers.get(h) for h in ("X-Forwarded-For", "Tailscale-User-Login", "Forwarded", "X-Real-IP"))
        if Handler.desk is None or self.client_address[0] not in ("127.0.0.1", "::1") or relayed:
            return self._json(404, {"error": "not found"})
        import desk_agent, voices, subprocess, shutil, tempfile
        who = (q.get("who", [""])[0] or "").lower()
        base, _, lg = who.partition("_")
        if base not in desk_agent.WHO or (lg and (lg not in desk_agent.OWN_LANGS or base not in desk_agent.OWN_LANG_CHARS)):
            return self._json(400, {"error": "unknown character"})
        vdir = Handler.desk.voices_dir
        path = os.path.join(vdir, who + ".wav")
        n = int(self.headers.get("Content-Length", 0) or 0)
        if route == "/desk/voice/delete":
            if os.path.exists(path):
                os.remove(path)
            return self._json(200, {"ok": True})
        if route == "/desk/voice/test":
            if not os.path.exists(path):
                return self._json(200, {"ok": False, "error": "record the voice first"})
            ds = Handler.doorstep
            n = base.title()
            lines = {"it": f"Ciao, sono {n}. Questa è la mia voce.", "en": f"Hi, I'm {n}. This is my voice.",
                     "fr": f"Bonjour, je suis {n}. Voici ma voix.", "es": f"Hola, soy {n}. Esta es mi voz.",
                     "de": f"Hallo, ich bin {n}. Das ist meine Stimme."}
            lang = (q.get("lang", ["it"])[0] or "it")[:2]
            try:
                wav = voices.local_tts(lines.get(lang, lines["en"]), lang, who)
            except Exception as e:
                return self._json(200, {"ok": False, "error": str(e)})
            self.send_response(200)
            self.send_header("Content-Type", "audio/wav")
            self.send_header("Content-Length", str(len(wav)))
            self.end_headers()
            self.wfile.write(wav)
            return
        if n <= 0 or n > 30_000_000:
            return self._json(400, {"ok": False, "error": "the recording must be under 30 MB"})
        audio = self.rfile.read(n)
        os.makedirs(vdir, exist_ok=True)
        tmp = tempfile.NamedTemporaryFile(dir=vdir, suffix=".in", delete=False)
        tmp.write(audio); tmp.close()
        try:
            if audio[:4] == b"RIFF" and audio[8:12] == b"WAVE":
                os.replace(tmp.name, path)
            else:
                ff = shutil.which("ffmpeg")
                if not ff:
                    return self._json(200, {"ok": False, "error": "this file type needs ffmpeg: run the 'voice' update line, or record here instead"})
                r = subprocess.run([ff, "-y", "-loglevel", "error", "-i", tmp.name, "-ac", "1", "-ar", "24000", "-t", "60", path],
                                   capture_output=True, timeout=120)
                if r.returncode:
                    return self._json(200, {"ok": False, "error": "could not read that audio file"})
        finally:
            if os.path.exists(tmp.name):
                os.remove(tmp.name)
        return self._json(200, {"ok": True})

    def _desk_setup(self, post):
        """First-run page of the PC app: only from this computer itself."""
        import desk_agent
        relayed = any(self.headers.get(h) for h in ("X-Forwarded-For", "Tailscale-User-Login", "Forwarded", "X-Real-IP"))
        if Handler.desk is None or self.client_address[0] not in ("127.0.0.1", "::1") or relayed:
            return self._json(404, {"error": "not found"})
        if post:
            from urllib.parse import parse_qs
            n = min(int(self.headers.get("Content-Length", 0)), 20000)
            form = {k: v[0] for k, v in parse_qs(self.rfile.read(n).decode("utf-8", "replace")).items()}
            desk_agent.save_settings(Handler.desk_settings, form, Handler.desk)
            self.send_response(303)
            self.send_header("Location", f"/stage?k={Handler.stage_key}&desk=1")
            self.end_headers()
            return
        d = desk_agent.load_settings(Handler.desk_settings)
        sb = Handler.simli
        data = desk_agent.setup_page(d, self.stage_url(), Handler.phone_link,
                                     sb.status() if sb else None, sb.message if sb else "",
                                     own=self._own_voices()).encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(data)

    def _stage_get(self, route, q):
        """The stage page and what it loads. Opened by projectors/tablets with ?k=<stage key>."""
        if not self._stage_ok(q):
            return self._json(403, {"error": "stage link key missing or wrong"})
        if route == "/stage":
            data = stage.PAGE.read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(data)
            return
        if route == "/stage/simli-faces":
            import simli
            faces = Handler.simli.ready_faces() if (Handler.simli and simli.key()) else {}
            return self._json(200, {w: True for w in faces})
        if route == "/stage/manifest.json":
            # makes the stage installable as a phone/PC app ("Add to Home screen")
            start = f"/stage?k={Handler.stage_key}&desk=1"      # phones get the phone layout by screen size
            m = {"name": "Altheon", "short_name": "Altheon", "start_url": start, "scope": "/", "display": "standalone",
                 "background_color": "#07090c", "theme_color": "#07090c", "orientation": "any",
                 "icons": [{"src": f"/stage/icon.png?k={Handler.stage_key}", "sizes": "512x512", "type": "image/png", "purpose": "any"},
                           {"src": f"/stage/icon-180.png?k={Handler.stage_key}", "sizes": "180x180", "type": "image/png"}]}
            data = json.dumps(m).encode()
            self.send_response(200)
            self.send_header("Content-Type", "application/manifest+json")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
            return
        if route in ("/stage/icon.png", "/stage/icon-180.png"):
            data = (stage.PAGE.parent / route.split("/")[-1]).read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "image/png")
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "max-age=86400")
            self.end_headers()
            self.wfile.write(data)
            return
        if route.startswith("/stage/media/"):
            name = route[len("/stage/media/"):]
            if not stage.MEDIA_RE.match(name) or not (stage.MEDIA / name).is_file():
                return self._json(404, {"error": "not found"})
            data = (stage.MEDIA / name).read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "video/mp4" if name.endswith(".mp4") else "image/jpeg")
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "max-age=86400")
            self.end_headers()
            self.wfile.write(data)
            return
        if route == "/stage/backdrop":
            ws = list(Handler.workers.values())
            frame = next((f for f in (w.backdrop() for w in ws) if f is not None), None)
            jpg = make_backdrop(frame) if frame is not None and _HAVE_CV else None
            return self._jpeg(jpg) if jpg else self._json(404, {"error": "no picture"})
        if route == "/stage/clip":
            name = q.get("id", [""])[0]
            data = Handler.doorstep.clips.get(name) if Handler.doorstep and len(name) == 32 else None
            if data is None:
                return self._json(404, {"error": "not found"})
            self.send_response(200)
            self.send_header("Content-Type", "audio/wav")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
            return
        if route == "/stage/events":
            sub = Handler.stage_bus.subscribe()
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            try:
                hello = {"type": "hello", "persona": Handler.stage_bus.last_persona, "join": self.stage_url() + "&student=1"}
                self.wfile.write(f"data: {json.dumps(hello)}\n\n".encode()); self.wfile.flush()
                while True:
                    try:
                        ev = sub.get(timeout=20)
                        self.wfile.write(f"data: {json.dumps(ev)}\n\n".encode())
                    except queue.Empty:
                        self.wfile.write(b": keep-alive\n\n")
                    self.wfile.flush()
            except (BrokenPipeError, ConnectionResetError, OSError):
                pass
            finally:
                Handler.stage_bus.unsubscribe(sub)
            return
        return self._json(404, {"error": "not found"})

    def _stage_post(self, route, q):
        if not self._stage_ok(q):
            return self._json(403, {"error": "stage link key missing or wrong"})
        length = min(int(self.headers.get("Content-Length", 0)), 6_000_000)
        body = self.rfile.read(length) if length else b""
        if route == "/stage/hear":
            # A recording from the screen's / tablet's microphone (push to talk or after Altheon asked)
            lang = q.get("lang", ["en"])[0][:5]
            mime = (self.headers.get("Content-Type") or "audio/webm").split(";")[0]
            room = "student" if q.get("student") else ("desk-auto" if q.get("auto") else "stage")
            text = self._transcribe_push(body, lang, room, mime)
            return self._json(200, {"heard": text})
        if route == "/stage/answer":
            # A quiz answer tapped on a screen
            try:
                a = json.loads(body or b"{}")
                Handler.bus.push({"type": "lesson_answer", "q": int(a.get("q", -1)), "choice": int(a.get("choice", -1))})
                if Handler.desk is not None:
                    Handler.desk.on_answer(int(a.get("q", -1)), int(a.get("choice", -1)))
            except Exception:
                return self._json(400, {"error": "bad answer"})
            return self._json(200, {"ok": True})
        if Handler.desk is not None and route == "/stage/simli":
            # a short-lived token for one live-face session (the Simli key never leaves this computer)
            import simli
            faces = Handler.simli.ready_faces() if Handler.simli else {}
            face = faces.get((q.get("persona", [""])[0] or "").lower())
            if not face or not simli.key():
                return self._json(404, {"error": "no live face for this character"})
            if time.time() - Handler.simli_last < 2:
                return self._json(429, {"error": "slow down"})
            Handler.simli_last = time.time()
            try:
                return self._json(200, {"session_token": simli.session_token(face)})
            except Exception as e:
                why = simli.explain(e)
                Handler.stage_bus.push({"type": "heard", "text": "⚠ " + why})
                return self._json(502, {"error": why})
        if Handler.desk is not None and route == "/stage/type":
            # typed in the app window
            try:
                Handler.desk.on_heard(str(json.loads(body or b"{}").get("text", ""))[:1000], "stage")
            except Exception:
                return self._json(400, {"error": "bad text"})
            return self._json(200, {"ok": True})
        if Handler.desk is not None and route == "/stage/see":
            # a picture from the PC's webcam (the app window sends one every few seconds)
            Handler.desk.on_seen(body)
            if q.get("arrived"):
                Handler.desk.on_arrived()
            return self._json(200, {"ok": True})
        return self._json(404, {"error": "not found"})

    def do_POST(self):
        from urllib.parse import urlparse as _up, parse_qs as _pq
        if _up(self.path).path == "/desk/setup":
            return self._desk_setup(True)
        if _up(self.path).path == "/desk/simli/build":
            return self._desk_simli_build()
        if _up(self.path).path in ("/desk/voice/upload", "/desk/voice/test", "/desk/voice/delete"):
            return self._desk_voice(_up(self.path).path, _pq(_up(self.path).query))
        if _up(self.path).path in ("/stage/hear", "/stage/answer", "/stage/type", "/stage/see", "/stage/simli"):
            return self._stage_post(_up(self.path).path, _pq(_up(self.path).query))
        if not self._auth():
            return self._json(401, {"error": "unauthorized"})
        length = int(self.headers.get("Content-Length", 0))
        body = self.rfile.read(length) if length else b"{}"
        try:
            req = json.loads(body)
        except Exception:
            return self._json(400, {"error": "bad json"})

        if self.path == "/doorbell":
            # From your doorbell / Home Assistant automation: someone rang.
            cam = req.get("camera") or next((c for c, w in Handler.workers.items() if w.cam.get("entrance")), "")
            Handler.bus.push({"type": "doorbell", "camera_id": cam})
            return self._json(200, {"ok": True, "camera": cam})

        if self.path in ("/camera/say", "/camera/converse"):
            ds = Handler.doorstep
            if ds is None:
                return self._json(503, {"error": "doorstep voice not configured"})
            cam, text, lang = req.get("camera", ""), req.get("text", ""), req.get("lang", "en")
            if self.path == "/camera/say":
                r = ds.say(cam, text, lang)
            else:
                r = ds.converse(cam, text, lang, req.get("listen_s", 8))
            return self._json(400 if "error" in r and r["error"] in ("unknown camera", "empty text") else
                              502 if "error" in r else 200, r)

        if self.path == "/camera/look":
            want = req.get("camera") or "all"
            ids = [c["id"] for c in Handler.cameras] if want == "all" else [want]
            shots = [(i, self._frame_jpeg(i)) for i in ids if i in Handler.workers]
            shots = [(i, j) for i, j in shots if j]
            if not shots:
                return self._json(404, {"error": "no live picture from " + want})
            seen = hub.describe(shots, req.get("question", ""))
            if not seen:  # no vision key: at least say how many people each camera sees
                return self._json(200, {"seen": {i: f"{people_count(Handler.workers[i].grab())} people in view"
                                                 for i, _ in shots}, "note": "set OPENAI_API_KEY for descriptions"})
            return self._json(200, {"seen": seen})

        if self.path == "/announce":
            ds = Handler.doorstep
            text = (req.get("text") or "").strip()[:600]
            if not ds or not text:
                return self._json(400, {"error": "text required"})
            wav = ds.speech(text, req.get("lang", "en"))
            if not wav:
                return self._json(502, {"error": "no speech engine (set ELEVENLABS_API_KEY or OPENAI_API_KEY)"})
            cams, use_bt = hub.announce_targets(req.get("to", "all"), Handler.cameras)
            played = []
            for c in cams:
                try:
                    ds.play(c, wav); played.append(c)
                except Exception as e:
                    print(f"[hub] camera {c} speaker:", e)
            if use_bt:
                played += hub.play_on_sinks(wav, hub.bt_sinks())
            clip = ds.clips.put(wav)  # also for smart speakers (the panel sends it to Home Assistant)
            return self._json(200, {"played": played, "clip": f"{ds.public}/clip/{clip}.wav"})

        if self.path in ("/bt/connect", "/bt/disconnect"):
            if Handler.bt is None:
                return self._json(503, {"error": "bluetooth not available"})
            r = (Handler.bt.connect if self.path == "/bt/connect" else Handler.bt.disconnect)(req.get("mac", ""))
            return self._json(400 if r.get("error") == "bad device address" else 200, r)

        if self.path == "/stage/say":
            # From the panel: the character says this on every screen, with its voice
            # (if speak) and, if listen, the reply is heard in that room afterwards.
            text = (req.get("text") or "").strip()[:900]
            persona = req.get("persona") if req.get("persona") in stage.WHO else Handler.stage_bus.last_persona
            lang = (req.get("lang") or "en")[:5]
            ev = {"type": "say", "persona": persona, "text": text, "emotion": req.get("emotion", "")}
            duet = req.get("duet") or {}
            if duet.get("host") in stage.WHO and duet.get("guest") in stage.WHO and duet["host"] != duet["guest"]:
                ev["duet"] = {"host": duet["host"], "guest": duet["guest"]}     # two characters facing each other
            secs = 0.0
            if req.get("speak") and Handler.doorstep and text:
                wav = Handler.doorstep.speech(text, lang, req.get("voice"))
                if wav:
                    clip = Handler.doorstep.clips.put(wav)
                    ev["audio"] = f"/stage/clip?id={clip}&k={Handler.stage_key}"
                    from doorstep import wav_seconds
                    secs = wav_seconds(wav)
            Handler.stage_bus.push(ev)
            if req.get("listen"):
                self._listen_after(secs or min(20.0, 0.9 + len(text) * 0.06), lang, int(req.get("listen_s", 8)))
            return self._json(200, {"seconds": round(secs, 1), "screens": Handler.stage_bus.count()})

        if self.path == "/stage/push":
            # Lesson slides, quizzes and the like, straight to every screen
            ev = req.get("event") or {}
            if ev.get("type") not in ("slide", "quiz", "lesson_end", "persona", "backdrop", "clear", "duet_end"):
                return self._json(400, {"error": "unknown event"})
            Handler.stage_bus.push(ev)
            return self._json(200, {"screens": Handler.stage_bus.count()})

        if self.path == "/projectors":
            return self._json(200, {"projectors": stage.discover(), "stage_link": self.stage_url(),
                                    "screens": Handler.stage_bus.count()})

        if self.path == "/projector/open":
            how, ip = req.get("method", "auto"), req.get("ip", "")
            url = self.stage_url()
            if how == "auto":
                hit = next((d for d in stage.discover() if d["ip"] == ip), None) if ip else None
                how = hit["best"] if hit else ("hdmi" if not ip else "adb")
            r = (stage.open_adb(ip, url) if how == "adb" else stage.open_cast(ip, url) if how == "cast"
                 else stage.open_hdmi(url) if how == "hdmi" else {"ok": True, "how": "browser"})
            r["stage_link"] = url
            return self._json(200, r)

        if self.path == "/projector/close":
            stage.close_hdmi()
            if req.get("ip"):
                stage.close_adb(req["ip"])
            Handler.stage_bus.push({"type": "clear"})
            return self._json(200, {"ok": True})

        if self.path == "/enroll":
            pid = req.get("person_id")
            cam_id = req.get("camera")
            w = Handler.workers.get(cam_id)
            if not pid or not w:
                return self._json(400, {"error": "need person_id and known camera"})
            if not _HAVE_CV:
                return self._json(503, {"error": "vision deps missing"})
            frame = w.grab()
            if frame is None:
                return self._json(409, {"error": "no frame yet"})
            rgb = cv2.cvtColor(frame, cv2.COLOR_BGR2RGB)
            encs = face_recognition.face_encodings(rgb)
            if not encs:
                return self._json(422, {"error": "no face detected"})
            Handler.gallery.add(pid, encs[0])
            return self._json(200, {"ok": True, "person_id": pid})

        self._json(404, {"error": "not found"})

    def log_message(self, *a):  # quieter logs
        pass


def main():
    with open(CONFIG_PATH) as f:
        cfg = yaml.safe_load(f)
    gallery = Gallery(GALLERY_PATH)
    bus = EventBus()
    workers = {}
    for cam in cfg.get("cameras", []):
        w = CameraWorker(cam, gallery, bus, cfg)
        workers[cam["id"]] = w
        w.start()
    Handler.bus, Handler.gallery, Handler.workers = bus, gallery, workers
    Handler.backdrop_camera = cfg.get("backdrop_camera", "")
    Handler.doorstep = Doorstep(cfg, cfg.get("cameras", []))
    Handler.cameras = cfg.get("cameras", [])
    Handler.bt = hub.Bluetooth(cfg)
    st = cfg.get("stage", {}) or {}
    key_dir = st.get("key_dir") or os.path.dirname(os.path.abspath(CONFIG_PATH))
    Handler.stage_bus = stage.StageBus()
    Handler.stage_key = stage.stage_key(key_dir)
    Handler.room_mic = st.get("room_mic", "stage")
    Handler.ear = stage.BlinkEar(key_dir, st.get("blink_camera", ""))
    print(f"[stage] open on any screen: {Handler.doorstep.public}/stage?k={Handler.stage_key}")
    if (cfg.get("desk") or {}).get("enabled") or os.environ.get("ALTHEON_DESK") == "1":
        import desk_agent
        Handler.desk_settings = os.path.join(key_dir, "altheon_settings.json")
        s = desk_agent.load_settings(Handler.desk_settings)
        cfg.setdefault("desk", {})
        for k in ("language", "owner_name", "home_city", "ha_url", "character"):
            if s.get(k):
                cfg["desk"][k] = s[k]
        Handler.desk = desk_agent.DeskAgent(Handler, cfg, key_dir)
        Handler.desk.voice_choice = desk_agent.voice_choices(s)
        Handler.desk.gemini_choice = desk_agent.gemini_choices(s)
        Handler.desk.voice_engine = s.get("voice_engine") if s.get("voice_engine") in ("auto", "local", "gemini") else "auto"
        Handler.desk.voices_dir = os.environ.get("ALTHEON_VOICES") or os.path.join(os.path.dirname(Handler.desk_settings), "voices")
        os.makedirs(Handler.desk.voices_dir, exist_ok=True)
        Handler.desk.tv_ip = s.get("tv_ip", "")
        import simli as _simli
        Handler.simli = _simli.FaceBuilder(stage.MEDIA, Handler.desk_settings, desk_agent.WHO)
        if any(v["state"] == "building" for v in Handler.simli.status().values()) and _simli.key():
            Handler.simli.start()       # keep watching builds started before a restart
        Handler.desk.handoff_jokes = s.get("handoff", "joke") != "plain"
        if desk_agent.public_url(s) and Handler.doorstep:
            Handler.doorstep.public = desk_agent.public_url(s)
        base = os.environ.get("ALTHEON_PHONE_BASE", "")
        if base:
            Handler.phone_link = f"{base.rstrip('/')}/stage?k={Handler.stage_key}&desk=1&phone=1"
        print("[desk] Altheon is running on this computer")

    host = cfg.get("bind", "0.0.0.0")
    port = int(cfg.get("port", 8099))
    print(f"Altheon vision service on {host}:{port} (cameras: {list(workers)})")
    ThreadingHTTPServer((host, port), Handler).serve_forever()


if __name__ == "__main__":
    main()
