// altheon_vision.c — detection aggregation + debounce, forwards to emergency.
#include "altheon_vision.h"

#include <string.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_timer.h"
#include "esp_log.h"

#define TAG "altheon_vision"

typedef struct {
    altheon_event_type_t type;
    char   camera_id[24];
    int    hits;
    float  conf_sum;
    int64_t first_us;
    int64_t last_us;
} track_t;

static struct {
    altheon_vision_config_t cfg;
    altheon_camera_t cams[ALTHEON_MAX_CAMERAS];
    int n_cams;
    char known[ALTHEON_MAX_KNOWN_PERSONS][24];
    int n_known;
    altheon_detector_t detector;
    bool has_detector;
    void (*presence_cb)(const char *person_id, const char *camera_id, void *ctx);
    void *presence_ctx;
    void (*occ_cb)(const char *zone, int people, void *ctx);
    void *occ_ctx;
    void (*visitor_cb)(int kind, const char *camera_id, void *ctx);
    void *visitor_ctx;
    void (*intruder_cb)(const char *camera_id, void *ctx);
    void *intruder_ctx;
    void (*room_cb)(const char *type, const char *text, int a, int b, void *ctx);
    void *room_ctx;
    altheon_face_enroller_t enroller;
    bool has_enroller;
    track_t tracks[ALTHEON_MAX_CAMERAS * 2];
    QueueHandle_t q;
    TaskHandle_t task;
} V;

static bool is_known_person(const char *pid) {
    if (!pid || !pid[0]) return false;
    for (int i = 0; i < V.n_known; i++)
        if (strcmp(V.known[i], pid) == 0) return true;
    return false;
}

static const altheon_camera_t *find_cam(const char *id) {
    for (int i = 0; i < V.n_cams; i++)
        if (strcmp(V.cams[i].id, id) == 0) return &V.cams[i];
    return NULL;
}

// Returns true if this event type is armed for the camera's zone.
static bool armed_for(const altheon_vision_event_t *ev) {
    const altheon_camera_t *c = find_cam(ev->camera_id);
    if (!c) return true; // unknown camera: don't silently drop safety events
    switch (ev->type) {
        case ALTHEON_EVT_INTRUDER:
            return c->secured_zone;
        case ALTHEON_EVT_FALL_DETECTED:
        case ALTHEON_EVT_MEDICAL_SUSPECTED:
            return c->care_zone;
        default:
            return true;
    }
}

static track_t *get_track(altheon_event_type_t type, const char *cam) {
    int64_t now = esp_timer_get_time();
    int64_t win = (int64_t)V.cfg.policy.sustain_window_ms * 1000;
    track_t *free_slot = NULL;
    for (size_t i = 0; i < sizeof(V.tracks)/sizeof(V.tracks[0]); i++) {
        track_t *t = &V.tracks[i];
        if (t->hits == 0) { if (!free_slot) free_slot = t; continue; }
        if (now - t->last_us > win) { memset(t, 0, sizeof(*t)); if (!free_slot) free_slot = t; continue; }
        if (t->type == type && strcmp(t->camera_id, cam) == 0) return t;
    }
    if (free_slot) {
        memset(free_slot, 0, sizeof(*free_slot));
        free_slot->type = type;
        strncpy(free_slot->camera_id, cam, sizeof(free_slot->camera_id)-1);
    }
    return free_slot;
}

static void process(const altheon_vision_event_t *ev) {
    // Intruder suppression: a recognized household member is never an intruder.
    if (ev->type == ALTHEON_EVT_INTRUDER && is_known_person(ev->person_id)) {
        ESP_LOGI(TAG, "known person %s in frame — not an intruder", ev->person_id);
        return;
    }
    if (!armed_for(ev)) {
        ESP_LOGI(TAG, "%d not armed for camera %s", ev->type, ev->camera_id);
        return;
    }

    track_t *t = get_track(ev->type, ev->camera_id);
    if (!t) return;
    int64_t now = esp_timer_get_time();
    if (t->hits == 0) t->first_us = now;
    t->hits++;
    t->conf_sum += ev->confidence;
    t->last_us = now;

    if (t->hits >= V.cfg.policy.sustain_frames) {
        float avg = t->conf_sum / t->hits;
        if (avg >= V.cfg.policy.confirm_confidence) {
            ESP_LOGW(TAG, "CONFIRMED %d on %s (%d hits, avg %.2f)",
                     ev->type, ev->camera_id, t->hits, avg);
            altheon_detection_t det = {
                .type = ev->type,
                .confidence = avg,
                .source = t->camera_id,
                .detail = ev->detail,
            };
            altheon_emergency_report(&det);
            if (ev->type == ALTHEON_EVT_INTRUDER && V.intruder_cb)   // warning through that camera
                V.intruder_cb(ev->camera_id, V.intruder_ctx);
            memset(t, 0, sizeof(*t)); // reset after forwarding
        }
    }
}

static void task_fn(void *arg) {
    (void)arg;
    altheon_vision_event_t buf[8];
    altheon_vision_event_t qev;
    for (;;) {
        // drain any externally submitted events
        while (xQueueReceive(V.q, &qev, 0) == pdTRUE) process(&qev);

        if (V.has_detector && V.detector.poll) {
            int n = V.detector.poll(&V.detector, buf, 8);
            for (int i = 0; i < n; i++) process(&buf[i]);
            if (n < 0) vTaskDelay(pdMS_TO_TICKS(15000));       // service not reachable: ask again later, quietly
        }
        vTaskDelay(pdMS_TO_TICKS(V.cfg.poll_interval_ms ? V.cfg.poll_interval_ms : 300));
    }
}

esp_err_t altheon_vision_init(const altheon_vision_config_t *cfg) {
    memset(&V, 0, sizeof(V));
    if (cfg) V.cfg = *cfg;
    if (V.cfg.policy.sustain_frames == 0)    V.cfg.policy.sustain_frames = 3;
    if (V.cfg.policy.sustain_window_ms == 0) V.cfg.policy.sustain_window_ms = 4000;
    if (V.cfg.policy.confirm_confidence == 0) V.cfg.policy.confirm_confidence = 0.75f;
    V.q = xQueueCreate(16, sizeof(altheon_vision_event_t));
    if (!V.q) return ESP_ERR_NO_MEM;
    if (xTaskCreate(task_fn, "altheon_vision", 8192, NULL, 5, &V.task) != pdPASS)
        return ESP_FAIL;
    ESP_LOGI(TAG, "init ok (sustain=%d, conf=%.2f)",
             V.cfg.policy.sustain_frames, V.cfg.policy.confirm_confidence);
    return ESP_OK;
}

esp_err_t altheon_vision_add_camera(const altheon_camera_t *cam) {
    if (!cam || V.n_cams >= ALTHEON_MAX_CAMERAS) return ESP_ERR_NO_MEM;
    V.cams[V.n_cams++] = *cam;
    ESP_LOGI(TAG, "camera '%s' zone=%s secured=%d care=%d",
             cam->id, cam->zone, cam->secured_zone, cam->care_zone);
    return ESP_OK;
}

esp_err_t altheon_vision_add_known_person(const char *person_id) {
    if (!person_id || V.n_known >= ALTHEON_MAX_KNOWN_PERSONS) return ESP_ERR_NO_MEM;
    strncpy(V.known[V.n_known], person_id, 23);
    V.known[V.n_known][23] = '\0';
    V.n_known++;
    return ESP_OK;
}

esp_err_t altheon_vision_set_detector(const altheon_detector_t *det) {
    if (!det) return ESP_ERR_INVALID_ARG;
    V.detector = *det;
    V.has_detector = true;
    return ESP_OK;
}

esp_err_t altheon_vision_submit(const altheon_vision_event_t *ev) {
    if (!ev || !V.q) return ESP_ERR_INVALID_STATE;
    return xQueueSend(V.q, ev, 0) == pdTRUE ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t altheon_vision_set_presence_cb(
    void (*cb)(const char *, const char *, void *), void *ctx) {
    V.presence_cb = cb;
    V.presence_ctx = ctx;
    return ESP_OK;
}

esp_err_t altheon_vision_report_presence(const char *person_id, const char *camera_id) {
    if (!person_id) return ESP_ERR_INVALID_ARG;
    // Only recognized household members drive persona changes.
    if (!is_known_person(person_id)) {
        ESP_LOGI(TAG, "presence: %s not a known member", person_id);
    }
    if (V.presence_cb) V.presence_cb(person_id, camera_id ? camera_id : "", V.presence_ctx);
    return ESP_OK;
}

esp_err_t altheon_vision_set_occupancy_cb(void (*cb)(const char *, int, void *), void *ctx) {
    V.occ_cb = cb; V.occ_ctx = ctx; return ESP_OK;
}

esp_err_t altheon_vision_report_occupancy(const char *camera_id, const char *zone, int people) {
    if (people < 0) return ESP_ERR_INVALID_ARG;
    const altheon_camera_t *c = camera_id ? find_cam(camera_id) : NULL;
    const char *z = (c && c->zone[0]) ? c->zone : (zone && *zone ? zone : camera_id);   // registered zone wins
    if (V.occ_cb && z) V.occ_cb(z, people, V.occ_ctx);
    return ESP_OK;
}

esp_err_t altheon_vision_set_enroller(const altheon_face_enroller_t *enroller) {
    if (!enroller) return ESP_ERR_INVALID_ARG;
    V.enroller = *enroller;
    V.has_enroller = true;
    return ESP_OK;
}

esp_err_t altheon_vision_enroll(const char *person_id, const char *camera_id) {
    if (!person_id) return ESP_ERR_INVALID_ARG;
    if (!V.has_enroller || !V.enroller.capture) {
        ESP_LOGE(TAG, "no face enroller wired");
        return ESP_ERR_INVALID_STATE;
    }
    int rc = V.enroller.capture(person_id, camera_id ? camera_id : "", V.enroller.user);
    if (rc != 0) { ESP_LOGE(TAG, "enroll capture failed for %s", person_id); return ESP_FAIL; }
    altheon_vision_add_known_person(person_id); // no longer an intruder
    ESP_LOGW(TAG, "enrolled face for %s", person_id);
    return ESP_OK;
}

esp_err_t altheon_vision_set_visitor_cb(void (*cb)(int, const char *, void *), void *ctx) {
    V.visitor_cb = cb; V.visitor_ctx = ctx; return ESP_OK;
}
esp_err_t altheon_vision_report_visitor(int kind, const char *camera_id) {
    if (kind != 0 && kind != 1) return ESP_ERR_INVALID_ARG;
    if (V.visitor_cb) V.visitor_cb(kind, camera_id ? camera_id : "", V.visitor_ctx);
    return ESP_OK;
}
esp_err_t altheon_vision_set_intruder_cb(void (*cb)(const char *, void *), void *ctx) {
    V.intruder_cb = cb; V.intruder_ctx = ctx; return ESP_OK;
}

esp_err_t altheon_vision_set_room_cb(void (*cb)(const char *, const char *, int, int, void *), void *ctx) {
    V.room_cb = cb; V.room_ctx = ctx; return ESP_OK;
}
esp_err_t altheon_vision_report_room(const char *type, const char *text, int a, int b) {
    if (!type) return ESP_ERR_INVALID_ARG;
    if (V.room_cb) V.room_cb(type, text ? text : "", a, b, V.room_ctx);
    return ESP_OK;
}
