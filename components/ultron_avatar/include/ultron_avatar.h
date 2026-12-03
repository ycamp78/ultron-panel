// ultron_avatar.h — living avatars: each character's animated face + extra skins.
//
// Art: original designs (Sentinel, Companion, Portrait, Lumen, Vector, Oracle)
// plus three skins any character can wear (Orb, Wireframe, Holo grid), drawn
// in that character's colour. Frames come from the "avatars" flash partition
// (avatars.bin, written by `idf.py flash`): per skin, 5 JPEGs at 240x240 —
//   0 eyes open, 1 blink, 2..4 mouth open small/medium/wide.
// They are decoded once into PSRAM when the skin changes; animation is then
// just swapping frames (blink every few seconds, mouth follows the speaker
// level) plus a slow "breathing" zoom.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define ULTRON_AVATAR_SIZE    240
#define ULTRON_AVATAR_FRAMES  5

typedef struct { const char *key, *name, *owner; } ultron_skin_info_t;   // owner NULL = any character, tinted
extern const ultron_skin_info_t ULTRON_SKINS[];   // terminated by {NULL}

// --- pure helpers (unit-tested on PC) ---------------------------------------
const char *ultron_avatar_default_skin(const char *character);     // "bob" -> "portrait"
const char *ultron_avatar_skin_lookup(const char *words);          // "Holo grid", "wireframe" -> key, else NULL
// Locate one JPEG frame in the pack. who = character id ("ultron"...), used for
// tinted skins. Returns 0 and sets jpg/len, or -1.
int ultron_avatar_pack_find(const uint8_t *pack, size_t pack_len, const char *skin,
                            const char *who, int frame, const uint8_t **jpg, size_t *len);
// Which frame to show: level = speaker loudness 0..1, blinking = in a blink.
int ultron_avatar_pick_frame(float level, bool blinking);
// Blink scheduler: returns true while a blink is on screen. now_ms monotonic.
bool ultron_avatar_blink(uint32_t now_ms, uint32_t *next_blink_ms, uint32_t *blink_end_ms, uint32_t rnd);

// --- device (LVGL task only, except set_level) ------------------------------
#ifndef ULTRON_AVATAR_NO_LVGL
#include "lvgl.h"
// Create the avatar image inside parent (tap/long-press events go to parent).
// Returns false if the avatars partition is missing (keep the plain orb).
bool ultron_avatar_create(lv_obj_t *parent);
// Decode a skin for a character. Falls back to the character's own skin.
bool ultron_avatar_load(const char *skin, const char *who);
void ultron_avatar_tick(uint32_t now_ms);          // call every ~30 ms
#endif
void ultron_avatar_set_level(float level);         // any task (speaker loudness)

#ifdef __cplusplus
}
#endif
