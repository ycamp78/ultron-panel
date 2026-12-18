// altheon_face.c — the panel's face. Every agent has its own eyes and mouth; nothing
// is a picture: shapes are computed row by row and written straight into the draw
// buffer, so a face costs a few hundred bytes. Only the parts that moved are drawn
// again; a face at rest costs nothing.
// LVGL v8; everything except altheon_face_level runs in the LVGL task.
#include "altheon_face.h"
#include "altheon_photo.h"
#include <math.h>
#include <stdatomic.h>
#include <string.h>

#define W   480
#define H   232
#define CX  240
#define CY  104                    // eyes
#define MY  200                    // mouth
#define STEP_MS 33                 // two frames of the 60 Hz screen: an even pace

// --- who looks how -------------------------------------------------------------
typedef struct {
    const char *key;
    uint8_t w, h, round, gap;      // half width, half height, corner roundness %, half distance
    float lid, slant, smile;       // at rest: lid 0 open..1 closed, slant + = stern, mouth
    uint8_t mouth;                 // half width of the mouth
    float lively;                  // how much it looks about
    uint8_t extra;                 // 1 she: lashes, eyeliner, lips; 2 sparkle; 4 brows
} look_t;
static const look_t LOOKS[] = {
    { "blue",   46, 60,  62,  82, .00f,  .00f, .25f, 34, 0.8f, 0 },      // Altheon: calm, tall
    { "cyan",   56, 58, 100,  84, .00f,  .00f, .85f, 44, 1.4f, 0 },      // Buddy: big and round
    { "silver", 54, 42,  36,  80, .30f,  .00f, .05f, 36, 0.5f, 4 },      // Bob: square, dry
    { "green",  56, 44,  92,  84, .08f, -.22f, .50f, 36, 0.9f, 1 },      // Faye: almond
    { "red",    50, 52,  70,  80, .16f,  .26f, .35f, 38, 1.0f, 5 },      // Maya: sharp
    { "violet", 38, 66, 100,  70, .00f,  .00f, .45f, 30, 1.1f, 1 },      // Cassie: tall ovals
    { "pink",   50, 60, 100,  80, .00f,  .00f, .70f, 34, 1.2f, 3 },      // the xiaozhi agent: lashes, sparkle
};
static const look_t *L = &LOOKS[0];

// --- pose: where it is (C), where it goes (T) ------------------------------------
enum { LX, LY, LID, LID2, SLANT, HAPPY, WIDE, TALL, TILT, SMILE, OPEN, MWIDE, SKEW, OO, NP };
static float C[NP], T[NP];
static const float SPEED[NP] = { .45f, .45f, .45f, .45f, .35f, .4f, .4f, .4f, .3f, .35f, .7f, .4f, .35f, .4f };
static lv_obj_t *s_obj;
static lv_color_t s_col, s_light, s_rim;
static int s_mode, s_feel;
static atomic_int s_in;
static float s_lv, s_blink, s_wink;                        // blink 0 open..1 shut; wink: the same for one eye
static uint32_t s_next, s_look_at, s_blink_at, s_blink_t0, s_feel_end, s_still, s_rng = 2463534242u;
static bool s_blinking;

static uint32_t rnd(uint32_t n) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 17; s_rng ^= s_rng << 5; return s_rng % n; }
static float rf(void) { return (int)rnd(2001) / 1000.0f - 1.0f; }

// What gets drawn: whole pixels and 1/16ths, so "nothing moved" is easy to see.
typedef struct { float cx, cy, hw, hh, rx, ry, lid, slope, happy; } eye_t;
typedef struct { float cx, cy, w, curve, up, down, skew; } mouth_t;
static eye_t s_eye[2]; static mouth_t s_mouth; static float s_lookx;
static lv_area_t s_box[3], s_hbox;                         // eyes, mouth; the little heart
static bool s_blush; static float s_hx, s_hy, s_hs;       // heart: place and size (0 = none)
static float q(float v) { return roundf(v * 4) / 4; }

static void build(eye_t e[2], mouth_t *m) {
    for (int i = 0; i < 2; i++) {
        float side = i ? 1 : -1, away = side * C[LX];      // the eye on the side it looks to gets narrower, like on a ball
        float hw = L->w * C[WIDE] * (away > 0 ? 1 - .30f * away : 1 - .06f * away);
        float shut = s_blink; if (i == 1 && s_wink > shut) shut = s_wink;
        float hh = L->h * C[TALL] * (away > 0 ? 1 - .10f * away : 1);
        hh *= 1 - .35f * C[HAPPY];
        float open = 1 - shut; hh = hh * open + 4 * (1 - open); hw *= 1 + .10f * shut;
        e[i].cx = q(CX + side * L->gap * (1 - .10f * fabsf(C[LX])) + C[LX] * 62);
        e[i].cy = q(CY + C[LY] * 26 + side * C[TILT] * 10);
        e[i].hw = q(hw); e[i].hh = q(hh);
        float k = L->round / 100.0f; k += (1 - k) * C[HAPPY];       // arches are always round
        e[i].rx = hw * k; e[i].ry = hh * k;
        e[i].lid = q((i ? C[LID2] : C[LID]) * open * 64) / 64; e[i].slope = -side * q(C[SLANT] * open * 32) / 32;
        e[i].happy = q(C[HAPPY] * open * 32) / 32;
    }
    m->cx = q(CX + C[LX] * 48); m->cy = q(MY + C[LY] * 14 - C[OPEN] * 5);
    m->w = q(L->mouth * C[MWIDE] * (1 - .55f * C[OO]));
    m->curve = q(C[SMILE] * 13 * (1 - C[OO])); m->skew = q(C[SKEW] * 8);
    m->up = q(3.5f + C[OPEN] * 5 + C[OO] * 11); m->down = q(3.5f + C[OPEN] * 20 + C[OO] * 11);
}
static void boxes(lv_area_t b[3]) {
    lv_coord_t x = s_obj->coords.x1, y = s_obj->coords.y1;
    for (int i = 0; i < 2; i++) {
        const eye_t *e = &s_eye[i]; int px = L->extra & 1 ? 34 : 8, pt = L->extra & 1 ? 36 : L->extra & 4 ? 30 : 6;
        b[i] = (lv_area_t){ x + (int)(e->cx - e->hw) - px, y + (int)(e->cy - e->hh) - pt, x + (int)(e->cx + e->hw) + px, y + (int)(e->cy + e->hh) + (L->extra & 1 ? 18 : 9) };
    }
    const mouth_t *m = &s_mouth; float a = fabsf(m->curve) + fabsf(m->skew) + (L->extra & 1 ? 5 : 0);
    b[2] = (lv_area_t){ x + (int)(m->cx - m->w) - 4, y + (int)(m->cy - m->up - a) - 4, x + (int)(m->cx + m->w) + 4, y + (int)(m->cy + m->down + a) + 4 };
}

// --- drawing -----------------------------------------------------------------------
typedef struct { lv_color_t *buf; lv_coord_t stride; lv_area_t clip, area; int ox, oy; } out_t;
static inline void put(lv_color_t *p, lv_color_t c, int cov) { *p = cov >= 255 ? c : lv_color_mix(c, *p, (uint8_t)cov); }

// adds one quarter of a row to the coverage line
static void span(uint16_t *cov, float a, float b, int x0, int x1) {
    if (a < x0) a = x0;
    if (b > x1 + 1) b = x1 + 1;
    if (b <= a) return;
    int i = (int)a, j = (int)b;
    if (i == j) { cov[i - x0] += (uint16_t)((b - a) * 64); return; }
    cov[i - x0] += (uint16_t)((i + 1 - a) * 64);
    for (int k = i + 1; k < j; k++) cov[k - x0] += 64;
    if (j <= x1) cov[j - x0] += (uint16_t)((b - j) * 64);
}
// One row of the shading. The screen has only 32 to 64 steps per colour; a fine fixed
// pattern mixes neighbouring steps, so no bands are seen crawling when the eye moves.
static void shade(lv_color_t out[4], lv_color_t top, lv_color_t bot, int mix, int y) {
    static const uint8_t B[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    lv_color32_t a = { .full = lv_color_to32(top) }, b = { .full = lv_color_to32(bot) };
    int r = a.ch.red * 255 + (b.ch.red - a.ch.red) * mix, g = a.ch.green * 255 + (b.ch.green - a.ch.green) * mix, l = a.ch.blue * 255 + (b.ch.blue - a.ch.blue) * mix;
    for (int i = 0; i < 4; i++) {
        int d = B[y & 3][i], R = r / 255 + d / 2 - 4, G = g / 255 + d / 4 - 2, U = l / 255 + d / 2 - 4;
        out[i] = lv_color_make(LV_CLAMP(0, R, 255), LV_CLAMP(0, G, 255), LV_CLAMP(0, U, 255));
    }
}
static void draw_eye(const out_t *o, const eye_t *e, float dx, float dy, lv_color_t top, lv_color_t bot) {
    static uint16_t cov[W];
    float cx = e->cx + dx, cy = e->cy + dy, y0f = cy - e->hh, y1f = cy + e->hh;
    int x0 = LV_MAX((int)(cx - e->hw) - 1, o->clip.x1 - o->ox), x1 = LV_MIN((int)(cx + e->hw) + 1, o->clip.x2 - o->ox);
    int y0 = LV_MAX((int)y0f - 1, o->clip.y1 - o->oy), y1 = LV_MIN((int)y1f + 1, o->clip.y2 - o->oy);
    if (x0 < 0) x0 = 0;
    if (x1 > W - 1) x1 = W - 1;
    if (x1 < x0) return;
    // happy: a round cheek pushes up from below and leaves an arch
    float ca = e->hw * .66f, cyb = cy + e->hh * 1.02f, cb = e->hh * 1.42f * e->happy;
    for (int y = y0; y <= y1; y++) {
        memset(cov, 0, (size_t)(x1 - x0 + 1) * sizeof cov[0]);
        for (int s = 0; s < 4; s++) {
            float yy = y + .125f + s * .25f, d = fabsf(yy - cy);
            if (d >= e->hh) continue;
            float hx = e->hw, in = d - (e->hh - e->ry);
            if (in > 0) { float k = in / e->ry; hx = e->hw - e->rx + e->rx * sqrtf(1 - k * k); }
            float a = cx - hx, b = cx + hx;
            if (e->lid > .01f || e->slope > .01f || e->slope < -.01f) {        // upper lid: a straight, possibly slanting edge
                float t = y0f + (e->lid + fabsf(e->slope) * .5f) * 2 * e->hh - yy;   // > 0: above the lid line in the middle
                float m = e->slope * e->hh / e->hw;                              // lid line: y = mid + m * (x - cx)
                if (fabsf(m) < .01f) { if (t > 0) continue; }
                else if (m > 0) { float x = cx - t / m; if (b > x) b = x; }
                else { float x = cx - t / m; if (a < x) a = x; }
            }
            if (cb > 1 && yy > cyb - cb) {
                float k = (cyb - yy) / cb, g = yy >= cyb ? ca : ca * sqrtf(1 - k * k);
                span(cov, a, LV_MIN(b, cx - g), x0, x1); span(cov, LV_MAX(a, cx + g), b, x0, x1);
            } else span(cov, a, b, x0, x1);
        }
        int mix = (int)((y - y0f) * 255 / (y1f - y0f + 1)); mix = mix < 0 ? 0 : mix > 255 ? 255 : mix;
        lv_color_t c[4]; shade(c, top, bot, top.full == bot.full ? 0 : mix, y + o->oy);
        if (top.full == bot.full) c[0] = c[1] = c[2] = c[3] = top;
        lv_color_t *p = o->buf + (lv_coord_t)(y + o->oy - o->area.y1) * (int32_t)o->stride + (x0 + o->ox - o->area.x1);
        for (int x = x0; x <= x1; x++, p++) if (cov[x - x0] > 2) put(p, c[(x + o->ox) & 3], cov[x - x0]);
    }
}
static void draw_mouth(const out_t *o, const mouth_t *m, lv_color_t c, bool lips) {
    int x0 = LV_MAX((int)(m->cx - m->w) - 1, o->clip.x1 - o->ox), x1 = LV_MIN((int)(m->cx + m->w) + 1, o->clip.x2 - o->ox);
    int cy0 = o->clip.y1 - o->oy, cy1 = o->clip.y2 - o->oy;
    for (int x = x0; x <= x1; x++) {
        float u = (x + .5f - m->cx) / m->w, r = 1 - u * u;
        if (r <= 0) continue;
        float mid = m->cy + m->curve * (.5f - u * u) - m->skew * u, k = sqrtf(r);
        float thin = LV_MIN(1.0f, k * 2.2f) * 3.5f;                           // the line itself keeps round ends
        float a = mid - thin - (m->up - 3.5f) * k, b = mid + thin + (m->down - 3.5f) * k;
        if (lips) {                                                           // fuller, with a bow in the upper lip
            float bow = u * u * 14 < 1 ? 1 - u * u * 14 : 0;
            a -= 3.2f * k * k - 2.4f * bow; b += 4.0f * k * k * k;
        }
        int y0 = LV_MAX((int)a, cy0), y1 = LV_MIN((int)b, cy1);
        for (int y = y0; y <= y1; y++) {
            float v = LV_MIN(y + 1.0f, b) - LV_MAX((float)y, a);
            if (v > .02f) put(o->buf + (lv_coord_t)(y + o->oy - o->area.y1) * (int32_t)o->stride + (x + o->ox - o->area.x1), c, (int)(v * 255));
        }
    }
}
static void draw_heart(const out_t *o, lv_color_t c) {
    int x0 = LV_MAX((int)(s_hx - s_hs * 1.3f) - 1, o->clip.x1 - o->ox), x1 = LV_MIN((int)(s_hx + s_hs * 1.3f) + 1, o->clip.x2 - o->ox);
    int y0 = LV_MAX((int)(s_hy - s_hs * 1.3f) - 1, o->clip.y1 - o->oy), y1 = LV_MIN((int)(s_hy + s_hs * 1.3f) + 1, o->clip.y2 - o->oy);
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
        int n = 0;
        for (int k = 0; k < 9; k++) {
            float u = (x + (k % 3) / 3.0f + .17f - s_hx) / s_hs, v = -(y + (k / 3) / 3.0f + .17f - s_hy) / s_hs, a = u * u + v * v - 1;
            n += a * a * a - u * u * v * v * v <= 0;
        }
        if (n) put(o->buf + (lv_coord_t)(y + o->oy - o->area.y1) * (int32_t)o->stride + (x + o->ox - o->area.x1), c, n * 255 / 9);
    }
}
static void stroke(lv_draw_ctx_t *ctx, const out_t *o, float x1, float y1, float x2, float y2, int w, lv_color_t c) {
    lv_draw_line_dsc_t d; lv_draw_line_dsc_init(&d);
    d.color = c; d.width = w; d.round_start = d.round_end = 1;
    lv_point_t p = { o->ox + (int)x1, o->oy + (int)y1 }, r = { o->ox + (int)x2, o->oy + (int)y2 };
    lv_draw_line(ctx, &d, &p, &r);
}
// The edge of the lid at x (counted from the middle of the eye).
static float lid_y(const eye_t *e, float x) {
    float in = fabsf(x) - (e->hw - e->rx), y = e->cy - e->hh;
    if (in > 0) { float k = LV_MIN(1.0f, in / e->rx); y += e->ry * (1 - sqrtf(1 - k * k)); }
    float l = e->cy - e->hh + (e->lid + fabsf(e->slope) * .5f) * 2 * e->hh + e->slope * e->hh / e->hw * x;
    return e->lid > .01f || fabsf(e->slope) > .01f ? LV_MAX(y, l) : y;
}
static void dot(const out_t *o, float cx, float cy, float r, lv_color_t c) {
    int x0 = LV_MAX((int)(cx - r - 1), o->clip.x1 - o->ox), x1 = LV_MIN((int)(cx + r + 1), o->clip.x2 - o->ox);
    int y0 = LV_MAX((int)(cy - r - 1), o->clip.y1 - o->oy), y1 = LV_MIN((int)(cy + r + 1), o->clip.y2 - o->oy);
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
        float dx = x + .5f - cx, dy = y + .5f - cy, v = r + .5f - sqrtf(dx * dx + dy * dy);
        if (v > .03f) put(o->buf + (lv_coord_t)(y + o->oy - o->area.y1) * (int32_t)o->stride + (x + o->ox - o->area.x1), c, v >= 1 ? 255 : (int)(v * 255));
    }
}
// A curved stroke that gets thinner (or thicker): from a, bending towards b, to c.
static void curl(const out_t *o, float ax, float ay, float bx, float by, float cx, float cy, float r0, float r1, lv_color_t col) {
    for (int k = 0; k <= 14; k++) {
        float t = k / 14.0f, u = 1 - t;
        dot(o, u * u * ax + 2 * u * t * bx + t * t * cx, u * u * ay + 2 * u * t * by + t * t * cy, r0 + (r1 - r0) * t, col);
    }
}
static void lashes(const out_t *o, const eye_t *e, float side) {
    static const float AT[3] = { .58f, .82f, .98f }, OUT[3] = { 11, 20, 25 }, UP[3] = { 23, 20, 10 };
    bool shut = e->hh < 12;
    for (int k = 0; k <= 32; k++) {                         // eyeliner along the lid: thicker towards the outer corner
        float u = sinf(.05f + k * .0415f), x = side * e->hw * u;
        dot(o, e->cx + x, lid_y(e, x), .8f + 2.6f * u, s_col);
    }
    for (int k = 0; k < 3; k++) {                           // lashes sweep out, then up; on a closed eye, down
        float x = e->cx + side * e->hw * AT[k], y = shut ? e->cy + 2 : lid_y(e, side * e->hw * AT[k]), f = shut ? -.75f : 1;
        curl(o, x, y, x + side * OUT[k] * .85f, y - UP[k] * f * .22f, x + side * OUT[k], y - UP[k] * f, 3.1f, .7f, s_col);
    }
}

// --- photo avatar: the agent's own picture (from Altheon for Windows) instead of eyes and mouth ----
#define PHX ((W - ALTHEON_PHOTO_W) / 2)
#define PHY 0
static altheon_photo_t s_ph;
static bool s_ph_on;
static atomic_bool s_ph_dirty = true;
static int s_ph_q[4] = { -1, -1, -1, -1 };
static altheon_photo_pose_t s_ph_pose;
static void photo_reload(void) {
    altheon_photo_free(&s_ph);
    s_ph_on = altheon_photo_load(L->key, &s_ph);
    for (int i = 0; i < 4; i++) s_ph_q[i] = -1;
    memset(&s_ph_pose, 0, sizeof s_ph_pose);
    if (s_obj) lv_obj_invalidate(s_obj);
}
static void photo_area(int i, lv_area_t *a) {                      // box i of altheon_photo_boxes, in screen coordinates
    int b[3][4]; altheon_photo_boxes(&s_ph, b);
    a->x1 = s_obj->coords.x1 + PHX + b[i][0]; a->y1 = s_obj->coords.y1 + PHY + b[i][1];
    a->x2 = s_obj->coords.x1 + PHX + b[i][2]; a->y2 = s_obj->coords.y1 + PHY + b[i][3];
}
static void photo_tick(void) {
    float rd = C[OO] * .7f + (1 - C[MWIDE]) * .4f; rd = rd < -.3f ? -.3f : rd > .6f ? .6f : rd;
    altheon_photo_pose_t p = { .open = C[OPEN], .round = rd, .blink = { s_blink, s_wink > s_blink ? s_wink : s_blink } };
    int q[4] = { (int)(p.open * 24), (int)(p.round * 12), (int)(p.blink[0] * 12), (int)(p.blink[1] * 12) };
    if (!s_ph.face) { if (s_ph_q[0] < 0) { s_ph_q[0] = 0; lv_obj_invalidate(s_obj); } return; }
    if (q[0] == s_ph_q[0] && q[1] == s_ph_q[1] && q[2] == s_ph_q[2] && q[3] == s_ph_q[3]) return;
    lv_area_t a;
    if (q[0] != s_ph_q[0] || q[1] != s_ph_q[1]) { photo_area(0, &a); lv_obj_invalidate_area(s_obj, &a); }
    for (int i = 0; i < 2; i++) if (q[2 + i] != s_ph_q[2 + i]) { photo_area(1 + i, &a); lv_obj_invalidate_area(s_obj, &a); }
    memcpy(s_ph_q, q, sizeof q);
    s_ph_pose = p;
}
static void draw_photo(const out_t *o, lv_draw_ctx_t *ctx) {
    lv_area_t ph = { o->ox + PHX, o->oy + PHY, o->ox + PHX + ALTHEON_PHOTO_W - 1, o->oy + PHY + ALTHEON_PHOTO_H - 1 }, t;
    if (!_lv_area_intersect(&t, &o->clip, &ph)) return;
    lv_draw_wait_for_finish(ctx);
    lv_color_t *dst = o->buf + (lv_coord_t)(t.y1 - o->area.y1) * (int32_t)o->stride + (t.x1 - o->area.x1);
    altheon_photo_render(&s_ph, &s_ph_pose, t.x1 - ph.x1, t.y1 - ph.y1, t.x2 - ph.x1 + 1, t.y2 - ph.y1 + 1, (uint16_t *)dst, (int)o->stride, 26, LV_COLOR_16_SWAP);
}
void altheon_face_photo_changed(void) { atomic_store(&s_ph_dirty, true); }       // from any task
static void draw(lv_event_t *ev) {
    lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(ev);
    out_t o = { .buf = ctx->buf, .stride = lv_area_get_width(ctx->buf_area), .area = *ctx->buf_area, .ox = s_obj->coords.x1, .oy = s_obj->coords.y1 };
    if (!_lv_area_intersect(&o.clip, ctx->clip_area, &s_obj->coords)) return;
    if (s_ph_on) { draw_photo(&o, ctx); return; }
    lv_area_t t;
    if (s_blush) {
        lv_color_t c = lv_color_hex(0x8A3350);
        lv_draw_wait_for_finish(ctx);
        for (int i = -1; i < 2; i += 2) { eye_t b = { .cx = CX + i * (L->gap + 36), .cy = MY - 18, .hw = 22, .hh = 8, .rx = 22, .ry = 8 }; draw_eye(&o, &b, 0, 0, c, c); }
    }
    for (int i = 0; i < 2; i++) {
        const eye_t *e = &s_eye[i];
        if (!_lv_area_intersect(&t, &o.clip, &s_box[i])) continue;
        float side = i ? 1 : -1, up = e->cy - e->hh + e->lid * 2 * e->hh;
        if (L->extra & 4) {                                                    // brows
            float s = e->slope * 14, y = e->cy - e->hh - (L->extra & 1 ? 21 : 14) + (s_feel == ALTHEON_FEEL_SURPRISE ? -6 : 0);
            stroke(ctx, &o, e->cx - e->hw * .7f, y - s, e->cx + e->hw * .7f, y + s, 7, s_rim);
        }
        lv_draw_wait_for_finish(ctx);
        draw_eye(&o, e, -s_lookx * 5, 4, s_rim, s_rim);                        // a darker edge on the far side: depth
        draw_eye(&o, e, 0, 0, s_light, s_col);
        if (L->extra & 1) lashes(&o, e, side);
        if ((L->extra & 2) && e->happy < .3f && e->hh > 24 && e->lid < .4f) {  // sparkle
            eye_t d = { .cx = e->cx - e->hw * .34f, .cy = LV_MAX(e->cy - e->hh * .40f, up + 18 + fabsf(e->slope) * e->hh), .hw = 9, .hh = 11, .rx = 9, .ry = 11 };
            draw_eye(&o, &d, 0, 0, lv_color_white(), lv_color_white());
        }
    }
    if (_lv_area_intersect(&t, &o.clip, &s_box[2])) { lv_draw_wait_for_finish(ctx); 
        if (!(L->extra & 1)) draw_mouth(&o, &s_mouth, lv_color_mix(s_light, s_col, 128), false);
        else {
            draw_mouth(&o, &s_mouth, lv_color_mix(lv_color_hex(0xFF4F78), s_col, 225), true);
            mouth_t in = s_mouth; in.w *= .74f; in.curve *= .55f; in.skew *= .74f;         // the gap between the lips
            float gap = in.down - 6; if (gap < 0) gap = 0;
            in.up = 1.6f + (in.up - 3.5f) * .7f; in.down = 1.2f + gap; in.cy += s_mouth.curve * .22f;
            draw_mouth(&o, &in, lv_color_hex(0x4A1224), false);
        }
    }
    if (s_hs > 1 && _lv_area_intersect(&t, &o.clip, &s_hbox)) { lv_draw_wait_for_finish(ctx); draw_heart(&o, lv_color_hex(0xFF5C8A)); }
}

// --- behaviour -------------------------------------------------------------------------
static void pose(uint32_t now) {
    if (s_feel && (int32_t)(now - s_feel_end) >= 0 && s_lv < .04f) s_feel = 0;
    bool calm = s_mode == ALTHEON_UI_IDLE && !s_feel && s_lv < .04f;
    if (!calm) s_still = now;
    uint32_t quiet = now - s_still;                         // 1 min: drowsy, 4 min: asleep
    if ((int32_t)(now - s_look_at) >= 0) {                  // where to look next
        if (s_mode == ALTHEON_UI_LISTENING) { T[LX] = rf() * .10f; T[LY] = rf() * .10f; T[TILT] = rf() * .5f; s_look_at = now + 1500 + rnd(1500); }
        else if (s_mode == ALTHEON_UI_THINKING) { T[LX] = T[LX] > 0 ? -.55f : .55f; T[LY] = -.7f; T[TILT] = T[LX]; s_look_at = now + 1100 + rnd(900); }
        else if (s_mode == ALTHEON_UI_SPEAKING) { T[LX] = rf() * .30f; T[LY] = rf() * .15f; T[TILT] = rf() * .6f; s_look_at = now + 900 + rnd(1500); }
        else {
            bool home = rnd(3) == 0 || quiet > 60000;
            T[LX] = home ? 0 : rf() * .9f * LV_MIN(1.0f, L->lively); T[LY] = home ? 0 : rf() * .5f; T[TILT] = home ? 0 : rf() * .4f;
            s_look_at = now + (uint32_t)((1800 + rnd(3500)) / L->lively);
        }
    }
    T[LID] = T[LID2] = L->lid; T[SLANT] = L->slant; T[HAPPY] = 0; T[WIDE] = T[TALL] = 1;
    T[SMILE] = L->smile; T[OPEN] = 0; T[MWIDE] = 1; T[SKEW] = 0; T[OO] = 0;
    if (s_mode == ALTHEON_UI_LISTENING) { T[LID] = T[LID2] = 0; T[TALL] = 1.07f; T[WIDE] = 1.03f; T[SMILE] = L->smile * .8f; }
    else if (s_mode == ALTHEON_UI_THINKING) { T[LID2] = L->lid + .22f; T[SMILE] = .05f; T[MWIDE] = .6f; T[SKEW] = .5f; }
    else if (calm && quiet > 240000) { T[LID] = T[LID2] = .0f; T[TALL] = .08f; T[SMILE] = .2f; T[MWIDE] = .5f; T[LY] = .5f; }
    else if (calm && quiet > 60000) { T[LID] = T[LID2] = LV_MAX(L->lid, .42f); T[SMILE] = .1f; T[MWIDE] = .7f; }
    switch (s_feel) {
        case ALTHEON_FEEL_HAPPY:    T[SMILE] = 1; T[HAPPY] = 1; T[LID] = T[LID2] = 0; T[SLANT] = 0; T[MWIDE] = 1.15f; break;
        case ALTHEON_FEEL_LAUGH:    T[SMILE] = 1; T[HAPPY] = 1; T[LID] = T[LID2] = 0; T[SLANT] = 0; T[MWIDE] = 1.3f; T[OPEN] = .75f; T[LY] = .12f * sinf(now * .016f); break;
        case ALTHEON_FEEL_SAD:      T[SMILE] = -1; T[SLANT] = -.55f; T[LID] = T[LID2] = .10f; T[LY] = .45f; T[MWIDE] = .9f; break;
        case ALTHEON_FEEL_WORRY:    T[SMILE] = -.45f; T[SLANT] = -.40f; T[LID] = T[LID2] = 0; T[MWIDE] = .7f; break;
        case ALTHEON_FEEL_SMIRK:    T[SMILE] = .35f; T[SKEW] = 1; T[LID] = .12f; T[LID2] = .42f; T[SLANT] = .1f; break;
        case ALTHEON_FEEL_FLIRT:    T[SMILE] = .8f; T[SKEW] = .7f; T[LID] = LV_MAX(L->lid, .34f); T[LID2] = T[LID] + .04f; T[SLANT] = .08f; T[LX] = .38f; T[LY] = .08f; T[TILT] = -.9f; break;
        case ALTHEON_FEEL_WINK:     T[SMILE] = .9f; T[SKEW] = .5f; T[LID] = T[LID2] = 0; break;
        case ALTHEON_FEEL_ANGRY:    T[SMILE] = -.6f; T[SLANT] = .6f; T[LID] = T[LID2] = .12f; break;
        case ALTHEON_FEEL_SURPRISE: T[OO] = 1; T[TALL] = 1.15f; T[LID] = T[LID2] = 0; T[SLANT] = 0; break;
        default: break;
    }
    if (s_mode == ALTHEON_UI_SPEAKING || s_lv > .04f) {     // the mouth follows the voice
        float o = s_lv * 1.15f; if (o > 1) o = 1;
        T[OPEN] = s_feel == ALTHEON_FEEL_LAUGH ? LV_MAX(.35f, o) : o;
        T[OO] *= .7f + .3f * o; T[MWIDE] *= 1 - .18f * o;
    }
    // blinking (a wink is a slow blink of one eye)
    if (!s_blinking && (int32_t)(now - s_blink_at) >= 0) { s_blinking = true; s_blink_t0 = now; }
    s_blink = 0;
    if (s_blinking) {
        uint32_t t = now - s_blink_t0, len = L->lid > .25f ? 320 : 200;         // Bob is in no hurry
        if (t >= len) { s_blinking = false; s_blink_at = now + (rnd(6) == 0 ? 200 : 2200 + rnd(4200)); }
        else { float k = t * 2.0f / len; s_blink = k < 1 ? k : 2 - k; if (s_blink > .55f) s_blink = 1; }
    }
    if ((s_feel == ALTHEON_FEEL_HAPPY || s_feel == ALTHEON_FEEL_LAUGH) || (calm && quiet > 240000)) s_blink = 0;
    int32_t left = (int32_t)(s_feel_end - now);
    float w = (s_feel == ALTHEON_FEEL_WINK && left > 600) || (s_feel == ALTHEON_FEEL_FLIRT && left > 2600 && left < 3500) ? 1 : 0;
    if (s_feel == ALTHEON_FEEL_FLIRT) s_blink = 0;
    s_wink += (w - s_wink) * .5f; if (fabsf(w - s_wink) < .04f) s_wink = w;
    for (int i = 0; i < NP; i++) { float d = T[i] - C[i]; C[i] = fabsf(d) < .012f ? T[i] : C[i] + d * SPEED[i] * .87f; }
}

lv_obj_t *altheon_face_create(lv_obj_t *parent) {
    s_obj = lv_obj_create(parent);
    lv_obj_remove_style_all(s_obj);
    lv_obj_set_size(s_obj, W, H + 56);                      // below the mouth: name and status
    lv_obj_clear_flag(s_obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_obj, draw, LV_EVENT_DRAW_MAIN, NULL);
    C[WIDE] = C[TALL] = C[MWIDE] = 1;
    return s_obj;
}
void altheon_face_skin(const char *skin, lv_color_t c) {
    const look_t *n = &LOOKS[0];
    for (unsigned i = 0; skin && i < sizeof LOOKS / sizeof LOOKS[0]; i++) if (strstr(skin, LOOKS[i].key)) n = &LOOKS[i];
    if (n != L) { s_feel = ALTHEON_FEEL_HAPPY; s_feel_end = lv_tick_get() + 1600; }      // the new one says hello
    if (n != L) { s_ph_on = false; atomic_store(&s_ph_dirty, true); }
    L = n; s_col = c; s_light = lv_color_mix(lv_color_white(), c, 165); s_rim = lv_color_darken(c, 110);
    s_still = lv_tick_get(); s_next = 0;
    if (s_obj) lv_obj_invalidate(s_obj);
    memset(s_eye, 0, sizeof s_eye);
}
void altheon_face_mode(int m) { if (m != s_mode) { s_mode = m; s_look_at = 0; } s_still = lv_tick_get(); s_next = 0; }
void altheon_face_feel(int f) { s_feel = f; s_feel_end = lv_tick_get() + (f == ALTHEON_FEEL_WINK ? 1500 : 5000); s_next = 0; }
void altheon_face_level(float lv) { atomic_store(&s_in, (int)((lv < 0 ? 0 : lv > 1 ? 1 : lv) * 1000)); }
void altheon_face_tick(uint32_t now) {
    if (!s_obj) return;
    if (atomic_exchange(&s_ph_dirty, false)) photo_reload();
    if ((int32_t)(now - s_next) < 0) return;
    s_next = s_next && now - s_next < STEP_MS ? s_next + STEP_MS : now + STEP_MS;
    float in = atomic_load(&s_in) / 1000.0f;
    atomic_store(&s_in, (int)(in * 745));                   // falls when the voice pauses
    s_lv += (in - s_lv) * (in > s_lv ? .8f : .45f); if (s_lv < .01f) s_lv = 0;
    pose(now);
    if (s_ph_on) { photo_tick(); return; }
    bool flirt = s_feel == ALTHEON_FEEL_FLIRT;
    if (flirt != s_blush) { s_blush = flirt; lv_obj_invalidate(s_obj); }
    if (flirt || s_hs > 0) {                                // a heart floats up from the winking eye, over and over
        uint32_t h = (now - (s_feel_end - 5000)) % 1700;
        if (s_hs > 0) lv_obj_invalidate_area(s_obj, &s_hbox);
        float k = h / 1700.0f;
        s_hs = flirt ? 15 * LV_MIN(1.0f, LV_MIN(k * 5, (1 - k) * 4)) : 0;
        s_hx = CX + L->gap + 98 + 7 * sinf(k * 7); s_hy = 96 - 66 * k;
        lv_coord_t x = s_obj->coords.x1 + (int)s_hx, y = s_obj->coords.y1 + (int)s_hy;
        s_hbox = (lv_area_t){ x - 23, y - 23, x + 23, y + 23 };
        if (s_hs > 0) lv_obj_invalidate_area(s_obj, &s_hbox);
    }
    eye_t e[2]; mouth_t m; build(e, &m);
    bool full = s_lookx != C[LX]; s_lookx = C[LX];
    bool ch[3] = { full || memcmp(&e[0], &s_eye[0], sizeof e[0]), full || memcmp(&e[1], &s_eye[1], sizeof e[1]), memcmp(&m, &s_mouth, sizeof m) != 0 };
    if (!ch[0] && !ch[1] && !ch[2]) return;
    for (int i = 0; i < 3; i++) if (ch[i] && s_box[i].x2 > s_box[i].x1) lv_obj_invalidate_area(s_obj, &s_box[i]);
    s_eye[0] = e[0]; s_eye[1] = e[1]; s_mouth = m;
    boxes(s_box);
    for (int i = 0; i < 3; i++) if (ch[i]) lv_obj_invalidate_area(s_obj, &s_box[i]);
}
