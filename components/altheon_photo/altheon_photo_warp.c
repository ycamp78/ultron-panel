// altheon_photo_warp.c — moves a photo's lips and eyelids. No ESP-IDF here: it runs on a computer too.
// Every move is the product of one number per column and one per row, so a frame costs a few table lookups.
#include "altheon_photo.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#define PX_ALLOC(n) heap_caps_malloc((n), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#else
#define PX_ALLOC(n) malloc(n)
#endif

#define PW ALTHEON_PHOTO_W
#define PH ALTHEON_PHOTO_H

static inline int16_t rd16(const uint8_t *b) { return (int16_t)(b[0] | (b[1] << 8)); }

bool altheon_photo_parse(const uint8_t *f, size_t n, altheon_photo_t *p) {
    if (!f || n != ALTHEON_PHOTO_BYTES || memcmp(f, "ALTP", 4) || f[4] != 1 || rd16(f + 6) != PW || rd16(f + 8) != PH) return false;
    memset(p, 0, sizeof *p);
    p->face = f[5] & 1;
    p->mx = rd16(f + 10); p->my = rd16(f + 12); p->mw = rd16(f + 14);
    for (int i = 0; i < 2; i++) { p->eye[i].cx = rd16(f + 16 + 6 * i); p->eye[i].L = rd16(f + 18 + 6 * i); p->eye[i].w = rd16(f + 20 + 6 * i); }
    if (p->face) {                                       // a nonsense face would tear the picture: use none
        bool ok = p->mw >= 8 && p->mw <= 140 && p->mx > 0 && p->mx < PW && p->my > 0 && p->my < PH - 4;
        for (int i = 0; i < 2; i++) ok = ok && p->eye[i].w >= 6 && p->eye[i].w <= 100 && p->eye[i].cx > 0 && p->eye[i].cx < PW && p->eye[i].L > 4 && p->eye[i].L < PH;
        p->face = ok;
    }
    uint16_t *px = PX_ALLOC((size_t)PW * PH * 2);
    if (!px) return false;
    for (int i = 0; i < PW * PH; i++) px[i] = (uint16_t)(f[ALTHEON_PHOTO_HDR + 2 * i] | (f[ALTHEON_PHOTO_HDR + 2 * i + 1] << 8));
    p->px = px;
    return true;
}
void altheon_photo_free(altheon_photo_t *p) { if (p) { free(p->px); p->px = NULL; } }

typedef struct { int x0, y0, x1, y1; } box_t;
static int clampi(int v, int a, int b) { return v < a ? a : v > b ? b : v; }
static float smooth01(float x) { x = x < 0 ? 0 : x > 1 ? 1 : x; return x * x * (3 - 2 * x); }

static box_t mouth_box(const altheon_photo_t *p) {
    float W = p->mw;
    box_t b = { (int)(p->mx - 1.15f * W), (int)(p->my - 1.0f * W), (int)(p->mx + 1.15f * W) + 1, (int)(p->my + 1.7f * W) + 1 };
    b.x0 = clampi(b.x0, 0, PW); b.x1 = clampi(b.x1, 0, PW); b.y0 = clampi(b.y0, 0, PH); b.y1 = clampi(b.y1, 0, PH);
    return b;
}
static box_t eye_box(const altheon_photo_t *p, int i) {
    float w = p->eye[i].w;
    box_t b = { (int)(p->eye[i].cx - .9f * w), (int)(p->eye[i].L - .9f * w), (int)(p->eye[i].cx + .9f * w) + 1, (int)(p->eye[i].L + .22f * w) + 1 };
    b.x0 = clampi(b.x0, 0, PW); b.x1 = clampi(b.x1, 0, PW); b.y0 = clampi(b.y0, 0, PH); b.y1 = clampi(b.y1, 0, PH);
    return b;
}
void altheon_photo_boxes(const altheon_photo_t *p, int o[3][4]) {
    box_t b[3] = { mouth_box(p), eye_box(p, 0), eye_box(p, 1) };
    for (int i = 0; i < 3; i++) { o[i][0] = b[i].x0; o[i][1] = b[i].y0; o[i][2] = b[i].x1; o[i][3] = b[i].y1; }
}

static inline uint16_t out16(uint16_t v, bool swap) { return swap ? (uint16_t)((v << 8) | (v >> 8)) : v; }
static uint16_t bilinear(const altheon_photo_t *p, float x, float y) {
    x = x < 0 ? 0 : x > PW - 1.001f ? PW - 1.001f : x;
    y = y < 0 ? 0 : y > PH - 1.001f ? PH - 1.001f : y;
    int ix = (int)x, iy = (int)y; float fx = x - ix, fy = y - iy;
    const uint16_t *a = p->px + iy * PW + ix, *b = a + PW;
    float w00 = (1 - fx) * (1 - fy), w10 = fx * (1 - fy), w01 = (1 - fx) * fy, w11 = fx * fy;
    float r = ((a[0] >> 11) & 31) * w00 + ((a[1] >> 11) & 31) * w10 + ((b[0] >> 11) & 31) * w01 + ((b[1] >> 11) & 31) * w11;
    float g = ((a[0] >> 5) & 63) * w00 + ((a[1] >> 5) & 63) * w10 + ((b[0] >> 5) & 63) * w01 + ((b[1] >> 5) & 63) * w11;
    float u = (a[0] & 31) * w00 + (a[1] & 31) * w10 + (b[0] & 31) * w01 + (b[1] & 31) * w11;
    return (uint16_t)(((int)(r + .5f) << 11) | ((int)(g + .5f) << 5) | (int)(u + .5f));
}
static uint16_t rgb(int r, int g, int b) { return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)); }
static uint16_t mix16(uint16_t a, uint16_t b, float t) {      // t of b over a
    int ar = (a >> 11) & 31, ag = (a >> 5) & 63, ab = a & 31, br = (b >> 11) & 31, bg = (b >> 5) & 63, bb = b & 31;
    return (uint16_t)((((int)(ar + (br - ar) * t + .5f)) << 11) | (((int)(ag + (bg - ag) * t + .5f)) << 5) | (int)(ab + (bb - ab) * t + .5f));
}
static float edge(int v, int a, int b) { float s = (b - a) * .22f; return smooth01((float)(v < b - v ? v - a : b - v) / (s < 1 ? 1 : s)); }

// the inside of the mouth: dark, upper teeth, a tongue; drawn over the stretched lips
static void inner(const altheon_photo_t *p, float o, float r, int x0, int y0, int x1, int y1, uint16_t *out, int stride, bool swap) {
    float W = p->mw, h = (.36f + .07f) * W * o, cy = p->my + (.36f - .07f) * .5f * W * o, ry = h * .5f, rx = .44f * W * (1 - .32f * r);
    if (ry < 1.2f) return;
    int ya = clampi((int)(cy - ry) - 1, y0, y1), yb = clampi((int)(cy + ry) + 2, y0, y1), xa = clampi((int)(p->mx - rx) - 1, x0, x1), xb = clampi((int)(p->mx + rx) + 2, x0, x1);
    float top = cy - ry, th = fminf(h * .3f, W * .14f);
    for (int y = ya; y < yb; y++) for (int x = xa; x < xb; x++) {
        float u = (x + .5f - p->mx) / rx, v = (y + .5f - cy) / ry, d = sqrtf(u * u + v * v), cov = (1 - d) * fminf(rx, ry) + .5f;
        if (cov <= 0) continue;
        if (cov > 1) cov = 1;
        float t = (y + .5f - (cy - ry)) / (2 * ry);
        uint16_t c = mix16(rgb(0x3A, 0x10, 0x16), rgb(0x1A, 0x05, 0x08), t);
        if (o > .15f && y + .5f < top + th) c = mix16(rgb(228, 222, 210), rgb(200, 190, 178), (y + .5f - top) / th);
        else if (v > .35f && fabsf(u) < .62f) c = rgb(176, 72, 84);
        uint16_t *q = out + (y - y0) * stride + (x - x0);
        *q = out16(cov >= 1 ? c : mix16(out16(*q, swap), c, cov), swap);   // swapping twice gives the pixel back as it was
    }
}

void altheon_photo_render(const altheon_photo_t *p, const altheon_photo_pose_t *pose, int x0, int y0, int x1, int y1,
                          uint16_t *out, int stride, int radius, bool swap) {
    if (!p || !p->px) return;
    x0 = clampi(x0, 0, PW); x1 = clampi(x1, 0, PW); y0 = clampi(y0, 0, PH); y1 = clampi(y1, 0, PH);
    if (x1 <= x0 || y1 <= y0) return;
    for (int y = y0; y < y1; y++) {                       // the plain picture, with rounded corners
        int inset = 0;
        if (y < radius) { float d = radius - y - .5f; inset = (int)ceilf(radius - sqrtf(fmaxf(0, radius * radius - d * d))); }
        else if (y >= PH - radius) { float d = y - (PH - radius) + .5f; inset = (int)ceilf(radius - sqrtf(fmaxf(0, radius * radius - d * d))); }
        int a = x0 > inset ? x0 : inset, b = x1 < PW - inset ? x1 : PW - inset;
        const uint16_t *s = p->px + y * PW;
        uint16_t *d = out + (y - y0) * stride - x0;
        if (!swap) { if (b > a) memcpy(d + a, s + a, (size_t)(b - a) * 2); }
        else for (int x = a; x < b; x++) d[x] = out16(s[x], true);
    }
    if (!p->face || !pose) return;
    // blinking: the lid comes down to the lower lid
    for (int e = 0; e < 2; e++) {
        float bl = pose->blink[e];
        if (bl < .02f) continue;
        if (bl > .96f) bl = .96f;
        box_t b = eye_box(p, e);
        int ex0 = clampi(b.x0, x0, x1), ex1 = clampi(b.x1, x0, x1), ey0 = clampi(b.y0, y0, y1), ey1 = clampi(b.y1, y0, y1);
        float w = p->eye[e].w, L = p->eye[e].L, cx = p->eye[e].cx;
        for (int y = ey0; y < ey1; y++) {
            float t = L - (y + .5f);
            float wy = edge(y, b.y0, b.y1), g = 0;
            if (t > 0) g = expf(-t * t / (.32f * w * w)) * wy;
            for (int x = ex0; x < ex1; x++) {
                float u = (x + .5f - cx) / w, k = bl * g * expf(-u * u / .4f) * edge(x, b.x0, b.x1);
                if (t <= 0 || k < .005f) continue;
                float sy = L - t / (1 - k);
                out[(y - y0) * stride + (x - x0)] = out16(bilinear(p, x + .5f, sy), swap);
            }
        }
    }
    // the mouth: chin and lower lip drop, the upper lip lifts a little, the corners pull in (oo) or out (ee)
    float o = pose->open < 0 ? 0 : pose->open > 1 ? 1 : pose->open, r = pose->round;
    if (o > .02f || fabsf(r) > .03f) {
        box_t b = mouth_box(p);
        int mx0 = clampi(b.x0, x0, x1), mx1 = clampi(b.x1, x0, x1), my0 = clampi(b.y0, y0, y1), my1 = clampi(b.y1, y0, y1);
        if (mx1 > mx0 && my1 > my0) {
            float W = p->mw;
            static float gx[PW], ax[PW], by[PH], fy[PH], fu[PH];     // only ever called from the screen task
            for (int x = mx0; x < mx1; x++) { float dx = (x + .5f - p->mx) / W, wx = edge(x, b.x0, b.x1); gx[x] = expf(-dx * dx / .55f) * wx; ax[x] = -(x + .5f - p->mx) * expf(-dx * dx / .9f) * wx; }
            for (int y = my0; y < my1; y++) { float dy = (y + .5f - p->my) / W, wy = edge(y, b.y0, b.y1); by[y] = expf(-dy * dy / .35f) * wy; fy[y] = dy >= 0 ? expf(-dy * dy / .9f) * wy : 0; fu[y] = dy < 0 ? expf(-dy * dy / .12f) * wy : 0; }
            for (int y = my0; y < my1; y++) for (int x = mx0; x < mx1; x++) {
                float vy = o * .36f * W * fy[y] * gx[x] - o * .07f * W * fu[y] * gx[x], vx = r * .32f * ax[x] * by[y];
                out[(y - y0) * stride + (x - x0)] = out16(bilinear(p, x + .5f - vx, y + .5f - vy), swap);
            }
            if (o > .02f) inner(p, o, r, x0, y0, x1, y1, out, stride, swap);
        }
    }
}
