#pragma once
#include "esp_codec_dev.h"
typedef struct{ uint8_t port; uint8_t addr; void *bus_handle;} audio_codec_i2c_cfg_t;
typedef struct{ const audio_codec_ctrl_if_t *ctrl_if; const void *gpio_if; int codec_mode; int16_t pa_pin; bool pa_reverted; bool master_mode; bool use_mclk; bool digital_mic; bool invert_mclk; bool invert_sclk; int hw_gain[2]; int no_dac_ref; uint16_t mclk_div; uint32_t sample_freq;} es8311_codec_cfg_t;
