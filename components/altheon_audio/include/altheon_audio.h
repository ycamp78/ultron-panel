// altheon_audio.h — microphone capture, STT, and TTS for Altheon.
//
// Pipeline:
//   wake word (altheon_persona) -> start capture -> energy VAD endpoints the
//   utterance -> Gemini -> text -> altheon_agent -> reply
//   text -> Gemini voice -> PCM -> I2S speaker.
//
// The audio CODEC on the 4" 86-box (commonly an ES8311) must be initialized by
// your BSP (clocks, I2C control, power). This component drives the I2S data
// path and the Gemini calls; wire the codec bring-up separately.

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

    // VAD / endpointing.
    int   vad_silence_ms;     // stop after this much trailing silence (e.g. 800)
    int   vad_max_ms;         // hard cap on utterance length (e.g. 10000)
    float vad_threshold;      // RMS threshold 0..1 (e.g. 0.02)

    // Final transcript -> your handler (dispatch to altheon_agent on a worker).
    void (*on_transcript)(const char *text, void *ctx);
    // Language heard ("it"), fired just BEFORE on_transcript (automatic reply language).
    void (*on_language)(const char *lang, void *ctx);
    // Always listening: is this meant for us (a name was called)? false = forget it.
    bool (*on_overheard)(const char *text, void *ctx);
    void (*on_heard)(void *ctx);      // recording finished, now understanding it
    void (*on_nothing)(void *ctx);    // nobody spoke
    void (*on_done)(void *ctx);       // the whole turn is over
    void *ctx;
} altheon_audio_config_t;

esp_err_t altheon_audio_init(const altheon_audio_config_t *cfg);

// Begin capturing one utterance (call from the wake-word handler). Non-blocking;
// when the utterance ends it is transcribed and on_transcript() fires.
esp_err_t altheon_audio_listen(void);
// Keep listening until switched off; each thing said goes through on_overheard.
void altheon_audio_set_always(bool on);
bool altheon_audio_always(void);
// Last answer, in ms: understanding the words, thinking, first sound of the voice.
void altheon_audio_timing(int *hear, int *think, int *voice);
void altheon_audio_chime(void);     // "I'm listening" beep

void altheon_audio_set_mic(int mode);      // 0 close by, 1 in the room, 2 across the room
int  altheon_audio_mic(void);
bool altheon_audio_listening(void);       // the microphone is in use here
// Sound from elsewhere (24 kHz 16-bit mono): plays it and moves the mouth.
void altheon_audio_play(void *pcm, size_t len);
void altheon_audio_play_end(void);

// Speak text through TTS + the I2S speaker. Blocking; call off the audio task.
// Wire this to the persona/agent/emergency `speak` hooks.
esp_err_t altheon_audio_speak(const char *text);

// Set the TTS voice at runtime (persona switch).
void altheon_audio_set_voice(const char *tts_voice);
// Voice + speaking style ("refined British butler, warm, dry wit...") together.
// The style steers delivery only; it never changes what is said.
void altheon_audio_set_voice_style(const char *tts_voice, const char *style);
// Loudness of what the speaker is playing (0..1), e.g. to move the mouth.
// Voice effect for the current character (Altheon's "chamber"); off by default.
void altheon_audio_set_fx(bool on);
// Speak with Altheon's custom ElevenLabs voice (NULL/"" = off). Falls back
// to the Gemini voice if ElevenLabs can't be reached.
void altheon_audio_set_designed_voice(const char *api_key, const char *voice_id);
// Any ElevenLabs voice for the active character; tuned=1 uses Altheon's settings.
// NULL key or ID = Gemini voice. Falls back to Gemini if ElevenLabs fails.
void altheon_audio_set_el_voice(const char *api_key, const char *voice_id, int tuned);
void altheon_audio_set_level_cb(void (*cb)(float level, void *ctx), void *ctx);
// Speech-to-text language hint (ISO code, e.g. "it"). NULL/"" = auto-detect.
void altheon_audio_set_stt_language(const char *stt_tag);

#ifdef __cplusplus
}
#endif
