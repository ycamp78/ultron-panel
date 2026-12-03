idf_component_register(
    SRCS "altheon_audio.c" "altheon_rt.c" "altheon_stt.c" "altheon_fx.c" "altheon_el.c" "altheon_voices.c"
    INCLUDE_DIRS "include"
    REQUIRES mbedtls esp_http_client espressif__esp_websocket_client json altheon_bsp
)
