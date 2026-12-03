#pragma once
#include "esp_err.h"
#include "esp_event.h"
typedef struct{uint32_t addr;} esp_ip4_addr_t;
typedef struct{esp_ip4_addr_t ip,netmask,gw;} esp_netif_ip_info_t;
typedef struct{ void *esp_netif; esp_netif_ip_info_t ip_info; bool ip_changed;} ip_event_got_ip_t;
typedef void esp_netif_t;
#define IPSTR "%d.%d.%d.%d"
#define IP2STR(a) 0,0,0,0
esp_err_t esp_netif_init(void); esp_netif_t *esp_netif_create_default_wifi_sta(void); esp_netif_t *esp_netif_create_default_wifi_ap(void);
