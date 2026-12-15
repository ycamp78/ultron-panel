// altheon_ring.h — the ring display (private to altheon_ui).
#pragma once
#include <stdint.h>
#include "lvgl.h"
#include "altheon_ui.h"      // altheon_ui_status_t = the ring's modes
#define ALTHEON_RING_SIZE 268
lv_obj_t *altheon_ring_create(lv_obj_t *parent);
void altheon_ring_color(lv_color_t c);
void altheon_ring_mode(int status);
void altheon_ring_level(float level);      // any task: loudness 0..1 of what is being said
void altheon_ring_tick(uint32_t now_ms);
