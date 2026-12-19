cmake_minimum_required(VERSION 3.20)
project(sandy_ai_native LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Threads REQUIRED)

set(SANDY_AI_ARCH "portable" CACHE STRING "Target CPU preset: portable | sandybridge | native")
if(SANDY_AI_ARCH STREQUAL "sandybridge")
    set(ARCH_FLAGS -O3 -march=sandybridge -mtune=sandybridge -mavx -msse4.2 -mpopcnt -mno-avx2 -mno-fma -fno-math-errno)
elseif(SANDY_AI_ARCH STREQUAL "native")
    set(ARCH_FLAGS -O3 -march=native -fno-math-errno)
else()
    set(ARCH_FLAGS -O3 -fno-math-errno)
endif()

add_library(sandy_ai_core STATIC
    src/json_mini.cpp
    src/config_ini.cpp
    src/cli_args.cpp
    src/paths.cpp
    src/parser_fence.cpp
    src/parser_targets.cpp
    src/parser_edits.cpp
    src/guard.cpp
    src/analytics.cpp
    src/analytics_fmt.cpp
    src/http_posix.cpp
    src/http_probes.cpp
    src/http_sse.cpp
    src/diff_lcs.cpp
    src/diff_writer.cpp
    src/session.cpp
    src/session_prompt.cpp
    src/session_dump.cpp
    src/commands.cpp
    src/commands_files.cpp
    src/tui_complete.cpp
    src/tui_complete_render.cpp
)
target_include_directories(sandy_ai_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(sandy_ai_core PRIVATE -Wall -Wextra -Wpedantic ${ARCH_FLAGS})
target_link_libraries(sandy_ai_core PUBLIC Threads::Threads)

add_executable(sandy-ai
    src/tui_term.cpp
    src/tui_transcript.cpp
    src/tui_render.cpp
    src/tui_sidebar.cpp
    src/tui_input.cpp
    src/runner.cpp
    src/main.cpp
)
target_compile_options(sandy-ai PRIVATE -Wall -Wextra -Wpedantic ${ARCH_FLAGS})
target_link_libraries(sandy-ai PRIVATE sandy_ai_core)

enable_testing()
add_executable(sandy_ai_tests
    tests/test_sandy_ai_native.cpp
    tests/test_sandy_ai_http.cpp
    tests/test_sandy_ai_features.cpp
)
target_compile_options(sandy_ai_tests PRIVATE -Wall -Wextra -Wpedantic ${ARCH_FLAGS})
target_link_libraries(sandy_ai_tests PRIVATE sandy_ai_core)
add_test(NAME sandy_ai_native_tests COMMAND sandy_ai_tests)
