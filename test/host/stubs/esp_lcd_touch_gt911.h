#pragma once
#include "esp_lcd_panel_ops.h"
typedef void *esp_lcd_touch_handle_t;
typedef struct{ uint16_t x_max,y_max; int rst_gpio_num,int_gpio_num; struct{unsigned reset,interrupt;} levels; struct{unsigned swap_xy:1,mirror_x:1,mirror_y:1;} flags;} esp_lcd_touch_config_t;
#define ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG() {0x5D,1,0,16,0,{0,1},0}
