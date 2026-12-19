# SandyR6 v0.6rc Code Walkthrough — `08`: Automated Test & Benchmark Suites

This guide provides a complete, sequential technical walkthrough of SandyR6's standalone headless test and benchmark suites:

- [`tests/test_core.cpp`](../../tests/test_core.cpp) (all **23 core unit tests** covering geometry, AVX 1.0 parity, Halot R6 slicing, supports, all 5 Engineering Lab engines, and 3D UV light simulation)
- [`sandyr6-companion/tests/test_companion.cpp`](../../sandyr6-companion/tests/test_companion.cpp) (6 offline WiFi, RFC 6455 WebSocket, DES auth, `qCompress` upload & `.cxdlpv4` integrity tests)
- [`sandyr6-android/app/src/main/cpp/tests/test_android_core.cpp`](../../sandyr6-android/app/src/main/cpp/tests/test_android_core.cpp) (Android NEON-refactored core verification suite)

Every single line from line 1 to line 701 is covered below, building from C fundamentals (macros, `FILE*` I/O, `setlocale`, floating-point tolerances, pointers, threads, and lock-free CAS loops) to how the suite verifies every subsystem of `sandyr6_core`.

---

## C-to-C++ Testing Fundamentals Primer

If you come from C, `test_core.cpp` is deliberately lightweight and dependency-free—no GoogleTest, no Catch2, and **no Qt6**—relying on classic C/C++ idioms:

1. **The `do { ... } while (0)` Macro Guard (`CHECK(cond)`)**
   In C, wrapping a multi-statement macro in `do { ... } while (0)` makes it behave like a single statement everywhere (especially inside an unbraced `if (x) CHECK(y); else ...` without dangling-else bugs). Unlike standard C `assert()`, `CHECK(cond)` is **never compiled out under `-DNDEBUG` (Release builds)**—critical because SandyR6's AVX 1.0 Release build (`-O3 -march=sandybridge`) is the exact configuration we must test!
2. **Macro Stringification (`#cond`) & Source Diagnostics (`__FILE__`, `__LINE__`)**
   In the C preprocessor, `#cond` turns the raw expression tokens into a C string literal (so `CHECK(d_box.is_watertight)` prints `"d_box.is_watertight"` on failure), while `__FILE__` and `__LINE__` pinpoint the exact failing test line before `std::exit(1)` returns a non-zero exit code to CTest.
3. **Floating-Point Tolerance (`approx`)**
   IEEE-754 `float`/`double` geometry (trig-discretized cylinders/spheres, matrix multiplications, voxelized slice volumes) is never bit-identical to analytical formulas like $\frac{4}{3}\pi r^3$. Comparing `std::fabs(a - b) <= tol` verifies accuracy within controlled mathematical tolerances (e.g., `1e-3` mm for exact linear math, `2%–5%` for polygonal approximations of curved solids).
4. **Lock-Free Compare-And-Swap (`compare_exchange_weak`)**
   In C11/C++11 atomics, `while (done > prev && !max_done.compare_exchange_weak(prev, done)) {}` atomically updates a shared maximum across multiple concurrent OpenMP threads without a mutex: if another thread modified `max_done` between `load` and `compare_exchange_weak`, `prev` is refreshed with the latest value and the loop retries.
5. **C Locale Trap (`LC_NUMERIC` & Comma Decimals)**
   On European and Latin American Linux desktops (e.g., `es_CL.UTF-8`, `de_DE.UTF-8`), calling `std::setlocale(LC_NUMERIC, "")` changes `strtof`/`printf` to expect/emit commas (`1,5`) instead of dots (`1.5`), which corrupts ASCII STL and Wavefront OBJ files! Test 11 explicitly simulates a comma-decimal desktop locale to prove SandyR6's parsers and writers are immune.

---

## Relationships in SandyR6 (`test_core.cpp`)

- **How it is built and executed:**
  - Defined in [`CMakeLists.txt`](file:///home/alia/Documents/Repos/sandyr6/CMakeLists.txt#L86-L91) under `option(SANDYR6_BUILD_TESTS ... ON)`:
    - Compiles `tests/test_core.cpp` into executable `sandyr6_tests`.
    - Links **only** `sandyr6_core` (plus its transitive `Threads::Threads` and `OpenMP::OpenMP_CXX`). It does **not** link Qt6 or OpenGL, so it runs headlessly in CI or terminals without a Wayland/X11 display.
    - Registers `add_test(NAME sandyr6_unit_tests COMMAND sandyr6_tests)` for `ctest --output-on-failure`.
- **Core modules exercised (all 11 headers in `src/core/`):**

| Core Header | Tested By |
| :--- | :--- |
| `core/avx_math.hpp` | `test_cpu_and_memory`, `test_avx_transform_and_raycast`, `test_scene_undo_and_benchmark` |
| `core/memory_budget.hpp` | `test_cpu_and_memory`, `test_scene_undo_and_benchmark` |
| `core/mesh.hpp` | All geometry tests (`compute_diagnostics`, `local_bounds`, `last_metrics`, `recompute_normals_and_bounds`) |
| `core/primitives.hpp` | `test_primitives_watertight_and_volume` + fixture generator across all tests |
| `core/stl_io.hpp` | `test_stl_binary_and_ascii_roundtrip`, `test_halot_r6_cxdlpv4_slicer`, `test_blender_obj_read_edit_convert` |
| `core/obj_io.hpp` | `test_blender_obj_read_edit_convert` |
| `core/mesh_ops.hpp` | `test_avx_transform_and_raycast`, `test_modifiers_and_csg`, `test_v03_shape_sculpting_modifiers` |
| `core/csg.hpp` | `test_modifiers_and_csg` |
| `core/scene.hpp` | `test_scene_undo_and_benchmark`, `test_chitubox_supports_and_slice`, `test_size_mm_scaling_and_fit`, `test_blender_obj_read_edit_convert` |
| `core/supports.hpp` | `test_chitubox_supports_and_slice` |
| `core/slicer_cxdlpv4.hpp` | `test_halot_r6_cxdlpv4_slicer`, `test_chitubox_supports_and_slice`, `test_print_time_and_resin_estimator` |

- **Optional real-world test fixtures (relative to build directory `../test-stls/`):**
  - `../test-stls/test1.stl_0.05_1.8_2026_12_09_20_56_00.cxdlpv4` (genuine Creality Halot R6 file)
  - `../test-stls/test1.stl` (real user STL model)
  - `../test-stls/cherry_r1_outemu_components.obj` (4-component Blender keycap OBJ, 24,576 triangles)
  Each is guarded with `std::filesystem::exists(...)` so the test binary still passes cleanly in environments without the external fixtures.

---

## Sequential Line-by-Line Walkthrough (`tests/test_core.cpp`)

### Lines 1–39: Includes, `CHECK` Macro & `approx` Helper
- **Lines 1–11:** Includes every public header of `sandyr6_core` in alphabetical order (`avx_math.hpp` through `supports.hpp`).
- **Line 12:** Blank line.
- **Lines 13–21:** Standard C++ & C headers: `<atomic>`, `<chrono>`, `<clocale>`, `<cmath>`, `<cstdio>`, `<cstdlib>`, `<filesystem>`, `<iostream>`, `<thread>`.
- **Line 22:** Blank line.
- **Line 23:** `using namespace sandyr6;` — brings all `sandyr6::` symbols into scope for concise test code.
- **Line 24:** Blank line.
- **Lines 25–32 (`CHECK(cond)` macro):** Evaluates `cond`; if false, prints `"CHECK FAILED at <file>:<line>: <expression>\n"` to `std::cerr` and immediately terminates the process with exit code `1` (`std::exit(1)`).
- **Line 33:** Blank line.
- **Lines 34–38:** Opens anonymous `namespace {` (internal linkage, like C `static`) and defines `approx(double a, double b, double tol = 1e-2)` returning `std::fabs(a - b) <= tol`.
- **Line 39:** Blank line.

### Lines 40–52: Test 1 — `test_cpu_and_memory()`
- **Lines 40–45:** Calls `detect_cpu_info()`, prints CPU brand string, logical cores, and ISA flags (`AVX`, `AVX2`, `FMA`, `SSE4.2`), and asserts `cpu.has_avx` (using the classic C idiom `cond && "message"` so the explanatory string appears inside `#cond` if it fails!).
- **Lines 46–52:** Calls `MemoryBudget::query_system_memory()`, logs formatted Total RAM, Available RAM, and Process RSS, and checks `mem.total_ram_bytes > 0` to confirm `/proc/meminfo` parsing succeeded.

### Lines 54–88: Test 2 — `test_primitives_watertight_and_volume()`
Verifies that all 6 procedural 3D primitives are closed 2-manifolds with outward-pointing normals and accurate AVX-computed volumes:
- **Lines 55–61 (Box):** `20 × 30 × 40 mm` box (2×2×2 subdivisions). Checks `is_watertight`, `open_boundary_edges == 0`, `non_manifold_edges == 0`, exact volume $20 \times 30 \times 40 = 24{,}000\text{ mm}^3$ (±1.0), and surface area $2(600 + 1200 + 800) = 5{,}200\text{ mm}^2$ (±1.0).
- **Lines 63–67 (Cylinder):** Radius 10 mm, height 25 mm, 64 segments. Checks watertightness and volume within 2% of $\pi r^2 h = 7{,}853.98\text{ mm}^3$ (polygonal 64-gon inscribes slightly less area than a true circle).
- **Lines 69–70 (Cone):** Bottom radius 12 mm, top radius 0, height 30 mm, 48 segments; checks watertightness.
- **Lines 72–76 (UV Sphere):** Radius 15 mm, 20×36 segments. Checks watertightness and volume within 3% of $\frac{4}{3}\pi (15)^3 = 14{,}137.17\text{ mm}^3$.
- **Lines 78–79 (Torus):** Major radius 20 mm, minor radius 5 mm, 36×20 segments; checks watertightness.
- **Lines 81–85 (Hollow Tube):** Outer radius 15 mm, inner radius 10 mm, height 20 mm, 48 segments. Checks watertightness and volume within 2% of $\pi (15^2 - 10^2) \times 20 = 7{,}853.98\text{ mm}^3$.
- **Lines 87–88:** Prints `[PASS]` banner and closes function.

### Lines 90–118: Test 3 — `test_avx_transform_and_raycast()`
- **Lines 91–93:** Builds a `20×20×20 mm` box (local `X,Y ∈ [-10, 10]`, `Z ∈ [0, 20]`) and bakes `Mat4::from_trs({10, -5, 2}, {0, 0, 0}, {2, 2, 2})` into vertices using `apply_transform_to_mesh` (which calls `avx_transform_points`).
- **Lines 95–98:** Verifies exact post-transform bounds:
  - $X$: $[-10 \times 2 + 10,\; 10 \times 2 + 10] = [-10,\; 30]$
  - $Z$: $[0 \times 2 + 2,\; 20 \times 2 + 2] = [2,\; 42]$
- **Lines 100–107 (Hit Ray):** Casts a ray from `(10, -5, 100)` pointing straight down `(0, 0, -1)` through the box center using 8-wide AVX Möller-Trumbore `avx_raycast_mesh(...)` on the Structure-of-Arrays (SoA) vertex/index pointers (`vx/vy/vz`, `i0/i1/i2`). Verifies `hit.hit == true` and top-face intersection at `Z = 42.0 ± 1e-3`.
- **Lines 109–117 (Miss Ray):** Casts a ray from `(100, 100, 100)` downward (outside `X ∈ [-10, 30]`), checks `!miss_hit.hit`, prints `[PASS]`.

### Lines 120–148: Test 4 — `test_stl_binary_and_ascii_roundtrip()`
- **Lines 121–126:** Generates a reference torus (`orig`), computes its baseline diagnostics, and builds temporary paths in `std::filesystem::temp_directory_path()` (`/tmp/sandyr6_test_bin.stl` and `/tmp/sandyr6_test_asc.stl`).
- **Lines 128–135 (Binary STL):** Writes Binary STL, reloads with vertex welding (`true`), verifies format auto-detection (`StlFormat::Binary`), exact triangle count match, watertightness (proving welding stitched shared vertices back into a manifold!), and signed volume preservation (±1.0 mm³).
- **Lines 137–143 (ASCII STL):** Repeats the full write/reload/autodetect/watertightness cycle for `StlFormat::Ascii`.
- **Lines 145–148:** Cleans up both temporary files and prints `[PASS]`.

### Lines 150–181: Test 5 — `test_modifiers_and_csg()`
- **Lines 151–162 (Chained Mesh Modifiers):** Creates a `20×20×40 mm` box and sequentially applies:
  - `mirror_mesh(m, 0)` → checks watertightness and **positive** signed volume (verifying that mirroring flipped triangle winding so normals didn't invert!).
  - `taper_mesh`, `twist_mesh`, `bend_mesh`, `laplacian_smooth`, `offset_mesh_normals`, and `subdivide_midpoint` (verifying `ok` and `triangle_count() > 200`).
- **Lines 164–169 (Planar Cut):** Slices a `20×20×30 mm` box horizontally at `Z = 15.0 mm` (`keep_above = true`, `cap = true`). Verifies `min_pt.z == 15.0` and remaining capped volume is $20 \times 20 \times 15 = 6{,}000\text{ mm}^3$ (±5.0).
- **Lines 171–180 (CSG Boolean Subtract):** Subtracts a radius-8 mm, height-40 mm cylinder translated to `Z = -5` from a `30×30×30 mm` cube. Verifies `csg_r.ok` and resulting volume within 5% of $30^3 - \pi(8^2)(30) = 27{,}000 - 6{,}031.86 = 20{,}968.14\text{ mm}^3$.

### Lines 183–209: Test 6 — `test_scene_undo_and_benchmark()` & Closing Anonymous Namespace
- **Lines 184–192 (Scene Undo/Redo):** Adds 1 box (`size == 1`), duplicates it (`size == 2`), calls `sc.undo()` (`size == 1`), calls `sc.redo()` (`size == 2`).
- **Lines 194–206 (AVX Throughput Benchmark):** Builds a high-density sphere (`128 × 256` → ~65k tris), subdivides once (`~260k` tris), and times `avx_transform_points(...)` + `recompute_normals_and_bounds()` using monotonic `std::chrono::steady_clock`, logging triangle count, formatted RAM footprint, and elapsed milliseconds.
- **Lines 208–209:** Closes anonymous `namespace {` (tests defined from line 210 onward have normal external linkage; both styles compile cleanly into the single test binary).

### Lines 210–336: Test 7 — `test_halot_r6_cxdlpv4_slicer()`
Four comprehensive subtests covering the Creality Halot R6 `.cxdlpv4` slicer:
- **Lines 211–228 (Subtest 1 — Native Creality Reference File):** If `../test-stls/test1.stl_0.05_1.8_2026_12_09_20_56_00.cxdlpv4` exists, calls `inspect_cxdlpv4_file(..., true)` and asserts every header/footer field against the genuine Halot Box export: magic `"CXSW3DV2"`, version `4`, machine `"HALOT-R6"`, resolution `1620×2560`, 16 layers (2 bottom), `300×300` & `120×120` previews, valid CRC-32/IEEE0, and exact checksum `0xef9f6ab9u`.
- **Lines 230–269 (Subtest 2 — Exact Box Slice & Roundtrip):** Slices a `20×20×10 mm` box (4.00 mL) at 0.05 mm layer height (1× AA), timing it. Verifies `sr.ok`, `!clipped_to_build_volume`, exactly `200` layers, voxel volume `4.0 ± 0.06 mL`, both RGB565 preview buffer sizes (`300×300` and `120×120`), writes `/tmp/sandyr6_halot_r6_box.cxdlpv4`, re-reads and verifies CRC-32, physical screen dimensions (`82.62 × 130.56 mm`), layer count, and volume, then deletes the temp file.
- **Lines 271–294 (Subtest 3 — Real User STL with 2×2 SSAA):** If `../test-stls/test1.stl` exists, loads it, slices with `anti_aliasing = 2`, checks expected layer range (`110..125`), writes `.cxdlpv4`, verifies CRC-32 and layer count, removes temp file, and logs timing.
- **Lines 296–336 (Subtest 4 — v0.1-r1 Threaded Progress & Clean Cancel Regression):**
  - Lines 298–323: Builds a 16k-triangle sphere (r = 10 mm → 400 layers @ 0.05 mm) and slices it inside a background `std::thread bg`. The progress callback atomically tracks `max_done` using a lock-free `compare_exchange_weak` CAS loop (lines 309–310), proving progress reaches `djob.layers.size()` without data races. Verifies `finished.load()`, layer count (`398..401`), and voxel sphere volume against $\frac{4}{3}\pi(1\text{ cm})^3 \approx 4.189\text{ mL}$ (±0.15 mL).
  - Lines 325–334: Runs a second slice whose progress callback returns `done < 10` (requesting cancellation after 10 layers). Verifies `!cres.ok` and that OpenMP exits cleanly with zero deadlock.

### Lines 338–425: Test 8 — `test_chitubox_supports_and_slice()`
Three end-to-end tests of the v0.2 Chitubox-style resin support system:
- **Lines 339–365 (Subtest 1 — Auto-Supports + Cross-Bracing + Raft):**
  - Creates a torus (`R=14, r=4.5 mm`) lifted to `Z = 6.0 mm`. Configures Medium preset with `cross_bracing = true`, `add_raft = true`, `45°` overhang threshold, `4.0 mm` spacing.
  - Runs `generate_auto_supports(...)` and verifies `gr.ok` and `>= 6` auto pins placed.
  - Calls `sc.sync_support_mesh_for(mid, cfg, &mr)` and verifies companion `[Supports]` object creation, `mr.braces_added > 0`, `> 500` triangles, positive volume `> 10 mm³`, and raft bottom resting on `Z = 0.0 ± 0.02 mm`.
- **Lines 367–392 (Subtest 2 — Manual Pin Add, Pointer Safety, Raycast Pick & Undo):**
  - **Line 368:** Explicitly re-fetches `model = sc.find(mid);` with the comment explaining that `sync_support_mesh_for` may have reallocated `Scene::objects_`!
  - Lines 370–378: Calls `build_support_pin(...)` at `(14, 0, 6.1)` with downward normal `(0, 0, -1)`. Verifies `built == true`, `is_manual == true`, `!hits_model_base`, and `base_pos.z == 0.0`.
  - Lines 380–383: Pushes undo, appends `manual_pin`, syncs mesh, verifies pin count increased by 1.
  - Lines 385–388: Casts a horizontal ray `origin=(14, -20, 3), dir=(0, 1, 0)` straight at the manual pin shaft and verifies `find_closest_support_pin(..., 2.0f) >= 0`.
  - Lines 390–392: Calls `sc.undo()` and confirms pin count cleanly reverts to `before_man`.
- **Lines 394–425 (Subtest 3 — Combined Model + Supports `.cxdlpv4` Slice):**
  - Collects both visible objects (`meshes.size() == 2`: Model + `[Supports]`), slices them together at 0.05 mm (`290..310` layers for ~15 mm total height), writes `.cxdlpv4`, validates CRC-32 and layer count, removes temp file, and logs summary.

### Lines 427–479: Test 9 — `test_print_time_and_resin_estimator()`
Verifies the exact analytical math of `estimate_halot_r6_print(...)`:
- **Lines 428–449:** Sets up a `20×20×10 mm` box (4.000 mL, `is_sup = false`) and a `r=2, h=10 mm` cylinder (~0.1257 mL, `is_sup = true`), explicit Halot R6 timings (`0.05 mm` layers, 4 bottom @ 25 s, normal @ 2 s, light-off 4 s, density `1.10 g/mL`, price `$30/L`), 5% wash loss, and 1000 mL bottle.
- **Lines 451–461:** Asserts every output field:
  - `has_geometry && fits_halot_r6`
  - `total_layers == 200`, `bottom_layers == 4`, `normal_layers == 196`
  - `bottom_exposure_total_s == 4 × 25 = 100.0 s`
  - `normal_exposure_total_s == 196 × 2 = 392.0 s`
  - `light_off_total_s == 196 × 4 = 784.0 s` (note `bottom_light_off_s == 0`)
  - `model_volume_ml ≈ 4.0`, `support_volume_ml ∈ (0.10, 0.15)`
  - `wash_loss_ml ≈ 5%` of `(model + support)`
  - `total_weight_g ≈ total_resin_ml × 1.10`, `estimated_cost ≈ total_resin_ml × 0.03`.
- **Lines 463–468 (Sensitivity Check):** Doubles `normal_exposure_s` from `2.0 s` to `4.0 s` and verifies `est2.total_print_time_s - est1.total_print_time_s == +392.0 s` (`+2 s × 196 normal layers`).
- **Lines 470–479 (Build Volume Warning Check):** Tests a `120×150×50 mm` box exceeding Halot R6's `82.62×130.56×160 mm` volume, verifying `!est_huge.fits_halot_r6`.

### Lines 481–514: Test 10 — `test_size_mm_scaling_and_fit()`
- **Lines 482–485:** Adds a `20×40×10 mm` box to a `Scene`.
- **Lines 487–492 (Uniform Resize):** Resizes axis `0` (X) to `50 mm` (`uniform = true`, 2.5× factor) and asserts world AABB becomes `50 × 100 × 25 mm`.
- **Lines 494–499 (Non-Uniform Resize):** Resizes axis `2` (Z) to `60 mm` (`uniform = false`) and asserts X/Y remain `50 × 100 mm` while Z becomes `60 mm`.
- **Lines 501–513 (Fit to Halot R6):** Scales X to `160 mm` (oversized), calls `o->fit_within_mm({82.62, 130.56, 160.0}, 2.0f)`, and verifies all 3 extents fit inside the 2 mm XY margin (`width - 4 mm`, `depth - 4 mm`) and Z clearance (`height - 2 mm`) with `fb.min_pt.z == 0.0`.

### Lines 516–626: Test 11 — `test_blender_obj_read_edit_convert()`
- **Lines 517–554 (Subtest 1 — Synthetic Blender 4.2 OBJ Edge Cases):**
  - Lines 520–544: Uses raw C `<cstdio>` (`std::fopen`, `std::fputs`, `std::fclose`) to write `/tmp/sandyr6_blender_syn.obj` containing a `10×10×10 mm` cube (`o QuadCube`) exercising **every** Wavefront OBJ face syntax:
    - Quad with `v/vt/vn`: `f 5/1/1 6/1/1 7/1/1 8/1/1`
    - Quad with `v//vn` (missing UV): `f 1//1 4//1 3//1 2//1`
    - Bare vertex quads: `f 1 2 6 5` etc.
    - **Negative relative vertex indices**: `f -4 -8 -5 -1` (counting backwards from the 8 vertices already defined!).
  - Lines 545–554: Parses with `convert_y_up_to_z_up = false`, verifies 1 component named `"QuadCube"`, 12 triangulated faces (6 quads × 2 tris), watertightness, and exact volume `1000.0 mm³`, then removes the temp file.
- **Lines 556–625 (Subtest 2 & 3 — Real 4-Component Blender Keycap OBJ & Comma-Locale Regression):**
  - Lines 557–570: If `../test-stls/cherry_r1_outemu_components.obj` exists, loads with `split_objects = true` and verifies all 4 named components (`01_skirt_walls`, `02_top_dish_cap`, `03_stem_gusset`, `04_outemu_stem_mount`) totaling `24,576` triangles.
  - Lines 572–579: Loads all 4 into `Scene` and checks combined bounding box (`18.0 × 18.0 × 9.3955 mm`).
  - Lines 581–592: Runs direct `convert_obj_to_stl(..., StlFormat::Binary)`, reloads the STL, and confirms `24,576` triangles and identical bounds.
  - Lines 594–610: Exports the 4-object scene back out via `save_obj_file(...)`, re-loads it to confirm 4 components and 24,576 triangles survive roundtrip, and deletes both temp files.
  - **Lines 612–622 (Comma-Decimal `LC_NUMERIC` Locale Regression):** Calls `std::setlocale(LC_NUMERIC, "")` to activate the host system locale (e.g., `es_CL.UTF-8` where decimal separator is `,`), verifies OBJ loading, OBJ→ASCII STL writing, and ASCII STL re-reading all still yield exact `24,576` triangles, removes the temp file, and restores `std::setlocale(LC_NUMERIC, "C")`.
  - Lines 624–626: Prints `[PASS]` and closes function.

### Lines 628–684: Test 12 — `test_v03_shape_sculpting_modifiers()`
Verifies all 6 v0.3 shape-sculpting and array operations:
- **Lines 629–639 (1. Hollow Shell):** Hollows a radius-20 mm sphere with a 2 mm wall. Checks `hr.ok`, exact doubling of triangles (`orig_tris * 2`, outer + inverted inner shell), watertightness, and shell volume within 5% of the analytical hollow-sphere ratio $V_{\text{solid}} \cdot \left(1 - \left(\frac{18}{20}\right)^3\right) = 0.271\,V_{\text{solid}}$.
- **Lines 641–651 (2. Spherize):** Applies `spherize_mesh(cube, 1.0f)` to a 4×4×4 subdivided 20 mm cube, then iterates over every vertex measuring radial distance from centroid `cc`; asserts `rmax - rmin < 0.05f` (all vertices converged onto a single sphere!).
- **Lines 653–660 (3. Bulge/Pinch):** Subdivides a cone and applies `bulge_pinch_mesh(cone, 2, 0.80f)`; verifies X width grew by `> 15%` and volume grew by `> 35%`.
- **Lines 662–666 (4. Shear):** Shears a cone along Z by `0.50` in +X; verifies `max_pt.x` shifted outward by `> 1.5 mm`.
- **Lines 668–673 (5. Wave & Organic Noise Displacement):** Applies fluted wave displacement (`organic = false, seed = 42`) and verifies X extent expanded beyond `30.5 mm` (from 30.0 mm), then applies organic 3D noise (`organic = true, seed = 99`) and verifies the mesh stays watertight.
- **Lines 675–683 (6. Radial Array):** Clones a `4×6×10 mm` box 6 times at radius 15 mm around Z (`axis = 2`). Checks `ar.ok`, exact 6× triangle multiplication (`tooth_tris * 6`), and rotational symmetry (`size().x ≈ size().y` within 3 mm).

### Lines 686–701 (v0.3 Baseline) & Expanded Tests 13–23 (v0.3-r0 → v0.6rc)

Since v0.3, `tests/test_core.cpp` expanded to **23 sequential test suites** (all executed in `main()`):

| Test # | Function Name | What It Proves (Why It Exists) |
|---|---|---|
| **13** | `test_copy_cut_paste_clipboard()` | Verifies Copy / Cut / Paste / Paste-In-Place / Duplicate and single-step Undo/Redo memory safety. |
| **14** | `test_v03r1_raycast_and_balanced_supports()` | Verifies watertight `1e-5f` triangle-edge raycasting, plateau BFS island merging (prevents flat-bottom pin spam), monotonic `density_percent` scaling, and balanced pin counts on the real 24,576-triangle Blender keycap OBJ. |
| **15** | `test_multi_select_operations()` | Verifies multi-selection (`toggle_selected`, `select_all`, `invert_selection`), combined group AABB, and atomic multi-object Copy/Cut/Paste/Duplicate/Delete + Undo. |
| **16** | `test_auto_copy_fill_and_grid()` | Verifies Halot R6 `FillBuildPlate` packing (18 keycaps), 90° Z auto-rotation detection (12 → 14 bars), 2×2 custom Grid with cloned resin supports, FixedCount, and single-step Undo. |
| **17** | `test_v03r2_save_stl_and_obj()` | Verifies full multi-object Binary STL, ASCII STL, Z-Up OBJ, and Blender Y-Up OBJ save/reload roundtrips. |
| **18** | `test_v04_monotonic_revision_and_live_sync()` | Proves `Mesh::revision` (`std::atomic<uint64_t>`) **never collides** across support add/delete, Planar Cut, Repair, Radial Array, or Undo/Redo, and verifies `Scene::translate_supports_xy()` moves pins + `[Supports]` VBO vertices in lockstep. |
| **19** | `test_standalone_support_copy_and_repair()` | Verifies cloning `[Supports]` into an independent unlocked mesh (`copy_supports_as_standalone`) and 1-click unified `merge_and_repair_selected()` into a single watertight solid resting on `Z = 0`. |
| **20** | `test_avx_resin_exposure_estimator()` | Compares 8-wide AVX 1.0 `avx_eval_jacobs_exposure_curve()` against exact scalar `std::exp()` on `count = 11` (8 SIMD lanes + 3 scalar tail) within `5e-4` relative error; verifies resin chemistry ordering, density/pigment/temp sensitivity, 11 Creality presets, `30% PLA / 70% Standard` Beer–Lambert & Grunberg–Nissan blend, and worn FEP / aged LCD UV attenuation. |
| **21** | `test_anti_snap_support_thickness()` | Compares 8-wide AVX 1.0 `avx_eval_support_thickness_curve()` against scalar `exp`/`sqrt` within `5e-4`; verifies room-temp thickening, vat film ordering (`ACF < nFEP < FEP < Worn FEP`), Creality presets, weight-invariant `%` blend normalization (`3:7 == 30:70`), and all 13 physical factors (hollow suction cups, tilt angle, lift speed, FEP age, exposure margin, pigment, humidity, layer height, light-off rest). |
| **22** | `test_structural_thickness_and_load_capacity()` | Verifies 8-wide AVX 1.0 `avx_eval_structural_load_curve()` across all 5 formula kernels, exact closed-form 3-point bending (`234 N` ultimate / `93.6 N` safe), 4× cantilever ratio, inverse bisection self-consistency, all 8 geometric shapes, Creality presets, `%` blend, Green/Standard/Heat/Over-Cured states, Sustained Creep, near-HDT softening, cold-vat micro-void knockdown, and Impact ductility. |
| **23** | `test_post_cure_time_engine()` | Compares 8-wide AVX 1.0 `avx_eval_post_cure_curve()` against exact scalar formula (`1e-4`), verifies Creality resin cure-dose ordering, `30% PLA / 70% Std` blend, Water-Submerged < Dry Air < Manual Flip, **Water-Washable water-submerged HIGH risk hazard**, UV station irradiance scaling, Dark vs. Clear yellowing, and model-aware $2V/A$ thickness (thin 1.5 mm plate vs. thick 30 mm cube staged 3-cycle schedule + hollow interior UV flag). |
| **24** | `test_uv_light_source_simulator()` | Verifies inverse-square distance scaling, top-lit cube shadow coverage (`66.7%` static), foil bounce lift (`30%` vs `0%`), 360° turntable shadow reduction (`66.7% -> 16.7%`), concave torus AVX 1.0 self-shadow occlusion (`shadows ON < shadows OFF`), and coupling with Post-Cure's **DIY 405nm LED Lamp** mode. |

### Companion & Android Host Test Suites
- **`sandyr6_companion_unit_tests`** (`sandyr6-companion/tests/test_companion.cpp`): Tests strict RFC-1918 local-LAN blocking, `.cxdlpv4` RGB565/RLE decode & offline patch CRC preservation, real loopback RFC 6455 WebSocket + HTTP upload + job/jog control, live zero-upload telemetry & parameter sync, real Halot R6 firmware quirks (DES token, binary+NUL JSON, stringified ints), and `compress=true` chunked upload negotiation (`Qt qCompress`, Raw zlib, Gzip).
- **`android_core_tests`** (`sandyr6-android/app/src/main/cpp/tests/test_android_core.cpp`): Compiles and executes the exact Android NEON-refactored core (`sandyr6_android_core`) directly on the Linux host with zero Qt/Wayland dependencies, testing primitives, STL/OBJ, `.cxdlpv4` slicing, Anti-Snap v2, Exposure v2, Strength v2, Post-Cure Engine, and the 3D UV Light Source Simulator.

### How to Add Your Own Unit Test
1. Write a new `void test_my_feature() { ... CHECK(...); std::cout << "[PASS] ...\n"; }` function right above `int main()` in `tests/test_core.cpp`.
2. Call `test_my_feature();` inside `main()`.
3. Run:
   ```bash
   cmake --build build --target sandyr6_tests -j4
   ctest --test-dir build --output-on-failure -V
   ```


---

## v0.7 Test Suites Added (`tests/test_core.cpp` & `test_android_core.cpp`)

SandyR6 v0.7 expands `tests/test_core.cpp` to **26 automated test suites** (plus mirrored Android host tests):

- **Suite 25 — `test_scene_grouping_and_reordering()`**:
  Verifies `group_selected`, `rename_group`, `set_group_visible`, `select_group`, `move_group_in_order`, `move_object_in_order`, `reorder_from_outliner` (including automatic pruning of empty groups), `assign_object_to_group`, `ungroup_selected`, and full Undo/Redo snapshot roundtrips.
- **Suite 26 — `test_supports_v3_and_nonzero_winding_keycap()`**:
  - **Non-Zero Winding Solid Union**: Slices two overlapping boxes (`-3 mm` & `+3 mm`) and asserts **zero black XOR void pixels** while verifying a hollow tube (`make_tube`) preserves its open center hole (`center_px == 0`).
  - **Real Blender Keycap (`cherry_r1_outemu_components.obj`, 24,576 tris)**:
    - Flat lifted Z+5mm (`FineKeycap`): confirms `suction_cup_warning == true` (`~203 mm²` enclosed cavity) and `remaining_slice_islands == 0`.
    - Tilted `45° X + 30° Y` (`FineKeycap`): confirms `suction_cup_warning == false`, `y_branches_merged >= 3` (`18` merged), `remaining_slice_islands == 0`, watertight single-skin support mesh (`open_boundary_edges == 0`), and **zero overlap voids (`0` pixels lost)** across the full Model + Supports `.cxdlpv4` slice.
    - Multi-component assembly test: supports `02_top_dish_cap` with sibling skirt/gusset/stem meshes passed as obstacles.
