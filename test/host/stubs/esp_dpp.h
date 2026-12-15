#pragma once
#include "esp_err.h"
#include "esp_wifi.h"
typedef enum { DPP_BOOTSTRAP_QR_CODE } esp_supp_dpp_bootstrap_t;
typedef enum { ESP_SUPP_DPP_URI_READY, ESP_SUPP_DPP_CFG_RECVD, ESP_SUPP_DPP_PDR_RECVD, ESP_SUPP_DPP_FAIL } esp_supp_dpp_event_t;
typedef void (*esp_supp_dpp_event_cb_t)(esp_supp_dpp_event_t evt, void *data);
esp_err_t esp_supp_dpp_init(esp_supp_dpp_event_cb_t); esp_err_t esp_supp_dpp_deinit(void);
esp_err_t esp_supp_dpp_bootstrap_gen(const char *, esp_supp_dpp_bootstrap_t, const char *, const char *);
esp_err_t esp_supp_dpp_start_listen(void); esp_err_t esp_supp_dpp_stop_listen(void);
