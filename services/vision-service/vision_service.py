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
import pickle
import threading
import queue
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import yaml  # pip install pyyaml

from doorstep import Doorstep, VisitorWatch
import hub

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

    def do_POST(self):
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

    host = cfg.get("bind", "0.0.0.0")
    port = int(cfg.get("port", 8099))
    print(f"Altheon vision service on {host}:{port} (cameras: {list(workers)})")
    ThreadingHTTPServer((host, port), Handler).serve_forever()


if __name__ == "__main__":
    main()
