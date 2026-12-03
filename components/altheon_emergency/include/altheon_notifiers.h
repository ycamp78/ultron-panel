// altheon_notifiers.h — public config + constructors for the built-in notifiers.
#pragma once

#include "altheon_emergency.h"

#ifdef __cplusplus
extern "C" {
#endif

// --- Caregiver (HTTPS webhook / SMS gateway) ---------------------------------
typedef struct {
    const char *alert_url;  // POST alert here; your backend fans out to SMS/push/call
    const char *ack_url;    // GET ack endpoint; returns "1" once a human acknowledges
    uint32_t    ack_wait_s; // seconds to poll for ACK (0 = don't poll)
    char        last_id[48];
} caregiver_cfg_t;

altheon_notifier_t altheon_make_caregiver_notifier(caregiver_cfg_t *cfg);

// --- Cellular (emergency-services fallback dialer) ---------------------------
//
// PERSON-CONFIRMED speakerphone calls only (see altheon_region.h). Altheon does
// not speak into emergency calls; speak_to_call / converse are kept for
// non-emergency use (e.g. calling a contact) and are NOT used for 112/911.
typedef struct {
    int         uart;         // uart_port_t
    int         tx_gpio;
    int         rx_gpio;
    int         baud;
    bool        test_mode;    // dial test_number instead of real emergency number
    const char *test_number;  // your own phone, for safe testing
    const char *location_text;// installation address, spoken on a real call
    const char *owner_name;   // resident's name, used in the spoken script

    // One-way: speak this text into the live call (your TTS -> module audio).
    void (*speak_to_call)(const char *text, void *audio_ctx);
    // Optional two-way: run a live conversation, opening with `opening`.
    // Return true if the responder was addressed. If NULL, speak_to_call is used.
    bool (*converse)(const char *opening, void *audio_ctx);
    void  *audio_ctx;
    // Assisted calls: show the "what to say" prompt on the panel.
    void (*show_on_screen)(const char *text, void *audio_ctx);
    uint32_t    max_call_s;   // safety cap on an open line (default 600)

    bool        _inited;
} cellular_cfg_t;

altheon_notifier_t altheon_make_cellular_notifier(cellular_cfg_t *cfg);

#ifdef __cplusplus
}
#endif
