cmake_minimum_required(VERSION 3.22.1)
project(sandyr6_companion_android VERSION 0.6.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(HALOT_ANDROID_HOST_TESTS "Build standalone host unit tests for the ARM64 NEON core" OFF)

find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)

# Target: vivo V60 Lite 5G — MediaTek Dimensity 7360-Turbo (4x Cortex-A78 @ 2.5GHz + 4x Cortex-A55 @ 2.0GHz)
# ARMv8.2-A 64-bit (arm64-v8a) with NEON + FMA + FP16 + DotProd + Hardware CRC32
set(HALOT_ARM_FLAGS)
if(ANDROID AND CMAKE_ANDROID_ARCH_ABI STREQUAL "arm64-v8a")
    list(APPEND HALOT_ARM_FLAGS
        -march=armv8.2-a+fp16+dotprod+crc
        -mtune=cortex-a78
        -fno-math-errno
    )
endif()

add_library(halot_neon_core STATIC
    halot_neon_core.hpp
    halot_neon_core.cpp
)

target_include_directories(halot_neon_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(halot_neon_core PUBLIC
    -Wall -Wextra -Wpedantic
    $<$<CONFIG:Release>:-O3>
    ${HALOT_ARM_FLAGS}
)
target_link_libraries(halot_neon_core PUBLIC ZLIB::ZLIB Threads::Threads)

if(ANDROID)
    add_library(sandyr6_companion_android SHARED
        jni_bridge.cpp
    )
    target_link_libraries(sandyr6_companion_android PRIVATE
        halot_neon_core
        android
        log
    )
    # Android 15 (API 35) 16 KB ELF page alignment requirement
    target_link_options(sandyr6_companion_android PRIVATE -Wl,-z,max-page-size=16384)
endif()

if(HALOT_ANDROID_HOST_TESTS)
    enable_testing()
    add_executable(halot_android_core_tests tests/test_android_companion_core.cpp)
    target_compile_definitions(halot_android_core_tests PRIVATE
        SANDYR6_REF_CXDLP_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../../../../../test-stls/test1.stl_0.05_1.8_2026_12_09_20_56_00.cxdlpv4"
    )
    target_link_libraries(halot_android_core_tests PRIVATE halot_neon_core)
    add_test(NAME halot_android_core_tests COMMAND halot_android_core_tests)
endif()
