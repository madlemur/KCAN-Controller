set(KCAN_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../..")
set(NAVBALL_MODULE "${CMAKE_CURRENT_LIST_DIR}/../..")

idf_component_register(
    SRCS
        "app_main.cpp"
        "lcd_display.cpp"
        "${KCAN_ROOT}/modules/esp32/twai_transport.cpp"
        "${NAVBALL_MODULE}/navball_module.cpp"
        "${NAVBALL_MODULE}/rgb565_canvas.cpp"
        "${NAVBALL_MODULE}/demo_feed.cpp"
    INCLUDE_DIRS
        "."
        "${NAVBALL_MODULE}"
        "${KCAN_ROOT}/include"
        "${KCAN_ROOT}/modules/esp32"
    REQUIRES
        esp_driver_twai
        esp_driver_spi
        esp_driver_gpio
        esp_common
        esp_psram
        heap
        esp_lcd_spd2010
        freertos
        log
)
