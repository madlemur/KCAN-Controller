cmake_minimum_required(VERSION 3.13)

project(kcan_joystick_input LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(ROTATION_DEADBAND "0.05" CACHE STRING
    "Rotational joystick axial deadband (0 <= value < 1)")
set(TRANSLATION_DEADBAND "0.05" CACHE STRING
    "Translational joystick axial deadband (0 <= value < 1)")

foreach(deadband ROTATION_DEADBAND TRANSLATION_DEADBAND)
    if(NOT "${${deadband}}" MATCHES
       "^([0-9]+(\\.[0-9]*)?|\\.[0-9]+)$" OR
       "${${deadband}}" LESS 0 OR "${${deadband}}" GREATER_EQUAL 1)
        message(FATAL_ERROR "${deadband} must be a number in [0, 1)")
    endif()
endforeach()

add_library(kcan_joystick_input STATIC joystick_module.cpp)
target_include_directories(kcan_joystick_input PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}
    ${CMAKE_CURRENT_LIST_DIR}/../../include
)
target_compile_definitions(kcan_joystick_input PRIVATE
    KCAN_JOYSTICK_ROTATION_DEADBAND=${ROTATION_DEADBAND}
    KCAN_JOYSTICK_TRANSLATION_DEADBAND=${TRANSLATION_DEADBAND}
)

include(CTest)
if(BUILD_TESTING)
    add_executable(kcan_joystick_input_test
        ${CMAKE_CURRENT_LIST_DIR}/../../tests/joystick_module_test.cpp
    )
    target_link_libraries(kcan_joystick_input_test PRIVATE kcan_joystick_input)
    add_test(NAME kcan_joystick_input_test COMMAND kcan_joystick_input_test)
endif()
