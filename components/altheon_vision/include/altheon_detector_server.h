// altheon_detector_server.h — detector that polls the Python vision service.
#pragma once

#include "altheon_vision.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *events_url; // GET http://vision-host:8099/events
    const char *enroll_url; // POST http://vision-host:8099/enroll
    const char *token;      // Bearer
} altheon_server_detector_cfg_t;

// Build a detector that polls /events (set via altheon_vision_set_detector).
// Presence entries are forwarded to altheon_vision_report_presence(); safety
// events are returned to the vision core for debouncing.
altheon_detector_t altheon_detector_server(altheon_server_detector_cfg_t *cfg);

// Build an enroller that POSTs /enroll (set via altheon_vision_set_enroller).
altheon_face_enroller_t altheon_enroller_server(altheon_server_detector_cfg_t *cfg);

#ifdef __cplusplus
}
#endif
