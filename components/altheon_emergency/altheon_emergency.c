// altheon_emergency.c — escalation state machine.
//
// Flow:  DETECT -> VERIFY (cancelable) -> COUNTDOWN (cancelable)
//               -> ESCALATE (caregiver first, emergency fallback) -> COOLDOWN
//
// Design choices that exist specifically to contain false positives:
//  * Every stage can be aborted by a human (voice "I'm fine" or touch).
//  * A per-type minimum confidence gate.
//  * A per-hour escalation rate limit.
//  * A cooldown that suppresses repeat triggers after an escalation.
//  * Emergency-services dialing is OFF unless explicitly enabled, and even
//    then runs only as a fallback after the caregiver fails to acknowledge
//    (except high-confidence medical, which notifies both at once).

#include "altheon_emergency.h"
#include "altheon_region.h"

#include <string.h>
#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_timer.h"
#include "esp_log.h"

#define TAG "altheon_emg"

#ifndef ALTHEON_MAX_NOTIFIERS
#define ALTHEON_MAX_NOTIFIERS 6
#endif
#ifndef ALTHEON_ESCAL_LOG
#define ALTHEON_ESCAL_LOG 16   // timestamps kept for rate limiting
#endif

// --- per-event-type policy ---------------------------------------------------
typedef struct {
    uint16_t         verify_s;           // self-cancel window before countdown
    uint16_t         countdown_s;        // final cancelable countdown
    bool             announce;           // speak aloud? (intruder stays silent)
    bool             escalate_on_silence;// no human input -> escalate anyway
                                         // (true for medical: person may be
                                         //  incapacitated and cannot cancel)
    altheon_service_t auto_service;       // used on timeout / silence
    altheon_service_t confirm_service;    // used when a human confirms
    float            min_confidence;     // gate; below this, ignore
} policy_t;

// Tuned conservatively. Intruder never auto-dials police (false-positive cost
// is high); it alerts the owner, who can escalate by confirming.
static const policy_t POLICY[ALTHEON_EVT_TYPE_MAX] = {
    [ALTHEON_EVT_FALL_DETECTED]     = {20, 20, true,  true,  ALTHEON_SERVICE_MEDICAL,        ALTHEON_SERVICE_MEDICAL, 0.80f},
    [ALTHEON_EVT_MEDICAL_SUSPECTED] = {15, 20, true,  true,  ALTHEON_SERVICE_MEDICAL,        ALTHEON_SERVICE_MEDICAL, 0.85f},
    [ALTHEON_EVT_INTRUDER]          = {10, 15, false, false, ALTHEON_SERVICE_CAREGIVER_ONLY, ALTHEON_SERVICE_POLICE,  0.90f},
    [ALTHEON_EVT_DISTRESS]          = {10, 15, true,  true,  ALTHEON_SERVICE_CAREGIVER_ONLY, ALTHEON_SERVICE_MEDICAL, 0.75f},
    [ALTHEON_EVT_ASSISTANCE_REQUEST]= { 0,  0, true,  true,  ALTHEON_SERVICE_CAREGIVER_ONLY, ALTHEON_SERVICE_CAREGIVER_ONLY, 0.60f},
};

// --- messages passed to the task ---------------------------------------------
typedef enum { MSG_DETECT, MSG_CANCEL, MSG_CONFIRM, MSG_ASSIST } msg_kind_t;
typedef struct {
    msg_kind_t         kind;
    altheon_event_type_t type;
    float              confidence;
    altheon_service_t   service;      // MSG_ASSIST
    char               detail[96];
} msg_t;

typedef enum { ST_IDLE, ST_VERIFY, ST_COUNTDOWN } state_t;

static struct {
    const altheon_region_policy_t *region;
    bool human_confirmed;
    char assisted_number[8];
    altheon_emergency_config_t cfg;
    QueueHandle_t   q;
    TaskHandle_t    task;
    altheon_notifier_t notifiers[ALTHEON_MAX_NOTIFIERS];
    int             n_notifiers;

    // active incident
    state_t         state;
    altheon_event_type_t type;
    policy_t        pol;
    char            detail[96];
    int             t_left;      // seconds remaining in current phase

    // guards
    int64_t         cooldown_until_us;
    int64_t         escal_log[ALTHEON_ESCAL_LOG];
    int             escal_idx;
} S;

// --- small hook wrappers (all null-safe) -------------------------------------
static void say(const char *t) {
    if (S.cfg.hooks.speak && t) S.cfg.hooks.speak(t, S.cfg.hooks.ctx);
    ESP_LOGI(TAG, "SAY: %s", t ? t : "");
}
static void ui(const char *phase, int secs) {
    if (S.cfg.hooks.ui_update) S.cfg.hooks.ui_update(phase, secs, S.cfg.hooks.ctx);
}
static void alarm(bool on) {
    if (S.cfg.hooks.local_alarm) S.cfg.hooks.local_alarm(on, S.cfg.hooks.ctx);
}

static const char *type_name(altheon_event_type_t t) {
    switch (t) {
        case ALTHEON_EVT_FALL_DETECTED:      return "fall";
        case ALTHEON_EVT_MEDICAL_SUSPECTED:  return "medical emergency";
        case ALTHEON_EVT_INTRUDER:           return "intruder";
        case ALTHEON_EVT_DISTRESS:           return "distress";
        case ALTHEON_EVT_ASSISTANCE_REQUEST: return "assistance request";
        default:                            return "event";
    }
}

static const char *service_number(altheon_service_t s) {
    switch (s) {
        case ALTHEON_SERVICE_MEDICAL: return S.cfg.numbers.medical;
        case ALTHEON_SERVICE_POLICE:  return S.cfg.numbers.police;
        case ALTHEON_SERVICE_FIRE:    return S.cfg.numbers.fire;
        default:                     return S.cfg.numbers.general;
    }
}

// --- rate limiting -----------------------------------------------------------
static bool rate_ok(void) {
    int64_t now = esp_timer_get_time();
    int64_t window = (int64_t)3600 * 1000000;
    int count = 0;
    for (int i = 0; i < ALTHEON_ESCAL_LOG; i++)
        if (S.escal_log[i] && (now - S.escal_log[i]) < window) count++;
    return (uint32_t)count < S.cfg.max_escalations_per_hour;
}
static void rate_mark(void) {
    S.escal_log[S.escal_idx] = esp_timer_get_time();
    S.escal_idx = (S.escal_idx + 1) % ALTHEON_ESCAL_LOG;
}

// --- notifier chain ----------------------------------------------------------
// Returns true if a human acknowledged somewhere in the chain.
static bool run_notifiers(altheon_service_t service, const char *msg) {
    // selection sort by priority (tiny N)
    int order[ALTHEON_MAX_NOTIFIERS];
    for (int i = 0; i < S.n_notifiers; i++) order[i] = i;
    for (int i = 0; i < S.n_notifiers; i++)
        for (int j = i + 1; j < S.n_notifiers; j++)
            if (S.notifiers[order[j]].priority < S.notifiers[order[i]].priority) {
                int tmp = order[i]; order[i] = order[j]; order[j] = tmp;
            }

    bool acked = false;
    for (int k = 0; k < S.n_notifiers; k++) {
        altheon_notifier_t *n = &S.notifiers[order[k]];
        if (!n->notify) continue;
        ESP_LOGW(TAG, "notifier '%s' -> service=%d", n->name, service);
        altheon_notify_result_t r = n->notify(n, S.type, service, msg);
        if (r == ALTHEON_NOTIFY_ACKED) {
            acked = true;
            ESP_LOGW(TAG, "notifier '%s' ACKED — a human is handling it", n->name);
            break; // stop: a human has taken over
        }
    }
    return acked;
}

static const char *service_label(altheon_service_t s) {
    switch (s) { case ALTHEON_SERVICE_MEDICAL: return "ambulance";
                 case ALTHEON_SERVICE_POLICE:  return "police";
                 case ALTHEON_SERVICE_FIRE:    return "fire service";
                 default:                     return "help"; }
}

// Person-confirmed call: Altheon dials on speakerphone and stays SILENT on the
// line; the person speaks. The screen shows what to say (address, what
// happened). This is the only way Altheon ever places an emergency call.
static void assisted_call(altheon_service_t service, const char *msg) {
    if (!S.region->assisted_call_allowed) { say("Please call emergency services from your phone."); return; }
    S.human_confirmed = true;
    strncpy(S.assisted_number, service_number(service), sizeof S.assisted_number - 1);
    char line[160];
    snprintf(line, sizeof line, "Calling %s on speaker. Please talk to the operator; the address is on the screen.",
             S.assisted_number);
    say(line);
    ui("assisted_call", 0);
    ESP_LOGW(TAG, "ASSISTED call to %s (%s) — person speaks, Altheon silent", S.assisted_number, service_label(service));
    run_notifiers(service, msg);          // cellular notifier dials (checks human_confirmed)
    S.human_confirmed = false;
    S.assisted_number[0] = '\0';
}

static void escalate(altheon_service_t service, bool human_confirmed) {
    if (!rate_ok()) {
        ESP_LOGE(TAG, "escalation rate limit hit — suppressing");
        say("Too many alerts recently. Please check manually.");
        return;
    }
    rate_mark();

    char msg[160];
    snprintf(msg, sizeof(msg), "Altheon: %s detected. %s",
             type_name(S.type), S.detail[0] ? S.detail : "");

    ui("escalating", 0);
    alarm(service != ALTHEON_SERVICE_CAREGIVER_ONLY);

    // 1. People first: emergency circle / caregivers (humans who agreed).
    bool acked = run_notifiers(ALTHEON_SERVICE_CAREGIVER_ONLY, msg);

    bool real_service = (service == ALTHEON_SERVICE_MEDICAL ||
                         service == ALTHEON_SERVICE_POLICE  ||
                         service == ALTHEON_SERVICE_FIRE);

    // 2. Emergency services: ONLY when a person present asked for it.
    //    Altheon never phones police/ambulance on its own (see altheon_region.h).
    if (real_service && human_confirmed) {
        assisted_call(service, msg);
    } else if (real_service) {
        ESP_LOGW(TAG, "%s: no autonomous emergency call in region %s (acked=%d)",
                 type_name(S.type), S.region->code, acked);
        say(acked ? "Help from your emergency circle is on the way. Say 'call emergency' if you need an ambulance or the police."
                  : "I've alerted your emergency circle. I can't call emergency services by myself; say 'call emergency' and I'll dial for you to speak.");
    }

    // enter cooldown
    S.cooldown_until_us = esp_timer_get_time() + (int64_t)S.cfg.cooldown_s * 1000000;
}

// --- phase transitions -------------------------------------------------------
static void enter_idle(void) {
    S.state = ST_IDLE;
    S.t_left = 0;
    alarm(false);
    ui("idle", 0);
}

static void begin_incident(altheon_event_type_t type, const char *detail) {
    S.type = type;
    S.pol  = POLICY[type];
    strncpy(S.detail, detail ? detail : "", sizeof(S.detail) - 1);
    S.detail[sizeof(S.detail) - 1] = '\0';

    if (S.pol.verify_s > 0) {
        S.state = ST_VERIFY;
        S.t_left = S.pol.verify_s;
        if (S.pol.announce) {
            char line[160];
            snprintf(line, sizeof(line),
                     "I detected a possible %s. Say 'I'm fine' or tap cancel.",
                     type_name(type));
            say(line);
        }
        ui("verify", S.t_left);
    } else {
        // non-urgent, straight to a caregiver notice
        escalate(S.pol.auto_service, false);
        enter_idle();
    }
}

static void tick(void) {
    if (S.state != ST_VERIFY && S.state != ST_COUNTDOWN) return;
    if (S.t_left > 0) S.t_left--;

    ui(S.state == ST_VERIFY ? "verify" : "countdown", S.t_left);

    if (S.t_left > 0) {
        if (S.state == ST_COUNTDOWN && S.t_left <= 5) {
            char line[48];
            snprintf(line, sizeof(line), "Calling in %d.", S.t_left);
            say(line);
        }
        return;
    }

    // phase timed out
    if (S.state == ST_VERIFY) {
        if (!S.pol.escalate_on_silence) {
            // e.g. intruder: no auto police, just notify owner and stop
            escalate(S.pol.auto_service, false);
            enter_idle();
            return;
        }
        // move to final countdown
        S.state = ST_COUNTDOWN;
        S.t_left = S.pol.countdown_s;
        say("No response. Starting emergency countdown. Tap cancel to stop.");
        ui("countdown", S.t_left);
    } else { // ST_COUNTDOWN expired
        escalate(S.pol.auto_service, false);   // silence = circle, never 112
        enter_idle();
    }
}

static void handle(const msg_t *m) {
    switch (m->kind) {
    case MSG_DETECT: {
        int64_t now = esp_timer_get_time();
        if (now < S.cooldown_until_us) {
            ESP_LOGI(TAG, "in cooldown, ignoring %s", type_name(m->type));
            return;
        }
        if (m->confidence < POLICY[m->type].min_confidence) {
            ESP_LOGI(TAG, "%s below confidence gate (%.2f)",
                     type_name(m->type), m->confidence);
            return;
        }
        if (S.state != ST_IDLE) {
            ESP_LOGI(TAG, "incident already active, ignoring %s", type_name(m->type));
            return;
        }
        begin_incident(m->type, m->detail);
        break;
    }
    case MSG_CANCEL:
        if (S.state == ST_VERIFY || S.state == ST_COUNTDOWN) {
            say("Okay, standing down. Glad you're alright.");
            enter_idle();
        }
        break;
    case MSG_CONFIRM:
        if (S.state == ST_VERIFY || S.state == ST_COUNTDOWN) {
            altheon_service_t svc = S.pol.confirm_service;
            say("Understood.");
            escalate(svc, true);                 // a person said "call now"
            enter_idle();
        }
        break;
    case MSG_ASSIST:                             // "Altheon, call an ambulance"
        if (S.state == ST_IDLE || S.state == ST_VERIFY || S.state == ST_COUNTDOWN) {
            if (S.type >= ALTHEON_EVT_TYPE_MAX) S.type = ALTHEON_EVT_DISTRESS;
            char msg[96]; snprintf(msg, sizeof msg, "Altheon: person requested %s", service_label(m->service));
            assisted_call(m->service, msg);
            enter_idle();
        }
        break;
    }
}

static void task_fn(void *arg) {
    (void)arg;
    msg_t m;
    for (;;) {
        bool timed = (S.state == ST_VERIFY || S.state == ST_COUNTDOWN);
        TickType_t wait = timed ? pdMS_TO_TICKS(1000) : portMAX_DELAY;
        if (xQueueReceive(S.q, &m, wait) == pdTRUE) {
            handle(&m);
        } else {
            tick(); // 1s elapsed
        }
    }
}

// --- public API --------------------------------------------------------------
esp_err_t altheon_emergency_init(const altheon_emergency_config_t *cfg) {
    if (!cfg) return ESP_ERR_INVALID_ARG;
    memset(&S, 0, sizeof(S));
    S.cfg = *cfg;
    if (S.cfg.max_escalations_per_hour == 0) S.cfg.max_escalations_per_hour = 4;
    if (S.cfg.caregiver_ack_wait_s == 0)     S.cfg.caregiver_ack_wait_s = 30;
    if (S.cfg.cooldown_s == 0)               S.cfg.cooldown_s = 120;
    S.region = altheon_region_policy(S.cfg.region_code);
    if (S.cfg.numbers.general[0] == '\0') S.cfg.numbers = S.region->numbers;   // region defaults
    if (S.cfg.allow_direct_emergency_dial && !S.region->ai_may_call_emergency)
        ESP_LOGW(TAG, "region %s: autonomous emergency calls are not permitted — "
                      "using person-confirmed assisted calls + emergency circle", S.region->code);

    S.q = xQueueCreate(8, sizeof(msg_t));
    if (!S.q) return ESP_ERR_NO_MEM;
    S.state = ST_IDLE;

    if (xTaskCreate(task_fn, "altheon_emg", 4096, NULL, 6, &S.task) != pdPASS)
        return ESP_FAIL;

    ESP_LOGI(TAG, "init ok (region=%s, numbers %s/%s/%s/%s)",
             S.region->code,
             S.cfg.numbers.general, S.cfg.numbers.medical,
             S.cfg.numbers.police, S.cfg.numbers.fire);
    return ESP_OK;
}

esp_err_t altheon_emergency_report(const altheon_detection_t *det) {
    if (!det || !S.q) return ESP_ERR_INVALID_STATE;
    if (det->type >= ALTHEON_EVT_TYPE_MAX) return ESP_ERR_INVALID_ARG;
    msg_t m = { .kind = MSG_DETECT, .type = det->type, .confidence = det->confidence };
    strncpy(m.detail, det->detail ? det->detail : "", sizeof(m.detail) - 1);
    return xQueueSend(S.q, &m, 0) == pdTRUE ? ESP_OK : ESP_ERR_NO_MEM;
}

void altheon_emergency_cancel(void) {
    if (!S.q) return;
    msg_t m = { .kind = MSG_CANCEL };
    xQueueSend(S.q, &m, 0);
}

void altheon_emergency_confirm(void) {
    if (!S.q) return;
    msg_t m = { .kind = MSG_CONFIRM };
    xQueueSend(S.q, &m, 0);
}

void altheon_emergency_request_call(altheon_service_t service) {
    if (!S.q) return;
    msg_t m = { .kind = MSG_ASSIST, .service = service };
    xQueueSend(S.q, &m, 0);
}
bool altheon_emergency_human_confirmed(void) { return S.human_confirmed; }
const char *altheon_emergency_assisted_number(void) { return S.assisted_number; }
const char *altheon_emergency_region_code(void) { return S.region ? S.region->code : "EU"; }

esp_err_t altheon_emergency_add_notifier(const altheon_notifier_t *n) {
    if (!n) return ESP_ERR_INVALID_ARG;
    if (S.n_notifiers >= ALTHEON_MAX_NOTIFIERS) return ESP_ERR_NO_MEM;
    S.notifiers[S.n_notifiers++] = *n;
    ESP_LOGI(TAG, "notifier '%s' (prio %d) registered", n->name, n->priority);
    return ESP_OK;
}
