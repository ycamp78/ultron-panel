// altheon_router_homeassistant.c — universal router control via Home Assistant.
#include "altheon_router_backends.h"
#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"   // verify HTTPS servers (OpenAI, relay, Meta…)

#define TAG "altheon_ha"

static esp_err_t ha_call_switch(altheon_ha_cfg_t *cfg, const char *service,
                                const char *entity_id) {
    if (!cfg || !cfg->base_url || !cfg->token) return ESP_ERR_INVALID_STATE;
    char url[160], auth[320], body[160];
    snprintf(url, sizeof(url), "%s/api/services/switch/%s", cfg->base_url, service);
    snprintf(auth, sizeof(auth), "Bearer %s", cfg->token);
    snprintf(body, sizeof(body), "{\"entity_id\":\"%s\"}", entity_id);

    esp_http_client_config_t c = { .crt_bundle_attach = esp_crt_bundle_attach, .url = url, .method = HTTP_METHOD_POST, .timeout_ms = 8000 };
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return ESP_FAIL;
    esp_http_client_set_header(h, "Authorization", auth);
    esp_http_client_set_header(h, "Content-Type", "application/json");
    esp_http_client_set_post_field(h, body, strlen(body));
    esp_err_t e = esp_http_client_perform(h);
    int status = esp_http_client_get_status_code(h);
    esp_http_client_cleanup(h);
    if (e != ESP_OK || status >= 300) {
        ESP_LOGE(TAG, "HA %s %s failed (err=%d status=%d)", service, entity_id, e, status);
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "HA switch.%s %s ok", service, entity_id);
    return ESP_OK;
}

static esp_err_t ha_pause(const altheon_router_backend_t *self, const char *entity) {
    return ha_call_switch((altheon_ha_cfg_t *)self->user, "turn_off", entity);
}
static esp_err_t ha_resume(const altheon_router_backend_t *self, const char *entity) {
    return ha_call_switch((altheon_ha_cfg_t *)self->user, "turn_on", entity);
}

// Best-effort client list via /api/states (filters device_tracker that are
// "home"). Kept minimal; extend the JSON parse to your HA setup as needed.
static int ha_list_clients(const altheon_router_backend_t *self,
                           altheon_client_t *out, int max) {
    (void)self; (void)out; (void)max;
    // Implement with esp_http_client GET /api/states + a JSON parser (cJSON).
    // Left as a hook so you map device_tracker/<name> -> mac in your setup.
    return 0;
}

altheon_router_backend_t altheon_router_homeassistant(altheon_ha_cfg_t *cfg) {
    altheon_router_backend_t b = {
        .name = "home_assistant",
        .pause = ha_pause,
        .resume = ha_resume,
        .list_clients = ha_list_clients,
        .user = cfg,
    };
    return b;
}
