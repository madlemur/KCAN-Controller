cmake_minimum_required(VERSION 3.13)

project(kcan_host_tests LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(CTest)
find_package(Threads REQUIRED)

add_library(kcan_test_krpc STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../krpc_client.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../krpc_messages.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../krpc_message_framer.cpp
)
target_include_directories(kcan_test_krpc PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../include
)

function(kcan_add_host_test target)
    set(options LINK_KRPC)
    set(one_value_args TIMEOUT)
    set(multi_value_args SOURCES INCLUDE_DIRS LINK_LIBRARIES COMMAND)
    cmake_parse_arguments(TEST "${options}" "${one_value_args}"
        "${multi_value_args}" ${ARGN})

    add_executable(${target} ${TEST_SOURCES})
    target_include_directories(${target} PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/../include
        ${CMAKE_CURRENT_LIST_DIR}/..
        ${TEST_INCLUDE_DIRS}
    )
    if(TEST_LINK_KRPC)
        target_link_libraries(${target} PRIVATE kcan_test_krpc)
    endif()
    if(TEST_LINK_LIBRARIES)
        target_link_libraries(${target} PRIVATE ${TEST_LINK_LIBRARIES})
    endif()

    if(TEST_COMMAND)
        add_test(NAME ${target} COMMAND ${TEST_COMMAND})
    else()
        add_test(NAME ${target} COMMAND ${target})
    endif()
    if(TEST_TIMEOUT)
        set_tests_properties(${target} PROPERTIES TIMEOUT ${TEST_TIMEOUT})
    endif()
endfunction()

kcan_add_host_test(kcan_concurrency_test
    SOURCES can_concurrency_test.cpp
    LINK_LIBRARIES Threads::Threads
    TIMEOUT 30)

kcan_add_host_test(kcan_protocol_test
    SOURCES protocol_test.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../can_tx.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../can_rx.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../session/stream_registry.cpp
    LINK_KRPC)

kcan_add_host_test(kcan_freshness_test
    SOURCES freshness_test.cpp)

kcan_add_host_test(kcan_twai_transport_test
    SOURCES twai_transport_test.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../modules/esp32/twai_transport.cpp
    INCLUDE_DIRS
        ${CMAKE_CURRENT_LIST_DIR}/fakes
        ${CMAKE_CURRENT_LIST_DIR}/../modules/esp32)

kcan_add_host_test(kcan_navball_test
    SOURCES navball_module_test.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../modules/navball/navball_module.cpp
    INCLUDE_DIRS ${CMAKE_CURRENT_LIST_DIR}/../modules/navball)

kcan_add_host_test(kcan_navball_canvas_test
    SOURCES rgb565_canvas_test.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../modules/navball/rgb565_canvas.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../modules/navball/demo_feed.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../modules/navball/navball_module.cpp
    INCLUDE_DIRS ${CMAKE_CURRENT_LIST_DIR}/../modules/navball)

kcan_add_host_test(kcan_navball_golden_test
    SOURCES navball_golden_test.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../modules/navball/navball_module.cpp
    INCLUDE_DIRS ${CMAKE_CURRENT_LIST_DIR}/../modules/navball
    COMMAND kcan_navball_golden_test ${CMAKE_CURRENT_LIST_DIR}/navball_golden.txt)

kcan_add_host_test(kcan_status_test
    SOURCES status_module_test.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../modules/status/status_module.cpp
    INCLUDE_DIRS ${CMAKE_CURRENT_LIST_DIR}/../modules/status)

kcan_add_host_test(kcan_status_screen_test
    SOURCES status_screen_test.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../modules/status/mono_canvas.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../modules/status/status_screen.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../modules/status/status_module.cpp
    INCLUDE_DIRS ${CMAKE_CURRENT_LIST_DIR}/../modules/status)

kcan_add_host_test(kcan_joystick_test
    SOURCES joystick_module_test.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../modules/joystick/joystick_module.cpp
    INCLUDE_DIRS ${CMAKE_CURRENT_LIST_DIR}/../modules/joystick)

kcan_add_host_test(kcan_readout_test
    SOURCES readout_module_test.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../modules/readout/readout_module.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../modules/readout/max7219.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../modules/readout/legend.cpp
    INCLUDE_DIRS ${CMAKE_CURRENT_LIST_DIR}/../modules/readout)

kcan_add_host_test(kcan_byte_stream_test
    SOURCES byte_stream_test.cpp
    LINK_KRPC)

kcan_add_host_test(kcan_transport_framing_test
    SOURCES transport_framing_test.cpp
    LINK_KRPC)

kcan_add_host_test(kcan_transport_backend_test
    SOURCES transport_backend_test.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../krpc_transport.cpp
    LINK_KRPC)

kcan_add_host_test(kcan_stream_operations_test
    SOURCES krpc_stream_operations_test.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../app/krpc_stream_operations.cpp
    LINK_KRPC)

kcan_add_host_test(kcan_resource_catalog_publisher_test
    SOURCES resource_catalog_publisher_test.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../app/resource_catalog_publisher.cpp)

kcan_add_host_test(kcan_control_bridge_test
    SOURCES control_bridge_test.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../session/control_bridge.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../session/control_handler.cpp
    LINK_KRPC)

kcan_add_host_test(kcan_vessel_stream_configurator_test
    SOURCES vessel_stream_configurator_test.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../session/vessel_stream_configurator.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../session/stream_registry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../features/maneuver.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../features/resource_stream.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../features/flight_telemetry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../features/readout_telemetry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../features/navball_status.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../features/navball_direction.cpp
    LINK_KRPC)

kcan_add_host_test(kcan_navball_status_feature_test
    SOURCES navball_status_feature_test.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../session/stream_registry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../session/feature_host.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../session/stream_update_processor.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../features/navball_status.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../features/navball_direction.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../features/resource_stream.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../features/flight_telemetry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../features/readout_telemetry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../features/maneuver.cpp
    LINK_KRPC)

kcan_add_host_test(kcan_telemetry_feature_test
    SOURCES telemetry_feature_test.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../session/stream_registry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../features/flight_telemetry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../features/maneuver.cpp
    LINK_KRPC)

kcan_add_host_test(kcan_krpc_session_test
    SOURCES krpc_session_test.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../session/krpc_session.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../krpc_connection_handshake.cpp
    LINK_KRPC)

kcan_add_host_test(kcan_snapshot_protocol_test
    SOURCES snapshot_protocol_test.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../modules/navball/navball_module.cpp
    INCLUDE_DIRS ${CMAKE_CURRENT_LIST_DIR}/../modules/navball)

kcan_add_host_test(kcan_periodic_signals_test
    SOURCES periodic_signals_test.cpp)
