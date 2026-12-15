// altheon_gemini.h — Google Gemini: hearing, thinking and speaking for Altheon.
//
// One API key (aistudio.google.com) does everything:
//   chat + tools   /v1beta/openai/chat/completions (Gemini's chat-completions format)
//   hearing        the same endpoint, with the recording as input_audio (WAV)
//   speaking       /v1beta/interactions, streamed; generateContent as backup
// Every call tries other models, with short pauses, when the first is busy, over
// its limit or retired. Change the names here when Google replaces a model.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "cJSON.h"
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif

// The light models come first: they answer soonest.
#define ALTHEON_GEMINI_CHAT       "gemini-3.5-flash-lite"
#define ALTHEON_GEMINI_CHAT_2     "gemini-3.8-flash"
#define ALTHEON_GEMINI_HEAR       "gemini-3.5-flash-lite"
#define ALTHEON_GEMINI_HEAR_2     "gemini-3.8-flash"
#define ALTHEON_GEMINI_SPARE      "gemini-3.6-flash"          // third choice for both
#define ALTHEON_GEMINI_SPEAK      "gemini-3.8-flash-lite-tts"
#define ALTHEON_GEMINI_SPEAK_2    "gemini-3.8-flash-tts"

// key must outlive the program. on_problem gets one short sentence for the screen.
void  altheon_gemini_init(const char *key, void (*on_problem)(const char *msg, void *ctx), void *ctx);
void  altheon_gemini_extra_name(const char *name);   // one more agent name to listen for
// Open the connection ahead of time (while the user is still speaking).
void  altheon_gemini_warm(void);
// root: {"messages":[...],"tools":[...]}; the model is filled in. Returns the
// malloc'd reply JSON, or NULL. loud: tell the user when it fails.
char *altheon_gemini_chat(cJSON *root, bool loud);
// 16-bit mono PCM -> text ("" if nobody spoke) and language code ("it").
esp_err_t altheon_gemini_hear(const uint8_t *pcm, size_t len, int rate, const char *lang_hint,
                              char *text, size_t tlen, char *lang, size_t llen);
// Text -> 24 kHz 16-bit mono PCM, delivered in pieces as it arrives.
typedef void (*altheon_pcm_sink_t)(uint8_t *pcm, size_t len, void *ctx);
esp_err_t altheon_gemini_speak(const char *text, const char *voice, const char *style, altheon_pcm_sink_t sink, void *ctx);

// Built-in voices (Charon, Kore...). find: any capitalisation -> exact name, or NULL.
extern const char *const ALTHEON_GEMINI_VOICES[];
const char *altheon_gemini_voice_find(const char *name);

// --- pure helpers (unit-tested on PC) ---
const char *altheon_gemini_problem(int status, const char *body);
int  altheon_gemini_parse_heard(const char *reply, char *text, size_t tlen, char *lang, size_t llen);
#ifdef __cplusplus
}
#endif
