cmake_minimum_required(VERSION 3.20)
project(sandyr6 VERSION 0.8.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)

option(SANDYR6_BUILD_TESTS "Build unit tests and ISA/GPU benchmarks" ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets OpenGL OpenGLWidgets)
find_package(OpenMP)
find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/SandyR6Isa.cmake")

# Core geometry & modular ISA/GPU library (headless, linkable by GUI, companion, and tests)
add_library(sandyr6_core STATIC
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

sandyr6_configure_isa_target(sandyr6_core "${CMAKE_CURRENT_SOURCE_DIR}")

target_include_directories(sandyr6_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(sandyr6_core PUBLIC
    -Wall -Wextra -Wpedantic
    $<$<CONFIG:Release>:-O3>
    $<$<CONFIG:RelWithDebInfo>:-O3 -g>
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

    add_executable(sandyr6_isa_gpu_tests tests/test_isa_gpu.cpp)
    target_link_libraries(sandyr6_isa_gpu_tests PRIVATE sandyr6_core)
    add_test(NAME sandyr6_isa_gpu_tests COMMAND sandyr6_isa_gpu_tests)
endif()

install(TARGETS sandyr6 RUNTIME DESTINATION bin)
install(FILES sandyr6.desktop DESTINATION share/applications)
