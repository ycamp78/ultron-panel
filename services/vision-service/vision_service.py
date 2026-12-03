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


class CameraWorker(threading.Thread):
    def __init__(self, cam, gallery, bus, cfg):
        super().__init__(daemon=True)
        self.cam = cam
        self.gallery = gallery
        self.bus = bus
        self.cfg = cfg
        self.last_capture = None  # latest frame, for enrollment
        self._lock = threading.Lock()
        self.stop_flag = False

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
            elif self.cam.get("secured_zone"):
                self.bus.push({"type": EVT_INTRUDER, "confidence": 0.9,
                               "camera_id": self.cam["id"], "person_id": "",
                               "detail": "unrecognized face in secured zone"})
            if self.cam.get("care_zone") and fall_heuristic(top*2, right*2, bottom*2, left*2, h):
                self.bus.push({"type": EVT_FALL, "confidence": 0.8,
                               "camera_id": self.cam["id"], "person_id": pid or "",
                               "detail": "possible fall (heuristic)"})
        _ = saw_known


class Handler(BaseHTTPRequestHandler):
    bus: EventBus = None
    gallery: Gallery = None
    workers: dict = {}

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
        if not self._auth():
            return self._json(401, {"error": "unauthorized"})
        if self.path == "/events":
            return self._json(200, {"events": Handler.bus.drain()})
        if self.path == "/health":
            return self._json(200, {"ok": True, "cv": _HAVE_CV})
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

    host = cfg.get("bind", "0.0.0.0")
    port = int(cfg.get("port", 8099))
    print(f"Altheon vision service on {host}:{port} (cameras: {list(workers)})")
    ThreadingHTTPServer((host, port), Handler).serve_forever()


if __name__ == "__main__":
    main()
