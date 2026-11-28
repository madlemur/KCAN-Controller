# KCAN Controller build configuration.
# Author: Kenneth Cummins
# SPDX-License-Identifier: GPL-3.0-only

# Generated Cmake Pico project file

cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Initialise pico_sdk from installed location
# (note this can come from environment, CMake cache etc)

# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.3.1)
set(toolchainVersion 15_2_Rel1)
set(picotoolVersion 2.3.1)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================
set(PICO_BOARD pico_w CACHE STRING "Board type")

# Pull in Raspberry Pi Pico SDK (must be before project)
include(pico_sdk_import.cmake)

project(KCAN-Controller C CXX ASM)

set(PICO_CXX_ENABLE_EXCEPTIONS 1)

# Initialise the Raspberry Pi Pico SDK
pico_sdk_init()

# add_subdirectory(external/pico-mcp2515)

add_library(mcp2515 STATIC
    external/pico-mcp2515/include/mcp2515/mcp2515.cpp
)
target_include_directories(mcp2515 PUBLIC
    external/pico-mcp2515/include
)
target_link_libraries(mcp2515 PUBLIC
    pico_stdlib
    hardware_spi
)

add_library(kcan_protocol INTERFACE)
target_include_directories(kcan_protocol INTERFACE
    ${CMAKE_CURRENT_LIST_DIR}/include
)

# Add executable. Default name is the project name, version 0.1

add_executable(KCAN-Controller
        KCAN-Controller.cpp
        can_controller.cpp
        krpc_stream.cpp
)

pico_set_program_name(KCAN-Controller "KCAN-Controller")
pico_set_program_version(KCAN-Controller "0.1")

# Modify the below lines to enable/disable output over UART/USB
pico_enable_stdio_uart(KCAN-Controller 0)
pico_enable_stdio_usb(KCAN-Controller 1)

set(WIFI_SSID "YourNetworkName" CACHE STRING "Wi-Fi network SSID")
set(WIFI_PASSWORD "YourNetworkPassword" CACHE STRING "Wi-Fi network Password")
set(KRPC_HOST "192.168.1.100" CACHE STRING "kRPC server host")
set(KRPC_PORT "50000" CACHE STRING "kRPC server TCP port")
set(ROTATION_DEADBAND "0.05" CACHE STRING
    "Rotational joystick axial deadband (0 <= value < 1)")
set(TRANSLATION_DEADBAND "0.05" CACHE STRING
    "Translational joystick axial deadband (0 <= value < 1)")
set(JOYSTICK_TIMEOUT_MS "500" CACHE STRING
    "Time without joystick samples before clearing its axes (milliseconds)")

foreach(deadband ROTATION_DEADBAND TRANSLATION_DEADBAND)
    if(NOT "${${deadband}}" MATCHES
       "^([0-9]+(\\.[0-9]*)?|\\.[0-9]+)$" OR
       "${${deadband}}" LESS 0 OR "${${deadband}}" GREATER_EQUAL 1)
        message(FATAL_ERROR "${deadband} must be a number in [0, 1)")
    endif()
endforeach()

if(NOT "${JOYSTICK_TIMEOUT_MS}" MATCHES "^[0-9]+$" OR
   JOYSTICK_TIMEOUT_MS LESS_EQUAL 0 OR
   JOYSTICK_TIMEOUT_MS GREATER 2147483647)
    message(FATAL_ERROR
        "JOYSTICK_TIMEOUT_MS must be an integer in [1, 2147483647]")
endif()

target_compile_definitions(KCAN-Controller PRIVATE WIFI_SSID=\"${WIFI_SSID}\") #"
target_compile_definitions(KCAN-Controller PRIVATE WIFI_PASSWORD=\"${WIFI_PASSWORD}\") #"
target_compile_definitions(KCAN-Controller PRIVATE KRPC_HOST=\"${KRPC_HOST}\") #"
target_compile_definitions(KCAN-Controller PRIVATE KRPC_PORT=${KRPC_PORT})
target_compile_definitions(KCAN-Controller PRIVATE
    KCAN_ROTATION_DEADBAND=${ROTATION_DEADBAND}
    KCAN_TRANSLATION_DEADBAND=${TRANSLATION_DEADBAND}
    KCAN_JOYSTICK_TIMEOUT_MS=${JOYSTICK_TIMEOUT_MS}
)

# Add the standard library to the build
target_link_libraries(KCAN-Controller
        pico_stdlib)

# Add the standard include files to the build
target_include_directories(KCAN-Controller PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}
)

# Add any user requested libraries
target_link_libraries(KCAN-Controller 
        hardware_spi
        pico_multicore
        pico_cyw43_arch_lwip_threadsafe_background
        mcp2515
        kcan_protocol
        )

pico_add_extra_outputs(KCAN-Controller)

