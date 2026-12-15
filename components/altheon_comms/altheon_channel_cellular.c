// altheon_channel_cellular.c — place ordinary voice calls via a SIM module.
#include "altheon_comms_channels.h"
#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TAG "altheon_cell_call"

static void at(altheon_cellular_cfg_t *c, const char *cmd) {
    uart_write_bytes(c->uart, cmd, strlen(cmd));
    uart_write_bytes(c->uart, "\r\n", 2);
    ESP_LOGI(TAG, ">> %s", cmd);
    vTaskDelay(pdMS_TO_TICKS(400));
}

static bool cell_init(altheon_cellular_cfg_t *c) {
    if (c->_inited) return true;
    if (c->tx_gpio < 0 || c->rx_gpio < 0) { ESP_LOGW(TAG, "no phone module wired: cannot call"); return false; }
    uart_config_t u = { .baud_rate = c->baud ? c->baud : 115200,
        .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE };
    if (uart_driver_install(c->uart, 2048, 0, 0, NULL, 0) != ESP_OK) return false;
    uart_param_config(c->uart, &u);
    uart_set_pin(c->uart, c->tx_gpio, c->rx_gpio, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    at(c, "AT"); at(c, "ATE0");
    c->_inited = true;
    return true;
}

static int cell_call(const altheon_channel_t *self, const char *to) {
    altheon_cellular_cfg_t *c = (altheon_cellular_cfg_t *)self->user;
    if (!c || !to || !to[0]) return -1;
    if (!cell_init(c)) return -1;
    char dial[32];
    snprintf(dial, sizeof(dial), "ATD%s;", to);  // ';' = voice call
    at(c, dial);
    ESP_LOGW(TAG, "calling %s (voice). Audio routes through the panel speaker/mic.", to);
    // The call stays up; the user talks via the device. Hang up with "ATH"
    // (expose a hangup control from your UI / a stop command).
    return 0;
}

// SMS fallback via the same module (optional send path).
static int cell_send(const altheon_channel_t *self, const char *to, const char *text) {
    altheon_cellular_cfg_t *c = (altheon_cellular_cfg_t *)self->user;
    if (!c || !to) return -1;
    if (!cell_init(c)) return -1;
    at(c, "AT+CMGF=1"); // text mode
    char cmd[48]; snprintf(cmd, sizeof(cmd), "AT+CMGS=\"%s\"", to);
    at(c, cmd);
    uart_write_bytes(c->uart, text, strlen(text));
    char ctrlz[1] = { 0x1A };
    uart_write_bytes(c->uart, ctrlz, 1); // end of message
    vTaskDelay(pdMS_TO_TICKS(3000));
    return 0;
}

altheon_channel_t altheon_channel_cellular(altheon_cellular_cfg_t *cfg) {
    altheon_channel_t ch = { .name = "cellular", .send = cell_send,
                            .call = cell_call, .user = cfg };
    return ch;
}
