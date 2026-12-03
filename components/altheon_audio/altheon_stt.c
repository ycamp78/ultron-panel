// altheon_stt.c — speech-to-text request/response helpers (see altheon_stt.h).
#include "altheon_stt.h"
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include "cJSON.h"

int altheon_stt_is_legacy(const char *m) { return m && !strncmp(m, "whisper", 7); }

int altheon_stt_form_head(char *out, size_t n, const char *b, const char *model, const char *lang) {
    if (!out || !b) return -1;
    if (!model || !*model) model = ALTHEON_STT_DEFAULT_MODEL;
    const int legacy = altheon_stt_is_legacy(model);
    char opt[256] = "";
    if (legacy) {
        // whisper-1: verbose_json is the only format that reports the language
        int k = snprintf(opt, sizeof opt,
            "--%s\r\nContent-Disposition: form-data; name=\"response_format\"\r\n\r\nverbose_json\r\n", b);
        if (lang && *lang)
            snprintf(opt + k, sizeof opt - k,
                "--%s\r\nContent-Disposition: form-data; name=\"language\"\r\n\r\n%s\r\n", b, lang);
    } else if (lang && *lang) {
        // gpt-transcribe: repeated array field; never send "language" too
        snprintf(opt, sizeof opt,
            "--%s\r\nContent-Disposition: form-data; name=\"languages[]\"\r\n\r\n%s\r\n", b, lang);
    }
    int w = snprintf(out, n,
        "--%s\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\n%s\r\n"
        "%s"
        "--%s\r\nContent-Disposition: form-data; name=\"file\"; filename=\"a.wav\"\r\n"
        "Content-Type: audio/wav\r\n\r\n", b, model, opt, b);
    return (w > 0 && (size_t)w < n) ? w : -1;
}

static void put_lang(char *lang, size_t llen, const char *v) {
    if (!lang || !llen) return;
    size_t i = 0;
    for (; v && v[i] && v[i] != '-' && v[i] != '_' && i + 1 < llen; i++)   // "zh-CN" -> "zh"
        lang[i] = (char)tolower((unsigned char)v[i]);
    lang[i] = '\0';
}

int altheon_stt_parse(const char *json, size_t len, char *text, size_t tlen, char *lang, size_t llen) {
    if (lang && llen) lang[0] = '\0';
    if (text && tlen) text[0] = '\0';
    cJSON *j = json ? cJSON_ParseWithLength(json, len) : NULL;
    if (!j) return -1;
    int rc = -1;
    const cJSON *t = cJSON_GetObjectItem(j, "text");
    if (cJSON_IsString(t) && text && tlen) {
        snprintf(text, tlen, "%s", t->valuestring);
        rc = 0;
    }
    const cJSON *l = cJSON_GetObjectItem(j, "language");          // whisper-1 verbose_json
    if (cJSON_IsString(l)) put_lang(lang, llen, l->valuestring);
    const cJSON *ls = cJSON_GetObjectItem(j, "languages");        // gpt-transcribe
    if (cJSON_IsArray(ls) && ls->child) {
        const cJSON *first = ls->child;
        const cJSON *code = cJSON_IsObject(first) ? cJSON_GetObjectItem(first, "code") : first;
        if (cJSON_IsString(code)) put_lang(lang, llen, code->valuestring);
    }
    cJSON_Delete(j);
    return rc;
}
