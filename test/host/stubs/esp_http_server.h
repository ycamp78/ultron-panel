#pragma once
#include "esp_err.h"
#include <sys/types.h>
typedef void *httpd_handle_t;
typedef enum{HTTP_GET,HTTP_POST,HTTP_PUT,HTTP_DELETE} httpd_method_t;
typedef struct httpd_req{ httpd_handle_t handle; int method; const char uri[512]; size_t content_len; void *user_ctx;} httpd_req_t;
typedef struct{ const char *uri; httpd_method_t method; esp_err_t (*handler)(httpd_req_t*); void *user_ctx;} httpd_uri_t;
typedef struct{ unsigned task_priority; size_t stack_size; uint16_t server_port; uint16_t ctrl_port; uint16_t max_uri_handlers; uint16_t max_open_sockets; bool lru_purge_enable; void *uri_match_fn;} httpd_config_t;
#define HTTPD_DEFAULT_CONFIG() {5,4096,80,32768,8,7,false,0}
#define HTTPD_RESP_USE_STRLEN -1
#define HTTPD_400_BAD_REQUEST 400
#define HTTPD_404_NOT_FOUND 404
#define HTTPD_500_INTERNAL_SERVER_ERROR 500
#define HTTPD_SOCK_ERR_TIMEOUT -3
esp_err_t httpd_start(httpd_handle_t*,const httpd_config_t*); esp_err_t httpd_stop(httpd_handle_t);
esp_err_t httpd_register_uri_handler(httpd_handle_t,const httpd_uri_t*);
int httpd_req_recv(httpd_req_t*,char*,size_t); esp_err_t httpd_resp_send(httpd_req_t*,const char*,ssize_t);
esp_err_t httpd_resp_set_type(httpd_req_t*,const char*); esp_err_t httpd_resp_set_status(httpd_req_t*,const char*);
esp_err_t httpd_resp_set_hdr(httpd_req_t*,const char*,const char*); esp_err_t httpd_resp_send_err(httpd_req_t*,int,const char*);
esp_err_t httpd_req_get_url_query_str(httpd_req_t*,char*,size_t); esp_err_t httpd_query_key_value(const char*,const char*,char*,size_t);

#ifndef ALTHEON_STUB_ASYNC
#define ALTHEON_STUB_ASYNC
esp_err_t httpd_req_async_handler_begin(httpd_req_t*, httpd_req_t**); esp_err_t httpd_req_async_handler_complete(httpd_req_t*); int httpd_req_to_sockfd(httpd_req_t*);
#endif
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t*,const char*,char*,size_t);
esp_err_t httpd_resp_sendstr(httpd_req_t*,const char*);
