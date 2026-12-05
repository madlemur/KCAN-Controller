cmake_minimum_required(VERSION 3.13)

project(kcan_host_tests LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(CTest)

# The same optional features as the firmware build. CI runs the suite with
# every feature on and with every feature off.
foreach(feature FLIGHT_TELEMETRY MANEUVER_TELEMETRY RESOURCE_STREAMS NAVBALL READOUT)
    option(KCAN_FEATURE_${feature} "Build tests with ${feature}" ON)
    if(KCAN_FEATURE_${feature})
        add_compile_definitions(KCAN_FEATURE_${feature}=1)
    endif()
endforeach()

add_executable(kcan_protocol_test
    protocol_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../krpc_messages.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../can_tx.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../can_rx.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../session/stream_registry.cpp
)
target_include_directories(kcan_protocol_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
)
add_test(NAME kcan_protocol_test COMMAND kcan_protocol_test)

add_executable(kcan_freshness_test freshness_test.cpp)
target_include_directories(kcan_freshness_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
)
add_test(NAME kcan_freshness_test COMMAND kcan_freshness_test)

add_executable(kcan_navball_test
    navball_module_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../modules/navball/navball_module.cpp
)
target_include_directories(kcan_navball_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
    ${CMAKE_CURRENT_LIST_DIR}/../modules/navball
)
add_test(NAME kcan_navball_test COMMAND kcan_navball_test)

add_executable(kcan_navball_canvas_test
    rgb565_canvas_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../modules/navball/rgb565_canvas.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../modules/navball/demo_feed.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../modules/navball/navball_module.cpp
)
target_include_directories(kcan_navball_canvas_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
    ${CMAKE_CURRENT_LIST_DIR}/../modules/navball
)
add_test(NAME kcan_navball_canvas_test COMMAND kcan_navball_canvas_test)

add_executable(kcan_navball_golden_test
    navball_golden_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../modules/navball/navball_module.cpp
)
target_include_directories(kcan_navball_golden_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
    ${CMAKE_CURRENT_LIST_DIR}/../modules/navball
)
add_test(NAME kcan_navball_golden_test
    COMMAND kcan_navball_golden_test ${CMAKE_CURRENT_LIST_DIR}/navball_golden.txt)

add_executable(kcan_status_test
    status_module_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../modules/status/status_module.cpp
)
target_include_directories(kcan_status_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
    ${CMAKE_CURRENT_LIST_DIR}/../modules/status
)
add_test(NAME kcan_status_test COMMAND kcan_status_test)

add_executable(kcan_status_screen_test
    status_screen_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../modules/status/mono_canvas.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../modules/status/status_screen.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../modules/status/status_module.cpp
)
target_include_directories(kcan_status_screen_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
    ${CMAKE_CURRENT_LIST_DIR}/../modules/status
)
add_test(NAME kcan_status_screen_test COMMAND kcan_status_screen_test)

add_executable(kcan_joystick_test
    joystick_module_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../modules/joystick/joystick_module.cpp
)
target_include_directories(kcan_joystick_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
    ${CMAKE_CURRENT_LIST_DIR}/../modules/joystick
)
add_test(NAME kcan_joystick_test COMMAND kcan_joystick_test)

add_executable(kcan_readout_test
    readout_module_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../modules/readout/readout_module.cpp
)
target_include_directories(kcan_readout_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
    ${CMAKE_CURRENT_LIST_DIR}/../modules/readout
)
add_test(NAME kcan_readout_test COMMAND kcan_readout_test)

add_executable(kcan_byte_stream_test
    byte_stream_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../krpc_client.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../krpc_messages.cpp
)
target_include_directories(kcan_byte_stream_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
)
add_test(NAME kcan_byte_stream_test COMMAND kcan_byte_stream_test)

add_executable(kcan_transport_framing_test
    transport_framing_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../krpc_message_framer.cpp
)
target_include_directories(kcan_transport_framing_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
)
add_test(NAME kcan_transport_framing_test COMMAND kcan_transport_framing_test)

add_executable(kcan_transport_backend_test
    transport_backend_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../krpc_transport.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../krpc_message_framer.cpp
)
target_include_directories(kcan_transport_backend_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
)
add_test(NAME kcan_transport_backend_test COMMAND kcan_transport_backend_test)

add_executable(kcan_stream_operations_test
    krpc_stream_operations_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../app/krpc_stream_operations.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../krpc_client.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../krpc_messages.cpp
)
target_include_directories(kcan_stream_operations_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
)
add_test(NAME kcan_stream_operations_test
    COMMAND kcan_stream_operations_test)

add_executable(kcan_resource_catalog_publisher_test
    resource_catalog_publisher_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../app/resource_catalog_publisher.cpp
)
target_include_directories(kcan_resource_catalog_publisher_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
    ${CMAKE_CURRENT_LIST_DIR}/..
)
add_test(NAME kcan_resource_catalog_publisher_test
    COMMAND kcan_resource_catalog_publisher_test)

add_executable(kcan_control_bridge_test
    control_bridge_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../session/control_bridge.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../session/control_handler.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../krpc_client.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../krpc_messages.cpp
)
target_include_directories(kcan_control_bridge_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
    ${CMAKE_CURRENT_LIST_DIR}/..
)
add_test(NAME kcan_control_bridge_test COMMAND kcan_control_bridge_test)

set(kcan_vessel_stream_manager_test_sources
    vessel_stream_manager_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../session/vessel_stream_manager.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../session/vessel_stream_configurator.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../session/stream_registry.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../features/maneuver.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../features/resource_stream.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../features/flight_telemetry.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../features/readout_telemetry.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../krpc_messages.cpp
)
add_executable(kcan_vessel_stream_manager_test
    ${kcan_vessel_stream_manager_test_sources}
    ${CMAKE_CURRENT_LIST_DIR}/../features/navball_status.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../features/navball_direction.cpp
)
target_include_directories(kcan_vessel_stream_manager_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
    ${CMAKE_CURRENT_LIST_DIR}/..
)
add_test(NAME kcan_vessel_stream_manager_test
    COMMAND kcan_vessel_stream_manager_test)
add_executable(kcan_vessel_stream_manager_no_navball_test
    ${kcan_vessel_stream_manager_test_sources}
)
target_include_directories(kcan_vessel_stream_manager_no_navball_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
    ${CMAKE_CURRENT_LIST_DIR}/..
)
# Built without navball whatever the global option says.
target_compile_options(kcan_vessel_stream_manager_no_navball_test PRIVATE
    -UKCAN_FEATURE_NAVBALL)
add_test(NAME kcan_vessel_stream_manager_no_navball_test
    COMMAND kcan_vessel_stream_manager_no_navball_test)

if(KCAN_FEATURE_NAVBALL)
    add_executable(kcan_navball_status_feature_test
        navball_status_feature_test.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../session/stream_registry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../session/feature_host.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../session/stream_update_processor.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../features/navball_status.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../features/navball_direction.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../features/resource_stream.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../features/flight_telemetry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../features/readout_telemetry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../features/maneuver.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../krpc_messages.cpp
    )
    target_include_directories(kcan_navball_status_feature_test PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/../include
        ${CMAKE_CURRENT_LIST_DIR}/..
    )
    add_test(NAME kcan_navball_status_feature_test
        COMMAND kcan_navball_status_feature_test)
endif()

add_executable(kcan_telemetry_feature_test
    telemetry_feature_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../session/stream_registry.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../features/flight_telemetry.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../features/maneuver.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../krpc_messages.cpp
)
target_include_directories(kcan_telemetry_feature_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
    ${CMAKE_CURRENT_LIST_DIR}/..
)
add_test(NAME kcan_telemetry_feature_test
    COMMAND kcan_telemetry_feature_test)

add_executable(kcan_krpc_session_test
    krpc_session_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../session/krpc_session.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../krpc_connection_handshake.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../krpc_messages.cpp
)
target_include_directories(kcan_krpc_session_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
)
add_test(NAME kcan_krpc_session_test
    COMMAND kcan_krpc_session_test)

add_executable(kcan_snapshot_protocol_test
    snapshot_protocol_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../modules/navball/navball_module.cpp
)
target_include_directories(kcan_snapshot_protocol_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
    ${CMAKE_CURRENT_LIST_DIR}/../modules/navball
)
add_test(NAME kcan_snapshot_protocol_test COMMAND kcan_snapshot_protocol_test)

add_executable(kcan_periodic_signals_test periodic_signals_test.cpp)
target_include_directories(kcan_periodic_signals_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
)
add_test(NAME kcan_periodic_signals_test COMMAND kcan_periodic_signals_test)
