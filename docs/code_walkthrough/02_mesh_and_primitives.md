# 02 — SoA Mesh Representation, Watertight Diagnostics, and Parametric Primitives

This walkthrough covers SandyR6 v0.3's core 3D geometry data structure and its built-in watertight primitive generators:

1. `src/core/mesh.hpp` (lines 1–66)
2. `src/core/mesh.cpp` (lines 1–143)
3. `src/core/primitives.hpp` (lines 1–29)
4. `src/core/primitives.cpp` (lines 1–282)

Every line from line 1 to EOF of each file is explained in order, building from C/systems fundamentals (Structure-of-Arrays vs. Array-of-Structures, vector capacity vs. size, bit-packing two 32-bit integers into a 64-bit hash key, spatial quantization, right-hand CCW winding, manifold topology) to how these structures power rendering, editing, CSG, supports, and resin slicing across SandyR6.

---

## 1. `src/core/mesh.hpp` (Lines 1–66)

### Purpose
`mesh.hpp` defines:
- `MeshDiagnostics`: a 3D-printability and topological health report (counts, bounds, area, volume, PLA mass, degenerate/open/non-manifold edges, watertightness, winding sign).
- `Mesh`: the universal triangle mesh container in SandyR6, organized as twelve **32-byte-aligned Structure-of-Arrays (SoA)** buffers specifically tailored for Sandy Bridge AVX 1.0 processing, paired with a monotonic `revision` counter for lazy GPU VBO synchronization.

### Relationships in SandyR6
- **Includes**: `src/core/avx_math.hpp` (`AlignedVector`, `Vec3`, `AABB`, `AvxMeshMetrics`).
- **Implemented by**: `src/core/mesh.cpp`.
- **Used everywhere in SandyR6**:
  - `src/core/primitives.{hpp,cpp}` creates `Mesh` primitives.
  - `src/core/stl_io.{hpp,cpp}` and `src/core/obj_io.{hpp,cpp}` load and save `Mesh` instances.
  - `src/core/mesh_ops.{hpp,cpp}` and `src/core/csg.{hpp,cpp}` deform, subdivide, repair, merge, and boolean-combine `Mesh`es.
  - `src/core/supports.{hpp,cpp}` generates support structures as `Mesh`es and raycasts target `Mesh`es.
  - `src/core/slicer_cxdlpv4.{hpp,cpp}` slices `Mesh`es into `.cxdlpv4` layers.
  - `src/core/scene.{hpp,cpp}` stores `Mesh` inside each `SceneObject` and reports `memory_bytes()` / `estimated_vbo_bytes()` to `MemoryBudget`.
  - `src/ui/viewport.cpp` reads `Mesh::revision`, `vx/vy/vz`, `i0/i1/i2`, `fnx/fny/fnz`, `vnx/vny/vnz` to upload interleaved OpenGL VBOs.
  - `src/ui/main_window.cpp` displays `MeshDiagnostics` and `memory_bytes()` in the inspector dock.

### Line-by-Line Walkthrough

#### Lines 1–9: Guard, Includes, and Namespace
```cpp
1: #pragma once
2:
3: #include "core/avx_math.hpp"
4:
5: #include <cstddef>
6: #include <cstdint>
7: #include <string>
8:
9: namespace sandyr6 {
```
- **Lines 1–9**: Include guard, pulls in `avx_math.hpp` (for `AlignedVector`, `Vec3`, `AABB`, `AvxMeshMetrics`), standard integer/size/string headers, and opens `namespace sandyr6`.

#### Lines 10–25: `MeshDiagnostics` Struct
```cpp
10:
11: struct MeshDiagnostics {
12:     std::size_t vertex_count = 0;
13:     std::size_t triangle_count = 0;
14:     AABB bounds;
15:     double surface_area_mm2 = 0.0;
16:     double signed_volume_mm3 = 0.0;
17:     double volume_cm3 = 0.0;
18:     double estimated_pla_grams = 0.0; // PLA density ~1.24 g/cm^3 at 100% solid
19:     std::size_t degenerate_triangles = 0;
20:     std::size_t open_boundary_edges = 0;
21:     std::size_t non_manifold_edges = 0;
22:     bool is_watertight = false;
23:     bool is_manifold = false;
24:     bool inverted_winding = false;
25: };
```
- **Lines 11–25**: Self-contained report returned by `Mesh::compute_diagnostics()`:
  - **Lines 12–14**: Vertex count, triangle count, and local-space `AABB` (in mm).
  - **Lines 15–18**: Geometric and material metrics: surface area ($\text{mm}^2$), signed volume ($\text{mm}^3$, negative if normals point inward), unsigned volume in $\text{cm}^3$ ($\text{mL}$), and approximate 100% solid PLA filament mass using standard PLA density $1.24\text{ g/cm}^3$.
  - **Lines 19–21**: Topological defect counts: zero-area (`degenerate_triangles`), hole borders (`open_boundary_edges`, edge incident to 1 triangle), and pinched/T-junction edges (`non_manifold_edges`, edge incident to $\ge 3$ triangles).
  - **Lines 22–24**: Summary booleans (`is_watertight`, `is_manifold`, `inverted_winding`) driving the UI's print-readiness indicator and auto-repair logic in `src/core/mesh_ops.cpp`.

#### Lines 26–37: `Mesh` SoA Data Layout and Revision Counter
```cpp
26:
27: // 32-byte aligned Structure-of-Arrays (SoA) indexed triangle mesh for AVX 1.0 processing
28: struct Mesh {
29:     AlignedVector<float> vx, vy, vz;
30:     AlignedVector<float> vnx, vny, vnz; // Smooth vertex normals
31:     AlignedVector<uint32_t> i0, i1, i2; // Triangle indices
32:     AlignedVector<float> fnx, fny, fnz; // Per-face unit normals
33:
34:     AABB local_bounds;
35:     AvxMeshMetrics last_metrics;
36:     uint64_t revision = 1; // Incremented whenever geometry changes (drives GPU VBO re-upload)
```
- **C/Systems Concept — Structure-of-Arrays (SoA) vs. Array-of-Structures (AoS)**:
  - A naive C mesh stores `struct Vertex { float x, y, z, nx, ny, nz; } verts[N];` (AoS). To transform 8 vertices' X coordinates with AVX 1.0, the CPU would have to load 6 separate cache lines and shuffle every 6th float into one `ymm` register.
  - Instead, `Mesh` stores **separate contiguous 32-byte-aligned arrays**:
    - **Line 29**: Vertex positions `vx[0..V-1]`, `vy[0..V-1]`, `vz[0..V-1]` (4 bytes each -> 8 vertices fit cleanly in one 32-byte AVX vector!).
    - **Line 30**: Smooth per-vertex unit normals `vnx`, `vny`, `vnz` (length `V`).
    - **Line 31**: Indexed triangle connectivity `i0[0..T-1]`, `i1[0..T-1]`, `i2[0..T-1]` (`uint32_t` supports up to ~4.29 billion vertices per mesh while halving index RAM vs. 64-bit indices).
    - **Line 32**: Per-face flat unit normals `fnx`, `fny`, `fnz` (length `T`).
- **Lines 34–35**: Cached local-space bounding box and AVX area/volume/degeneracy metrics refreshed by `recompute_normals_and_bounds()`.
- **Line 36 (`revision`)**: Monotonically increasing 64-bit generation counter starting at `1`. Each cached OpenGL VBO inside `ViewportWidget` (`src/ui/viewport.cpp` lines 389, 440) stores the `revision` it last uploaded; whenever `buf.revision != obj.mesh.revision`, the viewport lazily rebuilds the VBO once and caches the new revision — avoiding redundant PCIe/UMA copies on idle frames.

#### Lines 38–66: `Mesh` Inline Accessors and Member Declarations
```cpp
37:
38:     std::size_t vertex_count() const { return vx.size(); }
39:     std::size_t triangle_count() const { return i0.size(); }
40:     bool empty() const { return i0.empty() || vx.empty(); }
41:
42:     void clear();
43:     void reserve(std::size_t verts, std::size_t tris);
44:     uint32_t add_vertex(float x, float y, float z);
45:     uint32_t add_vertex(const Vec3& p) { return add_vertex(p.x, p.y, p.z); }
46:     void add_triangle(uint32_t a, uint32_t b, uint32_t c);
47:
48:     Vec3 vertex(std::size_t idx) const { return {vx[idx], vy[idx], vz[idx]}; }
49:     void set_vertex(std::size_t idx, const Vec3& p) { vx[idx] = p.x; vy[idx] = p.y; vz[idx] = p.z; }
50:
51:     // Recomputes AABB, AVX face normals, smooth vertex normals, surface area & volume
52:     void recompute_normals_and_bounds();
53:
54:     // Full watertight / manifold / 3D print check
55:     MeshDiagnostics compute_diagnostics() const;
56:
57:     // Exact RAM footprint in bytes
58:     uint64_t memory_bytes() const;
59:
60:     // Estimated OpenGL interleaved VBO size (3 verts/tri * 6 floats * 4 bytes for flat/smooth)
61:     uint64_t estimated_vbo_bytes() const;
62:
63:     void mark_dirty() { ++revision; }
64: };
65:
66: } // namespace sandyr6
```
- **Lines 38–40**: O(1) inline size queries (`vx.size()`, `i0.size()`, `empty()`). A mesh with vertices but zero triangles (or vice versa) is treated as `empty()`.
- **Lines 42–49**: Mutation and element accessors: `clear`, `reserve`, `add_vertex` (scalar and `Vec3` overloads), `add_triangle`, `vertex(idx)` (gathers `{vx[idx], vy[idx], vz[idx]}`), and `set_vertex(idx, p)`.
- **Lines 51–63**: Declarations for `recompute_normals_and_bounds()`, `compute_diagnostics()`, `memory_bytes()`, `estimated_vbo_bytes()` (implemented in `mesh.cpp`), and inline `mark_dirty()` which bumps `revision`.
- **Lines 64–66**: Closes `struct Mesh` and `namespace sandyr6`.

---

## 2. `src/core/mesh.cpp` (Lines 1–143)

### Purpose
Implements `Mesh`'s lifecycle helpers, AVX-accelerated bounds/normal/metric recomputation, area-weighted smooth vertex normal averaging, undirected edge-hash watertightness/manifold analysis, and CPU/GPU memory accounting.

### Relationships in SandyR6
- **Calls**: `avx_compute_aabb()` and `avx_compute_face_normals_and_metrics()` from `src/core/avx_math.cpp`.
- **Called by**: Every geometry producer and modifier (`primitives.cpp`, `stl_io.cpp`, `obj_io.cpp`, `mesh_ops.cpp`, `csg.cpp`, `supports.cpp`, `scene.cpp`, `main_window.cpp`, `tests/test_core.cpp`).

### Line-by-Line Walkthrough

#### Lines 1–8: Includes and Namespace
```cpp
1: #include "core/mesh.hpp"
2:
3: #include <algorithm>
4: #include <cmath>
5: #include <unordered_map>
6:
7: namespace sandyr6 {
```
- **Lines 1–8**: Includes `mesh.hpp`, `<algorithm>` (`std::swap`), `<cmath>` (`std::sqrt`, `std::fabs`), `<unordered_map>` (for O(1)-average edge incidence counting), and opens `namespace sandyr6`.

#### Lines 9–38: `clear`, `reserve`, `add_vertex`, and `add_triangle`
```cpp
9: void Mesh::clear() {
10:     vx.clear(); vy.clear(); vz.clear();
11:     vnx.clear(); vny.clear(); vnz.clear();
12:     i0.clear(); i1.clear(); i2.clear();
13:     fnx.clear(); fny.clear(); fnz.clear();
14:     local_bounds = AABB{};
15:     last_metrics = AvxMeshMetrics{};
16:     mark_dirty();
17: }
18:
19: void Mesh::reserve(std::size_t verts, std::size_t tris) {
20:     vx.reserve(verts); vy.reserve(verts); vz.reserve(verts);
21:     vnx.reserve(verts); vny.reserve(verts); vnz.reserve(verts);
22:     i0.reserve(tris); i1.reserve(tris); i2.reserve(tris);
23:     fnx.reserve(tris); fny.reserve(tris); fnz.reserve(tris);
24: }
25:
26: uint32_t Mesh::add_vertex(float x, float y, float z) {
27:     uint32_t idx = static_cast<uint32_t>(vx.size());
28:     vx.push_back(x);
29:     vy.push_back(y);
30:     vz.push_back(z);
31:     return idx;
32: }
33:
34: void Mesh::add_triangle(uint32_t a, uint32_t b, uint32_t c) {
35:     i0.push_back(a);
36:     i1.push_back(b);
37:     i2.push_back(c);
38: }
```
- **Lines 9–17 (`clear`)**: Empties all 12 SoA vectors, resets `local_bounds` to an invalid inverted `AABB` and `last_metrics` to zeros, and calls `mark_dirty()` so the GPU drops stale geometry on the next frame.
- **Lines 19–24 (`reserve`)**: Pre-allocates heap capacity across all 12 `AlignedVector`s in one shot, eliminating repeated geometric reallocation/copying spikes when building large primitives (`make_torus`) or loading binary STL files whose exact triangle count is known up front.
- **Lines 26–32 (`add_vertex`)**: Captures the current `vx.size()` as the new vertex's `uint32_t` index, appends `(x, y, z)`, and returns `idx`. Intentionally does *not* touch `vnx/vny/vnz` during bulk construction; normals are computed once at the end in `recompute_normals_and_bounds()`.
- **Lines 34–38 (`add_triangle`)**: Appends CCW vertex indices `(a, b, c)` into `i0`, `i1`, `i2`.

#### Lines 39–86: `recompute_normals_and_bounds`
```cpp
40: void Mesh::recompute_normals_and_bounds() {
41:     const std::size_t nv = vertex_count();
42:     const std::size_t nt = triangle_count();
43:
44:     local_bounds = avx_compute_aabb(vx.data(), vy.data(), vz.data(), nv);
45:
46:     fnx.resize(nt);
47:     fny.resize(nt);
48:     fnz.resize(nt);
49:
50:     last_metrics = avx_compute_face_normals_and_metrics(
51:         vx.data(), vy.data(), vz.data(),
52:         i0.data(), i1.data(), i2.data(),
53:         nt,
54:         fnx.data(), fny.data(), fnz.data());
55:
56:     // Accumulate area-weighted smooth vertex normals
57:     vnx.assign(nv, 0.0f);
58:     vny.assign(nv, 0.0f);
59:     vnz.assign(nv, 0.0f);
60:
61:     for (std::size_t t = 0; t < nt; ++t) {
62:         uint32_t a = i0[t], b = i1[t], c = i2[t];
63:         Vec3 v0{vx[a], vy[a], vz[a]};
64:         Vec3 v1{vx[b], vy[b], vz[b]};
65:         Vec3 v2{vx[c], vy[c], vz[c]};
66:         Vec3 area_n = (v1 - v0).cross(v2 - v0); // Magnitude = 2 * area
67:         vnx[a] += area_n.x; vny[a] += area_n.y; vnz[a] += area_n.z;
68:         vnx[b] += area_n.x; vny[b] += area_n.y; vnz[b] += area_n.z;
69:         vnx[c] += area_n.x; vny[c] += area_n.y; vnz[c] += area_n.z;
70:     }
71:
72:     for (std::size_t i = 0; i < nv; ++i) {
73:         float lx = vnx[i], ly = vny[i], lz = vnz[i];
74:         float len_sq = lx * lx + ly * ly + lz * lz;
75:         if (len_sq > 1e-20f) {
76:             float inv = 1.0f / std::sqrt(len_sq);
77:             vnx[i] = lx * inv;
78:             vny[i] = ly * inv;
79:             vnz[i] = lz * inv;
80:         } else {
81:             vnx[i] = 0.0f; vny[i] = 0.0f; vnz[i] = 1.0f;
82:         }
83:     }
84:
85:     mark_dirty();
86: }
```
- **Lines 41–44**: Caches `nv` and `nt`, then runs the 8-wide AVX AABB kernel `avx_compute_aabb()` to update `local_bounds`.
- **Lines 46–54**: Resizes `fnx/fny/fnz` to `nt` and invokes `avx_compute_face_normals_and_metrics()`, which computes all per-face unit normals, total surface area, signed volume, and degenerate count in one vectorized pass (parallelized with OpenMP above 4096 triangles).
- **Lines 56–70 (Area-Weighted Smooth Vertex Normals)**:
  - Zero-initializes `vnx/vny/vnz` to length `nv`.
  - For each triangle `(a, b, c)`, computes the unnormalized cross product `area_n = (v1 - v0) × (v2 - v0)`. Because $\|\mathbf{e}_1 \times \mathbf{e}_2\| = 2 \cdot \text{Area}(\triangle)$, adding `area_n` directly to all three vertices gives exact **area-weighted normal averaging** without needing any square roots! This produces much smoother shading on non-uniformly triangulated CAD surfaces (where large flat faces meet narrow bevel slivers) than unweighted averaging of unit face normals.
  - Note why this scatter-add loop is scalar rather than OpenMP-parallel: multiple triangles share the same vertex indices `a, b, c`, so concurrent writes to `vnx[a]` would race without atomics.
- **Lines 72–83**: Normalizes each vertex's accumulated normal vector when `len_sq > 1e-20f`, falling back to `+Z` `(0, 0, 1)` for isolated/unreferenced or cancelling vertices.
- **Line 85**: Calls `mark_dirty()` to trigger a fresh OpenGL VBO upload on the next repaint.

#### Lines 87–128: `compute_diagnostics` (3D-Printability, Manifold & Watertight Analysis)
```cpp
88: MeshDiagnostics Mesh::compute_diagnostics() const {
89:     MeshDiagnostics d;
90:     d.vertex_count = vertex_count();
91:     d.triangle_count = triangle_count();
92:     d.bounds = local_bounds;
93:     d.surface_area_mm2 = last_metrics.surface_area_mm2;
94:     d.signed_volume_mm3 = last_metrics.signed_volume_mm3;
95:     d.volume_cm3 = std::fabs(last_metrics.signed_volume_mm3) / 1000.0;
96:     d.estimated_pla_grams = d.volume_cm3 * 1.24;
97:     d.degenerate_triangles = last_metrics.degenerate_triangles;
98:     d.inverted_winding = (last_metrics.signed_volume_mm3 < -1e-4);
99:
100:     // Undirected edge counting for manifold & watertight check
101:     std::unordered_map<uint64_t, uint32_t> edge_counts;
102:     edge_counts.reserve(triangle_count() * 2);
103:
104:     auto pack_edge = [](uint32_t u, uint32_t v) -> uint64_t {
105:         if (u > v) std::swap(u, v);
106:         return (static_cast<uint64_t>(u) << 32) | static_cast<uint64_t>(v);
107:     };
108:
109:     for (std::size_t t = 0; t < triangle_count(); ++t) {
110:         uint32_t a = i0[t], b = i1[t], c = i2[t];
111:         if (a == b || b == c || c == a) continue;
112:         ++edge_counts[pack_edge(a, b)];
113:         ++edge_counts[pack_edge(b, c)];
114:         ++edge_counts[pack_edge(c, a)];
115:     }
116:
117:     for (const auto& [edge, count] : edge_counts) {
118:         if (count == 1) {
119:             ++d.open_boundary_edges;
120:         } else if (count > 2) {
121:             ++d.non_manifold_edges;
122:         }
123:     }
124:
125:     d.is_manifold = (d.non_manifold_edges == 0 && d.triangle_count > 0);
126:     d.is_watertight = (d.is_manifold && d.open_boundary_edges == 0 && d.degenerate_triangles == 0);
127:     return d;
128: }
```
- **Lines 89–98**: Copies cached counts, bounds, and `last_metrics`:
  - `1 cm^3 = 10 × 10 × 10 = 1000 mm^3`, so `volume_cm3 = |signed_volume_mm3| / 1000.0`.
  - Multiplies by `1.24 g/cm^3` for solid PLA mass estimate.
  - Flags `inverted_winding` when `signed_volume_mm3 < -1e-4` (a tiny negative threshold avoids false triggers on flat open sheets whose volume is floating-point noise around `0.0`).
- **Lines 100–107 (64-bit Undirected Edge Bit-Packing)**:
  - By Euler's formula ($E \approx \frac{3}{2} T$ for closed triangle meshes), reserving `triangle_count() * 2` buckets keeps the hash map load factor comfortably below `0.75` and prevents rehashes.
  - `pack_edge(u, v)` canonicalizes edge endpoints so `(u, v)` and `(v, u)` map to the exact same key (`min(u,v)` in the upper 32 bits via `<< 32`, `max(u,v)` in the lower 32 bits via bitwise OR `|`). Packing into a scalar `uint64_t` avoids custom structs/hashes and fits in a single 64-bit CPU register.
- **Lines 109–115**: Loops over every triangle, skipping index-degenerate triangles (`a == b || b == c || c == a`), and increments the incidence counter for all three undirected edges `(a,b)`, `(b,c)`, `(c,a)`.
- **Lines 117–123**: Walks the hash table using C++17 structured bindings `[edge, count]`:
  - `count == 1` -> **open boundary edge** (surface has a hole or open rim; slicers cannot determine inside vs. outside cleanly).
  - `count == 2` -> **valid closed manifold edge** (shared by exactly two neighboring faces).
  - `count > 2` -> **non-manifold edge** (3+ faces meet along one edge, e.g., self-glued fins or shared edges between touching boxes).
- **Lines 125–127**: A mesh is **manifold** iff it has at least one triangle and zero non-manifold edges; it is **watertight** iff it is manifold, has zero open boundary edges, and has zero degenerate triangles.

#### Lines 129–143: `memory_bytes`, `estimated_vbo_bytes`, and File Close
```cpp
130: uint64_t Mesh::memory_bytes() const {
131:     uint64_t v_bytes = (vx.capacity() + vy.capacity() + vz.capacity() +
132:                         vnx.capacity() + vny.capacity() + vnz.capacity()) * sizeof(float);
133:     uint64_t i_bytes = (i0.capacity() + i1.capacity() + i2.capacity()) * sizeof(uint32_t);
134:     uint64_t f_bytes = (fnx.capacity() + fny.capacity() + fnz.capacity()) * sizeof(float);
135:     return v_bytes + i_bytes + f_bytes;
136: }
137:
138: uint64_t Mesh::estimated_vbo_bytes() const {
139:     // 3 vertices per triangle * 6 floats (pos + normal) * 4 bytes = 72 bytes/tri
140:     return static_cast<uint64_t>(triangle_count()) * 72ULL;
141: }
142:
143: } // namespace sandyr6
```
- **Lines 130–136 (`memory_bytes`)**: Sums `capacity()` (not `size()`!) across all 12 `AlignedVector`s because `capacity() * sizeof(T)` reflects the **actual heap RAM allocated** from `posix_memalign` (remembering `std::vector` grows geometrically and retains reserved capacity even after `clear()`).
- **Lines 138–141 (`estimated_vbo_bytes`)**: Computes the exact OpenGL VBO size `ViewportWidget` uploads in `src/ui/viewport.cpp`: non-indexed triangle list with 3 vertices/triangle × 6 floats/vertex (`px, py, pz, nx, ny, nz`) × 4 bytes/float = `72 bytes/triangle`. Reported to `MemoryBudget::set_gpu_bytes()` in `src/core/scene.cpp` (vital on Intel HD 3000 where GPU VBOs live directly inside the 10 GB DDR3 system RAM!).
- **Lines 142–143**: Blank line and closing brace of `namespace sandyr6`.

---

## 3. `src/core/primitives.hpp` (Lines 1–29)

### Purpose
Declares seven parametric 3D solid generators in millimeter units using a **Z-up** coordinate system (the universal 3D-printing/STL convention, where `Z = 0` is the build plate and `+Z` is print height). Every generated primitive is guaranteed to be **watertight, manifold, zero-degenerate, and outward CCW-wound** with its bottom resting cleanly on `Z = 0`.

### Relationships in SandyR6
- **Includes**: `src/core/mesh.hpp`.
- **Implemented by**: `src/core/primitives.cpp`.
- **Called by**:
  - `src/ui/main_window.cpp`: builds the startup starter scene (`make_box`, `make_cylinder`) and powers the "Add Primitive" toolbar & parametric creation dialog (`make_box`, `make_cylinder`, `make_cone`, `make_sphere`, `make_torus`, `make_tube`, `make_plate`).
  - `tests/test_core.cpp`: verifies analytical surface area, volume, and watertightness of every primitive, and builds dense 65k-triangle spheres for AVX/slicer benchmarks.

### Line-by-Line Walkthrough

```cpp
1: #pragma once
2:
3: #include "core/mesh.hpp"
4:
5: namespace sandyr6 {
6:
7: // All dimensions are in millimeters (mm), Z-up coordinate system (standard for 3D printing/STL).
8: // All generated primitives are watertight, manifold, and have outward CCW normals.
9:
10: Mesh make_box(float width = 30.0f, float depth = 30.0f, float height = 30.0f,
11:               int segs_x = 1, int segs_y = 1, int segs_z = 1);
12:
13: Mesh make_cylinder(float radius = 15.0f, float height = 30.0f, int segments = 36);
14:
15: Mesh make_cone(float bottom_radius = 15.0f, float top_radius = 0.0f,
16:                float height = 30.0f, int segments = 36);
17:
18: Mesh make_sphere(float radius = 15.0f, int rings = 20, int sectors = 36);
19:
20: Mesh make_torus(float major_radius = 18.0f, float minor_radius = 6.0f,
21:                 int major_segments = 36, int minor_segments = 20);
22:
23: Mesh make_tube(float outer_radius = 16.0f, float inner_radius = 10.0f,
24:                float height = 25.0f, int segments = 36);
25:
26: Mesh make_plate(float width = 60.0f, float depth = 60.0f, float thickness = 3.0f,
27:                 int segs_x = 4, int segs_y = 4);
28:
29: } // namespace sandyr6
```
- **Lines 1–8**: Include guard, `mesh.hpp`, `namespace sandyr6`, and coordinate/topology contract comments.
- **Lines 10–11 (`make_box`)**: Axis-aligned rectangular box centered in XY (`[-width/2, +width/2] × [-depth/2, +depth/2]`) sitting on `Z ∈ [0, height]`, optionally subdivided into `segs_x × segs_y × segs_z` quads per face (essential for sculpting, bending, twisting, and tapering).
- **Line 13 (`make_cylinder`)**: Right circular cylinder of `radius` and `height` along `+Z`, tessellated into `segments` radial slices (default 36 = 10°/step).
- **Lines 15–16 (`make_cone`)**: Generalized frustum/cone tapering from `bottom_radius` at `Z = 0` to `top_radius` at `Z = height` (defaults to a pointed cone with `top_radius = 0`).
- **Line 18 (`make_sphere`)**: UV sphere of `radius` resting on `Z = 0` (center `(0, 0, radius)`), with `rings` latitude bands and `sectors` longitude slices.
- **Lines 20–21 (`make_torus`)**: Horizontal donut with ring centerline radius `major_radius` and tube cross-section radius `minor_radius`, resting on `Z = 0` (center `Z = minor_radius`).
- **Lines 23–24 (`make_tube`)**: Hollow pipe with `outer_radius`, `inner_radius`, and `height` along `+Z`.
- **Lines 26–27 (`make_plate`)**: Thin flat baseplate (`60 × 60 × 3 mm` default, subdivided `4 × 4` in XY) useful for mounting bases and badges.
- **Lines 28–29**: Blank line and closing brace of `namespace sandyr6`.

---

## 4. `src/core/primitives.cpp` (Lines 1–282)

### Purpose
Implements all seven parametric generators declared in `primitives.hpp`, carefully enforcing input clamping, welded seam indices, outward CCW triangle winding, and immediate `recompute_normals_and_bounds()` finalization.

### Relationships in SandyR6
- **Calls**: `Mesh::reserve`, `Mesh::add_vertex`, `Mesh::add_triangle`, `Mesh::recompute_normals_and_bounds` (`src/core/mesh.cpp`).
- **Called by**: `src/ui/main_window.cpp` and `tests/test_core.cpp`.

### Line-by-Line Walkthrough

#### Lines 1–24: Includes, Constants, and Spatial Vertex-Welding Key
```cpp
1: #include "core/primitives.hpp"
2:
3: #include <algorithm>
4: #include <cmath>
5: #include <unordered_map>
6:
7: namespace sandyr6 {
8:
9: namespace {
10: constexpr float kTwoPi = 6.28318530717958647692f;
11: constexpr float kPi = 3.14159265358979323846f;
12:
13: // Helper to weld shared vertices cleanly on parametric grids (e.g., subdivided box faces)
14: struct GridKey {
15:     int64_t x, y, z;
16:     bool operator==(const GridKey& o) const { return x == o.x && y == o.y && z == o.z; }
17: };
18: struct GridKeyHash {
19:     std::size_t operator()(const GridKey& k) const noexcept {
20:         return static_cast<std::size_t>(k.x * 73856093LL ^ k.y * 19349663LL ^ k.z * 83492791LL);
21:     }
22: };
23: } // namespace
```
- **Lines 1–11**: Header includes (`<algorithm>` for `std::max`/`std::clamp`, `<cmath>` for `std::cos`/`std::sin`/`std::llround`, `<unordered_map>`) and internal-linkage `2π` / `π` constants.
- **Lines 13–22 (`GridKey`, `GridKeyHash`)**: Quantized integer 3D grid key used by `make_box()` to weld vertices shared along the 12 edges and 8 corners where adjacent box faces meet. Hashing floating-point coordinates directly is fragile (because `-0.0f` vs `+0.0f` or `1e-7` rounding differences break equality), so coordinates are quantized to `int64_t` at `0.0001 mm` resolution and hashed by XORing products with Teschner's classic spatial-hashing primes (`73856093`, `19349663`, `83492791`).

#### Lines 25–92: `make_box` (Subdivided Welded Box)
```cpp
25: Mesh make_box(float width, float depth, float height, int segs_x, int segs_y, int segs_z) {
26:     width = std::max(0.1f, width);
27:     depth = std::max(0.1f, depth);
28:     height = std::max(0.1f, height);
29:     segs_x = std::clamp(segs_x, 1, 64);
30:     segs_y = std::clamp(segs_y, 1, 64);
31:     segs_z = std::clamp(segs_z, 1, 64);
32:
33:     Mesh m;
34:     std::unordered_map<GridKey, uint32_t, GridKeyHash> vmap;
35:
36:     auto add_welded = [&](float x, float y, float z) -> uint32_t {
37:         GridKey k{
38:             static_cast<int64_t>(std::llround(x * 1e4)),
39:             static_cast<int64_t>(std::llround(y * 1e4)),
40:             static_cast<int64_t>(std::llround(z * 1e4))
41:         };
42:         auto it = vmap.find(k);
43:         if (it != vmap.end()) return it->second;
44:         uint32_t idx = m.add_vertex(x, y, z);
45:         vmap.emplace(k, idx);
46:         return idx;
47:     };
48:
49:     float hx = width * 0.5f;
50:     float hy = depth * 0.5f;
51:     float z0 = 0.0f;
52:     float z1 = height;
53:
54:     auto add_face = [&](Vec3 origin, Vec3 u_axis, Vec3 v_axis, int nu, int nv) {
55:         std::vector<uint32_t> grid((nu + 1) * (nv + 1));
56:         for (int j = 0; j <= nv; ++j) {
57:             float fv = static_cast<float>(j) / static_cast<float>(nv);
58:             for (int i = 0; i <= nu; ++i) {
59:                 float fu = static_cast<float>(i) / static_cast<float>(nu);
60:                 Vec3 p = origin + u_axis * fu + v_axis * fv;
61:                 grid[j * (nu + 1) + i] = add_welded(p.x, p.y, p.z);
62:             }
63:         }
64:         for (int j = 0; j < nv; ++j) {
65:             for (int i = 0; i < nu; ++i) {
66:                 uint32_t a = grid[j * (nu + 1) + i];
67:                 uint32_t b = grid[j * (nu + 1) + (i + 1)];
68:                 uint32_t c = grid[(j + 1) * (nu + 1) + (i + 1)];
69:                 uint32_t d = grid[(j + 1) * (nu + 1) + i];
70:                 m.add_triangle(a, b, c);
71:                 m.add_triangle(a, c, d);
72:             }
73:         }
74:     };
75:
76:     // Outward CCW faces (u x v points outward)
77:     // +Z (top)
78:     add_face({-hx, -hy, z1}, {width, 0, 0}, {0, depth, 0}, segs_x, segs_y);
79:     // -Z (bottom)
80:     add_face({-hx, hy, z0}, {width, 0, 0}, {0, -depth, 0}, segs_x, segs_y);
81:     // +Y (back)
82:     add_face({hx, hy, z0}, {-width, 0, 0}, {0, 0, height}, segs_x, segs_z);
83:     // -Y (front)
84:     add_face({-hx, -hy, z0}, {width, 0, 0}, {0, 0, height}, segs_x, segs_z);
85:     // +X (right)
86:     add_face({hx, -hy, z0}, {0, depth, 0}, {0, 0, height}, segs_y, segs_z);
87:     // -X (left)
88:     add_face({-hx, hy, z0}, {0, -depth, 0}, {0, 0, height}, segs_y, segs_z);
89:
90:     m.recompute_normals_and_bounds();
91:     return m;
92: }
```
- **Lines 26–31**: Defensive sanitization clamping dimensions to $\ge 0.1\text{ mm}$ (preventing zero-volume degenerate boxes) and subdivisions to `[1, 64]` (capping worst-case triangle count at $6 \times 64^2 \times 2 = 49{,}152$ triangles).
- **Lines 33–47 (`add_welded`)**: Quantizes `(x, y, z)` to `0.1 µm` (`1e4` ticks/mm) via `std::llround`, looks up `k` in `vmap`, and returns the existing vertex index if already created by an adjacent face — guaranteeing every shared box edge has **incidence count == 2** (watertight!).
- **Lines 49–52**: Half-extents `hx`, `hy` center the box on the XY origin while `z0 = 0`, `z1 = height` rests it flat on the `Z = 0` build plate.
- **Lines 54–74 (`add_face`)**: Generates an `(nu + 1) × (nv + 1)` bilinear grid $\mathbf{p}(f_u, f_v) = \mathbf{o} + f_u \mathbf{u} + f_v \mathbf{v}$ flattened in row-major order `grid[j * (nu + 1) + i]`, then splits each quad `(a, b, c, d)` into two CCW triangles `(a, b, c)` and `(a, c, d)` whose right-hand normal aligns with $\mathbf{u} \times \mathbf{v}$.
- **Lines 76–88 (All 6 Faces Verified by $\mathbf{u} \times \mathbf{v}$)**:
  - `+Z` top (line 78): $(+X) \times (+Y) = +Z$.
  - `-Z` bottom (line 80): $(+X) \times (-Y) = -Z$.
  - `+Y` back (line 82): $(-X) \times (+Z) = +Y$.
  - `-Y` front (line 84): $(+X) \times (+Z) = -Y$.
  - `+X` right (line 86): $(+Y) \times (+Z) = +X$.
  - `-X` left (line 88): $(-Y) \times (+Z) = -X$.
- **Lines 90–92**: Computes AABB, AVX face normals, smooth vertex normals, area, volume, and returns `m` (NRVO moves with zero copy).

#### Lines 93–96: `make_cylinder`
```cpp
94: Mesh make_cylinder(float radius, float height, int segments) {
95:     return make_cone(radius, radius, height, segments);
96: }
```
- **Lines 94–96**: A cylinder is simply a frustum with `bottom_radius == top_radius == radius`, reusing `make_cone()` with zero code duplication.

#### Lines 97–147: `make_cone` (Unified Cylinder / Frustum / Up-Cone / Down-Cone)
```cpp
98: Mesh make_cone(float bottom_radius, float top_radius, float height, int segments) {
99:     bottom_radius = std::max(0.0f, bottom_radius);
100:     top_radius = std::max(0.0f, top_radius);
101:     if (bottom_radius < 1e-4f && top_radius < 1e-4f) bottom_radius = 10.0f;
102:     height = std::max(0.1f, height);
103:     segments = std::clamp(segments, 3, 256);
104:
105:     Mesh m;
106:     const bool has_bottom = bottom_radius > 1e-4f;
107:     const bool has_top = top_radius > 1e-4f;
108:
109:     uint32_t bot_center = m.add_vertex(0.0f, 0.0f, 0.0f);
110:     uint32_t top_center = m.add_vertex(0.0f, 0.0f, height);
111:
112:     std::vector<uint32_t> bot_ring;
113:     std::vector<uint32_t> top_ring;
114:     if (has_bottom) bot_ring.resize(segments);
115:     if (has_top) top_ring.resize(segments);
116:
117:     for (int i = 0; i < segments; ++i) {
118:         float ang = kTwoPi * static_cast<float>(i) / static_cast<float>(segments);
119:         float c = std::cos(ang), s = std::sin(ang);
120:         if (has_bottom) bot_ring[i] = m.add_vertex(bottom_radius * c, bottom_radius * s, 0.0f);
121:         if (has_top)    top_ring[i] = m.add_vertex(top_radius * c, top_radius * s, height);
122:     }
123:
124:     for (int i = 0; i < segments; ++i) {
125:         int next = (i + 1) % segments;
126:         if (has_bottom && has_top) {
127:             // Side quad
128:             m.add_triangle(bot_ring[i], bot_ring[next], top_ring[next]);
129:             m.add_triangle(bot_ring[i], top_ring[next], top_ring[i]);
130:             // Bottom cap (-Z)
131:             m.add_triangle(bot_center, bot_ring[next], bot_ring[i]);
132:             // Top cap (+Z)
133:             m.add_triangle(top_center, top_ring[i], top_ring[next]);
134:         } else if (has_bottom && !has_top) {
135:             // Pointed cone upwards
136:             m.add_triangle(bot_ring[i], bot_ring[next], top_center);
137:             m.add_triangle(bot_center, bot_ring[next], bot_ring[i]);
138:         } else {
139:             // Pointed cone downwards
140:             m.add_triangle(bot_center, top_ring[next], top_ring[i]);
141:             m.add_triangle(top_center, top_ring[i], top_ring[next]);
142:         }
143:     }
144:
145:     m.recompute_normals_and_bounds();
146:     return m;
147: }
```
- **Lines 99–107**: Clamps radii to $\ge 0$, rescues the double-zero case (`bottom_radius = 10.0f`), clamps height ($\ge 0.1\text{ mm}$) and radial segments (`[3, 256]`), and detects whether each end is a disk (`> 1e-4f`) or a sharp apex (`<= 1e-4f`).
- **Lines 109–122**: Adds exact bottom/top axis vertices (`bot_center` at `Z = 0`, `top_center` at `Z = height`) and populates `bot_ring` and/or `top_ring` at angles $\theta_i = \frac{2\pi i}{\text{segments}}$ going CCW around `+Z`. Skipping zero-radius rings prevents creating collapsed zero-area triangles at cone tips!
- **Lines 124–143**: Stitches each angular slice `(i, next = (i + 1) % segments)`:
  - **Frustum / Cylinder (`has_bottom && has_top`, lines 126–133)**: Side quad `(bot[i], bot[next], top[next])` + `(bot[i], top[next], top[i])` (CCW looking from outside), bottom cap `(bot_center, bot[next], bot[i])` (reversed -> normal `-Z`), top cap `(top_center, top[i], top[next])` (normal `+Z`).
  - **Upward Cone (`has_bottom && !has_top`, lines 134–137)**: Single side triangle meeting at shared `top_center` + bottom cap.
  - **Downward Cone (`!has_bottom && has_top`, lines 138–142)**: Single side triangle meeting at shared `bot_center` `(bot_center, top[next], top[i])` (CCW from outside) + top cap.
- **Lines 145–147**: Recomputes normals/bounds and returns `m`.

#### Lines 148–198: `make_sphere` (Watertight UV Sphere Resting on `Z = 0`)
```cpp
149: Mesh make_sphere(float radius, int rings, int sectors) {
150:     radius = std::max(0.1f, radius);
151:     rings = std::clamp(rings, 4, 128);
152:     sectors = std::clamp(sectors, 6, 256);
153:
154:     Mesh m;
155:     // Place sphere sitting on Z=0 (center at Z=radius)
156:     const float cz = radius;
157:
158:     uint32_t south_pole = m.add_vertex(0.0f, 0.0f, cz - radius);
159:     uint32_t north_pole = m.add_vertex(0.0f, 0.0f, cz + radius);
160:
161:     // Intermediate rings: 1 .. rings-1
162:     std::vector<std::vector<uint32_t>> ring_verts(rings - 1, std::vector<uint32_t>(sectors));
163:     for (int r = 1; r < rings; ++r) {
164:         float phi = -kPi * 0.5f + kPi * static_cast<float>(r) / static_cast<float>(rings);
165:         float z = cz + radius * std::sin(phi);
166:         float xy = radius * std::cos(phi);
167:         for (int s = 0; s < sectors; ++s) {
168:             float theta = kTwoPi * static_cast<float>(s) / static_cast<float>(sectors);
169:             ring_verts[r - 1][s] = m.add_vertex(xy * std::cos(theta), xy * std::sin(theta), z);
170:         }
171:     }
172:
173:     // South pole cap
174:     for (int s = 0; s < sectors; ++s) {
175:         int next = (s + 1) % sectors;
176:         m.add_triangle(south_pole, ring_verts[0][next], ring_verts[0][s]);
177:     }
178:     // Middle bands
179:     for (int r = 0; r < rings - 2; ++r) {
180:         for (int s = 0; s < sectors; ++s) {
181:             int next = (s + 1) % sectors;
182:             uint32_t a = ring_verts[r][s];
183:             uint32_t b = ring_verts[r][next];
184:             uint32_t c = ring_verts[r + 1][next];
185:             uint32_t d = ring_verts[r + 1][s];
186:             m.add_triangle(a, b, c);
187:             m.add_triangle(a, c, d);
188:         }
189:     }
190:     // North pole cap
191:     for (int s = 0; s < sectors; ++s) {
192:         int next = (s + 1) % sectors;
193:         m.add_triangle(north_pole, ring_verts[rings - 2][s], ring_verts[rings - 2][next]);
194:     }
195:
196:     m.recompute_normals_and_bounds();
197:     return m;
198: }
```
- **Lines 150–159**: Clamps `radius >= 0.1`, `rings ∈ [4, 128]`, `sectors ∈ [6, 256]`. Places sphere center at `(0, 0, radius)` so `south_pole` touches `(0, 0, 0)` and `north_pole` sits at `(0, 0, 2*radius)`. Using a single vertex per pole avoids the zero-area degenerate triangles and non-watertight seams common in naive UV sphere grids.
- **Lines 161–171**: Generates `rings - 1` latitude rings for elevation angle $\phi \in (-\frac{\pi}{2}, +\frac{\pi}{2})$: $z = c_z + R\sin\phi$, horizontal radius $xy = R\cos\phi$, and azimuth $\theta \in [0, 2\pi)$ giving $(xy\cos\theta,\; xy\sin\theta,\; z)$.
- **Lines 173–194**:
  - **South cap (lines 173–177)**: `(south_pole, ring[0][next], ring[0][s])` — going from `next` back to `s` puts the normal pointing outward/downward.
  - **Middle bands (lines 178–189)**: Quads `(a, b, c, d)` moving east (`s -> next`) then north (`r -> r+1`) yield outward radial normals.
  - **North cap (lines 190–194)**: `(north_pole, ring[last][s], ring[last][next])` yields outward/upward normals.
  Total triangle count = $2 \cdot \text{sectors} \cdot (\text{rings} - 1)$.
- **Lines 196–198**: Recomputes normals/bounds and returns `m`.

#### Lines 199–238: `make_torus` (Genus-1 Seamless Torus Resting on `Z = 0`)
```cpp
200: Mesh make_torus(float major_radius, float minor_radius, int major_segments, int minor_segments) {
201:     major_radius = std::max(0.5f, major_radius);
202:     minor_radius = std::clamp(minor_radius, 0.1f, major_radius * 0.95f);
203:     major_segments = std::clamp(major_segments, 6, 256);
204:     minor_segments = std::clamp(minor_segments, 4, 128);
205:
206:     Mesh m;
207:     const float cz = minor_radius; // Sit on Z=0
208:     m.reserve(major_segments * minor_segments, major_segments * minor_segments * 2);
209:
210:     for (int i = 0; i < major_segments; ++i) {
211:         float u = kTwoPi * static_cast<float>(i) / static_cast<float>(major_segments);
212:         float cu = std::cos(u), su = std::sin(u);
213:         for (int j = 0; j < minor_segments; ++j) {
214:             float v = kTwoPi * static_cast<float>(j) / static_cast<float>(minor_segments);
215:             float cv = std::cos(v), sv = std::sin(v);
216:             float r = major_radius + minor_radius * cv;
217:             m.add_vertex(r * cu, r * su, cz + minor_radius * sv);
218:         }
219:     }
220:
221:     auto idx = [&](int i, int j) -> uint32_t {
222:         return static_cast<uint32_t>((i % major_segments) * minor_segments + (j % minor_segments));
223:     };
224:
225:     for (int i = 0; i < major_segments; ++i) {
226:         for (int j = 0; j < minor_segments; ++j) {
227:             uint32_t a = idx(i, j);
228:             uint32_t b = idx(i + 1, j);
229:             uint32_t c = idx(i + 1, j + 1);
230:             uint32_t d = idx(i, j + 1);
231:             m.add_triangle(a, b, c);
232:             m.add_triangle(a, c, d);
233:         }
234:     }
235:
236:     m.recompute_normals_and_bounds();
237:     return m;
238: }
```
- **Lines 201–204**: Clamps `major_radius >= 0.5f` and enforces `minor_radius <= major_radius * 0.95f` so the inner hole never self-intersects (preserving a clean genus-1 ring torus).
- **Lines 206–208**: Centers tube height at `cz = minor_radius` (resting on `Z = 0`) and pre-reserves the exact vertex and triangle counts (`M*N` vertices, `2*M*N` triangles) to prevent any vector reallocations.
- **Lines 210–219**: Standard parametric torus equation for major angle $u \in [0, 2\pi)$ and minor cross-section angle $v \in [0, 2\pi)$:
  $$x = (R + r\cos v)\cos u, \quad y = (R + r\cos v)\sin u, \quad z = r + r\sin v$$
  Notice $\partial \mathbf{p}/\partial u \times \partial \mathbf{p}/\partial v$ points radially **outward** from the tube centerline!
- **Lines 221–234**: Periodic index lambda `idx(i, j)` wraps both `u` and `v` seamlessly via modulo `%`, so the closing seams reuse vertices `0` directly with zero duplicates and zero welding hash map required.
- **Lines 236–238**: Recomputes normals/bounds and returns `m`.

#### Lines 239–276: `make_tube` (Hollow Pipe)
```cpp
240: Mesh make_tube(float outer_radius, float inner_radius, float height, int segments) {
241:     outer_radius = std::max(0.5f, outer_radius);
242:     inner_radius = std::clamp(inner_radius, 0.1f, outer_radius - 0.1f);
243:     height = std::max(0.1f, height);
244:     segments = std::clamp(segments, 4, 256);
245:
246:     Mesh m;
247:     std::vector<uint32_t> ob(segments), ot(segments), ib(segments), it(segments);
248:
249:     for (int i = 0; i < segments; ++i) {
250:         float ang = kTwoPi * static_cast<float>(i) / static_cast<float>(segments);
251:         float c = std::cos(ang), s = std::sin(ang);
252:         ob[i] = m.add_vertex(outer_radius * c, outer_radius * s, 0.0f);
253:         ot[i] = m.add_vertex(outer_radius * c, outer_radius * s, height);
254:         ib[i] = m.add_vertex(inner_radius * c, inner_radius * s, 0.0f);
255:         it[i] = m.add_vertex(inner_radius * c, inner_radius * s, height);
256:     }
257:
258:     for (int i = 0; i < segments; ++i) {
259:         int next = (i + 1) % segments;
260:         // Outer wall (outward)
261:         m.add_triangle(ob[i], ob[next], ot[next]);
262:         m.add_triangle(ob[i], ot[next], ot[i]);
263:         // Inner wall (inward toward axis)
264:         m.add_triangle(ib[next], ib[i], it[i]);
265:         m.add_triangle(ib[next], it[i], it[next]);
266:         // Top annulus (+Z)
267:         m.add_triangle(it[i], ot[i], ot[next]);
268:         m.add_triangle(it[i], ot[next], it[next]);
269:         // Bottom annulus (-Z)
270:         m.add_triangle(ib[next], ob[next], ob[i]);
271:         m.add_triangle(ib[next], ob[i], ib[i]);
272:     }
273:
274:     m.recompute_normals_and_bounds();
275:     return m;
276: }
```
- **Lines 241–244**: Clamps `outer_radius >= 0.5f` and enforces a minimum wall thickness of `0.1f` mm (`inner_radius <= outer_radius - 0.1f`) so inner and outer walls never coincide.
- **Lines 246–256**: Builds four concentric rings of `segments` vertices each: **o**uter **b**ottom (`ob`), **o**uter **t**op (`ot`), **i**nner **b**ottom (`ib`), **i**nner **t**op (`it`).
- **Lines 258–272**: Emits 8 triangles (4 quads) per radial slice, forming a closed watertight hollow cylinder:
  - **Outer wall (lines 260–262)**: CCW from outside -> radial outward normal.
  - **Inner wall (lines 263–265)**: Reversed angular order (`next -> i`) -> normal points **inward** toward the Z-axis (out of the solid material and into the hollow bore!).
  - **Top annulus (lines 266–268)**: `(it[i], ot[i], ot[next])` -> `(radial out) × (tangential CCW) = +Z`.
  - **Bottom annulus (lines 269–271)**: `(ib[next], ob[next], ob[i])` -> `(radial out) × (tangential CW) = -Z`.
  Analytical volume equals $\pi (R_{\text{out}}^2 - R_{\text{in}}^2) h$, verified in `tests/test_core.cpp`.
- **Lines 274–276**: Recomputes normals/bounds and returns `m`.

#### Lines 277–282: `make_plate` and File Close
```cpp
278: Mesh make_plate(float width, float depth, float thickness, int segs_x, int segs_y) {
279:     return make_box(width, depth, std::max(0.2f, thickness), segs_x, segs_y, 1);
280: }
281:
282: } // namespace sandyr6
```
- **Lines 278–280**: Convenience wrapper over `make_box()` enforcing a minimum printable plate thickness of `0.2 mm` (one typical FDM layer / four 50 µm resin layers) and keeping `segs_z = 1` along the thin Z edge while subdividing the wide XY top/bottom surfaces by `segs_x × segs_y`.
- **Lines 281–282**: Blank line and closing brace of `namespace sandyr6`.


---

## v0.4 Addendum — Globally Monotonic `Mesh::revision` (`src/core/mesh.hpp`)

Starting in **v0.4**, `Mesh::revision` is no longer initialized to the constant `1` or incremented with `++revision`. Instead:

```cpp
uint64_t revision = next_revision();

static uint64_t next_revision() noexcept {
    static std::atomic<uint64_t> g_mesh_revision{1};
    return g_mesh_revision.fetch_add(1, std::memory_order_relaxed);
}

void mark_dirty() { revision = next_revision(); }
```

### Why This Matters
Previously, any operation that constructed a fresh local `Mesh` and move-assigned it into an existing `SceneObject` (`Scene::sync_support_mesh_for`, `planar_cut_mesh`, `radial_array_mesh`, `repair_mesh`) or restored an older Undo snapshot (`Scene::restore_snapshot` + `++revision`) could produce a `revision` value numerically identical to the `MeshGpuBuffer::revision` already cached on the GPU. `ViewportWidget::ensure_mesh_uploaded()` (and Android's `Gles3Viewport::ensure_mesh_uploaded()`) would then skip `glBufferData`, leaving stale geometry displayed on screen.

Allocating revisions from a single process-wide lock-free `std::atomic<uint64_t>` guarantees that **every newly constructed mesh and every `mark_dirty()` call receives a strictly unique token** (64-bit space never wraps in practical runtime), making GPU VBO synchronization 100% collision-free across both Desktop OpenGL 3.3 Core and Android OpenGL ES 3.2.
