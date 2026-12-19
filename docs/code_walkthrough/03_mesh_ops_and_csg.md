# SandyR6 v0.3 Code Walkthrough — Part 03: Mesh Operations & CSG Boolean Engine

This guide walks through every single line of SandyR6's mesh editing and Constructive Solid Geometry (CSG) modules:

1. [`src/core/mesh_ops.hpp`](../../src/core/mesh_ops.hpp) (lines 1–75) — Public API for 18 in-place and multi-mesh geometric modifiers, repair, and cutting operations.
2. [`src/core/mesh_ops.cpp`](../../src/core/mesh_ops.cpp) (lines 1–724) — Complete implementations combining AVX 1.0 SIMD kernels, spatial quantization hashing, 3D value noise, planar clipping, and memory-budget checks.
3. [`src/core/csg.hpp`](../../src/core/csg.hpp) (lines 1–20) — Public API for solid Boolean operations (`Union`, `Subtract`, `Intersect`).
4. [`src/core/csg.cpp`](../../src/core/csg.cpp) (lines 1–337) — Double-precision Binary Space Partitioning (BSP) tree CSG engine with polygon splitting, tree inversion, and vertex welding.

---

## C/C++ & Geometry Primer for This Module

Before diving line by line, keep these low-level building blocks in mind:

- **Structure-of-Arrays (SoA) & 32-byte alignment**: Unlike an Array-of-Structs (`struct Vertex { float x, y, z; }`), `sandyr6::Mesh` stores separate `AlignedVector<float>` arrays `vx`, `vy`, `vz` (and `vnx`, `vny`, `vnz`, `fnx`, `fny`, `fnz`) plus index arrays `i0`, `i1`, `i2`. Each array is allocated via `posix_memalign(..., 32, ...)` so an Intel Sandy Bridge CPU can load 8 contiguous `float`s (`8 × 4 = 32` bytes) into one 256-bit AVX register (`__m256`) with `_mm256_load_ps`. Passing `.data()` yields a raw C `float*` pointing to that 32-byte-aligned buffer.
- **Triangle winding & signed determinant**: Every triangle `(i0[t], i1[t], i2[t])` follows the right-hand rule: its outward normal is `(v1 - v0) × (v2 - v0)`. If you mirror a mesh (negative scale on 1 or 3 axes), the 3×3 upper-left determinant of the transform matrix becomes negative (`mat.determinant_3x3() < 0.0f`), turning the mesh inside-out unless you swap two indices (`std::swap(mesh.i1, mesh.i2)`). In SoA layout, swapping `i1` and `i2` swaps two `std::vector` headers in **O(1)** time (just 3 pointer swaps in C++, zero data copying!).
- **Column-major 4×4 matrices (`Mat4`)**: `Mat4::m[16]` follows OpenGL column-major memory order: `m[col * 4 + row]`. Column 0 is `m[0..3]` (X basis), column 1 is `m[4..7]` (Y basis), column 2 is `m[8..11]` (Z basis), and column 3 is `m[12..15]` (translation). Multiplying `M * (x, y, z, 1)^T` computes:
  - `x' = m[0]*x + m[4]*y + m[8]*z  + m[12]`
  - `y' = m[1]*x + m[5]*y + m[9]*z  + m[13]`
  - `z' = m[2]*x + m[6]*y + m[10]*z + m[14]`
- **Spatial quantization hashing**: Comparing floating-point vertices directly fails when two nominally identical corners differ by `1e-6` mm due to rounding or ASCII text formatting. Multiplying each coordinate by `1 / epsilon` and rounding to `int64_t` (`std::llround`) maps nearby points into identical integer lattice cells, allowing O(1) deduplication ("welding") in an `std::unordered_map`.
- **Smart pointers & heap trees (`std::unique_ptr`)**: In C, a binary tree node holds raw pointers (`BspNode* front, *back`) requiring manual `free()` recursion to avoid memory leaks. C++'s `std::unique_ptr<BspNode>` has the exact same size and performance as a raw C pointer (`8` bytes on x86-64), but its destructor automatically destroys and frees child subtrees when the root goes out of scope (RAII).

---

## File 1: `src/core/mesh_ops.hpp` (Lines 1–75)

### Relationships in SandyR6

- **Includes / Calls into**:
  - [`src/core/mesh.hpp`](../../src/core/mesh.hpp) — provides `Mesh`, `Mat4`, `Vec3`, `AABB`, `AlignedVector`, and AVX kernel declarations (transitively via `core/avx_math.hpp`).
- **Included / Called by**:
  - [`src/core/mesh_ops.cpp`](../../src/core/mesh_ops.cpp) — implements all 18 functions declared here.
  - [`src/core/csg.hpp`](../../src/core/csg.hpp) — reuses `OpResult` as the return type of `csg_boolean`.
  - [`src/core/obj_io.cpp`](../../src/core/obj_io.cpp) — calls `apply_transform_to_mesh()` when applying import scale and Y-up→Z-up rotation.
  - [`src/ui/main_window.cpp`](../../src/ui/main_window.cpp) — invokes every interactive mesh operation from toolbar buttons and menu actions (mirror, flip normals, repair, subdivide, taper, twist, bend, smooth, offset, hollow, spherize, bulge/pinch, shear, displace wave/noise, radial array, planar cut, merge, bake transform).
  - [`tests/test_core.cpp`](../../tests/test_core.cpp) — unit-tests the geometric operators and memory-budgeted allocations.

### Line-by-Line Walkthrough

- **Lines 1–6**: `#pragma once` prevents duplicate header inclusion within a single translation unit (faster, non-standard-but-universal equivalent of `#ifndef` include guards). Includes `"core/mesh.hpp"` for `Mesh`/`Mat4`, plus `<string>` and `<vector>` for `OpResult::message` and `merge_meshes` inputs.
- **Lines 7–8**: Blank line and opens `namespace sandyr6 {` so all symbols avoid colliding with C/Qt/OpenGL globals.
- **Lines 9–13**: Defines `struct OpResult { bool ok = true; std::string message; };`. Operations that can fail (e.g., exceeding the 10 GB DDR3 RAM budget, empty meshes, or a planar cut deleting every triangle) return `OpResult` so the Qt UI can show either a status-bar confirmation or an error dialog without using C++ exceptions.
- **Lines 14–16**: Declares `apply_transform_to_mesh(Mesh& mesh, const Mat4& mat)`. Bakes a 4×4 affine matrix permanently into vertex positions via AVX 1.0, automatically flipping triangle winding if `det < 0`.
- **Lines 17–19**: Declares `center_and_drop_to_plate(Mesh& mesh)`. Shifts a mesh so its XY bounding-box center sits at `(0, 0)` and its minimum Z rests on the build plate (`Z = 0`).
- **Lines 20–22**: Declares `mirror_mesh(Mesh& mesh, int axis)`. Reflects geometry across X (`0`), Y (`1`), or Z (`2`) while preserving outward-facing normals.
- **Lines 23–25**: Declares `flip_normals(Mesh& mesh)`. Reverses every triangle's winding order and recomputes normals and signed volume.
- **Lines 26–28**: Declares `taper_mesh(Mesh& mesh, int axis, float factor)`. Applies an AVX-accelerated linear scale taper along the chosen axis.
- **Lines 29–31**: Declares `twist_mesh(Mesh& mesh, int axis, float total_angle_deg)`. Helically twists vertices around `axis` from min to max extent.
- **Lines 32–34**: Declares `bend_mesh(Mesh& mesh, int axis, float bend_angle_deg)`. Curves a mesh into a circular arc along `axis`.
- **Lines 35–37**: Declares `laplacian_smooth(Mesh& mesh, int iterations = 2, float lambda = 0.35f)`. Default arguments (`2` passes, `0.35f` blend weight) allow callers to invoke simple smoothing without specifying tuning parameters.
- **Lines 38–40**: Declares `subdivide_midpoint(Mesh& mesh)`. Returns `OpResult` because 1-to-4 subdivision quadruples triangle count and must check the 10 GB DDR3 memory budget before allocating.
- **Lines 41–43**: Declares `offset_mesh_normals(Mesh& mesh, float distance_mm)`. Moves each vertex along its smooth vertex normal by `distance_mm` using an AVX kernel (positive inflates, negative deflates).
- **Lines 44–46**: Declares `hollow_mesh(Mesh& mesh, float wall_thickness_mm = 2.0f)`. Creates a resin-printable hollow shell by combining the outer mesh with an inward-offset, winding-inverted inner shell; returns `OpResult` for RAM-budget enforcement.
- **Lines 47–49**: Declares `spherize_mesh(Mesh& mesh, float factor = 0.65f)`. Morphs vertices toward (positive) or away from (negative) a mean-radius sphere around the bounding-box center.
- **Lines 50–52**: Declares `bulge_pinch_mesh(Mesh& mesh, int axis, float strength = 0.35f)`. Modulates radial width along `axis` with a half-sine bell curve (`> 0` bulges, `< 0` pinches).
- **Lines 53–55**: Declares `shear_mesh(Mesh& mesh, int axis, float shear_a = 0.35f, float shear_b = 0.0f)`. Skews the two axes orthogonal to `axis` linearly with height above the mesh's minimum coordinate on `axis`.
- **Lines 56–59**: Declares `displace_wave_noise_mesh(Mesh& mesh, float amplitude_mm = 1.5f, float frequency = 0.35f, bool organic_noise = false, uint32_t seed = 42)`. Displaces vertices along smooth normals using either deterministic harmonic fluting or 2-octave 3D smooth value noise.
- **Lines 60–62**: Declares `radial_array_mesh(Mesh& mesh, int count = 6, float radius_mm = 15.0f, int axis = 2)`. Clones a mesh radially around an axis (`count` instances offset by `radius_mm`), returning `OpResult` due to memory-budget gating.
- **Lines 63–65**: Declares `planar_cut_mesh(Mesh& mesh, int axis, float plane_pos, bool keep_above = true, bool cap_cut = true)`. Slices a mesh with an axis-aligned plane, optionally sealing the cross-section with a triangle fan.
- **Lines 66–68**: Declares `repair_mesh(Mesh& mesh, float weld_epsilon = 1e-4f)`. Welds coincident vertices within `weld_epsilon`, strips degenerate/unused vertices, and flips winding if closed with negative signed volume.
- **Lines 69–73**: Declares `merge_meshes(const std::vector<const Mesh*>& meshes, const std::vector<Mat4>& transforms, Mesh& out_merged)`. Combines multiple meshes (each transformed by its matching `Mat4`) into one output `Mesh`. Passing `const Mesh*` pointers avoids copying large mesh buffers.
- **Lines 74–75**: Blank line and closes `namespace sandyr6`.

---

## File 2: `src/core/mesh_ops.cpp` (Lines 1–724)

### Relationships in SandyR6

- **Includes / Calls into**:
  - [`src/core/mesh_ops.hpp`](../../src/core/mesh_ops.hpp) — its own header declarations.
  - [`src/core/memory_budget.hpp`](../../src/core/memory_budget.hpp) — `MemoryBudget::instance().can_allocate()` and `format_bytes()` to guard allocations against the 10 GB DDR3 system RAM ceiling (default 6.5 GiB app ceiling).
  - [`src/core/avx_math.hpp`](../../src/core/avx_math.hpp) (via `mesh.hpp`) — calls 8-wide AVX kernels: `avx_transform_points`, `avx_transform_points_copy`, `avx_compute_aabb`, `avx_taper_vertices`, `avx_lerp_vertices`, `avx_offset_along_normals`, plus `Mat4` factories and `Vec3`/`AABB`.
  - [`src/core/mesh.cpp`](../../src/core/mesh.cpp) — calls `Mesh::recompute_normals_and_bounds()`, `compute_diagnostics()`, `memory_bytes()`, `estimated_vbo_bytes()`, `reserve()`, `add_vertex()`, `add_triangle()`, `clear()`.
- **Called by**:
  - `src/ui/main_window.cpp`, `src/core/obj_io.cpp`, and `tests/test_core.cpp`.

### Line-by-Line Walkthrough

#### Includes and Internal Spatial-Hashing Helpers (Lines 1–29)

- **Lines 1–7**: Includes `"core/mesh_ops.hpp"`, `"core/memory_budget.hpp"`, `<algorithm>` (`std::clamp`, `std::max`, `std::swap`, `std::fill`), `<cmath>` (`std::sin`, `std::cos`, `std::fabs`, `std::floor`, `std::llround`, `std::atan2`, `std::round`), and `<unordered_map>`.
- **Lines 8–10**: Enters `namespace sandyr6` and an **anonymous namespace** (`namespace {`). In C++ an anonymous namespace gives internal linkage—identical in effect to C's `static` keyword on functions and file-scope constants, preventing symbol collisions across `.cpp` files while also allowing internal `struct` types.
- **Line 11**: `constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;` — compile-time constant converting degrees to radians (`π / 180`).
- **Lines 12–16**: Defines `struct QuantKey { int64_t x, y, z; bool operator==(const QuantKey& o) const { ... } };`. Stores a 3D point snapped to an integer grid (`int64_t` prevents 32-bit overflow when multiplying coordinates by `1e4` or `1e6`). `std::unordered_map` requires `operator==` to resolve hash collisions.
- **Lines 17–27**: Defines functor `struct QuantKeyHash` implementing `std::size_t operator()(const QuantKey& k) const noexcept`:
  - **Lines 19–21**: Combines the three 64-bit coordinates with **Teschner et al. (2003) spatial hashing primes** (`73856093`, `19349663`, `83492791`) via XOR (`^`). Unsigned casts (`uint64_t`) ensure well-defined modular wraparound in C/C++ (signed integer overflow is Undefined Behavior!).
  - **Lines 22–24**: Applies a **MurmurHash3 64-bit avalanche finalizer** (`h ^= h >> 33; h *= 0xff51afd7ed558ccdULL; h ^= h >> 33;`). Without bit-mixing, grid-aligned coordinates (like `y = 0, z = 0`) cluster in adjacent hash buckets and degrade lookup from O(1) to O(N).
  - **Line 25**: Casts the mixed 64-bit hash to `std::size_t`.
- **Lines 28–29**: Closes the anonymous namespace.

#### `apply_transform_to_mesh`, `center_and_drop_to_plate`, `mirror_mesh`, `flip_normals` (Lines 30–61)

- **Lines 30–37 (`apply_transform_to_mesh`)**:
  - **Line 31**: Early-outs if `mesh.empty()` (`vx.empty() || i0.empty()`), avoiding zero-length kernel calls.
  - **Line 32**: Calls `avx_transform_points(mesh.vx.data(), mesh.vy.data(), mesh.vz.data(), mesh.vertex_count(), mat)`. This updates all vertices in-place, 8 floats per AVX iteration.
  - **Lines 33–35**: Checks `mat.determinant_3x3() < 0.0f`. A negative determinant means the linear part contains an odd number of reflections (e.g., mirroring X), which turns right-handed triangles into left-handed ones. `std::swap(mesh.i1, mesh.i2)` swaps the second and third vertex index arrays in O(1) time to restore outward normals.
  - **Line 36**: Calls `mesh.recompute_normals_and_bounds()` to refresh `local_bounds`, face normals, area-weighted vertex normals, surface area/volume metrics, and increment `mesh.revision` so OpenGL re-uploads the VBO.
- **Lines 39–45 (`center_and_drop_to_plate`)**:
  - **Line 40**: Early-outs on empty mesh.
  - **Line 41**: Computes the exact current axis-aligned bounding box via 8-wide AVX (`avx_compute_aabb`).
  - **Line 42**: Gets the midpoint `c = (min_pt + max_pt) * 0.5f`.
  - **Line 43**: Builds translation `Mat4::translation({-c.x, -c.y, -mesh.local_bounds.min_pt.z})`—centering X and Y on the origin while bringing the lowest Z vertex cleanly onto `Z = 0` (the 3D printer build plate).
  - **Line 44**: Delegates to `apply_transform_to_mesh(mesh, t)` so vertex mutation, bounds, and dirty revision stay unified.
- **Lines 47–54 (`mirror_mesh`)**:
  - **Line 48**: Early-outs if empty.
  - **Lines 49–52**: Initializes scale vector `s = (1, 1, 1)` and negates the selected axis (`0 → x`, `1 → y`, otherwise `z`).
  - **Line 53**: Calls `apply_transform_to_mesh(mesh, Mat4::scale(s))`. Because `det(diag(-1, 1, 1)) = -1 < 0`, `apply_transform_to_mesh` automatically flips triangle winding so normals stay outward.
- **Lines 56–60 (`flip_normals`)**:
  - **Line 57**: Early-outs if empty.
  - **Line 58**: `std::swap(mesh.i1, mesh.i2)` reverses every triangle `(a, b, c) → (a, c, b)`.
  - **Line 59**: Recomputes normals, signed volume (which negates), and marks the mesh dirty.
- **Line 61**: Blank separator line.

#### `taper_mesh` (Lines 62–71)

- **Lines 62–70**:
  - **Line 63**: Early-outs if empty.
  - **Line 64**: Computes AABB via `avx_compute_aabb` to find the mesh's extent along `axis`.
  - **Lines 65–66**: Extracts `mn` (minimum coordinate) and `mx` (maximum coordinate) along X (`0`), Y (`1`), or Z (`2`).
  - **Lines 67–68**: Invokes `avx_taper_vertices(...)`, which scales the two axes perpendicular to `axis` by `max(0.05, 1 + factor * ((coord - mn) / (mx - mn)))` using 8-wide AVX arithmetic.
  - **Line 69**: Recomputes normals and bounds (since tapering alters face tilt and volume).
- **Line 71**: Blank separator line.

#### `twist_mesh` (Lines 72–104)

- **Lines 72–79**: Guard & bounds setup.
  - **Line 73**: Early-outs if empty or if `|total_angle_deg| < 1e-4f` (no perceptible twist).
  - **Lines 74–78**: Computes AABB `b`, its center `c`, axis bounds `mn`, `mx`, and `span = mx - mn`.
  - **Line 79**: Guards against division by zero (`span < 1e-6f`, e.g., a flat plane orthogonal to `axis`).
- **Lines 80–82**: Converts `total_angle_deg` to radians (`total_rad`) and caches `nv = mesh.vertex_count()`.
- **Lines 83–101**: Per-vertex helical rotation loop:
  - **Lines 84–86**: Translates vertex relative to bounding-box center `c`: `(px, py, pz)` so the twist rotates around the mesh's central axis rather than the world origin.
  - **Line 87**: Reads the coordinate along the twist axis (`coord`).
  - **Line 88**: Computes normalized parameter `t = (coord - mn) / span - 0.5f`, ranging from `-0.5` at the bottom to `+0.5` at the top so the midpoint stays unrotated.
  - **Lines 89–90**: Angle `ang = t * total_rad`, then `cs = cos(ang)`, `sn = sin(ang)`.
  - **Lines 91–100**: Applies the standard right-handed 2D rotation matrix around the chosen axis:
    - Around Z (`axis == 2`): `x' = x*cos - y*sin`, `y' = x*sin + y*cos` (lines 91–93).
    - Around Y (`axis == 1`): `x' = x*cos + z*sin`, `z' = -x*sin + z*cos` (lines 94–96; note sign flip matching right-hand rule `Z × X = Y`).
    - Around X (`axis == 0`): `y' = y*cos - z*sin`, `z' = y*sin + z*cos` (lines 97–100).
- **Lines 102–104**: Recomputes normals/bounds and closes `twist_mesh`.

#### `bend_mesh` (Lines 105–147)

- **Lines 105–116**: Guard & curvature radius calculation:
  - **Line 106**: Early-outs if empty or `|bend_angle_deg| < 1e-3f` (small angles make `radius = span / total_rad` huge and numerically ill-conditioned).
  - **Lines 107–112**: Computes AABB `b`, center `c`, axis min/max `mn`/`mx`, and `span`. Returns if `span < 1e-5f`.
  - **Lines 114–115**: Converts angle to `total_rad` and computes the **signed radius of curvature** `radius = span / total_rad` from arc length `s = R · θ`. Positive angles bend in one direction, negative angles bend in the opposite direction because `radius` carries the sign.
- **Lines 117–144**: Per-vertex cylindrical bending loop. Imagine wrapping a straight bar of length `span` around a circle centered at distance `radius` along the bend direction:
  - **Lines 119–126 (`axis == 2`, bend Z toward +X)**:
    - `dz = vz - c.z` is arc length along the neutral axis; `dx = vx - c.x` is radial offset toward the center of curvature.
    - `theta = dz / radius` is the central angle swept along the arc.
    - `r = radius - dx` is the point's actual radius from the center of curvature `(c.x + radius, c.z)`.
    - Polar conversion: `vx = (c.x + radius) - r * cos(theta)` and `vz = c.z + r * sin(theta)`. At `dz = 0` (`theta = 0`), `vx = c.x + radius - (radius - dx) = c.x + dx` and `vz = c.z`—preserving the center slice exactly!
  - **Lines 127–134 (`axis == 0`, bend X toward +Z)**: Same geometry with X as the arc axis and Z as the bend-target axis.
  - **Lines 135–143 (`axis == 1`, bend Y toward +Z)**: Same geometry with Y as the arc axis and Z as the bend-target axis.
- **Lines 145–147**: Recomputes normals/bounds and closes `bend_mesh`.

#### `laplacian_smooth` (Lines 148–195)

- **Lines 148–152**: Early-outs if empty or `iterations <= 0`. Clamps smoothing factor `lambda` to `[0.01f, 0.95f]` to prevent instability or zero-effect passes. Caches vertex count `nv` and triangle count `nt`.
- **Lines 154–155**: Allocates 32-byte-aligned accumulator arrays `acc_x`, `acc_y`, `acc_z` (required because they will be passed directly to `avx_lerp_vertices`) and a vertex valence/degree counter `std::vector<uint32_t> deg(nv)`.
- **Lines 157–191**: Iteration loop (`for (int it = 0; it < iterations; ++it)`):
  - **Lines 158–161**: Resets all accumulators to `0.0f` and degrees to `0u`.
  - **Lines 163–166**: Defines lambda `add_edge(u, v)` that adds vertex `v`'s position into `u`'s sum (and increments `deg[u]`) and symmetrically adds `u`'s position into `v`'s sum (and increments `deg[v]`).
  - **Lines 168–173**: Iterates every triangle `(a, b, c)` and calls `add_edge` on all three edges `(a, b)`, `(b, c)`, `(c, a)`. Note: in a closed manifold mesh, every interior edge is shared by two triangles and therefore counted twice in both `acc` and `deg`; the factor of 2 cancels out when dividing by `deg[i]` (an efficient uniform umbrella operator that avoids building an explicit adjacency list!).
  - **Lines 175–186**: Computes each vertex's neighbor centroid `acc[i] /= deg[i]`. For isolated/unreferenced vertices (`deg[i] == 0`), sets target equal to current position so they remain untouched.
  - **Lines 188–190**: Calls `avx_lerp_vertices(vx, vy, vz, acc_x, acc_y, acc_z, nv, lambda)`, executing `p = p * (1 - lambda) + avg * lambda` 8 vertices at a time via AVX 1.0.
- **Lines 192–195**: Recomputes normals/bounds and closes `laplacian_smooth`.

#### `subdivide_midpoint` (Lines 196–250)

Implements **1-to-4 midpoint (uniform) triangle subdivision**: every triangle `(a, b, c)` is split into 4 sub-triangles using edge midpoints `ab`, `bc`, `ca`.

- **Lines 196–197**: Early-outs with `{false, "Empty mesh."}` if empty.
- **Lines 199–204**: **Memory-budget check**: estimates `projected_bytes = mesh.memory_bytes() * 4ULL + mesh.estimated_vbo_bytes() * 4ULL` (4× CPU mesh + 4× GPU VBO). If `MemoryBudget::instance().can_allocate(projected_bytes)` returns `false`, aborts cleanly with a human-readable size message before any allocation occurs.
- **Lines 206–208**: Caches `nt = mesh.triangle_count()` and allocates `midpoint_cache` (`std::unordered_map<uint64_t, uint32_t>`), reserving `nt * 2` buckets (a closed mesh has `3*nt/2` unique edges, so `nt * 2` avoids rehashing).
- **Lines 210–222 (`get_midpoint` lambda)**:
  - **Line 211**: Canonicalizes undirected edge `(u, v)` by ensuring `u <= v` (`if (u > v) std::swap(u, v)`), so edge `(a, b)` in one triangle and `(b, a)` in its neighbor share the exact same midpoint vertex instead of cracking the mesh open!
  - **Line 212**: Bit-packs the two 32-bit vertex indices into one 64-bit integer key: `(uint64_t(u) << 32) | uint64_t(v)`.
  - **Lines 213–214**: Returns cached midpoint index if already created.
  - **Lines 215–221**: Otherwise appends the arithmetic midpoint `0.5f * (p_u + p_v)` via `mesh.add_vertex(...)`, inserts `(key, m)` into `midpoint_cache`, and returns `m`.
- **Lines 224–231**: Allocates new 32-byte-aligned index buffers `n0`, `n1`, `n2`, reserving exact final size `nt * 4`, and defines helper lambda `push_tri`.
- **Lines 233–242**: Splits each original triangle `(a, b, c)` into 4 identically wound sub-triangles:
  1. Corner A: `(a, ab, ca)`
  2. Corner B: `(ab, b, bc)`
  3. Corner C: `(ca, bc, c)`
  4. Center: `(ab, bc, ca)`
  All 4 preserve the counter-clockwise winding order of `(a, b, c)`.
- **Lines 244–249**: Moves `n0`, `n1`, `n2` into `mesh.i0`, `mesh.i1`, `mesh.i2` (O(1) pointer move, zero copy), calls `mesh.recompute_normals_and_bounds()`, and returns `{true, "Subdivided to ... triangles."}`.
- **Line 250**: Blank separator line.

#### `offset_mesh_normals` (Lines 251–261)

- **Lines 251–260**:
  - **Line 252**: Early-outs if empty or `|distance_mm| < 1e-5f`.
  - **Lines 253–255**: Ensures smooth vertex normals (`vnx`, `vny`, `vnz`) exist and match `vertex_count()`; recomputes them if stale.
  - **Lines 256–258**: Calls `avx_offset_along_normals(...)`, computing `p += n * distance_mm` 8 floats wide via AVX 1.0.
  - **Line 259**: Recomputes normals and bounds for the inflated/deflated shape.
- **Line 261**: Blank separator line.

#### `hollow_mesh` (Lines 262–299)

Creates a hollow shell for SLA/DLP resin printing (e.g., Elegoo Mars/Saturn) by pairing the original outer surface with an inward-offset inner cavity whose triangle windings are inverted.

- **Lines 262–264**: Rejects empty meshes; clamps `wall_thickness_mm` to `[0.3f, 50.0f]` mm (below `0.3` mm is unprintable on consumer resin printers; above `50` mm prevents runaway inversion).
- **Lines 266–270**: Checks the 10 GB DDR3 RAM budget for `2×` mesh bytes + `2×` VBO bytes, since hollowing doubles both vertex and triangle counts.
- **Lines 272–274**: Ensures smooth vertex normals are populated before offsetting.
- **Lines 276–281**:
  - **Line 277**: Deep-copies `Mesh inner = mesh;`.
  - **Lines 278–280**: Offsets `inner` inward by `-wall_thickness_mm` along its smooth normals using `avx_offset_along_normals`.
  - **Line 281**: `std::swap(inner.i1, inner.i2);` inverts the inner cavity's face normals so they point *into* the hollow void (slicers interpret inverted nested shells as negative-volume cavities).
- **Lines 283–293**: Appends `inner`'s vertices and re-indexed triangles (`base_v + inner.i*`) directly onto `mesh`, pre-reserving the combined capacity on line 286 to avoid reallocations.
- **Lines 295–298**: Recomputes normals/bounds (note: signed volume automatically becomes `V_outer - V_inner` because the inner shell has inverted winding!) and returns a status `OpResult`.
- **Line 299**: Blank separator line.

#### `spherize_mesh` (Lines 300–334)

- **Lines 300–306**: Early-outs if empty or `|factor| < 1e-5f`. Clamps `factor` to `[-0.85f, 1.0f]` (negative values *de-spherize* / exaggerate corners; positive values morph toward a sphere). Computes AABB `b`, center `c`, and vertex count `nv`.
- **Lines 308–315**: Computes the **mean radial distance** `target_r` from `c` in `double` precision (`sum_r`) to avoid float summation drift on dense meshes. Guards against degenerate zero-size meshes (`target_r < 1e-5f`).
- **Lines 317–327**: Allocates 32-byte-aligned target arrays `tx, ty, tz`. For each vertex `i`, computes radial vector `d = p - c` and projects it onto the sphere of radius `target_r`: `sp = c + d * (target_r / len)`. Vertices sitting exactly at `c` (`len <= 1e-6f`) stay put to avoid `0 / 0`.
- **Lines 329–333**: Blends original positions toward `(tx, ty, tz)` using 8-wide AVX (`avx_lerp_vertices(..., factor)`), recomputes normals/bounds, and closes `spherize_mesh`.
- **Line 334**: Blank separator line.

#### `bulge_pinch_mesh` (Lines 335–366)

- **Lines 335–345**: Early-outs if empty or `|strength| < 1e-5f`. Clamps `strength` to `[-0.85f, 2.5f]`. Computes AABB `b`, center `c`, axis extent `[mn, mx]`, and `span`; returns if `span < 1e-6f`.
- **Lines 346–363**:
  - **Line 346**: Defines `kPi`.
  - **Lines 348–352**: For each vertex, normalizes its axial position `t = clamp((coord - mn) / span, 0, 1)`, evaluates the half-sine bell curve `bell = sin(t * π)` (`0` at both ends, `1` at the midpoint), and computes radial scale `scale = max(0.08f, 1.0f + strength * bell)`. Clamping at `0.08f` prevents extreme negative pinch from collapsing a waist through zero and self-inverting geometry.
  - **Lines 353–362**: Scales the two coordinates perpendicular to `axis` about center `c` (`c + (p - c) * scale`).
- **Lines 364–366**: Recomputes normals/bounds and closes `bulge_pinch_mesh`.

#### `shear_mesh` (Lines 367–393)

- **Lines 367–371**: Early-outs if empty or both shear coefficients are effectively zero. Computes AABB `b` and picks `base` as the minimum coordinate along `axis`, anchoring the base plane so shearing tilts the top while keeping the bottom fixed.
- **Lines 373–390**: Constructs an exact affine shear matrix `Mat4 m = Mat4::identity()` using column-major indices `m[col * 4 + row]`:
  - **Lines 375–379 (`axis == 2`, shear along Z)**: Sets column 2 (`m[8] = shear_a`, `m[9] = shear_b`) and column 3 translation (`m[12] = -shear_a * base`, `m[13] = -shear_b * base`). Multiplying gives `x' = x + shear_a * (z - base)` and `y' = y + shear_b * (z - base)`.
  - **Lines 380–384 (`axis == 1`, shear along Y)**: Sets column 1 (`m[4] = shear_a`, `m[6] = shear_b`) and translation (`m[12]`, `m[14]`) so `x' = x + shear_a * (y - base)` and `z' = z + shear_b * (y - base)`.
  - **Lines 385–390 (`axis == 0`, shear along X)**: Sets column 0 (`m[1] = shear_a`, `m[2] = shear_b`) and translation (`m[13]`, `m[14]`) so `y' = y + shear_a * (x - base)` and `z' = z + shear_b * (x - base)`.
- **Lines 391–393**: Applies `m` via `apply_transform_to_mesh(mesh, m)` (which executes the 8-wide AVX matrix transform and updates normals/bounds). Note that a pure shear matrix has determinant `1.0`, so triangle winding is preserved.

#### Deterministic 3D Value Noise & `displace_wave_noise_mesh` (Lines 394–464)

- **Lines 394–403 (`hash3_unit` in anonymous namespace)**:
  - **Lines 395–401**: Maps integer lattice point `(x, y, z)` and `seed` to a deterministic pseudo-random `uint32_t` via prime multiplications, XOR folding, and a 32-bit avalanche mix (`(h ^ (h >> 13)) * 1274126177u; h ^= h >> 16`).
  - **Line 402**: Extracts the low 16 bits (`h & 0xFFFFu`, range `0..65535`), divides by `32767.5f`, and subtracts `1.0f` to produce a deterministic float in `[-1.0f, +1.0f]`.
- **Lines 405–431 (`smooth_value_noise_3d`)**:
  - **Lines 406–411**: Splits `(x, y, z)` into integer lattice cell `(ix, iy, iz)` using `std::floor` and fractional offset `(fx, fy, fz) ∈ [0, 1)`. Using `floor` (rather than C `(int)` truncation toward zero) avoids a seam discontinuity at coordinate `0`.
  - **Lines 412–414**: Applies the **Hermite smoothstep** curve `u(f) = 3f² - 2f³ = f * f * (3 - 2*f)` so first derivatives vanish at cell boundaries (`u'(0) = u'(1) = 0`), eliminating visible grid creases.
  - **Lines 416–424**: Evaluates `hash3_unit` at all 8 corners `c000..c111` of the unit cube enclosing `(x, y, z)`.
  - **Lines 426–430**: Performs **trilinear interpolation** (4 X-lerps → 2 Y-lerps → 1 Z-lerp) using smoothstep weights `(ux, uy, uz)`.
- **Line 432**: Closes the anonymous namespace.
- **Lines 434–463 (`displace_wave_noise_mesh`)**:
  - **Lines 437–440**: Early-outs if empty or `|amplitude_mm| < 1e-5f`. Ensures smooth vertex normals are up to date.
  - **Lines 442–443**: Caches `nv` and clamps `freq >= 0.01f`.
  - **Lines 444–461**: Loops over vertices:
    - **Lines 447–451 (`organic_noise == true`)**: Computes 2-octave **fractional Brownian motion (fBm)** value noise: base octave `n1` at `freq` (weight `0.72`) plus detail octave `n2` at `2 * freq` with decorrelated seed `seed + 17u` (weight `0.28`), scaled by `amplitude_mm`.
    - **Lines 452–457 (`organic_noise == false`)**: Computes deterministic **harmonic fluting/ripple**: azimuthal angle `ang = atan2(py, px)`, integer lobe count `lobes = max(3, round(freq * 24))` (integer lobes guarantee seamless wraparound at `±π`!), combined with a vertical cosine wave `0.35 * cos(pz * freq * 2)`.
    - **Lines 458–460**: Displaces vertex `(vx, vy, vz)` along its smooth unit normal `(vnx, vny, vnz)` by `disp`.
  - **Line 462**: Recomputes normals and bounds.
- **Line 464**: Blank separator line.

#### `radial_array_mesh` (Lines 465–497)

- **Lines 465–467**: Rejects empty mesh and clamps `count` to `[2, 64]`.
- **Lines 469–473**: Enforces the 10 GB DDR3 memory budget for `count` copies of both mesh memory and estimated VBO bytes.
- **Lines 475–488**: Builds parallel vectors `ptrs` (all pointing to `&mesh`) and `mats` (`count` transforms). For each `k ∈ [0, count)`:
  - Computes angle `ang = 2π * k / count`.
  - Composes `Rotation(ang) * Translation(radius_mm)` (right-to-left: first offset the copy radially from the origin by `radius_mm`, then rotate around the chosen axis). For `axis == 2` (Z) or `axis == 1` (Y), translates along `+X`; for `axis == 0` (X), translates along `+Y`.
- **Lines 490–496**: Delegates the actual AVX vertex transformation, merging, and normal recomputation to `merge_meshes(ptrs, mats, combined)`. Moves `combined` into `mesh` on success and returns a summary `OpResult`.
- **Line 497**: Blank separator line.

#### `planar_cut_mesh` (Lines 498–613)

Slices a mesh with an axis-aligned plane (`x = plane_pos`, `y = plane_pos`, or `z = plane_pos`), discarding one side, clipping straddling triangles, and optionally capping the open cross-section.

- **Lines 498–499**: Rejects empty mesh.
- **Lines 501–504**: Defines `signed_dist(p)`: positive on the kept side, negative on the discarded side (`c - plane_pos` if `keep_above`, else `plane_pos - c`).
- **Lines 506–521**: Creates output mesh `out` (pre-reserving input sizes) and a spatial weld map `vmap` (`QuantKey` at `1e-4` mm resolution via `llround(p * 1e4)`). Lambda `add_w(p)` ensures vertices created on the cut plane by adjacent triangles are shared cleanly.
- **Lines 523–529**:
  - `cut_segments` records directed edges `(u, v)` lying on the cut plane so the capping step can close the hole.
  - `kEps = 1e-5f` treats points within `0.00001` mm of the plane as inside to prevent tiny sliver triangles.
  - Lambda `interp(a, b, da, db)` solves the linear root `da + t * (db - da) = 0 ⇒ t = da / (da - db)`, clamped to `[0, 1]`, returning the exact plane-edge intersection point.
- **Lines 531–573**: Clips every triangle `(v[0], v[1], v[2])` (Sutherland-Hodgman half-space clipping specialized for triangles):
  - **Lines 532–544**: Evaluates signed distances `d[0..2]` and partitions vertex indices `0, 1, 2` into `inside[0..nin-1]` (`d >= -kEps`) and `outside[0..nout-1]`.
  - **Line 546 (`nin == 0`)**: Completely outside—discard.
  - **Lines 547–549 (`nin == 3`)**: Completely inside—weld and copy triangle if non-degenerate.
  - **Lines 550–561 (`nin == 1`, 1 vertex inside, 2 outside)**:
    - Preserves cyclic winding order: `i0 = inside[0]`, `i1 = (i0 + 1) % 3`, `i2 = (i0 + 2) % 3`.
    - Computes intersections `p01` on edge `(i0, i1)` and `p02` on edge `(i0, i2)`.
    - Emits 1 clipped triangle `(v[i0], p01, p02)` and records cut-boundary segment `(b, c)` (`p01 → p02`).
  - **Lines 562–572 (`nin == 2`, 2 vertices inside, 1 outside)**:
    - Locates lone outside vertex `o = outside[0]`, then cyclic inside vertices `i1 = (o + 1) % 3`, `i2 = (o + 2) % 3`.
    - Computes intersections `p1` on `(o, i1)` and `p2` on `(i2, o)`.
    - Splits the resulting kept quad `(p1, v[i1], v[i2], p2)` into two identically wound triangles: `(p1, v[i1], v[i2])` and `(p1, v[i2], p2)`.
    - Records cut-boundary segment `(dd, a)` (`p2 → p1`).
- **Lines 575–577**: If zero triangles survived, returns `{false, "Cut plane removed the entire mesh."}` without mutating `mesh`.
- **Lines 579–607 (Optional cut-plane capping)**:
  - **Line 580**: Runs if `cap_cut && cut_segments.size() >= 3`.
  - **Lines 581–588**: Averages the start points of all cut segments to compute the cross-section `centroid`, then snaps its cut-axis coordinate exactly to `plane_pos` to avoid floating-point drift off the plane.
  - **Line 590**: Welds `centroid` into `out` as `center_idx`.
  - **Lines 591–594**: Computes the outward cap normal `cap_n`, pointing *opposite* to the kept half-space (e.g., if keeping `Z >= plane_pos`, the newly exposed bottom face must point toward `-Z`).
  - **Lines 596–606**: Forms a triangle fan from `center_idx` to every boundary segment `(u, v)`. Checks `tri_n = (pv - centroid) × (pu - centroid)` against `cap_n` via dot product (`tri_n.dot(cap_n) >= 0.0f`) so every cap triangle is guaranteed to face outward regardless of segment orientation!
- **Lines 609–612**: Recomputes normals/bounds on `out`, moves `out` into `mesh`, and returns `{true, "Planar cut complete ..."}`.
- **Line 613**: Blank separator line.

#### `repair_mesh` (Lines 614–673)

- **Lines 614–615**: Rejects empty mesh.
- **Lines 617–622**: Computes `inv_eps = 1.0f / std::max(1e-6f, weld_epsilon)` (clamped to prevent overflow/division by zero). Reserves `vmap` and fresh output mesh `clean`.
- **Lines 624–635 (`weld` lambda)**: Quantizes `(x, y, z)` in `double` precision (`std::llround(double(x) * inv_eps)`) into a `QuantKey`. Returns existing welded index if found, otherwise inserts into `clean` and `vmap`. Notice that any unused/orphan vertices from the input mesh are never passed to `weld`, so they are automatically stripped!
- **Lines 637–653**: Rebuilds triangle list while filtering degeneracies:
  - **Lines 639–642**: Welds all 3 vertices of triangle `t`.
  - **Lines 643–646**: Drops triangles where welding collapsed two vertices onto the same index (`a == b || b == c || c == a`).
  - **Lines 647–651**: Drops collinear/zero-area triangles where `|(v1 - v0) × (v2 - v0)|² < 1e-16f` (remember `|(v1 - v0) × (v2 - v0)| = 2 × Area`, so this removes triangles with area `< 5e-9 mm²`).
  - **Line 652**: Keeps valid triangle `(a, b, c)`.
- **Lines 655–662**: Recomputes normals/bounds and runs `clean.compute_diagnostics()`. If the mesh is closed (`open_boundary_edges == 0`) AND has negative signed volume (`diag.inverted_winding`), swaps `clean.i1` and `clean.i2` to flip the entire solid outward and recomputes normals/bounds.
- **Lines 664–672**: Saves `verts_before`, moves `clean` into `mesh`, formats a diagnostic summary message (vertex reduction, removed degenerate count, and whether winding was fixed), and returns `{true, msg}`.
- **Line 673**: Blank separator line.

#### `merge_meshes` (Lines 674–724)

- **Lines 674–680**: Validates that `meshes` and `transforms` have equal non-zero lengths; otherwise returns `{false, "No meshes to merge."}`.
- **Lines 682–687**: Sums `total_v` and `total_t` across all non-null input meshes.
- **Lines 689–692**: Checks the 10 GB DDR3 memory budget using `total_v * 24 + total_t * 96` bytes (`6 floats × 4 = 24` bytes/vertex for pos + normal; `3 uint32 + 3 float = 24` bytes CPU + `72` bytes VBO = `96` bytes/tri).
- **Lines 694–695**: Clears `out_merged` and pre-reserves exact capacity `(total_v, total_t)`.
- **Lines 697–718**: Loops over each input mesh `m`:
  - **Lines 698–699**: Skips null or empty meshes.
  - **Lines 701–702**: Records `nv` and `base_v = out_merged.vertex_count()` (the vertex index offset for this mesh inside the merged buffer).
  - **Lines 704–709**: Allocates temporary 32-byte-aligned arrays `tx, ty, tz`, transforms `m`'s vertices out-of-place via `avx_transform_points_copy(..., transforms[idx])` (leaving source mesh `m` completely unmodified!), and appends them to `out_merged`.
  - **Lines 711–717**: Checks `flip = (transforms[idx].determinant_3x3() < 0.0f)`. Copies every triangle shifted by `base_v`, swapping `i1` and `i2` if `flip` is true so mirrored instances keep outward normals.
- **Lines 720–722**: Recomputes normals/bounds on `out_merged` and returns `{true, "Merged into ... triangles."}`.
- **Lines 723–724**: Blank line and closes `namespace sandyr6`.

---

## File 3: `src/core/csg.hpp` (Lines 1–20)

### Relationships in SandyR6

- **Includes / Calls into**:
  - [`src/core/mesh.hpp`](../../src/core/mesh.hpp) — `Mesh`, `Mat4`.
  - [`src/core/mesh_ops.hpp`](../../src/core/mesh_ops.hpp) — `OpResult`.
- **Included / Called by**:
  - [`src/core/csg.cpp`](../../src/core/csg.cpp) — implements `csg_boolean`.
  - [`src/ui/main_window.hpp`](../../src/ui/main_window.hpp) & [`src/ui/main_window.cpp`](../../src/ui/main_window.cpp) — binds CSG Union, Subtract, and Intersect actions in the UI to `csg_boolean()`.
  - [`tests/test_core.cpp`](../../tests/test_core.cpp) — tests boolean subtraction (cube minus cylinder hole) and verifies watertight/volume results.

### Line-by-Line Walkthrough

- **Lines 1–5**: `#pragma once` header guard; includes `"core/mesh.hpp"` and `"core/mesh_ops.hpp"`.
- **Lines 6–7**: Opens `namespace sandyr6`.
- **Lines 8–12**: Defines scoped enum `enum class CsgOp { Union, Subtract, Intersect };`. Using `enum class` (C++11) prevents implicit conversion to `int` and avoids polluting `namespace sandyr6` with names like `Union`.
- **Lines 13–18**: Declares `OpResult csg_boolean(const Mesh& a, const Mat4& mat_a, const Mesh& b, const Mat4& mat_b, CsgOp op, Mesh& out_mesh);`. Takes two read-only meshes plus their world transform matrices, performs the solid Boolean operation in world space, and writes the result into `out_mesh` (with identity transform).
- **Lines 19–20**: Blank line and closes `namespace sandyr6`.

---

## File 4: `src/core/csg.cpp` (Lines 1–337)

### Conceptual Overview: How BSP CSG Works

SandyR6 implements classic **Thibault–Naylor / csg.js BSP-tree Constructive Solid Geometry** in **64-bit IEEE-754 `double` precision** (`Vec3d`). Why `double`? When polygons are repeatedly clipped against planes, 32-bit `float` precision (`~7` decimal digits) causes T-junction cracks and plane-classification flips; `double` (`~15–17` decimal digits) keeps splitting stable across dozens of tree levels before converting back to `float` for the final `Mesh`.

Each `BspNode` stores a partitioning plane `P` (`normal · x = w`), all polygons coplanar with `P`, a `front` subtree (half-space `normal · x > w`, outside the solid), and a `back` subtree (half-space `normal · x < w`, inside the solid). Once a closed solid is encoded as a BSP tree:
- `clip_to(other)` deletes every piece of a polygon that lands inside `other` (i.e., reaches a null `back` leaf of `other`).
- `invert()` flips every polygon, every plane normal, and swaps `front` ↔ `back`, turning solid space into empty space (`A` → `~A`).
- Combining `clip_to` and `invert` realizes all three set-theoretic Boolean operations (`A ∪ B`, `A \ B`, `A ∩ B`) using De Morgan's laws!

### Relationships in SandyR6

- **Includes / Calls into**:
  - [`src/core/csg.hpp`](../../src/core/csg.hpp) — `CsgOp`, `csg_boolean`.
  - [`src/core/memory_budget.hpp`](../../src/core/memory_budget.hpp) — included for budget awareness alongside the hard polygon/triangle safety caps.
  - [`src/core/avx_math.hpp`](../../src/core/avx_math.hpp) (via `mesh.hpp`) — calls `avx_transform_points_copy()` and `Mat4::determinant_3x3()`.
  - [`src/core/mesh.cpp`](../../src/core/mesh.cpp) — calls `Mesh::reserve()`, `add_vertex()`, `add_triangle()`, `recompute_normals_and_bounds()`.
- **Called by**:
  - `src/ui/main_window.cpp` (`MainWindow::on_csg_boolean`) and `tests/test_core.cpp`.

### Line-by-Line Walkthrough

#### Headers, Constants, and Double-Precision Geometry Primitives (Lines 1–69)

- **Lines 1–9**: Includes `"core/csg.hpp"`, `"core/memory_budget.hpp"`, `<algorithm>`, `<cmath>`, `<memory>` (`std::unique_ptr`, `std::make_unique`), `<unordered_map>`, and `<vector>`.
- **Lines 10–13**: Enters `namespace sandyr6` and internal anonymous namespace `namespace {`.
- **Lines 14–16**: Defines core CSG safety and tolerance constants:
  - `kEps = 1e-5`: half-thickness of the coplanar slab around each splitting plane.
  - `kMaxBspDepth = 128`: caps recursion depth to prevent stack overflow on pathological meshes (e.g., high-poly spheres producing unbalanced trees).
  - `kMaxPolysBudget = 250000`: caps cumulative split polygons to protect Sandy Bridge responsiveness and DDR3 RAM.
- **Lines 18–33 (`struct Vec3d`)**: Minimal 64-bit 3D vector with `+`, `-`, unary `-`, scalar `*`, `dot`, `cross`, `length`, and `normalized()` (returns `(0, 0, 1)` fallback if `length <= 1e-12`).
- **Lines 35–52 (`struct Plane`)**: Represents an infinite plane `{ p ∈ ℝ³ : normal · p = w }` where `normal` is unit length:
  - **Lines 39–46 (`from_points`)**: Computes unnormalized normal `n = (b - a) × (c - a)`. Rejects degenerate triangles with `len < 1e-10`. Otherwise normalizes `out.normal = n / len` and sets signed distance from origin `out.w = out.normal.dot(a)`.
  - **Lines 48–51 (`flip`)**: Reverses plane orientation (`normal = -normal; w = -w;`), swapping front and back half-spaces.
- **Lines 54–62 (`struct Poly`)**: A convex polygon represented by ordered boundary vertices `std::vector<Vec3d> verts` and its supporting `Plane plane`. Note: even though inputs are triangles, splitting a triangle by a plane can yield a 4-vertex quad (and further splits yield arbitrary convex n-gons). `flip()` reverses vertex winding (`std::reverse`) and flips `plane`.
- **Lines 64–69 (`enum PolyClass : int`)**: Bitmask classification flags:
  - `COPLANAR = 0` (`0b00`)
  - `FRONT    = 1` (`0b01`)
  - `BACK     = 2` (`0b10`)
  - `SPANNING = 3` (`0b11 = FRONT | BACK`)
  This bitmask encoding is an old C graphics trick: OR-ing all vertex classifications (`poly_type |= type`) automatically yields `SPANNING` (`3`) if and only if at least one vertex is `FRONT` and at least one is `BACK`!

#### `split_polygon` (Lines 71–123)

- **Lines 71–76**: Takes a splitting `plane`, a convex `poly`, and four output buckets: `coplanar_front`, `coplanar_back`, `front`, `back`.
- **Lines 77–84**: Classifies every vertex `poly.verts[i]`:
  - Signed distance `t = plane.normal.dot(v) - plane.w`.
  - If `t < -kEps` → `BACK (2)`; else if `t > kEps` → `FRONT (1)`; else `COPLANAR (0)`.
  - Accumulates `poly_type |= type` and stores per-vertex class in `types[i]`.
- **Lines 86–96**: Fast paths for non-spanning polygons:
  - **`COPLANAR` (lines 87–90)**: Checks whether polygon normal agrees with plane normal (`plane.normal.dot(poly.plane.normal) > 0.0`), routing it to `coplanar_front` or `coplanar_back`.
  - **`FRONT` (lines 91–93)**: Routes whole polygon to `front`.
  - **`BACK` (lines 94–96)**: Routes whole polygon to `back`.
- **Lines 97–119 (`SPANNING` case — Sutherland-Hodgman polygon split)**:
  - **Lines 98–99**: Allocates output vertex lists `f` (front half) and `b` (back half).
  - **Lines 100–115**: Walks every directed edge `(vi, vj)` where `j = (i + 1) % n`:
    - **Line 105**: If `vi` is NOT `BACK` (i.e., `FRONT` or `COPLANAR`), appends `vi` to `f`.
    - **Line 106**: If `vi` is NOT `FRONT` (i.e., `BACK` or `COPLANAR`), appends `vi` to `b`.
    - **Lines 107–114**: `(ti | tj) == SPANNING` is true if and only if one endpoint is strictly `FRONT (1)` and the other is strictly `BACK (2)`! Solves the ray-plane intersection parameter `t = (plane.w - plane.normal.dot(vi)) / plane.normal.dot(vj - vi)` (guarded against `|denom| <= 1e-12` with `0.5`, clamped to `[0, 1]`), computes `v = vi + (vj - vi) * t`, and appends `v` to **both** `f` and `b`.
  - **Lines 116–117**: Emits valid front/back fragments (at least 3 vertices) preserving `poly.plane` and moving the vectors with `std::move`.
- **Lines 120–123**: Default switch branch and closes `split_polygon`.

#### `struct BspNode` (Lines 125–195)

- **Lines 125–130**: Tree node fields: `has_plane` flag, partitioning `Plane plane`, owning child pointers `std::unique_ptr<BspNode> front` and `back`, and `std::vector<Poly> polygons` storing polygons coplanar with `plane`.
- **Lines 132–138 (`invert`)**: Recursively flips every polygon, flips `plane` (if present), inverts both children, and swaps `front` and `back` pointers (`std::swap(front, back)` swaps two `unique_ptr`s cleanly).
- **Lines 140–156 (`clip_polygons`)**: Removes every part of `polys` that lies inside this BSP solid:
  - **Lines 141–142**: Base cases—returns `polys` unchanged if this node has no plane, `polys` is empty, or depth/budget limits were reached.
  - **Lines 144–148**: Splits each polygon against `this->plane`, routing `coplanar_front` + `front` into `f` and `coplanar_back` + `back` into `b`. Increments `budget` by `f.size() + b.size()`.
  - **Line 150**: If a `front` subtree exists, recursively clips `f` against it. (If `front == nullptr`, `f` is in empty exterior space and survives!)
  - **Lines 151–152**: If a `back` subtree exists, recursively clips `b` against it. **Otherwise (`else b.clear()`), `b` lies strictly inside the solid and is discarded!**
  - **Lines 154–155**: Concatenates surviving `b` fragments onto `f` using `std::make_move_iterator` (moving `Poly::verts` vectors rather than deep-copying them) and returns `f`.
- **Lines 158–162 (`clip_to`)**: Recursively clips every node's `polygons` in `this` tree against `other` (`polygons = other.clip_polygons(polygons, 0, budget)`), then recurses into `front` and `back`.
- **Lines 164–168 (`collect_all`)**: Pre-order DFS traversal appending all polygons from this node and both subtrees into `out`.
- **Lines 170–194 (`build`)**: Inserts `polys` into the BSP tree:
  - **Line 171**: Base case for empty list.
  - **Lines 172–175**: Depth/budget safeguard—stores remaining polygons in the current node instead of recursing deeper.
  - **Lines 176–180**: If this node doesn't have a splitting plane yet, selects the **middle polygon** `polys[polys.size() / 2].plane` as the splitter (empirically much better balanced than index `0` on spatially sorted meshes like extruded cylinders or grid boxes).
  - **Lines 181–185**: Splits all `polys` against `plane`: both `coplanar_front` and `coplanar_back` stay in `this->polygons`, while `front` and `back` go into `f` and `b`; updates `budget`.
  - **Lines 186–193**: Lazily allocates `front`/`back` children with `std::make_unique<BspNode>()` only when non-empty and recurses with `depth + 1`.
- **Line 195**: Closes `struct BspNode`.

#### Mesh ↔ Polygon Conversion (`mesh_to_polys` & `polys_to_mesh`, Lines 197–269)

- **Lines 197–220 (`mesh_to_polys`)**:
  - **Lines 198–201**: Allocates 32-byte-aligned `tx, ty, tz` and transforms mesh vertices into world space using `avx_transform_points_copy`.
  - **Line 203**: Detects reflection (`flip = mat.determinant_3x3() < 0.0f`).
  - **Lines 204–219**: Converts every triangle `(a, b, c)` (swapping `i1`/`i2` if `flip`) into `Vec3d` vertices, builds its `Plane` via `Plane::from_points`, and appends valid non-degenerate 3-vertex `Poly` records to `polys`.
- **Lines 222–267 (`polys_to_mesh`)**:
  - **Lines 223–224**: Allocates output `Mesh out`, pre-reserving `2 × polys.size()` vertices and triangles.
  - **Lines 226–236**: Defines local spatial quantization key `VKey` (`int64_t x, y, z`) and Teschner prime hash `VHash`, plus `vmap` to weld vertices to `1e-4` mm (`p * 1e4`).
  - **Lines 238–251 (`add_v` lambda)**: Rounds `Vec3d` to `1e-4` mm grid cell, reuses welded vertex index if present, otherwise casts `double → float` and calls `out.add_vertex(...)`.
  - **Lines 253–263**: Fan-triangulates every convex `Poly` (`(v0, v[i-1], v[i])` for `i = 2..verts.size()-1`), skipping degenerate triangles whose vertices welded together. Because BSP splitting always splits convex polygons by planes, every resulting `Poly` is guaranteed convex, so triangle-fan triangulation is exact and O(k).
  - **Lines 265–266**: Calls `out.recompute_normals_and_bounds()` and returns `out`.
- **Line 269**: Closes anonymous namespace.

#### Public Entry Point `csg_boolean` (Lines 271–337)

- **Lines 271–277**: Validates both `a` and `b` are non-empty.
- **Lines 279–281**: Enforces a hard `60,000`-triangle combined input cap so BSP tree construction stays interactive on a dual-core Sandy Bridge CPU and well within the 10 GB DDR3 budget.
- **Lines 283–289**: Converts `a` and `b` to world-space polygon lists (`mesh_to_polys`), initializes `budget = 0`, and builds BSP trees `node_a` and `node_b`.
- **Lines 291–321**: Executes the exact BSP Boolean recipe for each `CsgOp`:
  - **`CsgOp::Union` (`A ∪ B`, lines 291–299)**:
    1. `node_a.clip_to(node_b)` — remove parts of A inside B.
    2. `node_b.clip_to(node_a)` — remove parts of B inside A.
    3. `node_b.invert(); node_b.clip_to(node_a); node_b.invert();` — removes coplanar overlapping faces from B so coplanar boundaries aren't duplicated!
    4. Collects surviving B polygons and inserts them into `node_a`.
  - **`CsgOp::Subtract` (`A \ B = ~(~A ∪ B)`, lines 300–310)**:
    1. Inverts `node_a` (`~A`), performs the exact Union sequence with `node_b` (keeping parts of `~A` outside `B` plus the inverted inner cavity of `B` inside `A`), then calls `node_a.invert()` at line 310 to flip the resulting solid right-side out.
  - **`CsgOp::Intersect` (`A ∩ B = ~(~A ∪ ~B)`, lines 311–321)**:
    1. `node_a.invert();` (`~A`)
    2. `node_b.clip_to(node_a);` — keeps only parts of B inside A (outside `~A`).
    3. `node_b.invert();` (`~B_clipped`)
    4. `node_a.clip_to(node_b);` — keeps only parts of `~A` inside B.
    5. `node_b.clip_to(node_a);` — removes coplanar duplicates.
    6. Merges B into A and calls `node_a.invert()` to restore outward winding.
- **Lines 323–335**:
  - **Lines 323–327**: Collects all surviving polygons into `result_polys`; returns error if empty (e.g., `Intersect` of two disjoint objects or `Subtract` where B completely swallows A).
  - **Lines 329–332**: Welds and triangulates into `out_mesh = polys_to_mesh(result_polys)`; verifies at least one valid triangle remains.
  - **Line 334**: Returns `{true, "CSG complete: <N> triangles."}`.
- **Lines 336–337**: Blank line and closes `namespace sandyr6`.
