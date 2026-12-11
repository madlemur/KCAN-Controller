set(KCAN_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../..")
set(READOUT_MODULE "${CMAKE_CURRENT_LIST_DIR}/../..")

idf_component_register(
    SRCS
        "app_main.cpp"
        "${KCAN_ROOT}/modules/esp32/twai_transport.cpp"
        "${READOUT_MODULE}/readout_module.cpp"
        "${READOUT_MODULE}/max7219.cpp"
        "${READOUT_MODULE}/legend.cpp"
    INCLUDE_DIRS
        "${READOUT_MODULE}"
        "${KCAN_ROOT}/include"
        "${KCAN_ROOT}/modules/esp32"
    REQUIRES
        esp_driver_twai
        esp_driver_gpio
        esp_driver_i2c
        esp_driver_spi
        esp_timer
        freertos
        log
)
