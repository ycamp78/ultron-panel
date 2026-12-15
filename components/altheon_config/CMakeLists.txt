idf_component_register(
    SRCS "altheon_config.c"
    INCLUDE_DIRS "include"
    REQUIRES nvs_flash
    LDFRAGMENTS "psram_bss.lf"
)
