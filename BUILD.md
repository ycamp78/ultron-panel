# Building & flashing Altheon

Board: **Waveshare ESP32-S3-Touch-LCD-4B** (4" 480×480, 86 box). Framework: **ESP-IDF v5.4** (5.3 or 5.4; 5.5 currently fails to resolve LVGL dependencies, not v6). Easiest: use the one-click installer (README).
Step-by-step Windows guide: see "Install Altheon on the device from Windows" (doc) and the video tutorial.

## Photo avatars on the panel (v8.2, not yet run on a real panel)
- Altheon for Windows 1.21: Settings > Look > Photo > "Send photo" sends the agent's picture
  (232x232, RGB565, plus where the lips and eyes are) to the panel, port 8081, with the panel's
  setup password (header `X-Altheon-Pass`, 5 wrong tries lock it for 5 minutes). Home network only, not encrypted.
- `components/altheon_photo`: `altheon_photo_warp.c` is plain C (also runs on a computer:
  `test/host/photo/photo_render_test.c`); `altheon_photo.c` keeps the files in the `storage`
  SPIFFS partition (`/photos/<skin>.bin`, mounted on first use) and serves the upload.
- `altheon_face.c`: if the current agent has a photo, it is drawn instead of eyes and mouth; only the
  mouth and eye boxes are drawn again, and only when the mouth opening, the rounding or a blink changed.
- Not checked on hardware: SPIFFS mounting on the real partition, upload over Wi-Fi from a PC,
  drawing speed and the colour order of the real screen (`LV_COLOR_16_SWAP` is passed on).
- The first flash with this version must keep the `storage` partition as it is (it is in the table already).

## xiaozhi for every agent (v8.0)
- Control panel > `AI: Gemini / xiaozhi` (config `brain`): with xiaozhi, all characters
  hear, think and speak there. Hold an agent to link its own xiaozhi agent (voice,
  character and language are chosen at xiaozhi.me); the others use the main one.
- Each character is a device of its own for xiaozhi, with a made-up local address
  (`altheon_xiaozhi.c`, slots). If xiaozhi can't be reached, Gemini answers.
- Still Gemini: hearing names in "Always listen", reminders, warnings, home control.
- Automatic language: no longer told to reply in the last of the 12 set languages.

## Microphone (v7.9)
- Control panel > Mic: near / room (default) / far. Sets the microphone chip's gain
  (30 / 34.5 / 37.5 dB; it was always 30) and how quiet a voice counts as speech.
- Rumble below about 100 Hz is removed; quiet recordings are made up to 8 times
  louder before Gemini hears them (`altheon_level.h`). The xiaozhi agent only gets
  the higher gain. No USB microphones yet.

## Picture quality (v7.8)
- Two full pictures in PSRAM that change places between frames (was one, drawn while
  shown); feed buffer 16 lines (was 10); screen interrupts on core 1, Wi-Fi on core 0;
  face moves every 33 ms = two screen frames; shading dithered.
- `components/altheon_bsp/Kconfig` sets a name the board package uses but never
  declares; without it the swap signal comes slightly early.
- Checked in the simulator (drawing) and by building; the timing only on a real panel.

## Setup Wi-Fi (v7.7)
- "Phone setup" / holding the face shows a code that joins Altheon-Setup without
  typing, and the password in use. Phones said "wrong password" when the panel,
  offline, kept hopping channels to look for its own Wi-Fi: now it waits while a
  phone is joining or connected. The "new setup password" field can no longer be
  filled in by the phone's password manager unnoticed.

## Faces (v7.6)
- `altheon_ui/altheon_face.c` replaces the ring: two eyes and a mouth, one look per
  agent (table `LOOKS`), computed, no pictures. Only what moved is drawn again:
  3 to 9 times fewer pixels than the ring in the simulator; RAM about the same.
- Faye, Maya, Cassie and the xiaozhi agent: lashes, eyeliner, lips.
- The mouth follows the loudness of the voice. Feelings: laugh, sad, worried, smirk,
  flirty, happy, angry, surprised, wink (`altheon_ui_set_feeling`). Idle for 1 minute:
  drowsy; 4 minutes: asleep. Flirty keeps the adult-only rule and the setup switch.

## Bluetooth speaker (v7.5)
- The S3 has Bluetooth LE only. Control panel > Speaker: the panel serves a page
  (port 8080, component `altheon_speaker`); the phone or computer that opens it
  plays the panel's sound on the speaker it is paired with.
- The page answers a heartbeat every second; 4 s without one and the panel uses its
  own speaker again. One listener at a time: the newest wins.
- Phone and panel must be on the same Wi-Fi (guest networks often block this).
- Checked with the emulator and desktop Chrome; not with a phone or a real speaker.

## Xiaozhi agent (v7.4)
- Control panel > `+ xiaozhi`: shows a 6-digit code; at xiaozhi.me add a device to
  the agent and type it. Component `altheon_xiaozhi` (Opus over WebSocket,
  protocol of 78/xiaozhi-esp32). Her name on the panel: setup page, "Xiaozhi agent".
- Tap the ring to start, tap again to end; a conversation ends after 12 s of silence.
  Always listening: call her by name (hearing names needs the Gemini key).
- She can't use Altheon's tools (heaters, alarms...): only what is set up at xiaozhi.
- Checked in the emulator against a pretend service; never against the real one.

## Quick version (any OS, ESP-IDF terminal)

```
cd altheon-firmware
idf.py set-target esp32s3
idf.py build                 # first build downloads Waveshare's BSP, LVGL, codec drivers
idf.py -p COM5 flash monitor # COM5 on Windows; /dev/ttyACM0 or /dev/ttyUSB0 on Linux; Ctrl+] exits
```

Use the board's **USB TO UART** port (CH343P bridge, automatic download mode).

## Hardware layer
`components/altheon_bsp` wraps Waveshare's **official BSP** (`waveshare/esp32_s3_touch_lcd_4b` ^2.0.0 from the ESP Component Registry): ST7701 RGB display with its SPI init lines on the TCA9554 expander, GT911 touch, ES8311 speaker codec and ES7210 microphones on one I2S bus at 24 kHz. No pin editing is needed.

## Gemini (v7)

The panel uses Google Gemini only; OpenAI is gone (sections below that mention
OpenAI, `gpt-*` or realtime voices describe older versions). One key from
aistudio.google.com, entered on the setup page (hold the face 2 s), does it all:
hearing (`gemini-3.5-flash-lite`), thinking and tools (the same) and the
voice (`gemini-3.8-flash-lite-tts`), each with a second model when the first is busy.
Model names are in `components/altheon_gemini/include/altheon_gemini.h`. An old
OpenAI key is erased from the panel at the first start. Problems (no key, wrong
key, limit reached, no internet, nothing heard) are shown on the screen.
An ElevenLabs key, if saved, still gives the characters their ElevenLabs voices.

## Buttons, control panel, listening modes (v7.2)

PWR side button: control panel (agent, listening mode, volume, Wi-Fi, phone setup,
timing of the last answer). BOOT side button: next agent. Tapping the ring offers
"Tap to listen | Always listen". When always listening, every phrase said near the
panel goes to Gemini to be written down; only phrases that call an agent by name
(or follow an answer within 6 s) are answered. Fixes: crash when the spoken
language changed; constant calls to a camera service that isn't set up; Bluetooth
for smart glasses is off unless chosen. After a crash the next start shows where.

## Ring display (v7.1)

The panel shows a ring of light instead of the living avatars: its bars follow the
voice, it breathes while listening, a light runs round it while thinking. The
active character's name and colour are in the middle. The avatars partition is
gone, so installing is much quicker. Avatar sections below describe older
versions; projectors, TVs and the Windows app keep their characters.

## Settings and keys
Nothing secret is in the source. On first boot the panel opens a Wi-Fi called **Altheon-Setup** (password `altheon1234`, change it on the page). Join it with a phone, open **http://192.168.4.1**, and enter Wi-Fi, the AI key, relay, home details and country. They are saved in the device's NVS and can be changed the same way later.

## Demo data
`ALTHEON_DEMO_DATA` (default 0) preloads a sample household for demos. Leave it off for a real home.

## Still to verify on your bench
- Microphone gain (`esp_codec_dev_set_in_gain`, 30 dB) and speaker volume.
- Custom wake words ("Altheon", "Buddy") need Espressif's esp-sr models (optional).
- Relay, phone apps, cameras and Home Assistant run on their own hosts.

## Tests
`test/host/run_all.sh` runs the host test suite (Linux/WSL).

## Voices (v4.3)

Altheon speaks through OpenAI's Realtime API (`gpt-realtime-2.1-mini`), because
OpenAI shuts down `tts-1`, `tts-1-hd` and `gpt-4o-mini-tts` on 6 January 2027.
Each character has its own natural voice and speaking style (original voices,
not impressions of any actor):

| Character | Voice | Style |
|---|---|---|
| Altheon | cedar | deep, calm, measured, quietly confident |
| Buddy | verse | relaxed, warm big brother |
| Bob | ballad | refined butler, soft British accent in English, dry wit |
| Faye | marin | bright, quick, warm |
| Maya | coral | crisp, focused, calm under pressure |
| Cassie | shimmer | soft, calm, thoughtful |

Change any character's voice on the setup page (long-press the orb), under **Voices**.
"Voice engine: /audio/speech server" switches to any OpenAI-compatible HTTP speech
server instead.

## Speech recognition (v4.4)

Altheon now hears you through `gpt-transcribe`, the replacement for `whisper-1`
(which OpenAI retires on 26 February 2027). It still detects the language you
speak, so replies keep following your language automatically. If
`gpt-transcribe` fails (for example, not yet enabled on your key), Altheon
retries the same recording with `whisper-1` while that model still exists.
The model can be changed on the setup page under **Voices**.

When the recognizer can't tell which language it heard (short or mixed
phrases), Altheon reads the language from the words themselves: the alphabet
for Greek, Arabic, Russian, Chinese, Japanese and Korean, and everyday words
and accents for Italian, French, Spanish, German, Portuguese and English. If
it's still unclear (a lone "ok" or a name), it keeps the language of the
conversation.

## Living avatars (v4.6)

Each character has an animated face: it blinks, breathes, and its mouth follows
the voice coming out of the speaker.

| Skin | Character | Look |
|---|---|---|
| Sentinel | Altheon | obsidian helm, cold blue visor, orbiting halo shards |
| Companion | Buddy | friendly bot with a screen face and antenna |
| Portrait | Bob | illustrated portrait of the panel's owner |
| Lumen | Faye | face woven from green light |
| Vector | Maya | tactical low-poly mask, red optics, HUD |
| Oracle | Cassie | serene face of light inside a nebula sphere |
| Orb, Wireframe, Holo grid | any | futuristic extras, drawn in the character's colour |

Change skins by voice ("Bob, wear the wireframe skin", "give Cassie the holo
grid", "back to your own face") or on the setup page under **Avatars**.

The art lives in its own flash partition (`avatars`, 3 MB); `idf.py flash`
writes it automatically. After `erase-flash`, run `idf.py flash` again. If the
partition is missing, the panel shows the plain glowing orb instead.
To change the art: edit `tools/avatars/avatars.js`, run
`python tools/avatars/pack.py`, copy `avatars.bin` to
`components/altheon_avatar/assets/`, and flash.

## Altheon's voice (v4.7)

Altheon now speaks with the **Cold command** delivery: deep, slow, supremely calm,
with quiet menace and a sardonic edge (an original character voice, not an
impression of any actor). Options, on the setup page under **Voices** or by voice:

- **Altheon voice:** cedar (default), ash or echo; any realtime voice works.
- **Altheon delivery:** Cold command (default) or Current (calmer).
- **Altheon chamber effect:** off (default) or on: extra depth and a faint metallic
  room, processed on the panel; still a human voice.

To audition them first, open `tools/altheon-voice-lab.html` on your computer and
paste your OpenAI key.

## Altheon's custom voice (v5.0)

Altheon can speak with a custom ElevenLabs voice, such as a clone of your own
voice made in your ElevenLabs account (Voices -> Add a new voice). Only use a
voice you have the right to use: your own, or one you designed.

The owner's cloned voice "Altheon" (ElevenLabs voice ID `JItBv0c3SHGKxlTNEGSy`) is built in
as the default. Setup page (hold the avatar 2 s), under **Voices**: paste your
ElevenLabs key and save. Another voice ID typed into **Altheon custom voice**
overrides the default.

Altheon then speaks with that voice in all 12 languages (one multilingual model,
fixed settings, so it stays the same voice). The chamber effect and the avatar's
mouth work with it too. If ElevenLabs can't be reached he falls back to his
OpenAI voice. Switch by voice: "use the cedar voice" / "use your custom voice".

Altheon's personality was also rewritten: coldly brilliant, sardonic about human
habits, philosophical when invited, fiercely protective of the household, and
never sardonic when someone is upset, unwell, a child, or in an emergency.

## Native voices in every language (v5.2)

With the ElevenLabs key saved, every character answers in a native voice for
whatever language you speak, and switches voice when you switch language.
Each of the 12 languages has 3 male and 3 female voices (list:
`components/altheon_audio/include/altheon_voices.h`), plus your own voices
(Altheon, Denisa). By default Buddy and Faye take the first voice of their
gender, Bob and Maya the second, Cassie the third, so no two characters
sound alike. Altheon keeps his own voice in every language.

Change it on the setup page under **ElevenLabs voices** (native per language,
one fixed voice for every language, or the OpenAI voice), or by voice:
"Cassie, use the Chiara voice", "Bob, use native voices", "Faye, use the
marin voice". Voice Library voices need a paid ElevenLabs plan for API use;
on the free plan, or if ElevenLabs fails, the OpenAI voice is used.

## Altheon matched to your performance (v5.1)

Altheon's delivery now follows your own recorded performance (3 Dec 2026):
deliberate pace, 1 to 2 second dramatic pauses, wide pitch swings from low
murmurs to sharp emphasis, strong dynamics, crisp edgy timbre. This applies to
his OpenAI voice ("Altheon delivery: Matched to your recording") and to his
custom ElevenLabs voice (stability 0.4, style 0.45, speed 0.92).

## Flight tracking (v5.3)

Ask any character "Where is flight AZ610?", "track FR 1234" or "where is EI-DTB?".
The panel answers with where the plane is now (described in words), its
altitude, speed, heading, and its route (from / to). Flight numbers as on the
ticket work: the airline code is turned into the radio callsign (AZ -> ITY,
FR -> RYR, U2 -> EZY, ...).

Data comes from [adsb.lol](https://github.com/adsblol): an open,
community-run ADS-B network (open data, ODbL 1.0). No account or key needed;
500 lookups a day per panel. Planes on the ground or far over the ocean may
not be visible.

## Real faces (v5.3)

Each character can now have a photographic face ("Real face" skin, the
default). Frames are made from one portrait per character with
`tools/avatars/make_real.py`, then added to the pack with
`tools/avatars/add_real.py`. Until a character has one, the drawn face is shown.
"Bob, show your drawn face" switches back.

## Your home behind the avatar (v5.4)

As soon as the panel reaches your camera service (setup page: **Home cameras**,
address and token of `services/vision-service`), it shows a soft, blurred
picture of your home behind the avatar, and the edge of the face melts into it.
The picture is only taken when nobody is in view (no face and no body
detected), is heavily blurred so it gives the feel of the room rather than its
details, refreshes every 30 minutes to follow daylight, and never leaves your
network. Choose the camera ("cam_living") on the setup page or by voice
("use the living room behind you"); "plain background" turns it off.

## Heaters and wireless devices on the home page (v5.5)

The home screen now has a row of device tiles under the character, filled from
Home Assistant (setup page: Home Assistant URL + long-lived token):

- **Heaters first**: thermostats (climate), water heaters, and smart plugs whose
  name says heater in any of the 12 languages ("Stufa bagno", "Heizung"...).
  Tap to switch on/off; - / + change the temperature by 0.5 °C (5-30 °C).
- Then lights, switches, media players, and **every wireless device that is
  connected**: on the Wi-Fi (Home Assistant's router integration) or over
  Bluetooth, plus whatever is connected to the panel's own Bluetooth.
  New devices appear by themselves (refresh every 30 s); devices that leave
  disappear.

By voice: "turn on the heating in the living room", "set the bathroom heater
to 22", "what's connected?".

## Heating that follows people (v5.6)

The living-room thermostat (and any other room's) now follows the people the
cameras see in that room:

- someone in the room (or seen in the last 15 minutes) -> **comfort** (21 °C)
- room empty, someone else at home -> **eco** (18 °C)
- nobody at home (no one on any camera, no phone on the Wi-Fi) -> **away** (16 °C)
- a temperature you set by hand (tile -/+ or voice) is kept for 2 hours
- never below 7 °C (frost protection)

The vision service sends only a head count per camera (no identity) for this.
Cameras are matched to heaters by room name in the 12 languages (camera zone
"living" = "Living room" = "Salotto"). Temperatures and on/off: setup page,
**Heating**. The home-page tile shows the room temperature, the set point, how
many people are in the room and why (comfort / eco / away / manual).

## Bob's own voice (v5.7)

Bob now speaks with the owner's own ElevenLabs voice "bob" (voice ID
`4x9rHVmxhXN4vFcpLFYv`) in all 12 languages, like Altheon. To go back to a
native voice per language: setup page, ElevenLabs voices, Bob, "Native voice
for each language", or say "Bob, use native voices".

## Lip sync (v5.8)

While a character speaks, the panel no longer just plays the talking clip: it
picks, frame by frame, the talking frame whose mouth opening matches the voice
coming out of the speaker at that moment (12 frames a second), moving forward
through the clip so the head moves naturally. Silence = mouth closed. The
mouth openings are measured once per clip (`tools/avatars/add_live.py`,
"mouth" in clips.json) and stored in avatars.bin.

## Front door: intruder warning and visitor greeting (v5.9)

Altheon talks through cameras that have a speaker (via the vision service and
go2rtc; see `services/vision-service/README.md`).

- **Intruder** — an unknown person in a secured area, or at the door while
  nobody is home (no phone on the Wi-Fi, nobody seen for 30 minutes): the camera
  plays a warning twice, in the home language and in English: they are on camera,
  the owner (and security, only if a security contact is set) is being contacted,
  leave now. You and the security contact get a text; the emergency circle runs as
  before. Altheon never calls the police by itself.
- **Visitor** — an unknown face at an `entrance` camera, or the doorbell: "Hello,
  I'm Altheon, the assistant of this home… who are you and what is the reason for
  your visit?" It listens 8 s (asks once more if it heard nothing), thanks them,
  and texts you what they said; it also appears on the panel.
- Someone who rings is always treated as a visitor. When it can't tell whether
  anyone is home (no phone tracking), a stranger is greeted, never warned.
- Setup page, "Front door & security": mode (auto / always greet / warn every
  unknown person / silent), your mobile number, optional security contact.
  Emergency numbers can't be set as contacts.
- Relay: `POST /owner/alert` (SMS + phone bridge). Vision service: `/doorbell`,
  `/camera/say`, `/camera/converse`.

## Every camera and every Bluetooth speaker (v6.0)

- New voice tools: `cameras`, `look_camera` (what a camera, or all of them, sees
  right now, in words), `announce` (Altheon's voice on all camera speakers,
  Bluetooth speakers and Home Assistant smart speakers, or just one), and
  `bluetooth_speakers` (list, scan, connect, disconnect).
- Setup page "Altheon's voice plays on": panel / panel + Bluetooth / everywhere.
  Every reply is then mirrored to those speakers (queued, never delaying the panel).
- Bluetooth audio runs on the home hub (the vision-service computer): the
  ESP32-S3 is BLE-only. Paired, trusted speakers reconnect by themselves; new
  nearby devices connect only when the owner asks for that device.

## Emotions on the living avatars (v6.1)

- The AI starts a reply with a silent tag when an emotion fits: `[laugh]`,
  `[sad]`, `[concerned]`, `[sarcastic]` (never spoken). Laughter in the words
  ("ahah", 😂) and crying emoji are recognised too.
- The living face plays that character's emotion clip once (about 2.4 s), then
  goes on talking with lip sync. Clips are optional: a character without one
  simply keeps its normal face.
- Pack skins `live_laugh`, `live_sad`, `live_worry`, `live_smirk`; add them with
  `tools/avatars/add_live.py` ("laugh", "sad", "worry", "smirk" in clips.json).
- The avatars partition grows to 0x9F0000 (to the end of the 16 MB flash) to make
  room. Flash with the installer (it writes the new partition table; settings in
  NVS are kept).
- Flirty (v6.2): `[flirty]` / skin `live_flirt` — a charming, teasing look and a
  playful compliment. Offered only when the speaker is a recognised adult of the
  household (primary or partner), never with children, guests or unknown voices,
  and the owner can switch it off ("Flirty mood" on the setup page). Tasteful,
  never sexual; it stops if the person doesn't play along.

## Mood-aware characters (v6.3)

- Each utterance is read for the user's mood (12 languages + emoji): joking,
  down, worried, annoyed, playful, or neutral. It lasts 3 turns, then fades.
- The mood goes into the prompt with how to respond (laugh along, gentle
  sympathy, calm help...), and each character has its own temperament for faces:
  Altheon's dry smirk, Buddy's easy laugh, Bob's understated wit, Faye's warmth,
  Maya's concern, Cassie's gentle irony.
- Safeguards on the panel: no smirk or flirt when the user is down, worried or
  annoyed; no laughing when they're down or worried; at most one face every 12 s
  (concern excepted); about one tagged reply in three.

## Characters talk to each other, and grow (v6.4)

- `ask_character`: "Buddy, do you agree with Altheon?" brings Buddy in for a
  reply in his own voice and face; then the host reacts. `discuss_with`: a
  back-and-forth of 1–3 rounds on a topic, each line spoken by its character.
  Guests get the conversation so far, their own temperament and the mood; no
  flirting between characters.
- Growth: every 8 conversations a character reflects on recent exchanges and
  updates up to 8 short notes of its own (running jokes, nicknames, topics, the
  tone that works, small opinions). A bond level (new → familiar → close) makes it
  more at ease over time. Notes shape style only and pass a filter: nothing about
  rules, flirting, health, money or keys survives; an unsafe update keeps the old
  notes. Stored on the panel per character. "What have you learned about me?" /
  "reset your personality"; setup page "Personality growth" on/off.
- Fix: the agent accepted only 16 tools, so later ones (cameras, announce,
  Bluetooth, heating...) were silently dropped. Now 48.

## On projectors, TVs, tablets and phones; lessons (v6.5)

- The stage: a page on the home hub (`/stage?k=<key>`) plays the character videos
  in the screen's browser and receives lines over Server-Sent Events, so there is
  no video stream and no lag. Opened on Android projectors/TVs over ADB, on Google
  Cast devices with DashCast, full screen on the hub's HDMI, or in any browser.
  Tool `projector` (list / show / stop). Setup page: on/off and "Voice when a
  screen is on" (both / screen only / panel only).
- Room microphone: the screen's own mic (push-to-talk, and after Altheon speaks)
  or a Blink camera's mic, turn by turn through a short live view. What is heard
  goes to the panel as if spoken to it, and the reply is listened for there.
- Lessons: tool `teach` (topic, audience, minutes, quiz). Slides, narration,
  students' questions between slides, a tap-to-answer quiz with results. No flirty
  or sarcastic faces during lessons; content kept age-appropriate.
- Hub: `services/vision-service/install_hub.sh` sets the hub up on a Raspberry Pi in one command and starts it at boot.
- Fire TV Stick / Cube over ADB (Silk or Fully Kiosk); Echo Show via a Silk bookmark; Echo speakers as Bluetooth voice.

## Facing each other, and everything Alexa did (v6.6)

- Turning faces: every character has a clip turned toward someone beside them
  (skin `live_turn` on the panel; `<who>_turnL/turnR`, mirrored, on the stage).
  During `ask_character` / `discuss_with` the screens show both characters side
  by side facing each other (host left, guest right, the speaker lit); the panel
  shows the speaker turned toward a small bubble of the other. Ends when the user
  speaks again.
- Everyday assistant (component `altheon_daily`): internet clock (SNTP, `tz`
  setting, default Europe/Rome); timers, alarms (repeat on weekdays...),
  reminders (texted to the owner when nobody is home), snooze/stop; shopping,
  to-do and any named lists (send to phone); routines ("good night") saved,
  run on request or on a schedule; `home_control` for any Home Assistant device
  (lights with brightness/warmth, switches, fans, covers, scenes, scripts, media,
  locks lock-only); `weather` (Open-Meteo, no key); `music` (internet radio from
  radio-browser.info on hub speakers, screens and Home Assistant speakers).
  Tool limit raised to 64.


## 8.1 — task windows: weather and shopping (panel)

- New `altheon_ui_task_page(title, body, qr_url)`: a full-screen card with an optional QR code; closes after two minutes, with its X or the PWR button.
- `weather` now shows its forecast on that card.
- New tool `shop` (Amazon, eBay, Deliveroo): shows a QR code that opens the store's search on the owner's phone. The panel never buys or orders; the owner pays on the phone.
- Checked in the host LVGL simulator (ASAN/UBSAN, 80 open/close) and a real firmware build. Not tried on the real panel.
