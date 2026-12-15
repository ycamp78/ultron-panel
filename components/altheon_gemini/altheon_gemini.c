// altheon_gemini.c — see altheon_gemini.h.
#include "altheon_gemini.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_timer.h"

#define TAG  "altheon_gemini"
#define BASE "https://generativelanguage.googleapis.com/v1beta"

static struct { const char *key; void (*problem)(const char *, void *); void *ctx; } G;
// One connection kept open between requests: opening a secure connection takes
// this chip a second or more, and a spoken answer needs three requests.
static struct { esp_http_client_handle_t h; SemaphoreHandle_t mx; int64_t used; } K;
#define KEEP_US 50000000LL

void altheon_gemini_init(const char *key, void (*p)(const char *, void *), void *ctx) {
    G.key = key; G.problem = p; G.ctx = ctx;
    if (!K.mx) K.mx = xSemaphoreCreateMutex();
}

const char *const ALTHEON_GEMINI_VOICES[] = {
    "Zephyr","Puck","Charon","Kore","Fenrir","Leda","Orus","Aoede","Callirrhoe","Autonoe","Enceladus","Iapetus",
    "Umbriel","Algieba","Despina","Erinome","Algenib","Rasalgethi","Laomedeia","Achernar","Alnilam","Schedar",
    "Gacrux","Pulcherrima","Achird","Zubenelgenubi","Sadachbia","Sadaltager","Sulafat","Vindemiatrix", NULL };
const char *altheon_gemini_voice_find(const char *n) {
    for (int i = 0; n && ALTHEON_GEMINI_VOICES[i]; i++) if (!strcasecmp(n, ALTHEON_GEMINI_VOICES[i])) return ALTHEON_GEMINI_VOICES[i];
    return NULL;
}

// What went wrong, in words for the screen (95 characters at most).
const char *altheon_gemini_problem(int st, const char *body) {
    if (!body) body = "";
    if (st == 401 || st == 403 || strstr(body, "API key") || strstr(body, "API_KEY"))
        return "Gemini did not accept the key. Hold the ring for 2 seconds to enter it again.";
    if (strstr(body, "location is not supported")) return "Gemini is not available in this country.";
    if (st == 429) return "Gemini's usage limit is reached. Wait a little, or check your plan at Google AI Studio.";
    if (st == 404) return "This Gemini model is no longer available. The panel needs an update.";
    if (st >= 500) return "Gemini is busy. Please try again in a minute.";
    if (st <= 0)   return "I can't reach Gemini. Check the Wi-Fi.";
    static char m[48]; snprintf(m, sizeof m, "Gemini refused the request (error %d).", st);
    return m;
}
static bool try_other_model(int st) { return st == 404 || st == 429 || st >= 500; }
// step: which part failed, so a photo of the screen is enough to find the fault.
static void complain(const char *step, int st, const char *body) {
    char m[96]; const char *p = altheon_gemini_problem(st, body);
    if (st >= 400 && strlen(p) + strlen(step) + 8 < sizeof m) { snprintf(m, sizeof m, "%s (%s %d)", p, step, st); p = m; }
    if (G.problem) G.problem(p, G.ctx);
}
// Overload usually passes in seconds: wait 1, 2, 3 s between tries.
static void pause_before(int try_no, int st) { if (try_no > 0 && st >= 500) vTaskDelay(pdMS_TO_TICKS(try_no > 3 ? 3000 : try_no * 1000)); }

// --- HTTP ----------------------------------------------------------------------
typedef struct { char *p; size_t n, cap; } buf_t;
static bool buf_add(buf_t *b, const char *d, size_t n) {
    if (b->n + n + 1 > b->cap) {
        size_t c = b->cap ? b->cap * 2 : 4096;
        while (c < b->n + n + 1) c *= 2;
        if (c > 4u * 1024 * 1024) return false;
        char *q = heap_caps_realloc(b->p, c, MALLOC_CAP_SPIRAM);
        if (!q) return false;
        b->p = q; b->cap = c;
    }
    memcpy(b->p + b->n, d, n); b->n += n; b->p[b->n] = 0;
    return true;
}
typedef struct { const uint8_t *hdr, *pcm; size_t hlen, plen; } audio_t;

static bool put(esp_http_client_handle_t h, const char *d, size_t n) {
    while (n) { int w = esp_http_client_write(h, d, (int)(n > 4096 ? 4096 : n)); if (w <= 0) return false; d += w; n -= (size_t)w; }
    return true;
}
static size_t b64_enc(const uint8_t *in, size_t n, char *o) {
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t k = 0;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)in[i] << 16 | (i + 1 < n ? in[i+1] << 8 : 0) | (i + 2 < n ? in[i+2] : 0);
        o[k++] = T[v >> 18]; o[k++] = T[v >> 12 & 63]; o[k++] = i + 1 < n ? T[v >> 6 & 63] : '='; o[k++] = i + 2 < n ? T[v & 63] : '=';
    }
    return k;
}
static bool put_audio(esp_http_client_handle_t h, const audio_t *a) {
    size_t total = a->hlen + a->plen, at = 0; bool ok = true;
    uint8_t *raw = malloc(1536); char *enc = malloc(2048);
    while (ok && raw && enc && at < total) {
        size_t n = 0;
        while (n < 1536 && at < total) {
            const uint8_t *s = at < a->hlen ? a->hdr + at : a->pcm + (at - a->hlen);
            size_t left = at < a->hlen ? a->hlen - at : total - at, m = 1536 - n < left ? 1536 - n : left;
            memcpy(raw + n, s, m); n += m; at += m;
        }
        ok = put(h, enc, b64_enc(raw, n, enc));
    }
    ok = ok && raw && enc;
    free(raw); free(enc);
    return ok;
}
// POST pre [+ base64 audio + post]. A 200 reply goes to on_data in pieces, any
// other reply into err. Returns the HTTP status, or -1 (no connection).
static esp_http_client_handle_t client_new(const char *url) {
    esp_http_client_config_t c = { .url = url, .method = HTTP_METHOD_POST, .timeout_ms = 30000, .keep_alive_enable = true,
                                   .crt_bundle_attach = esp_crt_bundle_attach, .buffer_size = 4096, .buffer_size_tx = 2048 };
    return esp_http_client_init(&c);
}
static int post(const char *url, const char *pre, const audio_t *a, const char *tail,
                bool (*on_data)(const char *, size_t, void *), void *ctx, char *err, size_t elen) {
    err[0] = 0;
    char *auth = malloc(strlen(G.key) + 8), *chunk = malloc(2048);
    if (!auth || !chunk) { free(auth); free(chunk); return -1; }
    sprintf(auth, "Bearer %s", G.key);
    bool kept = K.mx && xSemaphoreTake(K.mx, pdMS_TO_TICKS(4000)) == pdTRUE;       // busy (another answer playing): use a second one
    esp_http_client_handle_t h = kept ? K.h : NULL;
    if (h && esp_timer_get_time() - K.used > KEEP_US) { esp_http_client_cleanup(h); h = NULL; }
    bool reused = h != NULL, whole = false;
    size_t total = strlen(pre) + (a ? (a->hlen + a->plen + 2) / 3 * 4 + strlen(tail) : 0);
    int st = -1;
    for (int go = 0; go < 2; go++) {
        if (!h) h = client_new(url);
        if (!h) break;
        esp_http_client_set_url(h, url);
        esp_http_client_set_method(h, *pre ? HTTP_METHOD_POST : HTTP_METHOD_GET);
        bool compat = strstr(url, "/openai/") != NULL;                               // one kind of key header, never both
        esp_http_client_delete_header(h, compat ? "x-goog-api-key" : "Authorization");
        esp_http_client_set_header(h, compat ? "Authorization" : "x-goog-api-key", compat ? auth : G.key);
        esp_http_client_set_header(h, "Content-Type", "application/json");
        if (esp_http_client_open(h, (int)total) == ESP_OK && put(h, pre, strlen(pre)) &&
            (!a || (put_audio(h, a) && put(h, tail, strlen(tail)))) && esp_http_client_fetch_headers(h) >= 0) {
            st = esp_http_client_get_status_code(h);
            int n; size_t e = 0; bool stop = false;
            while (!stop && (n = esp_http_client_read(h, chunk, 2048)) > 0) {
                if (st == 200) stop = !on_data(chunk, (size_t)n, ctx);
                else { size_t m = e + n < elen - 1 ? (size_t)n : elen - 1 - e; memcpy(err + e, chunk, m); e += m; err[e] = 0; }
            }
            whole = !stop && esp_http_client_is_complete_data_received(h);
        }
        if (st > 0 || !reused) break;
        esp_http_client_cleanup(h); h = NULL; reused = false;                         // Google had closed it: once more, fresh
    }
    bool keep = kept && h && whole;
    if (h && !keep) esp_http_client_cleanup(h);
    if (kept) { K.h = keep ? h : NULL; K.used = esp_timer_get_time(); xSemaphoreGive(K.mx); }
    free(auth); free(chunk);
    if (st != 200) ESP_LOGW(TAG, "HTTP %d %.300s", st, err);
    return st;
}
static bool ignore(const char *d, size_t n, void *ctx) { (void)d; (void)n; (void)ctx; return true; }
void altheon_gemini_warm(void) {
    if (!G.key || !G.key[0] || (K.h && esp_timer_get_time() - K.used < KEEP_US / 2)) return;
    char err[128]; post(BASE "/models?pageSize=1", "", NULL, NULL, ignore, NULL, err, sizeof err);
}
static char s_extra[40];                     // one more name people may call
void altheon_gemini_extra_name(const char *n) { size_t k = 0; s_extra[0] = 0; if (n && *n) { memcpy(s_extra, ", ", 2); k = 2; for (; *n && k < sizeof s_extra - 1; n++) if (*n != '"' && *n != '\\' && (unsigned char)*n >= 32) s_extra[k++] = *n; s_extra[k] = 0; } }
static bool have_key(bool loud) {
    if (G.key && G.key[0]) return true;
    if (loud && G.problem) G.problem("Add your Gemini key: hold the ring for 2 seconds.", G.ctx);
    return false;
}
static bool collect(const char *d, size_t n, void *ctx) { return buf_add(ctx, d, n); }

// --- thinking ------------------------------------------------------------------
char *altheon_gemini_chat(cJSON *root, bool loud) {
    if (!have_key(loud)) return NULL;
    static const char *const M[] = { ALTHEON_GEMINI_CHAT, ALTHEON_GEMINI_CHAT_2, ALTHEON_GEMINI_SPARE, ALTHEON_GEMINI_CHAT };
    char err[512]; int st = -1;
    if (!cJSON_GetObjectItem(root, "reasoning_effort")) cJSON_AddStringToObject(root, "reasoning_effort", "low");   // quick answers
    for (int i = 0; i < 4; i++) {
        pause_before(i, st);
        if (i == 3) cJSON_DeleteItemFromObject(root, "reasoning_effort");      // last try: the plainest request
        cJSON_DeleteItemFromObject(root, "model"); cJSON_AddStringToObject(root, "model", M[i]);
        char *body = cJSON_PrintUnformatted(root);
        if (!body) return NULL;
        buf_t b = {0};
        st = post(BASE "/openai/chat/completions", body, NULL, NULL, collect, &b, err, sizeof err);
        cJSON_free(body);
        if (st == 200 && b.p) return b.p;
        free(b.p);
        if (!try_other_model(st)) break;
    }
    if (loud) complain("think", st, err);
    return NULL;
}

// --- hearing ---------------------------------------------------------------------
static void wav_header(uint8_t *h, uint32_t len, uint32_t sr) {
    uint32_t v; uint16_t s;
    memcpy(h, "RIFF", 4); v = 36 + len; memcpy(h+4, &v, 4); memcpy(h+8, "WAVEfmt ", 8); v = 16; memcpy(h+16, &v, 4);
    s = 1; memcpy(h+20, &s, 2); memcpy(h+22, &s, 2); memcpy(h+24, &sr, 4); v = sr * 2; memcpy(h+28, &v, 4);
    s = 2; memcpy(h+32, &s, 2); s = 16; memcpy(h+34, &s, 2); memcpy(h+36, "data", 4); memcpy(h+40, &len, 4);
}
int altheon_gemini_parse_heard(const char *reply, char *text, size_t tlen, char *lang, size_t llen) {
    text[0] = 0; if (lang && llen) lang[0] = 0;
    cJSON *r = cJSON_Parse(reply);
    const char *c = cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetArrayItem(cJSON_GetObjectItem(r, "choices"), 0), "message"), "content"));
    const char *a = c ? strchr(c, '{') : NULL, *z = c ? strrchr(c, '}') : NULL;      // may be wrapped in ```json
    cJSON *j = a && z > a ? cJSON_ParseWithLength(a, (size_t)(z - a + 1)) : NULL;
    const char *t = cJSON_GetStringValue(cJSON_GetObjectItem(j, "text")), *l = cJSON_GetStringValue(cJSON_GetObjectItem(j, "language"));
    if (t) snprintf(text, tlen, "%s", t);
    if (l && lang && llen) {
        size_t i = 0;
        for (; l[i] && l[i] != '-' && l[i] != '_' && i + 1 < llen; i++) lang[i] = (char)tolower((unsigned char)l[i]);
        lang[i] = 0;
    }
    int rc = t ? 0 : -1;
    cJSON_Delete(j); cJSON_Delete(r);
    return rc;
}
esp_err_t altheon_gemini_hear(const uint8_t *pcm, size_t len, int rate, const char *hint, char *text, size_t tlen, char *lang, size_t llen) {
    text[0] = 0;
    if (!have_key(true)) return ESP_ERR_INVALID_STATE;
    static const char *const M[] = { ALTHEON_GEMINI_HEAR, ALTHEON_GEMINI_HEAR_2, ALTHEON_GEMINI_SPARE, ALTHEON_GEMINI_HEAR };
    uint8_t hdr[44]; wav_header(hdr, (uint32_t)len, (uint32_t)rate);
    audio_t au = { hdr, pcm, sizeof hdr, len };
    char pre[1000], err[512]; int st = -1;
    for (int i = 0; i < 4; i++) {
        pause_before(i, st);
        snprintf(pre, sizeof pre, "{\"model\":\"%s\",%s\"messages\":[{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":"
            "\"Transcribe the speech in this recording word for word, in the language spoken%s%s. Do not answer it or translate it. "
            "The speaker may call an assistant: Altheon, Buddy, Bob, Faye, Maya, Cassie%s. Reply only with JSON: "
            "{\\\"language\\\":\\\"two-letter code\\\",\\\"text\\\":\\\"the words\\\"}. If nobody speaks, text is empty.\"},"
            "{\"type\":\"input_audio\",\"input_audio\":{\"format\":\"wav\",\"data\":\"", M[i], i < 3 ? "\"reasoning_effort\":\"low\"," : "", hint && *hint ? ", probably " : "", hint ? hint : "", s_extra);
        buf_t b = {0};
        st = post(BASE "/openai/chat/completions", pre, &au, "\"}}]}]}", collect, &b, err, sizeof err);
        bool ok = st == 200 && b.p && !altheon_gemini_parse_heard(b.p, text, tlen, lang, llen);
        free(b.p);
        if (ok) return ESP_OK;
        if (st != 200 && !try_other_model(st)) break;
    }
    if (st == 200) { if (G.problem) G.problem("I didn't catch that. Tap the ring and try again.", G.ctx); }
    else complain("hear", st, err);
    return ESP_FAIL;
}

// --- speaking ----------------------------------------------------------------------
typedef struct {
    buf_t line; altheon_pcm_sink_t sink; void *ctx;
    uint8_t odd; bool have_odd, started, failed; size_t played;
} tts_t;

static int b64v(int c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    return c == '+' || c == '-' ? 62 : c == '/' || c == '_' ? 63 : -1;
}
static void play_b64(tts_t *t, const char *s) {
    uint8_t *out = malloc(2052);                            // whole samples, 43 ms at a time
    if (!out) { t->failed = true; return; }
    size_t k = 0; uint32_t acc = 0; int bits = 0;
    if (t->have_odd) { out[k++] = t->odd; t->have_odd = false; }
    if (!t->started && !strncmp(s, "UklGR", 5) && strlen(s) > 60) {   // a WAV file: skip its 44-byte header
        s += 56; acc = (uint32_t)(b64v(s[0]) << 18 | b64v(s[1]) << 12 | b64v(s[2]) << 6 | b64v(s[3]));
        out[k++] = (uint8_t)acc; s += 4; acc = 0;           // bytes 42,43 are header, 44 is sound
    }
    t->started = true;
    for (; *s && *s != '='; s++) {
        int v = b64v((unsigned char)*s);
        if (v < 0) continue;
        acc = (acc << 6) | (uint32_t)v; bits += 6;
        if (bits >= 8) { bits -= 8; out[k++] = (uint8_t)(acc >> bits); }
        if (k == 2048) { t->sink(out, k, t->ctx); t->played += k; k = 0; }
    }
    if (k & 1) { t->odd = out[--k]; t->have_odd = true; }
    if (k) { t->sink(out, k, t->ctx); t->played += k; }
    free(out);
}
static void play_parts(tts_t *t, const cJSON *arr) {        // content/parts holding audio
    const cJSON *p;
    cJSON_ArrayForEach(p, arr) {
        const cJSON *in = cJSON_GetObjectItem(p, "inlineData");
        const char *ty = cJSON_GetStringValue(cJSON_GetObjectItem(p, "type"));
        const char *d = cJSON_GetStringValue(cJSON_GetObjectItem(in ? in : p, "data"));
        if (d && (in || (ty && !strcmp(ty, "audio")))) play_b64(t, d);
    }
}
static void tts_json(tts_t *t, const char *s) {
    cJSON *j = cJSON_Parse(s);
    const char *ev = cJSON_GetStringValue(cJSON_GetObjectItem(j, "event_type"));
    if (ev) {                                               // interactions, streamed
        const cJSON *d = cJSON_GetObjectItem(j, "delta");
        const char *ty = cJSON_GetStringValue(cJSON_GetObjectItem(d, "type")), *b = cJSON_GetStringValue(cJSON_GetObjectItem(d, "data"));
        if (!strcmp(ev, "step.delta") && ty && !strcmp(ty, "audio") && b) play_b64(t, b);
        else if (!strcmp(ev, "error")) { t->failed = true; ESP_LOGW(TAG, "speech: %.200s", s); }
    } else {
        const cJSON *st;                                     // interactions, in one piece
        cJSON_ArrayForEach(st, cJSON_GetObjectItem(j, "steps")) play_parts(t, cJSON_GetObjectItem(st, "content"));
        play_parts(t, cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetArrayItem(cJSON_GetObjectItem(j, "candidates"), 0), "content"), "parts"));
    }
    cJSON_Delete(j);
}
static void tts_line(tts_t *t) {
    char *s = t->line.p;
    if (s && t->line.n) {
        if (s[t->line.n - 1] == '\r') s[t->line.n - 1] = 0;
        if (!strncmp(s, "data:", 5)) { s += 5; while (*s == ' ') s++; }
        if (*s == '{') tts_json(t, s);
    }
    t->line.n = 0;
}
static bool tts_data(const char *d, size_t n, void *ctx) {
    tts_t *t = ctx;
    while (n) {
        const char *nl = memchr(d, '\n', n); size_t m = nl ? (size_t)(nl - d) : n;
        if (!buf_add(&t->line, d, m)) { t->failed = true; return false; }
        if (nl) { tts_line(t); m++; }
        d += m; n -= m;
    }
    return true;
}
static char *interaction_body(const char *model, const char *text, const char *voice, const char *style) {
    cJSON *r = cJSON_CreateObject();
    cJSON_AddStringToObject(r, "model", model);
    cJSON_AddBoolToObject(r, "stream", true); cJSON_AddBoolToObject(r, "store", false);
    cJSON *in = cJSON_CreateObject(), *tx = cJSON_CreateObject();
    cJSON_AddItemToArray(cJSON_AddArrayToObject(r, "input"), in);
    cJSON_AddStringToObject(in, "type", "user_input");
    cJSON_AddItemToArray(cJSON_AddArrayToObject(in, "content"), tx);
    cJSON_AddStringToObject(tx, "type", "text"); cJSON_AddStringToObject(tx, "text", text);
    if (style && *style) {
        cJSON *an = cJSON_CreateObject();
        cJSON_AddItemToArray(cJSON_AddArrayToObject(tx, "annotations"), an);
        cJSON_AddStringToObject(an, "type", "speech_metadata"); cJSON_AddStringToObject(an, "style", style);
    }
    cJSON_AddStringToObject(cJSON_AddObjectToObject(r, "response_format"), "type", "audio");
    cJSON *v = cJSON_CreateObject(); cJSON_AddStringToObject(v, "voice", voice);
    cJSON_AddItemToArray(cJSON_AddArrayToObject(cJSON_AddObjectToObject(r, "generation_config"), "speech_config"), v);
    char *s = cJSON_PrintUnformatted(r); cJSON_Delete(r);
    return s;
}
static char *generate_body(const char *text, const char *voice) {
    cJSON *r = cJSON_CreateObject(), *c = cJSON_CreateObject(), *p = cJSON_CreateObject();
    cJSON_AddItemToArray(cJSON_AddArrayToObject(r, "contents"), c);
    cJSON_AddStringToObject(c, "role", "user");
    cJSON_AddItemToArray(cJSON_AddArrayToObject(c, "parts"), p); cJSON_AddStringToObject(p, "text", text);
    cJSON *g = cJSON_AddObjectToObject(r, "generationConfig");
    cJSON_AddItemToArray(cJSON_AddArrayToObject(g, "responseModalities"), cJSON_CreateString("AUDIO"));
    cJSON_AddStringToObject(cJSON_AddObjectToObject(cJSON_AddObjectToObject(cJSON_AddObjectToObject(g, "speechConfig"), "voiceConfig"),
                                                    "prebuiltVoiceConfig"), "voiceName", voice);
    char *s = cJSON_PrintUnformatted(r); cJSON_Delete(r);
    return s;
}
esp_err_t altheon_gemini_speak(const char *text, const char *voice, const char *style, altheon_pcm_sink_t sink, void *ctx) {
    if (!text || !*text || !sink) return ESP_ERR_INVALID_ARG;
    if (!have_key(true)) return ESP_ERR_INVALID_STATE;
    const char *v = altheon_gemini_voice_find(voice);
    if (!v) v = "Charon";
    static const char *const M[] = { ALTHEON_GEMINI_SPEAK, ALTHEON_GEMINI_SPEAK_2 };
    char err[512], url[160]; int st = -1;
    for (int i = 0; i < 4; i++) {                            // both models the new way, then the older way
        pause_before(i, st);
        bool old = i >= 2; const char *m = M[i & 1];
        if (old) snprintf(url, sizeof url, BASE "/models/%s:streamGenerateContent?alt=sse", m);
        char *body = old ? generate_body(text, v) : interaction_body(m, text, v, style);
        if (!body) return ESP_ERR_NO_MEM;
        tts_t t = { .sink = sink, .ctx = ctx };
        st = post(old ? url : BASE "/interactions", body, NULL, NULL, tts_data, &t, err, sizeof err);
        cJSON_free(body);
        if (st == 200) tts_line(&t);                         // last line without a newline
        free(t.line.p);
        if (t.played) return ESP_OK;                         // even if cut short: never say it twice
        if (st <= 0 || st == 401 || st == 403 || strstr(err, "API key")) break;
    }
    if (st == 200) { if (G.problem) G.problem("Gemini sent no voice. Please try again.", G.ctx); }
    else complain("speak", st, err);
    return ESP_FAIL;
}
