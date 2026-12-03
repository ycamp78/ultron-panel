// ultron_el.h — ElevenLabs text-to-speech for Ultron's custom voice: an ElevenLabs
// voice ID the owner has the right to use (e.g. a clone of their own voice).
// One voice, the multilingual model, fixed settings: same voice in all 12 languages.
#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
#define ULTRON_EL_MODEL  "eleven_multilingual_v2"
// Tuned to the owner's recorded performance: expressive (lower stability,
// more style), deliberate pace, close to the source voice.
#define ULTRON_EL_STABILITY   0.4
#define ULTRON_EL_SIMILARITY  0.85
#define ULTRON_EL_STYLE       0.45
#define ULTRON_EL_SPEED       0.92

int   ultron_el_voice_id_valid(const char *id);                 // letters/digits, 10..40 chars
int   ultron_el_url(char *out, size_t n, const char *voice_id); // streaming, raw PCM 24 kHz
char *ultron_el_body(const char *text);                         // JSON; caller frees
#ifdef __cplusplus
}
#endif
