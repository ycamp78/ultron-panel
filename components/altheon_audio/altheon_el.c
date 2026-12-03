// altheon_el.c — ElevenLabs request helpers (see altheon_el.h).
#include "altheon_el.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "cJSON.h"

int altheon_el_voice_id_valid(const char *id) {
    if (!id) return 0;
    size_t n = strlen(id);
    if (n < 10 || n > 40) return 0;
    for (size_t i = 0; i < n; i++) if (!isalnum((unsigned char)id[i])) return 0;
    return 1;
}

int altheon_el_url(char *out, size_t n, const char *id) {
    if (!out || !altheon_el_voice_id_valid(id)) return -1;
    int w = snprintf(out, n, "https://api.elevenlabs.io/v1/text-to-speech/%s/stream?output_format=pcm_24000", id);
    return (w > 0 && (size_t)w < n) ? 0 : -1;
}

char *altheon_el_body(const char *text) { return altheon_el_body_ex(text, 1); }

char *altheon_el_body_ex(const char *text, int tuned) {
    cJSON *r = cJSON_CreateObject();
    cJSON_AddStringToObject(r, "text", text ? text : "");
    cJSON_AddStringToObject(r, "model_id", ALTHEON_EL_MODEL);
    cJSON *vs = cJSON_AddObjectToObject(r, "voice_settings");
    cJSON_AddNumberToObject(vs, "stability", tuned ? ALTHEON_EL_STABILITY : ALTHEON_EL_N_STABILITY);
    cJSON_AddNumberToObject(vs, "similarity_boost", tuned ? ALTHEON_EL_SIMILARITY : ALTHEON_EL_N_SIMILARITY);
    cJSON_AddNumberToObject(vs, "style", tuned ? ALTHEON_EL_STYLE : ALTHEON_EL_N_STYLE);
    cJSON_AddBoolToObject(vs, "use_speaker_boost", 1);
    cJSON_AddNumberToObject(vs, "speed", tuned ? ALTHEON_EL_SPEED : ALTHEON_EL_N_SPEED);
    char *j = cJSON_PrintUnformatted(r);
    cJSON_Delete(r);
    return j;
}
