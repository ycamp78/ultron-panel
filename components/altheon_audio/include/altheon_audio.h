// altheon_audio.h — microphone capture, STT, and TTS for Altheon.
//
// Pipeline:
//   wake word (altheon_persona) -> start capture -> energy VAD endpoints the
//   utterance -> POST audio to a cloud STT -> text -> altheon_agent -> reply
//   text -> POST to a cloud TTS -> PCM -> I2S speaker.
//
// The audio CODEC on the 4" 86-box (commonly an ES8311) must be initialized by
// your BSP (clocks, I2C control, power). This component drives the I2S data
// path and the cloud STT/TTS; wire the codec bring-up separately.

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    // Audio hardware comes from altheon_bsp (Waveshare BSP: ES8311 + ES7210 on
    // one I2S bus). sample_rate is fixed to ALTHEON_BSP_AUDIO_SR (24 kHz).
    int sample_rate;          // leave 0

    // STT provider (OpenAI-compatible multipart /audio/transcriptions, or yours).
    const char *stt_url;
    const char *stt_key;
    const char *stt_model;    // default "gpt-transcribe" (whisper-1 retires 2027-02-26)
    const char *stt_fallback_model; // tried if stt_model fails, e.g. "whisper-1"; NULL = none

    // TTS, preferred: OpenAI Realtime (gpt-realtime-2.1-mini) over WebSocket,
    // e.g. "wss://api.openai.com/v1/realtime?model=gpt-realtime-2.1-mini".
    // Natural, human voices + per-character speaking style. Set NULL/"" to use
    // the HTTP Speech endpoint below instead (any OpenAI-compatible server;
    // OpenAI's own tts-1/gpt-4o-mini-tts shut down on 2027-01-06).
    const char *tts_rt_url;

    // TTS fallback: HTTP Speech endpoint. Must return raw PCM16 mono at 24 kHz.
    const char *tts_url;
    const char *tts_key;
    const char *tts_model;    // e.g. "tts-1"
    const char *tts_voice;    // provider voice id (set per persona)

    // VAD / endpointing.
    int   vad_silence_ms;     // stop after this much trailing silence (e.g. 800)
    int   vad_max_ms;         // hard cap on utterance length (e.g. 10000)
    float vad_threshold;      // RMS threshold 0..1 (e.g. 0.02)

    // Final transcript -> your handler (dispatch to altheon_agent on a worker).
    void (*on_transcript)(const char *text, void *ctx);
    // Language detected for that utterance ("it" from gpt-transcribe,
    // "italian" from whisper-1),
    // fired just BEFORE on_transcript. Used for automatic reply-language.
    void (*on_language)(const char *whisper_lang, void *ctx);
    void *ctx;
} altheon_audio_config_t;

esp_err_t altheon_audio_init(const altheon_audio_config_t *cfg);

// Begin capturing one utterance (call from the wake-word handler). Non-blocking;
// when the utterance ends it is transcribed and on_transcript() fires.
esp_err_t altheon_audio_listen(void);

// Speak text through TTS + the I2S speaker. Blocking; call off the audio task.
// Wire this to the persona/agent/emergency `speak` hooks.
esp_err_t altheon_audio_speak(const char *text);

// Set the TTS voice at runtime (persona switch).
void altheon_audio_set_voice(const char *tts_voice);
// Voice + speaking style ("refined British butler, warm, dry wit...") together.
// The style steers delivery only; it never changes what is said.
void altheon_audio_set_voice_style(const char *tts_voice, const char *style);
// Loudness of what the speaker is playing (0..1), e.g. to move an avatar's mouth.
// Voice effect for the current character (Altheon's "chamber"); off by default.
void altheon_audio_set_fx(bool on);
// Speak with Altheon's custom ElevenLabs voice (NULL/"" = off). Falls back
// to the OpenAI voice if ElevenLabs can't be reached.
void altheon_audio_set_designed_voice(const char *api_key, const char *voice_id);
// Any ElevenLabs voice for the active character; tuned=1 uses Altheon's settings.
// NULL key or ID = OpenAI voice. Falls back to OpenAI if ElevenLabs fails.
void altheon_audio_set_el_voice(const char *api_key, const char *voice_id, int tuned);
void altheon_audio_set_level_cb(void (*cb)(float level, void *ctx), void *ctx);
// Speech-to-text language hint (ISO code, e.g. "it"). NULL/"" = auto-detect.
void altheon_audio_set_stt_language(const char *stt_tag);

#ifdef __cplusplus
}
#endif
