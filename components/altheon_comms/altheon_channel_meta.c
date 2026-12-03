// altheon_channel_meta.c — WhatsApp + Instagram via Meta Graph API.
#include "altheon_comms_channels.h"
#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"   // verify HTTPS servers (OpenAI, relay, Meta…)

#define TAG "altheon_meta"

// Minimal JSON string escaping for message bodies.
static void json_escape(const char *in, char *out, size_t n) {
    size_t o = 0;
    for (size_t i = 0; in && in[i] && o + 2 < n; i++) {
        char ch = in[i];
        if (ch == '"' || ch == '\\') { out[o++] = '\\'; out[o++] = ch; }
        else if (ch == '\n') { out[o++] = '\\'; out[o++] = 'n'; }
        else if (ch == '\r') { /* skip */ }
        else if (ch == '\t') { out[o++] = '\\'; out[o++] = 't'; }
        else out[o++] = ch;
    }
    out[o] = '\0';
}

static int graph_post(const char *url, const char *token, const char *body) {
    esp_http_client_config_t c = { .crt_bundle_attach = esp_crt_bundle_attach, .url = url, .method = HTTP_METHOD_POST,
                                   .timeout_ms = 10000 };
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return -1;
    char auth[320]; snprintf(auth, sizeof(auth), "Bearer %s", token ? token : "");
    esp_http_client_set_header(h, "Authorization", auth);
    esp_http_client_set_header(h, "Content-Type", "application/json");
    esp_http_client_set_post_field(h, body, strlen(body));
    esp_err_t e = esp_http_client_perform(h);
    int status = esp_http_client_get_status_code(h);
    esp_http_client_cleanup(h);
    if (e != ESP_OK || status >= 300) {
        ESP_LOGE(TAG, "graph POST failed (err=%d status=%d)", e, status);
        return -1;
    }
    return 0;
}

// --- WhatsApp ---
static int wa_send(const altheon_channel_t *self, const char *to, const char *text) {
    altheon_wa_cfg_t *cfg = (altheon_wa_cfg_t *)self->user;
    if (!cfg || !cfg->phone_number_id) return -1;
    char url[160], body[640], esc[480];
    json_escape(text, esc, sizeof(esc));
    snprintf(url, sizeof(url), "https://graph.facebook.com/%s/%s/messages",
             cfg->graph_version ? cfg->graph_version : "v20.0", cfg->phone_number_id);
    snprintf(body, sizeof(body),
        "{\"messaging_product\":\"whatsapp\",\"to\":\"%s\","
        "\"type\":\"text\",\"text\":{\"body\":\"%s\"}}", to, esc);
    return graph_post(url, cfg->access_token, body);
}

altheon_channel_t altheon_channel_whatsapp(altheon_wa_cfg_t *cfg) {
    altheon_channel_t ch = { .name = "whatsapp", .send = wa_send, .user = cfg };
    return ch;
}

// --- Instagram ---
static int ig_send(const altheon_channel_t *self, const char *to, const char *text) {
    altheon_ig_cfg_t *cfg = (altheon_ig_cfg_t *)self->user;
    if (!cfg || !cfg->ig_user_id) return -1;
    char url[160], body[640], esc[480];
    json_escape(text, esc, sizeof(esc));
    snprintf(url, sizeof(url), "https://graph.facebook.com/%s/%s/messages",
             cfg->graph_version ? cfg->graph_version : "v20.0", cfg->ig_user_id);
    snprintf(body, sizeof(body),
        "{\"recipient\":{\"id\":\"%s\"},\"message\":{\"text\":\"%s\"}}", to, esc);
    return graph_post(url, cfg->access_token, body);
}

altheon_channel_t altheon_channel_instagram(altheon_ig_cfg_t *cfg) {
    altheon_channel_t ch = { .name = "instagram", .send = ig_send, .user = cfg };
    return ch;
}
