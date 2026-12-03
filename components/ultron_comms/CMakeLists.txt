idf_component_register(
    SRCS
        "ultron_comms.c"
        "ultron_channel_meta.c"
        "ultron_channel_webhook.c"
        "ultron_channel_cellular.c"
    INCLUDE_DIRS "include"
    REQUIRES mbedtls esp_http_client driver
)
