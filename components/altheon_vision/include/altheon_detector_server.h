// altheon_detector_server.h — detector that polls the Python vision service.
#pragma once
#include <stddef.h>
#include <stdint.h>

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

// Home backdrop: GET <base>/backdrop[?camera=id] -> a 480x480 JPEG of the home,
// blurred and taken only when nobody is in view (see the vision service).
// base = the service address, e.g. "http://192.168.1.10:8099". Returns a malloc'd
// JPEG (caller frees) or NULL.
uint8_t *altheon_vision_fetch_backdrop(const char *base, const char *token, const char *camera, size_t *len);
// "http://host:8099/events" -> "http://host:8099" (strip the last path part).
int altheon_vision_base_url(const char *events_url, char *out, size_t n);

// Doorstep voice: POST <base><path> with a JSON body (path = "/camera/say" or
// "/camera/converse"; build the body with altheon_door_say_body). The reply
// (JSON) goes to resp. Returns the HTTP status, or -1. converse waits for the
// speech and the listening, so it can take ~20 s.
// GET <base><path> (JSON reply to resp): /cameras, /bt/devices.
int altheon_vision_get(const char *base, const char *token, const char *path, char *resp, size_t resp_len);
int altheon_vision_post(const char *base, const char *token, const char *path,
                        const char *body, char *resp, size_t resp_len);

#ifdef __cplusplus
}
#endif
