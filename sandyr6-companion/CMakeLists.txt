cmake_minimum_required(VERSION 3.20)
project(sandyr6-companion VERSION 0.8.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)

option(HALOT_COMPANION_BUILD_TESTS "Build offline companion unit & loopback WiFi tests" ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network)
find_package(OpenMP)
find_package(Threads REQUIRED)

include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/SandyR6Isa.cmake")

# Shared offline .cxdlpv4 + modular ISA/GPU core library (reused directly from SandyR6)
add_library(sandyr6_companion_core STATIC
    ../src/core/mesh.hpp
    ../src/core/mesh.cpp
    ../src/core/slicer_cxdlpv4.hpp
    ../src/core/slicer_cxdlpv4.cpp
    src/cxdlpv4_document.hpp
    src/cxdlpv4_document.cpp
    src/halot_websocket.hpp
    src/halot_websocket.cpp
    src/halot_wifi_client.hpp
    src/halot_wifi_client.cpp
)

sandyr6_configure_isa_target(sandyr6_companion_core "${CMAKE_CURRENT_SOURCE_DIR}/..")

target_include_directories(sandyr6_companion_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)

target_compile_options(sandyr6_companion_core PUBLIC
    -Wall -Wextra -Wpedantic
    $<$<CONFIG:Release>:-O3>
    $<$<CONFIG:RelWithDebInfo>:-O3 -g>
)

target_link_libraries(sandyr6_companion_core PUBLIC
    Qt6::Core
    Qt6::Network
    Threads::Threads
)
if(OpenMP_CXX_FOUND)
    target_link_libraries(sandyr6_companion_core PUBLIC OpenMP::OpenMP_CXX)
    target_compile_definitions(sandyr6_companion_core PUBLIC SANDYR6_HAS_OPENMP=1)
endif()

# Standalone 100% Offline SandyR6 Companion GUI
add_executable(sandyr6-companion
    src/main.cpp
    src/companion_window.hpp
    src/companion_window.cpp
)

target_link_libraries(sandyr6-companion PRIVATE
    sandyr6_companion_core
    Qt6::Widgets
    Qt6::Network
)

if(HALOT_COMPANION_BUILD_TESTS)
    enable_testing()
    add_executable(sandyr6_companion_tests tests/test_companion.cpp)
    target_compile_definitions(sandyr6_companion_tests PRIVATE
        SANDYR6_REF_CXDLP_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../test-stls/test1.stl_0.05_1.8_2026_12_09_20_56_00.cxdlpv4"
    )
    target_link_libraries(sandyr6_companion_tests PRIVATE sandyr6_companion_core Qt6::Core Qt6::Network)
    add_test(NAME sandyr6_companion_unit_tests COMMAND sandyr6_companion_tests)
endif()

install(TARGETS sandyr6-companion RUNTIME DESTINATION bin)
install(FILES sandyr6-companion.desktop DESTINATION share/applications)
