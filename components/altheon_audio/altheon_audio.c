// altheon_audio.c — I2S capture, VAD; Gemini hears and speaks (altheon_gemini).
#include "altheon_audio.h"

#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"   // verify HTTPS servers 
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "altheon_bsp.h"
#include "altheon_gemini.h"
#include "altheon_fx.h"
#include "altheon_el.h"
#include "altheon_vad.h"
#include "altheon_level.h"
#include "esp_timer.h"

#define TAG "altheon_audio"
static esp_err_t altheon_audio_start(void);
#define FRAME 480                 // 20 ms @ 24 kHz
#define MAX_UTTER_BYTES (ALTHEON_BSP_AUDIO_SR*2*12) // ~12 s cap (PSRAM)

static struct {
    altheon_audio_config_t cfg;
    char voice[32];
    char style[512];              // per-character speaking style (Gemini voice)
    char stt_lang[8];             // language hint (ISO "it") ("it", "ja"...), empty = auto
    TaskHandle_t listen_task;
    volatile bool listening;
    volatile bool always, tapped;     // keep listening; the user tapped, so answer without a name
    altheon_vad_t vad;                // remembers how noisy the room is
    int64_t t_end, t_text, t_say; volatile bool first_pcm; int ms_hear, ms_think, ms_voice;
} AU;

static float frame_rms(const int16_t *s, int n) {
    float acc=0, sum=0; for (int i=0;i<n;i++){ float v=s[i]/32768.0f; acc+=v*v; sum+=v; }
    sum/=n; acc=acc/n-sum*sum;                 // without any constant offset
    return acc>0 ? sqrtf(acc) : 0;
}

// --- capture one utterance ---------------------------------------------------
#define PRE 20                                       // 400 ms kept from before speech was noticed
// Records until the speaker stops. Returns bytes at 16 kHz, 0 = nobody spoke.
static int capture(uint8_t *buf, bool tapped) {
    static int16_t frame[FRAME], pre[PRE][FRAME];
    altheon_hp_t hp = { 0 };
    int np = 0, used = 0, waited = 0;
    int max_ms = AU.cfg.vad_max_ms ? AU.cfg.vad_max_ms : 10000, sil = AU.cfg.vad_silence_ms ? AU.cfg.vad_silence_ms : 600;
    AU.vad.speaking = false; AU.vad.on = 0;
    for (int i = 0; tapped && i < 8; i++) altheon_bsp_mic_read(frame, sizeof frame);          // 160 ms: the beep dies away
    for (;;) {
        if (altheon_bsp_mic_read(frame, sizeof frame) <= 0) { vTaskDelay(pdMS_TO_TICKS(100)); return 0; }
        if (!tapped && (altheon_bsp_spk_busy() || AU.tapped || !AU.always)) return 0;       // our own voice, or plans changed
        altheon_hp(&hp, frame, FRAME);
        altheon_vad_ev_t ev = altheon_vad_feed(&AU.vad, frame_rms(frame, FRAME), 20, sil);
        if (!AU.vad.speaking && ev != VAD_ENDED) {
            memcpy(pre[np++ % PRE], frame, sizeof frame);
            waited += 20;
            if (tapped && waited >= 7000) return 0;
            continue;
        }
        int16_t *out = (int16_t *)(buf + used);
        #define DOWN(f) do { for (int i = 0; i + 2 < FRAME; i += 3) { *out++ = (f)[i]; *out++ = (int16_t)(((f)[i+1] + (f)[i+2]) / 2); } } while (0)   // 24 -> 16 kHz
        if (ev == VAD_STARTED) for (int i = np > PRE ? np - PRE : 0; i < np; i++) DOWN(pre[i % PRE]);
        DOWN(frame);
        used = (int)((uint8_t *)out - buf);
        if (ev == VAD_ENDED) { int cut = (sil - 200) * 32; return used > cut ? used - cut : used; }  // drop most of the silent tail
        if (used / 32 >= max_ms) { AU.vad.speaking = false; AU.vad.floor *= 1.5f; return used; }
    }
}
static void listen_fn(void *arg) {
    (void)arg;
    const int TMAX = 1024; char *text = malloc(TMAX);
    while (text) {
        bool tapped = AU.tapped; AU.tapped = false;
        if (!tapped && !AU.always) break;
        uint8_t *buf = heap_caps_malloc(MAX_UTTER_BYTES, MALLOC_CAP_SPIRAM);
        if (!buf) break;
        int used = capture(buf, tapped);
        if (used > 0 && (tapped || AU.vad.voiced_ms >= 200)) {
            char lang[24] = "";
            AU.t_end = esp_timer_get_time(); AU.t_say = 0; AU.ms_hear = AU.ms_think = AU.ms_voice = 0;
            if (tapped && AU.cfg.on_heard) AU.cfg.on_heard(AU.cfg.ctx);    // "Thinking..."
            float lift = altheon_lift((int16_t *)buf, used / 2);
            if (lift > 1) ESP_LOGI(TAG, "quiet voice: %.1f times louder", lift);
            esp_err_t e = altheon_gemini_hear(buf, used, 16000, AU.stt_lang, text, TMAX, lang, sizeof lang);
            heap_caps_free(buf); buf = NULL;                               // the reply needs the memory
            AU.t_text = esp_timer_get_time(); AU.ms_hear = (int)((AU.t_text - AU.t_end) / 1000);
            if (e != ESP_OK) { if (!tapped) vTaskDelay(pdMS_TO_TICKS(15000)); }      // always listening: don't hammer a busy service
            else if (text[0]) {
                bool mine = tapped || !AU.cfg.on_overheard || AU.cfg.on_overheard(text, AU.cfg.ctx);
                if (mine) {
                    // Language first, so the reply to THIS utterance uses it.
                    if (lang[0] && AU.cfg.on_language) AU.cfg.on_language(lang, AU.cfg.ctx);
                    ESP_LOGI(TAG, "heard (%s): %s", lang, text);
                    if (AU.cfg.on_transcript) AU.cfg.on_transcript(text, AU.cfg.ctx);
                    if (AU.cfg.on_done) AU.cfg.on_done(AU.cfg.ctx);
                }
            } else if (tapped && AU.cfg.on_nothing) AU.cfg.on_nothing(AU.cfg.ctx);
        } else if (tapped && AU.cfg.on_nothing) AU.cfg.on_nothing(AU.cfg.ctx);
        if (buf) heap_caps_free(buf);
        if (tapped && AU.cfg.on_done) AU.cfg.on_done(AU.cfg.ctx);
    }
    free(text);
    AU.listening=false;
    if (AU.always || AU.tapped) altheon_audio_start();                     // asked for while we were closing
    vTaskDelete(NULL);
}

// --- speaker loudness -> the mouth on screen -------------------------------------------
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
static void report_level(const void *pcm, size_t len);
static void speaker_out(void *pcm, size_t len) {          // effect -> mouth level -> ES8311
    if (AU.first_pcm) { AU.first_pcm = false; AU.ms_voice = (int)((esp_timer_get_time() - AU.t_say) / 1000); }
    if (s_fx_on) altheon_fx_process(s_fx, pcm, len / 2);
    report_level(pcm, len);
    altheon_bsp_spk_write(pcm, len);
}
void altheon_audio_play(void *pcm, size_t len) { report_level(pcm, len); altheon_bsp_spk_write(pcm, len); }
void altheon_audio_play_end(void) { if (s_level_cb) s_level_cb(0.0f, s_level_ctx); }
void altheon_audio_set_level_cb(void (*cb)(float level, void *ctx), void *ctx) { s_level_cb = cb; s_level_ctx = ctx; }
static void report_level(const void *pcm, size_t len) {
    if (!s_level_cb || len < 2) return;
    const int16_t *x = pcm; size_t n = len / 2; double acc = 0;
    for (size_t i = 0; i < n; i++) acc += (double)x[i] * x[i];
    float rms = (float)sqrt(acc / n) / 32768.0f;
    float lv = rms * 5.0f; if (lv > 1.0f) lv = 1.0f;          // speech sits around 0.05-0.2 RMS
    s_level_cb(lv, s_level_ctx);
}

static void gemini_sink(uint8_t *pcm, size_t len, void *ctx) { (void)ctx; speaker_out(pcm, len); }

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
    if (AU.t_text && !AU.t_say) { AU.t_say = esp_timer_get_time(); AU.ms_think = (int)((AU.t_say - AU.t_text) / 1000); AU.first_pcm = true; }
    esp_err_t r = speak_any(text);
    if (s_level_cb) s_level_cb(0.0f, s_level_ctx);           // mouth closes when done
    return r;
}
static esp_err_t speak_any(const char *text) {
    if (!text || !*text) return ESP_ERR_INVALID_ARG;
    if (s_el_voice[0]) {                                       // an ElevenLabs voice
        if (speak_eleven(text) == ESP_OK) return ESP_OK;
        ESP_LOGW(TAG, "ElevenLabs voice unavailable, using the Gemini voice");
    }
    return altheon_gemini_speak(text, AU.voice, AU.style, gemini_sink, NULL);
}

void altheon_audio_set_stt_language(const char *t){ if(t){ strncpy(AU.stt_lang,t,sizeof(AU.stt_lang)-1); AU.stt_lang[sizeof(AU.stt_lang)-1]='\0'; } else AU.stt_lang[0]='\0'; }
void altheon_audio_set_voice(const char *v){ if(v){ strncpy(AU.voice,v,sizeof(AU.voice)-1); AU.voice[sizeof(AU.voice)-1]='\0'; } }
void altheon_audio_set_voice_style(const char *v, const char *style){
    altheon_audio_set_voice(v);
    snprintf(AU.style, sizeof AU.style, "%s", style ? style : "");
}

// Two soft rising notes, made here: no network, so it answers the tap at once.
void altheon_audio_chime(void) {
    int16_t *b = malloc(FRAME * sizeof *b);
    if (!b) return;
    for (int f = 0; f < 10; f++) {                            // 200 ms
        for (int i = 0; i < FRAME; i++) {
            int n = f * FRAME + i, k = n % (5 * FRAME); float hz = n < 5 * FRAME ? 660.0f : 880.0f;
            float env = k < 240 ? k / 240.0f : 1.0f - (float)(k - 240) / (5 * FRAME - 240);
            b[i] = (int16_t)(5000.0f * env * sinf(6.2831853f * hz * n / ALTHEON_BSP_AUDIO_SR));
        }
        altheon_bsp_spk_write(b, FRAME * sizeof *b);
    }
    free(b);
}

static esp_err_t altheon_audio_start(void) {
    if (AU.listening) return ESP_OK;                  // the running task notices the change
    AU.listening = true;
    if (xTaskCreate(listen_fn,"altheon_listen",16384,NULL,6,&AU.listen_task)!=pdPASS){
        AU.listening=false; return ESP_FAIL;
    }
    return ESP_OK;
}
esp_err_t altheon_audio_listen(void) {
    if (AU.listening && !AU.always) return ESP_ERR_INVALID_STATE;
    AU.tapped = true;
    return altheon_audio_start();
}
// 0 close by, 1 in the room, 2 across the room. Safe before and after init.
static int s_mic_mode = 1;
void altheon_audio_set_mic(int mode) {
    static const float DB[3] = { 30, 34.5f, 37.5f }, SENS[3] = { 1, .7f, .45f };
    s_mic_mode = mode < 0 ? 0 : mode > 2 ? 2 : mode;
    AU.vad.sens = SENS[s_mic_mode]; AU.vad.floor = 0;                  // learn the room again
    altheon_bsp_set_mic_gain(DB[s_mic_mode]);
}
int altheon_audio_mic(void) { return s_mic_mode; }
void altheon_audio_set_always(bool on) { AU.always = on; if (on) altheon_audio_start(); }
bool altheon_audio_listening(void) { return AU.listening; }
bool altheon_audio_always(void) { return AU.always; }
void altheon_audio_timing(int *hear, int *think, int *voice) { *hear = AU.ms_hear; *think = AU.ms_think; *voice = AU.ms_voice; }

esp_err_t altheon_audio_init(const altheon_audio_config_t *cfg) {
    if (!cfg) return ESP_ERR_INVALID_ARG;
    memset(&AU,0,sizeof(AU));
    AU.cfg = *cfg;
    AU.cfg.sample_rate = ALTHEON_BSP_AUDIO_SR;   // shared I2S bus rate (altheon_bsp)
    ESP_LOGI(TAG, "init ok (sr=%d, codec via altheon_bsp)", AU.cfg.sample_rate);
    return ESP_OK;
}
