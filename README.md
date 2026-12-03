# Ultron — ESP32-S3 voice assistant firmware

## Install in one click (Windows)

Every time the code is pushed to GitHub, GitHub builds the firmware and publishes:

- **Web installer:** `https://<your-github-name>.github.io/<repo>/`. Open it in
  Chrome or Edge, plug the panel into its **USB TO UART** port, click
  **Install firmware**, pick the port, done.
- **Windows installer:** on the repo's **Releases** page, download
  `Ultron-Windows-Installer.zip`, unzip, plug in the panel, double-click
  **Install Ultron**.

Both keep your settings. One-time setup on GitHub: Settings -> Pages ->
Source: **GitHub Actions**. (Building by hand with ESP-IDF still works: see BUILD.md.)


Custom firmware for the ESP32-S3 Smart 86 Box (4" 480×480 touch display) running the **Ultron** assistant: always-listening, multi-agent, for a smart home with safety and security features.

Target: `esp32s3` · Framework: ESP-IDF v5.1+ · **Build & flash: see [BUILD.md](BUILD.md)**

## Architecture

```
            wake word ("Ultron"/"Buddy")
                     │
              ┌──────▼───────┐
              │ ultron_persona│  tone + skin + system prompt
              └──────┬───────┘
                     │ system prompt
              ┌──────▼───────┐        ┌───────────────┐
   mic ─────▶ │  agent / LLM  │ ─────▶ │  smart-home…  │ (your agents)
              └──────┬───────┘        └───────────────┘
                     │ commands
         ┌───────────┼───────────────┐
         ▼           ▼               ▼
 ┌─────────────┐ ┌──────────┐ ┌───────────────────┐
 │ultron_vision│ │ultron_   │ │  ultron_emergency │
 │ cameras +   │ │netguard  │ │  escalation +     │
 │ detectors   │ │ router   │ │  responder calls  │
 └──────┬──────┘ │ control  │ └─────────┬─────────┘
        │ confirmed          │           │ caregiver-first,
        │ detections         │           │ 112/118 fallback
        └────────────────────┴──────────▶┘
```

## Components

| Component | Does |
|-----------|------|
| **ultron_emergency** | Human-cancelable escalation (verify → countdown → caregiver → emergency fallback). Ultron **speaks to the dispatcher**, introduces itself as an AI agent, states incident + location. |
| **ultron_vision** | Registry of your cameras, known-person allowlist, debounces detections, forwards confirmed safety events to the emergency pipeline. Model inference is pluggable (ESP-DL or a server). |
| **ultron_persona** | Two wake words → two tones: **Ultron** (cold, precise) and **Buddy** (brotherly). Sets LLM system prompt, TTS voice, and avatar skin. Skin switcher included. |
| **ultron_netguard** | Pause devices on a schedule (bedtime) or command, unknown-device alerts, password breach checks. Router control via Home Assistant (universal) or direct backends. **Your own network only.** |
| **ultron_agent** | The brain: transcribed speech → cloud LLM with tool-calling → dispatches to your agents/tools → speaks the result. Persona sets the tone of every reply. |
| **ultron_ui** | LVGL on the 480×480 panel: avatar/skin, status, conversation, and a full-screen emergency overlay with a big Cancel button. Thread-safe command queue. |
| **ultron_comms** | Your own WhatsApp / Instagram / email / phone, via official APIs or a companion-phone bridge. Contacts + calling. Confirm-before-send gate. |
| **ultron_care** | Medication reminders and wellbeing **monitoring** for elders — flags concerning patterns to caregivers. Assistive aid; never diagnoses. |
| **ultron_audio** | Mic → STT → agent and text → TTS → speaker (I2S + cloud providers). Codec bring-up is BSP. |
| **ultron_net** | Portable connectivity: joins any Wi-Fi, survives hotel captive portals, stays reachable anywhere via an outbound relay link. On-screen pairing. |
| **ultron_bt** | Bluetooth audio out to headphones / speakers / car (via an external A2DP module — the S3 is BLE-only). Voice-connect, auto-reconnect. |
| **ultron_glasses** | BLE link to AR/HUD smart glasses: tap/gesture/dictation in, caption text out to the lens. |
| **ultron_bsp** | Board bring-up: ST7701S panel, GT911 touch, LVGL, ES8311 codec. Called first in `app_main`. |

Each component has its own README. `main/ultron_main.c` wires them all together; **[BUILD.md](BUILD.md)** has the compile/flash steps.

## Off-board services

| Folder | What it is |
|--------|-----------|
| `services/relay/` | The cloud hub. Every client connects outbound to it, so Ultron works from anywhere with **no port-forwarding**. Brokers device ↔ phones ↔ home-agent. |
| `services/home-agent/` | Runs **at home**; lets a remote Ultron control the home LAN (router, cameras, Home Assistant) via the relay. |
| `services/vision-service/` | Face recognition + fall/intruder detection on your RTSP cameras; `ultron_detector_server` polls it. Runs on a mini-PC/Pi. |
| `companion-app/` | Phone bridge — **Android** and **iOS** (one-tap pairing) — so Ultron calls/messages through your phone's own apps. |

## Portable operation (install anywhere, control home)

```
   [Hotel / hotspot]                 [Cloud]                 [Home]
   Ultron device  ──outbound──▶  services/relay  ◀──outbound──  home-agent ──▶ HA / router / cameras
   phone (iOS/Android) ─────────────▶ │                               
```

Nothing at home or on the device needs a public IP or open ports — all three connect *out* to the relay. Put a camera feed or Home Assistant on a VPN/Nabu Casa too, and Ultron can reach them directly as well.

## What you still provide (platform code)

- TTS + speaker pipeline, mic capture, and the LVGL display/touch driver bring-up (ST7701S RGB + GT911) that `ultron_ui` draws onto.
- The vision/ML detector (ESP-DL on-device, or a server that watches your RTSP cameras).
- Custom WakeNet models for "Ultron" / "Buddy".
- An LLM API key/endpoint for `ultron_agent`, and any extra smart-home / IoT / calculation tools you register.
- For `ultron_comms`: your Meta tokens and/or the companion-phone bridge app.

## Safety & scope (read this)

- **Emergency calling is an assistive aid, not a medical/security device.** Keep `allow_direct_emergency_dial = false` and `test_mode = true` until the whole chain is proven; a human caregiver is alerted first. Check local rules on automated emergency calls.
- **Network agent is defensive and local only** — no deauth, no cracking, no third-party networks. It manages your own devices through your own router.
- **Cameras**: only devices you register. No pulling arbitrary cameras.
- **Messaging is your own accounts**, via official APIs or your phone's real apps. Automating a *personal* WhatsApp with unofficial libraries breaks its terms — the companion-phone bridge is the clean path. Outbound sends pass a confirm gate. Keep all tokens in NVS/secure storage.
- **Ultron persona/skins are original art**, not the Marvel character.

## Still yours to provide (BSP / models)

- The LVGL panel + touch driver (ST7701S + GT911) and the audio codec bring-up (ES8311).
- Custom WakeNet models for "Ultron" / "Buddy".
- A real fall/pose model in the vision service (the included one is a heuristic placeholder).
