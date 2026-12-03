// altheon_flight_net.c — the HTTP side of flight tracking (adsb.lol).
#include "altheon_flight.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "cJSON.h"
#define TAG "altheon_flight"

static char *fetch(const char *url, const char *post_body) {
    esp_http_client_config_t c = { .crt_bundle_attach = esp_crt_bundle_attach, .url = url, .timeout_ms = 12000,
                                   .method = post_body ? HTTP_METHOD_POST : HTTP_METHOD_GET };
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return NULL;
    esp_http_client_set_header(h, "User-Agent", "Altheon-panel/1 (+github.com/ycamp78)");
    if (post_body) esp_http_client_set_header(h, "Content-Type", "application/json");
    int bl = post_body ? (int)strlen(post_body) : 0;
    char *buf = NULL; size_t cap = 0, len = 0;
    if (esp_http_client_open(h, bl) == ESP_OK && (!bl || esp_http_client_write(h, post_body, bl) == bl)) {
        esp_http_client_fetch_headers(h);
        int st = esp_http_client_get_status_code(h);
        if (st == 200) {
            for (;;) {
                if (len + 1025 > cap) { if (cap >= 64 * 1024) break; char *nb = realloc(buf, cap = cap ? cap * 2 : 4096); if (!nb) break; buf = nb; }
                int r = esp_http_client_read(h, buf + len, 1024);
                if (r <= 0) break;
                len += r;
            }
            if (buf) buf[len] = 0;
        } else ESP_LOGW(TAG, "HTTP %d for %s", st, url);
    }
    esp_http_client_cleanup(h);
    if (buf && !len) { free(buf); buf = NULL; }
    return buf;
}

esp_err_t altheon_flight_track(const char *query, char *out, size_t n) {
    char id[24], url[160];
    altheon_fl_kind_t k = altheon_flight_parse(query, id, sizeof id);
    if (k == ALTHEON_FL_BAD || altheon_flight_url(k, id, url, sizeof url)) {
        snprintf(out, n, "{\"found\":false,\"note\":\"say a flight number like AZ610, or a registration like EI-DTB\"}");
        return ESP_ERR_INVALID_ARG;
    }
    char *aj = fetch(url, NULL);
    if (!aj) { snprintf(out, n, "{\"found\":false,\"note\":\"flight data not reachable right now\"}"); return ESP_FAIL; }
    char *rj = NULL;
    cJSON *a = cJSON_Parse(aj);
    const cJSON *p = cJSON_GetArrayItem(cJSON_GetObjectItem(a, "ac"), 0);
    const cJSON *fl = cJSON_GetObjectItem(p, "flight"), *la = cJSON_GetObjectItem(p, "lat"), *lo = cJSON_GetObjectItem(p, "lon");
    if (cJSON_IsString(fl) && cJSON_IsNumber(la) && cJSON_IsNumber(lo)) {
        char cs[16]; snprintf(cs, sizeof cs, "%s", fl->valuestring); for (int i = strlen(cs) - 1; i >= 0 && cs[i] == ' '; i--) cs[i] = 0;
        char *body = altheon_flight_route_body(cs, la->valuedouble, lo->valuedouble);
        if (body) { rj = fetch(ALTHEON_FLIGHT_API "/api/0/routeset", body); free(body); }
    }
    cJSON_Delete(a);
    altheon_flight_summary(query, aj, rj, out, n);
    free(aj); free(rj);
    return ESP_OK;
}
