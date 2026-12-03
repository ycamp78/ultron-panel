// altheon_rt.h — OpenAI Realtime API, used as Altheon's text-to-speech engine.
//
// Why: OpenAI shuts down tts-1 / tts-1-hd / gpt-4o-mini-tts (the
// /v1/audio/speech models) on 2027-01-06. The replacement is
// gpt-realtime-2.1-mini over the Realtime WebSocket. Altheon opens one short
// session per reply: session.update (voice + speaking style) ->
// conversation.item.create (the reply text) -> response.create, then plays the
// base64 PCM16 24 kHz audio deltas straight to the speaker.
//
// This header is the transport-free part (message building + event parsing),
// so it is unit-tested on a PC. The WebSocket itself lives in altheon_audio.c.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ALTHEON_RT_DEFAULT_MODEL "gpt-realtime-2.1-mini"

// Realtime voices (differs from the old Speech API set: no fable/onyx/nova).
extern const char *const ALTHEON_RT_VOICES[];   // NULL-terminated
int altheon_rt_voice_valid(const char *voice);
// Map an old Speech-API voice to the closest realtime voice ("onyx" -> "cedar").
const char *altheon_rt_voice_migrate(const char *voice);

// Build "wss://host/v1/realtime?model=M" from an https API base. 0 on success.
int altheon_rt_url(const char *api_base, const char *model, char *out, size_t n);

// JSON messages (caller frees with free()). style may be NULL.
char *altheon_rt_session_update(const char *voice, const char *style);
char *altheon_rt_item(const char *text);
char *altheon_rt_response_create(void);

typedef enum { RT_EV_IGNORED = 0, RT_EV_AUDIO, RT_EV_DONE, RT_EV_ERROR } altheon_rt_ev_t;
typedef void (*altheon_rt_pcm_sink_t)(const uint8_t *pcm, size_t len, void *ctx);

// Parse one complete server event. Audio deltas are base64-decoded and passed
// to sink. err (optional) receives a short message for RT_EV_ERROR.
altheon_rt_ev_t altheon_rt_handle_event(const char *json, size_t len,
                                      altheon_rt_pcm_sink_t sink, void *ctx,
                                      char *err, size_t errlen);

// Base64 decode (in-place safe when out == in). Returns bytes written or -1.
int altheon_rt_b64_decode(const char *in, size_t inlen, uint8_t *out, size_t outcap);

#ifdef __cplusplus
}
#endif
