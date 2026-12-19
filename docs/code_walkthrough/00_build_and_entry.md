# 00 — Build System, Application Entry Point, and Desktop Integration

This walkthrough covers the build configuration, executable entry point, and Linux desktop integration of **SandyR6 v0.3**:

1. `CMakeLists.txt` (lines 1–94)
2. `src/main.cpp` (lines 1–76)
3. `sandyr6.desktop` (lines 1–11)

It is written as a ground-up technical guide: whenever a C/C++ or Linux systems concept appears (`argc`/`argv`, null-terminated strings, POSIX environment variables, C locale, static libraries vs. executables, compiler ISA flags, OpenGL framebuffer formats, XDG `.desktop` specs), it is explained from fundamentals and connected to how the rest of SandyR6 relies on it.

---

## 1. `CMakeLists.txt` (Lines 1–94)

### Purpose
`CMakeLists.txt` is the CMake build recipe that turns SandyR6's C++20 source files into:
- `sandyr6_core`: a headless **static library** (`libsandyr6_core.a`) containing all geometry, AVX 1.0 math, I/O, CSG, supports, and resin slicing logic.
- `sandyr6`: the **GUI + headless CLI executable** linked against `sandyr6_core` and Qt6.
- `sandyr6_tests`: an optional **unit test and AVX benchmark executable** linked only against `sandyr6_core` (so tests run headless without Qt or a display server).

### Relationships in SandyR6
- **Invoked by**: CMake (`cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build`) and `ctest` / `cmake --install`.
- **Compiles and links**:
  - Core library (`src/core/*`, 11 header/source pairs): `avx_math`, `memory_budget`, `mesh`, `stl_io`, `obj_io`, `primitives`, `mesh_ops`, `csg`, `slicer_cxdlpv4`, `supports`, `scene`.
  - GUI frontend: `src/main.cpp`, `src/ui/viewport.{hpp,cpp}`, `src/ui/main_window.{hpp,cpp}`.
  - Test suite: `tests/test_core.cpp`.
  - Desktop file installed to `share/applications`: `sandyr6.desktop`.
- **Propagates preprocessor macro**: `SANDYR6_HAS_OPENMP=1` (when OpenMP is found), which unlocks `#pragma omp parallel for` loops inside `src/core/avx_math.cpp` and other core modules.

### Line-by-Line Walkthrough

#### Lines 1–2: Minimum CMake Version and Project Metadata
```cmake
1: cmake_minimum_required(VERSION 3.20)
2: project(sandyr6 VERSION 0.3.0 LANGUAGES CXX)
```
- **Line 1**: Requires CMake 3.20 or newer, ensuring modern generator expressions, Qt6 config package support, and C++20 language properties exist.
- **Line 2**: Declares the project name `sandyr6`, sets semantic version `0.3.0` (`PROJECT_VERSION`), and enables only the C++ compiler (`LANGUAGES CXX`) — skipping C compiler probing for faster configure times.

#### Lines 3–7: C++20 Standard and Qt Meta-Object Compiler
```cmake
3:
4: set(CMAKE_CXX_STANDARD 20)
5: set(CMAKE_CXX_STANDARD_REQUIRED ON)
6: set(CMAKE_CXX_EXTENSIONS OFF)
7: set(CMAKE_AUTOMOC ON)
```
- **Line 3**: Blank separator line.
- **Lines 4–6**: Enforce strict ISO C++20 (`-std=c++20` rather than `-std=gnu++20`):
  - `CMAKE_CXX_STANDARD 20` enables C++20 features used across the codebase (e.g., structured bindings, `constexpr`, `[[nodiscard]]`, `<bit>`/`std::clamp`, designated-style aggregates).
  - `CMAKE_CXX_STANDARD_REQUIRED ON` turns a missing C++20 compiler into a hard configure error instead of silently downgrading to C++17/14.
  - `CMAKE_CXX_EXTENSIONS OFF` disables non-standard GNU compiler extensions so the code stays portable across standard-conforming compilers.
- **Line 7**: `CMAKE_AUTOMOC ON` instructs CMake to automatically scan headers/sources for Qt's `Q_OBJECT` macro (present in `src/ui/viewport.hpp` and `src/ui/main_window.hpp`) and invoke Qt's `moc` (Meta-Object Compiler) to generate signal/slot dispatch tables at build time.

#### Lines 8–10: Build Options
```cmake
8:
9: option(SANDYR6_TARGET_SANDYBRIDGE "Compile strictly for Intel Core i5-2520M (Sandy Bridge AVX 1.0, no AVX2/FMA)" ON)
10: option(SANDYR6_BUILD_TESTS "Build unit tests and AVX benchmarks" ON)
```
- **Line 8**: Blank separator line.
- **Line 9**: Boolean cache option (overrideable via `-DSANDYR6_TARGET_SANDYBRIDGE=OFF`) defaulting to `ON`. It locks code generation to the target laptop CPU (Intel Core i5-2520M, 2nd-gen Sandy Bridge), which supports 256-bit floating-point **AVX 1.0** but **lacks AVX2 and FMA3** (introduced in Haswell, 4th-gen). Running an AVX2/FMA instruction on Sandy Bridge triggers a `SIGILL` (Illegal Instruction) crash.
- **Line 10**: Boolean option defaulting to `ON` that controls whether `sandyr6_tests` is compiled and registered with CTest.

#### Lines 11–14: External Dependencies
```cmake
11:
12: find_package(Qt6 REQUIRED COMPONENTS Widgets OpenGL OpenGLWidgets)
13: find_package(OpenMP)
14: find_package(Threads REQUIRED)
```
- **Line 11**: Blank separator line.
- **Line 12**: Locates Qt6 CMake config packages and makes three imported targets available:
  - `Qt6::Widgets` (`QApplication`, `QMainWindow`, dialogs, docks, layouts),
  - `Qt6::OpenGL` (`QOpenGLFunctions_3_3_Core`, `QOpenGLShaderProgram`, `QSurfaceFormat`),
  - `Qt6::OpenGLWidgets` (`QOpenGLWidget`, subclassed by `ViewportWidget`).
  `REQUIRED` aborts configuration if any component is missing.
- **Line 13**: Probes for OpenMP multi-threading support (`OpenMP::OpenMP_CXX`). Intentionally **not** `REQUIRED`: if OpenMP is absent, SandyR6 still builds single-threaded.
- **Line 14**: Locates the platform threading library (`-pthread` on Linux), required for `std::thread::hardware_concurrency()` in `src/core/avx_math.cpp` and standard C++ threading primitives.

#### Lines 15–29: Sandy Bridge Architecture Compiler Flags
```cmake
15:
16: # Compiler flags targeting Intel Core i5-2520M (Sandy Bridge: AVX 1.0, SSE4.2, POPCNT, AES; NO AVX2, NO FMA)
17: set(SANDYR6_ARCH_FLAGS)
18: if(SANDYR6_TARGET_SANDYBRIDGE)
19:     list(APPEND SANDYR6_ARCH_FLAGS
20:         -march=sandybridge
21:         -mtune=sandybridge
22:         -mavx
23:         -msse4.2
24:         -mpopcnt
25:         -mno-avx2
26:         -mno-fma
27:         -fno-math-errno
28:     )
29: endif()
```
- **Lines 15–17**: Blank line, explanatory comment, and initialization of `SANDYR6_ARCH_FLAGS` to an empty list (so if `SANDYR6_TARGET_SANDYBRIDGE` is `OFF`, expanding `${SANDYR6_ARCH_FLAGS}` later adds nothing).
- **Lines 18–29**: When targeting Sandy Bridge, appends exact GCC/Clang machine flags:
  - **Line 20 (`-march=sandybridge`)**: Permits the compiler to emit instructions supported by Sandy Bridge (defines `__AVX__`, `__SSE4_2__`, `__POPCNT__` preprocessor macros).
  - **Line 21 (`-mtune=sandybridge`)**: Schedules instructions for Sandy Bridge's microarchitecture (e.g., 1 256-bit `vmulps` on port 0 + 1 256-bit `vaddps` on port 1 per cycle, 128-bit load/store split characteristics).
  - **Line 22 (`-mavx`)**: Explicitly enables AVX 1.0 (256-bit `ymm0`–`ymm15` float/double SIMD). This causes `#if defined(__AVX__)` in `src/core/avx_math.cpp` to activate all AVX kernels.
  - **Line 23 (`-msse4.2`)**: Enables SSE4.2 instructions (including `blendvps` and string/CRC ops).
  - **Line 24 (`-mpopcnt`)**: Enables hardware `POPCNT` instruction so `__builtin_popcount(...)` in `avx_compute_face_normals_and_metrics()` compiles to a single CPU instruction instead of a software bit-counting loop.
  - **Lines 25–26 (`-mno-avx2`, `-mno-fma`)**: Hard guardrails forbidding the compiler from emitting AVX2 or FMA instructions even if a host build machine is newer than Sandy Bridge.
  - **Line 27 (`-fno-math-errno`)**: Tells the compiler that math functions like `std::sqrt` will not be inspected via C's thread-local `errno` global. Without this flag, GCC emits a branch and a fallback call to `libm`'s `sqrtf()` after `vsqrtss`/`vsqrtps` just in case the input was negative to set `errno = EDOM`. Disabling math `errno` lets `std::sqrt` inline directly to a single hardware `sqrtss` instruction.

#### Lines 30–55: Static Core Library (`sandyr6_core`)
```cmake
30:
31: # Core geometry & AVX library (headless, linkable by both GUI and tests)
32: add_library(sandyr6_core STATIC
33:     src/core/avx_math.hpp
34:     src/core/avx_math.cpp
35:     src/core/memory_budget.hpp
36:     src/core/memory_budget.cpp
37:     src/core/mesh.hpp
38:     src/core/mesh.cpp
39:     src/core/stl_io.hpp
40:     src/core/stl_io.cpp
41:     src/core/obj_io.hpp
42:     src/core/obj_io.cpp
43:     src/core/primitives.hpp
44:     src/core/primitives.cpp
45:     src/core/mesh_ops.hpp
46:     src/core/mesh_ops.cpp
47:     src/core/csg.hpp
48:     src/core/csg.cpp
49:     src/core/slicer_cxdlpv4.hpp
50:     src/core/slicer_cxdlpv4.cpp
51:     src/core/supports.hpp
52:     src/core/supports.cpp
53:     src/core/scene.hpp
54:     src/core/scene.cpp
55: )
```
- **Lines 30–31**: Blank line and comment explaining the architectural split: keeping the core **headless** (zero Qt dependencies) lets both the GUI (`sandyr6`) and command-line tests (`sandyr6_tests`) link the exact same compiled object code.
- **Lines 32–55**: `add_library(sandyr6_core STATIC ...)` archives all 11 core `.cpp` translation units into a static library `libsandyr6_core.a` (a C/Unix `ar` archive of `.o` object files linked directly into executables, avoiding runtime `.so` lookup overhead). Listing the `.hpp` files alongside `.cpp` files ensures IDEs show them in the target and CMake tracks header dependencies cleanly:
  - **Lines 33–34**: `avx_math.{hpp,cpp}` — Aligned allocator, `Vec3`, `Mat4`, `AABB`, `Ray`, CPUID, AVX 1.0 SIMD kernels.
  - **Lines 35–36**: `memory_budget.{hpp,cpp}` — 10 GB DDR3 RAM budget tracker & Linux `/proc` queries.
  - **Lines 37–38**: `mesh.{hpp,cpp}` — SoA `Mesh` data structure, normals, bounds, manifold/watertight diagnostics.
  - **Lines 39–40**: `stl_io.{hpp,cpp}` — Binary & ASCII STL reader/writer.
  - **Lines 41–42**: `obj_io.{hpp,cpp}` — Wavefront OBJ importer/exporter and headless OBJ-to-STL converter.
  - **Lines 43–44**: `primitives.{hpp,cpp}` — Watertight parametric generators (box, cylinder, cone, sphere, torus, tube, plate).
  - **Lines 45–46**: `mesh_ops.{hpp,cpp}` — Transforms, taper, twist, bend, smoothing, subdivision, shell/hollow, repair, merge.
  - **Lines 47–48**: `csg.{hpp,cpp}` — Constructive Solid Geometry (boolean union/subtract/intersect).
  - **Lines 49–50**: `slicer_cxdlpv4.{hpp,cpp}` — Creality Halot R6 `.cxdlpv4` MSLA resin slicer.
  - **Lines 51–52**: `supports.{hpp,cpp}` — Overhang detection and resin support pillar generation.
  - **Lines 53–54**: `scene.{hpp,cpp}` — Multi-object scene graph, raycast picking, and budgeted undo/redo stack.

#### Lines 56–68: Core Include Paths, Compile Flags, and Link Libraries
```cmake
56:
57: target_include_directories(sandyr6_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
58: target_compile_options(sandyr6_core PUBLIC
59:     -Wall -Wextra -Wpedantic
60:     $<$<CONFIG:Release>:-O3>
61:     $<$<CONFIG:RelWithDebInfo>:-O3 -g>
62:     ${SANDYR6_ARCH_FLAGS}
63: )
64: target_link_libraries(sandyr6_core PUBLIC Threads::Threads)
65: if(OpenMP_CXX_FOUND)
66:     target_link_libraries(sandyr6_core PUBLIC OpenMP::OpenMP_CXX)
67:     target_compile_definitions(sandyr6_core PUBLIC SANDYR6_HAS_OPENMP=1)
68: endif()
```
- **Line 56**: Blank separator.
- **Line 57**: Adds `<repo>/src` to the compiler's header search path (`-I.../src`) with `PUBLIC` visibility — meaning both `sandyr6_core` itself and any target linking against it (`sandyr6`, `sandyr6_tests`) can write `#include "core/mesh.hpp"` or `#include "ui/main_window.hpp"`.
- **Lines 58–63**: Attaches `PUBLIC` compile flags (inherited by `sandyr6` and `sandyr6_tests` so every translation unit uses matching ABI/ISA flags):
  - **Line 59**: `-Wall -Wextra -Wpedantic` enables strict standard-C++ warnings to catch subtle bugs (sign mismatches, unused variables, non-standard constructs).
  - **Line 60**: Generator expression `$<$<CONFIG:Release>:-O3>` adds aggressive optimization (auto-vectorization, inlining, loop unrolling) in `Release` builds.
  - **Line 61**: `$<$<CONFIG:RelWithDebInfo>:-O3 -g>` keeps `-O3` performance while embedding DWARF debug symbols (`-g`) for profiling (`perf`, `gdb`).
  - **Line 62**: Expands `${SANDYR6_ARCH_FLAGS}` (lines 19–28).
- **Line 64**: Links `Threads::Threads` (`PUBLIC`) so consumers also receive `-pthread`.
- **Lines 65–68**: Conditionally links OpenMP (`-fopenmp`) and defines `-DSANDYR6_HAS_OPENMP=1` publicly. Inside `src/core/avx_math.cpp` (lines 14–16, 366–368, 461–463), `#ifdef SANDYR6_HAS_OPENMP` checks this exact macro to enable parallel loops.

#### Lines 69–84: Main GUI/CLI Executable (`sandyr6`)
```cmake
69:
70: # GUI Application (Qt6 Widgets + OpenGL 3.3 Core + Native Wayland)
71: add_executable(sandyr6
72:     src/main.cpp
73:     src/ui/viewport.hpp
74:     src/ui/viewport.cpp
75:     src/ui/main_window.hpp
76:     src/ui/main_window.cpp
77: )
78:
79: target_link_libraries(sandyr6 PRIVATE
80:     sandyr6_core
81:     Qt6::Widgets
82:     Qt6::OpenGL
83:     Qt6::OpenGLWidgets
84: )
```
- **Lines 69–77**: Declares the `sandyr6` executable built from `src/main.cpp` and the Qt6 UI layer (`viewport` and `main_window`).
- **Lines 78–84**: Links `sandyr6` privately against `sandyr6_core` (inheriting its `PUBLIC` include dirs, Sandy Bridge flags, Threads, and OpenMP) plus the three Qt6 libraries needed for widgets and OpenGL 3.3 Core rendering.

#### Lines 85–91: Optional Unit Tests & AVX Benchmarks (`sandyr6_tests`)
```cmake
85:
86: if(SANDYR6_BUILD_TESTS)
87:     enable_testing()
88:     add_executable(sandyr6_tests tests/test_core.cpp)
89:     target_link_libraries(sandyr6_tests PRIVATE sandyr6_core)
90:     add_test(NAME sandyr6_unit_tests COMMAND sandyr6_tests)
91: endif()
```
- **Line 85**: Blank separator.
- **Lines 86–91**: When `SANDYR6_BUILD_TESTS` is `ON`:
  - `enable_testing()` activates CTest integration.
  - `add_executable(sandyr6_tests tests/test_core.cpp)` builds the standalone test runner.
  - `target_link_libraries(sandyr6_tests PRIVATE sandyr6_core)` links *only* `sandyr6_core` (no Qt6), proving the core geometry/AVX/slicer library is completely decoupled from the GUI.
  - `add_test(...)` registers `sandyr6_tests` so `ctest --output-on-failure` executes all unit tests and AVX benchmarks.

#### Lines 92–94: Installation Rules
```cmake
92:
93: install(TARGETS sandyr6 RUNTIME DESTINATION bin)
94: install(FILES sandyr6.desktop DESTINATION share/applications)
```
- **Line 92**: Blank separator.
- **Line 93**: Installs the compiled `sandyr6` binary into `<CMAKE_INSTALL_PREFIX>/bin` (e.g., `/usr/local/bin/sandyr6` or `/usr/bin/sandyr6`).
- **Line 94**: Installs `sandyr6.desktop` into `<CMAKE_INSTALL_PREFIX>/share/applications` so desktop launchers (Wayfire, Rofi, Wofi, file managers) discover SandyR6 and associate `.stl` and `.obj` MIME types with it.

---

## 2. `src/main.cpp` (Lines 1–76)

### Purpose
`src/main.cpp` is the single C++ entry point (`int main(int argc, char* argv[])`) for the `sandyr6` binary. It serves two distinct execution modes:
1. **Headless CLI conversion mode** (lines 14–37): If invoked with `--convert-obj-to-stl`, it converts a Wavefront `.obj` file to Binary or ASCII `.stl` using `sandyr6_core` and exits **before** creating a `QApplication` or touching Wayland/X11/OpenGL.
2. **Interactive GUI mode** (lines 39–76): Configures native Wayland on Manjaro/Wayfire, requests an OpenGL 3.3 Core context (matching Intel HD Graphics 3000's hardware maximum), creates `QApplication`, locks `LC_NUMERIC` to `"C"`, opens `sandyr6::MainWindow`, optionally loads a file path passed on the command line (or via desktop file association), and enters Qt's event loop.

### Relationships in SandyR6
- **Invoked by**: The OS dynamic loader (`ld-linux-x86-64.so.2` -> `_start` -> `__libc_start_main` -> `main()`), either from a terminal or via `sandyr6.desktop`.
- **Calls into**:
  - `src/core/obj_io.hpp` / `src/core/obj_io.cpp`: `sandyr6::StlFormat`, `sandyr6::ObjImportOptions`, `sandyr6::convert_obj_to_stl()`.
  - `src/ui/main_window.hpp` / `src/ui/main_window.cpp`: `sandyr6::MainWindow` constructor, `QWidget::show()`, `MainWindow::open_model_path()`.
  - Qt6 runtime: `QSurfaceFormat`, `QApplication`, `QGuiApplication`, `QFileInfo`.
  - POSIX / C standard library: `std::strcmp`, `std::strtof`, `std::getenv`, `setenv`, `std::setlocale`.

### Line-by-Line Walkthrough

#### Lines 1–12: Headers and Includes
```cpp
1: #include "core/obj_io.hpp"
2: #include "ui/main_window.hpp"
3:
4: #include <QApplication>
5: #include <QFileInfo>
6: #include <QSurfaceFormat>
7:
8: #include <clocale>
9: #include <cstdlib>
10: #include <cstring>
11: #include <iostream>
12:
```
- **Line 1**: Includes `core/obj_io.hpp` for `ObjImportOptions`, `StlFormat` (transitively via `stl_io.hpp`), and `convert_obj_to_stl()`.
- **Line 2**: Includes `ui/main_window.hpp` for `sandyr6::MainWindow`.
- **Lines 3, 7, 12**: Blank lines visually grouping local project headers, Qt6 headers, and C/C++ standard headers.
- **Line 4 (`<QApplication>`)**: Provides Qt's GUI application controller and event loop (`app.exec()`).
- **Line 5 (`<QFileInfo>`)**: Provides filesystem existence check (`QFileInfo::exists()`) for command-line model opening.
- **Line 6 (`<QSurfaceFormat>`)**: Configures OpenGL version, profile, depth/stencil bits, MSAA samples, and double-buffering *before* any OpenGL context is constructed.
- **Line 8 (`<clocale>`)**: Declares `std::setlocale` and `LC_NUMERIC`.
- **Line 9 (`<cstdlib>`)**: Declares `std::strtof`, `std::getenv` (and on glibc/POSIX systems, also exposes `setenv` via `<stdlib.h>`).
- **Line 10 (`<cstring>`)**: Declares `std::strcmp` for null-terminated C-string comparisons.
- **Line 11 (`<iostream>`)**: Declares `std::cout` and `std::cerr` for headless CLI diagnostics.

#### Lines 13–15: `main` Signature and Headless CLI Mode Detection
```cpp
13: int main(int argc, char* argv[]) {
14:     // Headless CLI mode: sandyr6 --convert-obj-to-stl <in.obj> <out.stl> [--ascii] [--y-up] [--scale <f>]
15:     if (argc >= 4 && std::strcmp(argv[1], "--convert-obj-to-stl") == 0) {
```
- **Line 13**: Standard C/C++ entry point. `argc` ("argument count") is at least 1; `argv` ("argument vector") is an array of `argc + 1` pointers to null-terminated `char` arrays (`argv[0]` is the program invocation path, `argv[1..argc-1]` are arguments, and `argv[argc]` is guaranteed `nullptr`).
- **Line 14**: Documents the headless CLI syntax.
- **Line 15**: Checks two conditions using short-circuit `&&`:
  1. `argc >= 4` guarantees `argv[1]`, `argv[2]`, and `argv[3]` are valid pointers (preventing out-of-bounds memory reads!).
  2. `std::strcmp(argv[1], "--convert-obj-to-stl") == 0` compares the C-string bytes lexicographically (`0` means identical). Using `==` directly on `char*` pointers in C/C++ would compare memory addresses rather than text content.

#### Lines 16–26: Parsing CLI Arguments and Optional Flags
```cpp
16:         std::string obj_path = argv[2];
17:         std::string stl_path = argv[3];
18:         sandyr6::StlFormat fmt = sandyr6::StlFormat::Binary;
19:         sandyr6::ObjImportOptions opts;
20:         for (int i = 4; i < argc; ++i) {
21:             if (std::strcmp(argv[i], "--ascii") == 0) fmt = sandyr6::StlFormat::Ascii;
22:             else if (std::strcmp(argv[i], "--y-up") == 0) opts.convert_y_up_to_z_up = true;
23:             else if (std::strcmp(argv[i], "--scale") == 0 && i + 1 < argc) {
24:                 opts.scale_factor = std::strtof(argv[++i], nullptr);
25:             }
26:         }
```
- **Lines 16–17**: Copy the raw C-string pointers `argv[2]` and `argv[3]` into owning `std::string` objects for input `.obj` and output `.stl` paths.
- **Lines 18–19**: Set defaults: binary STL output (`StlFormat::Binary`, compact 50 bytes/triangle) and default `ObjImportOptions` (`convert_y_up_to_z_up = false`, `scale_factor = 1.0f`).
- **Lines 20–26**: Iterate over any extra flags starting at index 4:
  - **Line 21**: `--ascii` switches output to human-readable ASCII STL (`facet normal ... endfacet`).
  - **Line 22**: `--y-up` rotates Blender/glTF Y-up coordinates into 3D-printing Z-up coordinates during import.
  - **Lines 23–25**: `--scale <f>` checks `i + 1 < argc` to make sure a following value exists, then pre-increments `++i` to consume that argument and parses it into a 32-bit `float` with `std::strtof(str, nullptr)`. (Note: because `main` starts in the `"C"` locale by C standard rules — before Qt's `QApplication` overrides locale — `strtof` reliably expects `.` as the decimal separator here.)

#### Lines 27–37: Executing Conversion and Exiting Headless Mode
```cpp
27:         auto r = sandyr6::convert_obj_to_stl(obj_path, stl_path, fmt, opts);
28:         if (!r.ok) {
29:             std::cerr << "Error: " << r.error << "\n";
30:             return 1;
31:         }
32:         std::cout << "Converted " << obj_path << " -> " << stl_path
33:                   << " (" << (fmt == sandyr6::StlFormat::Binary ? "Binary" : "ASCII")
34:                   << " STL, " << r.raw_triangles << " triangles, "
35:                   << r.welded_vertices << " vertices)\n";
36:         return 0;
37:     }
```
- **Line 27**: Invokes `sandyr6::convert_obj_to_stl(...)` in `src/core/obj_io.cpp`, returning a `StlIoResult` struct `r`.
- **Lines 28–31**: On failure (`!r.ok`), writes the error message to standard error (`stderr`, file descriptor 2) and returns exit code `1` (non-zero indicates failure to shell scripts and pipelines).
- **Lines 32–36**: On success, prints a one-line conversion summary to standard output (`stdout`, file descriptor 1) reporting format, triangle count, and welded unique vertex count, then returns `0` — completely bypassing GUI initialization so this mode works over SSH or in CI without a display server.
- **Line 37**: Closes the headless CLI `if` block.

#### Lines 38–42: Native Wayland Platform Selection
```cpp
38:
39:     // Prefer native Wayland under Wayfire on Manjaro Linux (graceful fallback to xcb if needed)
40:     if (std::getenv("QT_QPA_PLATFORM") == nullptr && std::getenv("WAYLAND_DISPLAY") != nullptr) {
41:         setenv("QT_QPA_PLATFORM", "wayland;xcb", 0);
42:     }
```
- **Line 38**: Blank separator.
- **Lines 39–42**: Configures Qt's Platform Abstraction (QPA) *before* `QApplication` is constructed (Qt reads `QT_QPA_PLATFORM` inside `QApplication`'s constructor):
  - `std::getenv(name)` searches the process's `environ` array of `"KEY=VALUE"` C strings and returns `nullptr` if unset.
  - If the user did **not** explicitly override `QT_QPA_PLATFORM`, **and** a Wayland compositor is active (`WAYLAND_DISPLAY` is set, e.g., `wayland-1` under Wayfire), `setenv("QT_QPA_PLATFORM", "wayland;xcb", 0)` sets the variable with `overwrite = 0` (POSIX safety guard against clobbering).
  - The semicolon-separated value `"wayland;xcb"` tells Qt6 to try the native Wayland plugin first and automatically fall back to X11/XWayland (`xcb`) if the Wayland QPA plugin is unavailable.

#### Lines 43–53: OpenGL 3.3 Core Profile Configuration
```cpp
43:
44:     // Request OpenGL 3.3 Core Profile (exact max core version for Intel HD Graphics 3000 / Sandy Bridge)
45:     QSurfaceFormat fmt;
46:     fmt.setRenderableType(QSurfaceFormat::OpenGL);
47:     fmt.setVersion(3, 3);
48:     fmt.setProfile(QSurfaceFormat::CoreProfile);
49:     fmt.setDepthBufferSize(24);
50:     fmt.setStencilBufferSize(8);
51:     fmt.setSamples(4);
52:     fmt.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
53:     QSurfaceFormat::setDefaultFormat(fmt);
```
- **Line 43**: Blank separator.
- **Lines 44–53**: Builds the default OpenGL framebuffer/context specification required by `ViewportWidget` (`src/ui/viewport.cpp`, which inherits `QOpenGLFunctions_3_3_Core`):
  - **Line 45**: Constructs a default `QSurfaceFormat` struct on the stack.
  - **Line 46**: Selects desktop OpenGL (rather than OpenGL ES).
  - **Line 47**: Requests OpenGL **3.3**, which is the exact maximum Core OpenGL version supported by Mesa's `crocus` driver on Sandy Bridge **Intel HD Graphics 3000**. Requesting 4.x would fail context creation on that GPU.
  - **Line 48**: Selects `CoreProfile`, dropping legacy fixed-function OpenGL 1.x/2.x (`glBegin`/`glEnd`) in favor of VAOs, VBOs, and GLSL 330 core shaders.
  - **Line 49**: Requests a 24-bit depth (Z) buffer so 3D triangles sort cleanly across the 0.5 mm–15,000 mm clip range without excessive Z-fighting.
  - **Line 50**: Requests an 8-bit stencil buffer (commonly paired with 24-bit depth as a 32-bit `GL_DEPTH24_STENCIL8` hardware buffer).
  - **Line 51**: Requests 4× MSAA (Multi-Sample Anti-Aliasing) to smooth jagged polygon and wireframe edges in the viewport.
  - **Line 52**: Requests double-buffering (render into a hidden back buffer, swap atomically on vsync to prevent tearing/flicker).
  - **Line 53**: Installs `fmt` globally as the default surface format for all subsequent `QOpenGLWidget` instances. Must be called *before* `QApplication` on many platforms/compositors.

#### Lines 54–62: Qt Application Initialization, Locale Lock, and App Identity
```cpp
54:
55:     QApplication app(argc, argv);
56:     // Keep C numeric locale dot-decimal ('.') so 3D file I/O and C numeric formatting stay consistent
57:     std::setlocale(LC_NUMERIC, "C");
58:     app.setApplicationName("sandyr6");
59:     app.setApplicationVersion("0.3.0");
60:     app.setApplicationDisplayName("SandyR6 v0.3 — 3D STL/OBJ Modeler, Sculptor, Supports & Halot R6 Slicer");
61:     app.setOrganizationName("sandyr6");
62:     QGuiApplication::setDesktopFileName("sandyr6");
```
- **Line 54**: Blank separator.
- **Line 55**: Constructs `QApplication`, connecting to the Wayland/X11 display server, initializing platform themes, fonts, and stripping any Qt-specific CLI arguments (`-platform`, `-style`, etc.). Note that `QApplication` internally calls `setlocale(LC_ALL, "")` to honor the user's system locale!
- **Lines 56–57**: **Crucial locale safeguard**: On European/Latin American systems (e.g., `es_ES.UTF-8`, `de_DE.UTF-8`, `fr_FR.UTF-8`), `QApplication`'s `setlocale(LC_ALL, "")` changes the C decimal separator from `.` to `,`. That would silently corrupt `std::sscanf`, `std::strtof`, `std::snprintf`, and ASCII STL/OBJ parsing/writing (writing `vertex 1,5 2,0 3,0` instead of `vertex 1.5 2.0 3.0`, or mis-parsing `1.5` as `1.0`). Calling `std::setlocale(LC_NUMERIC, "C")` right *after* `QApplication` restores standard dot-decimal formatting for all C/C++ numeric I/O while keeping translated UI/time/UTF-8 categories intact.
- **Lines 58–61**: Set Qt metadata used by `QSettings`, window titles, and About dialogs (`applicationName`, `applicationVersion`, human-readable `applicationDisplayName`, `organizationName`).
- **Line 62**: `QGuiApplication::setDesktopFileName("sandyr6")` tells the Wayland compositor (`xdg_toplevel.set_app_id`) that this window corresponds to `sandyr6.desktop` (`StartupWMClass=sandyr6`), enabling correct taskbar icons, grouping, and Wayfire window rules.

#### Lines 63–76: Main Window Launch, CLI File Association, and Event Loop
```cpp
63:
64:     sandyr6::MainWindow win;
65:     win.show();
66:
67:     // Support opening an .stl or Blender .obj file passed via command line or Wayfire file association
68:     if (argc > 1) {
69:         QString arg_path = QString::fromLocal8Bit(argv[1]);
70:         if (QFileInfo::exists(arg_path)) {
71:             win.open_model_path(arg_path, true /*replace starter cubes*/);
72:         }
73:     }
74:
75:     return app.exec();
76: }
```
- **Line 63**: Blank separator.
- **Line 64**: Constructs `sandyr6::MainWindow` on the stack, which queries `detect_cpu_info()`, builds the starter scene, initializes toolbars/docks, and embeds `ViewportWidget`.
- **Line 65**: Schedules the top-level window to map and paint on screen.
- **Lines 66–73**: Handles double-clicking an `.stl`/`.obj` file in a file manager (which launches `sandyr6 %f` via `sandyr6.desktop`) or running `sandyr6 model.stl` from a terminal:
  - **Line 68**: Checks that at least one argument was supplied.
  - **Line 69**: Converts the raw OS byte string `argv[1]` into a Unicode `QString` using the system's local 8-bit encoding (UTF-8 on Linux).
  - **Line 70**: Verifies the path exists on disk (ignoring non-path flags if any were passed).
  - **Line 71**: Calls `win.open_model_path(arg_path, true)` where `clear_scene = true` replaces the default starter box/cylinder scene with the opened model.
- **Line 74**: Blank separator.
- **Line 75**: Enters Qt's blocking event loop (`app.exec()`), dispatching mouse, keyboard, timer, and OpenGL paint events until the user closes the main window, then returns the application's exit code to the OS.
- **Line 76**: Closing brace of `main()` (destroying `win` and `app` in reverse stack order before process exit).

---

## 3. `sandyr6.desktop` (Lines 1–11)

### Purpose
`sandyr6.desktop` follows the **freedesktop.org Desktop Entry Specification** so Linux desktop environments, application launchers, and file managers (Wayfire, Wofi, Thunar, Dolphin, Nautilus) know how to launch SandyR6, what icon/category to display, and which 3D file types it can open.

### Relationships in SandyR6
- **Installed by**: `CMakeLists.txt` line 94 into `<prefix>/share/applications/sandyr6.desktop`.
- **Matches runtime app ID**: `StartupWMClass=sandyr6` matches `QGuiApplication::setDesktopFileName("sandyr6")` in `src/main.cpp` line 62.
- **Invokes**: The installed `sandyr6` binary with `QT_QPA_PLATFORM=wayland;xcb` and a single file argument `%f`, which is received as `argv[1]` in `src/main.cpp` lines 68–73.

### Line-by-Line Walkthrough

```ini
1: [Desktop Entry]
2: Type=Application
3: Name=SandyR6 3D Modeler
4: GenericName=3D STL CAD Modeler
5: Comment=AVX-accelerated 3D STL modeling application for Manjaro Linux & Wayfire
6: Exec=env QT_QPA_PLATFORM=wayland;xcb sandyr6 %f
7: Icon=applications-graphics
8: Terminal=false
9: Categories=Graphics;3DGraphics;Engineering;
10: MimeType=model/stl;application/sla;model/obj;text/x-wavefront-obj;
11: StartupWMClass=sandyr6
```
- **Line 1 (`[Desktop Entry]`)**: Mandatory INI section header marking a freedesktop.org desktop entry file.
- **Line 2 (`Type=Application`)**: Declares this entry launches an executable program (as opposed to `Link` or `Directory`).
- **Line 3 (`Name=SandyR6 3D Modeler`)**: Primary display title shown in application menus and launchers.
- **Line 4 (`GenericName=3D STL CAD Modeler`)**: Generic role description shown by menus that group or subtitle apps by function.
- **Line 5 (`Comment=...`)**: Tooltip/description text summarizing the application's purpose and target platform.
- **Line 6 (`Exec=env QT_QPA_PLATFORM=wayland;xcb sandyr6 %f`)**: Launch command executed when clicked or invoked via file association:
  - Uses POSIX `env` to inject `QT_QPA_PLATFORM=wayland;xcb` into the child environment (complementing the fallback in `src/main.cpp` lines 40–42).
  - Runs `sandyr6` from `$PATH` (installed to `bin` by `CMakeLists.txt` line 93).
  - `%f` is the XDG field code expanding to a single local file path when the user opens an `.stl` or `.obj` file from a file manager, populating `argv[1]` in `src/main.cpp`.
- **Line 7 (`Icon=applications-graphics`)**: Standard freedesktop icon-theme name used until a custom app icon is installed.
- **Line 8 (`Terminal=false`)**: Instructs the launcher not to spawn a terminal emulator window around the GUI app.
- **Line 9 (`Categories=Graphics;3DGraphics;Engineering;`)**: Semicolon-terminated freedesktop menu categories placing SandyR6 under Graphics / 3D Graphics / Engineering submenus.
- **Line 10 (`MimeType=model/stl;application/sla;model/obj;text/x-wavefront-obj;`)**: Registers SandyR6 as a handler for both standard IANA and legacy Linux MIME types for STL (`model/stl`, `application/sla`) and Wavefront OBJ (`model/obj`, `text/x-wavefront-obj`).
- **Line 11 (`StartupWMClass=sandyr6`)**: Associates the desktop entry with the window's X11 `WM_CLASS` / Wayland `app_id` (`"sandyr6"` set at `src/main.cpp` line 62) so panels and docks match running windows to this entry.
