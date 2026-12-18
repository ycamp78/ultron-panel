// altheon_photo.c — keeps the photos (flash storage) and takes them from Altheon for Windows (port 8081).
//   GET  /ping                        "altheon-photo 1"  (so the computer can find the panel)
//   POST /p?key=blue  (+ header X-Altheon-Pass: the panel's setup password)   body: the photo file
//   DELETE /p?key=blue
// The password travels over your home network without encryption: use it only at home.
#include "altheon_photo.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "altheon_config.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_spiffs.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "photo";
#define PORT 8081
#define BASE "/photos"
static const char *KEYS[] = { "blue", "cyan", "silver", "green", "red", "violet", "pink" };    // the faces' skins, as in altheon_face.c

static altheon_photo_cb_t s_changed;
static httpd_handle_t s_h;
static bool s_mounted;
static int s_bad;
static int64_t s_lock_until;

static bool mount(void) {
    if (s_mounted) return true;
    esp_vfs_spiffs_conf_t c = { .base_path = BASE, .partition_label = "storage", .max_files = 4, .format_if_mount_failed = true };
    if (esp_vfs_spiffs_register(&c) != ESP_OK) { ESP_LOGW(TAG, "storage could not be mounted"); return false; }
    s_mounted = true;
    return true;
}
static bool key_ok(const char *k) { for (unsigned i = 0; i < sizeof KEYS / sizeof KEYS[0]; i++) if (k && !strcmp(k, KEYS[i])) return true; return false; }
static void path(char *o, size_t n, const char *k, bool tmp) { snprintf(o, n, BASE "/%s", tmp ? "up.tmp" : k); if (!tmp) { size_t l = strlen(o); snprintf(o + l, n - l, ".bin"); } }

bool altheon_photo_load(const char *key, altheon_photo_t *p) {
    if (!key_ok(key) || !mount()) return false;
    char f[40]; path(f, sizeof f, key, false);
    FILE *fp = fopen(f, "rb");
    if (!fp) return false;
    uint8_t *b = heap_caps_malloc(ALTHEON_PHOTO_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);     // 107 KB: not in internal RAM
    if (!b) { fclose(fp); return false; }
    size_t n = fread(b, 1, ALTHEON_PHOTO_BYTES + 1, fp);
    fclose(fp);
    bool ok = altheon_photo_parse(b, n, p);
    free(b);
    return ok;
}

static bool same(const char *a, const char *b) {              // no early exit
    size_t la = strlen(a), lb = strlen(b); unsigned d = la != lb;
    for (size_t i = 0; i < lb; i++) d |= (unsigned)(a[i < la ? i : 0] ^ b[i]);
    return d == 0;
}
static bool authed(httpd_req_t *r) {
    if (esp_timer_get_time() < s_lock_until) return false;
    char v[80] = "";
    httpd_req_get_hdr_value_str(r, "X-Altheon-Pass", v, sizeof v);
    if (v[0] && same(v, altheon_config_get("setup_pass", "altheon1234"))) { s_bad = 0; return true; }
    if (++s_bad >= 5) { s_bad = 0; s_lock_until = esp_timer_get_time() + 300LL * 1000000; }
    return false;
}
static esp_err_t deny(httpd_req_t *r, const char *code, const char *msg) { httpd_resp_set_status(r, code); return httpd_resp_sendstr(r, msg); }
static bool query_key(httpd_req_t *r, char *k, size_t n) {
    char q[48] = "";
    if (httpd_req_get_url_query_str(r, q, sizeof q) != ESP_OK) return false;
    return httpd_query_key_value(q, "key", k, n) == ESP_OK && key_ok(k);
}
static esp_err_t h_ping(httpd_req_t *r) { return httpd_resp_sendstr(r, "altheon-photo 1"); }
static esp_err_t h_post(httpd_req_t *r) {
    char k[12];
    if (!query_key(r, k, sizeof k)) return deny(r, "400 Bad Request", "unknown face");
    if (!authed(r)) return deny(r, "403 Forbidden", "wrong password, or too many tries (wait 5 minutes)");
    if (r->content_len != ALTHEON_PHOTO_BYTES) return deny(r, "400 Bad Request", "the photo file has the wrong size");
    if (!mount()) return deny(r, "500 Internal Server Error", "the panel's storage is not working");
    char tmp[40], dst[40]; path(tmp, sizeof tmp, k, true); path(dst, sizeof dst, k, false);
    FILE *fp = fopen(tmp, "wb");
    if (!fp) return deny(r, "500 Internal Server Error", "could not write");
    char buf[1024]; size_t left = r->content_len, total = 0; bool good = true;
    while (left) {
        int n = httpd_req_recv(r, buf, left < sizeof buf ? left : sizeof buf);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (n <= 0) { good = false; break; }
        if (total == 0 && (n < 4 || memcmp(buf, "ALTP", 4))) { good = false; break; }
        if (fwrite(buf, 1, n, fp) != (size_t)n) { good = false; break; }
        left -= n; total += n;
    }
    fclose(fp);
    if (!good) { unlink(tmp); return deny(r, "400 Bad Request", "the photo did not arrive whole"); }
    unlink(dst);
    if (rename(tmp, dst) != 0) { unlink(tmp); return deny(r, "500 Internal Server Error", "could not save"); }
    ESP_LOGI(TAG, "photo saved for %s", k);
    if (s_changed) s_changed();
    return httpd_resp_sendstr(r, "ok");
}
static esp_err_t h_delete(httpd_req_t *r) {
    char k[12];
    if (!query_key(r, k, sizeof k)) return deny(r, "400 Bad Request", "unknown face");
    if (!authed(r)) return deny(r, "403 Forbidden", "wrong password, or too many tries (wait 5 minutes)");
    if (mount()) { char f[40]; path(f, sizeof f, k, false); unlink(f); }
    if (s_changed) s_changed();
    return httpd_resp_sendstr(r, "ok");
}

static void net_task(void *a) {                                  // waits for an address, then serves
    for (;;) {
        esp_netif_t *f = esp_netif_get_default_netif(); esp_netif_ip_info_t ip;
        if (f && esp_netif_get_ip_info(f, &ip) == ESP_OK && ip.ip.addr) break;
        vTaskDelay(pdMS_TO_TICKS(4000));
    }
    httpd_config_t c = HTTPD_DEFAULT_CONFIG();
    c.server_port = PORT; c.ctrl_port = 32791; c.max_open_sockets = 3; c.lru_purge_enable = true; c.stack_size = 6144;
    if (httpd_start(&s_h, &c) == ESP_OK) {
        const httpd_uri_t u[] = { { .uri = "/ping", .method = HTTP_GET, .handler = h_ping }, { .uri = "/p", .method = HTTP_POST, .handler = h_post },
                                  { .uri = "/p", .method = HTTP_DELETE, .handler = h_delete } };
        for (int i = 0; i < 3; i++) httpd_register_uri_handler(s_h, &u[i]);
        ESP_LOGI(TAG, "photo upload on port %d", PORT);
    } else s_h = NULL;
    vTaskDelete(NULL);
}
void altheon_photo_start(altheon_photo_cb_t changed) {
    s_changed = changed;
    if (!s_h && xTaskCreate(net_task, "photo_net", 3072, NULL, 3, NULL) != pdPASS) ESP_LOGW(TAG, "could not start");
}
