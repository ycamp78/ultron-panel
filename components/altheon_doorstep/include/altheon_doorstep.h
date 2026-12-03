// altheon_doorstep.h — what Altheon says through the cameras, and when.
//
//  * Intruder (unknown person in a secured area, or at the door while nobody is
//    home): a spoken warning through the camera's speaker, in the home language
//    and in English, then the owner (and the security contact, if one is set) get
//    a text. The warning only claims what really happens: it says security is
//    being contacted only when a security contact is configured. Altheon never
//    calls the police or 112/911 by itself.
//  * Visitor (unknown face at the door, or the doorbell): Altheon introduces
//    itself, asks who they are and why they came, listens, and passes the answer
//    to the owner.
// Pure logic + phrases: no network here (see altheon_detector_server.h).
#pragma once
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { ALTHEON_DOOR_STRANGER = 0, ALTHEON_DOOR_DOORBELL = 1 } altheon_door_kind_t;
typedef enum { ALTHEON_DOOR_IGNORE = 0, ALTHEON_DOOR_GREET = 1, ALTHEON_DOOR_WARN = 2 } altheon_door_action_t;
// auto: greet strangers when someone is home, warn when nobody is; greet: always
// greet; guard: every stranger at the door gets the warning; off: say nothing.
typedef enum { ALTHEON_DOOR_AUTO = 0, ALTHEON_DOOR_GREET_ALWAYS, ALTHEON_DOOR_GUARD, ALTHEON_DOOR_OFF } altheon_door_mode_t;

typedef enum {
    ALTHEON_DT_WARN_SECURITY = 0,  // warning, security contact set
    ALTHEON_DT_WARN_OWNER,         // warning, owner only
    ALTHEON_DT_GREET_SEEN,         // greeting, someone seen at the door
    ALTHEON_DT_GREET_RANG,         // greeting, the doorbell rang
    ALTHEON_DT_RETRY,              // didn't catch the answer
    ALTHEON_DT_THANKS,             // message passed on
    ALTHEON_DT_THANKS_SILENT,      // they said nothing
    ALTHEON_DT_OWNER_VISITOR,      // text to owner: {c} camera, {h} what they said
    ALTHEON_DT_OWNER_SILENT,       // text to owner: {c}
    ALTHEON_DT_OWNER_INTRUDER,     // text to owner/security: {c}
    ALTHEON_DT_MAX
} altheon_door_text_t;

altheon_door_mode_t   altheon_door_mode_from_str(const char *s);
// anyone_home: 1 yes, 0 nobody, -1 unknown (treated as yes: no false alarms).
altheon_door_action_t altheon_door_decide(altheon_door_kind_t kind, altheon_door_mode_t mode, int anyone_home);
// Phrase in a language ("it", "it-IT"...); English when the language is unknown.
const char *altheon_door_text(const char *lang, altheon_door_text_t t);
// The spoken warning: home language, then English (just English if lang is en).
int altheon_door_warning(char *out, size_t n, const char *lang, int have_security);
// Text for the owner: fills {c} with the camera and {h} with what was heard.
int altheon_door_owner_msg(char *out, size_t n, const char *lang, altheon_door_text_t t,
                           const char *camera, const char *heard);
// JSON body for the vision service's /camera/say and /camera/converse.
int altheon_door_say_body(char *out, size_t n, const char *camera, const char *text,
                          const char *lang, int listen_s);

#ifdef __cplusplus
}
#endif
