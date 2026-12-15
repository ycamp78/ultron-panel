// altheon_emotion.h — the feeling behind a reply. The panel takes the tag out of
// the spoken words; screens showing a character (projector, TV) act it out.
#pragma once
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef enum { ALTHEON_EMO_NONE = 0, ALTHEON_EMO_LAUGH, ALTHEON_EMO_SAD, ALTHEON_EMO_WORRY,
               ALTHEON_EMO_SMIRK, ALTHEON_EMO_FLIRT, ALTHEON_EMO_MAX } altheon_emotion_t;
const char *altheon_emotion_skin(altheon_emotion_t e);           // "live_laugh"... or NULL
// Reads an emotion from a reply: a leading tag the AI adds ([laugh], [sad],
// [concerned], [sarcastic]), else clear signs in the text (haha, 😂, 😢).
// *rest points past the tag (the words to speak).
altheon_emotion_t altheon_emotion_take(const char *text, const char **rest);

#ifdef __cplusplus
}
#endif
