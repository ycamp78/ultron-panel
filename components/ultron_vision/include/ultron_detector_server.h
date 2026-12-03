// ultron_detector_server.h — detector that polls the Python vision service.
#pragma once

#include "ultron_vision.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *events_url; // GET http://vision-host:8099/events
    const char *enroll_url; // POST http://vision-host:8099/enroll
    const char *token;      // Bearer
} ultron_server_detector_cfg_t;

// Build a detector that polls /events (set via ultron_vision_set_detector).
// Presence entries are forwarded to ultron_vision_report_presence(); safety
// events are returned to the vision core for debouncing.
ultron_detector_t ultron_detector_server(ultron_server_detector_cfg_t *cfg);

// Build an enroller that POSTs /enroll (set via ultron_vision_set_enroller).
ultron_face_enroller_t ultron_enroller_server(ultron_server_detector_cfg_t *cfg);

#ifdef __cplusplus
}
#endif
