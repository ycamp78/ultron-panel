// altheon_avatar.c — LVGL side: decode frames to PSRAM, animate.
#include "altheon_avatar.h"
#include <string.h>
#include <stdatomic.h>
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_partition.h"
#include "esp_random.h"
#include "jpeg_decoder.h"

#define TAG "altheon_avatar"
#define PX  (ALTHEON_AVATAR_SIZE * ALTHEON_AVATAR_SIZE)

static const uint8_t *s_pack; static size_t s_pack_len;
static esp_partition_mmap_handle_t s_map;
static lv_obj_t *s_img;
static uint16_t *s_buf[ALTHEON_AVATAR_FRAMES];             // RGB565 frames in PSRAM
static lv_img_dsc_t s_dsc[ALTHEON_AVATAR_FRAMES];
static int s_shown = -1;
static uint32_t s_next_blink, s_blink_end;
static atomic_int s_level_milli;                           // speaker level x1000

static void breathe(void *obj, int32_t v) { lv_img_set_zoom(obj, (uint16_t)v); }

bool altheon_avatar_create(lv_obj_t *parent) {
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "avatars");
    const void *ptr = NULL;
    if (!p || esp_partition_mmap(p, 0, p->size, ESP_PARTITION_MMAP_DATA, &ptr, &s_map) != ESP_OK) {
        ESP_LOGW(TAG, "no avatars partition: showing the plain orb"); return false;
    }
    s_pack = ptr; s_pack_len = p->size;
    if (memcmp(s_pack, "UAV1", 4)) { ESP_LOGW(TAG, "avatars partition empty (run idf.py flash)"); s_pack = NULL; return false; }
    for (int i = 0; i < ALTHEON_AVATAR_FRAMES; i++) {
        s_buf[i] = heap_caps_malloc(PX * 2, MALLOC_CAP_SPIRAM);
        if (!s_buf[i]) { ESP_LOGE(TAG, "no PSRAM for frames"); s_pack = NULL; return false; }
        s_dsc[i].header.cf = LV_IMG_CF_TRUE_COLOR;
        s_dsc[i].header.w = ALTHEON_AVATAR_SIZE; s_dsc[i].header.h = ALTHEON_AVATAR_SIZE;
        s_dsc[i].data_size = PX * 2; s_dsc[i].data = (const uint8_t *)s_buf[i];
    }
    s_img = lv_img_create(parent);
    lv_obj_center(s_img);
    lv_obj_clear_flag(s_img, LV_OBJ_FLAG_CLICKABLE);       // taps go to the orb (talk / setup)
    lv_anim_t a; lv_anim_init(&a);
    lv_anim_set_var(&a, s_img); lv_anim_set_exec_cb(&a, breathe);
    lv_anim_set_values(&a, 256, 262); lv_anim_set_time(&a, 1800);
    lv_anim_set_playback_time(&a, 1800); lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out); lv_anim_start(&a);
    return true;
}

bool altheon_avatar_load(const char *skin, const char *who) {
    if (!s_pack || !s_img) return false;
    const char *cand[2] = { skin, altheon_avatar_default_skin(who) };
    for (int t = 0; t < 2; t++) {
        int ok = 1;
        for (int f = 0; f < ALTHEON_AVATAR_FRAMES && ok; f++) {
            const uint8_t *jpg; size_t len;
            if (!cand[t] || altheon_avatar_pack_find(s_pack, s_pack_len, cand[t], who, f, &jpg, &len)) { ok = 0; break; }
            esp_jpeg_image_cfg_t cfg = {
                .indata = (uint8_t *)jpg, .indata_size = len,
                .outbuf = (uint8_t *)s_buf[f], .outbuf_size = PX * 2,
                .out_format = JPEG_IMAGE_FORMAT_RGB565, .out_scale = JPEG_IMAGE_SCALE_0,
                .flags = { .swap_color_bytes = LV_COLOR_16_SWAP },
            };
            esp_jpeg_image_output_t o;
            if (esp_jpeg_decode(&cfg, &o) != ESP_OK || o.width != ALTHEON_AVATAR_SIZE) ok = 0;
        }
        if (ok) {
            s_shown = -1; lv_img_cache_invalidate_src(NULL);
            altheon_avatar_tick(lv_tick_get());
            ESP_LOGI(TAG, "%s wears %s", who ? who : "?", cand[t]);
            return true;
        }
    }
    return false;
}

void altheon_avatar_set_level(float lv) {
    int m = (int)(lv * 1000.0f);
    atomic_store(&s_level_milli, m < 0 ? 0 : (m > 1000 ? 1000 : m));
}

void altheon_avatar_tick(uint32_t now) {
    if (!s_img || !s_pack) return;
    float lv = atomic_load(&s_level_milli) / 1000.0f;
    atomic_store(&s_level_milli, (int)(lv * 850.0f));            // decay when speech pauses
    bool blink = altheon_avatar_blink(now, &s_next_blink, &s_blink_end, esp_random());
    int f = altheon_avatar_pick_frame(lv, blink);
    if (f != s_shown) { lv_img_set_src(s_img, &s_dsc[f]); s_shown = f; }
}
