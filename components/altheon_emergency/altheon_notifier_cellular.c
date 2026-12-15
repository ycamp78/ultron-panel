// altheon_notifier_cellular.c — EMERGENCY-SERVICES FALLBACK dialer.
//
// Drives a cellular module (SIM7600 / A7670 / SIM800 class) over UART with AT
// commands to place a PERSON-CONFIRMED speakerphone call to the regional
// emergency number. Runs ONLY when a person present asked for it
// (altheon_emergency_human_confirmed()). Altheon stays silent on the line and
// shows the address + what happened on screen for the person to read out.
//
// >>> READ BEFORE ENABLING <<<
//  - Calling 112/118/911 from an automated ML trigger has legal and ethical
//    weight. Test with a NON-emergency number first. Many regions prohibit
//    automated emergency calls without registration — check local rules.
//  - A real SIM with voice minutes and good signal is required.
//  - Keep the spoken message short, factual, and include the location.

#include "altheon_emergency.h"
#include "altheon_notifiers.h"
#include "altheon_responder.h"
#include "altheon_region.h"
#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TAG "altheon_cellular"

static void at(cellular_cfg_t *c, const char *cmd) {
    uart_write_bytes(c->uart, cmd, strlen(cmd));
    uart_write_bytes(c->uart, "\r\n", 2);
    ESP_LOGI(TAG, ">> %s", cmd);
    vTaskDelay(pdMS_TO_TICKS(500));
}

static bool cell_init(cellular_cfg_t *c) {
    if (c->_inited) return true;
    if (c->tx_gpio < 0 || c->rx_gpio < 0) { ESP_LOGW(TAG, "no phone module wired: cannot call"); return false; }
    uart_config_t u = {
        .baud_rate = c->baud ? c->baud : 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
    };
    if (uart_driver_install(c->uart, 2048, 0, 0, NULL, 0) != ESP_OK) return false;
    uart_param_config(c->uart, &u);
    uart_set_pin(c->uart, c->tx_gpio, c->rx_gpio, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    at(c, "AT");
    at(c, "ATE0");
    c->_inited = true;
    return true;
}

static altheon_notify_result_t cellular_notify(const altheon_notifier_t *self,
                                             altheon_event_type_t type,
                                             altheon_service_t service,
                                             const char *message) {
    (void)type; (void)message;
    cellular_cfg_t *c = (cellular_cfg_t *)self->user;
    if (!c) return ALTHEON_NOTIFY_FAILED;

    // Only dials for real emergency services; caregiver-only alerts aren't ours.
    if (service == ALTHEON_SERVICE_CAREGIVER_ONLY || service == ALTHEON_SERVICE_NONE)
        return ALTHEON_NOTIFY_SENT;

    if (!cell_init(c)) {
        ESP_LOGE(TAG, "cellular init failed");
        return ALTHEON_NOTIFY_FAILED;
    }

    // Person-confirmed assisted calls only. Altheon never calls emergency
    // services on its own, and never speaks into the call: the person does.
    if (!altheon_emergency_human_confirmed()) {
        ESP_LOGW(TAG, "refusing emergency dial: no person confirmed (region %s)",
                 altheon_emergency_region_code());
        return ALTHEON_NOTIFY_FAILED;
    }
    const char *number = c->test_mode ? c->test_number : altheon_emergency_assisted_number();
    if (!number || !number[0]) {
        ESP_LOGW(TAG, "no number (test_mode=%d) — NOT dialing", c->test_mode);
        return ALTHEON_NOTIFY_FAILED;
    }

    char dial[32];
    snprintf(dial, sizeof(dial), "ATD%s;", number);
    at(c, dial);
    at(c, "AT+CLVL=5");   // loudspeaker volume: the person talks hands-free
    ESP_LOGE(TAG, "ASSISTED CALL %s (%s). Location on screen: %s",
             number, c->test_mode ? "TEST" : "LIVE",
             c->location_text ? c->location_text : "?");

    // What the person can read out — shown on the 480x480 screen, NOT spoken
    // by Altheon into the call.
    char script[400];
    altheon_build_responder_script(type, service, c->location_text, message,
                                  c->owner_name, script, sizeof(script));
    if (c->show_on_screen) c->show_on_screen(script, c->audio_ctx);
    ESP_LOGW(TAG, "on-screen prompt: %s", script);

    // Keep the line open while the person talks (hang-up comes from the
    // person: "Altheon, hang up" or the operator ending the call).
    vTaskDelay(pdMS_TO_TICKS(c->max_call_s ? c->max_call_s * 1000 : 600000));

    at(c, "ATH"); // hang up
    return ALTHEON_NOTIFY_SENT;
}

altheon_notifier_t altheon_make_cellular_notifier(cellular_cfg_t *cfg) {
    altheon_notifier_t n = {
        .name = "cellular",
        .priority = 90,            // fallback, tried last
        .notify = cellular_notify,
        .user = cfg,
    };
    return n;
}
