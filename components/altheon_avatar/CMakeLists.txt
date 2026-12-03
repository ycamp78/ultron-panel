idf_component_register(SRCS "altheon_avatar.c" "altheon_avatar_core.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_partition lvgl__lvgl espressif__esp_jpeg)
# Write the avatar art into its own flash partition on every `idf.py flash`.
esptool_py_flash_to_partition(flash "avatars" "${CMAKE_CURRENT_SOURCE_DIR}/assets/avatars.bin")
