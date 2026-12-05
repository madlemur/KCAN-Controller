# KCAN Controller build configuration.
# Author: Kenneth Cummins
# SPDX-License-Identifier: GPL-3.0-only

# Generated Cmake Pico project file

cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
add_compile_options(-Wall -Wextra)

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

set(OLED_I2C_BUS "0" CACHE STRING "I2C bus for the SH1106 OLED (0 or 1)")
set(OLED_I2C_SDA_PIN "4" CACHE STRING "OLED I2C SDA GPIO")
set(OLED_I2C_SCL_PIN "5" CACHE STRING "OLED I2C SCL GPIO")
set(OLED_I2C_ADDRESS "0x3C" CACHE STRING "SH1106 I2C address")
set(JOYSTICK_TIMEOUT_MS "500" CACHE STRING
    "Time without joystick samples before clearing its axes (milliseconds)")
option(KCAN_FEATURE_FLIGHT_TELEMETRY
    "Subscribe to altitude, speed, and vertical-speed kRPC streams" ON)
option(KCAN_FEATURE_MANEUVER_TELEMETRY
    "Subscribe to stage and maneuver delta-v kRPC streams" ON)
option(KCAN_FEATURE_RESOURCE_STREAMS
    "Subscribe to vessel resource amount and capacity kRPC streams" ON)
option(KCAN_FEATURE_NAVBALL
    "Subscribe to navball status and direction kRPC streams" ON)
option(KCAN_FEATURE_READOUT
    "Subscribe to four-row readout telemetry" ON)

message(STATUS "KCAN flight telemetry: ${KCAN_FEATURE_FLIGHT_TELEMETRY}")
message(STATUS "KCAN maneuver telemetry: ${KCAN_FEATURE_MANEUVER_TELEMETRY}")
message(STATUS "KCAN resource streams: ${KCAN_FEATURE_RESOURCE_STREAMS}")
message(STATUS "KCAN navball: ${KCAN_FEATURE_NAVBALL}")
message(STATUS "KCAN readout: ${KCAN_FEATURE_READOUT}")

if(NOT "${JOYSTICK_TIMEOUT_MS}" MATCHES "^[0-9]+$" OR
   JOYSTICK_TIMEOUT_MS LESS_EQUAL 0 OR
   JOYSTICK_TIMEOUT_MS GREATER 2147483647)
    message(FATAL_ERROR
        "JOYSTICK_TIMEOUT_MS must be an integer in [1, 2147483647]")
endif()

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

add_library(kcan_status STATIC status_display.cpp)
target_include_directories(kcan_status PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}
)
target_compile_definitions(kcan_status PRIVATE
    OLED_I2C_BUS=${OLED_I2C_BUS}
    OLED_I2C_SDA_PIN=${OLED_I2C_SDA_PIN}
    OLED_I2C_SCL_PIN=${OLED_I2C_SCL_PIN}
    OLED_I2C_ADDRESS=${OLED_I2C_ADDRESS}
)
target_link_libraries(kcan_status PUBLIC
    pico_stdlib
    hardware_i2c
)

add_library(kcan_can STATIC
    can_controller.cpp
    can_tx.cpp
    can_rx.cpp
)
if(KCAN_FEATURE_FLIGHT_TELEMETRY)
    target_compile_definitions(kcan_can PRIVATE KCAN_FEATURE_FLIGHT_TELEMETRY=1)
endif()
if(KCAN_FEATURE_MANEUVER_TELEMETRY)
    target_compile_definitions(kcan_can PRIVATE KCAN_FEATURE_MANEUVER_TELEMETRY=1)
endif()
if(KCAN_FEATURE_RESOURCE_STREAMS)
    target_compile_definitions(kcan_can PRIVATE KCAN_FEATURE_RESOURCE_STREAMS=1)
endif()
if(KCAN_FEATURE_NAVBALL)
    target_compile_definitions(kcan_can PRIVATE KCAN_FEATURE_NAVBALL=1)
endif()
if(KCAN_FEATURE_READOUT)
    target_compile_definitions(kcan_can PRIVATE KCAN_FEATURE_READOUT=1)
endif()
target_include_directories(kcan_can PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}
)
target_link_libraries(kcan_can PUBLIC
    pico_stdlib
    hardware_spi
    pico_multicore
    pico_sync
    mcp2515
    kcan_status
    kcan_protocol
)

add_library(kcan_krpc STATIC
    krpc_stream.cpp
    app/wifi_link.cpp
    app/krpc_stream_operations.cpp
    app/resource_catalog_publisher.cpp
    app/pico_vessel_configuration_operations.cpp
    app/pico_stream_update_hooks.cpp
    session/stream_registry.cpp
    session/feature_host.cpp
    session/krpc_session.cpp
    features/resource_stream.cpp
    features/flight_telemetry.cpp
    features/maneuver.cpp
    session/control_bridge.cpp
    session/control_handler.cpp
    session/vessel_stream_configurator.cpp
    session/stream_update_processor.cpp
    session/vessel_stream_manager.cpp
    krpc_connection_handshake.cpp
    krpc_transport.cpp
    krpc_lwip_tcp_backend.cpp
    krpc_message_framer.cpp
    krpc_messages.cpp
    krpc_client.cpp
)
if(KCAN_FEATURE_NAVBALL)
    target_sources(kcan_krpc PRIVATE
        features/navball_status.cpp
        features/navball_direction.cpp
    )
endif()
if(KCAN_FEATURE_READOUT)
    target_sources(kcan_krpc PRIVATE features/readout_telemetry.cpp)
endif()
target_include_directories(kcan_krpc PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}
)
target_compile_definitions(kcan_krpc PRIVATE
    KCAN_JOYSTICK_TIMEOUT_MS=${JOYSTICK_TIMEOUT_MS}
)
if(KCAN_FEATURE_FLIGHT_TELEMETRY)
    target_compile_definitions(kcan_krpc PRIVATE KCAN_FEATURE_FLIGHT_TELEMETRY=1)
endif()
if(KCAN_FEATURE_MANEUVER_TELEMETRY)
    target_compile_definitions(kcan_krpc PRIVATE KCAN_FEATURE_MANEUVER_TELEMETRY=1)
endif()
if(KCAN_FEATURE_RESOURCE_STREAMS)
    target_compile_definitions(kcan_krpc PRIVATE KCAN_FEATURE_RESOURCE_STREAMS=1)
endif()
if(KCAN_FEATURE_NAVBALL)
    target_compile_definitions(kcan_krpc PRIVATE KCAN_FEATURE_NAVBALL=1)
endif()
if(KCAN_FEATURE_READOUT)
    target_compile_definitions(kcan_krpc PRIVATE KCAN_FEATURE_READOUT=1)
endif()
target_link_libraries(kcan_krpc PUBLIC
    pico_stdlib
    pico_cyw43_arch_lwip_threadsafe_background
    pico_sync
    kcan_status
    kcan_can
    kcan_protocol
)

# Add executable. Default name is the project name, version 0.1

add_executable(KCAN-Controller
        KCAN-Controller.cpp
)

pico_set_program_name(KCAN-Controller "KCAN-Controller")
pico_set_program_version(KCAN-Controller "0.1")

# Modify the below lines to enable/disable output over UART/USB
pico_enable_stdio_uart(KCAN-Controller 0)
pico_enable_stdio_usb(KCAN-Controller 1)


target_compile_definitions(KCAN-Controller PRIVATE
    KCAN_JOYSTICK_TIMEOUT_MS=${JOYSTICK_TIMEOUT_MS}
    OLED_I2C_BUS=${OLED_I2C_BUS}
    OLED_I2C_SDA_PIN=${OLED_I2C_SDA_PIN}
    OLED_I2C_SCL_PIN=${OLED_I2C_SCL_PIN}
    OLED_I2C_ADDRESS=${OLED_I2C_ADDRESS}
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
        hardware_i2c
        pico_multicore
        kcan_krpc
        kcan_can
        kcan_status
        kcan_protocol
        )

pico_add_extra_outputs(KCAN-Controller)

