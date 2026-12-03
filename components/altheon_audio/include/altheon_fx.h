// altheon_fx.h — optional voice effect for a character (Altheon's "chamber").
// Same recipe as the voice lab page: low-shelf depth (+4 dB @180 Hz), a slight
// dip at 3.2 kHz, a short metallic comb (8.5 ms) and a small dark room.
// Mono PCM16 in place; saturates instead of wrapping. Off = untouched audio.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { float b0, b1, b2, a1, a2, z1, z2; } altheon_biquad_t;
#define UFX_COMB_MAX 1200     // 50 ms at 24 kHz
#define UFX_ROOM_COMBS 4
#define UFX_ROOM_MAX  1100
typedef struct {
    bool on; int sr;
    altheon_biquad_t shelf, dip, lp;
    float comb[UFX_COMB_MAX]; int comb_len, comb_pos;
    float room[UFX_ROOM_COMBS][UFX_ROOM_MAX]; int room_len[UFX_ROOM_COMBS], room_pos[UFX_ROOM_COMBS];
    float ap[2][400]; int ap_len[2], ap_pos[2];
} altheon_fx_t;
void altheon_fx_init(altheon_fx_t *fx, int sample_rate, bool on);
void altheon_fx_reset(altheon_fx_t *fx);                    // clear tails between replies
void altheon_fx_process(altheon_fx_t *fx, int16_t *pcm, size_t samples);
#ifdef __cplusplus
}
#endif
