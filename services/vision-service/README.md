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

## Front door: warnings and visitors (talks through the cameras)

Altheon can speak through a camera's speaker and listen through its microphone.

- **Intruder** (unknown face in a `secured_zone`, or at an `entrance` camera while
  nobody is home): the camera says, in the home language and in English, that the
  person is on camera, that the owner (and security, if you set a security contact
  on the panel) is being contacted, and to leave. Then you get a text. Altheon
  never calls the police or 112/911 by itself.
- **Visitor** (unknown face at an `entrance` camera, or the doorbell): "Hello, I'm
  Altheon, the assistant of this home… who are you and why did you ring?" It
  listens, asks once more if it didn't catch it, thanks them, and texts you what
  they said.

What you need on this machine (no coding):

1. **ffmpeg** (`sudo apt install ffmpeg`).
2. **go2rtc** (download the file for your system from
   github.com/AlexxIT/go2rtc/releases and run it). In its web page
   (http://this-machine:1984) add each camera with a speaker under the same name
   you use as `go2rtc_stream` in `config.yaml`. Doorbells and cameras from Reolink,
   Tapo, Hikvision, Dahua, Amcrest, Eufy and most ONVIF cameras with a speaker work.
3. The speech keys as environment variables before starting the service:
   `ELEVENLABS_API_KEY` (uses your "altheon" voice) and/or `OPENAI_API_KEY`
   (also used to understand what visitors say).
4. In `config.yaml`: mark the door camera `entrance: true`, the garden/back
   cameras `secured_zone: true`, and set `doorstep: public_url` to this machine's
   address.
5. On the panel's setup page, "Front door & security": your mobile number, an
   optional security contact (neighbour or security company), and the mode.

Doorbell button: Home Assistant can tell the service someone rang. Add to
`configuration.yaml`:

```yaml
rest_command:
  altheon_doorbell:
    url: http://192.168.1.10:8099/doorbell
    method: post
    headers: { Authorization: "Bearer YOUR_VISION_TOKEN" }
    payload: '{"camera":"cam_door"}'
```

and an automation "when the doorbell is pressed → call `rest_command.altheon_doorbell`".

| Method | Path | Body / result |
|--------|------|---------------|
| POST | `/doorbell` | `{"camera":"cam_door"}` → a `doorbell` event for the panel |
| POST | `/camera/say` | `{"camera","text","lang"}` → speaks on the camera |
| POST | `/camera/converse` | `{"camera","text","lang","listen_s"}` → speaks, listens, `{"heard":"..."}` |
| GET | `/clip/<id>.wav` | speech for go2rtc (no token; random names, gone after 5 minutes) |

Recording people's voices at your door may need a notice (a sticker saying
audio and video are recorded) depending on your country's rules.

## Home hub: every camera, every Bluetooth speaker

The panel's chip has Bluetooth Low Energy only, so it can't play sound on
Bluetooth speakers itself. The computer running this service can: Altheon looks
through every camera and speaks through every camera speaker and every connected
Bluetooth speaker at once.

Ask Altheon things like "what's happening in the garden?", "is anyone at the
door?", "tell everyone dinner is ready", "say on the garden camera: the dog is
out", "connect the JBL speaker in the kitchen".

Setup (once, no coding):

1. On the hub computer (a Raspberry Pi is ideal), turn on Bluetooth. Raspberry Pi
   OS already has BlueZ and PipeWire.
2. Pair each speaker once: put it in pairing mode and say to Altheon "scan for
   Bluetooth speakers", then "connect the <name>". Or use the desktop Bluetooth
   menu. Paired speakers reconnect by themselves whenever they're switched on.
3. Panel setup page → "Altheon's voice plays on": *panel only*, *panel +
   Bluetooth speakers*, or *everywhere* (also camera speakers and smart speakers
   from Home Assistant).
4. For "what do you see" answers, set `OPENAI_API_KEY` (without it Altheon can
   only count people per camera).

Altheon only connects to a nearby speaker you haven't paired when you name it
and ask. Speakers that turn up nearby may belong to neighbours, so it never
connects to them by itself.

| Method | Path | Body / result |
|--------|------|---------------|
| GET | `/cameras` | every camera: area, live, has a speaker |
| GET | `/camera/snapshot?camera=id` | latest picture (JPEG) |
| POST | `/camera/look` | `{"camera":"id"\|"all","question"}` → `{"seen":{id: words}}` |
| POST | `/announce` | `{"text","lang","to":"all"\|"cameras"\|"bluetooth"\|id}` → played on, `clip` URL |
| GET | `/bt/devices[?scan=1]` | paired / connected / nearby devices |
| POST | `/bt/connect`, `/bt/disconnect` | `{"mac":"AA:BB:CC:DD:EE:FF"}` |

## Projectors, smart TVs, tablets and phones: the stage

Altheon appears on any screen through a web page on this hub. The screen's own
browser plays the character videos and gets what to say from here: nothing is
streamed, so there is no lag and no Miracast dropouts. When the service starts
it prints the stage link (`http://<hub>:8099/stage?k=...`).

| Screen | How Altheon gets there |
|--------|------------------------|
| Android projector or TV (Wimius, Xgimi, Nebula, Android TV) | Say "show yourself on the projector". The hub opens the page over ADB. Once: on the projector, Settings → About → tap *Build* 7 times → Developer options → *Network/ADB debugging* on, then accept "Allow" the first time. It needs a browser app (e.g. Fully Kiosk Browser or TV Bro). |
| Amazon Fire TV Stick / Fire TV Cube | Same request, over ADB, opening Silk (or Fully Kiosk if installed). Once on the Stick: Settings → My Fire TV → About → click the device name 7 times, then Developer options → *ADB debugging* on; accept "Allow" the first time. |
| Echo Show (Alexa with a screen) | Say "Alexa, open Silk", go to the stage link once and bookmark it. Amazon allows no automatic opening. |
| Echo speakers (no screen) | They can carry Altheon's voice: "Alexa, pair Bluetooth", then "connect the Echo" to Altheon (Bluetooth speakers on the hub). |
| Google Cast projector/TV | Same request; the hub uses Cast (`pip install pychromecast`). |
| PC or Mac | Open the stage link in Chrome/Edge/Safari, press F11. |
| Any HDMI projector | Plug the hub (Raspberry Pi) into it by HDMI: "show yourself on HDMI". |
| Tablets, iPhones, Android phones | Open the link with `&student=1` (shown on the projector during lessons): slides, quiz buttons and a 🎤 button to ask questions. |

Sound: the browser needs one tap or one OK press on the remote before it may play
Altheon's voice (kiosk apps allow it straight away). Panel setup page → "Voice when
a screen is on": panel and screen, screen only, or panel only.

### Talking back from the projector room

`stage: room_mic:` in `config.yaml`
- `stage`: the screen's own microphone (tablets, phones, PCs; most projectors have none).
- `blink`: a Blink camera's microphone. Blink has no always-on audio, so after
  Altheon speaks on the projector the hub opens a short Blink live view (about 8 s)
  and listens for your reply. Setup: `pip install blinkpy`, then
  `python3 stage.py blink-login` once (Blink sends you a code), and set
  `blink_camera:` to the camera's name. Expect 3–5 s before it starts listening.

### Lessons

"Give a 10-minute lesson on volcanoes for 10-year-olds": the character prepares
slides, explains each one aloud with its face on every open screen, answers
students' questions between slides (from the 🎤 button or the room mic), then runs a
tap-to-answer quiz and says how many got each question right.
