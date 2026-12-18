// Host test of the panel's photo renderer: reads a photo file made by Altheon for Windows and writes pictures for each pose.
//   gcc -O2 -I ../../components/altheon_photo/include photo_render_test.c ../../components/altheon_photo/altheon_photo_warp.c -lm -o t && ./t panel.bin outdir
#include "altheon_photo.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static void ppm(const char *dir, const char *name, const uint16_t *o, int w, int h) {
    char p[256]; snprintf(p, sizeof p, "%s/%s.ppm", dir, name);
    FILE *f = fopen(p, "wb"); fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++) { uint16_t v = o[i]; fputc(((v >> 11) & 31) * 255 / 31, f); fputc(((v >> 5) & 63) * 255 / 63, f); fputc((v & 31) * 255 / 31, f); }
    fclose(f);
}
int main(int argc, char **argv) {
    if (argc < 3) return 2;
    FILE *f = fopen(argv[1], "rb"); if (!f) return 3;
    static uint8_t buf[ALTHEON_PHOTO_BYTES + 8]; size_t n = fread(buf, 1, sizeof buf, f); fclose(f);
    altheon_photo_t p;
    if (!altheon_photo_parse(buf, n, &p)) { puts("parse FAILED"); return 1; }
    printf("face=%d mouth=(%d,%d,%d) eye0=(%d,%d,%d) eye1=(%d,%d,%d)\n", p.face, p.mx, p.my, p.mw, p.eye[0].cx, p.eye[0].L, p.eye[0].w, p.eye[1].cx, p.eye[1].L, p.eye[1].w);
    // wrong sizes and junk must be refused
    altheon_photo_t q; uint8_t bad[ALTHEON_PHOTO_BYTES]; memcpy(bad, buf, sizeof bad);
    if (altheon_photo_parse(buf, n - 1, &q)) { puts("short file accepted"); return 1; }
    bad[0] = 'X'; if (altheon_photo_parse(bad, sizeof bad, &q)) { puts("bad magic accepted"); return 1; }
    memcpy(bad, buf, sizeof bad); bad[14] = 0; bad[15] = 0; altheon_photo_t z; if (!altheon_photo_parse(bad, sizeof bad, &z) || z.face) { puts("nonsense face not dropped"); return 1; } altheon_photo_free(&z);
    static uint16_t out[ALTHEON_PHOTO_W * ALTHEON_PHOTO_H];
    struct { const char *name; altheon_photo_pose_t pose; } poses[] = {
        { "rest", { 0, 0, { 0, 0 } } }, { "open", { .8f, 0, { 0, 0 } } }, { "oo", { .5f, .6f, { 0, 0 } } }, { "ee", { .35f, -.3f, { 0, 0 } } }, { "blink", { 0, 0, { .95f, .95f } } }, { "wink", { 0, 0, { 0, .95f } } },
    };
    for (unsigned i = 0; i < sizeof poses / sizeof poses[0]; i++) {
        memset(out, 0, sizeof out);
        altheon_photo_render(&p, &poses[i].pose, 0, 0, ALTHEON_PHOTO_W, ALTHEON_PHOTO_H, out, ALTHEON_PHOTO_W, 26, false);
        ppm(argv[2], poses[i].name, out, ALTHEON_PHOTO_W, ALTHEON_PHOTO_H);
    }
    // a piece of the picture (what the screen asks for after a small change) must equal the same piece of the whole
    static uint16_t whole[ALTHEON_PHOTO_W * ALTHEON_PHOTO_H], part[100 * 60];
    altheon_photo_pose_t pp = { .7f, .2f, { .5f, 0 } };
    altheon_photo_render(&p, &pp, 0, 0, ALTHEON_PHOTO_W, ALTHEON_PHOTO_H, whole, ALTHEON_PHOTO_W, 26, false);
    int px = p.mx - 50, py = p.my - 20; memset(part, 0, sizeof part);
    altheon_photo_render(&p, &pp, px, py, px + 100, py + 60, part, 100, 26, false);
    for (int y = 0; y < 60; y++) for (int x = 0; x < 100; x++) if (part[y * 100 + x] != whole[(py + y) * ALTHEON_PHOTO_W + px + x]) { printf("piece differs at %d,%d\n", x, y); return 1; }
    // swapped output is the same picture with the bytes of each pixel exchanged
    static uint16_t sw[ALTHEON_PHOTO_W * ALTHEON_PHOTO_H];
    altheon_photo_render(&p, &pp, 0, 0, ALTHEON_PHOTO_W, ALTHEON_PHOTO_H, sw, ALTHEON_PHOTO_W, 26, true);
    for (int i = 0; i < ALTHEON_PHOTO_W * ALTHEON_PHOTO_H; i++) { uint16_t a = whole[i], b = (uint16_t)((sw[i] << 8) | (sw[i] >> 8)); if (a != b && whole[i] != 0) { printf("swap differs at %d\n", i); return 1; } }
    clock_t t0 = clock(); for (int i = 0; i < 200; i++) altheon_photo_render(&p, &pp, 0, p.my - 2 * p.mw, ALTHEON_PHOTO_W, p.my + 2 * p.mw, whole, ALTHEON_PHOTO_W, 26, false);
    printf("mouth strip: %.2f ms per frame on this computer\n", (double)(clock() - t0) / CLOCKS_PER_SEC * 1000 / 200);
    puts("photo render OK");
    altheon_photo_free(&p);
    return 0;
}
