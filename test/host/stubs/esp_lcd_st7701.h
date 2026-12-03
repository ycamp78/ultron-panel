#pragma once
#include "esp_lcd_panel_rgb.h"
typedef struct{ int line_config[4]; unsigned expect_clk_speed; int spi_mode; unsigned lcd_cmd_bytes,lcd_param_bytes; struct{unsigned use_dc_bit:1;} flags;} esp_lcd_panel_io_3wire_spi_config_t;
typedef struct{ const void *init_cmds; uint16_t init_cmds_size; const esp_lcd_rgb_panel_config_t *rgb_config; struct{unsigned mirror_by_cmd:1, enable_io_multiplex:1, auto_del_panel_io:1;} flags;} st7701_vendor_config_t;
#define ST7701_PANEL_IO_3WIRE_SPI_CONFIG(cs,sck,sda,a,b) {{cs,sck,sda,0},500000,0,1,1,{1}}
