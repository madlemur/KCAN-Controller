cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(kcan_readout_esp32)
if(NOT IDF_VERSION_MAJOR EQUAL 6)
    message(FATAL_ERROR "KCAN ESP32 modules require ESP-IDF 6.x")
endif()
