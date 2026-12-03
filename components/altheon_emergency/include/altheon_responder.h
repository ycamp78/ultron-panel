// altheon_responder.h — builds the spoken script Altheon says to a responder.
#pragma once

#include "altheon_emergency.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Build a short, factual message for an emergency dispatcher. It identifies
// Altheon as an automated assistant, states the incident, location, and the
// service requested. Returns the length written.
//
// Keep responder speech: identify as automated, give LOCATION, be brief,
// offer to repeat / connect a human. Dispatchers need the address above all.
size_t altheon_build_responder_script(altheon_event_type_t type,
                                     altheon_service_t     service,
                                     const char          *location, // address
                                     const char          *detail,   // what was seen
                                     const char          *owner,    // resident name
                                     char *out, size_t out_len);

#ifdef __cplusplus
}
#endif
