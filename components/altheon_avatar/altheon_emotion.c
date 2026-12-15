// altheon_emotion.c — the feeling behind a reply (see altheon_emotion.h).
#include "altheon_emotion.h"
#include <ctype.h>
#include <string.h>
#include <strings.h>

// ── Emotions ─────────────────────────────────────────────────────────────────
static const char *EMO_SKIN[ALTHEON_EMO_MAX] = { NULL, "live_laugh", "live_sad", "live_worry", "live_smirk", "live_flirt" };
const char *altheon_emotion_skin(altheon_emotion_t e) {
    return ((int)e > 0 && e < ALTHEON_EMO_MAX) ? EMO_SKIN[e] : NULL;
}
static bool has_ci(const char *h, const char *n) {
    size_t L = strlen(n);
    for (; *h; h++) {
        size_t i = 0;
        while (i < L && h[i] && tolower((unsigned char)h[i]) == tolower((unsigned char)n[i])) i++;
        if (i == L) return true;
    }
    return false;
}
altheon_emotion_t altheon_emotion_take(const char *text, const char **rest) {
    static const struct { const char *tag; altheon_emotion_t e; } TAGS[] = {
        {"[laugh]", ALTHEON_EMO_LAUGH}, {"[laughing]", ALTHEON_EMO_LAUGH}, {"[sad]", ALTHEON_EMO_SAD},
        {"[concerned]", ALTHEON_EMO_WORRY}, {"[worried]", ALTHEON_EMO_WORRY},
        {"[sarcastic]", ALTHEON_EMO_SMIRK}, {"[sarcasm]", ALTHEON_EMO_SMIRK}, {"[flirty]", ALTHEON_EMO_FLIRT}, {"[flirt]", ALTHEON_EMO_FLIRT}, {"[neutral]", ALTHEON_EMO_NONE} };
    if (rest) *rest = text;
    if (!text) return ALTHEON_EMO_NONE;
    const char *p = text;
    while (*p == ' ' || *p == '\n') p++;
    for (size_t i = 0; i < sizeof TAGS / sizeof TAGS[0]; i++) {
        size_t L = strlen(TAGS[i].tag);
        if (!strncasecmp(p, TAGS[i].tag, L)) {
            p += L; while (*p == ' ' || *p == '\n') p++;
            if (rest) *rest = p;
            return TAGS[i].e;
        }
    }
    // no tag: only unmistakable signs
    if (strstr(text, "\xF0\x9F\x98\x82") || strstr(text, "\xF0\x9F\xA4\xA3") ||   // 😂 🤣
        has_ci(text, "haha") || has_ci(text, "ahah") || has_ci(text, "jaja") || has_ci(text, "hihi")) return ALTHEON_EMO_LAUGH;
    if (strstr(text, "\xF0\x9F\x98\xA2") || strstr(text, "\xF0\x9F\x98\xAD")) return ALTHEON_EMO_SAD;     // 😢 😭
    return ALTHEON_EMO_NONE;
}
