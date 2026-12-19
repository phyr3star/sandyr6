# 01 — AVX 1.0 Math Kernels and DDR3 Memory Budget

This walkthrough covers the mathematical foundation, Sandy Bridge AVX 1.0 SIMD engine, and explicit Linux memory budget subsystem of **SandyR6 v0.3**:

1. `src/core/avx_math.hpp` (lines 1–211)
2. `src/core/avx_math.cpp` (lines 1–856)
3. `src/core/memory_budget.hpp` (lines 1–62)
4. `src/core/memory_budget.cpp` (lines 1–76)

Every line from line 1 to EOF of each file is explained in sequence, grounding each abstraction in C/systems fundamentals: pointer alignment, heap allocators, IEEE-754 floating point, Structure-of-Arrays (SoA) cache layout, x86-64 CPUID/XGETBV instructions, 256-bit AVX 1.0 intrinsics, atomic memory counters, and Linux `/proc` virtual files.

---

## 1. `src/core/avx_math.hpp` (Lines 1–211)

### Purpose
`avx_math.hpp` defines every foundational math and SIMD primitive in SandyR6:
- `AlignedAllocator<T, Alignment>` and `AlignedVector<T>`: 32-byte aligned dynamic arrays for AVX 256-bit memory transfers.
- `Vec3`: 3D single-precision floating-point vector with inline arithmetic, dot/cross products, and safe normalization.
- `Mat4`: 32-byte aligned, column-major 4×4 matrix matching OpenGL's memory convention.
- `AABB`, `Ray`, `RaycastHit`: spatial bounds and ray intersection types.
- `CpuInfo` & `detect_cpu_info()`: runtime x86-64 feature and brand string detection.
- `AvxMeshMetrics` and eight 8-wide Sandy Bridge AVX 1.0 kernels operating on Structure-of-Arrays (SoA) `float*` buffers.

### Relationships in SandyR6
- **Included directly by**:
  - `src/core/avx_math.cpp` (its own implementation)
  - `src/core/mesh.hpp` (uses `AlignedVector`, `Vec3`, `AABB`, `AvxMeshMetrics`)
  - `src/core/scene.hpp` (uses `Vec3`, `Mat4`, `AABB`, `Ray`, `RaycastHit`)
  - `src/core/slicer_cxdlpv4.hpp`, `src/core/supports.hpp`, `src/core/obj_io.hpp`
  - `src/ui/viewport.hpp` (camera matrices, picking rays, bounding-box overlays)
  - `tests/test_core.cpp` (unit tests and 65k-triangle AVX benchmarks)
- **Transitively included by**: every module that includes `core/mesh.hpp` (`primitives`, `stl_io`, `mesh_ops`, `csg`, `main_window`).

### Line-by-Line Walkthrough

#### Lines 1–12: Header Guard, Standard Headers, and Namespace
```cpp
1: #pragma once
2:
3: #include <cmath>
4: #include <cstddef>
5: #include <cstdint>
6: #include <cstdlib>
7: #include <limits>
8: #include <new>
9: #include <string>
10: #include <vector>
11:
12: namespace sandyr6 {
```
- **Line 1**: Non-standard but universally supported include guard preventing duplicate definitions when multiple headers include `avx_math.hpp`.
- **Line 2**: Blank separator.
- **Lines 3–10**: Standard C/C++ headers:
  - `<cmath>` (`std::sqrt`), `<cstddef>` (`std::size_t`), `<cstdint>` (`uint32_t`), `<cstdlib>` (`std::free`, plus POSIX `posix_memalign` on glibc), `<limits>` (`std::numeric_limits`), `<new>` (`std::bad_alloc`), `<string>` (`std::string`), `<vector>` (`std::vector`).
- **Lines 11–12**: Blank line and opening of the project namespace `sandyr6`.

#### Lines 13–59: `AlignedAllocator` and `AlignedVector`
```cpp
13:
14: // 32-byte aligned allocator for Sandy Bridge AVX 256-bit loads/stores
15: template <typename T, std::size_t Alignment = 32>
16: struct AlignedAllocator {
17:     using value_type = T;
18:
19:     constexpr AlignedAllocator() noexcept = default;
20:     template <typename U>
21:     constexpr AlignedAllocator(const AlignedAllocator<U, Alignment>&) noexcept {}
22:
23:     [[nodiscard]] T* allocate(std::size_t n) {
24:         if (n == 0) return nullptr;
25:         if (n > (std::numeric_limits<std::size_t>::max)() / sizeof(T)) {
26:             throw std::bad_alloc();
27:         }
28:         std::size_t bytes = n * sizeof(T);
29:         // Round up to multiple of Alignment as required by std::aligned_alloc
30:         std::size_t rem = bytes % Alignment;
31:         if (rem != 0) bytes += (Alignment - rem);
32:         void* ptr = nullptr;
33:         if (posix_memalign(&ptr, Alignment, bytes) != 0 || !ptr) {
34:             throw std::bad_alloc();
35:         }
36:         return static_cast<T*>(ptr);
37:     }
38:
39:     void deallocate(T* p, std::size_t) noexcept {
40:         std::free(p);
41:     }
42:
43:     template <typename U>
44:     struct rebind {
45:         using other = AlignedAllocator<U, Alignment>;
46:     };
47:
48:     template <typename U>
49:     bool operator==(const AlignedAllocator<U, Alignment>&) const noexcept {
50:         return true;
51:     }
52:     template <typename U>
53:     bool operator!=(const AlignedAllocator<U, Alignment>&) const noexcept {
54:         return false;
55:     }
56: };
57:
58: template <typename T>
59: using AlignedVector = std::vector<T, AlignedAllocator<T, 32>>;
```
- **C/Systems Concept — Memory Alignment**: A 256-bit AVX register (`__m256`) holds eight 32-bit `float`s = 32 bytes. Standard `malloc()` on 64-bit Linux only guarantees 16-byte alignment (`alignof(max_align_t)`). If a `float` buffer starts at an address ending in `0x10` instead of `0x00`/`0x20`, every 32-byte AVX load straddles a 32-byte boundary (and every second load splits across two 64-byte L1 cache lines on Sandy Bridge, incurring extra load-port cycles), and aligned instructions (`vmovaps` / `_mm256_load_ps`) would fault with `SIGSEGV`. Guaranteeing 32-byte base alignment keeps every 8-float chunk cache-line clean.
- **Lines 15–17**: Template allocator parameterized on element type `T` and byte alignment (default `32`). `using value_type = T;` is required by `std::allocator_traits`.
- **Lines 19–21**: Default constructor and converting copy constructor (`AlignedAllocator<U>` -> `AlignedAllocator<T>`), required when STL containers rebind the allocator to internal node/pointer types.
- **Lines 23–37 (`allocate`)**:
  - `[[nodiscard]]` warns if the caller leaks the returned pointer.
  - **Line 24**: Zero-element allocation returns `nullptr` cleanly without hitting the OS allocator.
  - **Lines 25–27**: Integer overflow check! Before computing `n * sizeof(T)`, verifies `n <= SIZE_MAX / sizeof(T)`. (Parentheses around `(std::numeric_limits<...>::max)` guard against any legacy `max` macro.) If overflowing, throws `std::bad_alloc` as mandated by the C++ Allocator specification.
  - **Lines 28–31**: Computes byte size and rounds it up to a multiple of `Alignment` (32 bytes).
  - **Lines 32–35**: Calls POSIX `posix_memalign(&ptr, Alignment, bytes)`, which places a pointer aligned to a power-of-two multiple of `sizeof(void*)` into `ptr` and returns `0` on success. On failure, throws `std::bad_alloc()`.
  - **Line 36**: Casts `void*` to `T*` (raw uninitialized storage — `std::vector` constructs elements in place via placement `new`).
- **Lines 39–41 (`deallocate`)**: POSIX guarantees pointers returned by `posix_memalign` are freed with standard `std::free(p)`. `noexcept` guarantees deallocation never throws during stack unwinding.
- **Lines 43–46 (`rebind`)**: Explicit rebind boilerplate for full compatibility with pre-C++20 allocator traits.
- **Lines 48–55 (`operator==`, `operator!=`)**: Because `AlignedAllocator` holds zero state (all allocations come from the global `posix_memalign` heap), any two instances can freely deallocate each other's memory — so `==` always returns `true` and `!=` returns `false` (enabling O(1) `std::vector` move assignment/swap).
- **Lines 58–59**: Convenience alias `AlignedVector<T>` used for all 12 SoA arrays inside `Mesh` (`src/core/mesh.hpp` lines 29–32) and temporary buffers in `stl_io.cpp`, `obj_io.cpp`, `csg.cpp`, `supports.cpp`, and `slicer_cxdlpv4.cpp`.

#### Lines 60–91: `Vec3` 3D Vector Struct
```cpp
60:
61: struct Vec3 {
62:     float x = 0.0f;
63:     float y = 0.0f;
64:     float z = 0.0f;
65:
66:     constexpr Vec3() = default;
67:     constexpr Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
68:
69:     Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
70:     Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
71:     Vec3 operator-() const { return {-x, -y, -z}; }
72:     Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
73:     Vec3 operator/(float s) const { return {x / s, y / s, z / s}; }
74:     Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
75:     Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
76:     Vec3& operator*=(float s) { x *= s; y *= s; z *= s; return *this; }
77:
78:     float dot(const Vec3& o) const { return x * o.x + y * o.y + z * o.z; }
79:     Vec3 cross(const Vec3& o) const {
80:         return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x};
81:     }
82:     float length_sq() const { return x * x + y * y + z * z; }
83:     float length() const { return std::sqrt(length_sq()); }
84:     Vec3 normalized() const {
85:         float len = length();
86:         if (len > 1e-12f) return *this / len;
87:         return {0.0f, 0.0f, 1.0f};
88:     }
89: };
90:
91: inline Vec3 operator*(float s, const Vec3& v) { return v * s; }
```
- **Lines 61–64**: Compact 12-byte struct (`3 × 4-byte IEEE-754 float`, zero padding) with zero-initialized members. Used for scalar geometry operations (camera, ray origin/direction, transforms, per-triangle fallback). Bulk mesh storage uses SoA `AlignedVector<float>` instead of `std::vector<Vec3>` so AVX can load 8 contiguous `x` values without strided gather.
- **Lines 66–67**: `constexpr` default and component-wise constructors so `Vec3` constants can be evaluated at compile time.
- **Lines 69–76**: Standard vector algebra operators (`+`, `-`, unary `-`, scalar `*`/`/`, compound `+=`, `-=`, `*=`). All defined inline inside the struct so the compiler optimizes them into scalar `xmm` register operations with zero call overhead.
- **Line 78 (`dot`)**: Inner product $\mathbf{a} \cdot \mathbf{b} = a_x b_x + a_y b_y + a_z b_z = \|\mathbf{a}\|\|\mathbf{b}\|\cos\theta$.
- **Lines 79–81 (`cross`)**: Right-handed cross product $\mathbf{a} \times \mathbf{b} = (a_y b_z - a_z b_y,\; a_z b_x - a_x b_z,\; a_x b_y - a_y b_x)$. Its magnitude equals the parallelogram area spanned by $\mathbf{a}$ and $\mathbf{b}$ (twice the triangle area), and its direction follows the right-hand rule (matching CCW outward winding in SandyR6's Z-up coordinate system).
- **Lines 82–83 (`length_sq`, `length`)**: Squared Euclidean norm $\|\mathbf{v}\|^2$ (cheaper for comparisons and threshold tests because it avoids `sqrtss`) and Euclidean norm $\|\mathbf{v}\|$.
- **Lines 84–88 (`normalized`)**: Divides by `len` only when `len > 1e-12f` to prevent `NaN`/`Inf` from dividing by zero on degenerate vectors; falls back to `+Z` unit vector `{0, 0, 1}` (SandyR6's universal fallback normal).
- **Line 91**: Free commutative left-multiplication `scalar * Vec3` delegating to `Vec3::operator*(float)`.

#### Lines 92–119: `Mat4` Column-Major 4×4 Matrix Declaration
```cpp
92:
93: // Column-major 4x4 matrix (OpenGL convention: m[col*4 + row])
94: struct alignas(32) Mat4 {
95:     float m[16] = {
96:         1, 0, 0, 0,
97:         0, 1, 0, 0,
98:         0, 0, 1, 0,
99:         0, 0, 0, 1
100:     };
101:
102:     static Mat4 identity();
103:     static Mat4 translation(const Vec3& t);
104:     static Mat4 scale(const Vec3& s);
105:     static Mat4 rotation_x(float radians);
106:     static Mat4 rotation_y(float radians);
107:     static Mat4 rotation_z(float radians);
108:     static Mat4 from_trs(const Vec3& pos, const Vec3& euler_deg, const Vec3& scl);
109:     static Mat4 perspective(float fov_y_rad, float aspect, float z_near, float z_far);
110:     static Mat4 ortho(float left, float right, float bottom, float top, float z_near, float z_far);
111:     static Mat4 look_at(const Vec3& eye, const Vec3& target, const Vec3& up);
112:
113:     Mat4 operator*(const Mat4& rhs) const;
114:     Vec3 transform_point(const Vec3& p) const;
115:     Vec3 transform_dir(const Vec3& d) const;
116:     Mat4 inverted(bool* ok = nullptr) const;
117:     Mat4 transposed() const;
118:     float determinant_3x3() const;
119: };
```
- **Lines 93–100**: `struct alignas(32) Mat4` forces 32-byte alignment on a `16 × 4 = 64`-byte array (exactly one x86-64 cache line). Default-initialized to the 4×4 identity matrix.
  - **Memory layout (Column-Major)**: Column `c` occupies indices `[c*4 + 0 .. c*4 + 3]`:
    $$\begin{bmatrix} m[0] & m[4] & m[8] & m[12] \\ m[1] & m[5] & m[9] & m[13] \\ m[2] & m[6] & m[10] & m[14] \\ m[3] & m[7] & m[11] & m[15] \end{bmatrix}$$
    Because OpenGL `glUniformMatrix4fv(..., GL_FALSE, mat.m)` expects column-major floats, `ViewportWidget` uploads `mat.m` directly to GLSL shaders with zero transposing.
- **Lines 102–118**: Declarations for factory constructors (`identity`, `translation`, `scale`, `rotation_x/y/z`, `from_trs`, `perspective`, `ortho`, `look_at`) and operations (`operator*`, `transform_point`, `transform_dir`, `inverted`, `transposed`, `determinant_3x3`), implemented in `src/core/avx_math.cpp` lines 60–262.

#### Lines 120–137: `AABB` (Axis-Aligned Bounding Box)
```cpp
120:
121: struct AABB {
122:     Vec3 min_pt{std::numeric_limits<float>::max(),
123:                 std::numeric_limits<float>::max(),
124:                 std::numeric_limits<float>::max()};
125:     Vec3 max_pt{std::numeric_limits<float>::lowest(),
126:                 std::numeric_limits<float>::lowest(),
127:                 std::numeric_limits<float>::lowest()};
128:
129:     bool valid() const {
130:         return min_pt.x <= max_pt.x && min_pt.y <= max_pt.y && min_pt.z <= max_pt.z;
131:     }
132:     Vec3 size() const { return valid() ? (max_pt - min_pt) : Vec3{0, 0, 0}; }
133:     Vec3 center() const { return valid() ? (min_pt + max_pt) * 0.5f : Vec3{0, 0, 0}; }
134:     void expand(const Vec3& p);
135:     void expand(const AABB& other);
136:     bool intersect_ray(const Vec3& orig, const Vec3& inv_dir, float t_max) const;
137: };
```
- **Lines 121–127**: An empty `AABB` starts intentionally **inverted**: `min_pt = (+FLT_MAX, +FLT_MAX, +FLT_MAX)` and `max_pt = (-FLT_MAX, -FLT_MAX, -FLT_MAX)`. (Note: `lowest()` is `-FLT_MAX ≈ -3.4e38`, whereas `min()` for floats is the smallest *positive* normal `1.17e-38` — a classic C++ pitfall avoided here!) Expanding with the very first point immediately sets both `min_pt` and `max_pt` to that point.
- **Lines 129–133**: Inline queries: `valid()` returns `false` for an empty inverted box; `size()` returns bounding extents `(dx, dy, dz)` in mm; `center()` returns the midpoint.
- **Lines 134–136**: Out-of-line methods defined in `src/core/avx_math.cpp` lines 266–299.

#### Lines 138–161: `Ray`, `RaycastHit`, and `CpuInfo`
```cpp
138:
139: struct Ray {
140:     Vec3 origin;
141:     Vec3 dir; // unit length
142: };
143:
144: struct RaycastHit {
145:     bool hit = false;
146:     float t = std::numeric_limits<float>::max();
147:     uint32_t triangle_index = 0;
148:     Vec3 point{};
149:     Vec3 normal{};
150: };
151:
152: struct CpuInfo {
153:     std::string brand;
154:     bool has_avx = false;
155:     bool has_avx2 = false;
156:     bool has_fma = false;
157:     bool has_sse42 = false;
158:     int logical_cores = 1;
159: };
160:
161: CpuInfo detect_cpu_info();
```
- **Lines 139–142 (`Ray`)**: Parametric half-line $\mathbf{R}(t) = \text{origin} + t \cdot \text{dir}$ for $t > 0$, where `dir` is expected to be unit-length so `t` measures real Euclidean distance in millimeters.
- **Lines 144–150 (`RaycastHit`)**: Result record for `avx_raycast_mesh()` and `Scene::pick()` (`src/core/scene.cpp`), storing whether a hit occurred, the closest distance `t`, the winning triangle index, 3D hit coordinates `point`, and outward unit `normal`.
- **Lines 152–161 (`CpuInfo`, `detect_cpu_info`)**: Hardware capabilities snapshot queried once by `MainWindow` (to display `"AVX 1.0 (Sandy Bridge)"` vs `"Scalar Fallback"` in the status bar) and by `tests/test_core.cpp`.

#### Lines 162–211: AVX 1.0 Kernel Declarations and Namespace Close
```cpp
162:
163: // --- Intel AVX 1.0 (Sandy Bridge) Kernels ---
164:
165: // 8-wide AVX in-place 4x4 matrix transform on SoA float arrays
166: void avx_transform_points(float* x, float* y, float* z, std::size_t count, const Mat4& mat);
167:
168: // 8-wide AVX out-of-place 4x4 matrix transform
169: void avx_transform_points_copy(const float* sx, const float* sy, const float* sz,
170:                                float* dx, float* dy, float* dz,
171:                                std::size_t count, const Mat4& mat);
172:
173: // 8-wide AVX AABB computation
174: AABB avx_compute_aabb(const float* x, const float* y, const float* z, std::size_t count);
175:
176: // 8-wide AVX face normals, surface area (mm^2), signed volume (mm^3), and degenerate count
177: struct AvxMeshMetrics {
178:     double surface_area_mm2 = 0.0;
179:     double signed_volume_mm3 = 0.0;
180:     std::size_t degenerate_triangles = 0;
181: };
182:
183: AvxMeshMetrics avx_compute_face_normals_and_metrics(
184:     const float* vx, const float* vy, const float* vz,
185:     const uint32_t* i0, const uint32_t* i1, const uint32_t* i2,
186:     std::size_t tri_count,
187:     float* out_nx, float* out_ny, float* out_nz);
188:
189: // 8-wide AVX Möller–Trumbore ray-triangle intersection over indexed SoA mesh
190: RaycastHit avx_raycast_mesh(
191:     const float* vx, const float* vy, const float* vz,
192:     const uint32_t* i0, const uint32_t* i1, const uint32_t* i2,
193:     std::size_t tri_count,
194:     const Ray& ray,
195:     float max_t = std::numeric_limits<float>::max());
196:
197: // 8-wide AVX linear taper modifier along axis (0=X, 1=Y, 2=Z)
198: void avx_taper_vertices(float* x, float* y, float* z, std::size_t count,
199:                         int axis, float min_coord, float max_coord, float factor);
200:
201: // 8-wide AVX offset vertices along normals: p += n * distance
202: void avx_offset_along_normals(float* x, float* y, float* z,
203:                               const float* nx, const float* ny, const float* nz,
204:                               std::size_t count, float distance);
205:
206: // 8-wide AVX blend/lerp vertices: dst = dst * (1 - lambda) + target * lambda
207: void avx_lerp_vertices(float* x, float* y, float* z,
208:                        const float* tx, const float* ty, const float* tz,
209:                        std::size_t count, float lambda);
210:
211: } // namespace sandyr6
```
- **Lines 165–171**: In-place and out-of-place 4×4 affine point transforms taking raw SoA pointers (`x`, `y`, `z`) so any `AlignedVector<float>` or stack array can be passed with zero C++ container coupling.
- **Lines 173–174**: 8-wide bounding box scan.
- **Lines 176–187**: `AvxMeshMetrics` (using 64-bit `double` accumulators to prevent precision drift across hundreds of thousands of triangles) and `avx_compute_face_normals_and_metrics()`, which optionally skips writing face normals if `out_nx`/`out_ny`/`out_nz` are `nullptr`.
- **Lines 189–195**: 8-wide Möller–Trumbore raycast over an indexed SoA mesh with optional upper bound `max_t`.
- **Lines 197–209**: Three vectorized vertex-deformation kernels (`avx_taper_vertices`, `avx_offset_along_normals`, `avx_lerp_vertices`) powering modifiers in `src/core/mesh_ops.cpp`.
- **Lines 210–211**: Blank line and closing brace of `namespace sandyr6`.

---

## 2. `src/core/avx_math.cpp` (Lines 1–856)

### Purpose
Implements every non-inline method declared in `avx_math.hpp`: horizontal AVX reduction helpers, `Mat4` algebra and 4×4 inversion, `AABB` expansion and slab ray-box test, x86-64 CPUID/XGETBV inspection, and all eight AVX 1.0 SIMD kernels (each paired with a scalar remainder loop and a portable non-AVX fallback).

### Relationships in SandyR6
- **Calls**: `<immintrin.h>` (AVX 1.0 & SSE intrinsics), `<cpuid.h>` (`__get_cpuid*`), OpenMP runtime (when `SANDYR6_HAS_OPENMP` is set), `std::thread::hardware_concurrency()`.
- **Called by**:
  - `Mesh::recompute_normals_and_bounds()` (`src/core/mesh.cpp`): `avx_compute_aabb`, `avx_compute_face_normals_and_metrics`.
  - `src/core/stl_io.cpp` & `src/core/obj_io.cpp`: `avx_transform_points_copy`, `avx_compute_face_normals_and_metrics` (exporting world-transformed meshes).
  - `src/core/mesh_ops.cpp`: `avx_transform_points`, `avx_transform_points_copy`, `avx_compute_aabb`, `avx_taper_vertices`, `avx_offset_along_normals`, `avx_lerp_vertices`.
  - `src/core/csg.cpp`: `avx_transform_points_copy`.
  - `src/core/scene.cpp`: `avx_raycast_mesh`, `AABB::intersect_ray`, `Mat4::from_trs`, `Mat4::inverted`.
  - `src/core/supports.cpp`: `avx_raycast_mesh`, `avx_transform_points_copy`, `avx_compute_face_normals_and_metrics`.
  - `src/core/slicer_cxdlpv4.cpp`: `avx_transform_points_copy`, `avx_compute_aabb`.
  - `src/ui/viewport.cpp`: `Mat4::look_at`, `Mat4::perspective`, `Mat4::ortho`, `Mat4::inverted`, `Mat4::transposed`, `Mat4::operator*`, `Mat4::transform_point`.
  - `src/ui/main_window.cpp`: `detect_cpu_info()`.
  - `tests/test_core.cpp`: direct unit tests and timing benchmarks.

### Line-by-Line Walkthrough

#### Lines 1–18: Includes and Platform Intrinsics
```cpp
1: #include "core/avx_math.hpp"
2:
3: #include <algorithm>
4: #include <array>
5: #include <cmath>
6: #include <cstring>
7: #include <thread>
8:
9: #if defined(__x86_64__) || defined(_M_X64)
10: #include <cpuid.h>
11: #include <immintrin.h>
12: #endif
13:
14: #ifdef SANDYR6_HAS_OPENMP
15: #include <omp.h>
16: #endif
17:
18: namespace sandyr6 {
```
- **Lines 1–7**: Includes matching header plus `<algorithm>` (`std::min`, `std::max`), `<array>`, `<cmath>`, `<cstring>` (`std::memset`, `std::memcpy`), and `<thread>` (`hardware_concurrency`).
- **Lines 9–12**: On 64-bit x86 (`__x86_64__` on GCC/Clang, `_M_X64` on MSVC), pulls in `<cpuid.h>` (GCC wrapper macros for the `CPUID` instruction) and `<immintrin.h>` (Intel's unified SSE/AVX intrinsic header defining `__m128`, `__m256`, and `_mm256_*` functions).
- **Lines 14–16**: Pulls in `<omp.h>` only when CMake defined `SANDYR6_HAS_OPENMP=1`.
- **Lines 17–18**: Blank line and namespace open.

#### Lines 19–56: Anonymous Namespace — Constants and AVX Horizontal Reductions
```cpp
19:
20: namespace {
21: constexpr float kPi = 3.14159265358979323846f;
22: constexpr float kDegToRad = kPi / 180.0f;
23:
24: #if defined(__AVX__)
25: inline float hmin256_ps(__m256 v) {
26:     __m128 lo = _mm256_castps256_ps128(v);
27:     __m128 hi = _mm256_extractf128_ps(v, 1);
28:     __m128 m = _mm_min_ps(lo, hi);
29:     __m128 shuf = _mm_movehl_ps(m, m);
30:     m = _mm_min_ps(m, shuf);
31:     shuf = _mm_shuffle_ps(m, m, 0x55);
32:     m = _mm_min_ss(m, shuf);
33:     return _mm_cvtss_f32(m);
34: }
35:
36: inline float hmax256_ps(__m256 v) {
37:     __m128 lo = _mm256_castps256_ps128(v);
38:     __m128 hi = _mm256_extractf128_ps(v, 1);
39:     __m128 m = _mm_max_ps(lo, hi);
40:     __m128 shuf = _mm_movehl_ps(m, m);
41:     m = _mm_max_ps(m, shuf);
42:     shuf = _mm_shuffle_ps(m, m, 0x55);
43:     m = _mm_max_ss(m, shuf);
44:     return _mm_cvtss_f32(m);
45: }
46:
47: inline double hsum256_ps_to_double(__m256 v) {
48:     alignas(32) float tmp[8];
49:     _mm256_store_ps(tmp, v);
50:     return static_cast<double>(tmp[0]) + static_cast<double>(tmp[1]) +
51:            static_cast<double>(tmp[2]) + static_cast<double>(tmp[3]) +
52:            static_cast<double>(tmp[4]) + static_cast<double>(tmp[5]) +
53:            static_cast<double>(tmp[6]) + static_cast<double>(tmp[7]);
54: }
55: #endif
56: } // namespace
```
- **Lines 20–22**: Internal linkage (equivalent to C's `static`) for $\pi$ and $\pi / 180$ conversion constants.
- **Lines 24–34 (`hmin256_ps`)**: Reduces 8 floats `[v0, v1, v2, v3, v4, v5, v6, v7]` in a single 256-bit `ymm` register down to their scalar minimum in $\log_2 8 = 3$ SIMD steps:
  - **Line 26**: `_mm256_castps256_ps128(v)` is a **zero-instruction** register alias extracting the lower 128 bits `[v0, v1, v2, v3]` (`xmm` is the lower half of `ymm`).
  - **Line 27**: `_mm256_extractf128_ps(v, 1)` (`vextractf128`) extracts the upper 128-bit lane `[v4, v5, v6, v7]`.
  - **Line 28**: `_mm_min_ps(lo, hi)` produces `[min(0,4), min(1,5), min(2,6), min(3,7)]` (8 -> 4 lanes).
  - **Line 29**: `_mm_movehl_ps(m, m)` copies the upper two floats into the lower two slots: `[m2, m3, m2, m3]`.
  - **Line 30**: `_mm_min_ps(m, shuf)` yields `[min(0,4,2,6), min(1,5,3,7), ...]` (4 -> 2 lanes).
  - **Line 31**: `_mm_shuffle_ps(m, m, 0x55)` broadcasts lane 1 (`0x55 = 0b01_01_01_01`) into lane 0.
  - **Line 32**: `_mm_min_ss(m, shuf)` compares scalar lane 0 against lane 1 (2 -> 1 scalar).
  - **Line 33**: `_mm_cvtss_f32(m)` extracts lane 0 as a C `float`.
- **Lines 36–45 (`hmax256_ps`)**: Identical 3-step tree reduction using `_mm_max_ps` / `_mm_max_ss` for the maximum of 8 floats.
- **Lines 47–54 (`hsum256_ps_to_double`)**: Stores the 8 floats via aligned `vmovaps` (`_mm256_store_ps`) into a 32-byte aligned stack array `tmp[8]` (residing in L1 store-forwarding buffers), widens each lane to IEEE-754 64-bit `double`, and sums them. Widening *before* summing is intentional: signed volume calculations cancel positive and negative tetrahedra, and 32-bit `float` only has 24 bits of mantissa (~7 decimal digits), which loses accuracy on large meshes; 64-bit `double` provides 53 bits (~15–17 digits).
- **Lines 55–56**: Closes `#if defined(__AVX__)` and anonymous namespace.

#### Lines 57–112: `Mat4` Basic Affine Constructors (`identity`, `translation`, `scale`, `rotation_*`, `from_trs`)
```cpp
57:
58: // --- Mat4 implementation ---
59:
60: Mat4 Mat4::identity() {
61:     return Mat4{};
62: }
63:
64: Mat4 Mat4::translation(const Vec3& t) {
65:     Mat4 r;
66:     r.m[12] = t.x;
67:     r.m[13] = t.y;
68:     r.m[14] = t.z;
69:     return r;
70: }
71:
72: Mat4 Mat4::scale(const Vec3& s) {
73:     Mat4 r;
74:     r.m[0] = s.x;
75:     r.m[5] = s.y;
76:     r.m[10] = s.z;
77:     return r;
78: }
79:
80: Mat4 Mat4::rotation_x(float radians) {
81:     Mat4 r;
82:     float c = std::cos(radians), s = std::sin(radians);
83:     r.m[5] = c;  r.m[9] = -s;
84:     r.m[6] = s;  r.m[10] = c;
85:     return r;
86: }
87:
88: Mat4 Mat4::rotation_y(float radians) {
89:     Mat4 r;
90:     float c = std::cos(radians), s = std::sin(radians);
91:     r.m[0] = c;  r.m[8] = s;
92:     r.m[2] = -s; r.m[10] = c;
93:     return r;
94: }
95:
96: Mat4 Mat4::rotation_z(float radians) {
97:     Mat4 r;
98:     float c = std::cos(radians), s = std::sin(radians);
99:     r.m[0] = c;  r.m[4] = -s;
100:     r.m[1] = s;  r.m[5] = c;
101:     return r;
102: }
103:
104: Mat4 Mat4::from_trs(const Vec3& pos, const Vec3& euler_deg, const Vec3& scl) {
105:     Mat4 T = translation(pos);
106:     Mat4 Rz = rotation_z(euler_deg.z * kDegToRad);
107:     Mat4 Ry = rotation_y(euler_deg.y * kDegToRad);
108:     Mat4 Rx = rotation_x(euler_deg.x * kDegToRad);
109:     Mat4 S = scale(scl);
110:     return T * Rz * Ry * Rx * S;
111: }
```
- **Lines 60–62**: Returns default-constructed `Mat4`, which is already the identity matrix.
- **Lines 64–70 (`translation`)**: Places `(t.x, t.y, t.z)` into column 3 (`m[12..14]`), so multiplying column vector $(x, y, z, 1)^T$ adds `t`.
- **Lines 72–78 (`scale`)**: Sets diagonal entries `(m[0], m[5], m[10])` to `(s.x, s.y, s.z)`.
- **Lines 80–102 (`rotation_x`, `rotation_y`, `rotation_z`)**: Right-handed counterclockwise rotation matrices around the X, Y, and Z axes. Notice how column-major indexing maps `(col, row)` -> `col*4 + row`:
  - `rotation_x`: $y' = c y - s z$ (`m[5]=c, m[9]=-s`), $z' = s y + c z$ (`m[6]=s, m[10]=c`).
  - `rotation_y`: $x' = c x + s z$ (`m[0]=c, m[8]=s`), $z' = -s x + c z$ (`m[2]=-s, m[10]=c`).
  - `rotation_z`: $x' = c x - s y$ (`m[0]=c, m[4]=-s`), $y' = s x + c y$ (`m[1]=s, m[5]=c`).
- **Lines 104–111 (`from_trs`)**: Builds a scene object's local-to-world matrix $M = T \cdot R_z \cdot R_y \cdot R_x \cdot S$. Reading right-to-left on a column vector $\mathbf{p}$: first scale (`S`), then rotate around X, then Y, then Z (extrinsic XYZ / intrinsic ZYX Euler angles, converted from degrees to radians via `kDegToRad`), then translate (`T`).

#### Lines 113–150: Camera Projection & View Matrices (`perspective`, `ortho`, `look_at`)
```cpp
113: Mat4 Mat4::perspective(float fov_y_rad, float aspect, float z_near, float z_far) {
114:     Mat4 r{};
115:     std::memset(r.m, 0, sizeof(r.m));
116:     float f = 1.0f / std::tan(fov_y_rad * 0.5f);
117:     r.m[0] = f / std::max(aspect, 1e-4f);
118:     r.m[5] = f;
119:     r.m[10] = (z_far + z_near) / (z_near - z_far);
120:     r.m[11] = -1.0f;
121:     r.m[14] = (2.0f * z_far * z_near) / (z_near - z_far);
122:     return r;
123: }
124:
125: Mat4 Mat4::ortho(float left, float right, float bottom, float top, float z_near, float z_far) {
126:     Mat4 r{};
127:     std::memset(r.m, 0, sizeof(r.m));
128:     r.m[0] = 2.0f / (right - left);
129:     r.m[5] = 2.0f / (top - bottom);
130:     r.m[10] = -2.0f / (z_far - z_near);
131:     r.m[12] = -(right + left) / (right - left);
132:     r.m[13] = -(top + bottom) / (top - bottom);
133:     r.m[14] = -(z_far + z_near) / (z_far - z_near);
134:     r.m[15] = 1.0f;
135:     return r;
136: }
137:
138: Mat4 Mat4::look_at(const Vec3& eye, const Vec3& target, const Vec3& up) {
139:     Vec3 f = (target - eye).normalized();
140:     Vec3 s = f.cross(up).normalized();
141:     Vec3 u = s.cross(f);
142:
143:     Mat4 r;
144:     r.m[0] = s.x;  r.m[4] = s.y;  r.m[8]  = s.z;  r.m[12] = -s.dot(eye);
145:     r.m[1] = u.x;  r.m[5] = u.y;  r.m[9]  = u.z;  r.m[13] = -u.dot(eye);
146:     r.m[2] = -f.x; r.m[6] = -f.y; r.m[10] = -f.z; r.m[14] = f.dot(eye);
147:     r.m[3] = 0.0f; r.m[7] = 0.0f; r.m[11] = 0.0f; r.m[15] = 1.0f;
148:     return r;
149: }
```
- **Lines 113–123 (`perspective`)**: Standard right-handed OpenGL symmetric frustum mapping eye-space $z \in [-z_{\text{near}}, -z_{\text{far}}]$ to OpenGL NDC $z_{\text{ndc}} \in [-1, +1]$:
  - **Line 115**: Clears the default identity diagonal to zeros (crucial because `m[15]` must be `0`, not `1`, in perspective projection!).
  - **Lines 116–118**: Focal length $f = \cot(\text{fov}_y / 2)$, scaled horizontally by $1/\text{aspect}$ (clamped at `1e-4f` to prevent division by zero if a window is minimized to 0 height).
  - **Lines 119–121**: `m[11] = -1.0f` copies $-z_{\text{eye}}$ into $w_{\text{clip}}$ so the GPU's perspective divide $(x/w, y/w, z/w)$ shrinks distant geometry proportionally to distance; `m[10]` and `m[14]` map $-z_{\text{near}} \mapsto -1$ and $-z_{\text{far}} \mapsto +1$.
- **Lines 125–136 (`ortho`)**: Right-handed orthographic projection mapping the axis-aligned box `[left, right] × [bottom, top] × [-z_near, -z_far]` linearly into the OpenGL NDC cube `[-1, 1]^3` with `m[15] = 1.0f` (no perspective foreshortening — used when the user toggles Orthographic CAD mode in `ViewportWidget`).
- **Lines 138–149 (`look_at`)**: Builds a right-handed view (world-to-camera) matrix:
  - **Lines 139–141**: Gram–Schmidt orthonormal basis: forward `f` (pointing from `eye` toward `target`), right `s = normalize(f × up)`, and orthogonalized camera-up `u = s × f`.
  - **Lines 143–148**: Places `[s; u; -f]` as the rows of the 3×3 rotation (the transpose/inverse of the camera orientation, with `-f` because OpenGL cameras look down `-Z`), and `(-s·eye, -u·eye, +f·eye)` in column 3 (translating `-eye` into the rotated camera basis).

#### Lines 151–197: Multiplication, Point/Direction Transform, Transpose, and 3×3 Determinant
```cpp
151: Mat4 Mat4::operator*(const Mat4& rhs) const {
152:     Mat4 r{};
153:     for (int col = 0; col < 4; ++col) {
154:         for (int row = 0; row < 4; ++row) {
155:             r.m[col * 4 + row] =
156:                 m[0 * 4 + row] * rhs.m[col * 4 + 0] +
157:                 m[1 * 4 + row] * rhs.m[col * 4 + 1] +
158:                 m[2 * 4 + row] * rhs.m[col * 4 + 2] +
159:                 m[3 * 4 + row] * rhs.m[col * 4 + 3];
160:         }
161:     }
162:     return r;
163: }
164:
165: Vec3 Mat4::transform_point(const Vec3& p) const {
166:     float x = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12];
167:     float y = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
168:     float z = m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14];
169:     float w = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
170:     if (std::fabs(w) > 1e-12f && std::fabs(w - 1.0f) > 1e-6f) {
171:         return {x / w, y / w, z / w};
172:     }
173:     return {x, y, z};
174: }
175:
176: Vec3 Mat4::transform_dir(const Vec3& d) const {
177:     return {
178:         m[0] * d.x + m[4] * d.y + m[8] * d.z,
179:         m[1] * d.x + m[5] * d.y + m[9] * d.z,
180:         m[2] * d.x + m[6] * d.y + m[10] * d.z
181:     };
182: }
183:
184: Mat4 Mat4::transposed() const {
185:     Mat4 r;
186:     for (int c = 0; c < 4; ++c)
187:         for (int row = 0; row < 4; ++row)
188:             r.m[c * 4 + row] = m[row * 4 + c];
189:     return r;
190: }
191:
192: float Mat4::determinant_3x3() const {
193:     return m[0] * (m[5] * m[10] - m[9] * m[6]) -
194:            m[4] * (m[1] * m[10] - m[9] * m[2]) +
195:            m[8] * (m[1] * m[6] - m[5] * m[2]);
196: }
```
- **Lines 151–163 (`operator*`)**: Standard 4×4 matrix product $(A B)_{r,c} = \sum_{k=0}^{3} A_{r,k} B_{k,c}$ indexed in column-major order (`k * 4 + row` and `col * 4 + k`). With `-O3`, GCC fully unrolls these fixed 4×4 loops.
- **Lines 165–174 (`transform_point`)**: Multiplies homogeneous point $(p_x, p_y, p_z, 1)^T$. For affine matrices ($w = 1$), skips the division completely (fast path at line 173); for projective matrices (such as unprojecting NDC mouse coordinates through `(proj * view).inverted()` in `ViewportWidget::screen_to_ray()`), performs perspective division $(x/w, y/w, z/w)$ when $|w| > 10^{-12}$ and $|w - 1| > 10^{-6}$.
- **Lines 176–182 (`transform_dir`)**: Multiplies homogeneous direction vector $(d_x, d_y, d_z, 0)^T$ using only the upper-left 3×3 linear block (translation column `m[12..14]` is omitted because directions have no position).
- **Lines 184–190 (`transposed`)**: Swaps `row` and `col` entries. Used in `ViewportWidget` (`model.inverted().transposed()`) to construct the normal matrix so non-uniform scaling keeps surface normals perpendicular to faces.
- **Lines 192–196 (`determinant_3x3`)**: Cofactor expansion of the upper-left 3×3 block along row 0. A negative determinant means the transform contains a mirror/reflection (negative odd scale), which flips triangle winding order — callers like `mesh_ops.cpp` check `determinant_3x3() < 0` and swap `i1`/`i2` to preserve outward normals!

#### Lines 198–263: `Mat4::inverted` (Full 4×4 Cofactor / Adjugate Inversion)
```cpp
198: Mat4 Mat4::inverted(bool* ok) const {
199:     float inv[16];
200:     inv[0] = m[5]  * m[10] * m[15] - m[5]  * m[11] * m[14] -
201:              m[9]  * m[6]  * m[15] + m[9]  * m[7]  * m[14] +
202:              m[13] * m[6]  * m[11] - m[13] * m[7]  * m[10];
...
250:               m[8] * m[1] * m[6]  - m[8] * m[2] * m[5];
251:
252:     float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
253:     if (std::fabs(det) < 1e-12f) {
254:         if (ok) *ok = false;
255:         return identity();
256:     }
257:     if (ok) *ok = true;
258:     float inv_det = 1.0f / det;
259:     Mat4 out;
260:     for (int i = 0; i < 16; ++i) out.m[i] = inv[i] * inv_det;
261:     return out;
262: }
```
- **Lines 198–250**: Classical closed-form 4×4 matrix inversion via the **adjugate matrix** ($\text{adj}(M) = C^T$, the transpose of the 16 signed 3×3 cofactor determinants, matching GLU's `gluInvertMatrix` formula):
  - **Lines 200–211**: Row 0 of `adj(M)` (`inv[0], inv[4], inv[8], inv[12]`) — the four cofactors of column 0 (`m[0..3]`).
  - **Lines 213–224**: Row 1 of `adj(M)` (`inv[1], inv[5], inv[9], inv[13]`) — cofactors of column 1.
  - **Lines 226–237**: Row 2 of `adj(M)` (`inv[2], inv[6], inv[10], inv[14]`) — cofactors of column 2.
  - **Lines 239–250**: Row 3 of `adj(M)` (`inv[3], inv[7], inv[11], inv[15]`) — cofactors of column 3.
  This handles *arbitrary* invertible 4×4 matrices — including non-uniform scales, shears, and perspective projection matrices — without branching or pivoting.
- **Line 252**: Computes the 4×4 determinant $\det(M) = \sum_{r=0}^3 m[r] \cdot C_{r,0}$ by reusing the four already-computed cofactors `inv[0], inv[4], inv[8], inv[12]`.
- **Lines 253–256**: Singular-matrix guard: if $|\det| < 10^{-12}$, reports `*ok = false` (if the optional out-pointer `ok` is non-null) and safely returns `identity()` instead of producing `NaN`/`Inf`.
- **Lines 257–262**: Marks `*ok = true`, computes `inv_det = 1.0f / det` once (one division instead of 16), scales all 16 adjugate entries by `inv_det`, and returns $M^{-1} = \frac{1}{\det(M)} \text{adj}(M)$.

#### Lines 264–300: `AABB` Methods and Kay–Kajiya Slab Ray-Box Intersection
```cpp
264: // --- AABB ---
265:
266: void AABB::expand(const Vec3& p) {
267:     min_pt.x = std::min(min_pt.x, p.x);
268:     min_pt.y = std::min(min_pt.y, p.y);
269:     min_pt.z = std::min(min_pt.z, p.z);
270:     max_pt.x = std::max(max_pt.x, p.x);
271:     max_pt.y = std::max(max_pt.y, p.y);
272:     max_pt.z = std::max(max_pt.z, p.z);
273: }
274:
275: void AABB::expand(const AABB& other) {
276:     if (!other.valid()) return;
277:     expand(other.min_pt);
278:     expand(other.max_pt);
279: }
280:
281: bool AABB::intersect_ray(const Vec3& orig, const Vec3& inv_dir, float t_max) const {
282:     if (!valid()) return false;
283:     float tx1 = (min_pt.x - orig.x) * inv_dir.x;
284:     float tx2 = (max_pt.x - orig.x) * inv_dir.x;
285:     float tmin = std::min(tx1, tx2);
286:     float tmax = std::max(tx1, tx2);
287:
288:     float ty1 = (min_pt.y - orig.y) * inv_dir.y;
289:     float ty2 = (max_pt.y - orig.y) * inv_dir.y;
290:     tmin = std::max(tmin, std::min(ty1, ty2));
291:     tmax = std::min(tmax, std::max(ty1, ty2));
292:
293:     float tz1 = (min_pt.z - orig.z) * inv_dir.z;
294:     float tz2 = (max_pt.z - orig.z) * inv_dir.z;
295:     tmin = std::max(tmin, std::min(tz1, tz2));
296:     tmax = std::min(tmax, std::max(tz1, tz2));
297:
298:     return tmax >= std::max(0.0f, tmin) && tmin <= t_max;
299: }
```
- **Lines 266–273 (`expand(Vec3)`)**: Component-wise `min`/`max` widening the bounding box to include `p`.
- **Lines 275–279 (`expand(AABB)`)**: Merges another box into `*this`, ignoring invalid/empty boxes so uninitialized sentinels never corrupt bounds.
- **Lines 281–299 (`intersect_ray`)**: The classic **Kay–Kajiya slab algorithm** (used as a fast broad-phase reject before running `avx_raycast_mesh()` in `Scene::pick()`):
  - An AABB is the intersection of 3 pairs of parallel planes ("slabs") along X, Y, and Z.
  - Caller precomputes `inv_dir = {1/dir.x, 1/dir.y, 1/dir.z}` once per ray to avoid 6 slow floating-point divisions per box.
  - **Lines 283–286**: Finds the ray parameter interval `[tmin, tmax]` inside the X slab (using `min`/`max` handles negative `dir.x` without branching).
  - **Lines 288–296**: Intersects that interval with the Y and Z slab intervals (`tmin = max(...)`, `tmax = min(...)`).
  - **Line 298**: The ray hits the box within `[0, t_max]` iff the combined interval is non-empty (`tmax >= tmin`), extends into positive ray distance (`tmax >= 0.0f`), and starts before the current closest hit (`tmin <= t_max`).

#### Lines 301–344: Runtime x86-64 CPUID + XGETBV Detection (`detect_cpu_info`)
```cpp
301: // --- CPUID Detection ---
302:
303: CpuInfo detect_cpu_info() {
304:     CpuInfo info;
305:     info.logical_cores = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
306: #if defined(__x86_64__) || defined(_M_X64)
307:     unsigned int eax = 0, ebx = 0, ecx = 0, edx = 0;
308:     if (__get_cpuid(1, &eax, &ebx, &ecx, &edx)) {
309:         info.has_sse42 = (ecx & (1u << 20)) != 0;
310:         bool osxsave = (ecx & (1u << 27)) != 0;
311:         bool avx_bit = (ecx & (1u << 28)) != 0;
312:         info.has_fma = (ecx & (1u << 12)) != 0;
313:         if (osxsave && avx_bit) {
314:             unsigned int xcr0_lo = 0, xcr0_hi = 0;
315:             __asm__ volatile("xgetbv" : "=a"(xcr0_lo), "=d"(xcr0_hi) : "c"(0));
316:             info.has_avx = ((xcr0_lo & 0x6u) == 0x6u);
317:         }
318:     }
319:     if (__get_cpuid_count(7, 0, &eax, &ebx, &ecx, &edx)) {
320:         info.has_avx2 = info.has_avx && ((ebx & (1u << 5)) != 0);
321:     }
322:     char brand_buf[49] = {};
323:     unsigned int max_ext = __get_cpuid_max(0x80000000u, nullptr);
324:     if (max_ext >= 0x80000004u) {
325:         for (unsigned int i = 0; i < 3; ++i) {
326:             __get_cpuid(0x80000002u + i, &eax, &ebx, &ecx, &edx);
327:             std::memcpy(brand_buf + i * 16 + 0, &eax, 4);
328:             std::memcpy(brand_buf + i * 16 + 4, &ebx, 4);
329:             std::memcpy(brand_buf + i * 16 + 8, &ecx, 4);
330:             std::memcpy(brand_buf + i * 16 + 12, &edx, 4);
331:         }
332:         std::string s(brand_buf);
333:         auto first = s.find_first_not_of(' ');
334:         if (first != std::string::npos) s = s.substr(first);
335:         info.brand = s;
336:     } else {
337:         info.brand = "x86_64 CPU";
338:     }
339: #else
340:     info.brand = "Generic CPU";
341: #endif
342:     return info;
343: }
```
- **Lines 303–305**: Initializes `CpuInfo` and queries logical hardware thread count (4 on an Intel Core i5-2520M: 2 physical cores × 2 Hyper-Threading), clamped to at least 1 in case the OS returns `0`.
- **Lines 306–318 (CPUID Leaf 1 + `XGETBV`)**:
  - **Line 308**: Queries CPUID leaf `1` (feature flags) into 32-bit registers `eax`, `ebx`, `ecx`, `edx`.
  - **Lines 309–312**: Extracts Intel SDM bit positions from `ECX`: bit 20 = SSE4.2, bit 27 = `OSXSAVE` (OS enabled `XSAVE`/`XRSTOR`), bit 28 = CPU AVX hardware support, bit 12 = FMA3.
  - **Lines 313–317**: **Critical Intel AVX detection protocol**: checking CPUID bit 28 alone is insufficient! If an OS kernel does not save/restore the 256-bit `YMM` registers on context switch, executing AVX still faults. Only when `OSXSAVE` is set is it legal to execute inline assembly `xgetbv` with `ECX=0` (reading Extended Control Register `XCR0` into `EDX:EAX`). Checking `(xcr0_lo & 0x6u) == 0x6u` verifies both bit 1 (SSE XMM state) and bit 2 (AVX YMM state) are enabled by the Linux kernel.
- **Lines 319–321 (CPUID Leaf 7, Subleaf 0)**: Queries extended feature flags; bit 5 of `EBX` indicates AVX2 (which requires OS AVX support too). On Sandy Bridge i5-2520M, `has_avx == true`, `has_sse42 == true`, `has_avx2 == false`, `has_fma == false`.
- **Lines 322–338 (Brand String, Leaves `0x80000002`–`0x80000004`)**:
  - Allocates a 49-byte zero-initialized C buffer (`48` ASCII characters + guaranteed NUL terminator `'\0'`).
  - Queries `__get_cpuid_max(0x80000000u, nullptr)` to confirm extended leaves up to `0x80000004` exist.
  - Loops `i = 0, 1, 2`, copying the 16 raw little-endian bytes of `eax`, `ebx`, `ecx`, `edx` per leaf via `std::memcpy` (strict-aliasing safe in C/C++!).
  - Strips leading spaces Intel sometimes pads into brand strings (lines 332–335).
- **Lines 339–343**: Fallback for non-x86 architectures and return.

#### Lines 345–400: 8-Wide AVX Affine Transform (`avx_transform_points` & `avx_transform_points_copy`)
```cpp
345: // --- AVX 1.0 Kernels (Strictly Sandy Bridge compatible: NO AVX2, NO FMA) ---
346:
347: void avx_transform_points(float* x, float* y, float* z, std::size_t count, const Mat4& mat) {
348:     avx_transform_points_copy(x, y, z, x, y, z, count, mat);
349: }
350:
351: void avx_transform_points_copy(const float* sx, const float* sy, const float* sz,
352:                                float* dx, float* dy, float* dz,
353:                                std::size_t count, const Mat4& mat) {
354:     if (count == 0) return;
355:
356:     const float m00 = mat.m[0],  m01 = mat.m[4],  m02 = mat.m[8],  m03 = mat.m[12];
357:     const float m10 = mat.m[1],  m11 = mat.m[5],  m12 = mat.m[9],  m13 = mat.m[13];
358:     const float m20 = mat.m[2],  m21 = mat.m[6],  m22 = mat.m[10], m23 = mat.m[14];
359:
360: #if defined(__AVX__)
361:     const std::size_t simd_end = count & ~std::size_t(7);
362:     const __m256 vm00 = _mm256_set1_ps(m00), vm01 = _mm256_set1_ps(m01), vm02 = _mm256_set1_ps(m02), vm03 = _mm256_set1_ps(m03);
363:     const __m256 vm10 = _mm256_set1_ps(m10), vm11 = _mm256_set1_ps(m11), vm12 = _mm256_set1_ps(m12), vm13 = _mm256_set1_ps(m13);
364:     const __m256 vm20 = _mm256_set1_ps(m20), vm21 = _mm256_set1_ps(m21), vm22 = _mm256_set1_ps(m22), vm23 = _mm256_set1_ps(m23);
365:
366:     #ifdef SANDYR6_HAS_OPENMP
367:     #pragma omp parallel for schedule(static) if(simd_end >= 16384)
368:     #endif
369:     for (std::size_t i = 0; i < simd_end; i += 8) {
370:         __m256 vx = _mm256_loadu_ps(sx + i);
371:         __m256 vy = _mm256_loadu_ps(sy + i);
372:         __m256 vz = _mm256_loadu_ps(sz + i);
373:
374:         // Pure AVX 1.0 multiply + add (Sandy Bridge has 1 mul/cycle + 1 add/cycle on separate ports!)
375:         __m256 rx = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(vm00, vx), _mm256_mul_ps(vm01, vy)),
376:                                   _mm256_add_ps(_mm256_mul_ps(vm02, vz), vm03));
377:         __m256 ry = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(vm10, vx), _mm256_mul_ps(vm11, vy)),
378:                                   _mm256_add_ps(_mm256_mul_ps(vm12, vz), vm13));
379:         __m256 rz = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(vm20, vx), _mm256_mul_ps(vm21, vy)),
380:                                   _mm256_add_ps(_mm256_mul_ps(vm22, vz), vm23));
381:
382:         _mm256_storeu_ps(dx + i, rx);
383:         _mm256_storeu_ps(dy + i, ry);
384:         _mm256_storeu_ps(dz + i, rz);
385:     }
386:     for (std::size_t i = simd_end; i < count; ++i) {
387:         float vx = sx[i], vy = sy[i], vz = sz[i];
388:         dx[i] = m00 * vx + m01 * vy + m02 * vz + m03;
389:         dy[i] = m10 * vx + m11 * vy + m12 * vz + m13;
390:         dz[i] = m20 * vx + m21 * vy + m22 * vz + m23;
391:     }
392: #else
393:     for (std::size_t i = 0; i < count; ++i) {
394:         float vx = sx[i], vy = sy[i], vz = sz[i];
395:         dx[i] = m00 * vx + m01 * vy + m02 * vz + m03;
396:         dy[i] = m10 * vx + m11 * vy + m12 * vz + m13;
397:         dz[i] = m20 * vx + m21 * vy + m22 * vz + m23;
398:     }
399: #endif
400: }
```
- **Lines 347–349**: In-place wrapper safely aliases `dx==sx`, `dy==sy`, `dz==sz` because each iteration reads `(vx, vy, vz)` into registers *before* storing `(rx, ry, rz)`.
- **Lines 354–358**: Early return on empty buffer; extracts the 12 affine elements of `mat` (rows 0–2, columns 0–3) into local `const float` variables so the compiler keeps them in registers and doesn't reload `mat.m` across pointer stores.
- **Line 361 (`count & ~std::size_t(7)`)**: Bitwise C idiom rounding `count` down to the largest multiple of 8 (`~7` clears the bottom 3 bits: e.g., `27 & ~7 == 24`, leaving 3 elements for the scalar tail).
- **Lines 362–364**: Broadcasts each of the 12 scalar matrix entries into all 8 lanes of a 256-bit `ymm` register via `_mm256_set1_ps` (`vbroadcastss`).
- **Lines 366–368**: Engages OpenMP static multithreading only when `simd_end >= 16384` vertices so thread-pool wakeup overhead never slows down small meshes.
- **Lines 369–385**: Main 8-wide SIMD loop:
  - Uses `_mm256_loadu_ps` / `_mm256_storeu_ps` (`vmovups`) which have **identical throughput** to aligned `vmovaps` on Sandy Bridge whenever the address is 32-byte aligned (as guaranteed by `AlignedVector`), while remaining crash-free even if a caller passes an unaligned sub-slice!
  - **Lines 375–380**: Evaluates `(m00*vx + m01*vy) + (m02*vz + m03)` as a **balanced binary tree** rather than a linear chain `(((m00*vx + m01*vy) + m02*vz) + m03)`. On Sandy Bridge, `vmulps` runs on Port 0 (latency 5, throughput 1/cycle) and `vaddps` runs on Port 1 (latency 3, throughput 1/cycle). The balanced tree cuts the critical dependency path by 3 cycles per axis while keeping both ports saturated — all using pure AVX 1.0 without FMA!
- **Lines 386–391**: Scalar cleanup loop processing the final `0..7` vertices (`simd_end .. count - 1`). Notice `vx, vy, vz` are cached in locals first so in-place aliasing (`dx == sx`) stays correct.
- **Lines 392–400**: Portable scalar fallback when compiled without `-mavx`.

#### Lines 401–439: 8-Wide AVX Bounding Box (`avx_compute_aabb`)
```cpp
402: AABB avx_compute_aabb(const float* x, const float* y, const float* z, std::size_t count) {
403:     AABB box;
404:     if (count == 0) return box;
405:
406: #if defined(__AVX__)
407:     const std::size_t simd_end = count & ~std::size_t(7);
408:     if (simd_end > 0) {
409:         __m256 minx = _mm256_set1_ps(std::numeric_limits<float>::max());
410:         __m256 miny = minx;
411:         __m256 minz = minx;
412:         __m256 maxx = _mm256_set1_ps(std::numeric_limits<float>::lowest());
413:         __m256 maxy = maxx;
414:         __m256 maxz = maxx;
415:
416:         for (std::size_t i = 0; i < simd_end; i += 8) {
417:             __m256 vx = _mm256_loadu_ps(x + i);
418:             __m256 vy = _mm256_loadu_ps(y + i);
419:             __m256 vz = _mm256_loadu_ps(z + i);
420:             minx = _mm256_min_ps(minx, vx);
421:             miny = _mm256_min_ps(miny, vy);
422:             minz = _mm256_min_ps(minz, vz);
423:             maxx = _mm256_max_ps(maxx, vx);
424:             maxy = _mm256_max_ps(maxy, vy);
425:             maxz = _mm256_max_ps(maxz, vz);
426:         }
427:         box.min_pt = {hmin256_ps(minx), hmin256_ps(miny), hmin256_ps(minz)};
428:         box.max_pt = {hmax256_ps(maxx), hmax256_ps(maxy), hmax256_ps(maxz)};
429:     }
430:     for (std::size_t i = simd_end; i < count; ++i) {
431:         box.expand({x[i], y[i], z[i]});
432:     }
433: #else
434:     for (std::size_t i = 0; i < count; ++i) {
435:         box.expand({x[i], y[i], z[i]});
436:     }
437: #endif
438:     return box;
439: }
```
- **Lines 402–404**: Returns an invalid (inverted) `AABB` if `count == 0`.
- **Lines 407–429**: If there is at least one 8-vertex block (`simd_end > 0`), maintains 6 running 8-wide accumulators (`minx..maxz`) initialized to `+FLT_MAX` and `-FLT_MAX`. Each loop iteration computes 48 branchless min/max comparisons in 6 `vminps`/`vmaxps` instructions, then horizontally collapses each register with `hmin256_ps` / `hmax256_ps` at the end.
- **Lines 430–438**: Scalar tail merges the remaining `< 8` vertices; `#else` handles non-AVX builds.

#### Lines 440–581: 8-Wide AVX Face Normals, Area, Signed Volume & Degeneracy (`avx_compute_face_normals_and_metrics`)
```cpp
441: AvxMeshMetrics avx_compute_face_normals_and_metrics(
442:     const float* vx, const float* vy, const float* vz,
443:     const uint32_t* i0, const uint32_t* i1, const uint32_t* i2,
444:     std::size_t tri_count,
445:     float* out_nx, float* out_ny, float* out_nz)
446: {
447:     AvxMeshMetrics metrics;
448:     if (tri_count == 0) return metrics;
449:
450:     double total_area = 0.0;
451:     double total_vol6 = 0.0;
452:     std::size_t total_degen = 0;
```
- **Lines 441–452**: Initializes `double` accumulators (`total_area`, `total_vol6`) and degenerate triangle counter `total_degen`. Storing `6 × volume` avoids dividing by 6 inside the inner loop.

```cpp
454: #if defined(__AVX__)
455:     const std::size_t simd_end = tri_count & ~std::size_t(7);
456:     const __m256 eps_sq = _mm256_set1_ps(1e-20f);
457:     const __m256 half = _mm256_set1_ps(0.5f);
458:     const __m256 zero = _mm256_setzero_ps();
459:     const __m256 one = _mm256_set1_ps(1.0f);
460:
461:     #ifdef SANDYR6_HAS_OPENMP
462:     #pragma omp parallel for reduction(+:total_area, total_vol6, total_degen) schedule(static) if(simd_end >= 4096)
463:     #endif
464:     for (std::size_t t = 0; t < simd_end; t += 8) {
465:         alignas(32) float a0x[8], a0y[8], a0z[8];
466:         alignas(32) float a1x[8], a1y[8], a1z[8];
467:         alignas(32) float a2x[8], a2y[8], a2z[8];
468:
469:         // Scalar gather into L1-resident aligned 32-byte lanes (Sandy Bridge has no AVX2 gather)
470:         for (int k = 0; k < 8; ++k) {
471:             uint32_t p0 = i0[t + k];
472:             uint32_t p1 = i1[t + k];
473:             uint32_t p2 = i2[t + k];
474:             a0x[k] = vx[p0]; a0y[k] = vy[p0]; a0z[k] = vz[p0];
475:             a1x[k] = vx[p1]; a1y[k] = vy[p1]; a1z[k] = vz[p1];
476:             a2x[k] = vx[p2]; a2y[k] = vy[p2]; a2z[k] = vz[p2];
477:         }
478:
479:         __m256 v0x = _mm256_load_ps(a0x), v0y = _mm256_load_ps(a0y), v0z = _mm256_load_ps(a0z);
480:         __m256 v1x = _mm256_load_ps(a1x), v1y = _mm256_load_ps(a1y), v1z = _mm256_load_ps(a1z);
481:         __m256 v2x = _mm256_load_ps(a2x), v2y = _mm256_load_ps(a2y), v2z = _mm256_load_ps(a2z);
```
- **Lines 455–463**: Sets up SIMD constants (`eps_sq = 1e-20f`, `0.5f`, `0.0f`, `1.0f`) and OpenMP `reduction(+:total_area, total_vol6, total_degen)` (each thread maintains private accumulators and sums them once at loop exit — zero mutex contention!) for meshes with `>= 4096` triangles.
- **Lines 465–481 (Manual L1 Gather)**: Because vertices are stored indexed (`i0[t], i1[t], i2[t]`) and Sandy Bridge lacks AVX2's `vgatherdps`, lines 470–477 gather 8 triangles' vertex coordinates into nine 32-byte-aligned stack arrays (`9 × 32 = 288` bytes, living entirely in L1d cache), then load them cleanly with aligned `_mm256_load_ps` (`vmovaps`).

```cpp
483:         // Edges e1 = v1 - v0, e2 = v2 - v0
484:         __m256 e1x = _mm256_sub_ps(v1x, v0x);
485:         __m256 e1y = _mm256_sub_ps(v1y, v0y);
486:         __m256 e1z = _mm256_sub_ps(v1z, v0z);
487:         __m256 e2x = _mm256_sub_ps(v2x, v0x);
488:         __m256 e2y = _mm256_sub_ps(v2y, v0y);
489:         __m256 e2z = _mm256_sub_ps(v2z, v0z);
490:
491:         // Cross product n = e1 x e2
492:         __m256 nx = _mm256_sub_ps(_mm256_mul_ps(e1y, e2z), _mm256_mul_ps(e1z, e2y));
493:         __m256 ny = _mm256_sub_ps(_mm256_mul_ps(e1z, e2x), _mm256_mul_ps(e1x, e2z));
494:         __m256 nz = _mm256_sub_ps(_mm256_mul_ps(e1x, e2y), _mm256_mul_ps(e1y, e2x));
495:
496:         // Signed volume contribution: v0 . (v1 x v2) = v0 . (e1 x e2)
497:         __m256 vol6 = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(v0x, nx), _mm256_mul_ps(v0y, ny)),
498:                                     _mm256_mul_ps(v0z, nz));
499:         total_vol6 += hsum256_ps_to_double(vol6);
```
- **Lines 483–494**: Computes edge vectors $\mathbf{e}_1 = \mathbf{v}_1 - \mathbf{v}_0$, $\mathbf{e}_2 = \mathbf{v}_2 - \mathbf{v}_0$, and unnormalized normal $\mathbf{n} = \mathbf{e}_1 \times \mathbf{e}_2$ across 8 triangles simultaneously.
- **Lines 496–499 (Signed Volume Identity)**: By the Divergence Theorem, the signed volume of a closed triangle mesh is $V = \frac{1}{6} \sum_t \mathbf{v}_0 \cdot (\mathbf{v}_1 \times \mathbf{v}_2)$. Expanding $\mathbf{e}_1 \times \mathbf{e}_2 = (\mathbf{v}_1 - \mathbf{v}_0) \times (\mathbf{v}_2 - \mathbf{v}_0) = \mathbf{v}_1 \times \mathbf{v}_2 - \mathbf{v}_1 \times \mathbf{v}_0 - \mathbf{v}_0 \times \mathbf{v}_2$ and dotting with $\mathbf{v}_0$ kills the last two terms (since $\mathbf{v}_0 \cdot (\mathbf{a} \times \mathbf{v}_0) = 0$), proving $\mathbf{v}_0 \cdot (\mathbf{e}_1 \times \mathbf{e}_2) = \mathbf{v}_0 \cdot (\mathbf{v}_1 \times \mathbf{v}_2)$! Thus the volume calculation reuses `nx, ny, nz` for free — just 3 multiplies and 2 adds!

```cpp
501:         // Length squared and area
502:         __m256 len_sq = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(nx, nx), _mm256_mul_ps(ny, ny)),
503:                                       _mm256_mul_ps(nz, nz));
504:         __m256 valid_mask = _mm256_cmp_ps(len_sq, eps_sq, _CMP_GT_OQ);
505:         int mask_bits = _mm256_movemask_ps(valid_mask);
506:         total_degen += static_cast<std::size_t>(8 - __builtin_popcount(static_cast<unsigned>(mask_bits)));
507:
508:         __m256 safe_len_sq = _mm256_blendv_ps(one, len_sq, valid_mask);
509:         __m256 len = _mm256_sqrt_ps(safe_len_sq);
510:         __m256 area = _mm256_mul_ps(half, _mm256_blendv_ps(zero, len, valid_mask));
511:         total_area += hsum256_ps_to_double(area);
512:
513:         if (out_nx && out_ny && out_nz) {
514:             __m256 inv_len = _mm256_div_ps(one, len);
515:             __m256 unx = _mm256_blendv_ps(zero, _mm256_mul_ps(nx, inv_len), valid_mask);
516:             __m256 uny = _mm256_blendv_ps(zero, _mm256_mul_ps(ny, inv_len), valid_mask);
517:             __m256 unz = _mm256_blendv_ps(one,  _mm256_mul_ps(nz, inv_len), valid_mask);
518:             _mm256_storeu_ps(out_nx + t, unx);
519:             _mm256_storeu_ps(out_ny + t, uny);
520:             _mm256_storeu_ps(out_nz + t, unz);
521:         }
522:     }
```
- **Lines 502–506 (Branchless Degeneracy Detection & Hardware `POPCNT`)**:
  - Computes $\|\mathbf{n}\|^2$ (`len_sq`).
  - `_mm256_cmp_ps(len_sq, eps_sq, _CMP_GT_OQ)` (`vcmpps`) produces `0xFFFFFFFF` in each valid lane (`len_sq > 1e-20f`, ordered quiet so `NaN` evaluates to `0x00000000` / invalid).
  - `_mm256_movemask_ps(valid_mask)` (`vmovmskps`) packs the top sign bit of all 8 lanes into an 8-bit integer `mask_bits` (`0..255`).
  - `__builtin_popcount(...)` compiles to a single Sandy Bridge `popcnt` instruction (enabled by `-mpopcnt` in `CMakeLists.txt` line 24), counting valid triangles so `8 - valid` equals the degenerate count in this batch.
- **Lines 508–511 (Branchless Area)**:
  - `_mm256_blendv_ps(one, len_sq, valid_mask)` (`vblendvps`) replaces zero/degenerate lanes with `1.0f` before taking `_mm256_sqrt_ps` (`vsqrtps`), guaranteeing `len` is strictly positive so dividing `1.0f / len` on line 514 can **never** divide by zero or produce `NaN`.
  - Blends degenerate lanes back to `0.0f` before multiplying by `0.5f` ($\text{Area} = \frac{1}{2}\|\mathbf{e}_1 \times \mathbf{e}_2\|$) and accumulates in `double`.
- **Lines 513–522 (Optional Unit Face Normals)**: When all three output pointers are non-null, computes `inv_len = 1 / len`, multiplies `(nx, ny, nz)` by `inv_len`, blends invalid lanes to the fallback normal `(0, 0, 1)`, and stores 8 contiguous normals via `_mm256_storeu_ps`.

```cpp
524:     for (std::size_t t = simd_end; t < tri_count; ++t) {
...
548:     }
549: #else
550:     for (std::size_t t = 0; t < tri_count; ++t) {
...
574:     }
575: #endif
576:
577:     metrics.surface_area_mm2 = total_area;
578:     metrics.signed_volume_mm3 = total_vol6 / 6.0;
579:     metrics.degenerate_triangles = total_degen;
580:     return metrics;
581: }
```
- **Lines 524–548**: Scalar tail loop handling the final `tri_count % 8` triangles with identical math and fallback normal `(0, 0, 1)`.
- **Lines 549–575**: Identical scalar implementation for non-AVX builds.
- **Lines 577–581**: Populates `metrics` (performing the single division `total_vol6 / 6.0`) and returns.

#### Lines 582–754: 8-Wide AVX Möller–Trumbore Ray-Triangle Intersection (`avx_raycast_mesh`)
```cpp
583: RaycastHit avx_raycast_mesh(
584:     const float* vx, const float* vy, const float* vz,
585:     const uint32_t* i0, const uint32_t* i1, const uint32_t* i2,
586:     std::size_t tri_count,
587:     const Ray& ray,
588:     float max_t)
589: {
590:     RaycastHit best;
591:     best.t = max_t;
592:     if (tri_count == 0) return best;
```
- **Lines 583–592**: Initializes `best.hit = false` and `best.t = max_t`. As closer hits are found, `best.t` shrinks monotonically, progressively tightening the pruning bound for subsequent triangle batches!

```cpp
594: #if defined(__AVX__)
595:     const std::size_t simd_end = tri_count & ~std::size_t(7);
596:     const __m256 orig_x = _mm256_set1_ps(ray.origin.x);
597:     const __m256 orig_y = _mm256_set1_ps(ray.origin.y);
598:     const __m256 orig_z = _mm256_set1_ps(ray.origin.z);
599:     const __m256 dir_x = _mm256_set1_ps(ray.dir.x);
600:     const __m256 dir_y = _mm256_set1_ps(ray.dir.y);
601:     const __m256 dir_z = _mm256_set1_ps(ray.dir.z);
602:     const __m256 eps = _mm256_set1_ps(1e-7f);
603:     const __m256 neg_eps = _mm256_set1_ps(-1e-7f);
604:     const __m256 zero = _mm256_setzero_ps();
605:     const __m256 one = _mm256_set1_ps(1.0f);
```
- **Lines 595–605**: Broadcasts the single ray's `origin`, `dir`, tolerance `±1e-7f`, `0.0f`, and `1.0f` across all 8 SIMD lanes so one ray tests 8 triangles in parallel ("1-ray vs. 8-triangle packet").

```cpp
607:     for (std::size_t t = 0; t < simd_end; t += 8) {
608:         alignas(32) float a0x[8], a0y[8], a0z[8];
609:         alignas(32) float a1x[8], a1y[8], a1z[8];
610:         alignas(32) float a2x[8], a2y[8], a2z[8];
611:         for (int k = 0; k < 8; ++k) {
612:             uint32_t p0 = i0[t + k], p1 = i1[t + k], p2 = i2[t + k];
613:             a0x[k] = vx[p0]; a0y[k] = vy[p0]; a0z[k] = vz[p0];
614:             a1x[k] = vx[p1]; a1y[k] = vy[p1]; a1z[k] = vz[p1];
615:             a2x[k] = vx[p2]; a2y[k] = vy[p2]; a2z[k] = vz[p2];
616:         }
617:
618:         __m256 v0x = _mm256_load_ps(a0x), v0y = _mm256_load_ps(a0y), v0z = _mm256_load_ps(a0z);
619:         __m256 e1x = _mm256_sub_ps(_mm256_load_ps(a1x), v0x);
620:         __m256 e1y = _mm256_sub_ps(_mm256_load_ps(a1y), v0y);
621:         __m256 e1z = _mm256_sub_ps(_mm256_load_ps(a1z), v0z);
622:         __m256 e2x = _mm256_sub_ps(_mm256_load_ps(a2x), v0x);
623:         __m256 e2y = _mm256_sub_ps(_mm256_load_ps(a2y), v0y);
624:         __m256 e2z = _mm256_sub_ps(_mm256_load_ps(a2z), v0z);
```
- **Lines 607–624**: L1 scalar gather of 8 triangles and edge computation $\mathbf{e}_1 = \mathbf{v}_1 - \mathbf{v}_0$, $\mathbf{e}_2 = \mathbf{v}_2 - \mathbf{v}_0$.
- **Möller–Trumbore Math**: We solve the 3×3 linear system $\mathbf{o} + t\mathbf{d} = (1 - u - v)\mathbf{v}_0 + u\mathbf{v}_1 + v\mathbf{v}_2$, i.e., $[- \mathbf{d},\; \mathbf{e}_1,\; \mathbf{e}_2] \begin{bmatrix} t \\ u \\ v \end{bmatrix} = \mathbf{o} - \mathbf{v}_0$, via Cramer's rule using triple scalar products:

```cpp
626:         // h = dir x e2
627:         __m256 hx = _mm256_sub_ps(_mm256_mul_ps(dir_y, e2z), _mm256_mul_ps(dir_z, e2y));
628:         __m256 hy = _mm256_sub_ps(_mm256_mul_ps(dir_z, e2x), _mm256_mul_ps(dir_x, e2z));
629:         __m256 hz = _mm256_sub_ps(_mm256_mul_ps(dir_x, e2y), _mm256_mul_ps(dir_y, e2x));
630:
631:         // det = e1 . h
632:         __m256 det = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(e1x, hx), _mm256_mul_ps(e1y, hy)),
633:                                    _mm256_mul_ps(e1z, hz));
634:
635:         __m256 non_parallel = _mm256_or_ps(_mm256_cmp_ps(det, eps, _CMP_GT_OQ),
636:                                            _mm256_cmp_ps(det, neg_eps, _CMP_LT_OQ));
637:         if (_mm256_movemask_ps(non_parallel) == 0) continue;
638:
639:         __m256 safe_det = _mm256_blendv_ps(one, det, non_parallel);
640:         __m256 inv_det = _mm256_div_ps(one, safe_det);
```
- **Lines 626–637**: Computes $\mathbf{h} = \mathbf{d} \times \mathbf{e}_2$ and $\det = \mathbf{e}_1 \cdot \mathbf{h}$. Two-sided intersection (`det > +1e-7 || det < -1e-7`) detects both front-facing and back-facing hits (essential for ray-casting inside hollow/inverted meshes and support-pillar collision tests). If all 8 triangles are parallel to the ray (`movemask == 0`), **early-outs** immediately before the expensive `vdivps`!
- **Lines 639–640**: Blends parallel lanes to `1.0f` before computing `inv_det = 1 / safe_det`.

```cpp
642:         // s = orig - v0
643:         __m256 sx = _mm256_sub_ps(orig_x, v0x);
644:         __m256 sy = _mm256_sub_ps(orig_y, v0y);
645:         __m256 sz = _mm256_sub_ps(orig_z, v0z);
646:
647:         // u = (s . h) * inv_det
648:         __m256 u = _mm256_mul_ps(
649:             _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(sx, hx), _mm256_mul_ps(sy, hy)),
650:                           _mm256_mul_ps(sz, hz)),
651:             inv_det);
652:
653:         __m256 mask = _mm256_and_ps(non_parallel,
654:             _mm256_and_ps(_mm256_cmp_ps(u, zero, _CMP_GE_OQ), _mm256_cmp_ps(u, one, _CMP_LE_OQ)));
655:         if (_mm256_movemask_ps(mask) == 0) continue;
```
- **Lines 642–655**: Computes barycentric coordinate $u = (\mathbf{s} \cdot \mathbf{h}) / \det$. If no lane satisfies $0 \le u \le 1$, skips the rest of the batch (eliminating `q`, `v`, and `th` for ~95%+ of triangle packets on typical meshes).

```cpp
657:         // q = s x e1
658:         __m256 qx = _mm256_sub_ps(_mm256_mul_ps(sy, e1z), _mm256_mul_ps(sz, e1y));
659:         __m256 qy = _mm256_sub_ps(_mm256_mul_ps(sz, e1x), _mm256_mul_ps(sx, e1z));
660:         __m256 qz = _mm256_sub_ps(_mm256_mul_ps(sx, e1y), _mm256_mul_ps(sy, e1x));
661:
662:         // v = (dir . q) * inv_det
663:         __m256 v = _mm256_mul_ps(
664:             _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(dir_x, qx), _mm256_mul_ps(dir_y, qy)),
665:                           _mm256_mul_ps(dir_z, qz)),
666:             inv_det);
667:
668:         mask = _mm256_and_ps(mask,
669:             _mm256_and_ps(_mm256_cmp_ps(v, zero, _CMP_GE_OQ),
670:                           _mm256_cmp_ps(_mm256_add_ps(u, v), one, _CMP_LE_OQ)));
671:         if (_mm256_movemask_ps(mask) == 0) continue;
```
- **Lines 657–671**: Computes $\mathbf{q} = \mathbf{s} \times \mathbf{e}_1$ and barycentric coordinate $v = (\mathbf{d} \cdot \mathbf{q}) / \det$. Checks $v \ge 0$ and $u + v \le 1$; early-outs if all 8 lanes miss the triangle interior.

```cpp
673:         // t_hit = (e2 . q) * inv_det
674:         __m256 th = _mm256_mul_ps(
675:             _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(e2x, qx), _mm256_mul_ps(e2y, qy)),
676:                           _mm256_mul_ps(e2z, qz)),
677:             inv_det);
678:
679:         __m256 best_v = _mm256_set1_ps(best.t);
680:         mask = _mm256_and_ps(mask,
681:             _mm256_and_ps(_mm256_cmp_ps(th, eps, _CMP_GT_OQ), _mm256_cmp_ps(th, best_v, _CMP_LT_OQ)));
682:         int hit_bits = _mm256_movemask_ps(mask);
683:         if (hit_bits != 0) {
684:             alignas(32) float t_arr[8];
685:             _mm256_store_ps(t_arr, th);
686:             for (int k = 0; k < 8; ++k) {
687:                 if ((hit_bits & (1 << k)) && t_arr[k] < best.t) {
688:                     best.hit = true;
689:                     best.t = t_arr[k];
690:                     best.triangle_index = static_cast<uint32_t>(t + k);
691:                     best.point = ray.origin + ray.dir * best.t;
692:                     Vec3 p0{a0x[k], a0y[k], a0z[k]};
693:                     Vec3 p1{a1x[k], a1y[k], a1z[k]};
694:                     Vec3 p2{a2x[k], a2y[k], a2z[k]};
695:                     best.normal = (p1 - p0).cross(p2 - p0).normalized();
696:                 }
697:             }
698:         }
699:     }
```
- **Lines 673–699**: Computes ray distance $t_h = (\mathbf{e}_2 \cdot \mathbf{q}) / \det$, filters to `1e-7f < th < best.t`, and only if `hit_bits != 0` stores `th` to stack array `t_arr[8]` and loops over the 8 lanes to keep the closest hit (note the `t_arr[k] < best.t` check handles the case where two triangles inside the *same* 8-wide packet both hit). Reuses the already-gathered stack arrays `a0*..a2*` to compute the hit face's unit normal.

```cpp
701:     for (std::size_t t = simd_end; t < tri_count; ++t) {
...
725:     }
726: #else
727:     for (std::size_t t = 0; t < tri_count; ++t) {
...
751:     }
752: #endif
753:     return best;
754: }
```
- **Lines 701–725**: Scalar Möller–Trumbore remainder loop for the last `tri_count % 8` triangles.
- **Lines 726–754**: Non-AVX scalar fallback and return of `best`.

#### Lines 755–798: 8-Wide AVX Taper Modifier (`avx_taper_vertices`)
```cpp
756: void avx_taper_vertices(float* x, float* y, float* z, std::size_t count,
757:                         int axis, float min_coord, float max_coord, float factor)
758: {
759:     float span = max_coord - min_coord;
760:     if (count == 0 || std::fabs(span) < 1e-6f) return;
761:
762:     float* primary = (axis == 0) ? x : (axis == 1 ? y : z);
763:     float* sec_a   = (axis == 0) ? y : x;
764:     float* sec_b   = (axis == 2) ? y : z;
765:     float inv_span = 1.0f / span;
766:
767: #if defined(__AVX__)
768:     const std::size_t simd_end = count & ~std::size_t(7);
769:     const __m256 vmin = _mm256_set1_ps(min_coord);
770:     const __m256 vinv = _mm256_set1_ps(inv_span);
771:     const __m256 vfac = _mm256_set1_ps(factor);
772:     const __m256 vone = _mm256_set1_ps(1.0f);
773:     const __m256 vclamp_lo = _mm256_set1_ps(0.05f);
774:
775:     for (std::size_t i = 0; i < simd_end; i += 8) {
776:         __m256 p = _mm256_loadu_ps(primary + i);
777:         __m256 t = _mm256_mul_ps(_mm256_sub_ps(p, vmin), vinv);
778:         __m256 s = _mm256_max_ps(vclamp_lo, _mm256_add_ps(vone, _mm256_mul_ps(vfac, t)));
779:         __m256 a = _mm256_mul_ps(_mm256_loadu_ps(sec_a + i), s);
780:         __m256 b = _mm256_mul_ps(_mm256_loadu_ps(sec_b + i), s);
781:         _mm256_storeu_ps(sec_a + i, a);
782:         _mm256_storeu_ps(sec_b + i, b);
783:     }
784:     for (std::size_t i = simd_end; i < count; ++i) {
785:         float t = (primary[i] - min_coord) * inv_span;
786:         float s = std::max(0.05f, 1.0f + factor * t);
787:         sec_a[i] *= s;
788:         sec_b[i] *= s;
789:     }
790: #else
791:     for (std::size_t i = 0; i < count; ++i) {
792:         float t = (primary[i] - min_coord) * inv_span;
793:         float s = std::max(0.05f, 1.0f + factor * t);
794:         sec_a[i] *= s;
795:         sec_b[i] *= s;
796:     }
797: #endif
798: }
```
- **Lines 759–765 (Pointer Multiplexing)**: Guard against degenerate zero-span axis, then map the three SoA pointers cleanly with zero per-vertex branching:
  - `axis == 0` (X): `primary = x`, `sec_a = y`, `sec_b = z`.
  - `axis == 1` (Y): `primary = y`, `sec_a = x`, `sec_b = z`.
  - `axis == 2` (Z): `primary = z`, `sec_a = x`, `sec_b = y`.
- **Lines 767–783**: For each 8-vertex chunk, computes normalized position $t = (p - \min) / \text{span} \in [0, 1]$, scale factor $s = \max(0.05,\; 1 + \text{factor} \cdot t)$ (the `0.05f` floor prevents collapsing a mesh to zero thickness or inverting its winding into negative scale!), and scales both secondary axes by $s$.
- **Lines 784–798**: Scalar tail and non-AVX fallback.

#### Lines 799–825: 8-Wide AVX Normal Offset (`avx_offset_along_normals`)
```cpp
800: void avx_offset_along_normals(float* x, float* y, float* z,
801:                               const float* nx, const float* ny, const float* nz,
802:                               std::size_t count, float distance)
803: {
804:     if (count == 0) return;
805: #if defined(__AVX__)
806:     const std::size_t simd_end = count & ~std::size_t(7);
807:     const __m256 vd = _mm256_set1_ps(distance);
808:     for (std::size_t i = 0; i < simd_end; i += 8) {
809:         _mm256_storeu_ps(x + i, _mm256_add_ps(_mm256_loadu_ps(x + i), _mm256_mul_ps(_mm256_loadu_ps(nx + i), vd)));
810:         _mm256_storeu_ps(y + i, _mm256_add_ps(_mm256_loadu_ps(y + i), _mm256_mul_ps(_mm256_loadu_ps(ny + i), vd)));
811:         _mm256_storeu_ps(z + i, _mm256_add_ps(_mm256_loadu_ps(z + i), _mm256_mul_ps(_mm256_loadu_ps(nz + i), vd)));
812:     }
813:     for (std::size_t i = simd_end; i < count; ++i) {
814:         x[i] += nx[i] * distance;
815:         y[i] += ny[i] * distance;
816:         z[i] += nz[i] * distance;
817:     }
818: #else
819:     for (std::size_t i = 0; i < count; ++i) {
820:         x[i] += nx[i] * distance;
821:         y[i] += ny[i] * distance;
822:         z[i] += nz[i] * distance;
823:     }
824: #endif
825: }
```
- **Lines 800–825**: Moves every vertex along its smooth normal by `distance` mm ($\mathbf{p}_i \leftarrow \mathbf{p}_i + d \cdot \mathbf{n}_i$), 8 vertices per iteration. Called by `inflate_mesh()` and `shell_hollow_mesh()` in `src/core/mesh_ops.cpp` (lines 256 and 278) to thicken or hollow models for resin printing.

#### Lines 826–856: 8-Wide AVX Linear Interpolation (`avx_lerp_vertices`) and File Close
```cpp
827: void avx_lerp_vertices(float* x, float* y, float* z,
828:                        const float* tx, const float* ty, const float* tz,
829:                        std::size_t count, float lambda)
830: {
831:     if (count == 0) return;
832:     const float inv = 1.0f - lambda;
833: #if defined(__AVX__)
834:     const std::size_t simd_end = count & ~std::size_t(7);
835:     const __m256 vl = _mm256_set1_ps(lambda);
836:     const __m256 vi = _mm256_set1_ps(inv);
837:     for (std::size_t i = 0; i < simd_end; i += 8) {
838:         _mm256_storeu_ps(x + i, _mm256_add_ps(_mm256_mul_ps(_mm256_loadu_ps(x + i), vi), _mm256_mul_ps(_mm256_loadu_ps(tx + i), vl)));
839:         _mm256_storeu_ps(y + i, _mm256_add_ps(_mm256_mul_ps(_mm256_loadu_ps(y + i), vi), _mm256_mul_ps(_mm256_loadu_ps(ty + i), vl)));
840:         _mm256_storeu_ps(z + i, _mm256_add_ps(_mm256_mul_ps(_mm256_loadu_ps(z + i), vi), _mm256_mul_ps(_mm256_loadu_ps(tz + i), vl)));
841:     }
842:     for (std::size_t i = simd_end; i < count; ++i) {
843:         x[i] = x[i] * inv + tx[i] * lambda;
844:         y[i] = y[i] * inv + ty[i] * lambda;
845:         z[i] = z[i] * inv + tz[i] * lambda;
846:     }
847: #else
848:     for (std::size_t i = 0; i < count; ++i) {
849:         x[i] = x[i] * inv + tx[i] * lambda;
850:         y[i] = y[i] * inv + ty[i] * lambda;
851:         z[i] = z[i] * inv + tz[i] * lambda;
852:     }
853: #endif
854: }
855:
856: } // namespace sandyr6
```
- **Lines 827–854**: Blends `(x, y, z)` toward target positions `(tx, ty, tz)` using the exact endpoint-preserving convex formula $\mathbf{p} \cdot (1 - \lambda) + \mathbf{t} \cdot \lambda$ (which is exact at both $\lambda = 0$ and $\lambda = 1$). Used by `laplacian_smooth()` and `spherify_mesh()` in `src/core/mesh_ops.cpp` (lines 189 and 330).
- **Lines 855–856**: Blank line and closing brace of `namespace sandyr6`.

---

## 3. `src/core/memory_budget.hpp` (Lines 1–62)

### Purpose
Declares `SystemMemSnapshot` and the process-wide `MemoryBudget` singleton, which prevents out-of-memory thrashing/OOM-killer crashes on a 10 GB DDR3 system where Manjaro Linux, Wayfire, and Intel HD Graphics 3000 unified VRAM share the same physical RAM pool.

### Relationships in SandyR6
- **Implemented by**: `src/core/memory_budget.cpp`.
- **Called by**:
  - `src/core/scene.cpp`: updates `set_mesh_bytes`, `set_gpu_bytes`, `set_undo_bytes`, reads `undo_ceiling_bytes()`, checks `can_allocate()` on duplication.
  - `src/core/stl_io.cpp` & `src/core/obj_io.cpp`: pre-checks `can_allocate()` before loading large STL/OBJ files and formats error messages with `format_bytes()`.
  - `src/core/mesh_ops.cpp`: pre-checks `can_allocate()` before memory-multiplying operations (subdivide ×4, shell/hollow ×2, array duplicate ×N, merge).
  - `src/core/supports.cpp` & `src/core/slicer_cxdlpv4.cpp`: pre-checks `can_allocate()` before generating support geometry or serializing `.cxdlpv4` files.
  - `src/ui/main_window.cpp`: displays live tracked RAM, RSS, and available RAM in the memory dock & status bar, and lets the user adjust `set_app_ceiling_bytes()`.
  - `tests/test_core.cpp`: verifies `/proc` system memory query and `format_bytes()`.

### Line-by-Line Walkthrough

#### Lines 1–16: Guard, Includes, Namespace, and `SystemMemSnapshot`
```cpp
1: #pragma once
2:
3: #include <atomic>
4: #include <cstddef>
5: #include <cstdint>
6: #include <string>
7:
8: namespace sandyr6 {
9:
10: // Tracks memory usage explicitly against the 10 GB DDR3 system RAM budget
11: // (leaving safe headroom for Manjaro Linux, Wayfire, and Intel HD 3000 unified VRAM).
12: struct SystemMemSnapshot {
13:     uint64_t total_ram_bytes = 10ULL * 1024 * 1024 * 1024;
14:     uint64_t available_ram_bytes = 0;
15:     uint64_t process_rss_bytes = 0;
16: };
```
- **Lines 1–8**: `#pragma once`, standard headers (`<atomic>` for lock-free thread-safe counters, `<cstdint>` for exact 64-bit unsigned `uint64_t`, `<string>`), and `namespace sandyr6`.
- **Lines 10–16 (`SystemMemSnapshot`)**: Plain data struct holding a point-in-time snapshot from Linux `/proc`:
  - `total_ram_bytes`: defaults to `10 GiB` (`10ULL * 1024 * 1024 * 1024` — the `ULL` suffix forces 64-bit unsigned arithmetic so `10 * 1024^3` doesn't overflow 32-bit `int`!) in case `/proc/meminfo` cannot be opened.
  - `available_ram_bytes`: kernel's `MemAvailable` estimate (free + reclaimable page cache).
  - `process_rss_bytes`: Resident Set Size of `sandyr6` (physical RAM pages currently mapped to this process).

#### Lines 17–62: `MemoryBudget` Singleton Class
```cpp
17:
18: class MemoryBudget {
19: public:
20:     // Default working ceiling: 6.5 GiB out of 10 GB DDR3 (reserves ~3.5 GiB for OS + Wayfire + HD 3000 shared VRAM)
21:     static constexpr uint64_t kDefaultSystemBudgetBytes = 10ULL * 1024 * 1024 * 1024;
22:     static constexpr uint64_t kDefaultAppCeilingBytes   = 6656ULL * 1024 * 1024; // 6.5 GiB
23:     static constexpr uint64_t kDefaultUndoCeilingBytes  = 1536ULL * 1024 * 1024; // 1.5 GiB
24:
25:     static MemoryBudget& instance();
26:
27:     void set_app_ceiling_bytes(uint64_t bytes) { app_ceiling_.store(bytes); }
28:     uint64_t app_ceiling_bytes() const { return app_ceiling_.load(); }
29:
30:     void set_undo_ceiling_bytes(uint64_t bytes) { undo_ceiling_.store(bytes); }
31:     uint64_t undo_ceiling_bytes() const { return undo_ceiling_.load(); }
32:
33:     void set_mesh_bytes(uint64_t bytes) { mesh_bytes_.store(bytes); }
34:     void set_gpu_bytes(uint64_t bytes)  { gpu_bytes_.store(bytes); }
35:     void set_undo_bytes(uint64_t bytes) { undo_bytes_.store(bytes); }
36:
37:     uint64_t mesh_bytes() const { return mesh_bytes_.load(); }
38:     uint64_t gpu_bytes() const  { return gpu_bytes_.load(); }
39:     uint64_t undo_bytes() const { return undo_bytes_.load(); }
40:     uint64_t total_tracked_bytes() const {
41:         return mesh_bytes_.load() + gpu_bytes_.load() + undo_bytes_.load();
42:     }
43:
44:     // Check if allocating `additional_bytes` stays within our DDR3 RAM budget
45:     bool can_allocate(uint64_t additional_bytes) const;
46:
47:     // Reads real Linux /proc/meminfo & /proc/self/statm
48:     static SystemMemSnapshot query_system_memory();
49:
50:     static std::string format_bytes(uint64_t bytes);
51:
52: private:
53:     MemoryBudget() = default;
54:
55:     std::atomic<uint64_t> app_ceiling_{kDefaultAppCeilingBytes};
56:     std::atomic<uint64_t> undo_ceiling_{kDefaultUndoCeilingBytes};
57:     std::atomic<uint64_t> mesh_bytes_{0};
58:     std::atomic<uint64_t> gpu_bytes_{0};
59:     std::atomic<uint64_t> undo_bytes_{0};
60: };
61:
62: } // namespace sandyr6
```
- **Lines 20–23**: Compile-time constants defining the default RAM partitions:
  - `10 GiB` total hardware target,
  - `6656 MiB = 6.5 GiB` application ceiling (leaving ~3.5 GiB for Linux, Wayfire, and Intel HD 3000 shared graphics memory),
  - `1536 MiB = 1.5 GiB` maximum undo/redo snapshot history (enforced in `Scene::trim_undo_stack()`).
- **Line 25**: Singleton accessor returning a reference to the unique global `MemoryBudget` instance.
- **Lines 27–42**: Inline lock-free atomic getters and setters for the two ceilings and three tracked pools (`mesh_bytes_` CPU SoA arrays, `gpu_bytes_` estimated OpenGL VBOs, `undo_bytes_` serialized history snapshots) plus their sum `total_tracked_bytes()`. Using `std::atomic<uint64_t>` prevents C++ data races if a background slicing/OpenMP thread checks `can_allocate()` while the GUI timer refreshes the memory HUD.
- **Lines 44–50**: Declarations for `can_allocate()`, `query_system_memory()`, and `format_bytes()`, implemented in `memory_budget.cpp`.
- **Lines 52–60**: Private default constructor enforcing the singleton pattern, and the five atomic 64-bit member fields.
- **Lines 61–62**: Blank line and closing brace of `namespace sandyr6`.

---

## 4. `src/core/memory_budget.cpp` (Lines 1–76)

### Purpose
Implements the `MemoryBudget` singleton, the two-tier allocation safety check, real Linux `/proc` filesystem introspection, and human-readable IEC byte formatting (`B`, `KiB`, `MiB`, `GiB`).

### Relationships in SandyR6
- **Calls**: Linux kernel pseudo-files `/proc/meminfo` and `/proc/self/statm`, POSIX `sysconf(_SC_PAGESIZE)`, C standard `std::sscanf` and `std::snprintf`.
- **Called by**: Every memory-sensitive subsystem listed under `memory_budget.hpp`.

### Line-by-Line Walkthrough

#### Lines 1–14: Includes and Myers Singleton
```cpp
1: #include "core/memory_budget.hpp"
2:
3: #include <cstdio>
4: #include <fstream>
5: #include <sstream>
6: #include <unistd.h>
7:
8: namespace sandyr6 {
9:
10: MemoryBudget& MemoryBudget::instance() {
11:     static MemoryBudget inst;
12:     return inst;
13: }
```
- **Lines 1–7**: Includes matching header, `<cstdio>` (`std::sscanf`, `std::snprintf`), `<fstream>` (`std::ifstream`), `<sstream>`, and POSIX `<unistd.h>` (`sysconf`, `_SC_PAGESIZE`).
- **Lines 10–13 (Myers Singleton)**: A function-local `static MemoryBudget inst;` is constructed lazily on first call and destroyed cleanly at program exit. Since C++11, the compiler emits an atomic guard variable around function-local `static` initialization, making `instance()` completely thread-safe.

#### Lines 15–27: Two-Tier Allocation Guard (`can_allocate`)
```cpp
15: bool MemoryBudget::can_allocate(uint64_t additional_bytes) const {
16:     uint64_t projected = total_tracked_bytes() + additional_bytes;
17:     if (projected > app_ceiling_.load()) {
18:         return false;
19:     }
20:     SystemMemSnapshot sys = query_system_memory();
21:     // Always keep at least 512 MiB free for Manjaro + Wayfire + HD 3000 compositor surfaces
22:     constexpr uint64_t kSafetyReserve = 512ULL * 1024 * 1024;
23:     if (sys.available_ram_bytes > 0 && additional_bytes + kSafetyReserve > sys.available_ram_bytes) {
24:         return false;
25:     }
26:     return true;
27: }
```
- **Lines 16–19 (Tier 1 — App Ceiling)**: Fast check against SandyR6's internal budget (`mesh + gpu + undo + additional_bytes <= app_ceiling_`). Rejects oversized allocations immediately without touching `/proc`.
- **Lines 20–26 (Tier 2 — Live OS Headroom)**: Queries real kernel `MemAvailable` via `query_system_memory()`. Even if SandyR6 itself is under 6.5 GiB, another program (e.g., Firefox or Blender running alongside) might have consumed most of the 10 GB DDR3! Line 23 refuses the allocation whenever `additional_bytes + 512 MiB > MemAvailable`, preserving a hard 512 MiB floor so the Wayfire compositor and Intel HD 3000 driver stay responsive. (Checking `sys.available_ram_bytes > 0` ensures non-Linux environments without `/proc/meminfo` don't spuriously reject everything.)

#### Lines 28–57: Linux `/proc` Introspection (`query_system_memory`)
```cpp
29: SystemMemSnapshot MemoryBudget::query_system_memory() {
30:     SystemMemSnapshot snap;
31:     std::ifstream meminfo("/proc/meminfo");
32:     if (meminfo.is_open()) {
33:         std::string line;
34:         while (std::getline(meminfo, line)) {
35:             if (line.rfind("MemTotal:", 0) == 0) {
36:                 uint64_t kb = 0;
37:                 std::sscanf(line.c_str(), "MemTotal: %llu kB", reinterpret_cast<unsigned long long*>(&kb));
38:                 snap.total_ram_bytes = kb * 1024ULL;
39:             } else if (line.rfind("MemAvailable:", 0) == 0) {
40:                 uint64_t kb = 0;
41:                 std::sscanf(line.c_str(), "MemAvailable: %llu kB", reinterpret_cast<unsigned long long*>(&kb));
42:                 snap.available_ram_bytes = kb * 1024ULL;
43:             }
44:         }
45:     }
46:
47:     std::ifstream statm("/proc/self/statm");
48:     if (statm.is_open()) {
49:         uint64_t size_pages = 0, rss_pages = 0;
50:         statm >> size_pages >> rss_pages;
51:         long page_size = sysconf(_SC_PAGESIZE);
52:         if (page_size > 0) {
53:             snap.process_rss_bytes = rss_pages * static_cast<uint64_t>(page_size);
54:         }
55:     }
56:     return snap;
57: }
```
- **Lines 30–45 (Reading `/proc/meminfo`)**: On Linux, `/proc` is a virtual filesystem (`procfs`) synthesized directly by the kernel in memory — reading it incurs zero disk I/O.
  - Iterates line by line; `line.rfind("MemTotal:", 0) == 0` is the fast C++17/20 prefix check (starts looking backward from index 0, so it only inspects position 0).
  - Parses the integer value with `std::sscanf` (`%llu` matches `unsigned long long*`; note that Linux `/proc/meminfo` writes `"kB"` to mean binary KiB = 1024 bytes, so multiplying by `1024ULL` yields exact bytes).
  - Captures both `MemTotal:` and `MemAvailable:` (Linux 3.14+ kernel estimate of usable memory without swapping).
- **Lines 47–56 (Reading `/proc/self/statm`)**: `/proc/self/statm` exposes seven space-separated page counts for the current process: `size resident shared text lib data dt`.
  - **Lines 49–50**: Reads field 1 (`size_pages`, virtual address space) and field 2 (`rss_pages`, physical resident pages).
  - **Lines 51–54**: Queries the OS hardware page size via POSIX `sysconf(_SC_PAGESIZE)` (4096 bytes on x86-64) rather than hardcoding `4096`, and multiplies `rss_pages * page_size` to get exact resident bytes.

#### Lines 58–76: Human-Readable Byte Formatter (`format_bytes`) and File Close
```cpp
59: std::string MemoryBudget::format_bytes(uint64_t bytes) {
60:     char buf[64];
61:     constexpr double kKiB = 1024.0;
62:     constexpr double kMiB = kKiB * 1024.0;
63:     constexpr double kGiB = kMiB * 1024.0;
64:     if (bytes >= static_cast<uint64_t>(kGiB)) {
65:         std::snprintf(buf, sizeof(buf), "%.2f GiB", static_cast<double>(bytes) / kGiB);
66:     } else if (bytes >= static_cast<uint64_t>(kMiB)) {
67:         std::snprintf(buf, sizeof(buf), "%.1f MiB", static_cast<double>(bytes) / kMiB);
68:     } else if (bytes >= static_cast<uint64_t>(kKiB)) {
69:         std::snprintf(buf, sizeof(buf), "%.1f KiB", static_cast<double>(bytes) / kKiB);
70:     } else {
71:         std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
72:     }
73:     return buf;
74: }
75:
76: } // namespace sandyr6
```
- **Lines 59–74**: Formats an unsigned byte count into a fixed 64-byte stack buffer using bounds-checked `std::snprintf` (eliminating buffer overflows) and binary IEC powers of 1024:
  - `>= 1 GiB`: 2 decimal places (`"6.50 GiB"`),
  - `>= 1 MiB`: 1 decimal place (`"128.4 MiB"`),
  - `>= 1 KiB`: 1 decimal place (`"42.0 KiB"`),
  - `< 1 KiB`: exact integer bytes (`"512 B"`).
  Note that `std::setlocale(LC_NUMERIC, "C")` in `src/main.cpp` line 57 ensures `snprintf` consistently prints `.` as the decimal point regardless of desktop locale.
- **Lines 75–76**: Blank line and closing brace of `namespace sandyr6`.
