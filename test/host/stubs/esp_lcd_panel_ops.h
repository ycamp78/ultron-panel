#pragma once
#include "esp_err.h"
typedef void *esp_lcd_panel_handle_t; typedef void *esp_lcd_panel_io_handle_t; typedef void *esp_lcd_i2c_bus_handle_t;
typedef enum{LCD_RGB_ELEMENT_ORDER_RGB,LCD_RGB_ELEMENT_ORDER_BGR} lcd_rgb_element_order_t;
typedef struct{ int reset_gpio_num; lcd_rgb_element_order_t rgb_ele_order; int data_endian; uint32_t bits_per_pixel; struct{unsigned reset_active_high:1;} flags; void *vendor_config;} esp_lcd_panel_dev_config_t;
typedef struct{ uint32_t dev_addr; int control_phase_bytes; unsigned dc_bit_offset; int lcd_cmd_bits,lcd_param_bits; struct{unsigned dc_low_on_data:1, disable_control_phase:1;} flags; unsigned scl_speed_hz;} esp_lcd_panel_io_i2c_config_t;
