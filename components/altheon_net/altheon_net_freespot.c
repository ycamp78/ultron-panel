// altheon_net_freespot.c — automatic connection to open (free) Wi-Fi hotspots.
//
// PURPOSE
// ───────────────────────────────────────────────────────────────────────────
// When Altheon has no internet and no saved networks are in range, this module
// scans for open (no-auth) Wi-Fi networks and connects to the strongest one
// that passes a minimum quality threshold.  If the portal needs a click-through
// (the typical "accept terms" page found in hotels, cafés, airports), it
// attempts a simple portal bypass:
//   1. Performs the generate_204 probe to detect captive portal.
//   2. If a portal is detected, fetches the redirect URL and looks for a
//      common "accept" or "connect" button POST form.
//   3. If the form pattern is found, submits it automatically and re-checks.
//
// SAFETY NOTES
// ───────────────────────────────────────────────────────────────────────────
// • Altheon ONLY connects to OPEN (unencrypted) networks this way. It never
//   attempts to crack or guess WPA passwords for unknown networks.
// • The portal bypass is limited to simple "accept terms" forms — it does NOT
//   enter credentials, payment details, or personal information.
// • The user can disable this feature by setting freespot_enabled = false in
//   NVS (or via the agent tool "disable_freespot").
// • If the open network provides only a walled-garden with no internet (some
//   venues), Altheon will detect this, disconnect, and try the next candidate.
// • This runs only after all saved networks have been tried and failed.

#include "altheon_net.h"
#include "esp_wifi.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"   // verify HTTPS servers (OpenAI, relay, Meta…)
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdio.h>

#define TAG          "altheon_freespot"
#define NVS_NS_FREE  "altheon_free"
#define MAX_SCAN     20
#define MIN_RSSI     (-80)       // dBm — ignore very weak networks
#define PORTAL_CHECK_URL "http://connectivitycheck.gstatic.com/generate_204"
#define PORTAL_ACCEPT_TIMEOUT_MS 8000

// ── NVS helpers ───────────────────────────────────────────────────────────────

static bool freespot_is_enabled(void) {
    nvs_handle_t h;
    if (nvs_open(NVS_NS_FREE, NVS_READONLY, &h) != ESP_OK) return true; // default ON
    uint8_t v = 1; nvs_get_u8(h, "enabled", &v); nvs_close(h);
    return v != 0;
}

void altheon_freespot_set_enabled(bool en) {
    nvs_handle_t h;
    if (nvs_open(NVS_NS_FREE, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, "enabled", en ? 1 : 0); nvs_commit(h); nvs_close(h);
    ESP_LOGI(TAG, "freespot %s", en ? "ENABLED" : "DISABLED");
}

// ── Captive portal ────────────────────────────────────────────────────────────

// Returns true if internet is reachable WITHOUT a portal.
static bool check_internet(void) {
    esp_http_client_config_t c = { .crt_bundle_attach = esp_crt_bundle_attach,
        .url = PORTAL_CHECK_URL,
        .timeout_ms = 5000,
        .disable_auto_redirect = true,   // we want the raw 204 / redirect
    };
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return false;
    bool ok = false;
    if (esp_http_client_perform(h) == ESP_OK) {
        int code = esp_http_client_get_status_code(h);
        ok = (code == 204);  // pure internet; a portal returns 200/302
    }
    esp_http_client_cleanup(h);
    return ok;
}

// Attempt a simple "accept terms" portal bypass.
// Many free hotspot portals (café, hotel, airport) have a form like:
//   POST /portal/login  with  accept=true  or  button=Connect
// We fetch the redirect URL and look for a <form> with a simple action.
// Returns true if internet becomes reachable afterwards.
static bool try_portal_accept(void) {
    // Step 1: get the redirect URL from the portal probe
    char redirect[256] = {0};
    {
        esp_http_client_config_t c = { .crt_bundle_attach = esp_crt_bundle_attach,
            .url = PORTAL_CHECK_URL,
            .timeout_ms = PORTAL_ACCEPT_TIMEOUT_MS,
            .disable_auto_redirect = false,
        };
        esp_http_client_handle_t h = esp_http_client_init(&c);
        if (!h) return false;
        esp_http_client_perform(h);
        // After following redirect, the final URL is the portal page.
        // ESP-IDF API: writes the URL into our buffer and returns esp_err_t.
        if (esp_http_client_get_url(h, redirect, (int)sizeof redirect) != ESP_OK)
            redirect[0] = '\0';
        esp_http_client_cleanup(h);
    }
    if (!redirect[0]) return false;
    ESP_LOGI(TAG, "portal page: %s", redirect);

    // Step 2: fetch the portal page and look for a <form action="..."> pattern
    char action[256] = {0};
    {
        static char body[4096];
        esp_http_client_config_t c = { .crt_bundle_attach = esp_crt_bundle_attach, .url = redirect, .timeout_ms = PORTAL_ACCEPT_TIMEOUT_MS };
        esp_http_client_handle_t h = esp_http_client_init(&c);
        if (!h) return false;
        if (esp_http_client_open(h, 0) == ESP_OK) {
            esp_http_client_fetch_headers(h);
            int r = esp_http_client_read(h, body, sizeof body - 1);
            if (r > 0) {
                body[r] = '\0';
                // Look for <form ... action="SOMETHING"
                const char *fa = strcasestr(body, "<form");
                if (fa) {
                    const char *ac = strcasestr(fa, "action=\"");
                    if (ac) {
                        ac += 8;
                        const char *end = strchr(ac, '"');
                        if (end) {
                            size_t len = (size_t)(end - ac);
                            if (len < sizeof action) {
                                memcpy(action, ac, len); action[len] = '\0';
                            }
                        }
                    }
                }
            }
        }
        esp_http_client_cleanup(h);
    }

    // If the action is a relative path, build an absolute URL from the redirect base.
    char post_url[256] = {0};
    if (action[0] == '/') {
        // e.g. redirect = "http://portal.example.com/landing"
        // action = "/accept" → "http://portal.example.com/accept"
        const char *host_end = strchr(redirect + 7, '/');   // skip "http://"
        if (host_end) {
            size_t base_len = (size_t)(host_end - redirect);
            if (base_len + strlen(action) < sizeof post_url) {
                memcpy(post_url, redirect, base_len);
                strcat(post_url, action);
            }
        }
    } else if (action[0]) {
        strncpy(post_url, action, sizeof post_url - 1);
    }

    if (!post_url[0]) {
        // No form action found — try a common fallback POST body
        strncpy(post_url, redirect, sizeof post_url - 1);
    }

    ESP_LOGI(TAG, "attempting portal accept POST → %s", post_url);

    // Step 3: POST the "accept" form with common field names
    const char *fields = "accept=true&button=Connect&terms=1&submit=1";
    {
        esp_http_client_config_t c = { .crt_bundle_attach = esp_crt_bundle_attach,
            .url = post_url,
            .method = HTTP_METHOD_POST,
            .timeout_ms = PORTAL_ACCEPT_TIMEOUT_MS,
        };
        esp_http_client_handle_t h = esp_http_client_init(&c);
        if (!h) return false;
        esp_http_client_set_header(h, "Content-Type", "application/x-www-form-urlencoded");
        esp_http_client_set_post_field(h, fields, strlen(fields));
        esp_http_client_perform(h);
        esp_http_client_cleanup(h);
    }

    // Step 4: re-check internet
    vTaskDelay(pdMS_TO_TICKS(2000));
    bool ok = check_internet();
    ESP_LOGI(TAG, "portal accept result: %s", ok ? "ONLINE" : "still captive");
    return ok;
}

// ── Main scan-and-connect ─────────────────────────────────────────────────────

// Try to connect to the best open (no-auth) network in range.
// Returns true if we end up online.
bool altheon_freespot_try(void) {
    if (!freespot_is_enabled()) return false;
    ESP_LOGI(TAG, "scanning for free hotspots…");

    wifi_scan_config_t sc = {
        .ssid = NULL, .bssid = NULL, .channel = 0,
        .show_hidden = false,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE,
    };
    esp_wifi_scan_start(&sc, true);  // blocking scan

    uint16_t n = MAX_SCAN;
    wifi_ap_record_t records[MAX_SCAN];
    esp_wifi_scan_get_ap_records(&n, records);

    // Sort open networks by RSSI (strongest first)
    for (int i = 0; i < (int)n - 1; i++)
        for (int j = i+1; j < (int)n; j++)
            if (records[j].rssi > records[i].rssi) {
                wifi_ap_record_t tmp = records[i]; records[i] = records[j]; records[j] = tmp;
            }

    for (int i = 0; i < (int)n; i++) {
        if (records[i].authmode != WIFI_AUTH_OPEN) continue;
        if (records[i].rssi < MIN_RSSI) continue;
        const char *ssid = (const char *)records[i].ssid;
        if (!ssid[0]) continue;

        ESP_LOGI(TAG, "trying open network '%s' rssi=%d", ssid, records[i].rssi);

        wifi_config_t wc = {0};
        strncpy((char*)wc.sta.ssid, ssid, sizeof wc.sta.ssid - 1);
        wc.sta.threshold.authmode = WIFI_AUTH_OPEN;
        esp_wifi_set_config(WIFI_IF_STA, &wc);
        esp_wifi_connect();

        // Wait up to 8 s for IP
        for (int wait = 0; wait < 80; wait++) {
            vTaskDelay(pdMS_TO_TICKS(100));
            if (altheon_net_state() == ALTHEON_NET_ONLINE || altheon_net_state() == ALTHEON_NET_CAPTIVE) break;
        }

        if (altheon_net_state() == ALTHEON_NET_ONLINE) {
            ESP_LOGI(TAG, "connected to free hotspot '%s'", ssid);
            return true;
        }

        if (altheon_net_state() == ALTHEON_NET_CAPTIVE) {
            ESP_LOGW(TAG, "captive portal detected on '%s' — attempting auto-accept", ssid);
            if (try_portal_accept()) return true;
            // Portal defeat failed — this network is walled-garden; try next.
            ESP_LOGW(TAG, "portal on '%s' not auto-acceptable — skipping", ssid);
        }

        // Disconnect and try next
        esp_wifi_disconnect();
        vTaskDelay(pdMS_TO_TICKS(1000));
    }

    ESP_LOGW(TAG, "no usable free hotspot found");
    return false;
}
