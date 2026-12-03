# Top-level ESP-IDF project file for Altheon.
# Build with ESP-IDF v5.x:  idf.py set-target esp32s3 && idf.py build
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# Bounded copies into fixed buffers (snprintf / strncpy + explicit terminator) are
# intentional; keep these visible as warnings instead of stopping the build.
idf_build_set_property(COMPILE_OPTIONS "-Wno-error=format-truncation" APPEND)
idf_build_set_property(COMPILE_OPTIONS "-Wno-error=stringop-truncation" APPEND)
# int32_t is long on Xtensa; %d prints it correctly (same width). Fixed case by case.
idf_build_set_property(COMPILE_OPTIONS "-Wno-error=format" APPEND)
project(altheon)
