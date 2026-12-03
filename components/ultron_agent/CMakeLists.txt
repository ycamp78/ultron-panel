idf_component_register(
    SRCS "ultron_agent.c"
    INCLUDE_DIRS "include"
    REQUIRES mbedtls esp_http_client json
)
