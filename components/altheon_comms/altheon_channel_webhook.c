// altheon_channel_webhook.c — universal channel / phone bridge.
// Altheon POSTs {channel,to,text} to your backend or companion phone app, which
// fans out to email/SMS or sends through the phone's own WhatsApp/Instagram.
#include "altheon_comms_channels.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"   // verify HTTPS servers (OpenAI, relay, Meta…)

#define TAG "altheon_webhook"

static void json_escape(const char *in, char *out, size_t n) {
    size_t o = 0;
    for (size_t i = 0; in && in[i] && o + 2 < n; i++) {
        char ch = in[i];
        if (ch == '"' || ch == '\\') { out[o++] = '\\'; out[o++] = ch; }
        else if (ch == '\n') { out[o++] = '\\'; out[o++] = 'n'; }
        else if (ch == '\r') { /* skip */ }
        else out[o++] = ch;
    }
    out[o] = '\0';
}

static int wh_send(const altheon_channel_t *self, const char *to, const char *text) {
    altheon_webhook_cfg_t *cfg = (altheon_webhook_cfg_t *)self->user;
    if (!cfg || !cfg->post_url) return -1;

    char esc[480]; json_escape(text, esc, sizeof(esc));
    char body[640];
    snprintf(body, sizeof(body),
        "{\"channel\":\"%s\",\"to\":\"%s\",\"text\":\"%s\"}",
        cfg->channel_tag ? cfg->channel_tag : self->name, to ? to : "", esc);

    esp_http_client_config_t c = { .crt_bundle_attach = esp_crt_bundle_attach, .url = cfg->post_url, .method = HTTP_METHOD_POST,
                                   .timeout_ms = 10000 };
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return -1;
    if (cfg->token) {
        char auth[320]; snprintf(auth, sizeof(auth), "Bearer %s", cfg->token);
        esp_http_client_set_header(h, "Authorization", auth);
    }
    esp_http_client_set_header(h, "Content-Type", "application/json");
    esp_http_client_set_post_field(h, body, strlen(body));
    esp_err_t e = esp_http_client_perform(h);
    int status = esp_http_client_get_status_code(h);
    esp_http_client_cleanup(h);
    return (e == ESP_OK && status < 300) ? 0 : -1;
}

static int wh_call(const altheon_channel_t *self, const char *to) {
    altheon_webhook_cfg_t *cfg = (altheon_webhook_cfg_t *)self->user;
    if (!cfg || !cfg->post_url) return -1;
    // The companion app/backend places the call in the right app (WhatsApp,
    // Instagram, dialer) for the given channel tag.
    char body[256];
    snprintf(body, sizeof(body),
        "{\"action\":\"call\",\"channel\":\"%s\",\"to\":\"%s\"}",
        cfg->channel_tag ? cfg->channel_tag : self->name, to ? to : "");
    esp_http_client_config_t c = { .crt_bundle_attach = esp_crt_bundle_attach, .url = cfg->post_url, .method = HTTP_METHOD_POST,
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

static int wh_read(const altheon_channel_t *self, char *out, size_t out_len) {
    altheon_webhook_cfg_t *cfg = (altheon_webhook_cfg_t *)self->user;
    if (!cfg || !cfg->read_url || !out) return -1;
    esp_http_client_config_t c = { .crt_bundle_attach = esp_crt_bundle_attach, .url = cfg->read_url, .method = HTTP_METHOD_GET,
                                   .timeout_ms = 10000 };
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return -1;
    if (cfg->token) {
        char auth[320]; snprintf(auth, sizeof(auth), "Bearer %s", cfg->token);
        esp_http_client_set_header(h, "Authorization", auth);
    }
    int total = -1;
    if (esp_http_client_open(h, 0) == ESP_OK) {
        esp_http_client_fetch_headers(h);
        int r = esp_http_client_read(h, out, out_len - 1);
        if (r >= 0) { out[r] = '\0'; total = r; }
    }
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    return total >= 0 ? 1 : -1;
}

altheon_channel_t altheon_channel_webhook(const char *name, altheon_webhook_cfg_t *cfg) {
    altheon_channel_t ch = { .name = name, .send = wh_send, .call = wh_call,
                            .read_recent = wh_read, .user = cfg };
    return ch;
}
