# altheon_emergency

Safety / emergency escalation pipeline for the Altheon panel. **Assistive aid, not a certified medical or security device.**

## What it does

Vision/sensor agents report detections (fall, suspected medical event, intruder, distress, assistance request). The pipeline runs each through a human-cancelable escalation and, if needed, alerts a caregiver first and dials emergency services only as a guarded fallback.

```
DETECT ─▶ VERIFY (cancelable) ─▶ COUNTDOWN (cancelable) ─▶ ESCALATE ─▶ COOLDOWN
                                                              │
                                   caregiver notified first ──┤
                                   no human ACK ──▶ dial 112/118/113/115
```

## Why it's built this way (false-positive containment)

- **VERIFY window** — Altheon announces and waits; a voice "I'm fine" or a tap cancels.
- **COUNTDOWN** — final cancelable stage with spoken "calling in 5… 4…".
- **Confidence gate** — each event type has a minimum confidence.
- **Caregiver-first** — a human you trust is alerted before any 112 call; if they acknowledge, the emergency call is suppressed.
- **Rate limit + cooldown** — caps escalations/hour and mutes repeats.
- **Direct-dial is opt-in** — `allow_direct_emergency_dial` defaults off.
- **Intruder never auto-dials police** — it alerts you; you escalate by confirming.

## Example wiring

```c
#include "altheon_emergency.h"
#include "altheon_notifiers.h"

static caregiver_cfg_t cg = {
    .alert_url  = "https://your-backend.example/altheon/alert",
    .ack_url    = "https://your-backend.example/altheon/ack",
    .ack_wait_s = 30,
};
static cellular_cfg_t cell = {
    .uart = UART_NUM_1, .tx_gpio = 17, .rx_gpio = 18, .baud = 115200,
    .test_mode = true,                 // keep true until fully tested!
    .test_number = "+39XXXXXXXXXX",    // your own phone for testing
    .location_text = "Via Example 1, Milano",
    .owner_name = "Marco",
    .speak_to_call = my_tts_to_call,   // one-way: Altheon speaks to the dispatcher
    // .converse = my_live_bridge,     // optional two-way: STT->LLM->TTS
    .audio_ctx = &my_audio,
};

altheon_emergency_config_t cfg = {
    .numbers = ALTHEON_REGION_IT,       // 112 / 118 / 113 / 115
    .allow_direct_emergency_dial = false, // flip on only after real testing
    .caregiver_ack_wait_s = 30,
    .max_escalations_per_hour = 4,
    .cooldown_s = 120,
    .hooks = {
        .speak = my_tts_speak,         // your Altheon TTS
        .ui_update = my_ui_update,     // your 480x480 LVGL screen
        .local_alarm = my_siren,
    },
};
altheon_emergency_init(&cfg);

altheon_notifier_t a = altheon_make_caregiver_notifier(&cg);
altheon_notifier_t b = altheon_make_cellular_notifier(&cell);
altheon_emergency_add_notifier(&a);
altheon_emergency_add_notifier(&b);

// From a vision agent:
altheon_detection_t d = { .type = ALTHEON_EVT_FALL_DETECTED,
                         .confidence = 0.91f, .source = "cam_living",
                         .detail = "person down near sofa, not moving" };
altheon_emergency_report(&d);

// From voice/touch:
altheon_emergency_cancel();   // "I'm fine"
altheon_emergency_confirm();  // "call now"
```

## Speaking to the responder

Once a real emergency call connects, Altheon introduces itself and states the incident. Example (intruder → police):

> "This is Altheon, an automated home assistant calling on behalf of Marco at Via Roma 10, Milano. A possible intruder has been detected on the property. Please dispatch police. … I am an AI agent and can repeat this information, or stay on the line to connect you with the resident."

Two ways to put Altheon's voice on the call:

- **One-way (`speak_to_call`)** — default, reliable. Altheon plays the spoken script (your TTS → module audio) and repeats it once. Good for stating the address and request clearly.
- **Two-way (`converse`)** — advanced. You route the call's downlink audio through STT → the Altheon LLM → TTS, so Altheon can answer the dispatcher's questions live. Requires the cellular module's audio to be tapped into a codec.

The script always: identifies Altheon as automated, gives the **location**, names the service, and offers to connect the resident. Dispatchers need the address first — keep it accurate.

## Before enabling real emergency dialing

- Test the whole chain with `test_mode = true` and your own number.
- Confirm local rules on automated emergency calls (they vary by country).
- Verify SIM has voice minutes and signal; record a short, factual message with the installation address.
- Keep a caregiver in the chain — a human should almost always be the first responder.

## Not included here (next modules)

- The vision/ML detectors that produce detections (fall/medical/intruder recognition).
- The TTS, LVGL UI, and router/network agent — separate components.
