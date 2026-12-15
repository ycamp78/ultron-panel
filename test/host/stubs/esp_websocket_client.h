#pragma once
// Host stub of espressif/esp_websocket_client (v1.x API subset Altheon uses).
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_event.h"
#include "freertos/FreeRTOS.h"
typedef struct esp_websocket_client *esp_websocket_client_handle_t;
typedef enum { WEBSOCKET_EVENT_ANY=-1, WEBSOCKET_EVENT_ERROR=0, WEBSOCKET_EVENT_CONNECTED, WEBSOCKET_EVENT_DISCONNECTED,
               WEBSOCKET_EVENT_DATA, WEBSOCKET_EVENT_CLOSED, WEBSOCKET_EVENT_BEFORE_CONNECT, WEBSOCKET_EVENT_FINISH } esp_websocket_event_id_t;
typedef struct { const char *data_ptr; int data_len; bool fin; uint8_t op_code; esp_websocket_client_handle_t client;
                 void *user_context; int payload_len; int payload_offset; } esp_websocket_event_data_t;
typedef struct { const char *uri; const char *headers; int buffer_size; int task_stack; int task_prio; int network_timeout_ms;
                 bool disable_auto_reconnect; esp_err_t (*crt_bundle_attach)(void *conf); void *user_context; } esp_websocket_client_config_t;
esp_websocket_client_handle_t esp_websocket_client_init(const esp_websocket_client_config_t *config);
esp_err_t esp_websocket_register_events(esp_websocket_client_handle_t, esp_websocket_event_id_t, esp_event_handler_t, void *);
esp_err_t esp_websocket_client_start(esp_websocket_client_handle_t);
esp_err_t esp_websocket_client_close(esp_websocket_client_handle_t, TickType_t);
esp_err_t esp_websocket_client_stop(esp_websocket_client_handle_t);
esp_err_t esp_websocket_client_destroy(esp_websocket_client_handle_t);
int esp_websocket_client_send_text(esp_websocket_client_handle_t, const char *, int, TickType_t);
bool esp_websocket_client_is_connected(esp_websocket_client_handle_t);
int esp_websocket_client_send_bin(esp_websocket_client_handle_t, const char *, int, TickType_t);
