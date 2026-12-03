// altheon_voices.c — ElevenLabs voice catalog (see altheon_voices.h).
#include "altheon_voices.h"
#include "altheon_el.h"
#include <string.h>
#include <strings.h>

#define G_(label)
#define V_(lang, g, name, id) { lang, g, name, id },
static const altheon_voice_t VOICES[] = { ALTHEON_VOICE_LIST(G_, V_) };
#undef G_
#undef V_
#define NV (sizeof VOICES / sizeof VOICES[0])

const altheon_voice_t *altheon_voices_all(size_t *count) { if (count) *count = NV; return VOICES; }

const char *altheon_voices_pick(const char *lang, char gender, int slot) {
    if (!lang || slot < 0) return NULL;
    int n = 0;
    for (size_t i = 0; i < NV; i++) if (!strcmp(VOICES[i].lang, lang) && VOICES[i].gender == gender) n++;
    if (!n) return NULL;
    int want = slot % n;
    for (size_t i = 0; i < NV; i++)
        if (!strcmp(VOICES[i].lang, lang) && VOICES[i].gender == gender && want-- == 0) return VOICES[i].id;
    return NULL;
}

const char *altheon_voices_find(const char *s) {
    if (!s || !*s) return NULL;
    for (size_t i = 0; i < NV; i++) {
        if (!strcmp(VOICES[i].id, s)) return VOICES[i].id;
        const char *nm = VOICES[i].name; size_t L = strcspn(nm, " (");   // "George (British)" ~ "george"
        if (!strcasecmp(nm, s) || (strlen(s) == L && !strncasecmp(nm, s, L))) return VOICES[i].id;
    }
    return altheon_el_voice_id_valid(s) ? s : NULL;
}
