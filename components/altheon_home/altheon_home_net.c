// altheon_home_net.c — Home Assistant requests for the home page.
#include "altheon_home.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#define TAG "altheon_home"

static esp_http_client_handle_t open_req(const char *url, const char *token, bool post) {
    esp_http_client_config_t c = { .url = url, .method = post ? HTTP_METHOD_POST : HTTP_METHOD_GET, .timeout_ms = 8000 };
    if (!strncmp(url, "https", 5)) c.crt_bundle_attach = esp_crt_bundle_attach;
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (h && token) { char a[320]; snprintf(a, sizeof a, "Bearer %s", token); esp_http_client_set_header(h, "Authorization", a); }
    return h;
}

esp_err_t altheon_home_refresh(const char *base, const char *token, altheon_home_item_t *out, int max, int *count) {
    if (!base || !token || !*token) return ESP_ERR_INVALID_STATE;
    char url[192]; snprintf(url, sizeof url, "%s/api/states", base);
    esp_http_client_handle_t h = open_req(url, token, false);
    if (!h) return ESP_FAIL;
    char *buf = NULL; size_t n = 0, cap = 0; esp_err_t ret = ESP_FAIL;
    if (esp_http_client_open(h, 0) == ESP_OK) {
        esp_http_client_fetch_headers(h);
        if (esp_http_client_get_status_code(h) == 200) {
            int r;
            do {
                if (n + 2049 > cap) { if (cap >= 512 * 1024) break; char *nb = realloc(buf, cap = cap ? cap * 2 : 16384); if (!nb) break; buf = nb; }
                r = esp_http_client_read(h, buf + n, 2048); if (r > 0) n += r;
            } while (r > 0);
            if (buf) { buf[n] = 0; *count = altheon_home_parse(buf, out, max); ret = ESP_OK; }
        } else ESP_LOGW(TAG, "Home Assistant answered %d", esp_http_client_get_status_code(h));
    }
    esp_http_client_cleanup(h); free(buf);
    return ret;
}

esp_err_t altheon_home_call(const char *base, const char *token, const altheon_home_item_t *it, const char *action, float value) {
    char path[96], url[224]; char *body = NULL;
    if (!base || !token || altheon_home_service(it, action, value, path, sizeof path, &body)) return ESP_ERR_INVALID_ARG;
    snprintf(url, sizeof url, "%s%s", base, path);
    esp_http_client_handle_t h = open_req(url, token, true);
    if (!h) { free(body); return ESP_FAIL; }
    esp_http_client_set_header(h, "Content-Type", "application/json");
    esp_http_client_set_post_field(h, body, strlen(body));
    esp_err_t e = esp_http_client_perform(h);
    int st = esp_http_client_get_status_code(h);
    esp_http_client_cleanup(h); free(body);
    ESP_LOGI(TAG, "%s %s -> %d", it->entity, action, st);
    return (e == ESP_OK && st < 300) ? ESP_OK : ESP_FAIL;
}

esp_err_t altheon_home_play_url(const char *base, const char *token, const char *entity, const char *url) {
    char body[400], u[224];
    if (!base || !token || altheon_home_play_body(entity, url, body, sizeof body)) return ESP_ERR_INVALID_ARG;
    snprintf(u, sizeof u, "%s/api/services/media_player/play_media", base);
    esp_http_client_handle_t h = open_req(u, token, true);
    if (!h) return ESP_FAIL;
    esp_http_client_set_header(h, "Content-Type", "application/json");
    esp_http_client_set_post_field(h, body, strlen(body));
    esp_err_t e = esp_http_client_perform(h);
    int st = esp_http_client_get_status_code(h);
    esp_http_client_cleanup(h);
    return (e == ESP_OK && st < 300) ? ESP_OK : ESP_FAIL;
}

esp_err_t altheon_home_post(const char *base, const char *token, const char *path, const char *body) {
    char u[224];
    if (!base || !token || !path || !body) return ESP_ERR_INVALID_ARG;
    snprintf(u, sizeof u, "%s%s", base, path);
    esp_http_client_handle_t h = open_req(u, token, true);
    if (!h) return ESP_FAIL;
    esp_http_client_set_header(h, "Content-Type", "application/json");
    esp_http_client_set_post_field(h, body, strlen(body));
    esp_err_t e = esp_http_client_perform(h);
    int st = esp_http_client_get_status_code(h);
    esp_http_client_cleanup(h);
    return (e == ESP_OK && st < 300) ? ESP_OK : ESP_FAIL;
}
esp_err_t altheon_home_play_media(const char *base, const char *token, const char *entity, const char *url) {
    char body[400];
    if (altheon_home_play_body_ex(entity, url, false, body, sizeof body)) return ESP_ERR_INVALID_ARG;
    return altheon_home_post(base, token, "/api/services/media_player/play_media", body);
}
