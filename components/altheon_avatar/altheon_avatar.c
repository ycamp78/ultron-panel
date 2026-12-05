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
// Living video: frames decoded one at a time into s_buf[0]/s_buf[1] (double buffer).
static bool s_live; static char s_who[9];
static int s_idle_len, s_talk_len, s_lframe, s_lback; static bool s_ltalk;
static uint32_t s_lnext, s_loud_until;
static const uint8_t *s_mouth; static int s_mouth_n;      // lip sync table for the talking clip
// Home backdrop (480x480 RGB565) and the part of it behind the avatar.
#define BD 480
static uint16_t *s_bd, *s_bd_av; static uint8_t *s_ring; static lv_img_dsc_t s_bd_dsc;
static char s_skin[13];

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

static bool decode(const char *skin, const char *who, int frame, uint16_t *dst) {
    const uint8_t *jpg; size_t len;
    if (altheon_avatar_pack_find(s_pack, s_pack_len, skin, who, frame, &jpg, &len)) return false;
    esp_jpeg_image_cfg_t cfg = {
        .indata = (uint8_t *)jpg, .indata_size = len, .outbuf = (uint8_t *)dst, .outbuf_size = PX * 2,
        .out_format = JPEG_IMAGE_FORMAT_RGB565, .out_scale = JPEG_IMAGE_SCALE_0,
        .flags = { .swap_color_bytes = LV_COLOR_16_SWAP },
    };
    esp_jpeg_image_output_t o;
    if (esp_jpeg_decode(&cfg, &o) != ESP_OK || o.width != ALTHEON_AVATAR_SIZE) return false;
    if (s_bd_av && s_ring) altheon_avatar_feather565(dst, s_bd_av, s_ring, PX, LV_COLOR_16_SWAP);  // melt into the home
    return true;
}

// Duet: the other character in a bubble at the left edge; this face turns toward it.
static char s_partner_req[9], s_partner[9]; static atomic_int s_partner_gen; static int s_partner_seen;
static lv_obj_t *s_bub; static uint16_t *s_bub_buf; static lv_img_dsc_t s_bub_dsc;
static int s_turn_len, s_turn_frame;
void altheon_avatar_duet(const char *partner) {
    snprintf(s_partner_req, sizeof s_partner_req, "%s", partner ? partner : "");
    atomic_fetch_add(&s_partner_gen, 1);
}
static void duet_apply(void) {                  // LVGL task only
    snprintf(s_partner, sizeof s_partner, "%s", s_partner_req);
    if (!s_partner[0] || !strcmp(s_partner, s_who)) { if (s_bub) lv_obj_add_flag(s_bub, LV_OBJ_FLAG_HIDDEN); s_partner[0] = 0; return; }
    if (!s_bub_buf) s_bub_buf = heap_caps_malloc(PX * 2, MALLOC_CAP_SPIRAM);
    if (!s_bub_buf) return;
    static const char *const SRC[] = { "live_idle", "live_talk", "real" };
    bool ok = false;
    for (int i = 0; i < 3 && !ok; i++) ok = decode(SRC[i], s_partner, 0, s_bub_buf);
    if (!ok) return;
    if (!s_bub) {
        s_bub = lv_img_create(lv_obj_get_parent(s_img));
        s_bub_dsc.header.cf = LV_IMG_CF_TRUE_COLOR; s_bub_dsc.header.w = ALTHEON_AVATAR_SIZE; s_bub_dsc.header.h = ALTHEON_AVATAR_SIZE;
        s_bub_dsc.data_size = PX * 2; s_bub_dsc.data = (const uint8_t *)s_bub_buf;
        lv_obj_clear_flag(s_bub, LV_OBJ_FLAG_CLICKABLE);
        lv_img_set_zoom(s_bub, 120);                             // ~47%: a small face
        lv_obj_set_style_radius(s_bub, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_clip_corner(s_bub, true, 0);
        lv_obj_set_style_border_width(s_bub, 3, 0);
        lv_obj_set_style_border_color(s_bub, lv_color_hex(0xC9A227), 0);
    }
    lv_img_set_src(s_bub, &s_bub_dsc);
    lv_obj_align(s_bub, LV_ALIGN_LEFT_MID, -40, -60);
    lv_obj_clear_flag(s_bub, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_bub);
}

static atomic_int s_emo_req;                  // emotion asked for (any task)
static const char *s_emo_skin; static int s_emo_len, s_emo_frame;

void altheon_avatar_react(altheon_emotion_t e) { atomic_store(&s_emo_req, (int)e); }

bool altheon_avatar_load(const char *skin, const char *who) {
    if (!s_pack || !s_img) return false;
    s_live = false; s_emo_skin = NULL;
    atomic_fetch_add(&s_partner_gen, 1);         // re-check the duet for the new face
    snprintf(s_skin, sizeof s_skin, "%s", skin ? skin : "");
    if (who && who != s_who) snprintf(s_who, sizeof s_who, "%s", who);
    if (!skin || !strcmp(skin, "live")) {                     // real video, if this character has it
        s_idle_len = altheon_avatar_clip_len(s_pack, s_pack_len, "live_idle", who);
        s_talk_len = altheon_avatar_clip_len(s_pack, s_pack_len, "live_talk", who);
        if ((s_idle_len || s_talk_len) && decode(s_idle_len ? "live_idle" : "live_talk", who, 0, s_buf[0])) {
            snprintf(s_who, sizeof s_who, "%s", who ? who : "");
            s_live = true; s_ltalk = !s_idle_len; s_lframe = 0; s_lback = 1; s_lnext = 0;
            size_t ml = 0; s_mouth = NULL; s_mouth_n = 0;
            if (!altheon_avatar_pack_find(s_pack, s_pack_len, "live_mouth", who, 0, &s_mouth, &ml) && (int)ml == s_talk_len) s_mouth_n = (int)ml;
            else s_mouth = NULL;
            lv_img_cache_invalidate_src(NULL); lv_img_set_src(s_img, &s_dsc[0]); s_shown = 0;
            ESP_LOGI(TAG, "%s: living video (%d + %d frames)", s_who, s_idle_len, s_talk_len);
            return true;
        }
        skin = "real";                                       // no video: photo face, then drawn face
    }
    const char *cand[2] = { skin, altheon_avatar_default_skin(who) };
    for (int t = 0; t < 2; t++) {
        int ok = 1;
        for (int f = 0; f < ALTHEON_AVATAR_FRAMES && ok; f++) {
            if (!cand[t] || !decode(cand[t], who, f, s_buf[f])) ok = 0;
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
    if (s_live) {
        if (lv > 0.05f) s_loud_until = now + 450;                // keep talking through short pauses
        if ((int32_t)(now - s_lnext) < 0) return;
        bool talking = (int32_t)(s_loud_until - now) > 0;
        int req = atomic_exchange(&s_emo_req, 0);
        if (req > 0) {                                          // start an emotion clip, if this character has one
            const char *sk = altheon_emotion_skin((altheon_emotion_t)req);
            int len = sk ? altheon_avatar_clip_len(s_pack, s_pack_len, sk, s_who) : 0;
            if (len) { s_emo_skin = sk; s_emo_len = len; s_emo_frame = 0; }
        }
        int gen = atomic_load(&s_partner_gen);
        if (gen != s_partner_seen) { s_partner_seen = gen; duet_apply();
                                     s_turn_len = s_partner[0] ? altheon_avatar_clip_len(s_pack, s_pack_len, "live_turn", s_who) : 0; s_turn_frame = 0; }
        if (s_partner[0] && s_turn_len && !s_emo_skin) {          // facing the other character: talk toward them
            s_lnext = now + 1000 / ALTHEON_AVATAR_LIVE_FPS;
            int f = talking ? (s_turn_frame = (s_turn_frame + 1) % s_turn_len) : (s_turn_len > 3 ? 3 : 0);
            if (decode("live_turn", s_who, f, s_buf[s_lback])) { lv_img_set_src(s_img, &s_dsc[s_lback]); s_shown = s_lback; s_lback ^= 1; }
            return;
        }
        if (s_emo_skin) {                                       // play it once at its own pace, then resume
            s_lnext = now + 1000 / ALTHEON_AVATAR_LIVE_FPS;
            if (decode(s_emo_skin, s_who, s_emo_frame, s_buf[s_lback])) {
                lv_img_set_src(s_img, &s_dsc[s_lback]); s_shown = s_lback; s_lback ^= 1;
            }
            if (++s_emo_frame >= s_emo_len) { s_emo_skin = NULL; s_lframe = 0; }
            return;
        }
        s_lnext = now + 1000 / (talking ? 12 : ALTHEON_AVATAR_LIVE_FPS);       // a little faster while speaking
        if (talking && s_mouth) {                                 // lip sync: the frame whose mouth matches the voice
            if (!s_ltalk) { s_ltalk = true; s_lframe = 0; }
            s_lframe = altheon_avatar_lip_pick(s_mouth, s_mouth_n, s_lframe, lv);
        } else altheon_avatar_live_step(talking, s_idle_len, s_talk_len, &s_ltalk, &s_lframe);
        if (decode(s_ltalk ? "live_talk" : "live_idle", s_who, s_lframe, s_buf[s_lback])) {
            lv_img_set_src(s_img, &s_dsc[s_lback]); s_shown = s_lback; s_lback ^= 1;
        }
        return;
    }
    bool blink = altheon_avatar_blink(now, &s_next_blink, &s_blink_end, esp_random());
    int f = altheon_avatar_pick_frame(lv, blink);
    if (f != s_shown) { lv_img_set_src(s_img, &s_dsc[f]); s_shown = f; }
}

bool altheon_avatar_set_backdrop(const uint8_t *jpg, size_t len, int ax, int ay) {
    if (!s_img) return false;
    lv_obj_t *scr = lv_obj_get_screen(s_img);
    if (!jpg || !len) {                                         // back to plain
        lv_obj_set_style_bg_img_src(scr, NULL, 0);
        heap_caps_free(s_bd_av); s_bd_av = NULL;
    } else {
        if (!s_bd) s_bd = heap_caps_malloc(BD * BD * 2, MALLOC_CAP_SPIRAM);
        if (!s_bd_av) s_bd_av = heap_caps_malloc(PX * 2, MALLOC_CAP_SPIRAM);
        if (!s_ring) { s_ring = heap_caps_malloc(PX, MALLOC_CAP_SPIRAM);
                       if (s_ring) altheon_avatar_ring_alpha(s_ring, ALTHEON_AVATAR_SIZE, 96, 119); }
        if (!s_bd || !s_bd_av || !s_ring) return false;
        esp_jpeg_image_cfg_t cfg = {
            .indata = (uint8_t *)jpg, .indata_size = len, .outbuf = (uint8_t *)s_bd, .outbuf_size = BD * BD * 2,
            .out_format = JPEG_IMAGE_FORMAT_RGB565, .out_scale = JPEG_IMAGE_SCALE_0,
            .flags = { .swap_color_bytes = LV_COLOR_16_SWAP },
        };
        esp_jpeg_image_output_t o;
        if (esp_jpeg_decode(&cfg, &o) != ESP_OK || o.width != BD || o.height != BD) {
            ESP_LOGW(TAG, "backdrop must be a %dx%d JPEG", BD, BD); return false;
        }
        altheon_avatar_dim565(s_bd, BD * BD, 150, LV_COLOR_16_SWAP);          // keep text readable
        for (int y = 0; y < ALTHEON_AVATAR_SIZE; y++) {
            int sy = ay + y; if (sy < 0) sy = 0; if (sy >= BD) sy = BD - 1;
            for (int x = 0; x < ALTHEON_AVATAR_SIZE; x++) {
                int sx = ax + x; if (sx < 0) sx = 0; if (sx >= BD) sx = BD - 1;
                s_bd_av[y * ALTHEON_AVATAR_SIZE + x] = s_bd[sy * BD + sx];
            }
        }
        s_bd_dsc.header.cf = LV_IMG_CF_TRUE_COLOR; s_bd_dsc.header.w = BD; s_bd_dsc.header.h = BD;
        s_bd_dsc.data_size = BD * BD * 2; s_bd_dsc.data = (const uint8_t *)s_bd;
        lv_img_cache_invalidate_src(&s_bd_dsc);
        lv_obj_set_style_bg_img_src(scr, &s_bd_dsc, 0);
        ESP_LOGI(TAG, "home backdrop set");
    }
    char sk[13], w[9]; snprintf(sk, sizeof sk, "%s", s_skin); snprintf(w, sizeof w, "%s", s_who);
    if (w[0]) altheon_avatar_load(sk[0] ? sk : NULL, w);           // redraw the face against it
    return true;
}
