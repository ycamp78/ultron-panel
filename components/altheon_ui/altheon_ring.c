// altheon_ring.c — the panel's face: a ring of light whose bars move like a
// music display. Speaking: bars follow the voice. Listening: the ring opens and
// breathes. Thinking: a light runs round it. Idle: nearly still.
// LVGL v8; everything except altheon_ring_level runs in the LVGL task.
#include "altheon_ring.h"
#include <math.h>
#include <stdatomic.h>

#define BARS  60
#define R0    104          // inner end of the bars
#define MAXL  42           // longest bar
static lv_obj_t *s_obj;
static lv_color_t s_col;
static int s_mode;
static atomic_int s_in;                          // loudness x1000 from the audio task
static float s_lv, s_cs[BARS], s_sn[BARS], s_len[BARS], s_glow[BARS];
static uint32_t s_next, s_t;

static void shape(void) {                        // length and brightness of every bar now
    float t = s_t / 1000.0f;
    for (int i = 0; i < BARS; i++) {
        int m = i <= BARS / 2 ? i : BARS - i;    // left and right mirror each other
        float want, glow;
        if (s_mode == ALTHEON_UI_SPEAKING || s_lv > 0.04f) {
            float a = fabsf(sinf(m * 1.7f + t * 9.0f) * sinf(m * 0.63f - t * 6.1f));
            want = 5 + s_lv * MAXL * (0.25f + 0.95f * a); glow = 0.55f + 0.45f * s_lv;
        } else if (s_mode == ALTHEON_UI_LISTENING) {
            want = 13 + 5 * sinf(t * 3.2f) + 3 * sinf(m * 0.8f + t * 2.0f); glow = 0.95f;
        } else if (s_mode == ALTHEON_UI_THINKING) {
            float d = fmodf(t * 0.75f - (float)i / BARS, 1.0f); if (d < 0) d += 1;   // 0 = the running light
            float k = d < 0.4f ? 1 - d / 0.4f : 0;
            want = 6 + 16 * k; glow = 0.22f + 0.78f * k;
        } else { want = 6 + 1.5f * sinf(t * 1.1f + m * 0.35f); glow = 0.40f; }
        if (want > MAXL) want = MAXL;
        s_len[i]  += (want - s_len[i]) * (want > s_len[i] ? 0.7f : 0.35f);             // quick up, soft down
        s_glow[i] += (glow - s_glow[i]) * 0.4f;
    }
}

static void draw(lv_event_t *e) {
    lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
    lv_area_t a; lv_obj_get_coords(s_obj, &a);
    lv_point_t c = { (a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2 };
    lv_draw_arc_dsc_t arc; lv_draw_arc_dsc_init(&arc);
    arc.color = s_col; arc.width = 2; arc.opa = LV_OPA_40;
    lv_draw_arc(ctx, &arc, &c, R0 - 8, 0, 360);
    int turn = (int)(s_t / (s_mode == ALTHEON_UI_THINKING ? 6 : 30)) % 360;             // two slow segments
    arc.width = 5; arc.opa = LV_OPA_COVER;
    lv_draw_arc(ctx, &arc, &c, R0 - 7, turn, (turn + 48) % 360);
    lv_draw_arc(ctx, &arc, &c, R0 - 7, (turn + 180) % 360, (turn + 228) % 360);
    lv_draw_line_dsc_t ln; lv_draw_line_dsc_init(&ln);
    ln.width = 5;
    for (int i = 0; i < BARS; i++) {
        float r1 = R0 + s_len[i];
        lv_point_t p = { c.x + (lv_coord_t)lroundf(R0 * s_sn[i]), c.y - (lv_coord_t)lroundf(R0 * s_cs[i]) };
        lv_point_t q = { c.x + (lv_coord_t)lroundf(r1 * s_sn[i]), c.y - (lv_coord_t)lroundf(r1 * s_cs[i]) };
        ln.color = s_len[i] > 24 ? lv_color_mix(lv_color_white(), s_col, (uint8_t)((s_len[i] - 24) * 6)) : s_col;
        ln.opa = (lv_opa_t)(255 * (s_glow[i] > 1 ? 1 : s_glow[i]));
        lv_draw_line(ctx, &ln, &p, &q);
    }
}

lv_obj_t *altheon_ring_create(lv_obj_t *parent) {
    for (int i = 0; i < BARS; i++) { float w = i * 6.2831853f / BARS; s_cs[i] = cosf(w); s_sn[i] = sinf(w); s_len[i] = 6; s_glow[i] = 0.4f; }
    s_obj = lv_obj_create(parent);
    lv_obj_remove_style_all(s_obj);
    lv_obj_set_size(s_obj, ALTHEON_RING_SIZE, ALTHEON_RING_SIZE);
    lv_obj_clear_flag(s_obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_obj, draw, LV_EVENT_DRAW_MAIN, NULL);
    return s_obj;
}
void altheon_ring_color(lv_color_t c) { s_col = c; if (s_obj) lv_obj_invalidate(s_obj); }
void altheon_ring_mode(int m) { s_mode = m; s_next = 0; }
void altheon_ring_level(float lv) { atomic_store(&s_in, (int)((lv < 0 ? 0 : lv > 1 ? 1 : lv) * 1000)); }
void altheon_ring_tick(uint32_t now) {
    if (!s_obj || (int32_t)(now - s_next) < 0) return;
    float in = atomic_load(&s_in) / 1000.0f;
    atomic_store(&s_in, (int)(in * 700));                                              // falls when the voice pauses
    s_lv += (in - s_lv) * (in > s_lv ? 0.8f : 0.4f);
    s_next = now + (s_mode == ALTHEON_UI_IDLE && s_lv < 0.04f ? 120 : 60);             // calm = little work
    s_t = now;
    shape();
    lv_obj_invalidate(s_obj);
}
