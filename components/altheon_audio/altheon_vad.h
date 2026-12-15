// altheon_vad.h — when does someone start and stop speaking? Adapts to the room,
// so a fan or a TV in the background doesn't keep the recording open. Pure C.
#pragma once
#include <stdbool.h>
typedef struct { float sens;              // 0 or 1 = normal, smaller = hears quieter voices
                 float floor, peak; int on, off_ms, voiced_ms; bool speaking; } altheon_vad_t;
typedef enum { VAD_QUIET, VAD_STARTED, VAD_SPEAKING, VAD_ENDED } altheon_vad_ev_t;
// level = loudness of this frame (RMS 0..1), ms = its length, end_ms = silence that ends speech.
static inline altheon_vad_ev_t altheon_vad_feed(altheon_vad_t *v, float level, int ms, int end_ms) {
    float q = v->sens > 0 ? v->sens : 1;
    if (v->floor <= 0) v->floor = level < 0.02f ? level + 0.0005f : 0.02f;
    if (level < v->floor) v->floor += (level - v->floor) * 0.25f;          // quick down
    else v->floor *= 1.0f + 0.00035f * ms;                                 // slow up (doubles in 2 s of steady noise)
    if (v->floor > 0.08f) v->floor = 0.08f;
    if (!v->speaking) {
        float thr = v->floor * (1.8f + 1.2f * q); if (thr < 0.008f * q) thr = 0.008f * q;
        v->on = level > thr ? v->on + ms : 0;
        if (v->on < 60) return VAD_QUIET;                                  // a click is not speech
        v->speaking = true; v->peak = level; v->off_ms = 0; v->voiced_ms = v->on; v->on = 0;
        return VAD_STARTED;
    }
    if (level > v->peak) v->peak = level; else v->peak *= 1.0f - 0.0001f * ms;
    float thr = v->peak * 0.14f, lo = v->floor * 1.6f;
    if (thr < lo) thr = lo;
    if (thr > v->peak * 0.5f) thr = v->peak * 0.5f;
    if (thr < 0.005f * q) thr = 0.005f * q;
    if (level > thr) { v->off_ms = 0; v->voiced_ms += ms; } else v->off_ms += ms;
    if (v->off_ms < end_ms) return VAD_SPEAKING;
    v->speaking = false; v->on = 0;
    return VAD_ENDED;
}
