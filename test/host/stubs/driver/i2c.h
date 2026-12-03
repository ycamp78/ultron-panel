#pragma once
#include "esp_err.h"
typedef int i2c_port_t;
typedef struct{ int mode,sda_io_num,scl_io_num; bool sda_pullup_en,scl_pullup_en; struct{uint32_t clk_speed;} master; uint32_t clk_flags;} i2c_config_t;
#define I2C_MODE_MASTER 1
#define I2C_NUM_0 0
#define GPIO_PULLUP_ENABLE 1
