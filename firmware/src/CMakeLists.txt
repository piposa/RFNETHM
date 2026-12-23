set(RFNETHM_SOURCES
    "main.c"
    "runtime_policy.c"
    "runtime_monitor.c"
    "diagnostics.c"
    "diag_journal.c"
    "hmu_frame.c"
    "carrier_override.c"
    "carrier_sense.c"
    "bridge.c"
    "source_uart.c"
    "sink_debug.c"
    "sink_tcp.c"
    "sink_hbrfeth.c"
    "sink_hmuartlgw_legacy.c"
    "hm_led.c"
    "log_buffer.c"
    "webui.c"
    "mdns_glue.c"
    "ota_check.c")

if(IDF_TARGET STREQUAL "esp32p4" AND RFNETHM_BOARD STREQUAL "p4nano")
    # Waveshare ESP32-P4-NANO: Ethernet plus HmIP-RFUSB am USB-A-OTG-Port.
    list(APPEND RFNETHM_SOURCES "net_ethernet.c" "net_wifi_backup.c" "source_usb.c"
         "oled.c" "oled_view.c" "speaker.c" "tone.c")
    set(RFNETHM_REQUIRES usb usb_host_cdc_acm esp_wifi driver esp_driver_i2c esp_driver_i2s nvs_flash esp_event esp_netif lwip esp_eth
                         esp_http_server esp_http_client esp-tls app_update esp_app_format espcoredump
                         esp_timer json mdns spi_flash)
elseif(IDF_TARGET STREQUAL "esp32p4")
    list(APPEND RFNETHM_SOURCES "net_ethernet.c" "source_usb_stub.c")
    set(RFNETHM_REQUIRES driver nvs_flash esp_event esp_netif lwip esp_eth
                         esp_http_server esp_http_client esp-tls app_update esp_app_format espcoredump
                         esp_timer json mdns spi_flash)
    if(DEFINED IDF_VERSION_MAJOR AND IDF_VERSION_MAJOR GREATER_EQUAL 6)
        list(APPEND RFNETHM_REQUIRES ip101)
    endif()
else()
    list(APPEND RFNETHM_SOURCES "source_usb.c" "net.c" "improv_glue.cpp")
    set(RFNETHM_REQUIRES esp_driver_rmt usb driver usb_host_cdc_acm nvs_flash esp_wifi esp_event esp_netif lwip
                         esp_http_server esp_http_client esp-tls app_update esp_app_format espcoredump
                         esp_timer json improv_wifi_busware mdns spi_flash)
endif()

idf_component_register(
    SRCS        ${RFNETHM_SOURCES}
    INCLUDE_DIRS "."
    REQUIRES     ${RFNETHM_REQUIRES}
    EMBED_FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/../web/index.html.gz"
        "${CMAKE_CURRENT_SOURCE_DIR}/../web/app.css.gz"
        "${CMAKE_CURRENT_SOURCE_DIR}/../web/app.js.gz"
        "${CMAKE_CURRENT_SOURCE_DIR}/../web/assets/busmatic.png"
        "${CMAKE_CURRENT_SOURCE_DIR}/../web/assets/busmatic_white.png")

if(IDF_TARGET STREQUAL "esp32p4" AND RFNETHM_BOARD STREQUAL "p4nano")
    # P4-NANO: GPIO37/38 sind UART0 (CH343P-Konsole).  RPI-RF-MOD-Fallback
    # über Header-GPIOs — VORLÄUFIGE Belegung, noch nicht verdrahtet/getestet.
    # Den HM-MOD-RPI-PCB-Reset gibt es hier nicht (-1): der S3-Default GPIO16
    # ist auf dem NANO eine SDIO-Leitung zum ESP32-C6.
    target_compile_definitions(${COMPONENT_LIB} PRIVATE
        RFNETHM_BOARD_P4NANO=1
        RFNETHM_USB_HOST=1
        RFNETHM_UART_TX_GPIO=20
        RFNETHM_UART_RX_GPIO=21
        RFNETHM_UART_RX_PULLUP=1
        RFNETHM_RPI_RESET_GPIO=22
        RFNETHM_HMMOD_RESET_GPIO=-1
        RFNETHM_LED_RED_GPIO=23
        RFNETHM_LED_GREEN_GPIO=5
        RFNETHM_LED_BLUE_GPIO=4
        # WLAN-Reserve (ESP32-C6): Jumper GPIO46 → GND schaltet sie ein
        # (interner Pull-up; offen = aus).  Wird beim Boot gelesen.
        RFNETHM_WIFI_JUMPER_GPIO=46
        # Statusdisplay SSD1306 128x32 (optional): I2C-Bus des Boards,
        # Leiste an der Lautsprecher-Seite, Pin 3 (SDA) und 5 (SCL).
        RFNETHM_OLED_SDA_GPIO=7
        RFNETHM_OLED_SCL_GPIO=8
        # Lautsprecher: ES8311 (am selben I2C-Bus) und Verstärker des Boards.
        RFNETHM_I2S_MCLK_GPIO=13
        RFNETHM_I2S_BCLK_GPIO=12
        RFNETHM_I2S_WS_GPIO=10
        RFNETHM_I2S_DOUT_GPIO=9
        RFNETHM_AMP_GPIO=53)
elseif(IDF_TARGET STREQUAL "esp32p4")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE
        RFNETHM_UART_TX_GPIO=37
        RFNETHM_UART_RX_GPIO=6
        RFNETHM_RPI_RESET_GPIO=53
        # RPI-RF-MOD-RGB-LED, Header-Pins 36/38/40 des Waveshare DEV-KIT.
        # GPIO45 ist dort zugleich der SD-Karten-Power-Enable (Q1) — ohne
        # SD-Karte folgenlos.  Pin 32 (BTN) = GPIO54 = C6_EN, bleibt unbedient.
        RFNETHM_LED_RED_GPIO=46
        RFNETHM_LED_GREEN_GPIO=27
        RFNETHM_LED_BLUE_GPIO=45)
endif()

if(DEFINED RFNETHM_CARRIER_SENSE_OVERRIDE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE RFNETHM_CARRIER_SENSE_OVERRIDE=${RFNETHM_CARRIER_SENSE_OVERRIDE})
endif()
