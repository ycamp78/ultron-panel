// altheon_xiaozhi.c — see altheon_xiaozhi.h.
#include "altheon_xiaozhi.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_websocket_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "opus.h"
#include "altheon_audio.h"
#include "altheon_bsp.h"

#define TAG "altheon_xz"
#ifndef ALTHEON_XZ_OTA
#define ALTHEON_XZ_OTA "https://api.tenclass.net/xiaozhi/ota/"
#endif
#define NS "altheon_xz"
#define BOARD "altheon-panel"
#define QUIET_MS 12000                        // nobody speaks: the conversation is over

static altheon_xz_cbs_t C;
typedef struct { char mac[18], uuid[40], url[160], token[200]; volatile bool linked, dirty; } xz_dev_t;
static xz_dev_t *D;                             // one per slot, in PSRAM
static volatile bool s_linking, s_cancel, s_busy, s_stop;

// --- identity and settings -------------------------------------------------------
static void load(const char *ns, const char *k, char *o, size_t n) {
    nvs_handle_t h; o[0] = 0;
    if (nvs_open(ns, NVS_READONLY, &h) == ESP_OK) { size_t l = n; if (nvs_get_str(h, k, o, &l) != ESP_OK) o[0] = 0; nvs_close(h); }
}
static void save(const char *k, const char *v) {
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) { nvs_set_str(h, k, v); nvs_commit(h); nvs_close(h); }
}
static const char *key(char *o, const char *k, int slot) { if (slot == ALTHEON_XZ_MAIN) strcpy(o, k); else { strcpy(o, k); size_t n = strlen(o); o[n] = (char)('0' + slot); o[n + 1] = 0; } return o; }
void altheon_xz_init(const altheon_xz_cbs_t *c) {
    C = *c; char k[12];
    D = heap_caps_calloc(ALTHEON_XZ_SLOTS, sizeof *D, MALLOC_CAP_SPIRAM);
    if (!D) return;
    for (int i = 0; i < ALTHEON_XZ_SLOTS; i++) {
        xz_dev_t *d = &D[i];
        uint8_t m[6] = { 0 }; esp_read_mac(m, ESP_MAC_WIFI_STA);
        if (i != ALTHEON_XZ_MAIN) { m[0] = (uint8_t)((m[0] & 0xFC) | 2); m[1] ^= (uint8_t)(0x40 + i); }     // "locally administered": made up, not someone else's
        snprintf(d->mac, sizeof d->mac, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
        load(NS, key(k, "uuid", i), d->uuid, sizeof d->uuid);
        if (i == ALTHEON_XZ_MAIN && strlen(d->uuid) != 36) load("board", "uuid", d->uuid, sizeof d->uuid);   // this panel ran xiaozhi's own firmware before
        if (strlen(d->uuid) != 36) {
            uint8_t u[16]; esp_fill_random(u, sizeof u); u[6] = (u[6] & 15) | 0x40; u[8] = (u[8] & 63) | 0x80;
            snprintf(d->uuid, sizeof d->uuid, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                     u[0],u[1],u[2],u[3],u[4],u[5],u[6],u[7],u[8],u[9],u[10],u[11],u[12],u[13],u[14],u[15]);
        }
        save(key(k, "uuid", i), d->uuid);
        load(NS, key(k, "url", i), d->url, sizeof d->url); load(NS, key(k, "token", i), d->token, sizeof d->token);
        d->linked = d->url[0] != 0;
    }
}
bool altheon_xz_linked(int i) { return D && i >= 0 && i < ALTHEON_XZ_SLOTS && D[i].linked; }
int altheon_xz_slot_for(int i) { return altheon_xz_linked(i) ? i : altheon_xz_linked(ALTHEON_XZ_MAIN) ? ALTHEON_XZ_MAIN : -1; }
bool altheon_xz_busy(void) { return s_busy; }
void altheon_xz_stop(void) { s_stop = true; }

// --- linking -----------------------------------------------------------------------
static char *http(const xz_dev_t *d, const char *path, const char *body, int *status) {
    char url[128]; snprintf(url, sizeof url, "%s%s", ALTHEON_XZ_OTA, path);
    esp_http_client_config_t c = { .url = url, .method = HTTP_METHOD_POST, .timeout_ms = 35000, .crt_bundle_attach = esp_crt_bundle_attach, .buffer_size = 2048 };
    esp_http_client_handle_t h = esp_http_client_init(&c);
    *status = -1;
    if (!h) return NULL;
    esp_http_client_set_header(h, "Device-Id", d->mac); esp_http_client_set_header(h, "Client-Id", d->uuid);
    esp_http_client_set_header(h, "Activation-Version", "1"); esp_http_client_set_header(h, "User-Agent", BOARD "/2.0.0");
    esp_http_client_set_header(h, "Accept-Language", "en-US"); esp_http_client_set_header(h, "Content-Type", "application/json");
    const int MAX = 8192; char *r = NULL;
    if (esp_http_client_open(h, (int)strlen(body)) == ESP_OK && esp_http_client_write(h, body, (int)strlen(body)) >= 0 && esp_http_client_fetch_headers(h) >= 0) {
        *status = esp_http_client_get_status_code(h);
        r = heap_caps_malloc(MAX, MALLOC_CAP_SPIRAM);
        int k = 0, n;
        while (r && k < MAX - 1 && (n = esp_http_client_read(h, r + k, MAX - 1 - k)) > 0) k += n;
        if (r) r[k] = 0;
    }
    esp_http_client_close(h); esp_http_client_cleanup(h);
    return r;
}
// Asks the service who we are. 1 = linked, 0 = a code is waiting, -1 = no answer.
static int query(xz_dev_t *d, char *code, size_t cn, bool *challenge) {
    char sha[65] = ""; const esp_app_desc_t *a = esp_app_get_description();
    for (int i = 0; i < 32; i++) sprintf(sha + i * 2, "%02x", a->app_elf_sha256[i]);
    char *b = malloc(1000);
    if (!b) return -1;
    snprintf(b, 1000, "{\"version\":2,\"language\":\"en-US\",\"flash_size\":16777216,\"minimum_free_heap_size\":\"65536\",\"mac_address\":\"%s\",\"uuid\":\"%s\","
        "\"chip_model_name\":\"esp32s3\",\"chip_info\":{\"model\":9,\"cores\":2,\"revision\":2,\"features\":18},"
        "\"application\":{\"name\":\"altheon\",\"version\":\"2.0.0\",\"compile_time\":\"%sT%sZ\",\"idf_version\":\"%s\",\"elf_sha256\":\"%s\"},"
        "\"partition_table\":[],\"ota\":{\"label\":\"factory\"},\"board\":{\"type\":\"" BOARD "\",\"name\":\"" BOARD "\",\"mac\":\"%s\"}}",
        d->mac, d->uuid, a->date, a->time, a->idf_ver, sha, d->mac);
    int st; char *r = http(d, "", b, &st); free(b);
    cJSON *j = st == 200 && r ? cJSON_Parse(r) : NULL; free(r);
    if (!j) { ESP_LOGW(TAG, "service answered %d", st); return -1; }
    int ret;
    const cJSON *ac = cJSON_GetObjectItem(j, "activation"); const char *cd = cJSON_GetStringValue(cJSON_GetObjectItem(ac, "code"));
    if (cd && *cd) { snprintf(code, cn, "%s", cd); *challenge = cJSON_GetObjectItem(ac, "challenge") != NULL; ret = 0; }
    else {
        const cJSON *w = cJSON_GetObjectItem(j, "websocket");
        const char *u = cJSON_GetStringValue(cJSON_GetObjectItem(w, "url")), *t = cJSON_GetStringValue(cJSON_GetObjectItem(w, "token"));
        ret = -1;
        if (u && !strncmp(u, "ws", 2) && strlen(u) < sizeof d->url && (!t || strlen(t) < sizeof d->token)) {
            if (strcmp(u, d->url) || strcmp(t ? t : "", d->token)) {
                snprintf(d->url, sizeof d->url, "%s", u); snprintf(d->token, sizeof d->token, "%s", t ? t : "");
                d->dirty = true;
            }
            ret = 1;
        } else ESP_LOGW(TAG, "no websocket address in the answer");
    }
    cJSON_Delete(j);
    return ret;
}
// Flash can't be written from the conversation task (its stack is in PSRAM): the
// callers with a normal stack do it.
static void store(xz_dev_t *d) { char k[12]; int i = (int)(d - D); if (d->dirty) { d->dirty = false; save(key(k, "url", i), d->url); save(key(k, "token", i), d->token); } }
static void unlink_local(xz_dev_t *d) { d->linked = false; d->url[0] = 0; d->dirty = true; }
static void link_task(void *arg) {
    xz_dev_t *d = arg;
    char code[16] = ""; bool ch = false;
    int64_t end = esp_timer_get_time() + 600LL * 1000000;
    C.on_link("", "Asking xiaozhi for a code...", false);
    int r = query(d, code, sizeof code, &ch), fails = 0;
    while (!s_cancel && r != 1 && esp_timer_get_time() < end) {
        if (r < 0) {
            if (++fails >= 3) { C.on_link("", "Can't reach xiaozhi, or it sent no connection address. Check the Wi-Fi and try again.", false); goto out; }
            vTaskDelay(pdMS_TO_TICKS(3000)); r = query(d, code, sizeof code, &ch); continue;
        }
        fails = 0;
        C.on_link(code, "1. On your phone or computer open xiaozhi.me and sign in.\n2. Open the console and choose your agent.\n3. Add a device and type this code.", false);
        int st = 202;
        if (ch) { free(http(d, "activate", "{}", &st)); }              // waits on their side, 202 = not yet
        for (int i = 0; i < 30 && !s_cancel && st != 200; i++) vTaskDelay(pdMS_TO_TICKS(100));
        if (st == 200 || !ch) r = query(d, code, sizeof code, &ch);
    }
    if (s_cancel) goto out;
    if (r == 1) { store(d); d->linked = true; C.on_link("", "Linked. Your agent is on this panel.", true); }
    else C.on_link("", "The code has run out. Close this and try again.", false);
out:
    s_linking = false;
    vTaskDelete(NULL);
}
void altheon_xz_link_start(int slot) {
    if (!D || slot < 0 || slot >= ALTHEON_XZ_SLOTS) return;
    s_cancel = true; for (int i = 0; i < 400 && s_linking; i++) vTaskDelay(pdMS_TO_TICKS(100));   // the one before: maybe for another agent
    if (s_linking) return;
    s_cancel = false; s_linking = true;
    if (xTaskCreate(link_task, "xz_link", 8192, &D[slot], 4, NULL) != pdPASS) s_linking = false;
}
void altheon_xz_link_cancel(void) { s_cancel = true; }

// --- one conversation -----------------------------------------------------------------
typedef struct { uint16_t n; uint8_t d[]; } pkt_t;
static struct {
    esp_websocket_client_handle_t ws; QueueHandle_t q; char *buf; int used;
    char session[64];
    volatile bool hello, closed, speaking, stopping; volatile int64_t last;
} W;
#define WS_MAX 16384

static void on_json(const char *s, int n) {
    cJSON *j = cJSON_ParseWithLength(s, (size_t)n);
    const char *t = cJSON_GetStringValue(cJSON_GetObjectItem(j, "type")), *x = cJSON_GetStringValue(cJSON_GetObjectItem(j, "text"));
    const char *st = cJSON_GetStringValue(cJSON_GetObjectItem(j, "state"));
    if (!t) { cJSON_Delete(j); return; }
    if (!strcmp(t, "hello")) {
        const char *id = cJSON_GetStringValue(cJSON_GetObjectItem(j, "session_id"));
        snprintf(W.session, sizeof W.session, "%s", id ? id : ""); W.hello = true;
    } else if (!strcmp(t, "stt")) {
        W.last = esp_timer_get_time();
        if (x && *x) C.on_text(x, true);
        C.on_state(ALTHEON_XZ_THINKING);
    } else if (!strcmp(t, "tts") && st) {
        W.last = esp_timer_get_time();
        if (!strcmp(st, "start")) { W.stopping = false; W.speaking = true; }
        else if (!strcmp(st, "stop")) W.stopping = true;
        else if (!strcmp(st, "sentence_start") && x && *x) C.on_text(x, false);
    } else if (!strcmp(t, "llm")) {
        const char *m = cJSON_GetStringValue(cJSON_GetObjectItem(j, "emotion"));
        if (m && C.on_emotion) C.on_emotion(m);
    } else if (!strcmp(t, "alert")) {
        const char *m = cJSON_GetStringValue(cJSON_GetObjectItem(j, "message"));
        if (m) C.on_problem(m);
    }
    cJSON_Delete(j);
}
static void ws_event(void *arg, esp_event_base_t b, int32_t id, void *data) {
    (void)arg; (void)b;
    esp_websocket_event_data_t *e = data;
    if (id == WEBSOCKET_EVENT_DISCONNECTED || id == WEBSOCKET_EVENT_CLOSED || id == WEBSOCKET_EVENT_ERROR) { W.closed = true; return; }
    if (id != WEBSOCKET_EVENT_DATA || e->op_code > 2) return;
    static int op;                                                      // type of the message being put together
    if (e->op_code && !e->payload_offset) { op = e->op_code; W.used = 0; }
    if (e->data_len <= 0 || W.used + e->data_len > WS_MAX) return;
    memcpy(W.buf + W.used, e->data_ptr, e->data_len); W.used += e->data_len;
    if (!e->fin || e->payload_offset + e->data_len < e->payload_len) return;
    if (op == 1) on_json(W.buf, W.used);
    else if (W.speaking && W.used < 4000) {
        pkt_t *p = heap_caps_malloc(sizeof *p + W.used, MALLOC_CAP_SPIRAM);
        if (p) { p->n = (uint16_t)W.used; memcpy(p->d, W.buf, W.used); if (xQueueSend(W.q, &p, pdMS_TO_TICKS(2000)) != pdTRUE) free(p); }
    }
    W.used = 0;
}
static void say(const char *fmt, const char *a) {                          // a JSON message about listening
    char m[160]; snprintf(m, sizeof m, fmt, W.session, a);
    esp_websocket_client_send_text(W.ws, m, (int)strlen(m), pdMS_TO_TICKS(3000));
}
static bool ws_open(const xz_dev_t *d) {
    static char hdr[480];
    const char *bearer = d->token[0] && !strchr(d->token, ' ') ? "Bearer " : "";
    snprintf(hdr, sizeof hdr, "%s%s%s%sProtocol-Version: 1\r\nDevice-Id: %s\r\nClient-Id: %s\r\n",
             d->token[0] ? "Authorization: " : "", bearer, d->token, d->token[0] ? "\r\n" : "", d->mac, d->uuid);
    esp_websocket_client_config_t c = { .uri = d->url, .headers = hdr, .buffer_size = 4096, .task_stack = 7168, .task_prio = 6, .network_timeout_ms = 10000,
                                        .disable_auto_reconnect = true, .crt_bundle_attach = esp_crt_bundle_attach };
    W.hello = W.closed = W.speaking = W.stopping = false; W.used = 0;
    W.ws = esp_websocket_client_init(&c);
    if (!W.ws) return false;
    esp_websocket_register_events(W.ws, WEBSOCKET_EVENT_ANY, ws_event, NULL);
    esp_websocket_client_start(W.ws);
    for (int i = 0; i < 100 && !esp_websocket_client_is_connected(W.ws) && !W.closed && !s_stop; i++) vTaskDelay(pdMS_TO_TICKS(100));
    static const char *HI = "{\"type\":\"hello\",\"version\":1,\"transport\":\"websocket\",\"audio_params\":{\"format\":\"opus\",\"sample_rate\":16000,\"channels\":1,\"frame_duration\":60}}";
    if (esp_websocket_client_is_connected(W.ws) && esp_websocket_client_send_text(W.ws, HI, (int)strlen(HI), pdMS_TO_TICKS(3000)) > 0)
        for (int i = 0; i < 100 && !W.hello && !W.closed && !s_stop; i++) vTaskDelay(pdMS_TO_TICKS(50));
    return W.hello;
}
static void ws_close(void) {
    if (!W.ws) return;
    if (!W.closed) esp_websocket_client_close(W.ws, pdMS_TO_TICKS(1000));
    esp_websocket_client_destroy(W.ws); W.ws = NULL;
}
static void drain(void) { pkt_t *p; while (xQueueReceive(W.q, &p, 0) == pdTRUE) free(p); }

typedef struct { xz_dev_t *d; const char *heard; SemaphoreHandle_t done; esp_err_t ret; } job_t;
static void talk_task(void *arg) {                                         // the codec needs a big stack: this task's is in PSRAM
    job_t *job = arg; job->ret = ESP_FAIL; xz_dev_t *d = job->d;
    int err; int16_t *mic = malloc(1440 * 2), *pcm = heap_caps_malloc(2880 * 2, MALLOC_CAP_SPIRAM); uint8_t *out = malloc(1276);
    OpusEncoder *en = heap_caps_malloc(opus_encoder_get_size(1), MALLOC_CAP_SPIRAM);
    OpusDecoder *de = heap_caps_malloc(opus_decoder_get_size(1), MALLOC_CAP_SPIRAM);
    W.q = xQueueCreate(200, sizeof(pkt_t *)); W.buf = heap_caps_malloc(WS_MAX, MALLOC_CAP_SPIRAM);
    if (!mic || !pcm || !out || !en || !de || !W.q || !W.buf) goto end;
    err = opus_encoder_init(en, 16000, 1, OPUS_APPLICATION_VOIP); if (err == OPUS_OK) err = opus_decoder_init(de, 24000, 1);
    if (err != OPUS_OK) goto end;
    opus_encoder_ctl(en, OPUS_SET_COMPLEXITY(0)); opus_encoder_ctl(en, OPUS_SET_BITRATE(24000)); opus_encoder_ctl(en, OPUS_SET_DTX(0));

    if (!ws_open(d) && !s_stop) {                                            // maybe the token is old, or the panel was removed there
        ws_close();
        char code[16]; bool ch; int q = query(d, code, sizeof code, &ch);
        if (q == 0) { unlink_local(d); C.on_problem("This panel is no longer in your xiaozhi account. Add it again in the control panel."); goto end; }
        if (q != 1 || !ws_open(d)) { if (!s_stop) C.on_problem("Can't reach xiaozhi. Please try again."); goto end; }
    }
    job->ret = ESP_OK;
    if (s_stop) goto end;
    if (job->heard && *job->heard) {
        cJSON *o = cJSON_CreateObject(); cJSON_AddStringToObject(o, "session_id", W.session); cJSON_AddStringToObject(o, "type", "listen");
        cJSON_AddStringToObject(o, "state", "detect"); cJSON_AddStringToObject(o, "text", job->heard);
        char *s = cJSON_PrintUnformatted(o); cJSON_Delete(o);
        if (s) { esp_websocket_client_send_text(W.ws, s, (int)strlen(s), pdMS_TO_TICKS(3000)); cJSON_free(s); }
    }
    say("{\"session_id\":\"%s\",\"type\":\"listen\",\"state\":\"start\",\"mode\":\"%s\"}", "auto");
    C.on_state(ALTHEON_XZ_LISTENING);
    W.last = esp_timer_get_time();
    while (!W.closed && !s_stop) {
        if (W.speaking) {
            C.on_state(ALTHEON_XZ_SPEAKING);
            int64_t got = esp_timer_get_time();
            while (!s_stop) {
                pkt_t *p;
                if (xQueueReceive(W.q, &p, pdMS_TO_TICKS(100)) == pdTRUE) {
                    int n = opus_decode(de, p->d, p->n, pcm, 2880, 0); free(p);
                    if (n > 0) altheon_audio_play(pcm, (size_t)n * 2);
                    got = esp_timer_get_time();
                } else if (W.stopping || W.closed || esp_timer_get_time() - got > 15000000) break;
            }
            W.speaking = W.stopping = false; W.last = esp_timer_get_time();
            altheon_audio_play_end();
            if (W.closed || s_stop) break;
            while (altheon_bsp_spk_busy()) altheon_bsp_mic_read(mic, 960);       // let our own voice fade
            say("{\"session_id\":\"%s\",\"type\":\"listen\",\"state\":\"start\",\"mode\":\"%s\"}", "auto");
            C.on_state(ALTHEON_XZ_LISTENING);
            continue;
        }
        if (altheon_bsp_mic_read(mic, 1440 * 2) <= 0) break;                    // 60 ms at 24 kHz -> 16 kHz
        for (int i = 0, o = 0; i < 1440; i += 3) { int16_t a = mic[i], b = (int16_t)((mic[i+1] + mic[i+2]) / 2); mic[o++] = a; mic[o++] = b; }
        int n = opus_encode(en, mic, 960, out, 1276);
        if (n > 0 && esp_websocket_client_send_bin(W.ws, (const char *)out, n, pdMS_TO_TICKS(2000)) < 0) break;
        if (esp_timer_get_time() - W.last > QUIET_MS * 1000LL) break;
    }
end:
    ws_close();
    if (W.q) { drain(); vQueueDelete(W.q); W.q = NULL; }
    heap_caps_free(W.buf); W.buf = NULL;
    free(mic); heap_caps_free(pcm); free(out); heap_caps_free(en); heap_caps_free(de);
    xSemaphoreGive(job->done);
    vTaskSuspend(NULL);                                                     // deleted by the caller (its stack is in PSRAM)
}
esp_err_t altheon_xz_talk(int slot, const char *heard) {
    if (!altheon_xz_linked(slot)) return ESP_ERR_INVALID_STATE;
    if (s_busy) return ESP_ERR_INVALID_STATE;
    s_busy = true; s_stop = false;
    xz_dev_t *d = &D[slot];
    job_t j = { .d = d, .heard = heard, .done = xSemaphoreCreateBinary(), .ret = ESP_FAIL };
    TaskHandle_t t = NULL;
    if (j.done && xTaskCreateWithCaps(talk_task, "xz_talk", 40960, &j, 5, &t, MALLOC_CAP_SPIRAM) == pdPASS) {
        xSemaphoreTake(j.done, portMAX_DELAY);
        vTaskDelay(pdMS_TO_TICKS(20)); vTaskDeleteWithCaps(t);
    }
    if (j.done) vSemaphoreDelete(j.done);
    store(d);
    s_busy = false;
    C.on_state(ALTHEON_XZ_IDLE);
    return j.ret;
}
