// altheon_detector_server.c — poll the Python vision service for events.
#include "altheon_detector_server.h"
#include <string.h>
#include <ctype.h>
#include <stdlib.h>
#include <stdio.h>
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"   // verify HTTPS servers (OpenAI, relay, Meta…)
#include "cJSON.h"

#define TAG "altheon_det_srv"

static char *http_get(const char *url, const char *token) {
    esp_http_client_config_t c = { .crt_bundle_attach = esp_crt_bundle_attach, .url = url, .method = HTTP_METHOD_GET, .timeout_ms = 8000 };
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return NULL;
    if (token) { char a[320]; snprintf(a,sizeof(a),"Bearer %s",token);
                 esp_http_client_set_header(h,"Authorization",a); }
    char *resp = NULL; int total = 0;
    if (esp_http_client_open(h, 0) == ESP_OK) {
        esp_http_client_fetch_headers(h);
        char chunk[1024]; int r;
        while ((r = esp_http_client_read(h, chunk, sizeof(chunk))) > 0) {
            char *n = realloc(resp, total + r + 1);
            if (!n) { free(resp); resp=NULL; break; }
            resp=n; memcpy(resp+total,chunk,r); total+=r; resp[total]='\0';
        }
    }
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    return resp;
}

static const char *jstr(cJSON *o, const char *k) {
    cJSON *i = cJSON_GetObjectItem(o, k);
    return cJSON_IsString(i) ? i->valuestring : NULL;
}

static int srv_poll(const altheon_detector_t *self, altheon_vision_event_t *out, int max) {
    altheon_server_detector_cfg_t *cfg = (altheon_server_detector_cfg_t *)self->user;
    char *resp = http_get(cfg->events_url, cfg->token);
    if (!resp) return 0;
    cJSON *root = cJSON_Parse(resp); free(resp);
    if (!root) return 0;

    cJSON *events = cJSON_GetObjectItem(root, "events");
    int n = 0;
    cJSON *e;
    cJSON_ArrayForEach(e, events) {
        cJSON *type = cJSON_GetObjectItem(e, "type");
        const char *cam = jstr(e, "camera_id");
        const char *pid = jstr(e, "person_id");
        cJSON *conf = cJSON_GetObjectItem(e, "confidence");
        const char *detail = jstr(e, "detail");

        if (cJSON_IsString(type) && strcmp(type->valuestring, "occupancy") == 0) {
            const cJSON *cnt = cJSON_GetObjectItem(e, "count");
            if (cJSON_IsNumber(cnt)) altheon_vision_report_occupancy(cam ? cam : "", jstr(e, "zone"), cnt->valueint);
            continue;
        }
        if (cJSON_IsString(type) && !strcmp(type->valuestring, "utterance")) {
            const char *t = cJSON_GetStringValue(cJSON_GetObjectItem(e, "text")), *room = cJSON_GetStringValue(cJSON_GetObjectItem(e, "room"));
            if (t && *t) altheon_vision_report_room(room && !strcmp(room, "student") ? "student" : "room", t, 0, 0);
            continue;
        }
        if (cJSON_IsString(type) && !strcmp(type->valuestring, "lesson_answer")) {
            cJSON *qn = cJSON_GetObjectItem(e, "q"), *ch = cJSON_GetObjectItem(e, "choice");
            if (cJSON_IsNumber(qn) && cJSON_IsNumber(ch)) altheon_vision_report_room("answer", "", qn->valueint, ch->valueint);
            continue;
        }
        if (cJSON_IsString(type) && (!strcmp(type->valuestring, "stranger") || !strcmp(type->valuestring, "doorbell"))) {
            altheon_vision_report_visitor(strcmp(type->valuestring, "doorbell") == 0, cam ? cam : "");
            continue;
        }
        if (cJSON_IsString(type) && strcmp(type->valuestring, "presence") == 0) {
            // Drive persona recognition, not a safety event.
            altheon_vision_report_presence(pid ? pid : "", cam ? cam : "");
            continue;
        }
        if (cJSON_IsNumber(type) && n < max) {
            altheon_vision_event_t *o = &out[n++];
            memset(o, 0, sizeof(*o));
            o->type = (altheon_event_type_t)type->valueint;
            o->confidence = conf ? (float)conf->valuedouble : 0.0f;
            if (cam) strncpy(o->camera_id, cam, sizeof(o->camera_id)-1);
            if (pid) strncpy(o->person_id, pid, sizeof(o->person_id)-1);
            if (detail) strncpy(o->detail, detail, sizeof(o->detail)-1);
        }
    }
    cJSON_Delete(root);
    return n;
}

altheon_detector_t altheon_detector_server(altheon_server_detector_cfg_t *cfg) {
    altheon_detector_t d = { .name = "vision_server", .poll = srv_poll, .user = cfg };
    return d;
}

// --- enroller ---------------------------------------------------------------
static int srv_enroll(const char *person_id, const char *camera_id, void *user) {
    altheon_server_detector_cfg_t *cfg = (altheon_server_detector_cfg_t *)user;
    if (!cfg || !cfg->enroll_url) return -1;
    char body[160];
    snprintf(body, sizeof(body), "{\"person_id\":\"%s\",\"camera\":\"%s\"}",
             person_id ? person_id : "", camera_id ? camera_id : "");
    esp_http_client_config_t c = { .crt_bundle_attach = esp_crt_bundle_attach, .url = cfg->enroll_url, .method = HTTP_METHOD_POST,
                                   .timeout_ms = 10000 };
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return -1;
    if (cfg->token) { char a[320]; snprintf(a,sizeof(a),"Bearer %s",cfg->token);
                      esp_http_client_set_header(h,"Authorization",a); }
    esp_http_client_set_header(h, "Content-Type", "application/json");
    esp_http_client_set_post_field(h, body, strlen(body));
    esp_err_t e = esp_http_client_perform(h);
    int status = esp_http_client_get_status_code(h);
    esp_http_client_cleanup(h);
    return (e == ESP_OK && status < 300) ? 0 : -1;
}

altheon_face_enroller_t altheon_enroller_server(altheon_server_detector_cfg_t *cfg) {
    altheon_face_enroller_t en = { .capture = srv_enroll, .user = cfg };
    return en;
}

int altheon_vision_base_url(const char *ev, char *out, size_t n) {
    if (!ev || !out || strncmp(ev, "http", 4)) return -1;
    const char *p = strstr(ev, "://"); p = p ? strchr(p + 3, '/') : NULL;
    size_t L = p ? (size_t)(p - ev) : strlen(ev);
    if (L + 1 > n) return -1;
    memcpy(out, ev, L); out[L] = 0; return 0;
}

uint8_t *altheon_vision_fetch_backdrop(const char *base, const char *token, const char *camera, size_t *len) {
    if (!base || !len) return NULL;
    char url[200];
    if (camera && *camera) {
        for (const char *q = camera; *q; q++) if (!isalnum((unsigned char)*q) && *q != '_' && *q != '-') return NULL;
        snprintf(url, sizeof url, "%s/backdrop?camera=%s", base, camera);
    } else snprintf(url, sizeof url, "%s/backdrop", base);
    esp_http_client_config_t c = { .url = url, .method = HTTP_METHOD_GET, .timeout_ms = 10000 };
    if (!strncmp(url, "https", 5)) c.crt_bundle_attach = esp_crt_bundle_attach;
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return NULL;
    if (token) { char a[320]; snprintf(a, sizeof a, "Bearer %s", token); esp_http_client_set_header(h, "Authorization", a); }
    uint8_t *buf = NULL; size_t n = 0, cap = 0;
    if (esp_http_client_open(h, 0) == ESP_OK) {
        esp_http_client_fetch_headers(h);
        if (esp_http_client_get_status_code(h) == 200) {
            int r;
            do {
                if (n + 4096 > cap) {
                    if (cap >= 512 * 1024) { free(buf); buf = NULL; n = 0; break; }      // too big: refuse
                    uint8_t *nb = realloc(buf, cap = cap ? cap * 2 : 32 * 1024);
                    if (!nb) { free(buf); buf = NULL; n = 0; break; }
                    buf = nb;
                }
                r = esp_http_client_read(h, (char *)buf + n, 4096);
                if (r > 0) n += r;
            } while (r > 0);
        }
    }
    esp_http_client_close(h); esp_http_client_cleanup(h);
    if (buf && (n < 4 || buf[0] != 0xFF || buf[1] != 0xD8)) { free(buf); buf = NULL; n = 0; }   // JPEG only
    *len = n;
    return buf;
}

int altheon_vision_post(const char *base, const char *token, const char *path,
                        const char *body, char *resp, size_t resp_len) {
    if (!base || !path || !body) return -1;
    char url[200];
    if (snprintf(url, sizeof url, "%s%s", base, path) >= (int)sizeof url) return -1;
    esp_http_client_config_t c = { .url = url, .method = HTTP_METHOD_POST, .timeout_ms = 45000 };
    if (!strncmp(url, "https", 5)) c.crt_bundle_attach = esp_crt_bundle_attach;
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return -1;
    if (token) { char a[320]; snprintf(a, sizeof a, "Bearer %s", token); esp_http_client_set_header(h, "Authorization", a); }
    esp_http_client_set_header(h, "Content-Type", "application/json");
    int status = -1, len = (int)strlen(body);
    if (resp && resp_len) resp[0] = 0;
    if (esp_http_client_open(h, len) == ESP_OK) {
        if (esp_http_client_write(h, body, len) == len) {
            esp_http_client_fetch_headers(h);
            status = esp_http_client_get_status_code(h);
            if (resp && resp_len > 1) {
                int r, got = 0;
                while (got < (int)resp_len - 1 && (r = esp_http_client_read(h, resp + got, (int)resp_len - 1 - got)) > 0) got += r;
                resp[got] = 0;
            }
        }
    }
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    return status;
}

int altheon_vision_get(const char *base, const char *token, const char *path, char *resp, size_t resp_len) {
    if (!base || !path || !resp || resp_len < 2) return -1;
    char url[200];
    if (snprintf(url, sizeof url, "%s%s", base, path) >= (int)sizeof url) return -1;
    esp_http_client_config_t c = { .url = url, .timeout_ms = 20000 };
    if (!strncmp(url, "https", 5)) c.crt_bundle_attach = esp_crt_bundle_attach;
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return -1;
    if (token) { char a[320]; snprintf(a, sizeof a, "Bearer %s", token); esp_http_client_set_header(h, "Authorization", a); }
    int status = -1; resp[0] = 0;
    if (esp_http_client_open(h, 0) == ESP_OK) {
        esp_http_client_fetch_headers(h);
        status = esp_http_client_get_status_code(h);
        int r, got = 0;
        while (got < (int)resp_len - 1 && (r = esp_http_client_read(h, resp + got, (int)resp_len - 1 - got)) > 0) got += r;
        resp[got] = 0;
    }
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    return status;
}
