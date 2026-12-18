// altheon_face.h — the agents' faces: two eyes of light and a mouth (private to altheon_ui).
#pragma once
#include <stdint.h>
#include "lvgl.h"
#include "altheon_ui.h"
lv_obj_t *altheon_face_create(lv_obj_t *parent);
void altheon_face_skin(const char *skin, lv_color_t c);   // which agent
void altheon_face_mode(int status);                       // altheon_ui_status_t
void altheon_face_feel(int feeling);                      // altheon_ui_feeling_t
void altheon_face_level(float level);                     // any task: loudness 0..1 of what is being said
void altheon_face_tick(uint32_t now_ms);
void altheon_face_photo_changed(void);                     // any task: a photo was saved or removed
