// altheon_care.h — medication reminders + wellbeing monitoring for elders.
//
// SCOPE & SAFETY
// -------------
// This is an ASSISTIVE AID, not a medical device. It does TWO things:
//  1. Medication reminders — speaks a caregiver-configured reminder at set
//     times, waits for acknowledgement, and alerts the caregiver if a dose
//     looks missed. It never calculates doses or gives medical advice; the
//     caregiver sets the schedule and the reminder text.
//  2. Wellbeing monitoring — tracks concerning PATTERNS (missed meds, confused
//     or absent responses, falls) and, when they cross a threshold, sends the
//     caregiver a FACTUAL summary recommending a professional check.
//
// It deliberately does NOT diagnose. It reports observations to humans and
// defers every medical judgement to a clinician. Do not use it as a substitute
// for medical care or supervision.

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef ALTHEON_CARE_MAX_MEDS
#define ALTHEON_CARE_MAX_MEDS 24
#endif
#ifndef ALTHEON_CARE_MAX_TIMES
#define ALTHEON_CARE_MAX_TIMES 6
#endif

// A medication reminder (the caregiver configures label + schedule).
typedef struct {
    char     id[16];
    char     person_id[24];               // who it's for (matches persona member)
    char     label[48];                   // e.g. "morning blood-pressure pill"
    uint16_t times[ALTHEON_CARE_MAX_TIMES];// minutes-of-day (e.g. 8*60=480)
    int      n_times;
    uint8_t  days_mask;                   // bit0=Sun..bit6=Sat (0x7F = every day)
} altheon_med_t;

// Wellbeing signals fed in by other components / the agent.
typedef enum {
    CARE_SIG_MISSED_MED = 0,
    CARE_SIG_NO_RESPONSE,  // addressed but didn't answer
    CARE_SIG_CONFUSION,    // agent judged a reply disoriented/confused
    CARE_SIG_NO_ACTIVITY,  // no interaction/movement for a long time
    CARE_SIG_FALL,         // from vision
    CARE_SIG_DISTRESS,
    CARE_SIG_MAX
} altheon_care_signal_t;

typedef struct {
    uint16_t ack_window_s;   // time to take meds before re-reminding/escalating
    uint16_t window_hours;   // rolling window for wellbeing patterns (e.g. 24)
    void (*speak)(const char *text, void *ctx);
    void (*alert)(const char *title, const char *body, void *ctx); // caregiver
    void *ctx;
} altheon_care_config_t;

esp_err_t altheon_care_init(const altheon_care_config_t *cfg);
esp_err_t altheon_care_add_med(const altheon_med_t *med);

// The person confirmed they took their medication ("I took it" / tap).
void altheon_care_ack_med(const char *person_id);

// Record a wellbeing signal. Crossing thresholds raises a caregiver concern —
// a factual summary, explicitly NOT a diagnosis.
void altheon_care_note_signal(const char *person_id, altheon_care_signal_t sig,
                             const char *detail);

#ifdef __cplusplus
}
#endif
