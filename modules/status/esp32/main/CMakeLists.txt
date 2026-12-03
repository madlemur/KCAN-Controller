set(KCAN_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../..")
set(STATUS_MODULE "${CMAKE_CURRENT_LIST_DIR}/../..")

idf_component_register(
    SRCS
        "app_main.cpp"
        "ssd1306.cpp"
        "${STATUS_MODULE}/status_module.cpp"
        "${STATUS_MODULE}/mono_canvas.cpp"
        "${STATUS_MODULE}/status_screen.cpp"
    INCLUDE_DIRS
        "."
        "${STATUS_MODULE}"
        "${KCAN_ROOT}/include"
    REQUIRES
        driver
        esp_driver_i2c
        esp_timer
        freertos
        log
)
