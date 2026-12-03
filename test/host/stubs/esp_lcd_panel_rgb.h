#pragma once
#include "esp_lcd_panel_ops.h"
#define LCD_CLK_SRC_DEFAULT 0
typedef struct{ uint32_t pclk_hz,h_res,v_res,hsync_pulse_width,hsync_back_porch,hsync_front_porch,vsync_pulse_width,vsync_back_porch,vsync_front_porch; struct{unsigned hsync_idle_low:1,vsync_idle_low:1,de_idle_high:1,pclk_active_neg:1,pclk_idle_high:1;} flags;} esp_lcd_rgb_timing_t;
typedef struct{ int clk_src; esp_lcd_rgb_timing_t timings; size_t data_width,bits_per_pixel,num_fbs,bounce_buffer_size_px,sram_trans_align,psram_trans_align; int hsync_gpio_num,vsync_gpio_num,de_gpio_num,pclk_gpio_num,disp_gpio_num; int data_gpio_nums[16]; struct{unsigned disp_active_low:1,refresh_on_demand:1,fb_in_psram:1,double_fb:1,no_fb:1,bb_invalidate_cache:1;} flags;} esp_lcd_rgb_panel_config_t;
