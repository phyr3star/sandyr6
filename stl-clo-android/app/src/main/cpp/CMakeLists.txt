cmake_minimum_required(VERSION 3.22.1)
project(stlclo_android VERSION 0.6.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(STLCLO_ANDROID_HOST_TESTS "Build standalone host unit tests for the NEON-refactored core (non-Android host)" OFF)

find_package(Threads REQUIRED)
find_package(OpenMP)

# Target: vivo V60 Lite 5G — MediaTek Dimensity 7360-Turbo (4x Cortex-A78 @ 2.5GHz + 4x Cortex-A55 @ 2.0GHz)
# ARMv8.2-A 64-bit (arm64-v8a) with NEON + FMA + FP16 + DotProd + Hardware CRC32
set(STLCLO_ARM_FLAGS)
if(ANDROID AND CMAKE_ANDROID_ARCH_ABI STREQUAL "arm64-v8a")
    list(APPEND STLCLO_ARM_FLAGS
        -march=armv8.2-a+fp16+dotprod+crc
        -mtune=cortex-a78
        -fno-math-errno
    )
endif()

add_library(stlclo_android_core STATIC
    core/neon_math.hpp
    core/neon_math.cpp
    core/avx_math.hpp
    core/memory_budget.hpp
    core/memory_budget.cpp
    core/mesh.hpp
    core/mesh.cpp
    core/primitives.hpp
    core/primitives.cpp
    core/mesh_ops.hpp
    core/mesh_ops.cpp
    core/csg.hpp
    core/csg.cpp
    core/stl_io.hpp
    core/stl_io.cpp
    core/obj_io.hpp
    core/obj_io.cpp
    core/supports.hpp
    core/supports.cpp
    core/slicer_cxdlpv4.hpp
    core/slicer_cxdlpv4.cpp
    core/structural_calc.hpp
    core/structural_calc.cpp
    core/cure_calc.hpp
    core/cure_calc.cpp
    core/uv_sim.hpp
    core/uv_sim.cpp
    core/scene.hpp
    core/scene.cpp
)

target_include_directories(stlclo_android_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(stlclo_android_core PUBLIC
    -Wall -Wextra -Wpedantic
    $<$<CONFIG:Release>:-O3>
    ${STLCLO_ARM_FLAGS}
)
target_link_libraries(stlclo_android_core PUBLIC Threads::Threads)
if(OpenMP_CXX_FOUND)
    target_link_libraries(stlclo_android_core PUBLIC OpenMP::OpenMP_CXX)
    target_compile_definitions(stlclo_android_core PUBLIC STLCLO_HAS_OPENMP=1)
    if(ANDROID)
        target_link_options(stlclo_android_core INTERFACE -static-openmp)
    endif()
endif()

if(ANDROID)
    add_library(stlclo_android SHARED
        renderer/gles3_viewport.hpp
        renderer/gles3_viewport.cpp
        jni/native_bridge.cpp
    )
    target_link_libraries(stlclo_android PRIVATE
        stlclo_android_core
        GLESv3
        EGL
        android
        log
    )
    # Android 15 (API 35) 16 KB ELF page alignment requirement
    target_link_options(stlclo_android PRIVATE -Wl,-z,max-page-size=16384)
endif()

if(STLCLO_ANDROID_HOST_TESTS)
    enable_testing()
    add_executable(stlclo_android_core_tests tests/test_android_core.cpp)
    target_link_libraries(stlclo_android_core_tests PRIVATE stlclo_android_core)
    add_test(NAME android_core_tests COMMAND stlclo_android_core_tests)
endif()
