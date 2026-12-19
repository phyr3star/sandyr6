cmake_minimum_required(VERSION 3.20)
project(sandyr6 VERSION 0.7.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)

option(SANDYR6_TARGET_SANDYBRIDGE "Compile strictly for Intel Core i5-2520M (Sandy Bridge AVX 1.0, no AVX2/FMA)" ON)
option(SANDYR6_BUILD_TESTS "Build unit tests and AVX benchmarks" ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets OpenGL OpenGLWidgets)
find_package(OpenMP)
find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)

# Compiler flags targeting Intel Core i5-2520M (Sandy Bridge: AVX 1.0, SSE4.2, POPCNT, AES; NO AVX2, NO FMA)
set(SANDYR6_ARCH_FLAGS)
if(SANDYR6_TARGET_SANDYBRIDGE)
    list(APPEND SANDYR6_ARCH_FLAGS
        -march=sandybridge
        -mtune=sandybridge
        -mavx
        -msse4.2
        -mpopcnt
        -mno-avx2
        -mno-fma
        -fno-math-errno
    )
endif()

# Core geometry & AVX library (headless, linkable by both GUI and tests)
add_library(sandyr6_core STATIC
    src/core/avx_math.hpp
    src/core/avx_math.cpp
    src/core/memory_budget.hpp
    src/core/memory_budget.cpp
    src/core/mesh.hpp
    src/core/mesh.cpp
    src/core/stl_io.hpp
    src/core/stl_io.cpp
    src/core/obj_io.hpp
    src/core/obj_io.cpp
    src/core/primitives.hpp
    src/core/primitives.cpp
    src/core/bolt_factory.hpp
    src/core/bolt_factory.cpp
    src/core/mesh_ops.hpp
    src/core/mesh_ops.cpp
    src/core/csg.hpp
    src/core/csg.cpp
    src/core/slicer_cxdlpv4.hpp
    src/core/slicer_cxdlpv4.cpp
    src/core/supports.hpp
    src/core/supports.cpp
    src/core/structural_calc.hpp
    src/core/structural_calc.cpp
    src/core/cure_calc.hpp
    src/core/cure_calc.cpp
    src/core/uv_sim.hpp
    src/core/uv_sim.cpp
    src/core/scene.hpp
    src/core/scene.cpp
    src/core/project_io.hpp
    src/core/project_io.cpp
)

target_include_directories(sandyr6_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(sandyr6_core PUBLIC
    -Wall -Wextra -Wpedantic
    $<$<CONFIG:Release>:-O3>
    $<$<CONFIG:RelWithDebInfo>:-O3 -g>
    ${SANDYR6_ARCH_FLAGS}
)
target_link_libraries(sandyr6_core PUBLIC Threads::Threads ZLIB::ZLIB)
if(OpenMP_CXX_FOUND)
    target_link_libraries(sandyr6_core PUBLIC OpenMP::OpenMP_CXX)
    target_compile_definitions(sandyr6_core PUBLIC SANDYR6_HAS_OPENMP=1)
endif()

# GUI Application (Qt6 Widgets + OpenGL 3.3 Core + Native Wayland)
add_executable(sandyr6
    src/main.cpp
    src/ui/viewport.hpp
    src/ui/viewport.cpp
    src/ui/main_window.hpp
    src/ui/main_window.cpp
)

target_link_libraries(sandyr6 PRIVATE
    sandyr6_core
    Qt6::Widgets
    Qt6::OpenGL
    Qt6::OpenGLWidgets
)

if(SANDYR6_BUILD_TESTS)
    enable_testing()
    add_executable(sandyr6_tests tests/test_core.cpp)
    target_link_libraries(sandyr6_tests PRIVATE sandyr6_core)
    add_test(NAME sandyr6_unit_tests COMMAND sandyr6_tests)
endif()

install(TARGETS sandyr6 RUNTIME DESTINATION bin)
install(FILES sandyr6.desktop DESTINATION share/applications)
