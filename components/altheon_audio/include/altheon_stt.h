// altheon_stt.h — speech-to-text request/response helpers (transport-free).
//
// OpenAI retires whisper-1 on 2027-02-26; the replacement is gpt-transcribe on
// the same /v1/audio/transcriptions endpoint, but:
//   * the language hint is a repeated "languages[]" field (not "language"),
//   * the reply is {"text":..., "languages":[{"code":"fr"}]} (ISO codes),
//     while whisper-1 with verbose_json replies "language":"french".
// These helpers speak both, so Altheon's automatic reply language keeps working.
#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

#define ALTHEON_STT_DEFAULT_MODEL  "gpt-transcribe"
#define ALTHEON_STT_LEGACY_MODEL   "whisper-1"

int altheon_stt_is_legacy(const char *model);          // whisper-* models

// Multipart fields before the file part (model, format/language hint, file
// part header). lang = ISO hint ("it") or NULL/"" for auto. Returns length or -1.
int altheon_stt_form_head(char *out, size_t n, const char *boundary,
                         const char *model, const char *lang);

// Parse a transcription reply. text gets the transcript; lang gets the
// detected language as a lowercase ISO code or Whisper name ("fr", "french"),
// or "" when unknown. Returns 0 when a transcript was found.
int altheon_stt_parse(const char *json, size_t len, char *text, size_t tlen,
                     char *lang, size_t llen);

#ifdef __cplusplus
}
#endif
