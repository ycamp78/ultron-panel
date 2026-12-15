// altheon_net.c — Wi-Fi manager, captive detection, provisioning, relay link.
#include "altheon_net.h"
#include "altheon_voices.h"   // ElevenLabs voice list for the setup page

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_dpp.h"          // Wi-Fi Easy Connect: an Android phone shares its saved password
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"   // verify HTTPS servers (relay, portals)
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "nvs.h"

#define TAG "altheon_net"
#define NVS_NS "altheon_net"
#define MAX_NETS 8

// NVS key for per-network priority: "pr<index>"
#define NVS_KEY_PRIO_FMT "pr%d"
#define SWITCH_HYSTERESIS 20     // must beat current priority by this much to switch
#define BEACON_TIMEOUT_S  120    // seconds before "phone gone" (we stay put, not disconnect)

static struct {
    altheon_net_config_t cfg;
    altheon_net_state_t  state;
    char ip[16];
    char current_ssid[33];   // SSID we are currently associated with
    int  current_priority;   // priority of current network
    int  try_index;
    int  pending_switch;     // >=0: next reconnect goes straight to this index (beacon switch)
    httpd_handle_t ap_httpd;
    TaskHandle_t relay_task;
    bool started;
    QueueHandle_t jobs;      // slow Wi-Fi work, done in net_worker (never in the event task)
    SemaphoreHandle_t scan_mx;
    int64_t setup_at, retry_at;   // setup page opened; next connection attempt while it is open
    volatile bool hold;      // the Wi-Fi screen is open: no automatic reconnecting
    volatile bool joining;   // a network chosen by the user is being tried
    int  join_tries; int64_t join_started_us;
    char join_ssid[33], join_pass[65];
    altheon_net_join_cb_t join_cb; void *join_ctx;
    altheon_net_scan_cb_t scan_cb; void *scan_ctx;
    altheon_net_share_cb_t share_cb; void *share_ctx;
    volatile bool sharing;
    int64_t last_beacon_us;  // esp_timer_get_time() of last beacon from phone
} N;

typedef enum { JOB_AUTOJOIN, JOB_RETRY, JOB_PROBE, JOB_SCAN, JOB_JOIN, JOB_RESUME, JOB_SHARE, JOB_SHARE_RETRY, JOB_SHARE_STOP } net_job_t;
static void net_job(net_job_t j);
static void post_job(net_job_t j) {
    if (N.jobs) xQueueSend(N.jobs, &j, 0); else net_job(j);   // no worker (host tests): do it now
}

static void set_state(altheon_net_state_t s) {
    N.state = s;
    if (N.cfg.on_state) N.cfg.on_state(s, N.ip, N.cfg.ctx);
    ESP_LOGI(TAG, "state=%d ip=%s ssid=%s", s, N.ip, N.current_ssid);
}

// ── priority helpers ──────────────────────────────────────────────────────────
static int net_get_priority(int i) {
    nvs_handle_t h; if (nvs_open(NVS_NS, NVS_READONLY, &h)!=ESP_OK) return ALTHEON_NET_PRIO_KNOWN;
    char kp[8]; snprintf(kp, sizeof kp, NVS_KEY_PRIO_FMT, i);
    int32_t prio = ALTHEON_NET_PRIO_KNOWN; nvs_get_i32(h, kp, &prio); nvs_close(h); return (int)prio;
}

static void net_set_priority_index(int i, int prio) {
    nvs_handle_t h; if (nvs_open(NVS_NS, NVS_READWRITE, &h)!=ESP_OK) return;
    char kp[8]; snprintf(kp, sizeof kp, NVS_KEY_PRIO_FMT, i);
    nvs_set_i32(h, kp, (int32_t)prio); nvs_commit(h); nvs_close(h);
}

static int  net_count(void);
static bool net_get(int i, char *ssid, size_t sl, char *pass, size_t pl);

// One-shot task: last-resort open-hotspot attempt (plain C, no lambdas).
static void freespot_task(void *arg) { (void)arg; altheon_freespot_try(); vTaskDelete(NULL); }

static int net_find_by_ssid(const char *ssid) {
    // returns index (0..n-1) or -1 if not found
    int n = net_count();
    for (int i=0; i<n; i++) {
        char s[33]; char p[65];
        if (net_get(i, s, sizeof s, p, sizeof p) && strcmp(s, ssid)==0) return i;
    }
    return -1;
}

// --- NVS network store -------------------------------------------------------
static int net_count(void) {
    nvs_handle_t h; if (nvs_open(NVS_NS, NVS_READONLY, &h)!=ESP_OK) return 0;
    int32_t n=0; nvs_get_i32(h,"n",&n); nvs_close(h); return n;
}
static bool net_get(int i, char *ssid, size_t sl, char *pass, size_t pl) {
    nvs_handle_t h; if (nvs_open(NVS_NS, NVS_READONLY, &h)!=ESP_OK) return false;
    char ks[8], kp[8]; snprintf(ks,sizeof ks,"s%d",i); snprintf(kp,sizeof kp,"p%d",i);
    size_t a=sl,b=pl; bool ok = nvs_get_str(h,ks,ssid,&a)==ESP_OK;
    if (nvs_get_str(h,kp,pass,&b)!=ESP_OK) pass[0]='\0';
    nvs_close(h); return ok;
}

esp_err_t altheon_net_add_network(const char *ssid, const char *pass) {
    if (!ssid) return ESP_ERR_INVALID_ARG;
    nvs_handle_t h; esp_err_t e = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (e!=ESP_OK) return e;
    int32_t n=0; nvs_get_i32(h,"n",&n);
    // de-dup by ssid
    for (int i=0;i<n;i++){ char ks[8],es[33]; snprintf(ks,sizeof ks,"s%d",i);
        size_t l=sizeof es; if (nvs_get_str(h,ks,es,&l)==ESP_OK && strcmp(es,ssid)==0){
            char kp[8]; snprintf(kp,sizeof kp,"p%d",i); nvs_set_str(h,kp,pass?pass:"");
            nvs_commit(h); nvs_close(h); return ESP_OK; } }
    int slot = n;
    if (n>=MAX_NETS) {                       // full: the least important network makes room
        slot = 0;
        int low = net_get_priority(0);
        for (int i=1;i<n;i++) { int p=net_get_priority(i); if (p<low) { low=p; slot=i; } }
    }
    char ks[8],kp[8]; snprintf(ks,sizeof ks,"s%d",slot); snprintf(kp,sizeof kp,"p%d",slot);
    nvs_set_str(h,ks,ssid); nvs_set_str(h,kp,pass?pass:"");
    char kr[8]; snprintf(kr,sizeof kr,NVS_KEY_PRIO_FMT,slot); nvs_set_i32(h,kr,ALTHEON_NET_PRIO_KNOWN);
    if (slot==n) n++;
    nvs_set_i32(h,"n",n); nvs_commit(h); nvs_close(h);
    ESP_LOGI(TAG,"saved network '%s' (%d total)", ssid, (int)n);
    return ESP_OK;
}

// --- captive portal detection ------------------------------------------------
static bool internet_reachable(void) {
    esp_http_client_config_t c = { .crt_bundle_attach = esp_crt_bundle_attach, .url="http://connectivitycheck.gstatic.com/generate_204",
                                   .timeout_ms=5000 };
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return false;
    bool ok=false;
    if (esp_http_client_perform(h)==ESP_OK)
        ok = esp_http_client_get_status_code(h)==204; // portals return 200/redirect
    esp_http_client_cleanup(h);
    return ok;
}

// --- Wi-Fi events ------------------------------------------------------------
// SSIDs may use all 32 bytes and keys all 64, so copy by length (no terminator needed).
static void sta_config(const char *ssid, const char *pass) {
    wifi_config_t wc = {0};
    size_t sl = strlen(ssid), pl = pass ? strlen(pass) : 0;
    if (sl > sizeof wc.sta.ssid) sl = sizeof wc.sta.ssid;
    if (pl > sizeof wc.sta.password) pl = sizeof wc.sta.password;
    memcpy(wc.sta.ssid, ssid, sl);
    if (pl) memcpy(wc.sta.password, pass, pl);
    wc.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;                    // WPA2 and WPA3 routers
    esp_wifi_set_config(WIFI_IF_STA, &wc);
}

static void try_connect(int index) {
    char ssid[33], pass[65];
    if (!net_get(index, ssid, sizeof ssid, pass, sizeof pass)) return;
    sta_config(ssid, pass);
    ESP_LOGI(TAG, "connecting to '%s' (prio=%d)", ssid, net_get_priority(index));
    // track the network we are ATTEMPTING (confirmed on GOT_IP)
    snprintf(N.current_ssid, sizeof N.current_ssid, "%s", ssid);
    N.current_priority = net_get_priority(index);
    set_state(ALTHEON_NET_CONNECTING);
    esp_wifi_connect();
}

// --- scan --------------------------------------------------------------------
// Blocking (2-3 s): worker or web-server task only. One entry per network name
// (the strongest access point), strongest first, hidden networks left out.
static int scan_now(altheon_net_ap_t *out, int max) {
    if (N.scan_mx) xSemaphoreTake(N.scan_mx, portMAX_DELAY);
    int k = 0;
    wifi_scan_config_t sc = { .show_hidden = false, .scan_type = WIFI_SCAN_TYPE_ACTIVE };
    esp_err_t e = esp_wifi_scan_start(&sc, true);
    uint16_t n = 40;
    wifi_ap_record_t *rec = e == ESP_OK ? calloc(n, sizeof *rec) : NULL;
    if (rec && esp_wifi_scan_get_ap_records(&n, rec) == ESP_OK) {
        for (int i = 0; i < n; i++) {
            const char *id = (const char *)rec[i].ssid;
            if (!id[0]) continue;
            int at = -1;
            for (int j = 0; j < k; j++) if (!strcmp(out[j].ssid, id)) at = j;
            if (at >= 0) { if (rec[i].rssi > out[at].rssi) out[at].rssi = rec[i].rssi; continue; }
            if (k >= max) continue;
            altheon_net_ap_t *a = &out[k++];
            memset(a, 0, sizeof *a);
            snprintf(a->ssid, sizeof a->ssid, "%s", id);
            a->rssi = rec[i].rssi;
            a->secure = rec[i].authmode != WIFI_AUTH_OPEN && rec[i].authmode != WIFI_AUTH_OWE;
            a->supported = rec[i].authmode != WIFI_AUTH_ENTERPRISE && rec[i].authmode != WIFI_AUTH_WPA3_ENTERPRISE
                        && rec[i].authmode != WIFI_AUTH_WPA2_WPA3_ENTERPRISE && rec[i].authmode != WIFI_AUTH_WPA3_ENT_192;
            a->saved = net_find_by_ssid(id) >= 0;
            a->current = N.ip[0] && !strcmp(N.current_ssid, id);
        }
        for (int i = 1; i < k; i++) {                          // insertion sort by signal
            altheon_net_ap_t t = out[i]; int j = i - 1;
            while (j >= 0 && out[j].rssi < t.rssi) { out[j+1] = out[j]; j--; }
            out[j+1] = t;
        }
    } else ESP_LOGW(TAG, "Wi-Fi scan failed: %s", esp_err_to_name(e));
    free(rec);
    if (e == ESP_OK && !rec) e = ESP_ERR_NO_MEM;
    if (N.scan_mx) xSemaphoreGive(N.scan_mx);
    return e == ESP_OK ? k : -1;
}

// Best saved network that is in range: highest priority, then strongest signal.
static int pick_saved(const altheon_net_ap_t *ap, int n) {
    int best = -1, bp = -1;
    for (int i = 0; i < n; i++) {
        if (!ap[i].saved) continue;
        int idx = net_find_by_ssid(ap[i].ssid), p = net_get_priority(idx);
        if (p > bp) { bp = p; best = idx; }                    // list is strongest first
    }
    return best;
}

static void join_done(altheon_net_join_result_t r) {
    if (!N.joining) return;
    N.joining = false;
    if (r == ALTHEON_JOIN_OK) {
        altheon_net_add_network(N.join_ssid, N.join_pass);     // saved only once it really works
        int i = net_find_by_ssid(N.join_ssid);
        if (i >= 0) { net_set_priority_index(i, ALTHEON_NET_PRIO_HOME); N.try_index = i; }   // chosen by hand: prefer it
        N.current_priority = ALTHEON_NET_PRIO_HOME;
    } else set_state(ALTHEON_NET_DOWN);
    memset(N.join_pass, 0, sizeof N.join_pass);
    if (N.join_cb) N.join_cb(r, N.join_ssid, N.join_ctx);
}

// --- Wi-Fi Easy Connect (phone shares its saved network) -----------------------
static void dpp_event(esp_supp_dpp_event_t ev, void *data) {   // supplicant task: hand off quickly
    if (ev == ESP_SUPP_DPP_URI_READY && data) {
        if (N.sharing && N.share_cb) N.share_cb((const char *)data, N.share_ctx);
    } else if (ev == ESP_SUPP_DPP_CFG_RECVD && data && N.sharing) {
        const wifi_config_t *c = data;
        memset(N.join_ssid, 0, sizeof N.join_ssid); memset(N.join_pass, 0, sizeof N.join_pass);
        memcpy(N.join_ssid, c->sta.ssid, sizeof c->sta.ssid);
        memcpy(N.join_pass, c->sta.password, sizeof c->sta.password);
        post_job(JOB_SHARE_STOP); post_job(JOB_JOIN);
    } else if (ev == ESP_SUPP_DPP_FAIL && N.sharing) post_job(JOB_SHARE_RETRY);   // keep listening
}

// The panel has one radio. Looking for its own Wi-Fi takes it off the setup Wi-Fi's
// channel, and a phone that is joining then says "wrong password". So while the setup
// page is open: leave the radio alone when a phone is on it or was just invited,
// and otherwise try only now and then.
static bool setup_quiet(void) {
    if (!N.ap_httpd || N.ip[0]) return false;
    wifi_sta_list_t l = { 0 };
    if (esp_wifi_ap_get_sta_list(&l) == ESP_OK && l.num > 0) return true;
    return N.setup_at && esp_timer_get_time() - N.setup_at < 90000000LL;
}
static void net_job(net_job_t j) {
    if ((j == JOB_AUTOJOIN || j == JOB_RETRY || j == JOB_RESUME) && N.ap_httpd && !N.ip[0] && !N.hold && !N.joining && net_count() > 0) {
        int64_t now = esp_timer_get_time();
        if (!N.retry_at) N.retry_at = j == JOB_RETRY ? now + 15000000LL : now;
        if (setup_quiet() || now < N.retry_at) return;           // net_worker comes back to it
        N.retry_at = 0;
    }
    switch (j) {
    case JOB_AUTOJOIN: {
        altheon_net_ap_t *ap = calloc(ALTHEON_NET_SCAN_MAX, sizeof *ap);
        int n = ap ? scan_now(ap, ALTHEON_NET_SCAN_MAX) : -1, i = n > 0 ? pick_saved(ap, n) : -1;
        free(ap);
        if (N.hold || N.joining) break;
        N.try_index = i >= 0 ? i : 0;
        try_connect(N.try_index);
    } break;
    case JOB_RETRY: {
        if (N.hold || N.joining) break;
        int n = net_count(), next = (N.try_index+1) % (n>0?n:1);
        if (next == 0 && n > 0) {
            // Full rotation complete: try open hotspots as a last resort, in its own task.
            ESP_LOGW(TAG, "all saved networks failed — trying free hotspots");
            xTaskCreate(freespot_task, "freespot", 8192, NULL, 4, NULL);
        }
        N.try_index = next;
        vTaskDelay(pdMS_TO_TICKS(2000));
        if (!N.hold && !N.joining) try_connect(N.try_index);   // round-robin through stored networks
    } break;
    case JOB_PROBE: {
        bool ok = internet_reachable();
        if (N.ip[0]) set_state(ok ? ALTHEON_NET_ONLINE : ALTHEON_NET_CAPTIVE);
    } break;
    case JOB_SCAN: {
        altheon_net_ap_t *ap = calloc(ALTHEON_NET_SCAN_MAX, sizeof *ap);
        if (!N.ip[0]) esp_wifi_disconnect();                   // a half-open connection blocks scanning
        int n = ap ? scan_now(ap, ALTHEON_NET_SCAN_MAX) : -1;
        if (N.scan_cb) N.scan_cb(ap, n, N.scan_ctx);
        free(ap);
    } break;
    case JOB_JOIN:
        N.joining = false;
        esp_wifi_disconnect();
        vTaskDelay(pdMS_TO_TICKS(400));                        // let the old link's event pass first
        N.ip[0] = '\0';
        sta_config(N.join_ssid, N.join_pass);
        snprintf(N.current_ssid, sizeof N.current_ssid, "%s", N.join_ssid);
        N.join_tries = 0; N.join_started_us = esp_timer_get_time();
        N.joining = true;
        set_state(ALTHEON_NET_CONNECTING);
        if (esp_wifi_connect() != ESP_OK) join_done(ALTHEON_JOIN_FAILED);
        break;
    case JOB_RESUME:
        if (!N.hold && !N.joining && !N.ip[0] && net_count() > 0) net_job(JOB_AUTOJOIN);
        break;
    case JOB_SHARE:
        if (!N.ip[0]) esp_wifi_disconnect();
        if (esp_supp_dpp_init(dpp_event) != ESP_OK ||
            esp_supp_dpp_bootstrap_gen("1,6,11", DPP_BOOTSTRAP_QR_CODE, NULL, NULL) != ESP_OK ||
            esp_supp_dpp_start_listen() != ESP_OK) {
            ESP_LOGW(TAG, "phone sharing could not start");
            esp_supp_dpp_deinit(); N.sharing = false;
            if (N.share_cb) N.share_cb(NULL, N.share_ctx);
        }
        break;
    case JOB_SHARE_RETRY:
        vTaskDelay(pdMS_TO_TICKS(300));
        if (N.sharing) esp_supp_dpp_start_listen();
        break;
    case JOB_SHARE_STOP:
        if (!N.sharing) break;
        N.sharing = false;
        esp_supp_dpp_stop_listen(); esp_supp_dpp_deinit();
        break;
    }
}
static void retry_tick(void) {                                    // the attempt that was put off above
    if (!N.retry_at || esp_timer_get_time() < N.retry_at || setup_quiet()) return;
    if (N.ip[0]) N.retry_at = 0; else net_job(JOB_RETRY);
}
static void net_worker(void *arg) {
    (void)arg; net_job_t j;
    for (;;) {
        if (xQueueReceive(N.jobs, &j, pdMS_TO_TICKS(1000)) == pdTRUE) net_job(j);
        retry_tick();
        if (N.joining && esp_timer_get_time() - N.join_started_us > 25000000LL) {   // no answer, or no address from the router
            join_done(ALTHEON_JOIN_FAILED); esp_wifi_disconnect();
        }
    }
}

// --- Wi-Fi events (event task: small stack, never block here) ------------------
static void on_wifi(void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)arg;
    if (base==WIFI_EVENT && id==WIFI_EVENT_STA_START) {
        if (net_count() > 0) post_job(JOB_AUTOJOIN);
    } else if (base==WIFI_EVENT && id==WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *d = data;
        N.ip[0]='\0';
        N.current_ssid[0]='\0';
        N.current_priority = 0;
        if (N.joining) {
            int why = d ? d->reason : 0;
            if (N.join_tries++ == 0) {                         // routers often drop the very first try
                snprintf(N.current_ssid, sizeof N.current_ssid, "%s", N.join_ssid);
                esp_wifi_connect(); return;
            }
            join_done(why == WIFI_REASON_NO_AP_FOUND ? ALTHEON_JOIN_NOT_FOUND :
                      why == WIFI_REASON_AUTH_FAIL || why == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
                      why == WIFI_REASON_HANDSHAKE_TIMEOUT || why == WIFI_REASON_MIC_FAILURE
                      ? ALTHEON_JOIN_BAD_PASSWORD : ALTHEON_JOIN_FAILED);
            return;
        }
        if (N.hold) return;                                    // the user is choosing a network
        int n = net_count();
        if (N.pending_switch >= 0 && N.pending_switch < n) {
            // Beacon-requested switch: go exactly where the phone is, no round-robin.
            N.try_index = N.pending_switch;
            N.pending_switch = -1;
            try_connect(N.try_index);
            return;
        }
        post_job(JOB_RETRY);
    } else if (base==IP_EVENT && id==IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e=(ip_event_got_ip_t*)data;
        snprintf(N.ip,sizeof N.ip, IPSTR, IP2STR(&e->ip_info.ip));
        join_done(ALTHEON_JOIN_OK);
        post_job(JOB_PROBE);                                   // is there internet behind it?
    }
}

// --- choosing a network (panel screen, setup page) -----------------------------
void altheon_net_hold(bool on) { N.hold = on; if (!on) post_job(JOB_RESUME); }
void altheon_net_scan(altheon_net_scan_cb_t cb, void *ctx) { N.scan_cb = cb; N.scan_ctx = ctx; post_job(JOB_SCAN); }
esp_err_t altheon_net_join(const char *ssid, const char *pass, altheon_net_join_cb_t cb, void *ctx) {
    if (!ssid || !ssid[0] || strlen(ssid) > 32 || (pass && strlen(pass) > 64)) return ESP_ERR_INVALID_ARG;
    if (N.joining) return ESP_ERR_INVALID_STATE;
    char s[33], p[65] = "";
    if (!pass) {                                               // a network saved earlier
        int i = net_find_by_ssid(ssid);
        if (i < 0 || !net_get(i, s, sizeof s, p, sizeof p)) return ESP_ERR_NOT_FOUND;
    }
    snprintf(N.join_ssid, sizeof N.join_ssid, "%s", ssid);
    snprintf(N.join_pass, sizeof N.join_pass, "%s", pass ? pass : p);
    N.join_cb = cb; N.join_ctx = ctx;
    post_job(JOB_JOIN);
    return ESP_OK;
}
void altheon_net_share_start(altheon_net_share_cb_t cb, altheon_net_join_cb_t done, void *ctx) {
    if (N.sharing) return;
    N.share_cb = cb; N.share_ctx = ctx; N.join_cb = done; N.join_ctx = ctx;
    N.sharing = true; post_job(JOB_SHARE);
}
void altheon_net_share_stop(void) { if (N.sharing) post_job(JOB_SHARE_STOP); }

// --- relay long-poll (outbound; reachable behind NAT) ------------------------
int altheon_net_relay_post(const char *path, const char *json) {
    if (!N.cfg.relay_url) return -1;
    char url[256]; snprintf(url,sizeof url,"%s%s",N.cfg.relay_url,path);
    esp_http_client_config_t c = { .crt_bundle_attach = esp_crt_bundle_attach, .url=url, .method=HTTP_METHOD_POST, .timeout_ms=10000 };
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return -1;
    char a[320]; snprintf(a,sizeof a,"Bearer %s",N.cfg.token?N.cfg.token:"");
    esp_http_client_set_header(h,"Authorization",a);
    esp_http_client_set_header(h,"Content-Type","application/json");
    esp_http_client_set_post_field(h,json,strlen(json));
    esp_err_t e=esp_http_client_perform(h);
    int st=esp_http_client_get_status_code(h);
    esp_http_client_cleanup(h);
    return (e==ESP_OK && st<300)?0:-1;
}

static void relay_task(void *arg) {
    (void)arg;
    char url[256]; snprintf(url,sizeof url,"%s/poll?device_id=%s",
                            N.cfg.relay_url, N.cfg.device_id?N.cfg.device_id:"");
    for (;;) {
        if (N.state!=ALTHEON_NET_ONLINE) { vTaskDelay(pdMS_TO_TICKS(3000)); continue; }
        esp_http_client_config_t c = { .crt_bundle_attach = esp_crt_bundle_attach, .url=url, .method=HTTP_METHOD_GET, .timeout_ms=35000 };
        esp_http_client_handle_t h = esp_http_client_init(&c);
        if (!h) { vTaskDelay(pdMS_TO_TICKS(3000)); continue; }
        char a[320]; snprintf(a,sizeof a,"Bearer %s",N.cfg.token?N.cfg.token:"");
        esp_http_client_set_header(h,"Authorization",a);
        if (esp_http_client_open(h,0)==ESP_OK) {
            esp_http_client_fetch_headers(h);
            char buf[1024]; int r=esp_http_client_read(h,buf,sizeof buf-1);
            if (r>0){ buf[r]='\0';
                if (strstr(buf,"\"type\"") && N.cfg.on_relay_command)
                    N.cfg.on_relay_command(buf, N.cfg.ctx); } // remote command
        }
        esp_http_client_close(h); esp_http_client_cleanup(h);
        vTaskDelay(pdMS_TO_TICKS(500)); // immediately re-poll (long-poll loop)
    }
}

// ── Auto-switch public API ────────────────────────────────────────────────────

const char *altheon_net_current_ssid(void) { return N.current_ssid; }

esp_err_t altheon_net_set_priority(const char *ssid, int priority) {
    int i = net_find_by_ssid(ssid);
    if (i < 0) return ESP_ERR_NOT_FOUND;
    net_set_priority_index(i, priority);
    ESP_LOGI(TAG, "priority of '%s' set to %d", ssid, priority);
    return ESP_OK;
}

// Called from main's on_relay_command when {"type":"network_beacon"} arrives.
// The phone has ALREADY asked the user for consent before sending this beacon.
// We store the network if new, then decide whether to switch.
esp_err_t altheon_net_on_beacon(const char *ssid, const char *pass, int priority) {
    if (!ssid || !ssid[0]) return ESP_ERR_INVALID_ARG;
    if (priority < 0)   priority = 0;      // clamp: a beacon can never outrank
    if (priority > 100) priority = 100;    // the user's home network by spoofing

    N.last_beacon_us = esp_timer_get_time();

    // Save network if not already known (user gave consent on phone side)
    int idx = net_find_by_ssid(ssid);
    if (idx < 0) {
        esp_err_t e = altheon_net_add_network(ssid, pass ? pass : "");
        if (e != ESP_OK) return e;
        idx = net_find_by_ssid(ssid);
    }
    // Update stored priority (phone beacon may carry a higher priority than default)
    if (idx >= 0) net_set_priority_index(idx, priority);

    // Should we switch?
    bool currently_connected = (N.state == ALTHEON_NET_ONLINE || N.state == ALTHEON_NET_CONNECTING);
    bool same_network = (strcmp(N.current_ssid, ssid) == 0);

    if (same_network) {
        ESP_LOGD(TAG, "beacon: already on '%s'", ssid);
        return ESP_OK;
    }

    int gain = priority - N.current_priority;
    if (currently_connected && gain <= SWITCH_HYSTERESIS) {
        ESP_LOGI(TAG, "beacon: '%s' (prio %d) not better enough than current '%s' (prio %d, gain=%d, need>%d)",
                 ssid, priority, N.current_ssid, N.current_priority, gain, SWITCH_HYSTERESIS);
        return ESP_OK;
    }

    // Switch!
    ESP_LOGI(TAG, "auto-switching from '%s' (prio %d) → '%s' (prio %d)",
             N.current_ssid, N.current_priority, ssid, priority);

    // Find index of target network and connect to it
    int target_idx = net_find_by_ssid(ssid);
    if (target_idx < 0) return ESP_ERR_NOT_FOUND;

    // Disconnect first (triggers DISCONNECTED event → try_connect(try_index))
    // We set try_index to point directly at the target so the reconnect loop
    // lands on it immediately instead of round-robining.
    N.pending_switch = target_idx;  // consumed by the DISCONNECTED handler
    if (N.state == ALTHEON_NET_DOWN) {   // not associated: no disconnect event will come
        N.pending_switch = -1; N.try_index = target_idx; try_connect(target_idx);
        return ESP_OK;
    }
    esp_wifi_disconnect(); // triggers WIFI_EVENT_STA_DISCONNECTED → try_connect(target_idx)
    return ESP_OK;
}

// --- SoftAP provisioning page ------------------------------------------------
// ElevenLabs voices: one hidden list, copied into each character's menu by a line of script.
#define EL_G(label) "</optgroup><optgroup label='" label "'>"
#define EL_V(lang, g, name, id) "<option value=" id ">" name "</option>"
#define EL_OPTS "<option value=''>keep current</option><option value=auto>Native voice for each language (default)</option>" \
  "<option value=gemini>Gemini voice (above)</option>" ALTHEON_VOICE_LIST(EL_G, EL_V) "</optgroup>"
#define EL_SEL(Name, who) "<label>" Name "</label><select class=el name=el_" who "></select>"
// Gemini voices: one hidden list, copied into each character's menu by a line of script.
#define GV_OPTS "<option value=''>keep current</option><option value=default>character default</option>" \
  "<option value=Puck>Puck (Upbeat, man)</option>" \
  "<option value=Charon>Charon (Informative, man)</option>" \
  "<option value=Fenrir>Fenrir (Excitable, man)</option>" \
  "<option value=Orus>Orus (Firm, man)</option>" \
  "<option value=Enceladus>Enceladus (Breathy, man)</option>" \
  "<option value=Iapetus>Iapetus (Clear, man)</option>" \
  "<option value=Umbriel>Umbriel (Easy-going, man)</option>" \
  "<option value=Algieba>Algieba (Smooth, man)</option>" \
  "<option value=Algenib>Algenib (Gravelly, man)</option>" \
  "<option value=Rasalgethi>Rasalgethi (Informative, man)</option>" \
  "<option value=Alnilam>Alnilam (Firm, man)</option>" \
  "<option value=Schedar>Schedar (Even, man)</option>" \
  "<option value=Achird>Achird (Friendly, man)</option>" \
  "<option value=Zubenelgenubi>Zubenelgenubi (Casual, man)</option>" \
  "<option value=Sadachbia>Sadachbia (Lively, man)</option>" \
  "<option value=Sadaltager>Sadaltager (Knowledgeable, man)</option>" \
  "<option value=Zephyr>Zephyr (Bright, woman)</option>" \
  "<option value=Kore>Kore (Firm, woman)</option>" \
  "<option value=Leda>Leda (Youthful, woman)</option>" \
  "<option value=Aoede>Aoede (Breezy, woman)</option>" \
  "<option value=Callirrhoe>Callirrhoe (Easy-going, woman)</option>" \
  "<option value=Autonoe>Autonoe (Bright, woman)</option>" \
  "<option value=Despina>Despina (Smooth, woman)</option>" \
  "<option value=Erinome>Erinome (Clear, woman)</option>" \
  "<option value=Laomedeia>Laomedeia (Upbeat, woman)</option>" \
  "<option value=Achernar>Achernar (Soft, woman)</option>" \
  "<option value=Gacrux>Gacrux (Mature, woman)</option>" \
  "<option value=Pulcherrima>Pulcherrima (Forward, woman)</option>" \
  "<option value=Sulafat>Sulafat (Warm, woman)</option>" \
  "<option value=Vindemiatrix>Vindemiatrix (Gentle, woman)</option>"
#define GV_SEL(Name, who) "<label>" Name "</label><select class=gv name=voice_" who "></select>"
static const char *FORM =
  "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
  "<title>Altheon setup</title><style>body{font:16px system-ui;margin:0;background:#0e1116;color:#eef1f4}"
  "main{max-width:520px;margin:auto;padding:20px}h1{font-size:26px}h2{font-size:18px;margin:22px 0 6px;color:#86a8ff}"
  "label{display:block;margin:10px 0 4px;color:#b9c2cc}input,select{width:100%;box-sizing:border-box;font:16px system-ui;"
  "padding:11px;border-radius:10px;border:1px solid #2a303a;background:#171b22;color:#fff}"
  "button{margin:24px 0;width:100%;padding:14px;font:600 17px system-ui;border:0;border-radius:12px;background:#3d7bff;color:#fff}"
  "small{color:#8c94a0}</style><main><h1>Altheon setup</h1>"
  "<small>Fields left empty keep their current value. Keys are stored only on this panel.</small>"
  "<form method=POST action=/save>"
  "<h2>Wi-Fi</h2><label>Networks found</label><select id=nets><option value=''>Searching...</option></select>"
  "<label>Network name</label><input name=ssid id=ssid autocomplete=off autocapitalize=none>"
  "<label>Password</label><input name=pass id=pw type=password autocomplete=off><label><input type=checkbox style='width:auto' onclick=\"pw.type=this.checked?'text':'password'\"> Show password</label>"
  "<small>iPhone: Settings, Wi-Fi, tap the (i) next to your network, tap Password to copy it, then paste it here.</small>"
  "<script>(function(){var n=document.getElementById('nets'),s=document.getElementById('ssid');n.onchange=function(){if(n.value)s.value=n.value};"
  "fetch('/scan').then(function(r){return r.json()}).then(function(l){n.innerHTML='';n.add(new Option(l.length?'Choose your network':'None found, type the name below',''));"
  "l.forEach(function(a){n.add(new Option(a.s+(a.k?'':' (open)'),a.s))})}).catch(function(){n.innerHTML='';n.add(new Option('Type the name below',''))})})()</script>"
  "<h2>Gemini</h2><label>Google Gemini API key</label><input name=gemini_key type=password autocomplete=off placeholder='Paste your key'>"
  "<small>Altheon hears, thinks and speaks with Gemini. Get a key at aistudio.google.com (Get API key).</small>"
  "<h2>Relay (remote control, circle, jobs)</h2><label>Relay URL</label><input name=relay_url placeholder='https://relay.example.com'>"
  "<label>Device token</label><input name=device_token type=password>"
  "<h2>Home</h2><label>Who Altheon looks after</label><input name=home_name placeholder='Nonna Maria'>"
  "<label>Address (read to your emergency circle)</label><input name=address>"
  "<label>Country (emergency numbers)</label><select name=region><option value=''>keep current</option>"
  "<option>IT</option><option>DE</option><option>FR</option><option>ES</option><option>PT</option><option>GR</option>"
  "<option>GB</option><option>US</option><option>CA</option><option>MX</option><option>CN</option><option>BR</option>"
  "<option>AR</option><option>CL</option><option>CO</option><option>PE</option><option value=EU>Other EU</option></select>"
  "<label>Main language</label><select name=home_lang><option value=''>keep current</option><option value=en>English</option>"
  "<option value=it>Italiano</option><option value=fr>Français</option><option value=es>Español</option><option value=de>Deutsch</option>"
  "<option value=el>Ελληνικά</option><option value=ar>العربية</option><option value=zh>中文</option><option value=ja>日本語</option>"
  "<option value=pt>Português</option><option value=ru>Русский</option><option value=ko>한국어</option></select>"
  "<h2>Voices</h2><small>Gemini voices, in every language. Each character keeps its own speaking style.</small>"
  "<select id=gvsrc hidden>" GV_OPTS "</select>"
  GV_SEL("Altheon","altheon") GV_SEL("Buddy","buddy") GV_SEL("Bob","bob") GV_SEL("Faye","faye") GV_SEL("Maya","maya") GV_SEL("Cassie","cassie")
  "<script>document.querySelectorAll('select.gv').forEach(function(s){s.innerHTML=document.getElementById('gvsrc').innerHTML})</script>"
  "<label>ElevenLabs key (for ElevenLabs voices, optional)</label><input name=el_key type=password autocomplete=off placeholder='sk_...'>"
  "<label>Altheon custom voice (any ElevenLabs voice ID)</label><input name=el_voice autocomplete=off placeholder='default: your Altheon voice (JItBv0c3SHGKxlTNEGSy)'>"
  "<label>Altheon speaks with</label><select name=altheon_engine><option value=''>keep current</option><option value=designed>His custom voice (ElevenLabs)</option><option value=gemini>The Gemini voice chosen above</option></select>"
  "<label>Altheon delivery</label><select name=altheon_style><option value=''>keep current</option><option value=cold>Matched to your recording</option><option value=current>Current (calmer)</option></select>"
  "<label>Altheon chamber effect</label><select name=fx_altheon><option value=''>keep current</option><option value=off>Off</option><option value=on>On (depth + faint metallic room)</option></select>"
  "<h2>ElevenLabs voices</h2><small>With an ElevenLabs key, each character answers in a native voice for whatever language you speak: "
  "3 male and 3 female voices for each of the 12 languages, plus your own voices. Or pick one voice to keep in every language. "
  "Without a key, or if ElevenLabs fails, the Gemini voice is used.</small>"
  "<select id=elsrc hidden>" EL_OPTS "</select>"
  EL_SEL("Buddy","buddy") EL_SEL("Bob","bob") EL_SEL("Faye","faye") EL_SEL("Maya","maya") EL_SEL("Cassie","cassie")
  "<label>Altheon (ElevenLabs)</label><select class=el name=el_voice></select>"
  "<script>var t=document.getElementById('elsrc').innerHTML;document.querySelectorAll('select.el').forEach(function(s){s.innerHTML=t;"
  "if(s.name=='el_voice'){s.options[1].text='Native voice for each language';s.options[2].remove()}})</script>"
  "<h2>Home cameras</h2><small>Your own camera service (services/vision-service). It stays on your home network.</small>"
  "<label>Camera service address</label><input name=vision_url placeholder='http://192.168.1.10:8099'>"
  "<label>Camera service token</label><input name=vision_token type=password autocomplete=off>"
  "<h2>Heating</h2><small>The heaters follow the people your cameras see: comfort when someone is in the room, "
  "eco when the room is empty, away when nobody is home. A temperature you set by hand is kept for 2 hours.</small>"
  "<label>Heating follows people</label><select name=heat_auto><option value=''>keep current</option><option value=on>On (default)</option><option value=off>Off</option></select>"
  "<label>Comfort (someone in the room) °C</label><input name=heat_comfort inputmode=decimal placeholder='21'>"
  "<label>Eco (room empty) °C</label><input name=heat_eco inputmode=decimal placeholder='18'>"
  "<label>Away (nobody home) °C</label><input name=heat_away inputmode=decimal placeholder='16'>"
  "<h2>Front door &amp; security</h2><small>Altheon talks through cameras that have a speaker. A visitor or someone who rings: "
  "Altheon introduces itself, asks why they came and texts you their answer. An unknown person in a secured area, or at the "
  "door while nobody is home: a spoken warning, and a text to you (and your security contact). Altheon never calls the police by itself.</small>"
  "<label>At the door</label><select name=door_mode><option value=''>keep current</option>"
  "<option value=auto>Greet visitors, warn when nobody is home (default)</option><option value=greet>Always greet</option>"
  "<option value=guard>Warn every unknown person</option><option value=off>Stay silent</option></select>"
  "<label>Altheon's voice plays on</label><select name=voice_out><option value=''>keep current</option>"
  "<option value=panel>This panel only (default)</option><option value=bluetooth>Panel + every connected Bluetooth speaker</option>"
  "<option value=everywhere>Panel + Bluetooth speakers + camera speakers + smart speakers</option></select>"
  "<label>Your mobile number (for alerts)</label><input name=owner_phone type=tel placeholder='+39 333 1234567'>"
  "<label>Security contact (neighbour, security company)</label><input name=security_phone type=tel placeholder='optional'>"
  "<h2>Projector, TV &amp; lessons</h2><small>Altheon appears on projectors, smart TVs, PCs, tablets and phones through a page on the home hub "
  "(no screen mirroring, so no lag). Say \"show yourself on the projector\" or \"give a lesson on volcanoes for 10-year-olds\". "
  "The link for any browser is printed by the hub and shown in lessons.</small>"
  "<label>On screens</label><select name=stage><option value=''>keep current</option><option value=on>On</option><option value=off>Off</option></select>"
  "<label>Voice when a screen is on</label><select name=projector_voice><option value=''>keep current</option>"
  "<option value=both>Panel and screen (default)</option><option value=projector>Screen only</option><option value=panel>Panel only</option></select>"
  "<h2>Personalities that grow</h2><small>Every few conversations each character reflects and keeps short notes: running jokes, what you enjoy, "
  "the tone that works. Its core self and every safety rule stay. Ask \"what have you learned about me?\" or \"reset your personality\".</small>"
  "<label>Personality growth</label><select name=growth><option value=''>keep current</option><option value=on>On (default)</option><option value=off>Off</option></select>"
  "<h2>Flirty mood</h2><small>The characters may tease you with a playful, charming compliment and a matching face. "
  "Only with the household's recognised adults (you and your partner), never with children, guests or unknown voices.</small>"
  "<label>Flirty mood</label><select name=flirt><option value=''>keep current</option><option value=on>On (default)</option><option value=off>Off</option></select>"
  "<h2>Home Assistant (optional)</h2><label>URL</label><input name=ha_url placeholder='http://homeassistant.local:8123'>"
  "<label>Long-lived token</label><input name=ha_token type=password>"
  "<h2>Xiaozhi agent</h2><label>Its name (what you call it)</label><input name=xz_name maxlength=10 placeholder='Emily'><small>Link it on the panel: PWR button, then + xiaozhi.</small>"
  "<h2>Smart glasses</h2><label>Bluetooth glasses</label><select name=glasses><option value=''>keep current</option><option value=off>Off (default, faster Wi-Fi)</option><option value=on>On</option></select>"
  "<h2>This setup page</h2><label>New setup Wi-Fi password (8+ characters)</label><input name=setup_pass maxlength=63 autocomplete=off autocapitalize=off placeholder='empty = keep it'>"
  "<button>Save and restart</button></form></main>";

static esp_err_t h_root(httpd_req_t *r){ httpd_resp_send(r,FORM,HTTPD_RESP_USE_STRLEN); return ESP_OK; }

// JSON string contents: escape what JSON requires (names come from strangers' routers).
static size_t json_str(char *o, size_t n, const char *s) {
    size_t k = 0;
    for (; *s && k + 7 < n; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { o[k++] = '\\'; o[k++] = (char)c; }
        else if (c < 0x20) k += (size_t)snprintf(o + k, n - k, "\\u%04x", c);
        else o[k++] = (char)c;
    }
    o[k] = 0; return k;
}
static esp_err_t h_scan(httpd_req_t *r) {
    altheon_net_ap_t *ap = calloc(ALTHEON_NET_SCAN_MAX, sizeof *ap);
    size_t cap = 32 + ALTHEON_NET_SCAN_MAX * 230, k = 0;
    char *js = malloc(cap);
    if (js) {
        int n = ap ? scan_now(ap, ALTHEON_NET_SCAN_MAX) : 0;
        js[k++] = '[';
        for (int i = 0; i < n; i++) {
            if (!ap[i].supported) continue;
            k += (size_t)snprintf(js + k, cap - k, "%s{\"s\":\"", k > 1 ? "," : "");
            k += json_str(js + k, 200, ap[i].ssid);
            k += (size_t)snprintf(js + k, cap - k, "\",\"k\":%d}", ap[i].secure);
        }
        js[k++] = ']'; js[k] = 0;
        httpd_resp_set_type(r, "application/json");
        httpd_resp_send(r, js, HTTPD_RESP_USE_STRLEN);
    } else httpd_resp_send(r, "[]", HTTPD_RESP_USE_STRLEN);
    free(js); free(ap);
    return ESP_OK;
}

static void urldecode(char *s){ char *o=s; for(char *p=s;*p;p++){
    if(*p=='+')*o++=' '; else if(*p=='%'&&p[1]&&p[2]){int v; sscanf(p+1,"%2x",&v);*o++=v;p+=2;} else *o++=*p; } *o=0; }

static esp_err_t h_save(httpd_req_t *r){
    // API keys + URLs make this form ~1-2 KB: read it all (static: httpd stack is small).
    static char buf[4096];
    size_t want = r->content_len < sizeof buf - 1 ? r->content_len : sizeof buf - 1, got = 0;
    while (got < want) {
        int n = httpd_req_recv(r, buf + got, want - got);
        if (n <= 0) return ESP_FAIL;
        got += (size_t)n;
    }
    buf[got] = 0;
    char ssid[100]="",pass[200]="";          // urlencoded: up to 3 characters each
    char *s=strstr(buf,"ssid="); char *p=strstr(buf,"pass=");
    if (s && (s==buf || s[-1]=='&')) { s+=5; char *e=strchr(s,'&'); size_t l=e?(size_t)(e-s):strlen(s); if(l<sizeof ssid){memcpy(ssid,s,l);ssid[l]=0;} }
    if (p && (p==buf || p[-1]=='&')) { p+=5; char *e=strchr(p,'&'); size_t l=e?(size_t)(e-p):strlen(p); if(l<sizeof pass){memcpy(pass,p,l);pass[l]=0;} }
    urldecode(ssid); urldecode(pass);
    if (N.cfg.on_setup_form) N.cfg.on_setup_form(buf, N.cfg.ctx);   // keys, relay, home -> NVS
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_send(r,"<meta name=viewport content='width=device-width'><body style='font:18px system-ui;padding:24px'>"
                      "Saved. Altheon is restarting and will connect to your Wi-Fi.</body>",HTTPD_RESP_USE_STRLEN);
    if(ssid[0] && strlen(ssid)<=32 && strlen(pass)<=64) {
        altheon_net_add_network(ssid,pass);
        altheon_net_set_priority(ssid, ALTHEON_NET_PRIO_HOME);       // chosen by hand: prefer it
    }
    vTaskDelay(pdMS_TO_TICKS(1500));
    esp_restart();                                                   // come back up with the new settings
    return ESP_OK;
}

void altheon_net_setup_invite(void) { N.setup_at = esp_timer_get_time(); altheon_net_start_provisioning(); }
esp_err_t altheon_net_start_provisioning(void) {
    if (N.ap_httpd) return ESP_OK;                                   // already open
    wifi_config_t ap = {0};
    strncpy((char*)ap.ap.ssid, N.cfg.ap_ssid?N.cfg.ap_ssid:"Altheon-Setup", sizeof ap.ap.ssid-1);
    if (N.cfg.ap_pass && strlen(N.cfg.ap_pass)>=8){
        strncpy((char*)ap.ap.password,N.cfg.ap_pass,sizeof ap.ap.password-1);
        ap.ap.authmode=WIFI_AUTH_WPA2_PSK;
    } else ap.ap.authmode=WIFI_AUTH_OPEN;
    ap.ap.max_connection=2;
    esp_wifi_set_mode(WIFI_MODE_APSTA);
    esp_wifi_set_config(WIFI_IF_AP,&ap);

    httpd_config_t hc = HTTPD_DEFAULT_CONFIG();
    hc.stack_size = 6144;
    if (httpd_start(&N.ap_httpd,&hc)==ESP_OK){
        httpd_uri_t root={.uri="/",.method=HTTP_GET,.handler=h_root};
        httpd_uri_t save={.uri="/save",.method=HTTP_POST,.handler=h_save};
        httpd_register_uri_handler(N.ap_httpd,&root);
        httpd_register_uri_handler(N.ap_httpd,&save);
        httpd_uri_t scan={.uri="/scan",.method=HTTP_GET,.handler=h_scan};
        httpd_register_uri_handler(N.ap_httpd,&scan);
    }
    ESP_LOGW(TAG,"provisioning AP '%s' up — join it and open http://192.168.4.1",
             N.cfg.ap_ssid?N.cfg.ap_ssid:"Altheon-Setup");
    return ESP_OK;
}

// --- init / start ------------------------------------------------------------
esp_err_t altheon_net_init(const altheon_net_config_t *cfg) {
    if (!cfg) return ESP_ERR_INVALID_ARG;
    memset(&N,0,sizeof N); N.cfg=*cfg; N.pending_switch = -1;
    if (nvs_flash_init()==ESP_ERR_NVS_NO_FREE_PAGES){ nvs_flash_erase(); nvs_flash_init(); }
    N.scan_mx = xSemaphoreCreateMutex();
    N.jobs = xQueueCreate(12, sizeof(net_job_t));
    if (N.jobs && xTaskCreate(net_worker, "altheon_net", 6144, NULL, 5, NULL) != pdPASS) return ESP_ERR_NO_MEM;
    esp_netif_init(); esp_event_loop_create_default();
    esp_netif_create_default_wifi_sta(); esp_netif_create_default_wifi_ap();
    wifi_init_config_t ic = WIFI_INIT_CONFIG_DEFAULT();
    esp_err_t we = esp_wifi_init(&ic);
    if (we != ESP_OK) { ESP_LOGE(TAG, "Wi-Fi could not start: %s", esp_err_to_name(we)); return we; }
    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi, NULL, NULL);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_wifi, NULL, NULL);
    ESP_LOGI(TAG,"init ok (relay=%s)", cfg->relay_url?cfg->relay_url:"none");
    return ESP_OK;
}

esp_err_t altheon_net_start(void) {
    if (N.started) return ESP_OK;
    N.started = true;
    // Started in both cases: the link may come up later from the Wi-Fi screen.
    if (N.cfg.relay_url) xTaskCreate(relay_task,"altheon_relay",6144,NULL,5,&N.relay_task);
    if (net_count()==0) {
        ESP_LOGW(TAG,"no stored networks — starting provisioning");
        esp_wifi_set_mode(WIFI_MODE_APSTA); esp_wifi_start();
        return altheon_net_start_provisioning();
    }
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_start(); // triggers STA_START -> connect
    return ESP_OK;
}

altheon_net_state_t altheon_net_state(void){ return N.state; }
void altheon_net_full_speed(void){ esp_wifi_set_ps(WIFI_PS_NONE); }
bool altheon_net_has_saved(void){ return net_count()>0; }
bool altheon_net_is_online(void){ return N.state==ALTHEON_NET_ONLINE; }
