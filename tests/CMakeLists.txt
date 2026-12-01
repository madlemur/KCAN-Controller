cmake_minimum_required(VERSION 3.13)

project(kcan_host_tests LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(CTest)

add_executable(kcan_protocol_test
    protocol_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../krpc_messages.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../can_tx.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../can_rx.cpp
)
target_include_directories(kcan_protocol_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../include
)
add_test(NAME kcan_protocol_test COMMAND kcan_protocol_test)
