// altheon_circle.h — Emergency circle: up to 10 people called TOGETHER.
//
// Because no region we ship to allows an AI to phone police/ambulance by
// itself (altheon_region.h), Altheon's automatic response is to call the people
// the user chose:
//   1. The user adds up to 10 people ("Altheon, add my sister Anna to my
//      emergency circle"). Each gets an SMS and must reply YES before they can
//      be called (prior consent, as US TCPA / Canadian CRTC rules expect for
//      automated calls).
//   2. On an emergency, the relay dials every consented member at once and
//      joins them in one conference. Each hears a short brief from Altheon in
//      THEIR language: who, what happened, where, and "press 1 if you can go".
//      Other modes (altheon_circle_set_mode): private parallel calls where
//      Altheon talks to each person on their own, WhatsApp chats, or Zoom.
//   3. Altheon coordinates: tells everyone who is going, answers members'
//      spoken questions through the agent ("Is she conscious?"), and keeps the
//      person at home informed on the panel.
//   4. Members are humans: any of them can call the emergency number. The
//      brief tells them which number applies at the home's location.
// The circle can never contain or dial an emergency number.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "altheon_emergency.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ALTHEON_CIRCLE_MAX 10

// How the circle is reached (persisted; "Altheon, use WhatsApp for my circle").
typedef enum {
    CIRCLE_MODE_CONFERENCE = 0, // all dialed at once into ONE phone conference
    CIRCLE_MODE_INDIVIDUAL,     // all dialed at once, each on a PRIVATE call with Altheon
    CIRCLE_MODE_WHATSAPP,       // a private WhatsApp chat with each (buttons + AI replies)
    CIRCLE_MODE_ZOOM,           // instant Zoom meeting; link to all (+ phone call-out in the US)
    CIRCLE_MODE_MAX
} altheon_circle_mode_t;

typedef enum { CIRCLE_PENDING = 0, CIRCLE_GOING, CIRCLE_CANNOT, CIRCLE_NO_ANSWER } altheon_circle_status_t;

typedef struct {
    char name[32];
    char phone[20];          // E.164, e.g. +393331112222
    char lang[4];            // "en","it","fr","es","de","el","ar","zh","ja","pt","ru","ko"
    bool consented;          // replied YES to the invite SMS
    altheon_circle_status_t status;   // during an active alert
} altheon_circle_member_t;

typedef struct {
    const char *relay_url;   // https://relay.yourdomain.com
    const char *token;       // device token
    const char *home_name;   // "Nonna Maria" — who the circle protects
    const char *address;     // spoken to members
    const char *home_lang;   // language of the person at home ("it"), for local updates
    uint32_t    ack_wait_s;  // how long the notifier waits for "I'm going" (default 90)
    void (*speak)(const char *text, void *ctx);   // tell the person at home
    void  *ctx;
} altheon_circle_config_t;

esp_err_t altheon_circle_init(const altheon_circle_config_t *cfg);

// Members (persisted). add returns ESP_ERR_NO_MEM when 10 are already set,
// ESP_ERR_INVALID_ARG for an empty/invalid or EMERGENCY number.
esp_err_t altheon_circle_add(const char *name, const char *phone, const char *lang);
esp_err_t altheon_circle_remove(const char *name);
int       altheon_circle_count(void);
const altheon_circle_member_t *altheon_circle_at(int i);
void      altheon_circle_on_consent(const char *phone, bool yes);   // from relay SMS reply

// Brief for one member in their language. Exposed for tests/UI.
int altheon_circle_build_brief(int member, altheon_event_type_t ev, const char *detail,
                              char *out, size_t n);

// Start a group call to all consented members. Returns how many are dialed
// (0 = nobody consented), or -1 if the relay could not be reached.
int  altheon_circle_start(altheon_event_type_t ev, const char *detail);
// Relay events (from on_remote_cmd).
void altheon_circle_on_ack(const char *member_name, const char *status);  // "going"|"cannot"|"no_answer"
// Altheon speaks to everyone in the conference (agent tool circle_say).
esp_err_t altheon_circle_say(const char *text);
// A text message to one chosen person (the owner, a security contact) through
// the relay: doorstep visitors and intruder warnings. Never an emergency number.
esp_err_t altheon_circle_alert(const char *phone, const char *text);
int  altheon_circle_going_count(void);

esp_err_t            altheon_circle_set_mode(altheon_circle_mode_t mode);
altheon_circle_mode_t altheon_circle_get_mode(void);
const char          *altheon_circle_mode_name(altheon_circle_mode_t mode);  // "conference"...
// Parse "zoom", "whatsapp", "private", "individual", "conference", "group"...
altheon_circle_mode_t altheon_circle_mode_from_str(const char *s);

// Emergency-pipeline notifier (priority 5, tried first). Returns ACKED when at
// least one member pressed 1 within ack_wait_s.
altheon_notifier_t altheon_make_circle_notifier(void);

#ifdef __cplusplus
}
#endif
