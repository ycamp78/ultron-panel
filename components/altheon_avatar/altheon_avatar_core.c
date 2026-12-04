#include <strings.h>
// altheon_avatar_core.c — pack lookup, skin names, frame/blink logic (no LVGL).
#define ALTHEON_AVATAR_NO_LVGL
#include "altheon_avatar.h"
#include <string.h>
#include <ctype.h>

const altheon_skin_info_t ALTHEON_SKINS[] = {
    { "sentinel",  "Sentinel",  "altheon" },
    { "companion", "Companion", "buddy"  },
    { "portrait",  "Portrait",  "bob"    },
    { "lumen",     "Lumen",     "faye"   },
    { "vector",    "Vector",    "maya"   },
    { "oracle",    "Oracle",    "cassie" },
    { "live",      "Living video", NULL },   // real video, one per character (default)
    { "real",      "Real face", NULL },   // photographic face, one per character (default)
    { "orb",       "Orb",       NULL },
    { "wireframe", "Wireframe", NULL },
    { "holo",      "Holo grid", NULL },
    { NULL, NULL, NULL },
};

const char *altheon_avatar_default_skin(const char *who) {
    for (int i = 0; ALTHEON_SKINS[i].key; i++)
        if (who && ALTHEON_SKINS[i].owner && !strcmp(who, ALTHEON_SKINS[i].owner)) return ALTHEON_SKINS[i].key;
    return "orb";
}

// Case-insensitive match on key, display name, or the owner's name ("Bob's face").
const char *altheon_avatar_skin_lookup(const char *w) {
    if (!w || !*w) return NULL;
    char low[48]; size_t n = 0;
    for (; w[n] && n < sizeof low - 1; n++) low[n] = (char)tolower((unsigned char)w[n]);
    low[n] = '\0';
    for (int i = 0; ALTHEON_SKINS[i].key; i++) {
        char nm[24]; size_t k = 0;
        for (; ALTHEON_SKINS[i].name[k] && k < sizeof nm - 1; k++) nm[k] = (char)tolower((unsigned char)ALTHEON_SKINS[i].name[k]);
        nm[k] = '\0';
        if (strstr(low, ALTHEON_SKINS[i].key) || strstr(low, nm)) return ALTHEON_SKINS[i].key;
    }
    if (strstr(low, "holo") || strstr(low, "grid")) return "holo";
    if (strstr(low, "wire")) return "wireframe";
    for (int i = 0; ALTHEON_SKINS[i].key; i++)                    // "Cassie's look"
        if (ALTHEON_SKINS[i].owner && strstr(low, ALTHEON_SKINS[i].owner)) return ALTHEON_SKINS[i].key;
    return NULL;
}

static uint32_t rd32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

int altheon_avatar_pack_find(const uint8_t *pk, size_t L, const char *skin, const char *who,
                            int frame, const uint8_t **jpg, size_t *len) {
    if (!pk || L < 8 || memcmp(pk, "UAV1", 4) || !skin) return -1;
    unsigned cnt = pk[4] | (pk[5] << 8);
    if (8 + (size_t)cnt * 32 > L) return -1;
    for (unsigned i = 0; i < cnt; i++) {
        const uint8_t *e = pk + 8 + i * 32;
        char s[13] = {0}, w[9] = {0};
        memcpy(s, e, 12); memcpy(w, e + 12, 8);
        if (strcmp(s, skin) || e[20] != frame) continue;
        if (strcmp(w, "*") && (!who || strcmp(w, who))) continue;
        uint32_t off = rd32(e + 24), ln = rd32(e + 28);
        if (off > L || ln > L - off || ln < 4) return -1;            // corrupt pack: refuse
        if (jpg) *jpg = pk + off;
        if (len) *len = ln;
        return 0;
    }
    return -1;
}

int altheon_avatar_pick_frame(float lv, bool blinking) {
    if (lv >= 0.60f) return 4;
    if (lv >= 0.35f) return 3;
    if (lv >= 0.12f) return 2;
    return blinking ? 1 : 0;           // mid-sentence the mouth wins over a blink
}

bool altheon_avatar_blink(uint32_t now, uint32_t *next, uint32_t *end, uint32_t rnd) {
    if (*next == 0) *next = now + 2500 + rnd % 4000;
    if (now >= *next) { *end = now + 140; *next = now + 2500 + rnd % 4000; }
    return now < *end;
}

int altheon_avatar_clip_len(const uint8_t *pk, size_t L, const char *clip, const char *who) {
    int n = 0;
    while (n < 250 && !altheon_avatar_pack_find(pk, L, clip, who, n, NULL, NULL)) n++;
    return n;
}

void altheon_avatar_live_step(bool talking, int idle_len, int talk_len, bool *clip_talk, int *frame) {
    bool want = talking && talk_len > 0;
    if (!want && !idle_len) { *clip_talk = true; *frame = 0; return; }   // no listening clip: hold still
    if (want != *clip_talk) {                    // switch clip: start it from the top
        *clip_talk = want; *frame = 0; return;
    }
    int len = want ? talk_len : idle_len;
    *frame = len ? (*frame + 1) % len : 0;
}

void altheon_avatar_ring_alpha(uint8_t *a, int size, int r_in, int r_out) {
    float c = (size - 1) / 2.0f;
    for (int y = 0; y < size; y++) for (int x = 0; x < size; x++) {
        float dx = x - c, dy = y - c, d2 = dx * dx + dy * dy, v;
        if (d2 <= (float)r_in * r_in) v = 255;
        else if (d2 >= (float)r_out * r_out) v = 0;
        else { float d = 0; for (float lo = r_in, hi = r_out, t = 0; t < 12; t++) { float m = (lo + hi) / 2; if (m * m < d2) lo = m; else hi = m; d = m; }
               float t = (d - r_in) / (float)(r_out - r_in); v = 255 * (1 - t * t * (3 - 2 * t)); }   // smoothstep
        a[y * size + x] = (uint8_t)(v + .5f);
    }
}

static inline uint16_t sw(uint16_t v, int swap) { return swap ? (uint16_t)((v >> 8) | (v << 8)) : v; }

void altheon_avatar_feather565(uint16_t *fg, const uint16_t *bg, const uint8_t *a, int n, int swap) {
    for (int i = 0; i < n; i++) {
        unsigned k = a[i];
        if (k == 255) continue;
        uint16_t f = sw(fg[i], swap), b = sw(bg[i], swap);
        if (k == 0) { fg[i] = bg[i]; continue; }
        unsigned r = (((f >> 11) & 31) * k + ((b >> 11) & 31) * (255 - k)) / 255;
        unsigned g = (((f >> 5) & 63) * k + ((b >> 5) & 63) * (255 - k)) / 255;
        unsigned bl = ((f & 31) * k + (b & 31) * (255 - k)) / 255;
        fg[i] = sw((uint16_t)((r << 11) | (g << 5) | bl), swap);
    }
}

void altheon_avatar_dim565(uint16_t *px, int n, int k, int swap) {
    for (int i = 0; i < n; i++) {
        uint16_t v = sw(px[i], swap);
        unsigned r = ((v >> 11) & 31) * k >> 8, g = ((v >> 5) & 63) * k >> 8, b = (v & 31) * k >> 8;
        px[i] = sw((uint16_t)((r << 11) | (g << 5) | b), swap);
    }
}

int altheon_avatar_lip_pick(const uint8_t *open, int n, int cur, float level) {
    if (!open || n <= 0) return 0;
    if (cur < 0 || cur >= n) cur = 0;
    float t = level * 1.6f; if (t > 1) t = 1; if (t < 0) t = 0;      // speech rarely reaches full scale
    int target = (int)(t * 255 + .5f), best = (cur + 1) % n; int bs = 1 << 30;
    for (int d = -2; d <= 5; d++) {
        if (!d) continue;
        int i = ((cur + d) % n + n) % n;
        int diff = open[i] > target ? open[i] - target : target - open[i];
        int sc = diff * 4 + (d < 0 ? 120 : 0) + (d > 1 ? (d - 1) * 8 : 0);   // prefer moving forward, one step
        if (sc < bs) { bs = sc; best = i; }
    }
    return best;
}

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
