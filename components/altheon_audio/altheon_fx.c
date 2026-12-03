// altheon_fx.c — Altheon's chamber effect (see altheon_fx.h).
#include "altheon_fx.h"
#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// RBJ audio-EQ-cookbook biquads
static void bq_shelf(altheon_biquad_t *q, float sr, float f, float db) {
    float A = powf(10.f, db / 40.f), w = 2.f * (float)M_PI * f / sr, c = cosf(w), s = sinf(w);
    float al = s / 2.f * sqrtf(2.f), sa = 2.f * sqrtf(A) * al;
    float a0 = (A + 1) + (A - 1) * c + sa;
    q->b0 = A * ((A + 1) - (A - 1) * c + sa) / a0; q->b1 = 2 * A * ((A - 1) - (A + 1) * c) / a0;
    q->b2 = A * ((A + 1) - (A - 1) * c - sa) / a0; q->a1 = -2 * ((A - 1) + (A + 1) * c) / a0;
    q->a2 = ((A + 1) + (A - 1) * c - sa) / a0; q->z1 = q->z2 = 0;
}
static void bq_peak(altheon_biquad_t *q, float sr, float f, float Q, float db) {
    float A = powf(10.f, db / 40.f), w = 2.f * (float)M_PI * f / sr, al = sinf(w) / (2 * Q), c = cosf(w);
    float a0 = 1 + al / A;
    q->b0 = (1 + al * A) / a0; q->b1 = -2 * c / a0; q->b2 = (1 - al * A) / a0;
    q->a1 = -2 * c / a0; q->a2 = (1 - al / A) / a0; q->z1 = q->z2 = 0;
}
static void bq_lp(altheon_biquad_t *q, float sr, float f) {
    float w = 2.f * (float)M_PI * f / sr, al = sinf(w) / (2 * 0.7071f), c = cosf(w), a0 = 1 + al;
    q->b0 = (1 - c) / 2 / a0; q->b1 = (1 - c) / a0; q->b2 = (1 - c) / 2 / a0;
    q->a1 = -2 * c / a0; q->a2 = (1 - al) / a0; q->z1 = q->z2 = 0;
}
static inline float bq(altheon_biquad_t *q, float x) {       // transposed direct form II
    float y = q->b0 * x + q->z1;
    q->z1 = q->b1 * x - q->a1 * y + q->z2;
    q->z2 = q->b2 * x - q->a2 * y;
    return y;
}

void altheon_fx_reset(altheon_fx_t *fx) {
    memset(fx->comb, 0, sizeof fx->comb); memset(fx->room, 0, sizeof fx->room); memset(fx->ap, 0, sizeof fx->ap);
    fx->comb_pos = 0;
    for (int i = 0; i < UFX_ROOM_COMBS; i++) fx->room_pos[i] = 0;
    fx->ap_pos[0] = fx->ap_pos[1] = 0;
    fx->shelf.z1 = fx->shelf.z2 = fx->dip.z1 = fx->dip.z2 = fx->lp.z1 = fx->lp.z2 = 0;
}

void altheon_fx_init(altheon_fx_t *fx, int sr, bool on) {
    memset(fx, 0, sizeof *fx);
    fx->on = on; fx->sr = sr > 0 ? sr : 24000;
    bq_shelf(&fx->shelf, fx->sr, 180.f, 4.f);
    bq_peak(&fx->dip, fx->sr, 3200.f, 0.9f, -2.f);
    bq_lp(&fx->lp, fx->sr, 3500.f);
    fx->comb_len = (int)(0.0085f * fx->sr); if (fx->comb_len >= UFX_COMB_MAX) fx->comb_len = UFX_COMB_MAX - 1;
    static const float ms[UFX_ROOM_COMBS] = { 29.7f, 37.1f, 41.1f, 43.7f };   // Schroeder small room
    for (int i = 0; i < UFX_ROOM_COMBS; i++) { int L = (int)(ms[i] / 1000.f * fx->sr); fx->room_len[i] = L < UFX_ROOM_MAX ? L : UFX_ROOM_MAX - 1; }
    fx->ap_len[0] = (int)(0.005f * fx->sr); fx->ap_len[1] = (int)(0.0017f * fx->sr);
}

void altheon_fx_process(altheon_fx_t *fx, int16_t *pcm, size_t n) {
    if (!fx || !fx->on || !pcm) return;
    for (size_t i = 0; i < n; i++) {
        float x = pcm[i] / 32768.f;
        float e = bq(&fx->dip, bq(&fx->shelf, x));                   // depth + slight dip
        // metallic comb: y = d[n-L]; d = e + 0.32*y
        float cy = fx->comb[fx->comb_pos];
        fx->comb[fx->comb_pos] = e + 0.32f * cy;
        if (++fx->comb_pos >= fx->comb_len) fx->comb_pos = 0;
        // small dark room: 4 parallel combs -> 2 allpasses -> lowpass
        float r = 0;
        for (int k = 0; k < UFX_ROOM_COMBS; k++) {
            float y = fx->room[k][fx->room_pos[k]];
            fx->room[k][fx->room_pos[k]] = e + 0.62f * y;
            if (++fx->room_pos[k] >= fx->room_len[k]) fx->room_pos[k] = 0;
            r += y;
        }
        r *= 0.25f;
        for (int k = 0; k < 2; k++) {
            float d = fx->ap[k][fx->ap_pos[k]], v = r + 0.5f * d;
            fx->ap[k][fx->ap_pos[k]] = v; r = d - 0.5f * v;
            if (++fx->ap_pos[k] >= fx->ap_len[k]) fx->ap_pos[k] = 0;
        }
        r = bq(&fx->lp, r);
        float y = 0.86f * e + 0.14f * cy + 0.16f * r;
        int v = (int)lrintf(y * 32767.f);
        pcm[i] = (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
    }
}
