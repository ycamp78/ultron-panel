// altheon_level.h — makes what the microphone hears easier to understand. Pure C.
#pragma once
#include <math.h>
#include <stdint.h>
// Takes out rumble (traffic, fans, touching the wall) below about 100 Hz.
typedef struct { float x, y; } altheon_hp_t;
static inline void altheon_hp(altheon_hp_t *h, int16_t *s, int n) {
    for (int i = 0; i < n; i++) {
        float x = s[i], y = 0.974f * (h->y + x - h->x);                     // 24 kHz
        h->x = x; h->y = y;
        s[i] = (int16_t)(y > 32767 ? 32767 : y < -32768 ? -32768 : y);
    }
}
// Someone speaking from across the room: brings the loudest part up to a normal level
// (at most 8 times), with soft limits instead of harsh clipping. Never makes it quieter.
static inline float altheon_lift(int16_t *s, int n) {
    float top = 0;
    for (int i = 0; i + 320 <= n; i += 320) {                               // 20 ms at 16 kHz
        float a = 0; for (int k = 0; k < 320; k++) a += (float)s[i + k] * s[i + k];
        if (a > top) top = a;
    }
    top = sqrtf(top / 320) / 32768.0f;
    float g = top > 0.0005f ? 0.16f / top : 1; if (g > 8) g = 8;
    if (g < 1.15f) return 1;
    for (int i = 0; i < n; i++) {
        float v = s[i] * g, m = fabsf(v);
        if (m > 24000) { m = 24000 + 8000 * (1 - 1 / (1 + (m - 24000) / 8000)); v = v < 0 ? -m : m; }
        s[i] = (int16_t)v;
    }
    return g;
}
