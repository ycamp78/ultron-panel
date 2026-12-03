# Altheon vision service

The face-recognition / fall-detection brain for the cameras. Runs **off the ESP32** — on a mini-PC, NAS, or Raspberry Pi 4/5 — because the board can't decode RTSP and run recognition. It watches *your own* cameras and tells Altheon who's present and when something's wrong.

## What it does

- **Presence** — recognizes enrolled household members → posts `{"type":"presence","person_id":...}`. Altheon adapts its persona to who's there.
- **Intruder** — an unknown face in a `secured_zone` → `INTRUDER` event.
- **Fall** — a rough heuristic in `care_zone` → `FALL` event. **Placeholder** — swap in a pose model (MoveNet/BlazePose) for real use.
- **Enrollment** — `/enroll` captures a face from a camera and learns it (the firmware's "introduce" flow calls this).

## Run

```bash
pip install -r requirements.txt            # dlib needs cmake + a C++ toolchain
export ALTHEON_VISION_TOKEN=some-secret
python vision_service.py                   # reads config.yaml
```

## API (firmware polls these)

| Method | Path | Body / result |
|--------|------|---------------|
| GET | `/events` | `{"events":[...]}` — drains the queue |
| POST | `/enroll` | `{"person_id":"sara","camera":"cam_living"}` → learns the face |
| GET | `/health` | `{"ok":true,"cv":true}` |

All require `Authorization: Bearer <ALTHEON_VISION_TOKEN>`.

Event objects match the firmware enum (`0 FALL, 1 MEDICAL, 2 INTRUDER, 3 DISTRESS, 4 ASSISTANCE`), plus `{"type":"presence",...}`. The firmware's `altheon_detector_server` adapter polls `/events`, forwards safety events into `altheon_vision` (which debounces) and presence into `altheon_persona_set_speaker`.

## Scope & honesty

- **Your own cameras only.** It connects to the RTSP URLs you configure — nothing is discovered or scraped.
- The **fall heuristic is intentionally simple**; treat it as a prompt to look, not a guarantee. For anything safety-critical use a proper pose/fall model and keep a human in the loop (the firmware already does: verify → caregiver → emergency).
- Face embeddings live in `gallery.pkl` on your own machine. Protect it; it's biometric data.

## Home backdrop

`GET /backdrop[?camera=id]` (same Bearer token) returns a 480x480 JPEG of your
home for the panel's background: a frame taken only when no face and no body is
in view, heavily blurred and dimmed, so it gives the feel of the room, not its
details. The panel fetches it as soon as it can reach this service, then every
30 minutes. It never leaves your network. Turn it off on the panel's setup page
("Home behind the avatar") or by voice ("plain background").
