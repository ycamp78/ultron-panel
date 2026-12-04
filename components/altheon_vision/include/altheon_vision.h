// altheon_vision.h — camera + detection aggregation for Altheon.
//
// WHAT THIS IS
// ------------
// A manager layer, NOT the ML model itself. The ESP32-S3 is not powerful
// enough for robust fall/intruder/cardiac recognition on its own, so the
// actual inference runs behind a pluggable "detector": either
//   * an on-device lightweight model (ESP-DL), or
//   * an off-device server that watches your RTSP/ONVIF cameras and posts
//     results back (recommended for anything safety-critical).
//
// This layer owns:
//   * the registry of YOUR OWN cameras,
//   * a known-person allowlist (so household members aren't flagged as
//     intruders),
//   * temporal debouncing (require sustained detection before acting), and
//   * forwarding confirmed detections into altheon_emergency.
//
// Privacy: only cameras you explicitly register are used. No scanning or
// pulling of arbitrary cameras on the network.

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "altheon_emergency.h"   // reuses altheon_event_type_t / altheon_detection_t

#ifdef __cplusplus
extern "C" {
#endif

#ifndef ALTHEON_MAX_CAMERAS
#define ALTHEON_MAX_CAMERAS 8
#endif
#ifndef ALTHEON_MAX_KNOWN_PERSONS
#define ALTHEON_MAX_KNOWN_PERSONS 16
#endif

typedef struct {
    char id[24];          // "cam_living"
    char url[128];        // rtsp://user:pass@ip/stream  (your camera)
    char zone[24];        // "living", "entrance" — used by policies
    bool secured_zone;    // intruder logic armed for this zone
    bool care_zone;       // fall/medical watch for this zone
} altheon_camera_t;

// A raw detection as produced by a detector, before debouncing.
typedef struct {
    altheon_event_type_t type;
    float               confidence;  // 0..1
    char                camera_id[24];
    char                person_id[24]; // "" if unknown/unidentified
    char                detail[96];
} altheon_vision_event_t;

// Debounce / arming config.
typedef struct {
    uint8_t  sustain_frames;   // consecutive hits required to confirm (e.g. 3)
    uint16_t sustain_window_ms;// hits must fall within this window
    float    confirm_confidence; // min avg confidence to forward
} altheon_vision_policy_t;

// Pluggable detector. Return number of events written (0..max).
// Implement with ESP-DL on-device, or poll your server here.
typedef struct altheon_detector {
    const char *name;
    int (*poll)(const struct altheon_detector *self,
                altheon_vision_event_t *out, int max);
    void *user;
} altheon_detector_t;

typedef struct {
    altheon_vision_policy_t policy;
    uint16_t poll_interval_ms;    // how often to poll the detector
} altheon_vision_config_t;

esp_err_t altheon_vision_init(const altheon_vision_config_t *cfg);
esp_err_t altheon_vision_add_camera(const altheon_camera_t *cam);
esp_err_t altheon_vision_add_known_person(const char *person_id); // household member
esp_err_t altheon_vision_set_detector(const altheon_detector_t *det);

// Register a callback fired when a recognized person is seen/identified, so the
// persona layer can adapt to who is present. Wire to altheon_persona_set_speaker.
esp_err_t altheon_vision_set_presence_cb(
    void (*cb)(const char *person_id, const char *camera_id, void *ctx), void *ctx);

// The face-recognition detector calls this when it identifies who is present.
esp_err_t altheon_vision_report_presence(const char *person_id, const char *camera_id);

// Occupancy: how many people a camera sees now (anyone, known or not; no
// identity). Drives the heating. zone = the camera's registered zone.
esp_err_t altheon_vision_set_occupancy_cb(void (*cb)(const char *zone, int people, void *ctx), void *ctx);
esp_err_t altheon_vision_report_occupancy(const char *camera_id, const char *zone, int people);

// Doorstep: someone unknown at an entrance camera (kind 0, "stranger") or the
// doorbell rang (kind 1). The panel greets them or, when nobody is home, warns.
esp_err_t altheon_vision_set_visitor_cb(void (*cb)(int kind, const char *camera_id, void *ctx), void *ctx);
esp_err_t altheon_vision_report_visitor(int kind, const char *camera_id);
// Fired when an intruder detection is confirmed (after it went to emergency),
// so a warning can be played through that camera.
esp_err_t altheon_vision_set_intruder_cb(void (*cb)(const char *camera_id, void *ctx), void *ctx);
// From the home hub's stage: words heard in another room (a projector / tablet /
// Blink microphone), and quiz answers tapped on lesson screens.
esp_err_t altheon_vision_set_room_cb(void (*cb)(const char *type, const char *text, int a, int b, void *ctx), void *ctx);
esp_err_t altheon_vision_report_room(const char *type, const char *text, int a, int b);

// Face enrollment. The model-side enroller captures a face from the camera and
// persists its embedding under person_id (store in flash/NVS so it survives a
// reboot). Return 0 on success.
typedef struct altheon_face_enroller {
    int (*capture)(const char *person_id, const char *camera_id, void *user);
    void *user;
} altheon_face_enroller_t;
esp_err_t altheon_vision_set_enroller(const altheon_face_enroller_t *enroller);

// Enroll a new face: capture via the enroller and add them to the known set so
// they are no longer treated as an intruder. Call from altheon_persona's
// enroll_face hook (introduce flow).
esp_err_t altheon_vision_enroll(const char *person_id, const char *camera_id);

// Manually inject an event (e.g. from a server webhook handler). Thread-safe.
esp_err_t altheon_vision_submit(const altheon_vision_event_t *ev);

#ifdef __cplusplus
}
#endif
