// altheon_bsp.c — Altheon board layer on top of Waveshare's official BSP.
#include "altheon_bsp.h"

#include "esp_log.h"
#include "bsp/esp-bsp.h"          // waveshare/esp32_s3_touch_lcd_4b
#include "esp_codec_dev.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/gpio.h"

#define TAG "altheon_bsp"

static esp_codec_dev_handle_t s_spk, s_mic;

// The speaker amplifier is on only while there is something to play: left on, it
// amplifies power-supply and Wi-Fi noise, and a stuck program keeps buzzing.
#define AMP_IDLE_US 1500000
static SemaphoreHandle_t s_amp_mx; static bool s_amp_on; static int64_t s_last_play;
static void amp_set(bool on) {                        // s_amp_mx held
    if (on == s_amp_on) return;
    // Not bsp_audio_poweramp_enable(): that restarts the panel if one I2C message fails.
    if (esp_io_expander_set_level(bsp_io_expander_init(), BSP_POWER_AMP_IO, on) == ESP_OK) s_amp_on = on;
    if (on) vTaskDelay(pdMS_TO_TICKS(20));            // amplifier start-up
}
static void amp_task(void *arg) {
    (void)arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(500));
        xSemaphoreTake(s_amp_mx, portMAX_DELAY);
        if (s_amp_on && esp_timer_get_time() - s_last_play > AMP_IDLE_US) amp_set(false);
        xSemaphoreGive(s_amp_mx);
    }
}

static esp_err_t audio_setup(void) {
    // One duplex I2S bus for ES8311 (out) and ES7210 (in), Waveshare's pins.
    i2s_std_config_t std = {
        .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(ALTHEON_BSP_AUDIO_SR),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = { .mclk = BSP_I2S_MCLK, .bclk = BSP_I2S_SCLK, .ws = BSP_I2S_LCLK,
                      .dout = BSP_I2S_DOUT, .din = BSP_I2S_DSIN,
                      .invert_flags = { .mclk_inv = false, .bclk_inv = false, .ws_inv = false } },
    };
    esp_err_t e = bsp_audio_init(&std);
    if (e != ESP_OK) { ESP_LOGE(TAG, "I2S init failed: %s", esp_err_to_name(e)); return e; }

    esp_io_expander_set_level(bsp_io_expander_init(), BSP_POWER_AMP_IO, 0);   // the BSP just switched it on: stay silent
    s_amp_mx = xSemaphoreCreateMutex();
    if (!s_amp_mx) return ESP_ERR_NO_MEM;

    s_spk = bsp_audio_codec_speaker_init();
    s_mic = bsp_audio_codec_microphone_init();
    if (!s_spk || !s_mic) { ESP_LOGE(TAG, "codec init failed (spk=%p mic=%p)", s_spk, s_mic); return ESP_FAIL; }

    esp_codec_dev_sample_info_t fs = { .bits_per_sample = 16, .channel = 1,
                                       .channel_mask = 0, .sample_rate = ALTHEON_BSP_AUDIO_SR };
    if (esp_codec_dev_open(s_spk, &fs) != ESP_CODEC_DEV_OK ||
        esp_codec_dev_open(s_mic, &fs) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "codec open failed"); return ESP_FAIL;
    }
    esp_codec_dev_set_out_vol(s_spk, 70);
    esp_codec_dev_set_in_gain(s_mic, 30.0f);          // dB; tune on the bench if too quiet/loud
    xTaskCreate(amp_task, "amp", 3072, NULL, 2, NULL);   // speaker amp: TCA9554 EXIO3
    ESP_LOGI(TAG, "audio ready: ES8311 + ES7210 @ %d Hz", ALTHEON_BSP_AUDIO_SR);
    return ESP_OK;
}

// The two side buttons: BOOT is GPIO0 (pressed = low), PWR comes through the
// TCA9554 expander, pin 4 (pressed = high).
static void (*s_key_cb)(altheon_key_t k);
static void key_task(void *arg) {
    (void)arg;
    int held[2] = { 0, 0 };
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(40));
        uint32_t lv = 0;
        bool down[2] = { gpio_get_level(GPIO_NUM_0) == 0,
                         esp_io_expander_get_level(bsp_io_expander_init(), IO_EXPANDER_PIN_NUM_4, &lv) == ESP_OK && (lv & IO_EXPANDER_PIN_NUM_4) };
        for (int i = 0; i < 2; i++) {
            if (down[i]) { if (held[i] < 1000) held[i]++; continue; }
            if (held[i] >= 2 && held[i] < 50 && s_key_cb) s_key_cb(i ? ALTHEON_KEY_PWR : ALTHEON_KEY_BOOT);   // released after 0.08-2 s
            held[i] = 0;
        }
    }
}
void altheon_bsp_keys(void (*cb)(altheon_key_t k)) {
    bool first = !s_key_cb; s_key_cb = cb;
    if (!first) return;
    gpio_config_t g = { .pin_bit_mask = 1ULL << 0, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE };
    gpio_config(&g);
    esp_io_expander_set_dir(bsp_io_expander_init(), IO_EXPANDER_PIN_NUM_4, IO_EXPANDER_INPUT);
    xTaskCreate(key_task, "keys", 3584, NULL, 3, NULL);
}
// Another device plays our sound (altheon_speaker): it comes out later there, so "busy" lasts longer.
static bool (*volatile s_remote)(const void *pcm, size_t bytes); static volatile bool s_away;
void altheon_bsp_spk_remote(bool (*f)(const void *pcm, size_t bytes)) { s_remote = f; if (!f) s_away = false; }
bool altheon_bsp_spk_busy(void) { return s_last_play && esp_timer_get_time() - s_last_play < (s_away ? 1300000 : 500000); }

// The screen's interrupts stay on the core that starts it: core 1, away from Wi-Fi.
static void display_task(void *arg) {
    void **a = arg;
    *(bool *)a[0] = bsp_display_start() != NULL;
    xSemaphoreGive((SemaphoreHandle_t)a[1]);
    vTaskDelete(NULL);
}
static bool display_start(void) {
    bool ok = false; SemaphoreHandle_t done = xSemaphoreCreateBinary();
    void *a[2] = { &ok, done };
    if (done && xTaskCreatePinnedToCore(display_task, "disp_init", 8192, a, 5, NULL, 1) == pdPASS) xSemaphoreTake(done, portMAX_DELAY);
    else ok = bsp_display_start() != NULL;
    if (done) vSemaphoreDelete(done);
    return ok;
}
esp_err_t altheon_bsp_init(void) {
    esp_err_t e = bsp_i2c_init();                     // shared bus: touch, codecs, expander, PMIC
    if (e != ESP_OK) { ESP_LOGE(TAG, "I2C init failed"); return e; }

    if (!display_start()) {                       // ST7701 + GT911 + LVGL task
        ESP_LOGE(TAG, "display start failed");
        return ESP_FAIL;
    }
    bsp_display_backlight_on();

    e = audio_setup();                                // display still works if audio fails
    ESP_LOGI(TAG, "BSP ready (display + touch + LVGL%s)", e == ESP_OK ? " + audio" : ", NO audio");
    return ESP_OK;
}

esp_err_t altheon_bsp_set_volume(int pct) {
    if (!s_spk) return ESP_ERR_INVALID_STATE;
    if (pct < 0)   pct = 0;
    if (pct > 100) pct = 100;
    return esp_codec_dev_set_out_vol(s_spk, pct) == ESP_CODEC_DEV_OK ? ESP_OK : ESP_FAIL;
}

void altheon_bsp_backlight(bool on) { if (on) bsp_display_backlight_on(); else bsp_display_backlight_off(); }
esp_err_t altheon_bsp_set_brightness(int pct) { return bsp_display_brightness_set(pct); }

bool altheon_bsp_lock(uint32_t timeout_ms) { return bsp_display_lock(timeout_ms); }
void altheon_bsp_unlock(void)              { bsp_display_unlock(); }

void altheon_bsp_set_mic_gain(float db) { if (s_mic) esp_codec_dev_set_in_gain(s_mic, db); }
int altheon_bsp_mic_read(void *buf, size_t bytes) {
    if (!s_mic) return -1;
    return esp_codec_dev_read(s_mic, buf, (int)bytes) == ESP_CODEC_DEV_OK ? (int)bytes : -1;
}
int altheon_bsp_spk_write(const void *buf, size_t bytes) {
    if (!s_spk || !s_amp_mx) return -1;
    bool (*f)(const void *, size_t) = s_remote;
    s_away = f && f(buf, bytes);
    if (s_away) {                                     // silence here, at the same pace
        static const uint8_t none[960];
        s_last_play = esp_timer_get_time();
        for (size_t k = 0; k < bytes; ) {
            size_t n = bytes - k < sizeof none ? bytes - k : sizeof none;
            if (esp_codec_dev_write(s_spk, (void *)none, (int)n) != ESP_CODEC_DEV_OK) return -1;
            k += n; s_last_play = esp_timer_get_time();
        }
        return (int)bytes;
    }
    xSemaphoreTake(s_amp_mx, portMAX_DELAY);
    s_last_play = esp_timer_get_time();
    amp_set(true);
    xSemaphoreGive(s_amp_mx);
    return esp_codec_dev_write(s_spk, (void *)buf, (int)bytes) == ESP_CODEC_DEV_OK ? (int)bytes : -1;
}
