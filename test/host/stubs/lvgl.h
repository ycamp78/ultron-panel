#pragma once
#include <stdint.h>
#include <stdbool.h>
typedef struct _lv_obj_t lv_obj_t; typedef struct _lv_event_t lv_event_t; typedef struct _lv_disp_t lv_disp_t;
typedef struct _lv_timer_t lv_timer_t; typedef struct { int dummy; } lv_font_t; typedef lv_disp_t lv_display_t;
typedef struct { uint16_t full; } lv_color_t; typedef int16_t lv_coord_t; typedef uint8_t lv_opa_t;
typedef void (*lv_event_cb_t)(lv_event_t*);
typedef void (*lv_timer_cb_t)(lv_timer_t*);
enum { LV_ALIGN_CENTER, LV_ALIGN_TOP_MID, LV_ALIGN_BOTTOM_MID, LV_ALIGN_TOP_LEFT, LV_ALIGN_TOP_RIGHT, LV_ALIGN_BOTTOM_LEFT, LV_ALIGN_BOTTOM_RIGHT, LV_ALIGN_LEFT_MID, LV_ALIGN_RIGHT_MID };
enum { LV_EVENT_ALL, LV_EVENT_CLICKED, LV_EVENT_VALUE_CHANGED, LV_EVENT_PRESSED, LV_EVENT_SHORT_CLICKED, LV_EVENT_LONG_PRESSED };
enum { LV_LABEL_LONG_WRAP, LV_LABEL_LONG_DOT };
enum { LV_OBJ_FLAG_HIDDEN=1, LV_OBJ_FLAG_CLICKABLE=2, LV_OBJ_FLAG_SCROLLABLE=16 };
enum { LV_PART_MAIN=0, LV_PART_INDICATOR=0x20000, LV_PART_KNOB=0x30000 };
enum { LV_TEXT_ALIGN_CENTER=2, LV_TEXT_ALIGN_LEFT=1 };
#define LV_RADIUS_CIRCLE 0x7FFF
#define LV_OPA_COVER 255
#define LV_OPA_TRANSP 0
#define LV_SIZE_CONTENT 2001
#define LV_PCT(x) (x)
#define LV_STATE_DEFAULT 0
lv_color_t lv_color_hex(uint32_t); lv_obj_t *lv_scr_act(void); lv_obj_t *lv_obj_create(lv_obj_t*); lv_obj_t *lv_label_create(lv_obj_t*);
lv_obj_t *lv_arc_create(lv_obj_t*); lv_obj_t *lv_btn_create(lv_obj_t*); lv_obj_t *lv_qrcode_create(lv_obj_t*,lv_coord_t,lv_color_t,lv_color_t);
lv_obj_t *lv_event_get_target(lv_event_t*); void *lv_event_get_user_data(lv_event_t*);
lv_timer_t *lv_timer_create(lv_timer_cb_t,uint32_t,void*);
extern const lv_font_t lv_font_montserrat_14, lv_font_montserrat_16, lv_font_montserrat_20, lv_font_montserrat_24, lv_font_montserrat_28, lv_font_montserrat_32, lv_font_montserrat_48;
bool lvgl_port_lock(uint32_t); void lvgl_port_unlock(void);
// image + animation subset (living avatars)
#define LV_COLOR_16_SWAP 0
enum { LV_IMG_CF_TRUE_COLOR = 4 };
#define LV_OPA_50 127
#define LV_ANIM_REPEAT_INFINITE 0xFFFF
typedef struct { struct { uint32_t cf:5, always_zero:3, reserved:2, w:11, h:11; } header; uint32_t data_size; const uint8_t *data; } lv_img_dsc_t;
typedef void (*lv_anim_exec_xcb_t)(void *, int32_t);
typedef struct { void *var; lv_anim_exec_xcb_t cb; int32_t a, b; uint32_t t; } lv_anim_t;
typedef int32_t (*lv_anim_path_cb_t)(const lv_anim_t *);
int32_t lv_anim_path_ease_in_out(const lv_anim_t *);
void lv_anim_init(lv_anim_t*); void lv_anim_set_var(lv_anim_t*, void*); void lv_anim_set_exec_cb(lv_anim_t*, lv_anim_exec_xcb_t);
void lv_anim_set_values(lv_anim_t*, int32_t, int32_t); void lv_anim_set_time(lv_anim_t*, uint32_t); void lv_anim_set_playback_time(lv_anim_t*, uint32_t);
void lv_anim_set_repeat_count(lv_anim_t*, uint16_t); void lv_anim_set_path_cb(lv_anim_t*, lv_anim_path_cb_t); void *lv_anim_start(const lv_anim_t*);
lv_obj_t *lv_img_create(lv_obj_t*); void lv_img_set_src(lv_obj_t*, const void*); void lv_img_set_zoom(lv_obj_t*, uint16_t);
void lv_img_cache_invalidate_src(const void*); void lv_obj_center(lv_obj_t*); uint32_t lv_tick_get(void);
// devices strip (LVGL 8.3 names)
enum { LV_FLEX_FLOW_ROW }; enum { LV_DIR_HOR = 3 }; enum { LV_SCROLLBAR_MODE_OFF };
#define LV_OPA_80 204
#define LV_SYMBOL_CHARGE "\xef\x83\xa7"
#define LV_SYMBOL_EYE_OPEN "\xef\x81\xae"
#define LV_SYMBOL_POWER "\xef\x80\x91"
#define LV_SYMBOL_AUDIO "\xef\x80\x81"
#define LV_SYMBOL_BLUETOOTH "\xef\x8a\x93"
#define LV_SYMBOL_WIFI "\xef\x87\xab"
#define LV_SYMBOL_PLUS "\xef\x81\xa7"
#define LV_SYMBOL_MINUS "\xef\x81\xa8"
void lv_obj_set_flex_flow(lv_obj_t*, int); void lv_obj_set_style_pad_column(lv_obj_t*, lv_coord_t, int);
void lv_obj_set_scroll_dir(lv_obj_t*, int); void lv_obj_set_scrollbar_mode(lv_obj_t*, int);
void lv_obj_clean(lv_obj_t*); void lv_obj_move_background(lv_obj_t*); void lv_obj_move_foreground(lv_obj_t*);
void lv_obj_set_style_bg_img_src(lv_obj_t*, const void*, int); lv_obj_t *lv_obj_get_screen(const lv_obj_t*);

// Wi-Fi screen (altheon_ui_wifi.c)
typedef int lv_event_code_t; typedef int lv_res_t;
#define LV_RES_OK 1
#define LV_EVENT_READY 34
#define LV_PART_ITEMS 0x050000
#define LV_STATE_CHECKED 1
#define LV_STATE_PRESSED 32
#define LV_SYMBOL_EYE_CLOSE "\xEF\x81\xB0"
lv_color_t lv_color_black(void); lv_color_t lv_color_white(void);
lv_res_t lv_qrcode_update(lv_obj_t *qr, const void *data, uint32_t len);
#define LV_FLEX_FLOW_COLUMN 1
#define LV_DIR_VER 12
#define LV_SYMBOL_REFRESH "\xEF\x80\xA1"
#define LV_SYMBOL_LEFT "\xEF\x81\x93"
#define LV_SYMBOL_OK "\xEF\x80\x8C"
// Ring display (altheon_ring.c)
typedef struct { lv_coord_t x1, y1, x2, y2; } lv_area_t; typedef struct { lv_coord_t x, y; } lv_point_t;
typedef struct _lv_draw_ctx_t { void *buf; lv_area_t *buf_area; const lv_area_t *clip_area; } lv_draw_ctx_t;
struct _lv_obj_t { lv_area_t coords; };
typedef struct { lv_color_t color; lv_coord_t width; lv_opa_t opa; uint8_t round_start, round_end; } lv_draw_line_dsc_t; typedef lv_draw_line_dsc_t lv_draw_arc_dsc_t;
#define LV_OPA_40 102
#define LV_EVENT_DRAW_MAIN 40
lv_draw_ctx_t *lv_event_get_draw_ctx(lv_event_t *e); void lv_obj_get_coords(const lv_obj_t *o, lv_area_t *a);
void lv_draw_arc_dsc_init(lv_draw_arc_dsc_t *d); void lv_draw_line_dsc_init(lv_draw_line_dsc_t *d);
void lv_draw_arc(lv_draw_ctx_t *c, const lv_draw_arc_dsc_t *d, const lv_point_t *p, uint16_t r, uint16_t a, uint16_t b);
void lv_draw_line(lv_draw_ctx_t *c, const lv_draw_line_dsc_t *d, const lv_point_t *p, const lv_point_t *q);
lv_color_t lv_color_mix(lv_color_t a, lv_color_t b, uint8_t m);
void lv_draw_wait_for_finish(lv_draw_ctx_t *c); bool _lv_area_intersect(lv_area_t *r, const lv_area_t *a, const lv_area_t *b);
lv_coord_t lv_area_get_width(const lv_area_t *a); void lv_obj_invalidate_area(const lv_obj_t *o, const lv_area_t *a); lv_color_t lv_color_darken(lv_color_t c, lv_opa_t l);
typedef union { struct { uint8_t blue, green, red, alpha; } ch; uint32_t full; } lv_color32_t;
uint32_t lv_color_to32(lv_color_t c); lv_color_t lv_color_make(uint8_t r, uint8_t g, uint8_t b);
#ifndef LV_CLAMP
#define LV_CLAMP(a, v, b) ((v) < (a) ? (a) : (v) > (b) ? (b) : (v))
#endif
#ifndef LV_MAX
#define LV_MAX(a, b) ((a) > (b) ? (a) : (b))
#define LV_MIN(a, b) ((a) < (b) ? (a) : (b))
#endif

// Control panel (altheon_ui_panel.c)
#define LV_SYMBOL_CLOSE "\xEF\x80\x8D"
#define LV_EVENT_RELEASED 8
lv_obj_t *lv_slider_create(lv_obj_t *p); int32_t lv_slider_get_value(const lv_obj_t *o);
#define LV_ANIM_OFF 0
