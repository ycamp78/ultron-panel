#pragma once
#include "esp_err.h"
typedef int uart_port_t;
typedef struct{ int baud_rate,data_bits,parity,stop_bits,flow_ctrl,source_clk,rx_flow_ctrl_thresh;} uart_config_t;
#define UART_DATA_8_BITS 3
#define UART_PARITY_DISABLE 0
#define UART_STOP_BITS_1 1
#define UART_HW_FLOWCTRL_DISABLE 0
#define UART_SCLK_DEFAULT 0
#define UART_PIN_NO_CHANGE -1
