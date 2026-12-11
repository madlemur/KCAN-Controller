cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(kcan_navball_esp32)
if(NOT IDF_VERSION_MAJOR EQUAL 6)
    message(FATAL_ERROR "KCAN ESP32 modules require ESP-IDF 6.x")
endif()
