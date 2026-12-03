idf_component_register(
    SRCS "ultron_audio.c" "ultron_rt.c" "ultron_stt.c" "ultron_fx.c" "ultron_el.c"
    INCLUDE_DIRS "include"
    REQUIRES mbedtls esp_http_client espressif__esp_websocket_client json ultron_bsp
)
