// altheon_audio.c — I2S capture, VAD, cloud STT + TTS.
#include "altheon_audio.h"

#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"   // verify HTTPS servers (OpenAI, relay, Meta…)
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "altheon_bsp.h"
#include "altheon_rt.h"
#include "altheon_stt.h"
#include "altheon_fx.h"
#include "altheon_el.h"
#include "esp_websocket_client.h"
#include "freertos/event_groups.h"

#define TAG "altheon_audio"
#define FRAME 480                 // 20 ms @ 24 kHz
#define MAX_UTTER_BYTES (ALTHEON_BSP_AUDIO_SR*2*12) // ~12 s cap (PSRAM)

static struct {
    altheon_audio_config_t cfg;
    char voice[32];
    char style[512];              // per-character speaking style (realtime TTS)
    char stt_lang[8];             // language hint (ISO "it") ("it", "ja"...), empty = auto
    TaskHandle_t listen_task;
    volatile bool listening;
} AU;

// --- WAV header for STT upload ----------------------------------------------
static void wav_header(uint8_t *h, int data_len, int sr) {
    int byte_rate = sr * 2;
    memcpy(h, "RIFF", 4);
    uint32_t chunk = 36 + data_len; memcpy(h+4, &chunk, 4);
    memcpy(h+8, "WAVEfmt ", 8);
    uint32_t sub1 = 16; memcpy(h+16,&sub1,4);
    uint16_t fmt=1, ch=1; memcpy(h+20,&fmt,2); memcpy(h+22,&ch,2);
    uint32_t srr=sr; memcpy(h+24,&srr,4); memcpy(h+28,&byte_rate,4);
    uint16_t ba=2, bps=16; memcpy(h+32,&ba,2); memcpy(h+34,&bps,2);
    memcpy(h+36,"data",4); memcpy(h+40,&data_len,4);
}

static float frame_rms(const int16_t *s, int n) {
    double acc=0; for (int i=0;i<n;i++){ float v=s[i]/32768.0f; acc+=v*v; }
    return sqrtf(acc/n);
}

// --- STT: POST a WAV, get text ----------------------------------------------
// One attempt with a given model. text gets the transcript; lang_out the
// detected language ("fr" from gpt-transcribe, "french" from whisper-1) so
// Altheon can reply in the language it heard.
static int stt_once(const char *model, const uint8_t *pcm, int pcm_len, char *text, size_t tlen,
                    char *lang_out, size_t llen) {
    const char *boundary = "----altheonAudioBoundary";
    char head[640], tail[64];
    // A language hint only when auto-language is off (otherwise let it detect).
    int hlen = altheon_stt_form_head(head, sizeof head, boundary, model, AU.stt_lang);
    if (hlen < 0) return -1;
    int tl = snprintf(tail, sizeof(tail), "\r\n--%s--\r\n", boundary);

    uint8_t wav[44]; wav_header(wav, pcm_len, AU.cfg.sample_rate);
    int total = hlen + sizeof(wav) + pcm_len + tl;

    esp_http_client_config_t c = { .crt_bundle_attach = esp_crt_bundle_attach, .url = AU.cfg.stt_url, .method = HTTP_METHOD_POST,
                                   .timeout_ms = 20000 };
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return -1;
    char auth[320]; snprintf(auth,sizeof(auth),"Bearer %s",AU.cfg.stt_key?AU.cfg.stt_key:"");
    esp_http_client_set_header(h,"Authorization",auth);
    char ctype[96]; snprintf(ctype,sizeof(ctype),"multipart/form-data; boundary=%s",boundary);
    esp_http_client_set_header(h,"Content-Type",ctype);

    int rc = -1;
    if (esp_http_client_open(h, total) == ESP_OK) {
        esp_http_client_write(h, head, hlen);
        esp_http_client_write(h, (const char*)wav, sizeof(wav));
        esp_http_client_write(h, (const char*)pcm, pcm_len);
        esp_http_client_write(h, tail, tl);
        esp_http_client_fetch_headers(h);
        int status = esp_http_client_get_status_code(h);
        // whisper-1 verbose_json carries segments too, so allow a generous buffer.
        const int RESP_MAX = 16384;
        char *resp = malloc(RESP_MAX);
        int r = resp ? esp_http_client_read_response(h, resp, RESP_MAX-1) : -1;
        if (r > 0) {
            resp[r] = '\0';
            if (status >= 200 && status < 300)
                rc = altheon_stt_parse(resp, (size_t)r, text, tlen, lang_out, llen);
            else
                ESP_LOGW(TAG, "STT %s: HTTP %d %.160s", model, status, resp);
        }
        free(resp);
    }
    esp_http_client_cleanup(h);
    return rc;
}

static int stt_transcribe(const uint8_t *pcm, int pcm_len, char *text, size_t tlen,
                          char *lang_out, size_t llen) {
    const char *m  = (AU.cfg.stt_model && *AU.cfg.stt_model) ? AU.cfg.stt_model : ALTHEON_STT_DEFAULT_MODEL;
    const char *fb = AU.cfg.stt_fallback_model;
    if (stt_once(m, pcm, pcm_len, text, tlen, lang_out, llen) == 0) return 0;
    if (fb && *fb && strcmp(fb, m)) {                 // e.g. new model not enabled on this key yet
        ESP_LOGW(TAG, "STT: %s failed, retrying with %s", m, fb);
        return stt_once(fb, pcm, pcm_len, text, tlen, lang_out, llen);
    }
    return -1;
}

// --- capture one utterance ---------------------------------------------------
static void listen_fn(void *arg) {
    (void)arg;
    uint8_t *buf = heap_caps_malloc(MAX_UTTER_BYTES, MALLOC_CAP_SPIRAM);
    if (!buf) { AU.listening=false; vTaskDelete(NULL); return; }
    int used=0, silence_ms=0, voiced=0; int16_t frame[FRAME];
    int got;
    int max_ms = AU.cfg.vad_max_ms?AU.cfg.vad_max_ms:10000;
    int sil_ms = AU.cfg.vad_silence_ms?AU.cfg.vad_silence_ms:800;
    float thr = AU.cfg.vad_threshold>0?AU.cfg.vad_threshold:0.02f;

    while (used < MAX_UTTER_BYTES - (int)sizeof(frame)) {
        got = altheon_bsp_mic_read(frame, sizeof(frame));
        if (got <= 0) break;
        int n = got/2;
        float rms = frame_rms(frame, n);
        memcpy(buf+used, frame, got); used += got;
        if (rms >= thr) { voiced=1; silence_ms=0; }
        else if (voiced) { silence_ms += (n*1000)/AU.cfg.sample_rate; }
        int elapsed_ms = (used/2*1000)/AU.cfg.sample_rate;
        if ((voiced && silence_ms >= sil_ms) || elapsed_ms >= max_ms) break;
    }

    if (voiced && used > 0) {
        char text[256]="";
        char lang[24] = "";
        if (stt_transcribe(buf, used, text, sizeof(text), lang, sizeof(lang)) == 0 && text[0]) {
            // Language first, so the reply to THIS utterance uses it.
            if (lang[0] && AU.cfg.on_language) AU.cfg.on_language(lang, AU.cfg.ctx);
            ESP_LOGI(TAG, "STT: %s", text);
            if (AU.cfg.on_transcript) AU.cfg.on_transcript(text, AU.cfg.ctx);
        } else ESP_LOGW(TAG, "STT empty/failed");
    }
    free(buf);
    AU.listening=false;
    vTaskDelete(NULL);
}

// --- TTS: POST text, get PCM, play ------------------------------------------
static void report_level(const void *pcm, size_t len);   // below: speaker loudness -> avatar
static void speaker_out(void *pcm, size_t len);
static esp_err_t speak_http(const char *text) {
    if (!text || !AU.cfg.tts_url || !AU.cfg.tts_url[0]) return ESP_ERR_INVALID_ARG;
    // Build JSON with cJSON so quotes, newlines and non-Latin text are escaped.
    cJSON *jb = cJSON_CreateObject();
    cJSON_AddStringToObject(jb, "model", AU.cfg.tts_model ? AU.cfg.tts_model : "tts-1");
    cJSON_AddStringToObject(jb, "voice", AU.voice[0] ? AU.voice : (AU.cfg.tts_voice ? AU.cfg.tts_voice : "alloy"));
    cJSON_AddStringToObject(jb, "input", text);
    cJSON_AddStringToObject(jb, "response_format", "pcm");   // 24 kHz 16-bit mono
    char *body = cJSON_PrintUnformatted(jb);
    cJSON_Delete(jb);
    if (!body) return ESP_ERR_NO_MEM;

    esp_http_client_config_t c = { .crt_bundle_attach = esp_crt_bundle_attach, .url=AU.cfg.tts_url, .method=HTTP_METHOD_POST,
                                   .timeout_ms=20000 };
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) { cJSON_free(body); return ESP_FAIL; }
    char auth[320]; snprintf(auth,sizeof(auth),"Bearer %s",AU.cfg.tts_key?AU.cfg.tts_key:"");
    esp_http_client_set_header(h,"Authorization",auth);
    esp_http_client_set_header(h,"Content-Type","application/json");

    esp_err_t ret = ESP_FAIL;
    if (esp_http_client_open(h, strlen(body)) == ESP_OK) {
        esp_http_client_write(h, body, strlen(body));
        esp_http_client_fetch_headers(h);
        // Keep whole 16-bit samples: a read can end mid-sample, carry the odd byte.
        uint8_t chunk[1025]; int r, carry = 0;
        while ((r = esp_http_client_read(h, (char*)chunk + carry, 1024)) > 0) {
            int have = r + carry, even = have & ~1;
            if (even) speaker_out(chunk, (size_t)even);               // effect, mouth, ES8311
            carry = have - even;
            if (carry) chunk[0] = chunk[even];
        }
        ret = ESP_OK;
    }
    esp_http_client_cleanup(h);
    cJSON_free(body);
    return ret;
}

// --- speaker loudness -> avatar mouth -------------------------------------------
static void (*s_level_cb)(float, void *); static void *s_level_ctx;
static altheon_fx_t *s_fx;                // character voice effect (PSRAM), NULL until first use
static bool s_fx_on;
void altheon_audio_set_fx(bool on) {
    if (on && !s_fx) {
        s_fx = heap_caps_malloc(sizeof *s_fx, MALLOC_CAP_SPIRAM);
        if (!s_fx) return;
        altheon_fx_init(s_fx, ALTHEON_BSP_AUDIO_SR, true);
    }
    s_fx_on = on && s_fx;
}
static void speaker_out(void *pcm, size_t len) {          // effect -> mouth level -> ES8311
    if (s_fx_on) altheon_fx_process(s_fx, pcm, len / 2);
    report_level(pcm, len);
    altheon_bsp_spk_write(pcm, len);
}
void altheon_audio_set_level_cb(void (*cb)(float level, void *ctx), void *ctx) { s_level_cb = cb; s_level_ctx = ctx; }
static void report_level(const void *pcm, size_t len) {
    if (!s_level_cb || len < 2) return;
    const int16_t *x = pcm; size_t n = len / 2; double acc = 0;
    for (size_t i = 0; i < n; i++) acc += (double)x[i] * x[i];
    float rms = (float)sqrt(acc / n) / 32768.0f;
    float lv = rms * 5.0f; if (lv > 1.0f) lv = 1.0f;          // speech sits around 0.05-0.2 RMS
    s_level_cb(lv, s_level_ctx);
}

// --- TTS via OpenAI Realtime (WebSocket) --------------------------------------
// One short session per reply: the voice can't change once a session has
// produced audio, and a fresh session keeps each character's style clean.
#define RT_CONNECTED (1u << 0)
#define RT_FINISHED  (1u << 1)
#define RT_MSG_MAX   (192 * 1024)        // one server event (base64 audio), PSRAM
#define RT_TIMEOUT_MS 30000

typedef struct {
    EventGroupHandle_t eg;
    char *buf; size_t used;
    bool failed, got_audio;
    char err[96];
} rt_ctx_t;

static void rt_sink(const uint8_t *pcm, size_t len, void *ctx) {
    rt_ctx_t *c = ctx; c->got_audio = true;
    speaker_out((void *)pcm, len);                             // effect, mouth, ES8311 (buffer is ours)
}

static void rt_event(void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)base;
    rt_ctx_t *c = arg;
    esp_websocket_event_data_t *d = data;
    switch (id) {
    case WEBSOCKET_EVENT_CONNECTED: xEventGroupSetBits(c->eg, RT_CONNECTED); break;
    case WEBSOCKET_EVENT_DATA:
        if (d->op_code != 0x1 && d->op_code != 0x0) break;      // text + continuation only
        if (d->op_code == 0x1 && d->payload_offset == 0) c->used = 0;
        if (c->used + (size_t)d->data_len >= RT_MSG_MAX) { c->used = 0; break; }   // oversize: drop
        memcpy(c->buf + c->used, d->data_ptr, d->data_len);
        c->used += d->data_len;
        if (d->fin && d->payload_offset + d->data_len >= d->payload_len) {
            altheon_rt_ev_t ev = altheon_rt_handle_event(c->buf, c->used, rt_sink, c, c->err, sizeof c->err);
            c->used = 0;
            if (ev == RT_EV_ERROR) { c->failed = true; xEventGroupSetBits(c->eg, RT_FINISHED); }
            else if (ev == RT_EV_DONE) xEventGroupSetBits(c->eg, RT_FINISHED);
        }
        break;
    case WEBSOCKET_EVENT_ERROR:
    case WEBSOCKET_EVENT_DISCONNECTED:
    case WEBSOCKET_EVENT_CLOSED:
        if (!(xEventGroupGetBits(c->eg) & RT_FINISHED)) { c->failed = true; snprintf(c->err, sizeof c->err, "connection lost"); }
        xEventGroupSetBits(c->eg, RT_FINISHED);
        break;
    default: break;
    }
}

static esp_err_t speak_realtime(const char *text) {
    rt_ctx_t c = { 0 };
    c.eg  = xEventGroupCreate();
    c.buf = heap_caps_malloc(RT_MSG_MAX, MALLOC_CAP_SPIRAM);
    char *hdr = malloc(400);
    char *m1 = altheon_rt_session_update(AU.voice, AU.style);
    char *m2 = altheon_rt_item(text);
    char *m3 = altheon_rt_response_create();
    esp_err_t ret = ESP_ERR_NO_MEM;
    esp_websocket_client_handle_t ws = NULL;
    if (!c.eg || !c.buf || !hdr || !m1 || !m2 || !m3) goto out;

    snprintf(hdr, 400, "Authorization: Bearer %s\r\n", AU.cfg.tts_key ? AU.cfg.tts_key : "");
    esp_websocket_client_config_t wc = {
        .uri = AU.cfg.tts_rt_url, .headers = hdr,
        .buffer_size = 8192, .task_stack = 8192, .network_timeout_ms = 10000,
        .disable_auto_reconnect = true, .crt_bundle_attach = esp_crt_bundle_attach,
    };
    ret = ESP_FAIL;
    ws = esp_websocket_client_init(&wc);
    if (!ws) goto out;
    esp_websocket_register_events(ws, WEBSOCKET_EVENT_ANY, rt_event, &c);
    if (esp_websocket_client_start(ws) != ESP_OK) goto out;
    if (!(xEventGroupWaitBits(c.eg, RT_CONNECTED | RT_FINISHED, pdFALSE, pdFALSE, pdMS_TO_TICKS(10000)) & RT_CONNECTED)) {
        ESP_LOGW(TAG, "realtime: could not connect"); goto out;
    }
    TickType_t to = pdMS_TO_TICKS(5000);
    if (esp_websocket_client_send_text(ws, m1, strlen(m1), to) < 0 ||
        esp_websocket_client_send_text(ws, m2, strlen(m2), to) < 0 ||
        esp_websocket_client_send_text(ws, m3, strlen(m3), to) < 0) goto out;
    xEventGroupWaitBits(c.eg, RT_FINISHED, pdFALSE, pdFALSE, pdMS_TO_TICKS(RT_TIMEOUT_MS));
    if (c.failed) ESP_LOGW(TAG, "realtime TTS: %s", c.err);
    ret = c.got_audio ? ESP_OK : ESP_FAIL;   // partial audio counts as spoken (no repeat via HTTP)
out:
    if (ws) { esp_websocket_client_close(ws, pdMS_TO_TICKS(1000)); esp_websocket_client_destroy(ws); }
    free(m1); free(m2); free(m3); free(hdr);
    if (c.buf) heap_caps_free(c.buf);
    if (c.eg) vEventGroupDelete(c.eg);
    return ret;
}

// --- TTS via ElevenLabs (Altheon's custom voice) ---------------------------
static char s_el_key[96], s_el_voice[48];
static int s_el_tuned = 1;
void altheon_audio_set_designed_voice(const char *api_key, const char *voice_id) {
    altheon_audio_set_el_voice(api_key, voice_id, 1);
}
void altheon_audio_set_el_voice(const char *api_key, const char *voice_id, int tuned) {
    s_el_tuned = tuned;
    if (api_key && *api_key && altheon_el_voice_id_valid(voice_id)) {
        snprintf(s_el_key, sizeof s_el_key, "%s", api_key);
        snprintf(s_el_voice, sizeof s_el_voice, "%s", voice_id);
    } else { s_el_key[0] = s_el_voice[0] = '\0'; }
}
static esp_err_t speak_eleven(const char *text) {
    char url[200];
    if (!s_el_voice[0] || altheon_el_url(url, sizeof url, s_el_voice)) return ESP_ERR_INVALID_STATE;
    char *body = altheon_el_body_ex(text, s_el_tuned);
    if (!body) return ESP_ERR_NO_MEM;
    esp_http_client_config_t c = { .crt_bundle_attach = esp_crt_bundle_attach, .url = url,
                                   .method = HTTP_METHOD_POST, .timeout_ms = 20000, .buffer_size = 2048 };
    esp_http_client_handle_t h = esp_http_client_init(&c);
    esp_err_t ret = ESP_FAIL;
    if (h) {
        esp_http_client_set_header(h, "xi-api-key", s_el_key);
        esp_http_client_set_header(h, "Content-Type", "application/json");
        int bl = strlen(body);
        if (esp_http_client_open(h, bl) == ESP_OK && esp_http_client_write(h, body, bl) == bl) {
            esp_http_client_fetch_headers(h);
            int st = esp_http_client_get_status_code(h);
            uint8_t chunk[1025]; int r, carry = 0, total = 0;
            if (st == 200) {
                while ((r = esp_http_client_read(h, (char *)chunk + carry, 1024)) > 0) {
                    int have = r + carry, even = have & ~1;
                    if (even) speaker_out(chunk, (size_t)even);       // effect, mouth, ES8311
                    carry = have - even; if (carry) chunk[0] = chunk[even];
                    total += r;
                }
                ret = total > 0 ? ESP_OK : ESP_FAIL;
            } else {
                r = esp_http_client_read(h, (char *)chunk, sizeof chunk - 1);
                chunk[r > 0 ? r : 0] = '\0';
                ESP_LOGW(TAG, "custom voice: HTTP %d %.160s", st, (char *)chunk);
            }
        }
        esp_http_client_cleanup(h);
    }
    free(body);
    return ret;
}

static esp_err_t speak_any(const char *text);
esp_err_t altheon_audio_speak(const char *text) {
    if (s_fx_on) altheon_fx_reset(s_fx);                      // no tail from the last reply
    esp_err_t r = speak_any(text);
    if (s_level_cb) s_level_cb(0.0f, s_level_ctx);           // mouth closes when done
    return r;
}
static esp_err_t speak_any(const char *text) {
    if (!text || !*text) return ESP_ERR_INVALID_ARG;
    if (s_el_voice[0]) {                                       // an ElevenLabs voice
        if (speak_eleven(text) == ESP_OK) return ESP_OK;
        ESP_LOGW(TAG, "ElevenLabs voice unavailable, using the OpenAI voice");
    }
    if (AU.cfg.tts_rt_url && AU.cfg.tts_rt_url[0]) {
        esp_err_t r = speak_realtime(text);
        if (r == ESP_OK) return r;
        ESP_LOGW(TAG, "realtime voice unavailable, trying HTTP speech");
    }
    return speak_http(text);
}

void altheon_audio_set_stt_language(const char *t){ if(t){ strncpy(AU.stt_lang,t,sizeof(AU.stt_lang)-1); AU.stt_lang[sizeof(AU.stt_lang)-1]='\0'; } else AU.stt_lang[0]='\0'; }
void altheon_audio_set_voice(const char *v){ if(v){ strncpy(AU.voice,v,sizeof(AU.voice)-1); AU.voice[sizeof(AU.voice)-1]='\0'; } }
void altheon_audio_set_voice_style(const char *v, const char *style){
    altheon_audio_set_voice(v);
    snprintf(AU.style, sizeof AU.style, "%s", style ? style : "");
}

esp_err_t altheon_audio_listen(void) {
    if (AU.listening) return ESP_ERR_INVALID_STATE;
    AU.listening = true;
    if (xTaskCreate(listen_fn,"altheon_listen",8192,NULL,6,&AU.listen_task)!=pdPASS){
        AU.listening=false; return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t altheon_audio_init(const altheon_audio_config_t *cfg) {
    if (!cfg) return ESP_ERR_INVALID_ARG;
    memset(&AU,0,sizeof(AU));
    AU.cfg = *cfg;
    AU.cfg.sample_rate = ALTHEON_BSP_AUDIO_SR;   // shared I2S bus rate (altheon_bsp)
    if (cfg->tts_voice) altheon_audio_set_voice(cfg->tts_voice);
    ESP_LOGI(TAG, "init ok (sr=%d, codec via altheon_bsp)", AU.cfg.sample_rate);
    return ESP_OK;
}
