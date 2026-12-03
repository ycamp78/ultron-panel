// altheon_rt.c — Realtime API messages + event parsing (no transport here).
#include "altheon_rt.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "cJSON.h"

const char *const ALTHEON_RT_VOICES[] = { "alloy","ash","ballad","coral","echo","sage",
                                         "shimmer","verse","marin","cedar", NULL };

int altheon_rt_voice_valid(const char *v) {
    if (!v || !*v) return 0;
    for (int i = 0; ALTHEON_RT_VOICES[i]; i++) if (!strcmp(v, ALTHEON_RT_VOICES[i])) return 1;
    return 0;
}

const char *altheon_rt_voice_migrate(const char *v) {
    if (altheon_rt_voice_valid(v)) return v;
    if (v && !strcmp(v, "onyx"))  return "cedar";   // deep male
    if (v && !strcmp(v, "fable")) return "ballad";  // British-leaning male
    if (v && !strcmp(v, "nova"))  return "marin";   // bright female
    return "marin";
}

int altheon_rt_url(const char *base, const char *model, char *out, size_t n) {
    if (!base || !*base || !out || n < 16) return -1;
    const char *rest = base, *scheme = "wss://";
    if (!strncmp(base, "https://", 8)) rest = base + 8;
    else if (!strncmp(base, "http://", 7)) { rest = base + 7; scheme = "ws://"; }
    else if (!strncmp(base, "wss://", 6) || !strncmp(base, "ws://", 5)) { scheme = ""; rest = base; }
    size_t L = strlen(rest);
    while (L && rest[L-1] == '/') L--;                         // trim trailing '/'
    int w = snprintf(out, n, "%s%.*s/realtime?model=%s", scheme, (int)L, rest,
                     (model && *model) ? model : ALTHEON_RT_DEFAULT_MODEL);
    return (w > 0 && (size_t)w < n) ? 0 : -1;
}

// The model is used purely as a voice actor: read the text, never answer it.
static const char *READER =
    "You are the voice of a home assistant. Read the user's message aloud exactly as written, "
    "word for word, in the language it is written in, with natural native pronunciation for that "
    "language, while keeping exactly the same voice, timbre, pitch, pace and personality in every "
    "language. Never answer it, add to it, translate it or comment on it. Sound like a real "
    "person talking, never robotic: natural breathing, pauses and intonation. Voice and delivery: ";

char *altheon_rt_session_update(const char *voice, const char *style) {
    char ins[1280];
    snprintf(ins, sizeof ins, "%s%s", READER, (style && *style) ? style : "warm, clear and natural.");
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "type", "session.update");
    cJSON *s = cJSON_AddObjectToObject(root, "session");
    cJSON_AddStringToObject(s, "type", "realtime");
    cJSON *mods = cJSON_AddArrayToObject(s, "output_modalities");
    cJSON_AddItemToArray(mods, cJSON_CreateString("audio"));
    cJSON *audio = cJSON_AddObjectToObject(s, "audio");
    cJSON *out = cJSON_AddObjectToObject(audio, "output");
    cJSON *fmt = cJSON_AddObjectToObject(out, "format");
    cJSON_AddStringToObject(fmt, "type", "audio/pcm");
    cJSON_AddNumberToObject(fmt, "rate", 24000);              // = ALTHEON_BSP_AUDIO_SR
    cJSON_AddStringToObject(out, "voice", altheon_rt_voice_migrate(voice));
    cJSON_AddStringToObject(s, "instructions", ins);
    char *j = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return j;
}

char *altheon_rt_item(const char *text) {
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "type", "conversation.item.create");
    cJSON *item = cJSON_AddObjectToObject(root, "item");
    cJSON_AddStringToObject(item, "type", "message");
    cJSON_AddStringToObject(item, "role", "user");
    cJSON *content = cJSON_AddArrayToObject(item, "content");
    cJSON *part = cJSON_CreateObject();
    cJSON_AddStringToObject(part, "type", "input_text");
    cJSON_AddStringToObject(part, "text", text ? text : "");
    cJSON_AddItemToArray(content, part);
    char *j = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return j;
}

char *altheon_rt_response_create(void) {
    const char *j = "{\"type\":\"response.create\",\"response\":{\"output_modalities\":[\"audio\"]}}";
    char *c = malloc(strlen(j) + 1);
    if (c) strcpy(c, j);
    return c;
}

static int b64v(int c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}

int altheon_rt_b64_decode(const char *in, size_t n, uint8_t *out, size_t cap) {
    uint32_t acc = 0; int bits = 0; size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        int c = (unsigned char)in[i];
        if (c == '=') break;
        if (c == '\n' || c == '\r' || c == ' ') continue;
        int v = b64v(c);
        if (v < 0) return -1;
        acc = (acc << 6) | (uint32_t)v; bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (o >= cap) return -1;
            out[o++] = (uint8_t)(acc >> bits);
        }
    }
    return (int)o;
}

static void seterr(char *err, size_t n, const char *m) { if (err && n) snprintf(err, n, "%s", m ? m : "error"); }

altheon_rt_ev_t altheon_rt_handle_event(const char *json, size_t len, altheon_rt_pcm_sink_t sink,
                                      void *ctx, char *err, size_t errlen) {
    cJSON *root = cJSON_ParseWithLength(json, len);
    if (!root) return RT_EV_IGNORED;
    altheon_rt_ev_t ev = RT_EV_IGNORED;
    const cJSON *t = cJSON_GetObjectItem(root, "type");
    const char *type = cJSON_IsString(t) ? t->valuestring : "";

    if (!strcmp(type, "response.output_audio.delta") || !strcmp(type, "response.audio.delta")) {
        const cJSON *d = cJSON_GetObjectItem(root, "delta");
        if (cJSON_IsString(d)) {
            size_t bl = strlen(d->valuestring);
            uint8_t *pcm = malloc(bl * 3 / 4 + 4);
            int n = pcm ? altheon_rt_b64_decode(d->valuestring, bl, pcm, bl * 3 / 4 + 4) : -1;
            if (n > 0 && sink) sink(pcm, (size_t)(n & ~1), ctx);   // whole 16-bit samples
            free(pcm);
            ev = RT_EV_AUDIO;
        }
    } else if (!strcmp(type, "response.done")) {
        const cJSON *r = cJSON_GetObjectItem(root, "response");
        const cJSON *st = r ? cJSON_GetObjectItem(r, "status") : NULL;
        if (cJSON_IsString(st) && (!strcmp(st->valuestring, "failed") || !strcmp(st->valuestring, "cancelled"))) {
            seterr(err, errlen, st->valuestring); ev = RT_EV_ERROR;
        } else ev = RT_EV_DONE;
    } else if (!strcmp(type, "error")) {
        const cJSON *e = cJSON_GetObjectItem(root, "error");
        const cJSON *m = e ? cJSON_GetObjectItem(e, "message") : NULL;
        seterr(err, errlen, cJSON_IsString(m) ? m->valuestring : "realtime error");
        ev = RT_EV_ERROR;
    }
    cJSON_Delete(root);
    return ev;
}
