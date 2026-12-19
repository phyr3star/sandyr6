# SandyR6 v0.7 — Complete Technical Guide & Developer Textbook
### *(Assuming Only Basic C Knowledge — From Raw Bytes & Pointers to Full C++20, AVX 1.0, ARM64 NEON, OpenGL 3.3 / ES 3.2, Qt 6, and Offline Halot R6 WiFi Control)*

Welcome! This guide was written so that **if you know basic C** (variables, `if`/`for`, `struct`, arrays, pointers `*`, addresses `&`, `malloc`/`free`, and functions), you can read **every single line of SandyR6**, truly understand *why* it is built the way it is, and confidently **modify, extend, and improve the software yourself**.

Whenever a C++20, SIMD, GPU, Qt, Android/JNI, or physics concept appears, we translate it directly back into plain C mechanics so there is **zero "magic"**.

---

## How to Read This Documentation Suite

| Document | Best For |
|---|---|
| **[USER_MANUAL.md](USER_MANUAL.md)** | Learning how to *use* SandyR6, all transforms/modifiers, the 5-tab Resin & Engineering Lab, the 3D UV Light Simulator, the Offline Halot R6 Companion, and Android apps. |
| **[MODELING_GUIDE.md](MODELING_GUIDE.md)** | Dedicated visual-intuition handbook for turning basic primitives into complex 3D sculpted forms. |
| **[TECHNICAL_GUIDE.md](TECHNICAL_GUIDE.md)** *(this file)* | Complete **C → C++20 / SIMD / OpenGL / Qt / Android** textbook, full system architecture, chapter map, and **"How to Hack on SandyR6 Yourself" Cookbook**. |
| **[code_walkthrough/00..12](code_walkthrough/00_build_and_entry.md)** | 13 deep-dive chapters walking through every source file in the entire repository in dependency order. |

---

# Part I — Building Up From Basic C (Everything Else Explained From Scratch)

If you have written basic C programs with `int`, `float`, `struct`, `malloc`, and `for` loops, you already understand **90% of what the CPU actually executes** in SandyR6. Everything in C++20, Qt, OpenGL, and SIMD is built directly on top of those C primitives.

---

## 1. Exact-Width Types, Bytes, Endianness & IEEE-754 Floats

In C, `int` or `long` can vary in size across compilers and operating systems. Because SandyR6 reads and writes exact binary formats (`.stl` and Creality `.cxdlpv4`) and feeds 256-bit CPU vector registers, we almost always use **fixed-width types** from `<cstdint>` (C's `<stdint.h>`):

| Type | Size | Range / Purpose in SandyR6 |
|---|---|---|
| `uint8_t` | 1 byte | Raw file bytes, 7-bit grayscale UV slice pixels (`0..127`), RLE byte streams, WebSocket frame headers. |
| `uint16_t` | 2 bytes | RGB565 touchscreen preview pixels (`5` bits R, `6` bits G, `5` bits B), Halot R6 LCD resolution (`1620`, `2560`), binary STL attribute counts. |
| `uint32_t` | 4 bytes | Triangle vertex indices (`i0, i1, i2`), `.cxdlpv4` byte offsets, IEEE 802.3 CRC-32 checksums. |
| `uint64_t` | 8 bytes | Unique `SceneObject::id`, process-wide monotonic `Mesh::revision`, RAM byte counters, packed edge keys `(u << 32) | v`. |
| `float` | 4 bytes | IEEE-754 single-precision float (`1` sign bit + `8` exponent bits + `23` mantissa bits ≈ 7 decimal digits). Ideal for millimeter 3D coordinates and fits **8 per AVX register** or **4 per NEON register**. |
| `double` | 8 bytes | IEEE-754 double-precision float (~15 decimal digits). Used for summing millions of triangle volumes/areas without rounding drift, CSG BSP plane splits, and time totals. |

### Endianness (Byte Order on Disk vs. Network)
Suppose you store the 32-bit integer `0x12345678` into 4 consecutive bytes in RAM:
- **Little-Endian (LE)** (both x86-64 Intel and ARM64 Android CPUs use this natively): `[0x78, 0x56, 0x34, 0x12]` (least-significant byte first). Used by Binary `.stl` and the body of `.cxdlpv4`.
- **Big-Endian (BE)** ("network byte order"): `[0x12, 0x34, 0x56, 0x78]` (most-significant byte first). Used by the `.cxdlpv4` prefix (`magic_len`, `version`, `machine_len`), the `.cxdlpv4` CRC-32 footer, and RFC 6455 WebSocket payload lengths!

**Why SandyR6 NEVER casts a raw `uint8_t*` file buffer directly to a `struct*`:**
1. The compiler can insert invisible padding bytes between `struct` fields.
2. Unaligned pointer casts and type-punning via `(float*)&my_u32` violate C/C++ **strict aliasing** rules (causing subtle `-O3` optimizer bugs).
3. Instead, SandyR6 uses explicit byte-shift helpers (`put_u32_le`, `put_u32_be`, `get_u32_le`, `get_u32_be`) and `std::memcpy(&f, &u, 4)` (which GCC/Clang compiles down to a single 0-cost CPU register move!).

### How IEEE-754 Floats Enable Our Fast AVX 1.0 `exp(x)` Trick
Every `float` in memory has this exact 32-bit layout:
```
bit 31      bits 30..23 (8 bits)         bits 22..0 (23 bits)
[ Sign ]  [ Biased Exponent (e + 127) ]  [ Fraction / Mantissa ]
```
The mathematical value is $(-1)^{\text{sign}} \times 2^{(e)} \times (1.\text{mantissa}_2)$.
Look what happens if the mantissa is all zeros (`0`) and you put the integer `(k + 127)` into bits `30..23` by shifting left by 23 bits:
```c
uint32_t bits = (uint32_t)(k + 127) << 23;
float pow2k;
memcpy(&pow2k, &bits, 4); // pow2k is EXACTLY 2^k with ZERO calls to powf()!
```
You will see this exact bit-shift trick inside `avx_eval_jacobs_exposure_curve` and `avx_eval_support_thickness_curve` (`src/core/avx_math.cpp`), computing 8 exponentials in parallel on Sandy Bridge using pure AVX 1.0 + SSE2!

---

## 2. Every C++20 Feature Used in SandyR6 — Translated Directly Into Plain C

C++ looks intimidating at first only because it hides familiar C patterns behind shorter syntax. Here is a 1-to-1 dictionary of **every single C++ construct** you will encounter in SandyR6:

### 2.1 `namespace sandyr6 { ... }`
In C, if two libraries both define `struct Mesh`, the linker fails with a duplicate symbol error — so C programmers prefix everything (`sandyr6_mesh_clear(...)`).
In C++, `namespace sandyr6 { ... }` automatically prefixes every symbol inside it at compile time. Inside `src/core/*.cpp`, we wrap code in `namespace sandyr6 { ... }` so we can write `Mesh` instead of `sandyr6::Mesh`.

### 2.2 Structs with Member Functions & `this`
In C:
```c
struct Vec3 { float x, y, z; };
float vec3_dot(const struct Vec3* self, const struct Vec3* o) {
    return self->x * o->x + self->y * o->y + self->z * o->z;
}
```
In C++ (`src/core/avx_math.hpp`):
```cpp
struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f; // default member initializers!
    float dot(const Vec3& o) const {
        return x * o.x + y * o.y + z * o.z;
    }
};
```
Under the hood, the compiler literally compiles `a.dot(b)` into `Vec3_dot(&a, &b)`!
- The trailing `const` means "`this` is a `const Vec3*` — this function promises not to modify `x, y, z`."
- `operator+`, `operator*`, etc. are just ordinary functions that let you write `a + b` instead of `vec3_add(a, b)`.

### 2.3 References (`T&` and `const T&`)
A **reference** `const Mesh& m` is literally a C pointer `const Mesh* m` that:
1. Cannot be `NULL` (it always refers to a valid object).
2. Uses `.` instead of `->`, and requires no `&` at the call site.
- **Rule of thumb in SandyR6**:
  - Pass large structs read-only as `const Mesh&` (zero copy, just passes an 8-byte pointer).
  - Pass outputs or things you mutate as `Mesh&` (or `Mesh*` when `nullptr` means "optional / not provided").
  - Pass tiny values (`int`, `float`, `uint64_t`) by value.

### 2.4 RAII (Constructors & Destructors — Why You Rarely See `free()`)
In C, forgetting `free(ptr)` leaks RAM, and calling `free(ptr)` twice crashes the program.
In C++, a struct/class can have:
- A **constructor** `MyType(...)` that runs automatically when the variable is created.
- A **destructor** `~MyType()` that runs automatically the exact moment the variable leaves its `{ ... }` scope (even on early `return`!).

This pattern is called **RAII (Resource Acquisition Is Initialization)**. SandyR6 uses it everywhere:
- `AlignedVector<float>` allocates 32-byte aligned memory via `posix_memalign` and **automatically calls `std::free`** when the `Mesh` is destroyed.
- `std::lock_guard<std::mutex> lk(mtx);` locks a mutex on entry and **automatically unlocks** when the function returns (impossible to forget!).
- `std::unique_ptr<BspNode>` owns a heap-allocated CSG tree node and **automatically frees the entire subtree** when destroyed.

### 2.5 Standard Containers (What They Really Are in C)
| C++ Type | Plain C Equivalent Under the Hood | Where SandyR6 Uses It |
|---|---|---|
| `std::vector<T>` | `struct { T* data; size_t size; size_t cap; }` with auto-`realloc` and auto-`free`. Contiguous in RAM! | `Scene::objects_`, `SupportPin` lists, RLE byte buffers, triangle area arrays. |
| `AlignedVector<T>` | `std::vector<T, AlignedAllocator<T, 32>>` — same contiguous array, guaranteed 32-byte aligned for AVX! | `Mesh::vx, vy, vz, i0, i1, i2, fnx, fny, fnz`. |
| `std::array<float, 8>` | Literally `struct { float data[8]; };` on the stack, zero heap allocation, knows `.size()`. | 8-point AVX/NEON curves (`curve_exposures_s`, `curve_cure_s`, `curve_safe_n`). |
| `std::string` | Contiguous `char*` buffer with length, capacity, and auto-`free` (`.c_str()` gives a C `const char*`). | Object names, file paths, engineering advice messages, JSON strings. |
| `std::unordered_map<K, V>` | Dynamic hash table mapping key `K` → value `V` in $O(1)$ average time. | Spatial vertex welding (`QuantKey -> uint32_t`), GPU VBO cache (`object_id -> MeshGpuBuffer`). |
| `std::unique_ptr<T>` | Single raw pointer `T*` (8 bytes, zero overhead) that calls `delete` in its destructor. | OpenGL shaders (`mesh_shader_`), CSG `BspNode` trees. |

### 2.6 `enum class` (Scoped Strongly-Typed Enums)
In C, `enum Color { Red, Blue };` leaks `Red` into the global scope and implicitly converts to `int`.
In C++, `enum class ResinType : int { Standard = 0, PlantBased = 1, ... };` keeps names scoped (`ResinType::Standard`) so two enums can both have `Low`/`Moderate`/`High` without colliding, and forces explicit `static_cast<int>(...)` when converting to/from Qt combo box indices or JNI `jint`.

### 2.7 Templates (`template <typename T>`)
A template is **compile-time copy-paste** performed by the compiler. When we write `AlignedAllocator<float, 32>` and `AlignedAllocator<uint32_t, 32>`, the compiler generates two completely separate, zero-overhead C-speed implementations — one for `float*` and one for `uint32_t*`.

### 2.8 Lambdas (`[this](int idx) { ... }`)
You will see lambdas heavily in `src/ui/main_window.cpp` and `src/core/structural_calc.cpp`:
```cpp
connect(btn, &QPushButton::clicked, this, [this]() {
    update_uv_light_simulation();
});
```
In plain C terms, a lambda is **just an anonymous local `struct` holding the captured variables (`[this]`) plus a function pointer**! The brackets `[...]` specify what local variables from the surrounding function are copied into that tiny struct:
- `[]` — captures nothing (behaves like a pure C function pointer).
- `[&]` — captures local variables by reference (like passing pointers to stack variables).
- `[this]` — captures the `MainWindow* this` pointer so the callback can call methods on `MainWindow`.
- `[this, x, y, z]` — captures `this` plus copies of `x`, `y`, `z`.

### 2.9 Move Semantics (`std::move`)
In C, returning a giant array from a function without copying it requires passing an out-pointer. In C++, `Mesh m = std::move(temp_mesh);` simply **steals the 3 internal pointers (`data, size, cap`)** from `temp_mesh` and sets `temp_mesh`'s pointers to `nullptr` — transferring a 500,000-triangle mesh in **~10 nanoseconds with zero bytes copied**!

### 2.10 Locale-Safe Parsing (`<charconv>` vs. `sscanf`/`atof`)
Why did `.obj` loading once fail on systems with Spanish/European locales (`LC_NUMERIC=es_CL.UTF-8`)?
Because C's `strtof`/`sscanf` expects a **comma** (`1,5`) instead of a **dot** (`1.5`) when Qt initializes the OS locale!
SandyR6 solves this permanently using C++17 `std::from_chars` (`<charconv>`) on Desktop and a tiny hand-written ASCII decimal parser on Android NDK — both are **100% locale-independent, zero-allocation, and faster than `strtof`**.

---

## 3. Memory Alignment, Cache Lines & AoS vs. SoA

Your target laptop CPU (**Intel Core i5-2520M**, Sandy Bridge) has:
- **32 KB L1 data cache per core**, organized into **64-byte cache lines**.
- **10 GB DDR3 RAM** shared between CPU and Intel HD Graphics 3000 GPU.

### Array-of-Structures (AoS) — Classic C (Slow for SIMD)
```c
struct Vertex { float x, y, z; }; // 12 bytes
struct Vertex verts[100000];
// RAM: [x0 y0 z0 | x1 y1 z1 | x2 y2 z2 | ...]
```
To transform 8 vertices with AVX, the CPU would have to shuffle and untangle `x0..x7` out of 8 scattered locations.

### Structure-of-Arrays (SoA) — SandyR6's `Mesh` (Fast for AVX & NEON!)
```cpp
struct Mesh {
    AlignedVector<float> vx, vy, vz;     // 32-byte aligned!
    AlignedVector<float> vnx, vny, vnz;  // Smooth vertex normals
    AlignedVector<uint32_t> i0, i1, i2;  // Triangle indices
    AlignedVector<float> fnx, fny, fnz;  // Per-face unit normals
};
// RAM:
// vx: [x0 x1 x2 x3 x4 x5 x6 x7 | x8 x9 ...]  <-- 1 single _mm256_loadu_ps!
// vy: [y0 y1 y2 y3 y4 y5 y6 y7 | y8 y9 ...]  <-- 1 single _mm256_loadu_ps!
// vz: [z0 z1 z2 z3 z4 z5 z6 z7 | z8 z9 ...]  <-- 1 single _mm256_loadu_ps!
```
One 256-bit AVX load grabs **8 consecutive X coordinates** in 1 cycle with zero shuffling. On Android ARM64 NEON, the exact same SoA layout lets `vld1q_f32` grab **4 consecutive X coordinates** cleanly!

---

## 4. SIMD Demystified: Intel Sandy Bridge AVX 1.0 vs. ARMv8.2-A NEON

**SIMD** stands for **Single Instruction, Multiple Data**. Instead of executing `c = a + b` on 1 float at a time, the CPU executes the **exact same instruction on 8 floats (AVX) or 4 floats (NEON) simultaneously**.

### Intel Core i5-2520M (Sandy Bridge) — Strict AVX 1.0 Rules
Sandy Bridge introduced **AVX 1.0** (`256-bit` floating-point registers `ymm0..ymm15`, type `__m256` from `<immintrin.h>`), **SSE4.2**, and **POPCNT**.
**CRITICAL HARDWARE LIMITATION**: Sandy Bridge does **NOT** have:
- **AVX2** (no 256-bit integer math like `_mm256_add_epi32`, `_mm256_slli_epi32`, or hardware `_mm256_i32gather_ps`!)
- **FMA** (no fused multiply-add `_mm256_fmadd_ps`!)

If even a single AVX2 or FMA instruction sneaks into the compiled binary, the i5-2520M immediately crashes with `SIGILL (Illegal Instruction)`!
That is why:
1. `CMakeLists.txt` locks the compiler flags:
   ```cmake
   -march=sandybridge -mtune=sandybridge -mavx -msse4.2 -mpopcnt -mno-avx2 -mno-fma -fno-math-errno
   ```
2. Whenever our AVX 1.0 `exp()` kernels need integer exponent bit-shifts (`(k + 127) << 23`), we split the 256-bit `__m256i` into **two 128-bit SSE2 halves** (`_mm256_castsi256_si128` + `_mm256_extractf128_si256`), shift them with 128-bit SSE2 `_mm_add_epi32` / `_mm_slli_epi32`, and recombine them with `_mm256_insertf128_si256`!
3. After every release build, we audit the compiled binary with `objdump`:
   ```bash
   objdump -d build/sandyr6 | grep -cE '\b(vfmadd|vfmsub|vfnmadd|vfnmsub|vpgather|vpermd|vpermq|vpsllvd|vpsrlvd)\b'
   # MUST print 0!
   ```

### Android Target (vivo V60 Lite 5G — MediaTek Dimensity 7360-Turbo) — ARMv8.2-A NEON
On ARM64 (`arm64-v8a`), there are 32 vector registers `v0..v31` (**128 bits = 4 floats**, type `float32x4_t` from `<arm_neon.h>`), AND ARMv8.2-A **does** have hardware FMA (`vfmaq_f32`), hardware `sqrt` (`vsqrtq_f32`), hardware `div` (`vdivq_f32`), and hardware IEEE 802.3 CRC-32 (`__crc32d`, `__crc32b`)!

To avoid duplicating 15,000 lines of geometry/slicer/engineering C++ code, `sandyr6-android/app/src/main/cpp/core/avx_math.hpp` is a **100-line forwarding header** that forwards every `avx_*()` call straight to `neon_*()` in `core/neon_math.cpp`!

---

## 5. Concurrency, Thread Safety & The Qt GUI Rule

SandyR6 uses three complementary kinds of parallelism:
1. **OpenMP (`#pragma omp parallel for`)**: Splits heavy `for` loops (like transforming 250k vertices, slicing 400 Halot R6 layers, or tracing UV shadow rays across 24k triangles) automatically across all 4 CPU threads on i5-2520M (or 8 cores on Dimensity 7360-Turbo).
2. **Background `std::thread` + `std::atomic`**: When you click **Slice & Preview** or **Export `.cxdlpv4`**, slicing runs in a background `std::thread`. The UI thread stays responsive at 60 FPS so Wayfire never marks the app as "Not Responding", polling a lock-free `std::atomic<std::size_t>` progress counter and allowing instant cancellation via `std::atomic<bool> cancel{false}`.
3. **Android `std::mutex` (`EngineState::mtx`)**: On Android, three threads touch the C++ scene (Kotlin UI thread, `bgExec` background worker, and `GLSurfaceView` OpenGL ES render thread). Every JNI call acquires `std::lock_guard<std::mutex> lk(eng().mtx);` so the GL thread never draws a half-mutated mesh!

**Golden Qt Rule**: NEVER call a Qt widget method (`label->setText(...)`, `viewport->update()`) from a background thread — ONLY from the main GUI thread!

---

## 6. 3D Graphics Pipeline (OpenGL 3.3 Core & OpenGL ES 3.2)

If you have never written OpenGL before, think of the GPU as a **separate massively parallel computer** that only understands flat arrays of `float`s and tiny C-like programs called **shaders**:

1. **Upload geometry once into a VBO (Vertex Buffer Object)**:
   - `ensure_mesh_uploaded()` flattens our indexed SoA `Mesh` into a single `std::vector<float>` of `[px, py, pz, nx, ny, nz]` per triangle corner and copies it to GPU RAM via `glBufferData`.
   - It caches this VBO per `object_id` and **only re-uploads when `obj.mesh.revision` changes**. Because `Mesh::revision` comes from a globally unique `std::atomic<uint64_t>` counter (`Mesh::next_revision()`), edits, support rebuilds, and Undo/Redo can **never** suffer a stale-revision cache collision!
2. **Describe the memory layout with a VAO (Vertex Array Object)**:
   - `glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6*sizeof(float), (void*)0)` tells the GPU: "Attribute 0 (`aPos`) is 3 floats at offset 0, stepping 6 floats per vertex."
   - `glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6*sizeof(float), (void*)(3*sizeof(float)))` tells the GPU: "Attribute 1 (`aNormal`) is 3 floats at offset 12 bytes."
3. **Vertex Shader (runs once per vertex)**:
   - Multiplies every local vertex position `aPos` by the 4×4 matrix chain `uMVP = Projection * View * Model`, mapping 3D millimeter space `(X, Y, Z)` onto 2D screen coordinates `[-1, +1]`.
4. **Fragment Shader (runs once per screen pixel inside each triangle)**:
   - Computes 3-point CAD studio lighting (key light + fill light + sky/ground hemisphere + specular highlight + selection rim glow), Chitubox red overhang warnings (`N.z < uOverhangCos`), OR in our **UV Simulator**, renders the per-triangle **UV Irradiance Heatmap** (`kUvHeatVertSrc` / `kUvHeatFragSrc`, `9` floats/vertex: `pos3 + normal3 + rgb3`)!
5. **Line Pass (`line_shader_`)**:
   - Draws the Halot R6 build plate grid, 160 mm volume cage, selection bounding boxes, Move/Rotate/Scale 3D gizmos, manual support hover previews, and the **3D UV Light Source orb, spotlight beam cone, drop-line, and 360° turntable ring**!

---

## 7. Qt 6 Signals & Slots (Translated to C Callbacks)

In plain C, if a button wants to notify your window when clicked, you register a function pointer callback `button_set_onclick(btn, my_handler, window_ptr)`.
Qt 6 wraps that cleanly with **`signals:`**, **`slots:`**, and **`connect(...)`**:
- Any class inheriting `QObject` with the `Q_OBJECT` macro (`ViewportWidget`, `MainWindow`, `HalotWifiClient`, `CompanionWindow`) is scanned automatically by CMake (`CMAKE_AUTOMOC ON`) to generate hidden glue code.
- `connect(sender, &Sender::signalName, receiver, &Receiver::slotName);` wires them with compile-time type safety!
- **Preventing Infinite Loops (`blockSignals`)**: When 4 Engineering Lab tabs stay synchronized (e.g., changing Creality Resin Preset in Anti-Snap updates Exposure, Strength, and Post-Cure), setting `combo->setCurrentIndex(idx)` would normally fire `currentIndexChanged` again and cause an infinite recursion loop! Calling `combo->blockSignals(true); combo->setCurrentIndex(idx); combo->blockSignals(false);` temporarily mutes the signal while updating the widget cleanly.

---

# Part II — Whole-Program Architecture (SandyR6 v0.7)

```mermaid
flowchart TD
    subgraph Desktop["Desktop Apps (Manjaro Linux / Wayfire / Sandy Bridge AVX 1.0)"]
        MAIN["src/main.cpp\n(CLI OBJ->STL / Wayland / GL 3.3)"] --> MW["src/ui/main_window.*\n(Qt6 CAD UI, Inspector + 5-Tab Resin & Engineering Lab Dock)"]
        MW --> VP["src/ui/viewport.*\n(OpenGL 3.3 Core: CAD Mesh, Gizmos, Overhangs, UV Heatmap & Lamp Gizmo)"]
        COMP_MAIN["sandyr6-companion/src/main.cpp"] --> COMP_WIN["companion_window.*\n(Hero HUD, Ref-Rem Elapsed, 196px Miniature & Slice, .cxdlpv4 Patcher)"]
        COMP_WIN --> WIFI["halot_wifi_client.* & halot_websocket.*\n(RFC-1918 LAN Guard, RFC 6455 WS :18188, DES Auth, qCompress Upload, Sim)"]
        COMP_WIN --> CXDOC["cxdlpv4_document.*\n(RLE Decode, RGB565 Thumb, Peak-Peel Scan, Offline Patch)"]
    end

    subgraph Core["Shared Qt-Free C++20 Core (libsandyr6_core.a — Reused Verbatim on Android!)"]
        SC["core/scene.*\n(SceneObject, SceneGroup, Reorder, Multi-Select, AVX Pick, Auto Copy, Undo)"]
        MESH["core/mesh.*\n(32B-Aligned SoA Mesh, Atomic Revision, Watertight Check)"]
        PRIM["core/primitives.*\n(7 Watertight Primitives)"]
        OPS["core/mesh_ops.*\n(Deformers, Sculpting, Hollow, Cut, Repair)"]
        CSG["core/csg.*\n(BSP Boolean Union / Subtract / Intersect)"]
        IO["core/stl_io.* & core/obj_io.*\n(Locale-Safe Binary/ASCII STL & Blender OBJ)"]
        SLICE["core/slicer_cxdlpv4.*\n(Non-Zero Winding Solid-Union AET Slicer, CRC-32/IEEE0, Exposure v2)"]
        SUP["core/supports.*\n(Supports Engine v3: Single-Skin, Y-Branches, Slice-Verify, Anti-Snap v2)"]
        STR["core/structural_calc.*\n(Structural Strength v2: 8 Shapes, N/kg, Creep/HDT/Cure)"]
        CURE["core/cure_calc.*\n(Average Post-Cure Time Engine: 2V/A, Psi Shadowing, Water/Heat)"]
        UVSIM["core/uv_sim.*\n(3D UV 405nm Light Source Simulator, Raycast Shadows, Turntable)"]
        SIMD["core/avx_math.* (Desktop AVX 1.0)\ncore/neon_math.* (Android ARMv8.2-A NEON)"]
        MEM["core/memory_budget.*\n(10 GB DDR3 RAM Guard & /proc/meminfo)"]
    end

    subgraph Android["Android Native Apps (vivo V60 Lite 5G / Dimensity 7360-Turbo / API 35)"]
        AND_UI["sandyr6-android Kotlin UI\n(MainActivity, CalculatorTabs 5-Tab Resin Lab, UiKit, ViewportGLView)"]
        AND_JNI["jni/native_bridge.cpp + renderer/gles3_viewport.*\n(JNI JSON Bridge + OpenGL ES 3.2 UV Heatmap & Gizmo)"]
        AND_COMP["sandyr6-companion-android\n(Kotlin WiFi Engine + ARMv8 HW IEEE-802.3 CRC32 JNI Core)"]
    end

    MW --> SC
    MW --> PRIM & OPS & CSG & IO & SLICE & SUP & STR & CURE & UVSIM
    VP --> SC & UVSIM
    CXDOC --> SLICE
    SC --> MESH & SUP & MEM
    MESH & OPS & CSG & IO & SLICE & SUP & STR & CURE & UVSIM --> SIMD
    AND_UI --> AND_JNI --> Core
    AND_COMP --> Core
```

### Repository Directory Map
- `CMakeLists.txt`, `sandyr6.desktop` — Desktop SandyR6 build & Wayland launcher.
- `src/core/` — **100% Qt-free, OpenGL-free C++20 engine** (`avx_math`, `memory_budget`, `mesh`, `primitives`, `mesh_ops`, `csg`, `stl_io`, `obj_io`, `slicer_cxdlpv4`, `supports`, `structural_calc`, `cure_calc`, `uv_sim`, `scene`).
- `src/ui/` — Desktop Qt 6 + OpenGL 3.3 Core UI (`viewport`, `main_window`).
- `tests/test_core.cpp` — 26 headless unit tests & AVX benchmarks (`ctest`).
- `sandyr6-companion/` — Standalone 100% offline desktop Creality Halot R6 WiFi Companion + `.cxdlpv4` viewer/patcher + tests.
- `sandyr6-android/` — Native Android port (Kotlin + JNI + OpenGL ES 3.2 + ARMv8.2-A NEON forwarding layer + host tests).
- `sandyr6-companion-android/` — Native Android Offline Halot R6 Companion (Kotlin + JNI + ARMv8 hardware IEEE 802.3 CRC-32).
- `v0.0/`, `v0.3-r0/` — Frozen historical release backups (never modify).

---

# Part III — Complete 13-Chapter Source Code Walkthrough

Every single file in **SandyR6 v0.7** is documented in dependency order across 13 chapters:

| Chapter | Files Covered | Focus |
|---|---|---|
| **[00 — Build System & Entry Point](code_walkthrough/00_build_and_entry.md)** | `CMakeLists.txt`, `src/main.cpp`, `sandyr6.desktop` | Sandy Bridge flags, Qt6/OpenMP targets, headless CLI mode, Wayland & GL 3.3 bootstrap |
| **[01 — AVX 1.0 Math & 10 GB DDR3 RAM Budget](code_walkthrough/01_avx_math_and_memory.md)** | `src/core/avx_math.*`, `src/core/memory_budget.*` | 32B `AlignedAllocator`, `Vec3`, `Mat4`, `AABB`, CPUID, `__m256` AVX 1.0 kernels, `/proc/meminfo` guard |
| **[02 — SoA Mesh Representation & Primitives](code_walkthrough/02_mesh_and_primitives.md)** | `src/core/mesh.*`, `src/core/primitives.*` | Structure-of-Arrays mesh, atomic `Mesh::revision`, watertight manifold checks, 7 primitive generators |
| **[03 — Mesh Modifiers, Sculpting & CSG Booleans](code_walkthrough/03_mesh_ops_and_csg.md)** | `src/core/mesh_ops.*`, `src/core/csg.*` | Taper, Twist, Bend, Smooth, Offset, Hollow, Spherize, Bulge, Shear, Wave/Noise, Radial Array, Planar Cut, Repair, BSP CSG |
| **[04 — Locale-Safe STL & Blender OBJ I/O](code_walkthrough/04_stl_and_obj_io.md)** | `src/core/stl_io.*`, `src/core/obj_io.*` | Streaming Binary/ASCII STL, Blender multi-component `.obj`, ear-clipping n-gons, `<charconv>`, vertex welding |
| **[05 — Halot R6 `.cxdlpv4` Slicer & Supports Engine v3](code_walkthrough/05_halot_r6_slicer_and_supports.md)** | `src/core/slicer_cxdlpv4.*`, `src/core/supports.*` | Non-Zero Winding solid-union AET slicer, single-skin tubes, overhang patches, geodesic cantilever, rails, Y-branches, 2D slice verifier & suction-cup detector |
| **[06 — Scene Graph, Grouping & OpenGL 3.3 Core Viewport](code_walkthrough/06_scene_and_viewport.md)** | `src/core/scene.*`, `src/ui/viewport.*` | `SceneObject`, `SceneGroup`, outliner reordering, multi-select, Auto Copy, RAM-capped Undo/Redo, GLSL 3.30 shaders, VBO caching, gizmos & overhang overlay |
| **[07 — Qt 6 CAD Main Window & Background Workers](code_walkthrough/07_main_window.md)** | `src/ui/main_window.*` | `OutlinerTreeWidget` drag-drop/grouping, Supports v3 panel & assembly routing, menus, toolbars, threaded slicer & slice scrubber |
| **[08 — Automated Test & Benchmark Suite](code_walkthrough/08_tests.md)** | `tests/test_core.cpp`, Android & Companion tests | All 26 core unit tests (including Scene Grouping & Supports v3 / Non-Zero Winding keycap suite), SIMD parity & Halot R6 protocol checks |
| **[09 — Resin & Engineering Lab Engines (v2 + Post-Cure)](code_walkthrough/09_engineering_lab_engines.md)** | `slicer_cxdlpv4.*`, `supports.*`, `structural_calc.*`, `cure_calc.*`, `avx_math.*` | 11 Creality presets, `%` blend mixer (Grunberg–Nissan & Beer–Lambert), Anti-Snap v2, Exposure v2, Strength v2, Post-Cure Engine & AVX 1.0 curves |
| **[10 — 3D UV Light Source Simulator & GL Overlays](code_walkthrough/10_uv_simulator_and_gl_overlays.md)** | `src/core/uv_sim.*`, `src/ui/viewport.*`, `src/ui/main_window.*` | Cosine-power 405nm radiometry, AVX self-shadow raycasting, 360° turntable averaging, GLSL UV heatmap shader, 3D lamp gizmo & cross-tab sync |
| **[11 — Offline Halot R6 WiFi Companion (Desktop & Android)](code_walkthrough/11_halot_r6_wifi_companion.md)** | `sandyr6-companion/*`, `sandyr6-companion-android/*` | Raw RFC 6455 WebSockets, RFC-1918 guard, DES-CBC auth, `qCompress` upload, ref-rem elapsed timer, enlarged previews & IEEE 802.3 CRC-32 bug post-mortem |
| **[12 — Native Android ARMv8.2-A NEON Port & JNI Bridge](code_walkthrough/12_android_neon_port_and_jni.md)** | `sandyr6-android/*` | Zero-Qt `avx_math.hpp -> neon_math.*` layer, JNI `native_bridge.cpp`, OpenGL ES 3.2, 16 KB page alignment, Kotlin UI & offline Gradle/apksigner builds |

---

# Part IV — Practical Developer Cookbook: How to Improve SandyR6 Yourself

This section gives you **step-by-step recipes** to safely modify and extend SandyR6 on your own.

---

## Recipe 1 — Adding a New Resin Brand / Preset (e.g., "Anycubic ABS-Like Pro 2")

All 5 Engineering Lab tabs share the **exact same `CrealityResinPreset` enum** in `src/core/slicer_cxdlpv4.hpp`. To add a new preset cleanly:

1. **Add the enum value** in `src/core/slicer_cxdlpv4.hpp`:
   - Add e.g. `AnycubicAbsLikePro2 = 12` to `enum class CrealityResinPreset : int`, and increment `kCrealityResinPresetCount` from `12` to `13`.
2. **Add its physical datasheet values** in 4 switch statements (one per engineering engine):
   - Exposure / optical properties (`ec_mj_cm2`, `dp_mm`, `ref_viscosity_mpa_s`, `ref_density_g_ml`): `get_creality_resin_chemistry_profile()` in `src/core/slicer_cxdlpv4.cpp`.
   - Anti-Snap green strength & adhesion (`green_strength_mpa`, `fep_adhesion_factor`): `get_creality_resin_support_profile()` in `src/core/supports.cpp`.
   - Post-cured strength (`tensile_mpa`, `flexural_mpa`, `modulus_e_mpa`, `elongation_pct`, `hdt_c`): `get_creality_resin_structural_profile()` in `src/core/structural_calc.cpp`.
   - Post-cure dose & yellowing (`base_dose_j_cm2`, `yellowing_sensitivity`, `overcure_brittle_ratio`, `water_cure_compatible`): `get_creality_resin_cure_profile()` in `src/core/cure_calc.cpp`.
3. **Add its display string** to the UI dropdown list:
   - Desktop: `kCrealityResinItems` in `src/ui/main_window.cpp` (around line 1123 — automatically feeds all 4 tabs & the 3 blend rows!).
   - Android: `UiKit.CREALITY_RESINS` in `sandyr6-android/app/src/main/java/com/sandyr6/android/UiKit.kt`.
4. **Mirror the 4 core `.hpp`/`.cpp` files** into `sandyr6-android/app/src/main/cpp/core/` so Android matches Desktop verbatim!
5. **Add a 3-line check** in `tests/test_core.cpp`, rebuild, and run `ctest`.

---

## Recipe 2 — Adding a New 3D Mesh Modifier (e.g., "Wave Ripples Along Z")

1. **Declare the pure-C++ function** in `src/core/mesh_ops.hpp`:
   ```cpp
   OpResult my_ripple_mesh(Mesh& mesh, float amplitude_mm, float wavelength_mm);
   ```
2. **Implement it** in `src/core/mesh_ops.cpp`:
   - Loop over `i = 0 .. mesh.vertex_count() - 1`, modifying `mesh.vx[i]`, `mesh.vy[i]`, `mesh.vz[i]`.
   - **CRITICAL**: Always call `mesh.recompute_normals_and_bounds();` at the end! That recomputes AVX face normals, smooth vertex normals, bounding box, volume, AND bumps the atomic `mesh.revision` so OpenGL re-uploads the VBO immediately!
3. **Wire it into `MainWindow`** (`src/ui/main_window.hpp` & `.cpp`):
   - Add a button in the `Modifiers` tab connected to a new slot `on_apply_my_ripple()`.
   - Inside the slot:
     ```cpp
     SceneObject* obj = scene_.selected();
     if (!obj || obj->locked) return;
     scene_.push_undo_state("My Ripple");       // 1. Save Undo snapshot FIRST!
     auto res = my_ripple_mesh(obj->mesh, 1.5f, 10.0f);
     if (!res.ok) { /* show message */ return; }
     refresh_all_ui();                          // 2. Redraws viewport & updates stats!
     ```
4. **Write a unit test** in `tests/test_core.cpp` verifying `my_ripple_mesh` changes bounds and `mesh.revision`!

---

## Recipe 3 — Writing a New Sandy Bridge AVX 1.0 + ARM64 NEON SIMD Kernel

Follow this exact 4-step pattern used by all 4 engineering curve kernels:
1. **Write the exact scalar formula first** (e.g. inside the tail loop `for (size_t i = simd_end; i < count; ++i)`). This guarantees correctness for any `count` (even `count = 1`, `count = 3`, or `count = 11`) AND gives you a reference to unit-test your SIMD code against!
2. **Desktop AVX 1.0 (`src/core/avx_math.cpp`)**:
   - Step by 8: `const std::size_t simd_end = count & ~std::size_t(7);`
   - Use ONLY `_mm256_*_ps` floating-point intrinsics (`loadu`, `storeu`, `add`, `sub`, `mul`, `div`, `sqrt`, `min`, `max`, `floor`, `cmp`, `blendv`).
   - NEVER use `_mm256_fmadd_ps` (FMA) or `_mm256_add_epi32` / `_mm256_slli_epi32` (AVX2)! If you need integer ops, extract two `__m128i` halves and use SSE2 `_mm_*_epi32`.
3. **Android ARM64 NEON (`sandyr6-android/app/src/main/cpp/core/neon_math.cpp` + forwarding wrapper in `core/avx_math.hpp`)**:
   - Guard with `#if defined(__aarch64__)`.
   - Step by 4: `const std::size_t simd_end = count & ~std::size_t(3);`
   - Use `float32x4_t` (`vld1q_f32`, `vst1q_f32`, `vmulq_f32`, `vfmaq_f32`, `vdivq_f32`, `vsqrtq_f32`, `vminq_f32`, `vmaxq_f32`).
4. **Verify both parity AND ISA safety**:
   - Test with `count = 11` (tests 1 full 8-wide AVX chunk + 3 scalar tail elements!) comparing SIMD output against scalar within `1e-4` relative error.
   - Run `objdump -d build/sandyr6 | grep -cE '\b(vfmadd|vfmsub|vfnmadd|vfnmsub|vpgather|vpermd|vpermq|vpsllvd|vpsrlvd)\b'` and verify it prints **`0`**.

---

## Recipe 4 — Adding a New Engineering Lab Tab (Desktop + Android)

- **Desktop (`src/ui/main_window.cpp`)**:
  - Create a `QScrollArea` containing a `QHBoxLayout` with two `QGroupBox` panels (Inputs on the left, Results & Action buttons on the right), and call `eng_lab_tabs_->addTab(my_scroll, "My Tab");`.
  - If it uses resin presets or custom `%` blends, add its combo box and blend checkbox to `sync_creality_preset_across_tabs()` and `sync_blend_enabled_across_tabs()` so all Lab tabs stay locked in sync!
- **Android (`sandyr6-android/`)**:
  - Add a JNI function returning a clean JSON string in `jni/native_bridge.cpp`, declare it in `NativeEngine.kt`, create a small `MyTabController` class in `CalculatorTabs.kt`, and pass its `buildView()` into `ResinLabTabController` in `MainActivity.kt`.

---

## Recipe 5 — Building, Testing & Verifying Everything From the Terminal

### Desktop SandyR6 & Companion (Manjaro Linux)
```bash
# Build & test SandyR6 Modeler/Slicer
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
ctest --test-dir build --output-on-failure -V

# Verify ZERO AVX2/FMA instructions for Intel Core i5-2520M
objdump -d build/sandyr6 | grep -cE '\b(vfmadd|vfmsub|vfnmadd|vfnmsub|vpgather|vpermd|vpermq|vpsllvd|vpsrlvd)\b'

# Build & test SandyR6 Companion (Offline Halot R6 WiFi Controller)
cmake -S sandyr6-companion -B sandyr6-companion/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build sandyr6-companion/build -j4
ctest --test-dir sandyr6-companion/build --output-on-failure -V
```

### Android Core Host Tests & `arm64-v8a` APKs (Offline)
```bash
# Fast host unit test of the Android NEON-refactored core (no phone needed!)
cmake -S sandyr6-android/app/src/main/cpp -B sandyr6-android/build-host -G Ninja -DSANDYR6_ANDROID_HOST_TESTS=ON
cmake --build sandyr6-android/build-host -j4
ctest --test-dir sandyr6-android/build-host --output-on-failure -V

# Build & verify Android APKs (offline Gradle)
JAVA_HOME=/home/alia/Android/tools/jdk-17 ANDROID_HOME=/home/alia/Android/Sdk \
  /home/alia/Android/tools/gradle-8.11.1/bin/gradle -p sandyr6-android assembleDebug --no-daemon --offline

JAVA_HOME=/home/alia/Android/tools/jdk-17 PATH=/home/alia/Android/tools/jdk-17/bin:$PATH \
  /home/alia/Android/Sdk/build-tools/35.0.0/apksigner verify --verbose \
  sandyr6-android/app/build/outputs/apk/debug/app-debug.apk
```

---

## Recipe 6 — Debugging Tips for Beginners

- **C++ Crash / Segfault**: Reconfigure with `-DCMAKE_BUILD_TYPE=RelWithDebInfo` (keeps `-O3` + debug symbols `-g`), run `gdb ./build/sandyr6`, type `run`, and when it crashes type `bt` (backtrace) to see the exact file and line number!
- **OpenGL Black Screen / Shader Error**: Check `glGetShaderInfoLog` output in the terminal — GLSL syntax errors print the exact shader line number.
- **Wayland / Wayfire Issues**: Launch with `QT_QPA_PLATFORM=xcb ./build/sandyr6` to test XWayland fallback, or `WAYLAND_DEBUG=1 ./build/sandyr6` to trace Wayland protocol messages.
- **Halot R6 WiFi Debugging Without Risking a Real Print**: Click **Virtual Sim (127.0.0.1)** inside `sandyr6-companion`, then inspect the **Raw JSON Console** tab to watch every `[TX]` and `[RX]` WebSocket packet in real time!
- **Git Workflow**: Keep all experimental changes on the `dev` branch inside `dev-branch/`. Run `ctest` + `objdump` before merging into `release` (`git checkout release && git merge --ff-only dev && git tag -a vX.Y`).
