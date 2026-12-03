idf_component_register(
    SRCS
        "altheon_comms.c"
        "altheon_channel_meta.c"
        "altheon_channel_webhook.c"
        "altheon_channel_cellular.c"
    INCLUDE_DIRS "include"
    REQUIRES mbedtls esp_http_client driver
)
