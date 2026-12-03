// altheon_responder.c — responder script generator.
#include "altheon_responder.h"
#include <stdio.h>
#include <string.h>

size_t altheon_build_responder_script(altheon_event_type_t type,
                                     altheon_service_t     service,
                                     const char          *location,
                                     const char          *detail,
                                     const char          *owner,
                                     char *out, size_t out_len) {
    if (!out || out_len == 0) return 0;
    const char *loc = (location && *location) ? location : "an unspecified address";
    const char *who = (owner && *owner) ? owner : "the resident";
    const char *det = (detail && *detail) ? detail : "";

    const char *incident;
    const char *request;
    switch (service) {
        case ALTHEON_SERVICE_POLICE:
            incident = "A possible intruder has been detected on the property";
            request  = "Please dispatch police";
            break;
        case ALTHEON_SERVICE_MEDICAL:
            incident = (type == ALTHEON_EVT_MEDICAL_SUSPECTED)
                       ? "A person may be having a medical emergency, possibly cardiac, and appears unresponsive"
                       : "A person has fallen and may be injured or unresponsive";
            request  = "Please send an ambulance";
            break;
        case ALTHEON_SERVICE_FIRE:
            incident = "A fire or smoke condition has been detected";
            request  = "Please send fire and rescue";
            break;
        default:
            incident = "An emergency has been detected";
            request  = "Please dispatch assistance";
            break;
    }

    int n = snprintf(out, out_len,
        "This is Altheon, an automated home assistant calling on behalf of %s at %s. "
        "%s. %s. %s%s"
        "I am an AI agent and can repeat this information, or stay on the line to connect you with the resident.",
        who, loc,
        incident, request,
        det[0] ? det : "", det[0] ? ". " : "");

    if (n < 0) { out[0] = '\0'; return 0; }
    return (size_t)n < out_len ? (size_t)n : out_len - 1;
}
