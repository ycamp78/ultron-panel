#pragma once
#include "esp_err.h"
#include "esp_event.h"
typedef enum{WIFI_MODE_NULL,WIFI_MODE_STA,WIFI_MODE_AP,WIFI_MODE_APSTA} wifi_mode_t;
typedef enum{WIFI_IF_STA,WIFI_IF_AP} wifi_interface_t;
typedef enum{WIFI_AUTH_OPEN,WIFI_AUTH_WEP,WIFI_AUTH_WPA_PSK,WIFI_AUTH_WPA2_PSK,WIFI_AUTH_WPA_WPA2_PSK,WIFI_AUTH_WPA3_PSK,WIFI_AUTH_OWE,WIFI_AUTH_ENTERPRISE,WIFI_AUTH_WPA3_ENTERPRISE,WIFI_AUTH_WPA2_WPA3_ENTERPRISE,WIFI_AUTH_WPA3_ENT_192} wifi_auth_mode_t;
typedef enum{WIFI_SCAN_TYPE_ACTIVE,WIFI_SCAN_TYPE_PASSIVE} wifi_scan_type_t;
typedef struct{ uint8_t ssid[32]; uint8_t password[64]; struct{wifi_auth_mode_t authmode;} threshold; struct{bool capable,required;} pmf_cfg; int scan_method; int sae_pwe_h2e; } wifi_sta_config_t;
typedef struct{ uint8_t ssid[32]; uint8_t password[64]; uint8_t ssid_len; uint8_t channel; wifi_auth_mode_t authmode; uint8_t max_connection; } wifi_ap_config_t;
typedef union{ wifi_ap_config_t ap; wifi_sta_config_t sta; } wifi_config_t;
typedef struct{ int dummy; } wifi_init_config_t;
#define WIFI_INIT_CONFIG_DEFAULT() {0}
typedef struct{ uint8_t bssid[6]; uint8_t ssid[33]; uint8_t primary; int8_t rssi; wifi_auth_mode_t authmode; } wifi_ap_record_t;
typedef struct{ uint8_t *ssid; uint8_t *bssid; uint8_t channel; bool show_hidden; wifi_scan_type_t scan_type; } wifi_scan_config_t;
typedef struct{ uint8_t ssid[32]; uint8_t ssid_len; uint8_t bssid[6]; uint8_t reason; } wifi_event_sta_disconnected_t;
extern esp_event_base_t WIFI_EVENT;
enum{WIFI_EVENT_STA_START,WIFI_EVENT_STA_CONNECTED,WIFI_EVENT_STA_DISCONNECTED,WIFI_EVENT_AP_STACONNECTED,WIFI_EVENT_SCAN_DONE};
esp_err_t esp_wifi_init(const wifi_init_config_t*); esp_err_t esp_wifi_set_mode(wifi_mode_t);
esp_err_t esp_wifi_set_config(wifi_interface_t,wifi_config_t*); esp_err_t esp_wifi_get_config(wifi_interface_t,wifi_config_t*);
esp_err_t esp_wifi_start(void); esp_err_t esp_wifi_stop(void); esp_err_t esp_wifi_connect(void); esp_err_t esp_wifi_disconnect(void);
esp_err_t esp_wifi_scan_start(const wifi_scan_config_t*,bool); esp_err_t esp_wifi_scan_get_ap_num(uint16_t*);
esp_err_t esp_wifi_scan_get_ap_records(uint16_t*,wifi_ap_record_t*); esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t*);
esp_err_t esp_event_loop_create_default(void);
esp_err_t esp_event_handler_instance_register(esp_event_base_t,int32_t,esp_event_handler_t,void*,void*);
esp_err_t esp_event_handler_register(esp_event_base_t,int32_t,esp_event_handler_t,void*);
#define WPA3_SAE_PWE_BOTH 2
enum{WIFI_REASON_MIC_FAILURE=14,WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT=15,WIFI_REASON_NO_AP_FOUND=201,WIFI_REASON_AUTH_FAIL=202,WIFI_REASON_HANDSHAKE_TIMEOUT=204};
typedef enum{WIFI_PS_NONE,WIFI_PS_MIN_MODEM}wifi_ps_type_t; esp_err_t esp_wifi_set_ps(wifi_ps_type_t);
typedef struct { int num; } wifi_sta_list_t; esp_err_t esp_wifi_ap_get_sta_list(wifi_sta_list_t *l);
