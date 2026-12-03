// altheon_netguard.c — device scheduler, pause enforcement, unknown-device scan.
#include "altheon_netguard.h"

#include <string.h>
#include <stdio.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_log.h"

#define TAG "altheon_netguard"

typedef struct {
    uint8_t  days;
    uint16_t start_min;
    uint16_t end_min;
    bool     used;
} window_t;

typedef struct {
    char   name[24];
    char   mac[18];
    window_t windows[ALTHEON_MAX_WINDOWS];
    bool   paused;             // current enforced state
    int64_t pending_pause_us;  // 0 = none; time at which to actually pause
    int64_t manual_resume_us;  // for pause_now(minutes); 0 = none
    bool   used;
} device_t;

static struct {
    altheon_netguard_config_t cfg;
    altheon_router_backend_t  backend;
    bool has_backend;
    device_t devices[ALTHEON_MAX_DEVICES];
    char known[ALTHEON_MAX_KNOWN_MACS][18];
    int  n_known;
    char seen[ALTHEON_MAX_KNOWN_MACS][18]; // already-alerted unknowns
    int  n_seen;
    int64_t last_scan_us;
    TaskHandle_t task;
} N;

static device_t *find_dev(const char *name) {
    for (int i = 0; i < ALTHEON_MAX_DEVICES; i++)
        if (N.devices[i].used && strcmp(N.devices[i].name, name) == 0)
            return &N.devices[i];
    return NULL;
}

static void say(const char *t) {
    if (N.cfg.speak && t) N.cfg.speak(t, N.cfg.ctx);
    ESP_LOGI(TAG, "SAY: %s", t ? t : "");
}
static void alert(const char *title, const char *body) {
    if (N.cfg.alert) N.cfg.alert(title, body, N.cfg.ctx);
    ESP_LOGW(TAG, "ALERT: %s — %s", title, body);
}

static esp_err_t do_pause(device_t *d) {
    if (!N.has_backend || !N.backend.pause) return ESP_ERR_INVALID_STATE;
    esp_err_t e = N.backend.pause(&N.backend, d->mac);
    if (e == ESP_OK) { d->paused = true; ESP_LOGW(TAG, "paused %s (%s)", d->name, d->mac); }
    else ESP_LOGE(TAG, "pause failed for %s: %d", d->name, e);
    return e;
}
static esp_err_t do_resume(device_t *d) {
    if (!N.has_backend || !N.backend.resume) return ESP_ERR_INVALID_STATE;
    esp_err_t e = N.backend.resume(&N.backend, d->mac);
    if (e == ESP_OK) { d->paused = false; ESP_LOGW(TAG, "resumed %s (%s)", d->name, d->mac); }
    return e;
}

// Is `minute_of_day` inside [start,end), honoring overnight wrap?
static bool in_window(uint16_t m, uint16_t start, uint16_t end) {
    if (start == end) return false;
    if (start < end)  return m >= start && m < end;
    return m >= start || m < end; // overnight
}

static bool scheduled_pause_active(device_t *d, const struct tm *lt) {
    uint16_t m = lt->tm_hour * 60 + lt->tm_min;
    uint8_t  day_bit = ALTHEON_DAY(lt->tm_wday);
    for (int i = 0; i < ALTHEON_MAX_WINDOWS; i++) {
        window_t *w = &d->windows[i];
        if (!w->used) continue;
        // For overnight windows the "day" is the start day.
        if (!(w->days & day_bit)) {
            // allow the tail of an overnight window that started yesterday
            if (w->start_min > w->end_min) {
                uint8_t ybit = ALTHEON_DAY((lt->tm_wday + 6) % 7);
                if ((w->days & ybit) && m < w->end_min) return true;
            }
            continue;
        }
        if (in_window(m, w->start_min, w->end_min)) return true;
    }
    return false;
}

static void enforce(void) {
    time_t now = time(NULL);
    struct tm lt;
    localtime_r(&now, &lt);
    int64_t us = esp_timer_get_time();

    for (int i = 0; i < ALTHEON_MAX_DEVICES; i++) {
        device_t *d = &N.devices[i];
        if (!d->used) continue;

        // Manual timed pause expiry
        if (d->manual_resume_us && us >= d->manual_resume_us) {
            d->manual_resume_us = 0;
            do_resume(d);
            continue;
        }
        if (d->manual_resume_us) continue; // manual pause in effect; skip schedule

        bool should_pause = scheduled_pause_active(d, &lt);

        if (should_pause && !d->paused) {
            if (d->pending_pause_us == 0) {
                // announce, then pause after grace
                char line[96];
                snprintf(line, sizeof(line),
                         "Bedtime. %s going offline in %u minutes. Wrap it up.",
                         d->name, (unsigned)(N.cfg.pause_grace_s / 60));
                say(line);
                d->pending_pause_us = us + (int64_t)N.cfg.pause_grace_s * 1000000;
            } else if (us >= d->pending_pause_us) {
                do_pause(d);
                d->pending_pause_us = 0;
            }
        } else if (!should_pause && d->paused) {
            do_resume(d);
            d->pending_pause_us = 0;
        } else if (!should_pause) {
            d->pending_pause_us = 0; // window ended during grace: cancel
        }
    }
}

static bool known_mac(const char *mac) {
    for (int i = 0; i < N.n_known; i++)
        if (strcasecmp(N.known[i], mac) == 0) return true;
    return false;
}
static bool already_seen(const char *mac) {
    for (int i = 0; i < N.n_seen; i++)
        if (strcasecmp(N.seen[i], mac) == 0) return true;
    return false;
}

static void scan_unknown(void) {
    if (!N.has_backend || !N.backend.list_clients) return;
    altheon_client_t clients[32];
    int n = N.backend.list_clients(&N.backend, clients, 32);
    for (int i = 0; i < n; i++) {
        if (known_mac(clients[i].mac) || already_seen(clients[i].mac)) continue;
        if (N.n_seen < ALTHEON_MAX_KNOWN_MACS) {
            strncpy(N.seen[N.n_seen], clients[i].mac, 17);
            N.seen[N.n_seen][17] = '\0';
            N.n_seen++;
        }
        char body[96];
        snprintf(body, sizeof(body), "Unknown device joined: %s (%s) %s",
                 clients[i].name[0] ? clients[i].name : "?",
                 clients[i].mac, clients[i].ip);
        alert("New device on your network", body);
    }
}

static void task_fn(void *arg) {
    (void)arg;
    for (;;) {
        enforce();
        int64_t us = esp_timer_get_time();
        if (us - N.last_scan_us >= (int64_t)N.cfg.scan_interval_s * 1000000) {
            scan_unknown();
            N.last_scan_us = us;
        }
        vTaskDelay(pdMS_TO_TICKS(15000)); // enforce every 15s; scan on its cadence
    }
}

esp_err_t altheon_netguard_init(const altheon_netguard_config_t *cfg) {
    memset(&N, 0, sizeof(N));
    if (cfg) N.cfg = *cfg;
    if (N.cfg.scan_interval_s == 0) N.cfg.scan_interval_s = 60;
    if (N.cfg.pause_grace_s == 0)   N.cfg.pause_grace_s = 120;
    if (xTaskCreate(task_fn, "altheon_netguard", 6144, NULL, 4, &N.task) != pdPASS)
        return ESP_FAIL;
    ESP_LOGI(TAG, "init ok (scan=%us grace=%us)",
             N.cfg.scan_interval_s, N.cfg.pause_grace_s);
    return ESP_OK;
}

esp_err_t altheon_netguard_set_backend(const altheon_router_backend_t *backend) {
    if (!backend) return ESP_ERR_INVALID_ARG;
    N.backend = *backend;
    N.has_backend = true;
    ESP_LOGI(TAG, "router backend: %s", backend->name ? backend->name : "?");
    return ESP_OK;
}

esp_err_t altheon_netguard_add_device(const char *name, const char *mac) {
    if (!name || !mac) return ESP_ERR_INVALID_ARG;
    for (int i = 0; i < ALTHEON_MAX_DEVICES; i++) {
        if (!N.devices[i].used) {
            device_t *d = &N.devices[i];
            memset(d, 0, sizeof(*d));
            strncpy(d->name, name, sizeof(d->name)-1);
            strncpy(d->mac, mac, sizeof(d->mac)-1);
            d->used = true;
            ESP_LOGI(TAG, "device '%s' = %s", d->name, d->mac);
            return ESP_OK;
        }
    }
    return ESP_ERR_NO_MEM;
}

esp_err_t altheon_netguard_add_pause_window(const char *name, uint8_t days,
                                           uint16_t start_min, uint16_t end_min) {
    device_t *d = find_dev(name);
    if (!d) return ESP_ERR_NOT_FOUND;
    for (int i = 0; i < ALTHEON_MAX_WINDOWS; i++) {
        if (!d->windows[i].used) {
            d->windows[i] = (window_t){ .days = days, .start_min = start_min,
                                        .end_min = end_min, .used = true };
            ESP_LOGI(TAG, "%s window: days=0x%02X %02u:%02u-%02u:%02u",
                     name, days, start_min/60, start_min%60, end_min/60, end_min%60);
            return ESP_OK;
        }
    }
    return ESP_ERR_NO_MEM;
}

esp_err_t altheon_netguard_pause_now(const char *name, uint16_t minutes) {
    device_t *d = find_dev(name);
    if (!d) return ESP_ERR_NOT_FOUND;
    esp_err_t e = do_pause(d);
    if (e == ESP_OK && minutes)
        d->manual_resume_us = esp_timer_get_time() + (int64_t)minutes * 60 * 1000000;
    return e;
}

esp_err_t altheon_netguard_resume_now(const char *name) {
    device_t *d = find_dev(name);
    if (!d) return ESP_ERR_NOT_FOUND;
    d->manual_resume_us = 0;
    return do_resume(d);
}

esp_err_t altheon_netguard_add_known_mac(const char *mac) {
    if (!mac || N.n_known >= ALTHEON_MAX_KNOWN_MACS) return ESP_ERR_NO_MEM;
    strncpy(N.known[N.n_known], mac, 17);
    N.known[N.n_known][17] = '\0';
    N.n_known++;
    return ESP_OK;
}
