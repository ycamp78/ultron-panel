// altheon_speaker.c — see altheon_speaker.h.
// Stream: frames of [length, 16-bit little endian][24 kHz 16-bit mono]. Length 0 is a
// heartbeat, 65535 means another device took over; the page answers each one with GET /a, which is how we know it is awake.
#include "altheon_speaker.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "altheon_bsp.h"

#define TAG "altheon_spk"
#define PORT 8080
#define ASLEEP_US 4000000
#define FRAME 1920                                   // 40 ms

static const char PAGE[] =
"<!doctype html><html><head><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'><title>Altheon speaker</title><link rel=icon href='data:,'>"
"<style>body{background:#0a0e14;color:#e6eaf0;font:18px/1.5 system-ui;margin:0;padding:28px;max-width:480px}h1{font-size:24px;margin:0 0 12px}"
"button{font:600 18px system-ui;width:100%;padding:15px;border:0;border-radius:12px;background:#2f6fe0;color:#fff;margin-top:14px}button.b{background:#161c26}"
"#s{margin:20px 0 0;padding:14px;border-radius:12px;background:#161c26}li{margin:6px 0}ol{padding-left:22px}small{color:#9aa4b5}</style></head><body>"
"<h1>Altheon speaker</h1><ol><li>In this device's Bluetooth settings, connect your speaker.</li><li>Tap Start.</li><li>Keep this page open and the screen on.</li></ol>"
"<button id=g>Start</button><button id=t class=b hidden>Test sound</button><div id=s>Not started</div>"
"<p><small>If this page closes or the device goes to sleep, the panel speaks from its own speaker again. On iPhone, turn silent mode off.</small></p>"
"<script>"
"var k=location.search,c,t=0,on=0,S=window.S={n:0,peak:0,beats:0,late:0},el=function(i){return document.getElementById(i)},say=function(x){el('s').textContent=x};"
"function play(b){var n=b.length>>1,d=new DataView(b.buffer,b.byteOffset,n*2),a=c.createBuffer(1,n,24000),f=a.getChannelData(0);"
"for(var i=0;i<n;i++){f[i]=d.getInt16(i*2,true)/32768;if(f[i]>S.peak)S.peak=f[i]}S.n+=n;"
"var q=c.createBufferSource();q.buffer=a;q.connect(c.destination);if(t<c.currentTime+.02){if(t)S.late++;t=c.currentTime+.25}q.start(t);t+=n/24000}"
"async function run(){for(;;){try{var r=await fetch('/s'+k,{cache:'no-store'});if(r.status==403){say('This address is no longer valid. Scan the code on the panel again.');return}"
"if(!r.ok)throw 0;var rd=r.body.getReader(),b=new Uint8Array(0);say('Connected. The panel\\'s voice plays here.');"
"for(;;){var x=await rd.read();if(x.done)break;var m=new Uint8Array(b.length+x.value.length);m.set(b);m.set(x.value,b.length);b=m;"
"while(b.length>=2){var l=b[0]|b[1]<<8;if(l==65535){on=0;el('g').hidden=false;el('t').hidden=true;say('Another device is the speaker now. Tap Start to use this one.');return}if(!l){S.beats++;if(c.state=='running')fetch('/a'+k,{cache:'no-store'}).catch(function(){});else{c.resume();say('Paused by this device. Tap the page.')}b=b.slice(2);continue}"
"if(b.length<2+l)break;play(b.slice(2,2+l));b=b.slice(2+l)}}}catch(e){}"
"say('Connection lost. Trying again...');await new Promise(function(z){setTimeout(z,2000)})}}"
"el('g').onclick=function(){if(on)return;on=1;t=0;if(c)c.close();try{navigator.audioSession.type='playback'}catch(e){}var A=window.AudioContext||window.webkitAudioContext;"
"try{c=new A({sampleRate:24000})}catch(e){c=new A()}c.resume();c.onstatechange=function(){if(c.state=='running')say('Connected. The panel\\'s voice plays here.')};"
"el('g').hidden=true;el('t').hidden=false;say('Connecting...');run()};"
"document.onclick=function(){if(c&&c.state!='running')c.resume()};"
"el('t').onclick=function(){fetch('/t'+k,{cache:'no-store'}).catch(function(){})}"
"</script></body></html>";

static struct {
    httpd_handle_t h; altheon_speaker_cbs_t cb; char key[17];
    StreamBufferHandle_t sb; SemaphoreHandle_t mx;
    volatile int gen;                                // the newest listener; older ones leave
    volatile bool streaming, connected; volatile int64_t ack;
    TaskHandle_t watch; volatile int streams;
} S;

// Every piece of sound on its way to the speaker. True = the page plays it.
static bool tap(const void *pcm, size_t n) {
    if (!S.connected) return false;
    xSemaphoreTake(S.mx, portMAX_DELAY);             // a stream buffer takes one writer at a time
    xStreamBufferSend(S.sb, pcm, n & ~1u, 0);        // full = network stuck: that bit is lost
    xSemaphoreGive(S.mx);
    return true;
}
static void set_connected(bool yes) {
    if (S.connected == yes) return;
    S.connected = yes;
    ESP_LOGI(TAG, "%s", yes ? "a device plays our sound" : "back to the panel's speaker");
    if (S.cb.on_connected) S.cb.on_connected(yes);
}
static void watch_task(void *a) {
    (void)a;
    while (S.h) {
        vTaskDelay(pdMS_TO_TICKS(250));
        set_connected(S.streaming && esp_timer_get_time() - S.ack < ASLEEP_US);
    }
    set_connected(false);
    S.watch = NULL;
    vTaskDelete(NULL);
}
static bool allowed(httpd_req_t *r) {
    char q[48] = "", k[20] = "";
    if (httpd_req_get_url_query_str(r, q, sizeof q) == ESP_OK && httpd_query_key_value(q, "k", k, sizeof k) == ESP_OK && !strcmp(k, S.key)) return true;
    httpd_resp_set_status(r, "403 Forbidden"); httpd_resp_sendstr(r, "Scan the code on the panel again.");
    return false;
}
static esp_err_t h_page(httpd_req_t *r) { if (!allowed(r)) return ESP_OK; httpd_resp_set_type(r, "text/html; charset=utf-8"); httpd_resp_set_hdr(r, "Referrer-Policy", "no-referrer"); return httpd_resp_send(r, PAGE, sizeof PAGE - 1); }
static esp_err_t h_ack(httpd_req_t *r) { if (!allowed(r)) return ESP_OK; S.ack = esp_timer_get_time(); httpd_resp_set_status(r, "204 No Content"); return httpd_resp_send(r, NULL, 0); }
static void test_task(void *a) { (void)a; if (S.cb.on_test) S.cb.on_test(); vTaskDelete(NULL); }
static esp_err_t h_test(httpd_req_t *r) { if (!allowed(r)) return ESP_OK; xTaskCreate(test_task, "spk_test", 4096, NULL, 4, NULL); httpd_resp_set_status(r, "204 No Content"); return httpd_resp_send(r, NULL, 0); }

static void stream_task(void *arg) {
    httpd_req_t *r = arg;
    int me = ++S.gen;
    for (int i = 0; i < 120 && S.streaming; i++) vTaskDelay(pdMS_TO_TICKS(50));     // the one before us leaves
    uint8_t *b = malloc(2 + FRAME);
    if (b && !S.streaming && me == S.gen && S.h) {
        S.streaming = true;
        xStreamBufferReset(S.sb);
        int one = 1; setsockopt(httpd_req_to_sockfd(r), IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        httpd_resp_set_type(r, "application/octet-stream"); httpd_resp_set_hdr(r, "Cache-Control", "no-store");
        int64_t beat = 0; size_t have = 0;
        while (me == S.gen && S.h) {
            int64_t now = esp_timer_get_time();
            if (now - beat > 1000000) {
                beat = now; b[0] = b[1] = 0;
                if (httpd_resp_send_chunk(r, (char *)b, 2) != ESP_OK) break;
            }
            have = xStreamBufferReceive(S.sb, b + 2, FRAME, pdMS_TO_TICKS(100));
            have &= ~(size_t)1;
            if (!have) continue;
            b[0] = (uint8_t)have; b[1] = (uint8_t)(have >> 8);
            if (httpd_resp_send_chunk(r, (char *)b, have + 2) != ESP_OK) break;
        }
        if (me != S.gen && S.h) { b[0] = b[1] = 0xff; httpd_resp_send_chunk(r, (char *)b, 2); }
        httpd_resp_send_chunk(r, NULL, 0);
        S.streaming = false; S.ack = 0;
    }
    free(b);
    httpd_req_async_handler_complete(r);
    S.streams--;
    vTaskDelete(NULL);
}
static esp_err_t h_stream(httpd_req_t *r) {
    if (!allowed(r)) return ESP_OK;
    httpd_req_t *c;
    if (S.streams >= 2 || httpd_req_async_handler_begin(r, &c) != ESP_OK) { httpd_resp_set_status(r, "503 Busy"); return httpd_resp_sendstr(r, "busy"); }
    S.streams++;
    if (xTaskCreate(stream_task, "spk_stream", 4096, c, 6, NULL) != pdPASS) { S.streams--; httpd_req_async_handler_complete(c); return ESP_FAIL; }
    return ESP_OK;
}

esp_err_t altheon_speaker_start(const char *key, const altheon_speaker_cbs_t *cbs) {
    if (S.h) return ESP_OK;
    for (int i = 0; i < 20 && S.watch; i++) vTaskDelay(pdMS_TO_TICKS(50));
    if (!S.mx) S.mx = xSemaphoreCreateMutex();
    if (!S.sb) S.sb = xStreamBufferCreateWithCaps(96000, 1, MALLOC_CAP_SPIRAM);       // 2 s
    if (!S.mx || !S.sb) return ESP_ERR_NO_MEM;
    S.cb = *cbs; snprintf(S.key, sizeof S.key, "%s", key); S.ack = 0;
    httpd_config_t c = HTTPD_DEFAULT_CONFIG();
    c.server_port = PORT; c.ctrl_port = 32790; c.max_open_sockets = 4; c.lru_purge_enable = true;
    esp_err_t e = httpd_start(&S.h, &c);
    if (e != ESP_OK) { S.h = NULL; return e; }
    const httpd_uri_t u[] = { { .uri = "/", .method = HTTP_GET, .handler = h_page }, { .uri = "/s", .method = HTTP_GET, .handler = h_stream },
                              { .uri = "/a", .method = HTTP_GET, .handler = h_ack }, { .uri = "/t", .method = HTTP_GET, .handler = h_test } };
    for (int i = 0; i < 4; i++) httpd_register_uri_handler(S.h, &u[i]);
    if (xTaskCreate(watch_task, "spk_watch", 3072, NULL, 3, &S.watch) != pdPASS) { httpd_stop(S.h); S.h = NULL; return ESP_ERR_NO_MEM; }
    altheon_bsp_spk_remote(tap);
    return ESP_OK;
}
void altheon_speaker_stop(void) {
    httpd_handle_t h = S.h;
    if (!h) return;
    altheon_bsp_spk_remote(NULL);
    S.h = NULL; S.gen++;                             // the stream task leaves first
    for (int i = 0; i < 140 && S.streams; i++) vTaskDelay(pdMS_TO_TICKS(50));
    httpd_stop(h);
}
bool altheon_speaker_running(void) { return S.h != NULL; }
bool altheon_speaker_connected(void) { return S.connected; }
bool altheon_speaker_url(char *o, size_t n) {
    esp_netif_t *f = esp_netif_get_default_netif(); esp_netif_ip_info_t ip;
    if (!f || esp_netif_get_ip_info(f, &ip) != ESP_OK || !ip.ip.addr) { if (n) o[0] = 0; return false; }
    snprintf(o, n, "http://" IPSTR ":%d/?k=%s", IP2STR(&ip.ip), PORT, S.key);
    return true;
}
