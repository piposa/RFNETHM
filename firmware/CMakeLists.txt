cmake_minimum_required(VERSION 3.16)
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/src")
# WLAN über den ESP32-C6 (esp_hosted/esp_wifi_remote) gibt es nur im
# P4-NANO-Build; die DEV-KIT-Vorlage bleibt Ethernet-only.
if(NOT RFNETHM_BOARD STREQUAL "p4nano")
    list(APPEND EXCLUDE_COMPONENTS esp_hosted espressif__esp_hosted esp_wifi_remote espressif__esp_wifi_remote)
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(rfnethm)
