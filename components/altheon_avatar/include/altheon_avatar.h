// altheon_avatar.h — living avatars: each character's animated face + extra skins.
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

#define ALTHEON_AVATAR_SIZE    240
#define ALTHEON_AVATAR_FRAMES  5

typedef struct { const char *key, *name, *owner; } altheon_skin_info_t;   // owner NULL = any character, tinted
extern const altheon_skin_info_t ALTHEON_SKINS[];   // terminated by {NULL}

// --- pure helpers (unit-tested on PC) ---------------------------------------
// Emotions on the living video: a short clip of the character laughing, sad,
// concerned, sarcastic or flirty (skins live_laugh / live_sad / live_worry / live_smirk / live_flirt).
typedef enum { ALTHEON_EMO_NONE = 0, ALTHEON_EMO_LAUGH, ALTHEON_EMO_SAD, ALTHEON_EMO_WORRY,
               ALTHEON_EMO_SMIRK, ALTHEON_EMO_FLIRT, ALTHEON_EMO_MAX } altheon_emotion_t;
const char *altheon_emotion_skin(altheon_emotion_t e);           // "live_laugh"... or NULL
// Reads an emotion from a reply: a leading tag the AI adds ([laugh], [sad],
// [concerned], [sarcastic]), else clear signs in the text (haha, 😂, 😢).
// *rest points past the tag (the words to speak).
altheon_emotion_t altheon_emotion_take(const char *text, const char **rest);

const char *altheon_avatar_default_skin(const char *character);     // "bob" -> "portrait"
const char *altheon_avatar_skin_lookup(const char *words);          // "Holo grid", "wireframe" -> key, else NULL
// Locate one JPEG frame in the pack. who = character id ("altheon"...), used for
// tinted skins. Returns 0 and sets jpg/len, or -1.
int altheon_avatar_pack_find(const uint8_t *pack, size_t pack_len, const char *skin,
                            const char *who, int frame, const uint8_t **jpg, size_t *len);
// Living video: a character's "live_idle" (listening) and "live_talk" (speaking)
// clips, ALTHEON_AVATAR_LIVE_FPS frames a second. Number of frames in a clip, 0 if none.
#define ALTHEON_AVATAR_LIVE_FPS 10
int altheon_avatar_clip_len(const uint8_t *pack, size_t pack_len, const char *clip, const char *who);
// Which clip/frame to show next: talking = the speaker has been loud in the last
// moments. Returns the next frame index in *clip_talk/*frame (loops each clip).
void altheon_avatar_live_step(bool talking, int idle_len, int talk_len, bool *clip_talk, int *frame);
// Home backdrop: a blurred, people-free picture of your home from one of your
// cameras fills the screen behind the avatar, and the edge of the face melts
// into it. ring_alpha: 255 inside r_in, fading to 0 at r_out (size x size).
void altheon_avatar_ring_alpha(uint8_t *alpha, int size, int r_in, int r_out);
// out = fg where alpha 255, bg where 0, mixed between (RGB565, n pixels; swap =
// bytes are swapped as LVGL expects with LV_COLOR_16_SWAP).
void altheon_avatar_feather565(uint16_t *fg, const uint16_t *bg, const uint8_t *alpha, int n, int swap);
// Darken an RGB565 picture (k 0..256) so text on top stays readable.
void altheon_avatar_dim565(uint16_t *px, int n, int k, int swap);
// Lip sync: open[i] = how open the mouth is in talking frame i (0..255, from the
// pack's "live_mouth" entry). Picks the next frame near cur whose mouth best
// matches the voice level now (0..1), moving forward through the clip.
int altheon_avatar_lip_pick(const uint8_t *open, int n, int cur, float level);
// Which frame to show: level = speaker loudness 0..1, blinking = in a blink.
int altheon_avatar_pick_frame(float level, bool blinking);
// Blink scheduler: returns true while a blink is on screen. now_ms monotonic.
bool altheon_avatar_blink(uint32_t now_ms, uint32_t *next_blink_ms, uint32_t *blink_end_ms, uint32_t rnd);

// --- device (LVGL task only, except set_level) ------------------------------
#ifndef ALTHEON_AVATAR_NO_LVGL
#include "lvgl.h"
// Create the avatar image inside parent (tap/long-press events go to parent).
// Returns false if the avatars partition is missing (keep the plain orb).
bool altheon_avatar_create(lv_obj_t *parent);
// Decode a skin for a character. Falls back to the character's own skin.
bool altheon_avatar_load(const char *skin, const char *who);
void altheon_avatar_tick(uint32_t now_ms);          // call every ~30 ms
// Set the home backdrop from a JPEG (any size, shown 480x480 behind everything);
// NULL = back to plain. avatar_x/y = where the avatar sits on screen.
bool altheon_avatar_set_backdrop(const uint8_t *jpg, size_t len, int avatar_x, int avatar_y);
#endif
void altheon_avatar_set_level(float level);         // any task (speaker loudness)
// Play the character's emotion clip once (if it has one), then carry on as before.
void altheon_avatar_react(altheon_emotion_t e);     // any task
// Two characters talking to each other: the speaking face turns toward a small
// bubble of the other one at the left edge (skin live_turn). NULL ends it. Any task.
void altheon_avatar_duet(const char *partner);

#ifdef __cplusplus
}
#endif
