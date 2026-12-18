// altheon_photo.h — a photo for each agent, sent from Altheon for Windows, shown instead of the computed face.
//
// File (little endian), 232x232 picture:  32 byte header, then 232*232 RGB565 pixels.
//   0  "ALTP"   4 version (1)   5 flags (bit0: a face was found)   6 w   8 h
//   10 mouth centre x, 12 y, 14 mouth width (pixels, in the picture)
//   16 eye 0 (left in the picture): centre x, lower lid y, width;  22 eye 1: the same
//   28..31 unused
// The rendering core (altheon_photo_warp.c) has no ESP-IDF in it, so it also runs on a computer.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ALTHEON_PHOTO_W 232
#define ALTHEON_PHOTO_H 232
#define ALTHEON_PHOTO_HDR 32
#define ALTHEON_PHOTO_BYTES (ALTHEON_PHOTO_HDR + ALTHEON_PHOTO_W * ALTHEON_PHOTO_H * 2)

typedef struct {
    bool face;                                  // false: no face known, nothing moves but the picture
    int16_t mx, my, mw;                         // mouth: centre of the lip line, corner to corner
    struct { int16_t cx, L, w; } eye[2];        // eye: centre x, lower lid y, corner to corner
    uint16_t *px;                               // ALTHEON_PHOTO_W * ALTHEON_PHOTO_H, RGB565
} altheon_photo_t;

typedef struct {
    float open;                                 // mouth 0 shut .. 1 wide open
    float round;                                // -1 wide ("ee") .. +1 pursed ("oo")
    float blink[2];                             // 0 open .. 1 shut, per eye
} altheon_photo_pose_t;

// Reads a file image. The picture is copied (to PSRAM on the panel). False if it is not a valid photo file.
bool altheon_photo_parse(const uint8_t *file, size_t n, altheon_photo_t *p);
void altheon_photo_free(altheon_photo_t *p);

// Draws columns x0..x1-1 and rows y0..y1-1 of the picture, moved as the pose says, into out
// (out[0] is the pixel at x0,y0; stride in pixels). radius rounds the corners (pixels outside are left alone).
// swap: write the bytes of each pixel in the other order (LVGL's LV_COLOR_16_SWAP).
void altheon_photo_render(const altheon_photo_t *p, const altheon_photo_pose_t *pose, int x0, int y0, int x1, int y1,
                          uint16_t *out, int stride, int radius, bool swap);
// The parts that can move, so only those need drawing again: mouth, eye 0, eye 1.
void altheon_photo_boxes(const altheon_photo_t *p, int box[3][4]);

// Storage and the upload server (panel only).
typedef void (*altheon_photo_cb_t)(void);
void altheon_photo_start(altheon_photo_cb_t changed);        // mounts the storage, serves uploads on port 8081 once Wi-Fi is up
bool altheon_photo_load(const char *key, altheon_photo_t *p);

#ifdef __cplusplus
}
#endif
