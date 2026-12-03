// ultron_responder.h — builds the spoken script Ultron says to a responder.
#pragma once

#include "ultron_emergency.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Build a short, factual message for an emergency dispatcher. It identifies
// Ultron as an automated assistant, states the incident, location, and the
// service requested. Returns the length written.
//
// Keep responder speech: identify as automated, give LOCATION, be brief,
// offer to repeat / connect a human. Dispatchers need the address above all.
size_t ultron_build_responder_script(ultron_event_type_t type,
                                     ultron_service_t     service,
                                     const char          *location, // address
                                     const char          *detail,   // what was seen
                                     const char          *owner,    // resident name
                                     char *out, size_t out_len);

#ifdef __cplusplus
}
#endif
