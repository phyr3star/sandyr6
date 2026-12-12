# SandyR6 v0.4 — Complete Technical Guide (From C Fundamentals to the Full Program)

This technical manual explains **how SandyR6 v0.4 works from the ground up**: starting from raw C concepts (bytes, pointers, memory alignment, endianness, floating-point representation, and CPU registers) all the way up through C++20, **Intel Sandy Bridge AVX 1.0 SIMD**, **ARMv8.2-A NEON (Android)**, **OpenGL 3.3 Core / OpenGL ES 3.2**, **Qt 6 on Wayland/Wayfire**, **Creality Halot R6 `.cxdlpv4` binary slicing**, **collision-free GPU VBO synchronization**, and **every module** in the repository.

---

## Part I — Building Up From C Fundamentals

### 1. Memory, Bytes, Types & Pointers (Pure C Foundation)
At the hardware level on your **Intel Core i5-2520M** with **10 GB DDR3 RAM**, memory is a single flat array of bytes addressed by 64-bit numbers (`void*`).
- **Fixed-width integer types** (`<cstdint>`):
  - `uint8_t` (1 byte, `0..255`) — used for 7-bit grayscale UV pixel buffers (`0..127`), RLE byte streams, and binary headers.
  - `uint16_t` (2 bytes, `0..65535`) — used for RGB565 preview pixels, LCD resolutions (`1620`, `2560`), and STL attribute byte counts.
  - `uint32_t` (4 bytes) — used for triangle vertex indices (`i0, i1, i2`), binary file offsets, and CRC-32 checksums.
  - `uint64_t` (8 bytes) — used for unique scene object IDs, memory budget byte counters, and packed edge keys `(u << 32) | v`.
  - `float` (IEEE-754 32-bit float, 4 bytes) — 1 sign bit, 8 exponent bits, 23 mantissa bits (~7 decimal digits, ideal for millimeter 3D geometry and AVX 8-wide SIMD!).
  - `double` (64-bit float, 8 bytes) — used for high-precision volume/area accumulators, BSP plane splits in CSG, and print time sums.
- **Stack vs. Heap Allocation**:
  - Local variables like `Vec3 p;` live on the **stack** (fast, tiny, automatic cleanup on function return).
  - Large dynamic mesh buffers (`vx`, `vy`, `vz`, triangle indices, 4.15 MB slice framebuffers) live on the **heap**. In C you call `malloc`/`posix_memalign` and `free`; in SandyR6 we wrap `posix_memalign` + `free` inside `AlignedAllocator<T, 32>` (`src/core/avx_math.hpp`) so memory is **automatically freed** when a `Mesh` or `SceneObject` goes out of scope (**RAII** — Resource Acquisition Is Initialization).

### 2. Structs, Padding, Alignment & AoS vs. SoA
In C, a `struct` lays fields out sequentially in memory:
```c
struct VertexAoS { float x, y, z; }; // 12 bytes per vertex (Array-of-Structures)
```
If you store 100,000 vertices as `VertexAoS verts[100000]`, memory looks like:
`[x0, y0, z0, x1, y1, z1, x2, y2, z2, ...]`

That layout is **bad for 256-bit SIMD**, because an AVX register `__m256` wants **8 X coordinates together**, **8 Y coordinates together**, and **8 Z coordinates together**!
Therefore, SandyR6's `Mesh` (`src/core/mesh.hpp`) uses **Structure-of-Arrays (SoA)** aligned to **32-byte boundaries** (`posix_memalign(&ptr, 32, bytes)`):
```
vx: [x0, x1, x2, x3, x4, x5, x6, x7 | x8, x9, ...]   <-- 1 single _mm256_load_ps!
vy: [y0, y1, y2, y3, y4, y5, y6, y7 | y8, y9, ...]
vz: [z0, z1, z2, z3, z4, z5, z6, z7 | z8, z9, ...]
```
Why 32-byte alignment? A Sandy Bridge L1 cache line is 64 bytes (two 32-byte halves). Aligning every array to 32 bytes prevents AVX loads/stores from splitting across cache lines, maximizing DDR3 memory bandwidth!

### 3. Endianness & Binary File Formats (STL & `.cxdlpv4`)
When a 32-bit integer `0x00000009` is written to disk:
- **Little-Endian (LE)** (x86_64 native): bytes are `[09 00 00 00]` (least-significant byte first). Used by Binary STL and the main body of `.cxdlpv4`.
- **Big-Endian (BE)** (network byte order): bytes are `[00 00 00 09]` (most-significant byte first). Used by the `.cxdlpv4` prefix (`magic_len`, `version`, `machine_len`) and the final 4-byte `CRC-32/IEEE0` footer!
- Never cast raw file buffers directly to packed structs across endiannesses — instead, SandyR6 uses explicit byte shifts (`put_u32_le`, `put_u32_be`, `get_u32_le`, `get_u32_be`) and `std::memcpy` for type-punning floats (`float` ↔ `uint32_t`), which obeys C/C++ strict-aliasing rules with zero UB.

### 4. Intel Sandy Bridge AVX 1.0 SIMD (`<immintrin.h>`)
Your **Intel Core i5-2520M** (2nd-gen Sandy Bridge, 2 cores / 4 threads) introduced **AVX 1.0**:
- 16 vector registers **`ymm0`..`ymm15`**, each **256 bits wide = eight 32-bit `float`s (`__m256`)**.
- **Crucial hardware constraint**: Sandy Bridge has **AVX 1.0 + SSE4.2 + POPCNT**, and does **NOT** have AVX2 (no 256-bit integer ops, no `vgather`) and does **NOT** have FMA (no `vfmadd`).
- Therefore, `CMakeLists.txt` explicitly passes:
  `-march=sandybridge -mtune=sandybridge -mavx -msse4.2 -mpopcnt -mno-avx2 -mno-fma`
- On Sandy Bridge, the CPU executes **1 vector multiply (`vmulps`) + 1 vector add (`vaddps`) per clock cycle on separate execution ports (Port 0 and Port 1)**! So 8-wide matrix transforms (`avx_transform_points_copy`), bounding boxes (`vminps`/`vmaxps`), cross products + face normals + signed volumes (`avx_compute_face_normals_and_metrics`), and 8-wide Möller–Trumbore ray-triangle tests (`avx_raycast_mesh`) process **8 vertices or 8 triangles simultaneously** per loop iteration, with a clean scalar tail loop handling `count % 8`.

### 5. From C to C++20 Features Used in SandyR6
Every C++ feature in SandyR6 maps directly to clean, zero-overhead C mechanics:
- **Namespaces** (`namespace sandyr6 { ... }`): Prevents symbol name collisions across files (like prefixing every C function with `sandyr6_`).
- **Classes / `struct` with methods**: Just a C `struct` where functions take an implicit `this` pointer as their first argument.
- **`std::vector<T, Alloc>`**: A 3-pointer C struct (`begin`, `end`, `capacity_end`) that automatically grows via `realloc`-like copy and frees on destruction.
- **`std::unordered_map<K, V, Hash>`**: Open-addressed/chained hash table used for spatial vertex welding (`QuantKey`), watertight edge counting (`(u << 32) | v`), and GPU VBO caching (`object_id -> MeshGpuBuffer`).
- **`std::unique_ptr<T>`**: Single-owner pointer (zero overhead vs raw `T*`) that calls `delete` automatically — used for `BspNode` trees in CSG and OpenGL shader programs.
- **Templates** (`AlignedAllocator<T, Alignment>`): Compile-time code generation so the same allocator works for `float` and `uint32_t` without runtime overhead.
- **`<charconv>` (`std::from_chars` / `std::to_chars`)**: Locale-independent, allocation-free ASCII↔float parsing/formatting so `.obj` and ASCII `.stl` work identically under comma-decimal locales (`LC_NUMERIC=es_CL.UTF-8`).
- **OpenMP (`#pragma omp parallel for`) & `std::thread` + `std::atomic`**: Multi-core parallelism across all 4 logical threads of the i5-2520M. Crucially, Qt/Wayland GUI calls MUST happen exclusively on the main thread; background worker threads communicate progress & cancellation solely via lock-free `std::atomic` variables and `QMetaObject::invokeMethod(..., Qt::QueuedConnection)`.

### 6. 3D Graphics Pipeline (OpenGL 3.3 Core on Intel HD Graphics 3000)
Your **Intel HD Graphics 3000 (SNB GT2)** supports up to **OpenGL 3.3 Core Profile (GLSL 3.30)** and shares unified DDR3 RAM with the CPU:
1. **VBO (Vertex Buffer Object)**: Raw float array uploaded once to GPU memory (`glBufferData`) containing interleaved `[px, py, pz, nx, ny, nz]` per triangle corner. Re-uploaded ONLY when `mesh.revision` changes! Since **v0.4**, `Mesh::revision` is allocated from a **process-wide monotonic `std::atomic<uint64_t>` counter** (`Mesh::next_revision()`), eliminating revision collisions when a mesh is replaced via move-assignment (`sync_support_mesh_for`, `planar_cut_mesh`, `radial_array_mesh`, `repair_mesh`) or restored from an Undo/Redo snapshot.
2. **VAO (Vertex Array Object)**: Stores the attribute layout (`location 0 = position`, `location 1 = normal`).
3. **Vertex Shader (`kMeshVertSrc`)**: Runs on the GPU for every vertex, multiplying `uMVP * vec4(aPos, 1.0)` (Model → World → View → Clip space) and transforming the normal by `uNormalMat = transpose(inverse(mat3(uModel)))`.
4. **Fragment Shader (`kMeshFragSrc`)**: Runs for every screen pixel covered by a triangle, evaluating 3-point CAD studio lighting (key + fill + hemisphere + specular + rim), selection highlights, X-Ray alpha, backface normal check, and Chitubox red overhang highlighting (`N.z < uOverhangCos`).

### 7. Qt 6 Widgets & Native Wayland / Wayfire
- **MOC (Meta-Object Compiler)**: `CMAKE_AUTOMOC ON` scans headers containing `Q_OBJECT` (`viewport.hpp`, `main_window.hpp`) and generates C++ glue tables connecting `signals:` (events like `selection_changed`, `support_add_requested`) to `slots:` (handlers in `MainWindow`).
- **Wayland (`QT_QPA_PLATFORM=wayland;xcb`)**: Before `QApplication` starts (`src/main.cpp`), SandyR6 selects native Wayland when `WAYLAND_DISPLAY` is present, sets `QSurfaceFormat` to OpenGL 3.3 Core (24-bit depth, 4× MSAA), and sets `desktopFileName("sandyr6")` for Wayfire window management.

---

## Part II — Whole-Program Architecture & Module Relationships

```mermaid
flowchart TD
    MAIN["src/main.cpp\n(CLI OBJ->STL / Wayland / GL 3.3 Core)"] --> MW["src/ui/main_window.*\n(Qt6 CAD UI, 6 Right Tabs, Dialogs)"]
    MW --> VP["src/ui/viewport.*\n(QOpenGLWidget GL 3.3 Core, Orbit/Pan/Zoom, Gizmos, Overhangs)"]
    MW --> SC["src/core/scene.*\n(SceneObject, Multi-Select, AVX Picking, RAM-Capped Undo/Redo)"]
    VP --> SC
    SC --> MESH["src/core/mesh.*\n(32B-Aligned SoA Mesh & Watertight Diagnostics)"]
    SC --> SUP["src/core/supports.*\n(Chitubox Auto/Manual Supports, Braces, Raft)"]
    MW --> PRIM["src/core/primitives.*\n(Box, Cyl, Cone, Sphere, Torus, Tube, Plate)"]
    MW --> OPS["src/core/mesh_ops.*\n(Deformers, Hollow, Spherize, Bulge, Shear, Noise, Array, Cut, Repair)"]
    MW --> CSG["src/core/csg.*\n(BSP-Tree Boolean Union / Subtract / Intersect)"]
    MW --> STLIO["src/core/stl_io.*\n(Binary & ASCII STL Streaming I/O)"]
    MW --> OBJIO["src/core/obj_io.*\n(Blender OBJ Multi-Component I/O & OBJ->STL)"]
    MW --> SLICE["src/core/slicer_cxdlpv4.*\n(Halot R6 AET Slicer, RLE, CRC-32/IEEE0, Print Estimator)"]
    MAIN --> OBJIO

    MESH --> AVX["src/core/avx_math.*\n(Sandy Bridge AVX 1.0 __m256 Kernels & Mat4/Ray/AABB)"]
    OPS --> AVX
    CSG --> AVX
    SUP --> AVX
    SLICE --> AVX
    STLIO --> AVX
    OBJIO --> AVX

    SC --> MEM["src/core/memory_budget.*\n(10 GB DDR3 Budget & /proc/meminfo Monitor)"]
    OPS --> MEM
    STLIO --> MEM
    OBJIO --> MEM
    SLICE --> MEM
    SUP --> MEM
```

### Data & Control Flow Summary
1. **Bottom Layer (Pure Compute & OS)**: `avx_math.*` (zero Qt/GL dependencies) and `memory_budget.*` (reads Linux `/proc/meminfo` & `/proc/self/statm`).
2. **Geometry & Format Layer**: `mesh.*` stores 32-byte aligned SoA buffers; `primitives.*`, `mesh_ops.*`, `csg.*`, `stl_io.*`, `obj_io.*`, `supports.*`, and `slicer_cxdlpv4.*` all operate strictly on `Mesh` + `Mat4` + `MemoryBudget`. This entire layer compiles into `libsandyr6_core.a` with **zero Qt dependencies**, allowing headless unit tests (`sandyr6_tests`) and headless CLI conversion (`--convert-obj-to-stl`)!
3. **State Layer**: `scene.*` owns all `SceneObject` instances (each holding a `Mesh`, TRS transform, color, visibility, and Chitubox `support_pins`), runs AVX ray picking, links child `[Supports]` meshes, and manages the RAM-budget-governed Undo/Redo snapshot stack.
4. **Presentation Layer**: `viewport.*` renders `Scene` via OpenGL 3.3 Core (caching VBOs by `mesh.revision`), handles camera controls, 3D gizmos, and manual support cursor overlays; `main_window.*` binds every menu, toolbar, dock widget, background slicer thread, and live Print Estimator to `Scene` and `ViewportWidget`.

---

## Part III — Complete Line-by-Line Source Code Walkthrough

Every single file and line in **SandyR6 v0.3** (all **11,557 lines**) is documented in dependency order across the chapters below:

| Chapter | Files Covered | Total Lines | Focus |
|---|---|---|---|
| [00 — Build System & Entry Point](code_walkthrough/00_build_and_entry.md) | `CMakeLists.txt`, `src/main.cpp`, `sandyr6.desktop` | 180 | Sandy Bridge flags, Qt6/OpenMP targets, headless CLI mode, Wayland & OpenGL 3.3 bootstrap |
| [01 — AVX 1.0 Math & 10 GB DDR3 RAM Budget](code_walkthrough/01_avx_math_and_memory.md) | `src/core/avx_math.hpp`, `src/core/avx_math.cpp`, `src/core/memory_budget.hpp`, `src/core/memory_budget.cpp` | 1,205 | 32-byte `AlignedAllocator`, `Vec3`, `Mat4`, `AABB`, CPUID, `__m256` AVX 1.0 kernels, `/proc/meminfo` guard |
| [02 — SoA Mesh Representation & Primitives](code_walkthrough/02_mesh_and_primitives.md) | `src/core/mesh.hpp`, `src/core/mesh.cpp`, `src/core/primitives.hpp`, `src/core/primitives.cpp` | 520 | Structure-of-Arrays mesh, normals, edge-counting manifold diagnostics, 7 watertight primitive generators |
| [03 — Mesh Modifiers, Sculpting & CSG Booleans](code_walkthrough/03_mesh_ops_and_csg.md) | `src/core/mesh_ops.hpp`, `src/core/mesh_ops.cpp`, `src/core/csg.hpp`, `src/core/csg.cpp` | 1,156 | All v0.0–v0.3 deformers, Hollow, Spherize, Bulge, Shear, Wave/Noise, Radial Array, Planar Cut, Repair, BSP CSG |
| [04 — Locale-Safe STL & Blender OBJ I/O](code_walkthrough/04_stl_and_obj_io.md) | `src/core/stl_io.hpp`, `src/core/stl_io.cpp`, `src/core/obj_io.hpp`, `src/core/obj_io.cpp` | 970 | Chunked binary/ASCII STL, Blender multi-component `.obj`, ear-clipping n-gons, `<charconv>`, vertex welding |
| [05 — Halot R6 `.cxdlpv4` Slicer & Chitubox Supports](code_walkthrough/05_halot_r6_slicer_and_supports.md) | `src/core/slicer_cxdlpv4.hpp`, `src/core/slicer_cxdlpv4.cpp`, `src/core/supports.hpp`, `src/core/supports.cpp` | 2,035 | AET parallel slicer, 7-bit & RGB565 RLE, CRC-32/IEEE0, Print Estimator, island/overhang detection, dog-leg routing, braces & raft |
| [06 — Scene Graph & OpenGL 3.3 Core Viewport](code_walkthrough/06_scene_and_viewport.md) | `src/core/scene.hpp`, `src/core/scene.cpp`, `src/ui/viewport.hpp`, `src/ui/viewport.cpp` | 1,871 | SceneObject, mm scaling, RAM-capped Undo/Redo, GLSL 3.30 shaders, VBO caching, gizmos, overhang highlight & support overlays |
| [07 — Qt 6 CAD Main Window & Background Workers](code_walkthrough/07_main_window.md) | `src/ui/main_window.hpp`, `src/ui/main_window.cpp` | 2,929 | Menus, toolbars, 6 right-dock tabs, deadlock-free threaded slicer progress loop, slice layer scrubber, live Print Estimator |
| [08 — Automated Test & Benchmark Suite](code_walkthrough/08_tests.md) | `tests/test_core.cpp` | 1000+ | Verification of CPU/AVX, primitives, STL/OBJ save/load, comma-locale safety, CSG, modifiers, balanced supports, multi-select, Auto Copy, monotonic revision & Undo/Redo, Halot R6 `.cxdlpv4`, estimator |

---

## Part IV — Architectural Evolution (v0.3-r0 → v0.4)

### 1. Globally Monotonic `Mesh::revision` & Immediate GPU VBO Sync (v0.4)
- **Previous Pitfall**: Prior to v0.4, `Mesh::revision` initialized to `1` per object and incremented via `++revision`. Whenever an operation built a temporary local `Mesh` (`sync_support_mesh_for`, `planar_cut_mesh`, `radial_array_mesh`, `repair_mesh`) and moved it over `existing->mesh`, or restored an older Undo snapshot (`restore_snapshot` + `++revision`), the resulting integer could equal the GPU cache's `MeshGpuBuffer::revision` (e.g., `3 == 3` on every manual support add/delete, or `2 == 2` on Planar Cut). `ViewportWidget::ensure_mesh_uploaded()` and Android's `Gles3Viewport::ensure_mesh_uploaded()` then early-returned, leaving stale geometry on screen.
- **v0.4 Fix (`src/core/mesh.hpp` & `sandyr6-android/.../mesh.hpp`)**:
  - `Mesh::next_revision()` uses a lock-free `static std::atomic<uint64_t> g_mesh_revision{1};` (`fetch_add(1, std::memory_order_relaxed)`).
  - Every newly constructed `Mesh` and every `mark_dirty()` / `recompute_normals_and_bounds()` receives a strictly unique 64-bit generation token that never collides across move-assignments or snapshots.
- **Viewport & UI Responsiveness (`src/ui/viewport.cpp`, `src/ui/main_window.cpp`, `src/core/scene.cpp`)**:
  - `ViewportWidget::invalidate_gpu_caches()` resets every cached `buf.revision = 0` before calling `update()`.
  - Manual support delete clicks clear `sup_del_pin_idx_` / `sup_del_model_id_` immediately and trigger `update()`.
  - Transform spinboxes (`Pos`, `Rot`, `Scale`) enable `setKeyboardTracking(true)` with **800 ms Undo coalescing** and preserve the active spinbox cursor while updating `Size (mm)`, print estimates, and the 3D viewport on every keystroke.
  - **`Scene::translate_supports_xy()` (v0.4)**: Shifts support pins and translates child `[Supports]` VBO vertices via AVX 1.0 (`avx_transform_points` + `avx_compute_aabb` + `mark_dirty()`) whenever a supported model is moved in XY (live at 60 FPS during Move gizmo drags via temporary `sup->position` offset, then baked cleanly on mouse release).
- **Standalone Support Cloning & Unified Model+Support Repair (`Scene::copy_supports_as_standalone`, `Scene::merge_and_repair_selected`)**: Clones any locked child `[Supports]` mesh into an unlocked standalone `SceneObject` (`is_support_mesh = false`, `locked = false`), and provides a 1-click RAM-checked `merge_meshes()` + `repair_mesh()` pipeline that unifies either a supported model with its live `[Supports]` mesh or any multi-selected standalone support + model assembly into one welded, watertight solid (hiding originals non-destructively in a single Undo snapshot).

### 2. Support Engine Overhaul & Watertight Raycasting (v0.3r1)
- **Analytical Ray Generation (`viewport.cpp`, `gles3_viewport.cpp`)**: Replaced `inv(proj * view)` unprojection (vulnerable to float32 near/far cancellation at `z_far=15000 / z_near=0.5`) with direct analytical perspective/orthographic rays from camera basis vectors `(eye, forward, right, up)`.
- **Watertight Triangle-Edge Raycasting (`avx_math.cpp`, `neon_math.cpp`)**: Added `1e-5f` barycentric edge epsilon in both SIMD and scalar Möller–Trumbore loops and a `0.05 mm` pad in `AABB::intersect_ray()`, plus inverse-transpose world normal transformation (`inv_w.transposed()`) in `Scene::pick()`.
- **Balanced Auto-Support Detection (`supports.cpp`)**:
  - Welds vertices on a `0.02 mm` spatial hash grid before graph traversal so flat-shaded faces connect across sharp creases (preventing false top-face islands).
  - Replaces per-vertex local-minima checks with **connected equal-Z plateau BFS** (`±0.08 mm`): compact islands get 1 dedicated pin; large flat bottoms/rims sample at `effective_spacing_mm() = min_spacing_mm * (50 / density_percent)` instead of `1.5 mm` spam.
  - Filters microscopic bevel slivers (`< 0.12 mm²`) and overhangs within horizontal resin cantilever reach (`1.6 mm`) of lower self-supporting walls, and builds degree-≤2 X-cross-bracing trusses (`tier_step = 10 mm`).

### 3. Multi-Selection, Auto Copy & Direct `.stl`/`.obj` Saving (v0.3r1 → v0.3r2)
- **Multi-Selection (`scene.hpp/.cpp`, `viewport.cpp`, `main_window.cpp`)**: Ordered `selected_ids_` vector synced with `[A]` primary, `[B]` secondary (CSG), `ExtendedSelection` Outliner, 2D Marquee Box projection, multi-object gizmo pivoting around `selection_bounds().center()`, and multi-object Undo/Redo snapshots and clipboard (`clipboard_objs_`).
- **Auto Copy (`Scene::preview_auto_copy_layout`, `Scene::auto_copy_selected`)**: Supports `FillBuildPlate` (with optional 90° Z auto-rotation comparison), `FixedCount`, and `Grid`, tiling multi-selected assemblies and cloning/shifting support pins & meshes within the 10 GB DDR3 RAM budget.
- **Direct Document Saving (`Ctrl+S` / `Ctrl+Shift+S`)**: Unified Binary/ASCII `.stl` and Z-Up/Y-Up Blender `.obj` save pipeline with active path tracking on Desktop and Android Storage Access Framework (`CreateDocument`) on Android.

### 5. AVX 1.0 / ARM NEON Jacobs' Working Curve Exposure Estimator & Anti-Snap Support Thickness Calculator (`avx_math.cpp`, `slicer_cxdlpv4.cpp`, `supports.cpp`)
- **`avx_eval_jacobs_exposure_curve()`**: Evaluates $t_i = (E_{c,\text{eff}} / I_0) \cdot \exp(C_{d,i} / D_{p,\text{eff}})$ 8-wide in `__m256` using strict Sandy Bridge **AVX 1.0 + SSE2** (degree-6 Horner polynomial for $2^f$ on $[0, 1)$ + 128-bit SSE2 exponent bit-shift for $2^k$, emitting **zero AVX2 and zero FMA** instructions; mirrored 4-wide via `vfmaq_f32` in `neon_eval_jacobs_exposure_curve()` on Android).
- **`estimate_resin_exposure()`**: Models 9 photopolymer chemistries (`Standard`, `PlantBased`, `AbsLike`, `WaterWashable`, `FastHighSpeed`, `ToughEngineering`, `FlexibleTpu`, `CeramicFilled`, `CastableJewelry`), coupling measured liquid density $\rho / \rho_{\text{ref}}$ to $E_{c,\text{eff}}$, $D_{p,\text{eff}}$, viscous settle light-off delay, and safe lift speed alongside pigment opacity, ambient temperature, UV intensity, and model XY peel footprint.
- **`avx_eval_support_thickness_curve()` & `estimate_support_thickness()`**: Evaluates an 8-wide Sandy Bridge AVX 1.0 Arrhenius viscosity-suction & cold green-strength curve ($d_{\text{top}}(T) = d_{\text{base}}\sqrt{M_{\text{visc}}(T) / g(T) \cdot M_{\text{film}} \cdot M_{\text{model}}}$ using `_mm256_sqrt_ps` + SSE2 `2^k` bit-shift; mirrored via `vsqrtq_f32`/`vdivq_f32` in `neon_eval_support_thickness_curve()` on ARM64) across 8 room temperatures (`14..28 °C`) plus the live ambient room temperature. Derives anti-snap tip diameter, contact penetration depth, buckling-safe mid-shaft, foot, brace diameter, support density, cross-bracing/raft recommendations, 2.2× safety-factor pin minimum, and peel-safe Halot R6 lift parameters, with `apply_thickness_to_pins()` rebuilding existing supports in-place.
- **`avx_eval_structural_load_curve()` & `evaluate_structural_capacity()` (`structural_calc.hpp/.cpp`)**: Computes post-cured strength-of-materials load capacities (in **Newtons** and **kilograms-force**, $1\text{ kgf} = 9.80665\text{ N}$) across 9 resin chemistries, 8 geometric figures (`PlateBeam`, `BracketCantilever`, `HollowBox`, `SolidCylinder`, `HollowTube`, `ConeFrustum`, `HollowSphere`, `TorusRing`), 4 loading modes, and 3 Z-layer anisotropy orientations. Solves inversely via monotonic bisection for `recommended_thickness_mm` respecting anti-warp MSLA wall minimums, and evaluates an 8-point thickness-vs-load curve 8-wide in pure Sandy Bridge AVX 1.0 (`__m256`, zero AVX2/FMA) and 4-wide ARM64 NEON.

### 4. Detached Android ARMv8.2-A NEON Port (`sandyr6-android/`)
- Reuses the entire Qt-free core library via a `core/avx_math.hpp` → `core/neon_math.hpp` compatibility layer implementing 4-wide `float32x4_t` NEON + FMA + hardware CRC32 (`-march=armv8.2-a+fp16+dotprod+crc -mtune=cortex-a78`) and 16 KB ELF page alignment (`-Wl,-z,max-page-size=16384`) for Android 15 on the **vivo V60 Lite 5G** (MediaTek Dimensity 7360-Turbo / Mali-G615 MC2 OpenGL ES 3.2).
- Uses a pure locale-independent ASCII float parser fallback in `stl_io.cpp` / `obj_io.cpp` for Android NDK `libc++` (which omits floating-point `std::from_chars`).
