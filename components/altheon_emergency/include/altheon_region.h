// altheon_region.h — where Altheon is used, which emergency numbers apply, and
// what an AI device is allowed to do with them.
//
// RESEARCH SUMMARY (Dec 2026 — verify locally before shipping; not legal advice)
//  • USA: the FCC ruled (Feb 2024) that AI-generated voices are "artificial"
//    under the TCPA; FCC rules restrict artificial/prerecorded-voice calls to
//    911 and other emergency lines. Many states and cities also ban alarm
//    devices that auto-dial 911 (e.g. Illinois requires two-way voice;
//    Arkansas bans auto-dial with prerecorded messages).
//  • Canada: CRTC Unsolicited Telecommunications Rules — automatic
//    dialing-announcing device calls must not be placed to emergency lines or
//    healthcare facilities.
//  • EU: the only sanctioned automatic 112 call is in-vehicle eCall
//    (Regulation 2015/758, type-approved hardware). Home/social alarms report
//    to an Alarm Receiving Centre (EN 50134 / CEN/TS 17470), which escalates.
//  • China: nuisance or false calls to 110/120/119 are punished (administrative
//    detention under the Public Security Administration Punishments Law); no
//    framework exists for AI callers.
//  • South America (e.g. Brazil): "trote" laws fine any activation of
//    190/192/193 that turns out unfounded; no framework for AI callers.
//
// RESULT, applied in every region below:
//   ai_may_call_emergency = false  → Altheon NEVER phones police/ambulance/fire
//                                    by itself and never speaks into such a call.
//   assisted_call_allowed = true   → a person present says/taps "call 112";
//                                    Altheon dials on speakerphone, the PERSON
//                                    talks, the screen shows address + what
//                                    happened so they can read it out.
//   Emergency circle (altheon_circle) → up to 10 people the user chose, who
//                                    agreed by SMS, are called together and
//                                    Altheon briefs and coordinates them.
//   A licensed monitoring centre (ARC/PERS) can be added as a notifier where
//   the user has a contract — that is the lawful route to automatic dispatch.
#pragma once
#include <stdbool.h>
#include "altheon_emergency.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *code;            // ISO 3166-1 alpha-2, or "EU" generic
    const char *name;
    altheon_region_numbers_t numbers;
    bool ai_may_call_emergency;  // false everywhere (see summary)
    bool assisted_call_allowed;  // person-confirmed, person speaks
    const char *note;            // shown in settings
} altheon_region_policy_t;

// Lookup by code ("IT", "US", "BR"...). Unknown codes return the EU/112
// policy, which is also reachable from most GSM phones worldwide.
const altheon_region_policy_t *altheon_region_policy(const char *code);
int  altheon_region_count(void);
const altheon_region_policy_t *altheon_region_at(int i);

// True if `number` (digits, spaces/+ allowed) is an emergency number in ANY
// supported region. Used to stop the emergency circle or any robo-call path
// from ever dialing an emergency line.
bool altheon_is_emergency_number(const char *number);

#ifdef __cplusplus
}
#endif
