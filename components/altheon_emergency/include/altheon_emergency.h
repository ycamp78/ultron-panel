// altheon_emergency.h — Safety / emergency escalation pipeline for Altheon.
//
// SAFETY NOTICE
// -------------
// This is an ASSISTIVE AID, not a certified medical or security device.
// Vision/ML detections are probabilistic and WILL produce false positives
// and false negatives. The pipeline is therefore built around:
//   1. a human-cancelable VERIFY window,
//   2. a human-cancelable COUNTDOWN,
//   3. caregiver-first notification, and
//   4. an emergency circle of up to 10 chosen people (altheon_circle), and
//   5. emergency services ONLY when a person present asks — Altheon dials on
//      speaker and the person talks. No region we ship to allows an AI to call
//      police/ambulance by itself (see altheon_region.h).
// Do not rely on it as the sole safeguard for a vulnerable person.

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// What was detected (fed in by the vision / sensor agents).
typedef enum {
    ALTHEON_EVT_FALL_DETECTED = 0, // person on the floor / sudden fall
    ALTHEON_EVT_MEDICAL_SUSPECTED, // collapse, suspected cardiac/stroke event
    ALTHEON_EVT_INTRUDER,          // unrecognized person in a secured zone
    ALTHEON_EVT_DISTRESS,          // person calling / gesturing for help
    ALTHEON_EVT_ASSISTANCE_REQUEST,// non-urgent assist for elderly/disabled
    ALTHEON_EVT_TYPE_MAX
} altheon_event_type_t;

// Which service an escalation targets. The notifiers decide how to act on it.
typedef enum {
    ALTHEON_SERVICE_NONE = 0,
    ALTHEON_SERVICE_CAREGIVER_ONLY, // notify household/caregiver, no 112
    ALTHEON_SERVICE_MEDICAL,        // ambulance (118 / 112 / 911)
    ALTHEON_SERVICE_POLICE,         // law enforcement (113 / 112 / 911)
    ALTHEON_SERVICE_FIRE,           // fire / rescue (115 / 112 / 911)
} altheon_service_t;

// Regional emergency numbers. Strings so "112", "118", "911" all work.
// Defaults below are Italy; override at init for other regions.
typedef struct {
    char general[8]; // "112"
    char medical[8]; // "118"
    char police[8];  // "113"
    char fire[8];    // "115"
} altheon_region_numbers_t;

#define ALTHEON_REGION_IT  {.general="112", .medical="118", .police="113", .fire="115"}
#define ALTHEON_REGION_US  {.general="911", .medical="911", .police="911", .fire="911"}
#define ALTHEON_REGION_EU  {.general="112", .medical="112", .police="112", .fire="112"}

// A single detection event.
typedef struct {
    altheon_event_type_t type;
    float               confidence; // 0.0 .. 1.0 from the detector
    const char         *source;     // camera / sensor id, for logs
    const char         *detail;     // short human string (TTS + logs)
} altheon_detection_t;

// Hooks into the rest of the firmware so this component stays decoupled
// from the specific TTS / display / audio implementation.
typedef struct {
    void (*speak)(const char *text, void *ctx);              // Altheon voice (non-blocking)
    void (*ui_update)(const char *phase, int seconds_left, void *ctx); // 480x480 UI
    void (*local_alarm)(bool on, void *ctx);                 // loud on-device siren
    void  *ctx;
} altheon_emergency_hooks_t;

typedef struct {
    altheon_region_numbers_t numbers;
    const char *region_code;              // "IT","US","CA","CN","BR"... (altheon_region.h)
    bool     allow_direct_emergency_dial; // DEPRECATED: ignored — no region permits an
                                          // AI to call emergency services by itself
    uint32_t caregiver_ack_wait_s;        // how long to wait for caregiver ACK
                                          // before the emergency fallback dials
    uint32_t max_escalations_per_hour;    // rate limit (anti false-positive flood)
    uint32_t cooldown_s;                  // ignore repeats after an escalation
    altheon_emergency_hooks_t hooks;
} altheon_emergency_config_t;

// --- Notifier plug-in interface (caregiver, cellular, …) ---------------------
struct altheon_notifier; // fwd decl

typedef enum {
    ALTHEON_NOTIFY_SENT = 0, // dispatched, no human ack (yet)
    ALTHEON_NOTIFY_ACKED,    // a human acknowledged they are handling it
    ALTHEON_NOTIFY_FAILED,   // could not dispatch
} altheon_notify_result_t;

typedef struct altheon_notifier {
    const char *name;
    int         priority; // lower tried first (caregiver < cellular fallback)
    altheon_notify_result_t (*notify)(const struct altheon_notifier *self,
                                     altheon_event_type_t type,
                                     altheon_service_t     service,
                                     const char          *message);
    void *user;
} altheon_notifier_t;

// --- API ---------------------------------------------------------------------

// Initialize the pipeline (starts its FreeRTOS task).
esp_err_t altheon_emergency_init(const altheon_emergency_config_t *cfg);

// Feed a detection from a vision/sensor agent. Thread-safe.
esp_err_t altheon_emergency_report(const altheon_detection_t *det);

// Human said "I'm fine" (voice) or tapped Cancel. Aborts verify/countdown.
void altheon_emergency_cancel(void);

// Human said "call now" / tapped Confirm. Skips remaining countdown.
void altheon_emergency_confirm(void);

// A person asked: "Altheon, call an ambulance / the police". Altheon dials the
// regional number on speakerphone and stays silent so the PERSON speaks.
void altheon_emergency_request_call(altheon_service_t service);

// For the cellular notifier: true only during a person-confirmed call, and
// the number to dial for it ("" otherwise).
bool        altheon_emergency_human_confirmed(void);
const char *altheon_emergency_assisted_number(void);
const char *altheon_emergency_region_code(void);

// Register a notifier. Call before or after init; tried in priority order.
esp_err_t altheon_emergency_add_notifier(const altheon_notifier_t *n);

#ifdef __cplusplus
}
#endif
