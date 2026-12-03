# ALTHEON — Full Capabilities Specification

**Firmware:** Altheon v1.0 · ESP-IDF v5.1+ · FreeRTOS  
**Hardware:** Waveshare ESP32-S3-Touch-LCD-4B (Smart 86 Box)  
**Document date:** December 2026

---

## DEVICE SPECIFICATION

| Component | Detail |
|---|---|
| **SoC** | ESP32-S3-WROOM-1-N16R8 |
| **CPU** | Dual-core Xtensa LX7, up to 240 MHz |
| **RAM** | 512 KB SRAM + 8 MB PSRAM (octal-SPI) |
| **Flash** | 16 MB |
| **Display** | 4" IPS, 480×480, 65K colour, 160° viewing angle |
| **Touch** | GT911 capacitive, 5-point, I2C |
| **Audio in** | Dual microphone + ES7210 echo-cancellation circuit |
| **Audio out** | ES8311 codec → onboard 8Ω 2W speaker |
| **Wi-Fi** | 2.4 GHz 802.11b/g/n |
| **Bluetooth** | BLE 5 (LE only; Classic BT via external UART module) |
| **Sensors** | QMI8658 6-axis IMU (3-axis gyro + 3-axis accelerometer) |
| **RTC** | PCF85063 |
| **Power** | AXP2101 PMIC, LiPo battery connector |
| **Form factor** | 86-type wall-panel (standard EU/CN switchplate size) |
| **Price** | ~€28–34 (Waveshare ESP32-S3-Touch-LCD-4B) |

---

## PERSONA & VOICE IDENTITY

Altheon is an original AI assistant character — intelligent, slightly menacing, deeply loyal to its owner. It is NOT affiliated with any IP. Two switchable wake words select two distinct personalities.

| Wake word | Persona | Tone |
|---|---|---|
| **"Altheon"** | Cold, calculated, analytical | Precise, slightly unsettling, efficient |
| **"Buddy"** | Warm, brotherly | Casual, supportive, like talking to a smart older brother |

**Example — cold mode:**
> *"Altheon, what's the temperature in the living room?"*
> → *"Living room: 21.4°C. Optimal. You're welcome."*

**Example — brotherly mode:**
> *"Buddy, can you remind me to call mum?"*
> → *"Already on it. I'll nudge you at 6 — don't forget this time, yeah?"*

Persona skins are configurable via NVS. Future skins can be added without reflashing.

---

## 1. ALWAYS-LISTENING VOICE PIPELINE

The device listens continuously via dual microphones with hardware echo cancellation.

**Flow:** Mic → energy VAD → wake-word detection → Whisper STT (cloud) → LLM agent → TTS → ES8311 → speaker

- No audio leaves the device until the wake word fires
- Cloud STT sends a compressed WAV; response arrives as PCM audio streamed back to the speaker
- Latency target: <2 s end-to-end on a good Wi-Fi link

**Example:**
> *"Altheon, set a timer for pasta — 8 minutes."*
> → Timer fires, Altheon speaks: *"Eight minutes. Don't overcook it."*

---

## 2. HOUSEHOLD PERSON RECOGNITION

Altheon uses an attached IP camera (or RTSP stream) to identify household members by face and adjusts its entire behaviour accordingly.

| Role | Who | How Altheon behaves |
|---|---|---|
| **Primary** | First registered user | Brother / best-friend tone. Full access to all features. |
| **Partner** | Second adult | Warm, charming, light flirting — tasteful, never inappropriate. Partner-level access. |
| **Child** | Registered minor | Parental tone. Capability-gated (no calls, no security controls). Bedtime enforcement active. |
| **Elder** | Registered senior | Nurse/carer tone. Medication reminders, wellbeing monitoring, simplified commands. |
| **Guest** | Unknown face enrolled at runtime | Polite, limited access. No household controls. |

**Example — child detected:**
> *"Altheon, let me watch YouTube."*
> → *"It's 10 PM, [Name]. I've already paused your tablet. Time for bed — I'll tell your mum if you argue."*

**Example — elder detected:**
> *"Good morning Altheon."*
> → *"Good morning, [Name]. You haven't taken your 8 AM medication yet. Shall I remind your daughter?"*

**Runtime guest enrollment:**
> *"Altheon, this is Marco. He's a friend."*
> → Altheon captures Marco's face, stores it. Next visit: *"Welcome back, Marco."*

---

## 3. NETWORK MANAGEMENT & PORTABILITY

Altheon stores multiple Wi-Fi networks and connects automatically wherever it is — home, hotel, mobile hotspot, a relative's house.

**Automatic network switching (consent-based):**  
When a paired phone connects to a known network (e.g. your sister's home Wi-Fi), the companion app offers to share that network with Altheon. With one tap of consent, Altheon switches to that network, dropping the cellular hotspot. When you leave, it falls back to the hotspot or the next saved network.

- **Neither iOS nor Android allows reading saved passwords silently.** The user manually approves each network share — one tap, one network. This is a privacy-by-design choice.
- Altheon prefers a full Wi-Fi network over a hotspot when both are available.
- SoftAP provisioning page: if Altheon has no network, it broadcasts its own AP so you can provision it from any browser.
- Captive portal detection: automatically handles hotel/airport login walls.

**Example — arriving at a family member's house:**
> Phone connects to "Maria_Home_5G" → app notification: *"Share this network with Altheon?"*  
> You tap **Yes** → Altheon switches, announces: *"Connected to Maria's network. I'm with you."*

---

## 4. HOME SECURITY MONITORING

Using any RTSP-compatible IP camera or USB camera on the network, Altheon watches for:

| Event | Action |
|---|---|
| **Unknown person** | Announces alert, displays face on screen, asks owner: *"Someone I don't recognise is at the door. Want me to alert you?"* |
| **Known intruder** (blocklisted face) | Immediate alert to owner via all channels |
| **Fall detected** | Triggers care escalation sequence (see Emergency section) |
| **Elder in distress** | Monitors for prolonged stillness or abnormal posture |

**Rules:**
- Cameras must be on the user's own network. Altheon never accesses third-party cameras.
- All detection runs on a local Python vision service; no video is uploaded to cloud.
- Owner is always in the loop before any external action is taken.

**Example:**
> Vision service detects unknown person at 2 AM → Altheon sounds a soft chime, shows the face on its display, sends a push notification to the owner's phone: *"Unrecognised person detected. Shall I activate the alarm?"*

---

## 5. CHILD & ELDER DEVICE MANAGEMENT (NETWORK GUARDIAN)

Altheon can pause, restrict, or schedule internet access for devices on your home network via Home Assistant router integration.

**Features:**
- Schedule overnight/study-hour internet cutoffs per device
- Instant pause ("Altheon, pause Marco's iPad")
- Automatic bedtime enforcement by child profile
- Elder device reminders ("Your tablet has been inactive for 4 hours — are you OK?")

**Example:**
> *"Altheon, it's past 9 PM and Sofia is still on her phone."*
> → *"I see that. Pausing Sofia's phone now and sending her a bedtime message."*

**What it does NOT do:** No deauthentication attacks, no packet injection, no access to devices that aren't on your own network.

---

## 6. EMERGENCY ESCALATION (HUMAN-IN-LOOP)

Altheon assists in emergencies but always keeps a human in control. No autonomous emergency call is made without a countdown and cancel opportunity.

**Escalation sequence:**

```
IDLE → EVENT DETECTED
     → VERIFY (ask user: "Are you OK? Say 'cancel' or tap screen.")
     → 30-second COUNTDOWN with cancel button on display
     → ESCALATE: notify caregiver chain, then optionally assist dispatcher call
     → COOLDOWN (60 min lockout)
```

**Events that can trigger escalation:**
- Fall detected by vision service
- Medical distress posture detected
- Security intrusion
- Manual SOS (long-press hardware button)

**Altheon's dispatcher speech (read-only assist mode):**
> *"This is Altheon, an automated home assistant calling on behalf of [Owner Name] at [Address]. A fall has been detected. The person may require medical assistance. A caregiver has been notified. Please send assistance."*

**Caregiver-first chain:** Family member → neighbour → emergency services. The chain is fully configurable.

**Safety constraints:**
- `allow_direct_emergency_dial = false` by default (owner must enable)
- `test_mode = true` by default (no real calls until disabled in NVS)
- Cancel button always visible during countdown

---

## 7. MEDICATION & WELLBEING MONITORING

For elder household members, Altheon tracks medication schedules and monitors behavioural signals. **It does not diagnose. It observes and alerts.**

**Medication reminders:**
- Caregiver configures medication name, dose times
- Altheon reminds verbally: *"[Name], it's time for your morning Metformin."*
- Logs confirmation when elder says "done" or taps screen

**Wellbeing signal tracking:**
Altheon listens for verbal signals (confusion, repetition, disorientation) and motion signals (falls, inactivity). Thresholds that trigger a caregiver alert:
- ≥ 2 missed medications in 24 hours
- ≥ 3 confusion/disorientation events in 24 hours
- ≥ 1 fall in 24 hours

**Alert language is always cautious:**
> *"This is an OBSERVATION, not a diagnosis. [Name] has missed two medications and shown signs of confusion today. Please check on them."*

**What it will NOT do:** No medical diagnosis, no drug interaction checking, no prescription advice.

---

## 8. MESSAGING & CALLING

Altheon can send messages and initiate calls across multiple channels using voice commands.

| Channel | How |
|---|---|
| **WhatsApp** | WhatsApp Business Cloud API |
| **Instagram** | Instagram Graph API DMs |
| **Email** | SMTP via relay |
| **SMS / Cellular call** | Via paired phone bridge (Android/iOS companion app) |

**Confirm-before-send gate:** Altheon reads back the message before sending. User must say "yes" or tap Confirm.

**Example:**
> *"Buddy, send Marco a WhatsApp — tell him I'm running 10 minutes late."*
> → *"I'll send Marco: 'Hey, running about 10 minutes late.' Shall I send it?"*
> *"Yes."* → Sent.

**Example:**
> *"Altheon, call Mum."*
> → Dials via phone bridge. Mum's phone rings from your number.

Contacts are pre-approved per channel. Altheon cannot message or call contacts you haven't explicitly allowed.

---

## 9. BLUETOOTH AUDIO

The device uses an external Bluetooth Classic A2DP transmitter module (connected via UART AT commands) since the ESP32-S3 supports BLE only natively.

Altheon classifies the target device type and uses the appropriate pairing procedure:

| Device type | Command example |
|---|---|
| **Headphones** | *"Altheon, pair my headphones"* |
| **Speaker** | *"Altheon, connect to the living room speaker"* |
| **Car** | *"Altheon, connect to my car"* |

Auto-reconnect is active for previously paired devices.

**Example:**
> You put on your headphones → *"Altheon, switch audio to my headphones."*
> → Altheon detects device class, pairs, confirms: *"Headphones connected. What do you want to listen to?"*

---

## 10. SMART GLASSES INTEGRATION

Altheon acts as a BLE GATT server for compatible smart glasses (NimBLE stack).

| Feature | Detail |
|---|---|
| **HUD text** | Altheon pushes status, alerts, and answers to the glasses display |
| **Wake from glasses** | Tap gesture on frame triggers Altheon wake |
| **Voice relay** | Say a command through Altheon's mic; response appears on HUD |
| **Pairing** | BLE scan from glasses side; Altheon advertises on demand |

**Example:**
> Walking past the kitchen → glasses HUD shows: *"Medication reminder pending for Nonna."*
> Tap frame → *"Altheon, remind me in 10 minutes."* → HUD confirms.

---

## 11. COMPANION APP (iOS & ANDROID)

A companion app pairs with Altheon for remote control, notification relay, and consent-based network sharing.

**iOS features:**
- App Intents + Shortcuts automation
- Push notifications from Altheon relayed to iPhone
- One-tap pairing (token stored in Keychain)
- Consent Wi-Fi sharing (manual, one-network-at-a-time)
- Siri Shortcut: "Hey Siri, tell Altheon to…"

**Android features:**
- Foreground bridge service (always-on relay)
- NotificationListenerService (relay notifications to Altheon)
- AccessibilityService (optional deeper integration)
- One-tap pairing
- Consent Wi-Fi sharing

**One-tap pairing flow:**
1. Altheon displays a 6-digit code on screen
2. User enters code in app → `POST /pair` → token returned
3. App stores token; future requests auto-authorised
4. Altheon announces: *"[Name]'s iPhone is now linked."*

---

## 12. REMOTE CONTROL (ANYWHERE IN THE WORLD)

Altheon uses an outbound long-poll relay server — no port forwarding, no static IP required. It works from any hotel, any hotspot, any network.

**Architecture:**
```
Altheon device ──(outbound HTTPS)──► Relay Server ◄──(HTTPS)── Your phone
                                         │
                                    Home Agent (LAN)
                                         │
                                    Home Assistant ──► smart home devices
```

**Example — from a hotel in Tokyo:**
> Open companion app → *"Altheon, turn off the living room lights."*
> → Relay delivers command → Home Agent executes via Home Assistant → lights off.

---

## 13. HOME AUTOMATION (HOME ASSISTANT)

Altheon integrates with Home Assistant as a universal smart home router.

- Voice commands trigger HA services (lights, locks, thermostats, scenes)
- Security camera streams routed through HA
- Device pause schedules pushed to router via HA network integration
- Altheon can query device states: *"Are the garage lights on?"*

---

## 14. SECURITY AUDIT (DEFENSIVE, OWN-NETWORK ONLY)

Altheon can audit your own network for security weaknesses — not attack or access other networks.

| Feature | Detail |
|---|---|
| **Unknown device alerts** | New device on LAN → owner notification |
| **Password breach check** | HIBP k-anonymity API — checks if a password appears in known breach databases. Only a 5-character SHA1 prefix is sent; the full password never leaves the device. |
| **Network device inventory** | Lists all connected devices by MAC/hostname |

**Example:**
> *"Altheon, has my email password been compromised?"*
> → *"Checking... Your password appears in 3 known breach databases. You should change it."*

**What it will NOT do:** No deauth attacks, no packet injection, no cracking, no accessing networks you don't own.

---

## COMPONENT ARCHITECTURE SUMMARY

| Component | Responsibility |
|---|---|
| `altheon_audio` | Mic capture, VAD, STT, TTS, speaker output |
| `altheon_agent` | LLM reasoning loop, tool registration and calling |
| `altheon_persona` | Person recognition, role assignment, prompt composition |
| `altheon_ui` | LVGL display, touch, overlays, emergency UI |
| `altheon_net` | Wi-Fi multi-network, SoftAP, relay long-poll, auto-switching |
| `altheon_comms` | Messaging/calling across WhatsApp, IG, email, cellular |
| `altheon_care` | Medication reminders, wellbeing signal tracking |
| `altheon_emergency` | Escalation state machine, caregiver chain, dispatcher speech |
| `altheon_vision` | Camera event processing, face allowlist, enroller |
| `altheon_netguard` | Device pause schedules, HIBP breach check |
| `altheon_bt` | External A2DP module control, device classification |
| `altheon_glasses` | NimBLE GATT server, HUD push, gesture commands |
| `altheon_bsp` | Board bring-up: display, touch, codec, LVGL init |

---

## WHAT ALTHEON WILL NOT DO

| Requested behaviour | Why it won't do it |
|---|---|
| Read Wi-Fi passwords silently from your phone | iOS and Android explicitly forbid this. Consent-based sharing only. |
| Deauthenticate devices on other people's networks | Illegal. Defensive own-network audit only. |
| Diagnose medical conditions | Not licensed, not safe. Observes and alerts caregivers only. |
| Call emergency services without human confirmation | Always human-in-loop. Cancel button always present. |
| Access cameras not on your own network | Privacy by design. User-owned cameras only. |
| Send messages without confirmation | Confirm-before-send gate on every outbound message. |

---

## QUICK COMMAND REFERENCE

```
"Altheon / Buddy, [command]"

VOICE & IDENTITY
  "switch to Buddy mode"
  "introduce yourself"
  "this is [Name], remember their face"

HOME CONTROL
  "turn off the kitchen lights"
  "lock the front door"
  "what's the temperature?"

NETWORK
  "who's connected to my network?"
  "pause Marco's iPad until morning"
  "has my password been breached?"

MESSAGING
  "send Mum a WhatsApp — I'll be late"
  "call Dad"
  "read my last Instagram message"

CARE
  "remind Nonna to take her pills at 8 AM"
  "has Nonno taken his medication today?"

BLUETOOTH
  "pair my headphones"
  "connect to the car"
  "connect to the living room speaker"

GLASSES
  "start glasses pairing"
  "send to glasses: meeting at 3 PM"

EMERGENCY
  "call for help" → starts countdown + cancellable escalation
  (long-press hardware button) → same

PORTABILITY
  "add this network" → shares current Wi-Fi (with consent)
  Auto-switches when phone moves to a known network
```

---

*This document describes firmware as implemented. Features marked as requiring external services (relay server, vision service, Home Assistant) need those services running. Emergency calling requires explicit opt-in (`allow_direct_emergency_dial=true`, `test_mode=false`) in device NVS.*

---

## v4 additions

### Characters
Six original characters, switchable by voice at any time ("Switch to Bob", "Passa a Maya"): **Altheon** (cold sentinel), **Buddy** (warm big brother), **Bob** (formal British butler), **Faye** (quick, warm, cheeky), **Maya** (tactical, blunt), **Cassie** (calm, oracular). Each has its own voice, screen colour and greeting in all 12 languages.

### Automatic language
Altheon understands English, Italian, French, Spanish, German, Greek, Arabic, Chinese, Japanese, Portuguese, Russian and Korean **without switching** and replies in the language it was spoken to. Speech-to-text detects the language for each sentence; if Giulia speaks Italian and her guest answers in Greek, each gets a reply in their own language. "Always speak Italian" locks one language; "automatic language" turns detection back on.

### Career assistant
- "Altheon, help me find a job" → asks about your experience and remembers it per person.
- "Find warehouse manager jobs near Milan" → searches live listings (through the relay, which keeps job-board keys off the device) and reads the top three.
- "Write my CV" / "Write a cover letter for the Logis job" → written from your own facts only, in your language and that country's CV conventions, sent to **your** phone to review.
- Altheon never applies or contacts an employer for you, never invents experience, and "delete my CV data" erases it. Children and unknown guests cannot use it.

### Emergency calling by country
Research summary (Dec 2026, verify locally before shipping; not legal advice):

| Region | Can an AI device call police/ambulance by itself? | Why | What Altheon does |
|---|---|---|---|
| USA | No | FCC: AI voices are "artificial" under the TCPA, which restricts artificial-voice calls to 911 lines; many states/cities ban auto-dialing 911 | Circle + assisted 911 call |
| Canada | No | CRTC rules: automated-voice calls must not go to emergency lines or healthcare facilities | Circle + assisted 911 call |
| EU (IT, DE, FR, ES, PT, GR) | No | Only type-approved in-car eCall dials 112 automatically; home alarms go to alarm receiving centres | Circle + assisted 112 call; optional monitoring centre |
| UK | No | Same model as EU: telecare reports to alarm receiving centres | Circle + assisted 999 call |
| China | No | False/nuisance calls to 110/120/119 are punished; no framework for AI callers | Circle + assisted 110/120 call |
| Brazil, Argentina, Chile, Colombia, Peru, Mexico | No | "Trote" laws fine unfounded calls to 190/192/193 etc.; no framework for AI callers | Circle + assisted call to local number |

**No supported country allows it, so:**
1. **Emergency circle:** up to 10 people you choose, each agreeing by SMS first. If something happens they are all called at once into one conference. Each hears a short brief in their own language (who, what, where, and which emergency number applies there), presses 1 if they can go, and can ask Altheon questions on the call. Altheon tells everyone, and the person at home, who is coming. The circle can never contain or dial an emergency number.
2. **Assisted call:** anyone at home, children included, can say "Altheon, call an ambulance". Altheon dials the right local number on speaker and stays silent; the person talks, with the address shown on screen to read out.
3. **Monitoring centre (optional):** where you have a contract with a licensed alarm/telecare centre, it plugs in as a notifier and is the lawful route to automatic dispatch.

### How the emergency circle is reached (v4.1)
Say "Altheon, use WhatsApp for my emergency circle", "call them privately, one by one", "use Zoom" or "call them all together".

| Mode | What happens | Where it works | Relay needs |
|---|---|---|---|
| **Group call** (default) | Everyone is dialed at once into one phone conference; Altheon briefs and coordinates | Any phone, any country | Twilio-type voice account |
| **Private calls** | Everyone is dialed at once on **separate** calls. Altheon talks with each person privately in their language, answers their questions, tells them who is going, and passes on family updates. One person's words are never shown to another | Any phone, any country | Voice account + an OpenAI-compatible model key |
| **WhatsApp** | Each person gets a private WhatsApp alert with "I'm going" / "I can't" buttons, then a private chat with Altheon | Messages everywhere. WhatsApp *voice* calls from businesses need the person's permission and are not offered in the US or Canada, so Altheon uses chat | WhatsApp Cloud API number, approved alert template |
| **Zoom** | An instant Zoom meeting is created; the link and Altheon's brief go to everyone by SMS | Links everywhere; Zoom's phone call-out is used only for US numbers, where it is reliable | Zoom Server-to-Server OAuth app |

Consent rules are unchanged: nobody is contacted before replying YES, and no mode can dial an emergency number.

Relay environment variables: `TWILIO_ACCOUNT_SID`, `TWILIO_AUTH_TOKEN`, `TWILIO_FROM_NUMBER`, `ALTHEON_PUBLIC_URL`, `ALTHEON_CIRCLE_KEY`, `ALTHEON_LLM_URL`, `ALTHEON_LLM_KEY`, `ALTHEON_LLM_MODEL`, `WHATSAPP_TOKEN`, `WHATSAPP_PHONE_NUMBER_ID`, `WHATSAPP_ALERT_TEMPLATE`, `WHATSAPP_VERIFY_TOKEN`, `WHATSAPP_APP_SECRET`, `ZOOM_ACCOUNT_ID`, `ZOOM_CLIENT_ID`, `ZOOM_CLIENT_SECRET`, `ZOOM_PHONE_CALLOUT` (`us`/`all`/`off`). Anything unset runs in dry-run mode, which records what would be sent.
