// altheon_el.h — ElevenLabs text-to-speech for Altheon's custom voice: an ElevenLabs
// voice ID the owner has the right to use (e.g. a clone of their own voice).
// One voice, the multilingual model, fixed settings: same voice in all 12 languages.
#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
#define ALTHEON_EL_MODEL  "eleven_multilingual_v2"
// Tuned to the owner's recorded performance: expressive (lower stability,
// more style), deliberate pace, close to the source voice.
#define ALTHEON_EL_STABILITY   0.4
#define ALTHEON_EL_SIMILARITY  0.85
#define ALTHEON_EL_STYLE       0.45
#define ALTHEON_EL_SPEED       0.92

int   altheon_el_voice_id_valid(const char *id);                 // letters/digits, 10..40 chars
int   altheon_el_url(char *out, size_t n, const char *voice_id); // streaming, raw PCM 24 kHz
char *altheon_el_body(const char *text);                         // JSON; caller frees
// Other voices: natural settings (steady, close to the voice, little styling).
#define ALTHEON_EL_N_STABILITY  0.5
#define ALTHEON_EL_N_SIMILARITY 0.75
#define ALTHEON_EL_N_STYLE      0.15
#define ALTHEON_EL_N_SPEED      1.0
char *altheon_el_body_ex(const char *text, int tuned);           // tuned=1: Altheon's settings
#ifdef __cplusplus
}
#endif
