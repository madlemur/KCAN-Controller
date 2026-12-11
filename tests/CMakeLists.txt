cmake_minimum_required(VERSION 3.13)

project(kcan_host_tests LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(CTest)
find_package(Threads REQUIRED)

add_executable(kcan_concurrency_test can_concurrency_test.cpp)
target_include_directories(kcan_concurrency_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
)
target_link_libraries(kcan_concurrency_test PRIVATE Threads::Threads)
add_test(NAME kcan_concurrency_test COMMAND kcan_concurrency_test)
set_tests_properties(kcan_concurrency_test PROPERTIES TIMEOUT 30)

add_library(kcan_test_krpc STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../krpc_client.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../krpc_messages.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../krpc_message_framer.cpp
)
target_include_directories(kcan_test_krpc PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../include
)

add_executable(kcan_protocol_test
    protocol_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../can_tx.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../can_rx.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../session/stream_registry.cpp
)
target_link_libraries(kcan_protocol_test PRIVATE kcan_test_krpc)
add_test(NAME kcan_protocol_test COMMAND kcan_protocol_test)

add_executable(kcan_freshness_test freshness_test.cpp)
target_include_directories(kcan_freshness_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
)
add_test(NAME kcan_freshness_test COMMAND kcan_freshness_test)

add_executable(kcan_twai_transport_test
    twai_transport_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../modules/esp32/twai_transport.cpp
)
target_include_directories(kcan_twai_transport_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/fakes
    ${CMAKE_CURRENT_LIST_DIR}/../include
    ${CMAKE_CURRENT_LIST_DIR}/../modules/esp32
)
add_test(NAME kcan_twai_transport_test COMMAND kcan_twai_transport_test)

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
    ${CMAKE_CURRENT_LIST_DIR}/../modules/readout/max7219.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../modules/readout/legend.cpp
)
target_include_directories(kcan_readout_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
    ${CMAKE_CURRENT_LIST_DIR}/../modules/readout
)
add_test(NAME kcan_readout_test COMMAND kcan_readout_test)

add_executable(kcan_byte_stream_test
    byte_stream_test.cpp
)
target_link_libraries(kcan_byte_stream_test PRIVATE kcan_test_krpc)
add_test(NAME kcan_byte_stream_test COMMAND kcan_byte_stream_test)

add_executable(kcan_transport_framing_test
    transport_framing_test.cpp
)
target_link_libraries(kcan_transport_framing_test PRIVATE kcan_test_krpc)
add_test(NAME kcan_transport_framing_test COMMAND kcan_transport_framing_test)

add_executable(kcan_transport_backend_test
    transport_backend_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../krpc_transport.cpp
)
target_link_libraries(kcan_transport_backend_test PRIVATE kcan_test_krpc)
add_test(NAME kcan_transport_backend_test COMMAND kcan_transport_backend_test)

add_executable(kcan_stream_operations_test
    krpc_stream_operations_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../app/krpc_stream_operations.cpp
)
target_link_libraries(kcan_stream_operations_test PRIVATE kcan_test_krpc)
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
)
target_link_libraries(kcan_control_bridge_test PRIVATE kcan_test_krpc)
target_include_directories(kcan_control_bridge_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/..
)
add_test(NAME kcan_control_bridge_test COMMAND kcan_control_bridge_test)

add_executable(kcan_vessel_stream_configurator_test
    vessel_stream_configurator_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../session/vessel_stream_configurator.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../session/stream_registry.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../features/maneuver.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../features/resource_stream.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../features/flight_telemetry.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../features/readout_telemetry.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../features/navball_status.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../features/navball_direction.cpp
)
target_link_libraries(kcan_vessel_stream_configurator_test PRIVATE kcan_test_krpc)
target_include_directories(kcan_vessel_stream_configurator_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/..
)
add_test(NAME kcan_vessel_stream_configurator_test
    COMMAND kcan_vessel_stream_configurator_test)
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
)
target_link_libraries(kcan_navball_status_feature_test PRIVATE kcan_test_krpc)
target_include_directories(kcan_navball_status_feature_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/..
)
add_test(NAME kcan_navball_status_feature_test
    COMMAND kcan_navball_status_feature_test)

add_executable(kcan_telemetry_feature_test
    telemetry_feature_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../session/stream_registry.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../features/flight_telemetry.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../features/maneuver.cpp
)
target_link_libraries(kcan_telemetry_feature_test PRIVATE kcan_test_krpc)
target_include_directories(kcan_telemetry_feature_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/..
)
add_test(NAME kcan_telemetry_feature_test
    COMMAND kcan_telemetry_feature_test)

add_executable(kcan_krpc_session_test
    krpc_session_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../session/krpc_session.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../krpc_connection_handshake.cpp
)
target_link_libraries(kcan_krpc_session_test PRIVATE kcan_test_krpc)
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
