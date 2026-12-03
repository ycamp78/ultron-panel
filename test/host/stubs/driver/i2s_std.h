#pragma once
#include "esp_err.h"
typedef void *i2s_chan_handle_t;
typedef struct{ int id,role; uint32_t dma_desc_num,dma_frame_num; bool auto_clear;} i2s_chan_config_t;
typedef struct{ uint32_t sample_rate_hz; int clk_src; int mclk_multiple;} i2s_std_clk_config_t;
typedef struct{ int data_bit_width,slot_bit_width,slot_mode,slot_mask,ws_width; bool ws_pol,bit_shift;} i2s_std_slot_config_t;
typedef struct{ int mclk,bclk,ws,dout,din; struct{bool mclk_inv,bclk_inv,ws_inv;} invert_flags;} i2s_std_gpio_config_t;
esp_err_t i2s_new_channel(const i2s_chan_config_t*,i2s_chan_handle_t*,i2s_chan_handle_t*);
typedef struct{ i2s_std_clk_config_t clk_cfg; i2s_std_slot_config_t slot_cfg; i2s_std_gpio_config_t gpio_cfg;} i2s_std_config_t;
#define I2S_CHANNEL_DEFAULT_CONFIG(i,r) {i,r,6,240,false}
#define I2S_STD_CLK_DEFAULT_CONFIG(r) {r,0,256}
#define I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(b,m) {b,0,m,0,0,0,0}
#define I2S_STD_MSB_SLOT_DEFAULT_CONFIG(b,m) {b,0,m,0,0,0,0}
#define I2S_ROLE_MASTER 0
#define I2S_DATA_BIT_WIDTH_16BIT 16
#define I2S_SLOT_MODE_MONO 1
#define I2S_SLOT_MODE_STEREO 2
#define I2S_GPIO_UNUSED -1
#define I2S_NUM_0 0
#define I2S_NUM_1 1
#define I2S_MCLK_MULTIPLE_256 256
