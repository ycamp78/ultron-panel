#pragma once
#include "esp_err.h"
typedef int gpio_num_t;
typedef struct{ uint64_t pin_bit_mask; int mode,pull_up_en,pull_down_en,intr_type;} gpio_config_t;
#define GPIO_NUM_NC -1
#define GPIO_MODE_OUTPUT 2
#define GPIO_MODE_INPUT 1
