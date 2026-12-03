# altheon_care

Medication reminders and wellbeing monitoring for elderly household members. **Assistive aid, not a medical device — it never diagnoses.**

## Medication reminders

The caregiver configures the label and schedule; Altheon reminds, waits for acknowledgement, re-reminds once, then alerts the caregiver if a dose looks missed. It never computes doses or gives medical advice.

```c
altheon_med_t m = { .id="bp_am", .person_id="nonna",
                   .label="morning blood-pressure pill",
                   .times={ 8*60 }, .n_times=1, .days_mask=0x7F };
altheon_care_add_med(&m);

// "I took it" (voice/touch):
altheon_care_ack_med("nonna");
```

Flow: at 08:00 → *"Reminder: it's time for your morning blood-pressure pill."* No ack in the window → gentle repeat → still none → caregiver gets *"Nonna may have missed their morning blood-pressure pill"* and a `MISSED_MED` signal is recorded.

## Wellbeing monitoring (observations, not diagnosis)

Other components and the agent feed in signals; Altheon watches for **patterns** and, when they cross a threshold, sends the caregiver a factual summary recommending a professional check. It never names a condition.

```c
altheon_care_note_signal("nonna", CARE_SIG_CONFUSION, "didn't recognize the kitchen");
// vision fall -> CARE_SIG_FALL; unanswered address -> CARE_SIG_NO_RESPONSE; etc.
```

Default thresholds in a 24h window: ≥2 missed meds, ≥3 confused responses, ≥3 no-responses, or ≥1 fall → one caregiver concern per window:

> "In the last 24h for Nonna: 2 missed meds, 3 confused responses, 0 no-response, 1 fall. This is an OBSERVATION, not a diagnosis — consider a check-up with their doctor."

## Why not auto-diagnosis

A device that diagnoses from behavior is unreliable in the cases that matter and is a regulated medical activity; clinical-trial registries and study abstracts are not diagnostic tools. This component instead surfaces **facts to humans** and defers every medical judgement to a clinician. For general health *questions*, let the agent answer with cited official sources and a "see a doctor" note — as information, never a verdict on the person.

## Wiring

```c
altheon_care_config_t cfg = { .ack_window_s=600, .window_hours=24,
    .speak=my_tts_speak, .alert=my_push_alert };
altheon_care_init(&cfg);
```

Acute events (an active fall or suspected cardiac event) still go through `altheon_emergency`; `altheon_care` handles the slower pattern picture and the daily medication routine.
