// altheon_bsp.c — Altheon board layer on top of Waveshare's official BSP.
#include "altheon_bsp.h"

#include "esp_log.h"
#include "bsp/esp-bsp.h"          // waveshare/esp32_s3_touch_lcd_4b
#include "esp_codec_dev.h"

#define TAG "altheon_bsp"

static esp_codec_dev_handle_t s_spk, s_mic;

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
    bsp_audio_poweramp_enable(true);                  // speaker amp on TCA9554 EXIO3
    ESP_LOGI(TAG, "audio ready: ES8311 + ES7210 @ %d Hz", ALTHEON_BSP_AUDIO_SR);
    return ESP_OK;
}

esp_err_t altheon_bsp_init(void) {
    esp_err_t e = bsp_i2c_init();                     // shared bus: touch, codecs, expander, PMIC
    if (e != ESP_OK) { ESP_LOGE(TAG, "I2C init failed"); return e; }

    if (!bsp_display_start()) {                       // ST7701 + GT911 + LVGL task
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

int altheon_bsp_mic_read(void *buf, size_t bytes) {
    if (!s_mic) return -1;
    return esp_codec_dev_read(s_mic, buf, (int)bytes) == ESP_CODEC_DEV_OK ? (int)bytes : -1;
}
int altheon_bsp_spk_write(const void *buf, size_t bytes) {
    if (!s_spk) return -1;
    return esp_codec_dev_write(s_spk, (void *)buf, (int)bytes) == ESP_CODEC_DEV_OK ? (int)bytes : -1;
}
