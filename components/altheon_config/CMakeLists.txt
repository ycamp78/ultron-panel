idf_component_register(
    SRCS "altheon_config.c"
    INCLUDE_DIRS "include"
    REQUIRES nvs_flash altheon_gemini
    LDFRAGMENTS "psram_bss.lf"
)
