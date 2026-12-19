# SandyR6 v0.3 Code Walkthrough — Part 04: STL & Wavefront OBJ I/O

This guide walks through every single line of SandyR6's 3D file import, export, and format-conversion modules:

1. [`src/core/stl_io.hpp`](../../src/core/stl_io.hpp) (lines 1–29) — Public API for Binary and ASCII STL loading/saving.
2. [`src/core/stl_io.cpp`](../../src/core/stl_io.cpp) (lines 1–368) — Chunked binary STL streaming, locale-independent ASCII STL parsing/formatting, robust format auto-detection, vertex welding, and AVX export transforms.
3. [`src/core/obj_io.hpp`](../../src/core/obj_io.hpp) (lines 1–53) — Public API for Blender-compatible Wavefront `.obj` import/export and one-step OBJ→STL conversion.
4. [`src/core/obj_io.cpp`](../../src/core/obj_io.cpp) (lines 1–520) — Full Wavefront OBJ parser (`o`/`g` groups, negative indices, backslash continuations), Newell-normal 2D ear-clipping n-gon triangulator, AVX axis/unit conversion, and OBJ writer.

---

## C/C++ Systems & File-Format Primer for This Module

Understanding why these files are written the way they are starts with four C/C++ fundamentals:

1. **Binary STL layout & why `std::memcpy` beats pointer casting**:
   A Binary STL file consists of an 80-byte header, a 4-byte little-endian `uint32_t` triangle count (`84` bytes total), and then `N` packed 50-byte triangle records:
   ```text
   Offset  Size   Contents
   0..11   12 B   float[3] face normal (nx, ny, nz)
   12..23  12 B   float[3] vertex 0 (x, y, z)
   24..35  12 B   float[3] vertex 1 (x, y, z)
   36..47  12 B   float[3] vertex 2 (x, y, z)
   48..49   2 B   uint16_t attribute byte count (typically 0)
   ```
   Notice that `50` is **not** divisible by `4` (`50 % 4 == 2`)! Every odd-indexed record begins on a 2-byte address, so casting `reinterpret_cast<const float*>(rec + 12)` violates both C/C++ **alignment requirements** and **strict aliasing** rules (Undefined Behavior). Calling `std::memcpy(v, rec + 12, 36)` into a properly aligned `float v[9]` array is 100% standards-compliant C/C++, and GCC/Clang compiles it down to a couple of fast unaligned vector load instructions (`movups`).
2. **Why `<charconv>` (`std::from_chars` / `std::to_chars`) instead of `sscanf` / `strtof` / `std::ostream`?**
   On Linux desktops with non-English locales—such as Chilean Spanish (`es_CL.UTF-8`), German (`de_DE.UTF-8`), or French (`fr_FR.UTF-8`)—Qt initializes `LC_NUMERIC` to use a comma (`,`) as the decimal separator. Under those locales, C's `strtof("1.25")` stops at `.` and returns `1.0`, and `fprintf("%.6f", 1.25f)` writes `"1,250000"`, silently corrupting ASCII STL and `.obj` files! C++17's `<charconv>` functions are **guaranteed locale-independent** (always using `.`), allocate zero heap memory, and run far faster than iostreams.
   *Subtlety*: By specification, `std::from_chars` does **not** skip leading whitespace and does **not** accept a leading `'+'` sign (e.g., `+1.5`), so our wrappers explicitly advance past spaces and an optional `'+'` first.
3. **Why STL requires vertex welding**:
   Both Binary and ASCII STL are "triangle soups"—they store 3 raw `(x, y, z)` vertices per triangle with **no** shared vertex index table. A closed mesh with `T` triangles stores `3T` vertices in STL, even though Euler's formula (`V ≈ T/2 + 2`) means only `~T/2` unique vertices actually exist! Welding via quantized spatial hashing (`QuantizedVertexKey` / `QuantKey`) reconstructs the indexed connectivity required by smooth normals, Laplacian smoothing, watertightness diagnostics, and subdivision.
4. **Why `static_cast<unsigned char>(c)` before `std::isspace(c)`?**
   In C/C++, `char` is signed on x86-64 Linux (`-128..127`). Passing a negative `char` (such as a UTF-8 non-ASCII byte in a filename or comment) directly to `std::isspace(int)` is **Undefined Behavior** (only `EOF` or values representable as `unsigned char` are valid). Casting to `unsigned char` first makes every character check completely safe.

---

## File 1: `src/core/stl_io.hpp` (Lines 1–29)

### Relationships in SandyR6

- **Includes / Calls into**:
  - [`src/core/mesh.hpp`](../../src/core/mesh.hpp) — `Mesh`, `Mat4`.
- **Included / Called by**:
  - [`src/core/stl_io.cpp`](../../src/core/stl_io.cpp) — implements `load_stl_file` and `save_stl_file`.
  - [`src/core/obj_io.hpp`](../../src/core/obj_io.hpp) & [`src/core/obj_io.cpp`](../../src/core/obj_io.cpp) — `convert_obj_to_stl` returns `StlIoResult`, takes `StlFormat`, and calls `save_stl_file`.
  - [`src/ui/main_window.cpp`](../../src/ui/main_window.cpp) — imports STL files (`load_stl_file`) and exports Binary/ASCII STL files (`save_stl_file`).
  - [`tests/test_core.cpp`](../../tests/test_core.cpp) — round-trip tests Binary and ASCII STL I/O, locale safety (`es_CL.UTF-8`), and real-world STL fixtures.

### Line-by-Line Walkthrough

- **Lines 1–6**: `#pragma once` include guard; includes `"core/mesh.hpp"` and `<string>`.
- **Lines 7–8**: Opens `namespace sandyr6`.
- **Lines 9–12**: Defines `enum class StlFormat { Binary, Ascii };` to distinguish the two STL encodings without error-prone booleans.
- **Lines 14–20**: Defines `struct StlIoResult`:
  - `ok`: `true` on success, `false` on error.
  - `error`: diagnostic message for the UI or CLI when `!ok`.
  - `detected_format`: format auto-detected on load (or requested on save).
  - `raw_triangles`: number of raw triangle records read or written.
  - `welded_vertices`: resulting unique vertex count after spatial welding (or vertex count written).
- **Lines 22–23**: Declares `load_stl_file(const std::string& path, Mesh& out_mesh, bool weld_vertices = true, float weld_epsilon = 1e-5f);`. Defaults enable vertex welding at `1e-5` mm (`0.01 µm`) tolerance.
- **Lines 25–27**: Declares `save_stl_file(const std::string& path, const Mesh& mesh, StlFormat format, const Mat4* transform = nullptr, const std::string& solid_name = "sandyr6_model");`. `transform` is an optional nullable pointer (`nullptr` skips the AVX transform copy); `solid_name` populates the ASCII `solid <name>` header.
- **Lines 28–29**: Blank line and closes `namespace sandyr6`.

---

## File 2: `src/core/stl_io.cpp` (Lines 1–368)

### Relationships in SandyR6

- **Includes / Calls into**:
  - [`src/core/stl_io.hpp`](../../src/core/stl_io.hpp) — its own header declarations.
  - [`src/core/memory_budget.hpp`](../../src/core/memory_budget.hpp) — `MemoryBudget::instance().can_allocate()` and `format_bytes()` to guard Binary and ASCII imports against the 10 GB DDR3 system RAM ceiling.
  - [`src/core/avx_math.hpp`](../../src/core/avx_math.hpp) (via `mesh.hpp`) — calls `avx_transform_points_copy()`, `avx_compute_face_normals_and_metrics()`, and `Mat4::determinant_3x3()`.
  - [`src/core/mesh.cpp`](../../src/core/mesh.cpp) — calls `Mesh::clear()`, `reserve()`, `add_vertex()`, `add_triangle()`, `recompute_normals_and_bounds()`, `memory_bytes()`.
- **Called by**:
  - `src/core/obj_io.cpp` (`convert_obj_to_stl`), `src/ui/main_window.cpp`, and `tests/test_core.cpp`.

### Line-by-Line Walkthrough

#### Includes and Locale-Independent `<charconv>` Helpers (Lines 1–47)

- **Lines 1–14**: Includes `"core/stl_io.hpp"`, `"core/memory_budget.hpp"`, and C++ standard headers (`<algorithm>`, `<array>`, `<cctype>`, `<charconv>`, `<cmath>`, `<cstdio>`, `<cstring>`, `<fstream>`, `<sstream>`, `<unordered_map>`).
- **Lines 15–18**: Opens `namespace sandyr6` and internal anonymous namespace `namespace {`.
- **Lines 19–27 (`parse_float_c_stl`)**: Parses a single float from pointer range `[p, end)`, advancing `p` in place:
  - **Line 20**: Skips leading ASCII whitespace safely via `static_cast<unsigned char>(*p)`.
  - **Line 21**: Skips an optional leading `'+'` sign because `std::from_chars` rejects `'+'`.
  - **Line 22**: Returns `false` if end-of-line was reached before any digits.
  - **Lines 23–26**: Calls `std::from_chars(p, end, out)`. If `res.ec != std::errc{}` (invalid syntax or out-of-range overflow), returns `false`; otherwise advances `p = res.ptr` and returns `true`.
- **Lines 29–46 (`format_stl_vec3_c`)**: Formats `<prefix><x> <y> <z><suffix>` into a fixed 192-byte stack buffer with zero locale dependence:
  - **Lines 30–34**: Declares `char buf[192]`, copies `prefix` via `std::memcpy`, sets cursor `cur = buf + plen` and safety limit `end = buf + sizeof(buf) - 32` (leaving 32 bytes for `suffix`).
  - **Lines 35–38**: Helper lambda `put_f(float v)` calls `std::to_chars(cur, end, v, std::chars_format::general, 6)` (6 significant digits, automatically choosing compact fixed or scientific notation, always using `.` decimal) and advances `cur`.
  - **Lines 39–41**: Writes `x`, `' '`, `y`, `' '`, `z`.
  - **Lines 42–45**: Appends `suffix` with `std::memcpy` and constructs `std::string(buf, cur - buf)`.
- **Line 47**: Blank separator line.

#### Quantized Vertex Key/Hash & Binary/ASCII Auto-Detection (Lines 48–105)

- **Lines 48–65**: Defines `QuantizedVertexKey` (`int64_t x, y, z` with `operator==`) and `QuantizedVertexHash` (Teschner spatial primes `73856093`, `19349663`, `83492791` XOR-combined in `uint64_t`, followed by the MurmurHash3 64-bit finalizer `h ^= h >> 33; h *= 0xff51afd7ed558ccdULL; h ^= h >> 33`).
- **Lines 67–102 (`is_binary_stl`)**: Robustly distinguishes Binary STL from ASCII STL without falling into the famous `"solid"` trap:
  - **Lines 68–69**: Initializes `out_tri_count = 0`; any file smaller than `84` bytes cannot be Binary STL (`return false`).
  - **Lines 71–75**: Seeks to offset `0`, reads the 80-byte header into `header[80]` and the 4-byte `uint32_t tri_count` immediately following it. (SandyR6 targets little-endian x86-64 Linux, matching the Binary STL little-endian specification.)
  - **Lines 77–81**: Computes `expected_binary_size = 84ULL + uint64_t(tri_count) * 50ULL` (using `uint64_t` prevents 32-bit overflow for files > 4 GB!). If `expected_binary_size == file_size`, the file is unambiguously Binary STL—even if its 80-byte header happens to begin with `"solid"`!
  - **Lines 83–94**: Otherwise, checks if the first non-whitespace token in `header` is `"solid"`. If so, reads up to the first `512` bytes from offset `0` and searches for ASCII STL keywords `"facet"` or `"endsolid"`; finding either confirms ASCII STL (`return false`).
  - **Lines 96–101**: Fallback for non-standard Binary STL files with trailing padding bytes: if `expected_binary_size <= file_size && tri_count > 0`, treats it as Binary; otherwise returns `false` (ASCII).
- **Lines 103–105**: Closes anonymous namespace.

#### `load_stl_file` (Lines 106–245)

- **Lines 106–118**: Opens `path` with `std::ios::binary | std::ios::ate` (`ate` = "at end", so `in.tellg()` immediately reports the exact byte size `file_size` without seeking twice). Rejects unreadable files and files `< 15` bytes (the shortest valid ASCII STL `"solid\nendsolid\n"` is 15 bytes).
- **Lines 120–124**: Detects Binary vs. ASCII via `is_binary_stl`, records `res.detected_format`, and clears `out_mesh`.
- **Lines 126–145 (Vertex welding setup)**:
  - **Line 126**: Computes `inv_eps = (weld_epsilon > 0.0f) ? (1.0f / weld_epsilon) : 1e5f`.
  - **Line 127**: Declares `weld_map` (`std::unordered_map<QuantizedVertexKey, uint32_t, QuantizedVertexHash>`).
  - **Lines 129–145 (`get_or_add_vertex` lambda)**: If `!weld_vertices`, appends directly. Otherwise quantizes `(x, y, z)` in `double` precision (`std::llround(double(coord) * inv_eps)`), looks up `key` in `weld_map`, and either returns the existing vertex index or appends a new vertex and caches it.
- **Lines 147–190 (Binary STL chunked reader)**:
  - **Lines 148–155**: **RAM budget guard**: estimates `est_bytes = uint64_t(bin_tris) * 140ULL` (~36 B/tri CPU mesh + ~72 B/tri GPU VBO + ~24 B/tri weld hash table + headroom) and checks `MemoryBudget::instance().can_allocate(est_bytes)` before allocating.
  - **Lines 157–160**: Pre-reserves `out_mesh` and `weld_map` using Euler's estimate (`bin_tris / 2 + 16` welded vertices, or `bin_tris * 3` unwelded) to eliminate vector/hash-table reallocations during streaming.
  - **Line 162**: Seeks past the 84-byte header directly to triangle 0.
  - **Lines 164–166**: Allocates a `4096 × 50 = 204,800`-byte (~200 KB) streaming buffer `chunk`—sized to fit comfortably inside a Sandy Bridge CPU's 256 KB L2 cache while minimizing Linux `read()` syscalls.
  - **Lines 168–189**: Streams batches of up to `4096` triangles:
    - **Lines 170–173**: Reads `batch * 50` bytes and computes actual complete records read `got = in.gcount() / 50`; breaks on unexpected EOF.
    - **Lines 175–186**: For each 50-byte record `rec = chunk.data() + i * 50`, copies bytes `12..47` (`36` bytes = 9 floats = 3 vertices, skipping the 12-byte stored normal and 2-byte attribute) into `float v[9]` via `std::memcpy`, welds vertices `a, b, c`, and adds non-degenerate triangles (`a != b && b != c && c != a`).
    - **Lines 187–188**: Decrements `remaining` and exits if a short read occurred.
  - **Line 190**: Records `res.raw_triangles = bin_tris`.
- **Lines 191–233 (ASCII STL streaming parser)**:
  - **Lines 193–197**: Seeks to offset `0`; sets up `line`, a 3-vertex accumulator `tri_verts`, counter `v_idx`, and `raw_count`.
  - **Lines 199–231**: Streams line by line with `std::getline(in, line)`:
    - **Lines 200–202**: Advances raw `const char* p` past leading whitespace.
    - **Line 203**: Checks if the line starts with `"vertex"` followed by whitespace (`(line_end - p) > 7 && strncmp(p, "vertex", 6) == 0 && isspace(p[6])`). This ignores `solid`, `facet normal`, `outer loop`, `endloop`, `endfacet`, and `endsolid` without allocating temporary tokens.
    - **Lines 204–210**: Parses 3 floats using locale-independent `parse_float_c_stl` and stores into `tri_verts[v_idx++]`.
    - **Lines 211–228**: Once 3 vertices are collected (`v_idx == 3`), welds them, emits non-degenerate triangles, increments `raw_count`, and resets `v_idx = 0`. Every `65,536` triangles (`(raw_count & 0xFFFF) == 0`—a cheap bitmask check instead of modulo division), verifies the 10 GB DDR3 memory budget and aborts cleanly if exceeded.
  - **Line 232**: Records `res.raw_triangles = raw_count`.
- **Lines 235–244**: Rejects files with zero valid triangles; calls `out_mesh.recompute_normals_and_bounds()` (which recomputes exact AVX face normals, smooth vertex normals, AABB, surface area, and volume); stores `res.welded_vertices = out_mesh.vertex_count()`, sets `res.ok = true`, and returns `res`.
- **Line 245**: Blank separator line.

#### `save_stl_file` (Lines 246–368)

- **Lines 246–255**: Initializes `res.detected_format = format`; rejects empty meshes.
- **Lines 257–273 (Optional AVX world-space transform)**:
  - **Lines 258–264**: Caches `nv`, `nt`, and sets read-only float pointers `px, py, pz` directly to `mesh.vx/vy/vz.data()`.
  - **Lines 266–273**: If `transform != nullptr`, allocates 32-byte-aligned buffers `tx, ty, tz`, transforms vertices out-of-place via `avx_transform_points_copy`, repoints `px, py, pz` to the transformed arrays, and records `flip_winding = (transform->determinant_3x3() < 0.0f)`.
- **Lines 275–280 (AVX exact face normals)**: Computes unit face normals `(fnx, fny, fnz)` from `(px, py, pz)` using `avx_compute_face_normals_and_metrics`. (Notice these are computed from the un-swapped index arrays `i0, i1, i2`, so when `flip_winding` is true, lines 308–310 and 345–347 negate the normal alongside swapping `i1` and `i2`!)
- **Lines 282–329 (Binary STL writer)**:
  - **Lines 283–287**: Opens `path` with `std::ios::binary | std::ios::trunc`.
  - **Lines 289–292**: Zero-initializes `char header[80] = {}`, copies the ASCII banner `"SandyR6 Binary STL (mm) - AVX SandyBridge Export"` (clamped to `79` bytes so it never overflows `header`), and writes 80 bytes.
  - **Lines 294–295**: Casts `nt` to `uint32_t` and writes the 4-byte triangle count.
  - **Lines 297–325**: Streams out in `4096`-triangle (`200` KB) chunks:
    - **Lines 303–322**: For each triangle `t`, resolves indices `(a, b, c)` (swapping `i1`/`i2` if `flip_winding`) and outward normal `(nx, ny, nz)` (negating if `flip_winding`), packs all 12 floats into `float rec[12]`, sets `uint16_t attr = 0`, and copies `48` bytes + `2` bytes into `buf` via `std::memcpy`.
    - **Lines 323–324**: Writes `batch * 50` bytes in one call and advances `written`.
  - **Lines 326–329**: Verifies `out.good()` to catch disk-full or I/O write failures.
- **Lines 330–360 (ASCII STL writer)**:
  - **Lines 331–335**: Opens `path` in text mode with `std::ios::trunc`.
  - **Lines 336–340**: Sanitizes `solid_name` (defaults to `"sandyr6_model"`, replaces whitespace with `'_'` so slicers don't misparse multi-word solid headers) and writes `"solid <safe_name>\n"`.
  - **Lines 341–354**: For each triangle `t`, resolves winding/normal flip and emits the standard ASCII facet block (`facet normal`, `outer loop`, 3× `vertex`, `endloop`, `endfacet`) using locale-independent `format_stl_vec3_c`.
  - **Lines 355–359**: Writes `"endsolid <safe_name>\n"` and checks `out.good()`.
- **Lines 362–368**: Populates `res.raw_triangles = nt`, `res.welded_vertices = nv`, `res.ok = true`, returns `res`, and closes `namespace sandyr6`.

---

## File 3: `src/core/obj_io.hpp` (Lines 1–53)

### Relationships in SandyR6

- **Includes / Calls into**:
  - [`src/core/avx_math.hpp`](../../src/core/avx_math.hpp) — `Mat4`, `Vec3`.
  - [`src/core/mesh.hpp`](../../src/core/mesh.hpp) — `Mesh`.
  - [`src/core/stl_io.hpp`](../../src/core/stl_io.hpp) — `StlIoResult`, `StlFormat`.
- **Included / Called by**:
  - [`src/core/obj_io.cpp`](../../src/core/obj_io.cpp) — implements `load_obj_file`, `save_obj_file`, and `convert_obj_to_stl`.
  - [`src/main.cpp`](../../src/main.cpp) — headless CLI mode (`--convert-obj-to-stl`) calls `sandyr6::convert_obj_to_stl()`.
  - [`src/ui/main_window.hpp`](../../src/ui/main_window.hpp) & [`src/ui/main_window.cpp`](../../src/ui/main_window.cpp) — calls `load_obj_file`, `save_obj_file`, and `convert_obj_to_stl` from File menu actions.
  - [`tests/test_core.cpp`](../../tests/test_core.cpp) — tests synthetic Y-up/n-gon OBJ import, multi-object Blender keycap OBJ import, OBJ round-trip export, OBJ→STL conversion, and `es_CL.UTF-8` locale independence.

### Line-by-Line Walkthrough

- **Lines 1–10**: `#pragma once`; includes `avx_math.hpp`, `mesh.hpp`, `stl_io.hpp`, `<cstddef>`, `<string>`, `<vector>`.
- **Lines 11–12**: Opens `namespace sandyr6`.
- **Lines 13–19 (`struct ObjImportOptions`)**: User-configurable import settings with sensible defaults:
  - `split_objects = true`: splits Wavefront `o` (object) and `g` (group) directives into separate editable scene objects.
  - `convert_y_up_to_z_up = false`: applies `+90°` X rotation when importing Y-up Blender exports into Z-up 3D-printing coordinates.
  - `scale_factor = 1.0f`: unit multiplier (`1.0` = mm, `10.0` = cm, `25.4` = inch, `1000.0` = meters).
  - `weld_vertices = true` & `weld_epsilon = 1e-5f`: optional per-component spatial welding.
- **Lines 21–24 (`struct ObjComponent`)**: Pairs an object/group `name` with its extracted `Mesh`.
- **Lines 26–33 (`struct ObjIoResult`)**: Structured return status containing `ok`, `error`, `source_vertices`, `source_faces`, `output_triangles`, and `component_count`.
- **Lines 35–38**: Declares `load_obj_file(path, out_components, options = {})`.
- **Lines 40–45**: Declares `save_obj_file(path, names, meshes, transforms, convert_z_up_to_y_up = false)`.
- **Lines 47–51**: Declares `convert_obj_to_stl(obj_path, stl_path, stl_format = StlFormat::Binary, options = {})`.
- **Lines 52–53**: Blank line and closes `namespace sandyr6`.

---

## File 4: `src/core/obj_io.cpp` (Lines 1–520)

### Relationships in SandyR6

- **Includes / Calls into**:
  - [`src/core/obj_io.hpp`](../../src/core/obj_io.hpp) — its own header declarations.
  - [`src/core/memory_budget.hpp`](../../src/core/memory_budget.hpp) — `MemoryBudget::instance().can_allocate()` and `format_bytes()`.
  - [`src/core/mesh_ops.hpp`](../../src/core/mesh_ops.hpp) — calls `apply_transform_to_mesh()` during OBJ import when scaling or rotating Y-up→Z-up.
  - [`src/core/stl_io.hpp`](../../src/core/stl_io.hpp) (via `obj_io.hpp`) — `convert_obj_to_stl()` calls `save_stl_file()`.
  - [`src/core/avx_math.hpp`](../../src/core/avx_math.hpp) — `Mat4::rotation_x`, `Mat4::scale`, `Mat4::identity`, `determinant_3x3`, `avx_transform_points_copy`, `avx_compute_face_normals_and_metrics`.
  - [`src/core/mesh.cpp`](../../src/core/mesh.cpp) — `Mesh::reserve`, `add_vertex`, `add_triangle`, `recompute_normals_and_bounds`.
- **Called by**:
  - `src/main.cpp`, `src/ui/main_window.cpp`, and `tests/test_core.cpp`.

### Line-by-Line Walkthrough

#### Includes, Spatial Hash, String Trimming, and Locale-Independent `<charconv>` Helpers (Lines 1–85)

- **Lines 1–15**: Includes `obj_io.hpp`, `memory_budget.hpp`, `mesh_ops.hpp`, and standard headers (`<algorithm>`, `<array>`, `<cctype>`, `<charconv>`, `<cmath>`, `<cstdio>`, `<cstdlib>`, `<cstring>`, `<fstream>`, `<unordered_map>`).
- **Lines 16–19**: Opens `namespace sandyr6` and internal anonymous namespace `namespace {`.
- **Lines 20–35**: Internal `QuantKey` + `QuantKeyHash` (same Teschner spatial primes + MurmurHash3 64-bit finalizer used across core modules).
- **Lines 37–43 (`trim_ws`)**: Trims leading and trailing whitespace using `static_cast<unsigned char>` and returns `s.substr(a, b - a)`.
- **Lines 45–54 (`parse_float_c`)**: Locale-independent `std::from_chars` float parser skipping leading spaces and optional `'+'`, advancing `p` on success.
- **Lines 56–72 (`format_vec3_c`)**: Locale-independent fixed-precision (`6` decimal places via `std::chars_format::fixed, 6`) writer for `"v "` and `"vn "` lines into a 160-byte stack buffer, returning `"<prefix><x> <y> <z>\n"`.
- **Lines 74–84 (`parse_face_vertex_index`)**: Parses the vertex position index from any Wavefront OBJ face token (`"12"`, `"12/3/4"`, `"12//4"`, `"-1/2/3"`):
  - **Line 76**: Skips optional `'+'`.
  - **Lines 77–79**: Calls `std::from_chars(tok, end, raw)`. Because `std::from_chars` stops automatically at the first non-digit character (like `'/'`), it extracts just the leading position index and ignores texture (`vt`) and normal (`vn`) indices cleanly in one call! Rejects parse errors and `raw == 0` (OBJ indices are 1-based, so `0` is illegal).
  - **Line 80**: Converts 1-based OBJ index to 0-based C++ array index: positive `raw` maps to `raw - 1`; negative `raw` counts backward from the end of `all_verts` (`num_verts + raw`, so `-1` is the most recently parsed vertex).
  - **Lines 81–83**: Bounds-checks `0 <= idx < num_verts`, writes `out_idx`, and returns `true`.
- **Line 85**: Blank separator line.

#### N-Gon Ear-Clipping Triangulator (`triangulate_polygon`, Lines 86–199)

Blender meshes frequently contain quads and concave n-gons (`f` lines with 4, 5, 10+ vertices). STL and GPU rendering require pure triangles, so every face passes through `triangulate_polygon`:

- **Lines 86–98 (Degenerate & triangle fast paths)**:
  - **Line 92**: Ignores polygons with `< 3` vertices.
  - **Lines 93–98**: For triangles (`n == 3`), appends `{poly[0], poly[1], poly[2]}` directly if all 3 indices are distinct.
- **Lines 99–113 (Quad shortest-diagonal split)**:
  - **Lines 101–104**: Fetches the 4 corner positions `a, b, c, d`.
  - **Lines 105–111**: Compares squared diagonal lengths `|a - c|² <= |b - d|²` (avoiding `sqrt`). Splits along the **shorter** diagonal (`(a,b,c)+(a,c,d)` or `(a,b,d)+(b,c,d)`), matching Blender's quad triangulation and avoiding skinny sliver triangles on bent quads.
- **Lines 115–130 (Newell's method polygon normal)**:
  - **Lines 116–123**: For `n >= 5`, computes the **Newell normal** by summing `(p0.y - p1.y)*(p0.z + p1.z)` (and cyclic permutations) around all edges. Unlike taking a single cross product `(p1 - p0) × (p2 - p0)` (which fails if the first corner is reflex/concave or collinear!), Newell's formula averages signed projected areas across the entire polygon and always recovers the true plane normal for arbitrary concave polygons.
  - **Lines 124–129**: If the polygon has near-zero area (`normal.length_sq() < 1e-16f`), falls back to a simple triangle fan from `poly[0]`.
  - **Line 130**: Normalizes `normal`.
- **Lines 132–139 (Dominant-axis 2D projection)**:
  - Finds which normal component (`|nx|`, `|ny|`, `|nz|`) has the largest magnitude (`drop = 0, 1, or 2`) and drops that coordinate via lambda `proj2`. Dropping the largest normal component guarantees maximum projected 2D area (minimal foreshortening) without needing to construct an arbitrary tangent basis.
- **Lines 141–152 (2D signed area & orientation)**:
  - **Lines 141–147**: Computes twice the 2D signed shoelace area `area2 = Σ (x0*y1 - x1*y0)`. Sets `orient = +1.0f` if counter-clockwise (`area2 >= 0`) or `-1.0f` if clockwise, so convexity tests below work regardless of which axis was dropped or whether the normal pointed `+` or `-`.
  - **Lines 149–152**: Defines 2D signed cross product `cross2(a, b, c) = (b - a) × (c - a)`.
- **Lines 154–193 (Ear-clipping loop)**:
  - **Lines 154–156**: Copies vertex list into working vector `rem` and sets iteration cap `guard = n * n` to prevent infinite loops on self-intersecting polygons.
  - **Lines 157–188**: While `rem.size() > 3`, tests every consecutive triple `(ip, ic, in)` (`prev`, `curr`, `next`):
    - **Line 166 (Convexity test)**: `cross2(pa, pb, pc) * orient <= 1e-8f` skips reflex (concave) or collinear corners—only strictly convex corners can be ears.
    - **Lines 168–180 (Empty-triangle containment test)**: Checks every other remaining vertex `pj` (`ij != ip, ic, in`). A point lies inside or on triangle `(pa, pb, pc)` if all three edge cross products (`c1, c2, c3`, multiplied by `orient`) are `>= -1e-7f`. If any other vertex intrudes inside the candidate triangle, `ic` is NOT a valid ear.
    - **Lines 181–186 (Clip ear)**: Emits triangle `{ip, ic, in}`, erases `ic` from `rem`, marks `ear_found = true`, and restarts the scan.
    - **Line 188**: If no valid ear was found (degenerate/self-intersecting input), breaks out.
  - **Lines 190–192**: Triangulates the final 3 vertices (or any malformed remainder after breaking early) as a triangle fan `{rem[0], rem[i-1], rem[i]}`.
- **Lines 195–200**: Defines `struct RawComponent { std::string name; std::vector<std::array<uint32_t, 3>> tris; };` to accumulate parsed triangles per `o`/`g` group before building final welded `Mesh` objects, and closes the anonymous namespace.

#### `load_obj_file` (Lines 202–406)

- **Lines 202–225 (File opening & RAM budget check)**:
  - Clears `out_components`, opens `path` with `std::ios::binary | std::ios::ate` to read `file_size`, rejects empty files, verifies `MemoryBudget::instance().can_allocate(file_size * 4ULL)` (4× raw text size covers parsed vertex array, raw triangle lists, weld tables, and final SoA meshes), and seeks back to offset `0`.
- **Lines 227–231**: Pre-reserves `all_verts` (`file_size / 36 + 64` heuristic—an average `"v x y z\n"` line is ~36 bytes) and sets up `raw_comps` plus name-lookup map `comp_index_by_name`.
- **Lines 233–248 (`select_component` lambda)**:
  - Trims whitespace (defaulting empty names to `"Object"`).
  - When `!options.split_objects`, merges everything into component `0` (creating it on first call).
  - When `options.split_objects`, reuses an existing component of the same name if seen earlier, or appends a new `RawComponent` and records its index.
- **Lines 250–256**: Initializes `current_comp`, `has_explicit_comp`, reusable polygon scratch buffer `face_poly` (reserved to 16 vertices to avoid per-face heap allocations), `line`, and continuation accumulator `pending`.
- **Lines 257–319 (Main line-by-line OBJ parser loop)**:
  - **Lines 259–270 (CRLF & backslash continuation)**: Strips trailing `'\r'` (Windows line endings). If a line ends with `'\\'`, appends it to `pending` (with a separating space) and `continue`s to read the next line; once a non-continued line arrives, stitches `pending + line` together and clears `pending`.
  - **Lines 272–275**: Skips leading whitespace and ignores blank lines or `'#'` comment lines.
  - **Lines 277–286 (`v x y z [w]` vertex position)**: Matches `'v'` followed by whitespace (thus cleanly ignoring `vn`, `vt`, and `vp` lines!), parses 3 floats via `parse_float_c`, and pushes `{x, y, z}` onto `all_verts`.
  - **Lines 287–289 (`o <name>` object directive)**: Selects/creates the named component and sets `has_explicit_comp = true`.
  - **Lines 290–298 (`g <name>` group directive)**: Trims group name. Many Blender exports emit both `o Cube` and immediately `g Cube`—line 294 avoids creating redundant empty splits by only switching component if no explicit `o` has been seen yet or `gname` actually differs from the current component's name.
  - **Lines 299–318 (`f <v1> <v2> <v3> ...` face directive)**:
    - Lazily creates default component `"OBJ_Model"` if faces appear before any `o`/`g`.
    - Walks whitespace-delimited tokens on the line (stopping at inline `'#'` comments), parsing each vertex position index via `parse_face_vertex_index` into `face_poly`.
    - If `face_poly.size() >= 3`, increments `res.source_faces` and triangulates into `raw_comps[current_comp].tris` via `triangulate_polygon`.
- **Lines 321–325**: Records `res.source_vertices = all_verts.size()` and errors out if zero vertices were found.
- **Lines 327–338 (Optional axis conversion & unit scaling matrix)**:
  - Checks whether `convert_y_up_to_z_up` is set or `|scale_factor - 1.0f| > 1e-6f`.
  - Starts from `Mat4::identity()`. If `convert_y_up_to_z_up`, left-multiplies `Mat4::rotation_x(+π/2)` (rotating Blender's Y-up, -Z-forward frame onto SandyR6's Z-up, +Y-forward frame). If scaled, left-multiplies uniform `Mat4::scale({s, s, s})` (clamping `s >= 1e-5f`).
- **Lines 340–395 (Per-component mesh assembly & welding)**:
  - **Line 340**: Computes `inv_eps` from `options.weld_epsilon`.
  - **Lines 342–395**: For each non-empty `RawComponent rc`:
    - Allocates `ObjComponent comp`, reserves vertices/triangles, and prepares either `weld_map` (spatial quantization) or `idx_remap` (exact global-to-local vertex index remapping when `weld_vertices == false`).
    - **Lines 354–374 (`add_vert` lambda)**: Maps global OBJ vertex index to a compact local index in `comp.mesh`, either welding coincident positions within `weld_epsilon` or deduplicating by `global_idx` so each component only stores vertices it actually uses.
    - **Lines 376–383**: Converts every triangulated face `{tri[0], tri[1], tri[2]}` to local indices and adds non-degenerate triangles to `comp.mesh`.
    - **Line 385**: Skips components whose triangles all collapsed to degenerate.
    - **Lines 387–391**: If `need_xform`, bakes `xform` via `apply_transform_to_mesh` (which runs AVX transform + `recompute_normals_and_bounds`); otherwise calls `recompute_normals_and_bounds()` directly.
    - **Lines 393–394**: Accumulates `res.output_triangles` and moves `comp` into `out_components`.
- **Lines 397–405**: Errors if zero valid components survived; populates `res.component_count`, sets `res.ok = true`, and returns `res`.
- **Line 406**: Blank separator line.

#### `save_obj_file` (Lines 407–500)

- **Lines 407–423**: Validates non-empty parallel `names`, `meshes`, and `transforms` vectors; opens `path` with `std::ios::trunc`.
- **Lines 425–426**: Writes Blender-friendly comment header recording units (`millimeters`) and coordinate frame (`Y-up` or `Z-up`).
- **Lines 428–430**: Builds `axis_xform`: `-90°` around X (`Mat4::rotation_x(-π/2)`) if exporting Z-up → Y-up for Blender's legacy OBJ importer, else `Mat4::identity()`.
- **Lines 432–434**: Initializes **1-based** Wavefront global counters `vert_offset = 1` and `norm_offset = 1` (OBJ vertex/normal indices are cumulative across all `o`/`g` groups in a file, NOT reset per object!) and a 192-byte stack line buffer `char line[192]`.
- **Lines 436–491 (Per-mesh export loop)**:
  - **Lines 437–438**: Skips null or empty meshes.
  - **Lines 440–445**: Sanitizes object name (defaults to `"Object_<idx+1>"`, replaces whitespace with `'_'`) and writes `o <safe_name>` and `g <safe_name>`.
  - **Lines 447–450**: Composes `total_m = axis_xform * transforms[idx]`, caches `nv` and `nt`, and computes `flip = (total_m.determinant_3x3() < 0.0f)`.
  - **Lines 452–458**: Transforms vertices into 32-byte-aligned `tx, ty, tz` via `avx_transform_points_copy` and writes every `"v x y z\n"` line using locale-independent `format_vec3_c`.
  - **Lines 460–471**: Computes unit face normals via `avx_compute_face_normals_and_metrics`—passing `flip ? i2 : i1` and `flip ? i1 : i2` directly into the AVX kernel so the returned normals `(fnx, fny, fnz)` are already correctly outward-facing! Writes every `"vn nx ny nz\n"` line via `format_vec3_c`.
  - **Lines 473–484**: Writes face definitions `"f a//ni b//ni c//ni\n"` using integer `std::snprintf` (integer formatting `%llu` has no decimal point and is locale-safe), applying `vert_offset`, `norm_offset`, and winding `flip`.
  - **Lines 486–490**: Advances `vert_offset += nv`, `norm_offset += nt`, and updates `res.source_vertices`, `res.output_triangles`, and `res.component_count`.
- **Lines 493–499**: Checks `out.good()` for disk write errors, sets `res.ok = true`, and returns `res`.
- **Line 500**: Blank separator line.

#### `convert_obj_to_stl` (Lines 501–520)

- **Lines 501–518**: Direct one-step Blender `.obj` → Binary/ASCII `.stl` pipeline used by both the CLI (`--convert-obj-to-stl`) and the Qt File menu:
  - **Lines 506–508**: Copies `options` and forces `opts.split_objects = false` so all OBJ objects/groups merge cleanly into a single printable mesh (`comps[0]`).
  - **Lines 510–515**: Calls `load_obj_file(obj_path, comps, opts)`; propagates any error message into `out_res.error` on failure.
  - **Line 517**: Saves `comps[0].mesh` directly to `stl_path` via `save_stl_file(stl_path, comps[0].mesh, stl_format, nullptr, comps[0].name)` and returns its `StlIoResult`.
- **Lines 519–520**: Blank line and closes `namespace sandyr6`.
