# From Basic C to Building SandyR6: Complete Self-Study Curriculum, Mental Models & Hands-On Katas

> **Start at Document #0 if your C tops at basic arrays (`float a[10]`):** Read **[C_AND_PROGRAMMING_CORNERSTONE.md](C_AND_PROGRAMMING_CORNERSTONE.md)** *first*! It builds memory addresses, pointers (`*`, `&`), `struct`s, Stack vs. Heap (`malloc`/`free`), all three meanings of "vector" (`std::vector`, `Vec3`, `__m256`), 6-array SoA meshes, bitwise masks, multi-file builds, function pointers, threads, event loops, and GPU shaders from zero.
>
> **Who this guide (#1) is for:** Once you finish the Cornerstone (and its 8 quick drills), this curriculum takes you **from pointers & dynamic arrays all the way to building every layer of SandyR6**—without becoming a "meat proxy" copying and pasting AI output you don't understand.
>
> **No spoilers policy:** Consistent with [AVX2_ISA_GPU_ROADMAP.md](AVX2_ISA_GPU_ROADMAP.md), this guide teaches the **principles, mathematics, hardware mechanics, debugging habits, standalone micro-katas, and exact reading order** so *you* write the production refactor yourself.

---

## How All Documentation in `docs/` Fits Together

Use the existing docs in this folder as a complete self-contained textbook library:

| Order | Document | What You Gain From It |
|---|---|---|
| **0** | **[C_AND_PROGRAMMING_CORNERSTONE.md](C_AND_PROGRAMMING_CORNERSTONE.md)** | **True starting line (only basic arrays required):** RAM mailboxes, pointers, `struct` & references, Stack vs. Heap, `std::vector` vs. `Vec3` vs. `__m256`, 6-array 3D meshes, bits/hex, headers/linking, function pointers, threads/GUI/GPU, 8 drills, and the SandyR6 Symbol Decoder Ring. |
| **1** | **[LEARNING_FROM_C_TO_SANDYR6.md](LEARNING_FROM_C_TO_SANDYR6.md)** *(this file)* | Your master syllabus: C systems foundations, the minimal C++20 subset, 3D math & resin physics from scratch, Roofline/SIMD/GPU mental models, 7 standalone 150-line Katas, UX310UQ local-AI workflow, and curated books/references. |
| **2** | **[TECHNICAL_GUIDE.md](TECHNICAL_GUIDE.md)** | Direct C-to-C++20 Rosetta Stone for SandyR6's existing codebase + whole-program architecture + recipes for adding presets/modifiers/tabs. |
| **3** | **[code_walkthrough/00..12](code_walkthrough/00_build_and_entry.md)** | Line-by-line anatomical dissection of every existing v0.7 subsystem in dependency order (build → math → mesh → CSG → STL/OBJ → slicer/supports → OpenGL viewport → Qt UI → tests → Engineering Lab → UV sim → WiFi companion → Android NEON). |
| **4** | **[AVX2_ISA_GPU_ROADMAP.md](AVX2_ISA_GPU_ROADMAP.md)** | Your no-spoilers engineering spec & phase-by-phase checklist for refactoring SandyR6 from single-arch Sandy Bridge to **Modular ISA (Scalar / AVX 1.0 / AVX2+FMA3) + DDR4 dynamic memory + Vulkan Compute on NVIDIA 940MX**. |
| **5** | **[LLAMA_SERVER_DUAL_GUIDE.md](LLAMA_SERVER_DUAL_GUIDE.md)** + **[AI_MAP.md](AI_MAP.md)** | How to run your dual local models (`Qwen 3.5 2B @ 8k` + `Qwen 2.5 3B @ 16k`) and keep every source file `<= 2,500` est. tokens. *(See Section 8 below for tuning this setup to your new UX310UQ!)* |

---

## 1. Stage 1 — Systems C Foundations You Must Own Cold

Most tutorials stop at syntax (`int* p = malloc(...)`). High-performance C/C++ software like SandyR6 is really about **how the compiler, linker, dynamic loader, CPU caches, and OS kernel treat your bytes**. Master these five pillars first:

### 1.1 The Four-Stage Build Pipeline (Why Per-ISA Files Work!)
When you run `cmake --build build`, four distinct programs run under the hood:
1. **Preprocessor (`cpp`):** Expands `#include`, `#define`, `#ifdef`. Output is pure text ("translation unit").
2. **Compiler (`cc1plus`):** Translates **one `.cpp` file at a time** into assembly (`.s`) using *only the flags passed to that file*, then assembles it into an ELF object file (`.o`).
   - *Key insight:* If `scalar_geom.cpp` is compiled with `-mno-avx` and `avx2_xform.cpp` is compiled with `-mavx2 -mfma`, the compiler **physically cannot** leak AVX2 instructions into `scalar_geom.cpp.o`. Each `.o` file is an airtight hardware island!
3. **Static Archiver (`ar`):** Bundles many `.o` files into `libsandyr6_core.a` (literally a `.zip`-like archive of `.o` files with a symbol index—no code is merged or rewritten yet).
4. **Linker (`ld`) & Dynamic Loader (`ld-linux-x86-64.so.2`):**
   - **Link time (`ld`):** Resolves function calls across `.o` files into final addresses inside the `sandyr6` executable and records `DT_NEEDED` shared libraries (`libQt6Widgets.so`, `libz.so`, etc.).
   - **Startup time (`ld-linux.so`):** Maps `DT_NEEDED` shared libraries into RAM *before `main()` runs*. If a `DT_NEEDED` library (like `libvulkan.so.1`) is missing on an old laptop, the OS aborts before `main()`!
   - **Runtime (`dlopen` / `dlsym`):** Lets *your C code* ask the dynamic loader to open `"libvulkan.so.1"` optionally inside `main()`. If it returns `NULL`, your program calmly keeps running on CPU.

**Hands-on inspection commands to practice regularly:**
```bash
# See every shared library an executable requires at startup:
ldd build/sandyr6

# List functions/symbols defined (T) or undefined (U) inside a single object file:
nm -C build/CMakeFiles/sandyr6_core.dir/src/core/avx_math.cpp.o

# Disassemble an object file into human-readable x86-64 assembly:
objdump -d -M intel build/CMakeFiles/sandyr6_core.dir/src/core/avx_math.cpp.o | less
```

### 1.2 Function Pointers & C "Vtables" (Polymorphism Without OOP)
In C, a function's name decays to the memory address of its first machine instruction. You can store function addresses inside a plain `struct`:
```c
// Plain C concept (illustrative pattern, not project code):
typedef float (*dot_fn)(const float* a, const float* b, size_t n);

struct MathBackend {
    const char* name;
    dot_fn dot_product;
};
```
- Calling `active_backend->dot_product(a, b, n)` costs **~1–2 nanoseconds** (a single predicted indirect `call` instruction).
- Do **not** call a function pointer *inside* a per-vertex inner loop (`for i = 0..1000000`); call the function pointer **once per batch** (`transform_points(..., count = 1000000)`) so the 1 ns dispatch cost is amortized over millions of operations!

### 1.3 CPU Cache Lines, Alignment & DDR3 vs. DDR4 Bandwidth
A CPU never reads a single `float` (4 bytes) from RAM. The memory controller always moves **64-byte cache lines** (16 contiguous `float`s):
- **Spatial locality (SoA vs. AoS):**
  - If vertices are stored as `struct { float x, y, z, r, g, b; }` (24 bytes each), loading `x, y, z` wastes 50% of your precious DDR4 memory bandwidth hauling `r, g, b` into L1 cache!
  - Storing separate contiguous arrays `vx[]`, `vy[]`, `vz[]` (**Structure of Arrays**) means every 64-byte DDR4 burst delivers **16 useful coordinates** (two full 8-wide AVX/AVX2 vector loads) with **0% wasted bandwidth**.
- **Alignment (`posix_memalign` / `alignas(64)`):**
  - If a 32-byte AVX load straddles the boundary between two 64-byte cache lines, the CPU load unit has to perform a split-line fetch. Aligning heap buffers to 64 bytes eliminates split-line penalties across SSE, AVX 1.0, and AVX2.
- **IEEE-754 Float Bit Layout (Why `exp(x)` Uses Integer Shifts!):**
  - Every 32-bit `float` is `[1 sign bit | 8 biased-exponent bits (e + 127) | 23 mantissa bits]`, representing $(-1)^s \times 2^{e} \times (1.\text{mantissa})$.
  - That means for any integer $k$, the exact IEEE-754 bit pattern of $2^k$ is simply `(k + 127) << 23`! Understanding raw bits turns a slow transcendental function (`expf`, ~20–40 cycles scalar) into 8 parallel results in ~6 cycles!

### 1.4 Debugging & Sanitizers (Your Safety Net)
Never debug memory bugs by staring at code for hours. Let the compiler instrument your binary during development:
```bash
# Build a Debug + AddressSanitizer + UndefinedBehaviorSanitizer build in /tmp:
cmake -S . -B /tmp/sandyr6-asan -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer -g"
cmake --build /tmp/sandyr6-asan -j4
ctest --test-dir /tmp/sandyr6-asan --output-on-failure
```
- **ASan** catches out-of-bounds array reads/writes, use-after-free, and stack overflows immediately with exact line numbers.
- **UBSan** catches signed integer overflow, null/misaligned pointer dereferences, and shift bugs.
- **`gdb` essentials:** `gdb --args ./build/sandyr6_tests`, then `run`, `bt` (backtrace on crash), `frame 2`, `info locals`, `disassemble` (shows the exact faulting assembly instruction if you hit `SIGILL` or `SIGSEGV`!).

---

## 2. Stage 2 — The Minimal "C-With-Guardrails" Subset of C++20

You do **not** need to learn all of C++20 (which is huge) to master SandyR6. SandyR6 is written in **"C+ style"** (Orthodox C++ / Data-Oriented C++). Focus **only** on these 7 features (and read Part I, Section 2 of [TECHNICAL_GUIDE.md](TECHNICAL_GUIDE.md) alongside them):

| Feature | How to Think About It as a C Programmer | Traps to Watch Out For |
|---|---|---|
| **RAII (`struct`/class constructors & destructors)** | Automatic `init(&s)` on declaration and `cleanup(&s)` whenever the scope `{ ... }` exits (even on early `return`!). | **Static Destruction Order Fiasco:** Global / function-local `static` objects across different `.cpp` files destroy at `exit()` in reverse construction order—never call into `dlopen`'d GPU drivers inside a late `static` destructor! |
| **`std::vector<T, Alloc>`** | A 24-byte C struct `{ T* data; T* end; T* capacity; }` that calls `Alloc::allocate` / `deallocate`. `v.data()` hands you the raw C pointer `T*`! | Calling `push_back()` when `size() == capacity()` reallocates a new array and **invalidates all previously saved pointers** into `v.data()`! Use `v.reserve(n)` or `v.resize(n)` up front. |
| **References (`T&`, `const T&`)** | A non-null C pointer `T* const` that automatically dereferences with `.` instead of `->`. Pass structs larger than 16 bytes (`Mat4`, `Mesh`, `std::string`) by `const T&`. | Never return a `T&` pointing to a local stack variable! |
| **`std::atomic<T>`** | Thread-safe CPU atomic load/store/fetch-add (`LOCK XADD` / memory barriers) for shared flags, progress counters, active ISA index, and RAM budgets. | Individual atomic reads are safe, but two separate atomics aren't locked *together*—use `std::mutex` + `std::lock_guard` when guarding multi-step state (like Vulkan queues). |
| **Templates (`template <typename T>`)** | Type-checked compile-time macros (used in `AlignedAllocator<T, 64>` and `std::clamp<uint64_t>`). | On 64-bit Linux (LP64), `uint64_t` is `unsigned long`, while `100ULL` is `unsigned long long`—both are 8 bytes, so `std::clamp(a_ull, b_u64, c_u64)` fails deduction unless you write `std::clamp<uint64_t>(...)`! |
| **`enum class`** | Plain C `enum` that refuses to silently convert to `int` unless you explicitly `static_cast`. | Great for `IsaLevel` so you never confuse an enum with a count or boolean. |
| **Lambdas (`[&](int x) { ... }`)** | Compiler-generated local `struct` holding captured variables + a static C callback function taking that struct pointer as context. | Only capture by reference `[&]` when the lambda runs immediately inside the current function; capture by value `[=]` if passing to an async Qt timer/thread! |

*What you can safely ignore for SandyR6:* virtual inheritance hierarchies, RTTI (`dynamic_cast`), C++20 coroutines, C++20 modules, heavy `<ranges>` pipelines, and template metaprogramming (`SFINAE`).

---

## 3. Stage 3 — 3D Computational Geometry & CAD Math From Scratch

Every 3D feature in SandyR6 (`src/core/mesh*`, `primitives*`, `bolt_factory*`, `mesh_ops*`, `csg*`) rests on six clean mathematical ideas. Work out each one with pen and paper on a $2 \times 2 \times 2$ cube before reading the C++ files:

1. **Dot Product ($\mathbf{a} \cdot \mathbf{b} = a_x b_x + a_y b_y + a_z b_z = |\mathbf{a}||\mathbf{b}|\cos\theta$):**
   - Measures how much two vectors point in the same direction (`> 0` same hemisphere, `0` perpendicular, `< 0` opposite).
   - Used everywhere: overhang detection (`normal.z < cos(angle)`), Lambertian shading, plane signed distance (`n . p - d`), ray-plane intersection, and UV cosine falloff.
2. **Cross Product ($\mathbf{a} \times \mathbf{b}$):**
   - Produces a vector perpendicular to both $\mathbf{a}$ and $\mathbf{b}$ whose length equals the **area of the parallelogram** spanned by $\mathbf{a}$ and $\mathbf{b}$.
   - Therefore, for triangle $(V_0, V_1, V_2)$ with edges $E_1 = V_1 - V_0$ and $E_2 = V_2 - V_0$:
     $$\text{Normal direction} = E_1 \times E_2, \qquad \text{Triangle Area} = \frac{1}{2} |E_1 \times E_2|$$
3. **Signed Mesh Volume (Discrete Divergence Theorem):**
   - Form a tetrahedron from the origin $(0,0,0)$ to each oriented triangle $(V_0, V_1, V_2)$. Its signed volume is:
     $$V_{\text{tet}} = \frac{1}{6} \, V_0 \cdot (V_1 \times V_2) = \frac{1}{6} \, V_0 \cdot (E_1 \times E_2)$$
   - Sum $V_{\text{tet}}$ over all triangles of a **closed watertight** mesh: interior origins cancel out by sign, leaving the exact 3D volume in $\text{mm}^3$ (which converts directly to milliliters of liquid resin: $1000\text{ mm}^3 = 1\text{ mL}$)!
4. **Column-Major $4 \times 4$ Homogeneous Matrices (`Mat4`):**
   - In 3D, a $3 \times 3$ matrix can rotate and scale around $(0,0,0)$, *but it cannot translate* (move) points!
   - Appending a 4th coordinate $w = 1$ for points $(x, y, z, 1)$ and $w = 0$ for direction vectors $(dx, dy, dz, 0)$ lets a single $4 \times 4$ matrix multiply handle rotation, scaling,translation, *and* perspective projection uniformly.
   - **Memory layout trap:** OpenGL stores matrices **column-major** (`m[col * 4 + row]`), so translation $(t_x, t_y, t_z)$ lives at indices `m[12], m[13], m[14]` (column 3), **not** `m[3], m[7], m[11]`!
5. **Topology & Watertightness (Why Resin Slicers Hate Broken Meshes):**
   - A 3D printable solid must clearly separate "inside" (cure UV pixels) from "outside" (leave liquid).
   - In a valid closed orientable manifold mesh, **every directed half-edge $(u \to v)$ belongs to exactly one triangle, and its twin $(v \to u)$ belongs to the neighboring triangle**.
   - Unpaired half-edges = **open boundary holes**; $\ge 3$ triangles sharing one undirected edge = **non-manifold**.
   - *Study file:* [02_mesh_and_primitives.md](code_walkthrough/02_mesh_and_primitives.md) and [03_mesh_ops_and_csg.md](code_walkthrough/03_mesh_ops_and_csg.md).
6. **Möller–Trumbore Ray–Triangle Intersection:**
   - Parameterizes any point inside triangle $(V_0, V_1, V_2)$ via barycentric coordinates $P(u, v) = V_0 + u E_1 + v E_2$ ($u \ge 0, v \ge 0, u + v \le 1$) and sets it equal to ray $O + t D$.
   - Solves the $3 \times 3$ linear system using Cramer's rule (determinants built from 2 cross products and 4 dot products—no plane equation precomputation needed, making it ideal for 8-wide SIMD!).

---

## 4. Stage 4 — MSLA Resin Physics & 2D Layer Slicing

Understanding *why* SandyR6 computes what it computes turns opaque formulas into intuitive physics:
- **2D Slicing as Z-Plane Intersection + Non-Zero Winding (NZW):**
  - At layer height $z_k = (k + 0.5) \times \Delta z$, every triangle straddling $z_k$ intersects the horizontal plane in a **2D line segment** $(x_a, y_a) \to (x_b, y_b)$ oriented by the triangle's winding.
  - Across each LCD pixel row $y \in [0, 2559]$, intersecting all active 2D segments yields sorted X crossings with $+1 / -1$ winding deltas. Wherever cumulative winding $\ne 0$, the pixel is **inside the solid** (value `127` on Halot R6's 7-bit grayscale scale)! Because NZW uses signed winding rather than XOR parity, overlapping support pins and models automatically union cleanly without leaving hollow voids!
- **Jacobs' Working Curve ($C_d = D_p \ln(E / E_c)$):**
  - UV light decays exponentially into liquid resin (Beer–Lambert law) with penetration depth $D_p$, and gelation starts above critical dose $E_c$. Solving for exposure time $t = (E_c / I_{\text{UV}}) \exp(C_d / D_p)$ is why SandyR6 evaluates `exp()` across thousands of candidate thicknesses/layers in SIMD.
- **Study files:** [05_halot_r6_slicer_and_supports.md](code_walkthrough/05_halot_r6_slicer_and_supports.md) and [09_engineering_lab_engines.md](code_walkthrough/09_engineering_lab_engines.md).

---

## 5. Stage 5 — The Hardware Performance Ladder & Napkin Roofline Math

Before optimizing anything—or deciding whether a kernel belongs on **CPU AVX2** or **GPU Vulkan Compute**—do a 30-second **Arithmetic Intensity** check on paper:

$$\text{Arithmetic Intensity } (I) = \frac{\text{FLOPs performed per element}}{\text{Bytes read + written from RAM/PCIe per element}}$$

Let's apply this to two real SandyR6 kernels on your **ASUS ZenBook UX310UQ** (`i5-7200U` + dual-channel DDR4 ~25–30 GB/s vs. `NVIDIA GeForce 940MX` DDR3 VRAM ~14.4 GB/s over PCIe Gen3 x4 ~3.5 GB/s):

| Kernel | Bytes Moved / Element | FLOPs / Element | Intensity ($I$) | Bottleneck & Architectural Verdict |
|---|---|---|---|---|
| `compute_aabb` (`x, y, z` min/max) | Read 3 floats = **12 B** | 6 min/max compares | **0.5 ops/B** | **Purely memory-bandwidth bound!** Copying 12 B across PCIe (3.5 GB/s) to the 940MX would be **~8x slower** than reading directly from DDR4 (28 GB/s) with 2-way unrolled AVX2! Keep on CPU! |
| `transform_points_copy` | Read 12 B + Write 12 B = **24 B** | 9 muls + 9 adds = **18 FLOPs** (9 FMA3s) | **0.75 FLOPs/B** | Small meshes (< 16k verts) fit in CPU L2/L3 cache (~100+ GB/s) → **CPU AVX2+FMA3 wins easily**. Very large batches amortize Vulkan dispatch latency; even better when chained on GPU without round-tripping per step! |
| `uv_sim` / multi-bounce raycast / heavy SDF | Mesh stays resident in GPU VRAM; millions of rays evaluated | Hundreds–thousands of FLOPs per vertex | **> 50 FLOPs/B** | **Compute bound!** Once data is resident on the 940MX's 384 Maxwell cores, GPU parallelism dominates a 2-core mobile CPU! |

> **Lesson:** That simple fraction ($\text{FLOPs} / \text{Bytes}$) is what separates real systems engineers from cargo-cult optimizers. Always compute it before writing SIMD or GPU shaders!

### Thinking in 8-Wide Branchless SIMD
In scalar C, you write `if (len_sq > 1e-20f) { ... } else { ... }`. Inside an 8-wide `__m256` vector register, **5 lanes might be true and 3 lanes might be false simultaneously**. Learn the universal 3-step SIMD branchless pattern:
1. **Compare to produce a bitmask vector** (`0xFFFFFFFF` for true lanes, `0x00000000` for false lanes): `_mm256_cmp_ps(a, b, _CMP_GT_OQ)`.
2. **Sanitize inputs before dangerous ops** (like `1.0f / x` or `sqrt(x)` so inactive lanes don't divide by zero) and **blend results**: `_mm256_blendv_ps(fallback_vec, computed_vec, mask)`.
3. **Early-exit when all 8 lanes are false** (huge speedup in raycasting!): `if (_mm256_movemask_ps(mask) == 0) continue;`.

---

## 6. Stage 6 — Seven Standalone 150-Line Katas (Your Training Gym)

Do **not** test brand-new systems concepts for the first time inside a multi-thousand-line Qt/CMake project—compile feedback is slower and errors are harder to isolate. Create a separate scratch folder outside the repo (e.g. `~/c_katas/`) and build each tiny standalone C/C++ program below from scratch (`<= 200` lines each):

### Kata 1 — Binary `.stl` Inspector in Pure C (`kata1_stl.c`)
- **Goal:** Open any binary `.stl` file with `fopen(..., "rb")`, skip the 80-byte header, read `uint32_t tri_count`, read each 50-byte triangle record *(careful with struct padding—why does `sizeof` lie if you don't read fields explicitly or pack?)*, compute total surface area and signed volume in $\text{mm}^3$, and check watertightness by sorting or hashing directed edges `(u, v)`.
- **Compile:** `gcc -Wall -Wextra -O2 kata1_stl.c -lm -o kata1`
- **Graduates you to:** `src/core/stl_io.cpp`, `src/core/mesh.cpp`.

### Kata 2 — Multi-TU Function-Pointer ISA Dispatcher (`kata2_isa/`)
- **Goal:** Write 4 tiny files (`isa.h`, `main.c`, `avx1.c`, `avx2.c`) implementing just **one** kernel: `axpy(float a, const float* x, float* y, size_t n)` ($y_i = a x_i + y_i$).
  - Compile `main.c` with `-mno-avx`, `avx1.c` with `-mavx -mno-avx2 -mno-fma` (`_mm256_add_ps(_mm256_mul_ps(...))`), and `avx2.c` with `-mavx2 -mfma` (`_mm256_fmadd_ps`).
  - Write `CPUID` + `XGETBV` detection in `main.c` to populate a `struct Ops { void (*axpy)(...); };`.
  - Inspect all three `.o` files with `objdump -d` to prove `main.o` has `0` `%ymm`, `avx1.o` has `0` `vfmadd`, and `avx2.o` has `vfmadd`!
- **Graduates you to:** Phases 1–4 of [AVX2_ISA_GPU_ROADMAP.md](AVX2_ISA_GPU_ROADMAP.md).

### Kata 3 — Terminal ASCII Raycaster (`kata3_ray.cpp`)
- **Goal:** Generate an icosphere or UV sphere in SoA arrays (`vx[], vy[], vz[], i0[], i1[], i2[]`), cast an $80 \times 40$ grid of rays using scalar Möller–Trumbore first, then 8-wide AVX2 (`_mm256_i32gather_ps` + `_mm256_fmsub_ps`), and print an ASCII shaded sphere (`.,-~:;=!*#$@`) in your terminal! Assert that scalar and AVX2 hit identical triangle IDs and distances `t` on every pixel.
- **Graduates you to:** `raycast_mesh`, `src/core/supports.cpp`, `src/core/uv_sim.cpp`.

### Kata 4 — 2D Scanline Slicer + RLE + CRC-32 (`kata4_slice.c`)
- **Goal:** Slice the sphere from Kata 3 at $z = 0$, collect the 2D line segments, rasterize a $512 \times 512$ bitmap using Non-Zero Winding scanlines, write it out as a 5-line ASCII/binary `.pgm` image you can view immediately, compress the pixels with 7-bit RLE, and compute an IEEE 802.3 Big-Endian CRC-32 checksum.
- **Graduates you to:** `src/core/slicer_cxdlpv4.cpp` and `sandyr6-companion/src/cxdlpv4_document.cpp`.

### Kata 5 — Headless `dlopen` Vulkan Compute Hello-World (`kata5_vk/`)
- **Goal:** In ~180 lines of C/C++ + a 15-line `saxpy.comp` GLSL 450 compute shader compiled with `glslc saxpy.comp -o saxpy.spv`:
  - Open `"libvulkan.so.1"` via `dlopen` (`#define VK_NO_PROTOTYPES`).
  - Enumerate physical devices, print every GPU found, pick `VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU` (your **NVIDIA GeForce 940MX**!), allocate one `HOST_VISIBLE | HOST_COHERENT` storage buffer of 65,536 floats, dispatch `(65536 / 256)` workgroups, wait on a `VkFence`, read back the floats, verify against C, and clean up cleanly before returning from `main()`.
- **Graduates you to:** Phase 6 of [AVX2_ISA_GPU_ROADMAP.md](AVX2_ISA_GPU_ROADMAP.md).

### Kata 6 — 250-Line Qt6 + OpenGL 3.3 Core Orbit Viewer (`kata6_gl/`)
- **Goal:** Create a single `QOpenGLWidget` window that uploads your Kata 1 `.stl` mesh into a `VAO` + `VBO` (positions + normals), compiles a 15-line `#version 330 core` vertex + fragment shader, and orbits the camera with mouse drag using your own column-major `Mat4::look_at` and `Mat4::perspective`.
- **Graduates you to:** `src/ui/viewport.cpp` and `src/ui/main_window.cpp` ([06_scene_and_viewport.md](code_walkthrough/06_scene_and_viewport.md)).

### Kata 7 — Reading & Modifying SandyR6 in Dependency Order
Once Katas 1–6 feel natural, read the 13 chapters of `docs/code_walkthrough/` in this exact dependency order:
`00` (CMake/Entry) → `01` (Math/Memory) → `02` (Mesh/Primitives) → `04` (STL/OBJ I/O) → `03` (Mesh Ops & CSG) → `05` (Slicer & Supports) → `09` & `10` (Engineering & UV Labs) → `06` & `07` (Viewport & MainWindow) → `08` (Tests) → `11` (WiFi Companion) → `12` (Android NEON).

---

## 7. Stage 7 — Curated Books & References (Exact Chapters Only!)

You don't need 20 books—you need the **exact right chapters** of 6 gold-standard references (most freely readable online or offline as manpages/HTML):

1. **Deep C & Computer Systems (Your #1 Foundation Book):**
   - *Computer Systems: A Programmer's Perspective (CS:APP, 3rd Ed.)* — Bryant & O'Hallaron.
   - **Read specifically:** Ch. 2 (Bits, Integers & IEEE-754 Floats), Ch. 3 (x86-64 Machine Code & Registers), Ch. 5 (Optimizing Program Performance & Loop Unrolling), Ch. 6 (The Memory Hierarchy & Cache Locality), Ch. 7 (Linking, `.o`/`.a`/`.so` & Dynamic Loading).
   - *Companion C refresher:* *Modern C* by Jens Gustedt (freely available online, Levels 1–2) or K.N. King's *C Programming: A Modern Approach* (Ch. 11–17 on pointers, structs, function pointers, and dynamic memory).
2. **SIMD & CPU Microarchitecture:**
   - **Intel Intrinsics Guide** (bookmark offline HTML/JSON): look up every `_mm256_*` intrinsic's exact pseudocode, instruction mnemonic, CPUID flag (`AVX`, `AVX2`, `FMA`), latency, and reciprocal throughput on Skylake/Kaby Lake vs. Sandy Bridge.
   - *Algorithmica HPC* (`en.algorithmica.org/hpc/`) — free concise online chapters on SIMD, branchless vectorization, FMA, memory bandwidth, and CPU caches.
3. **3D Math & Computational Geometry:**
   - *3D Math Primer for Graphics and Game Development* — Fletcher Dunn & Ian Parberry (free online at `gamemath.com`): Ch. 2–6 (Vectors, Dot/Cross, Matrices, Homogeneous Coordinates) & Ch. 9/12 (Geometric Primitives, Raycasting, AABBs).
   - *Real-Time Collision Detection* — Christer Ericson: Ch. 3 & Ch. 5 (Möller–Trumbore ray-triangle, AABB slab test, spatial hashing, BSP trees).
4. **OpenGL 3.3 Core:**
   - `learnopengl.com` — **Getting Started** (Shaders, Transformations, Coordinate Systems, Camera) + **Basic Lighting** (Normals, Phong/Lambert). That covers 95% of `src/ui/viewport.cpp`!
5. **Headless Vulkan Compute:**
   - Neil Henning's *"Vulkan Compute Shader"* minimalist single-file C blog post + Khronos Vulkan Specification sections on *Devices and Queues*, *Memory Allocation*, *Compute Pipelines*, and *Descriptor Sets*. (Skip swapchains, render passes, framebuffers, vertex input bindings, and graphics pipelines—compute shaders don't use any of them!)
6. **CMake & Qt 6:**
   - *Modern CMake* (`cliutils.gitlab.io/modern-cmake/`, Ch. 1–4: targets, `PRIVATE`/`PUBLIC` properties).
   - Qt 6 Docs: *Signals & Slots*, *QOpenGLWidget*, and *QDockWidget* (offline via `qt6-doc` / `assistant` if installed).

---

## 8. Adapting Your Local AI Setup (`Qwen 3.5 2B @ 8k` + `Qwen 2.5 3B @ 16k`) to the ZenBook UX310UQ

Notice that [LLAMA_SERVER_DUAL_GUIDE.md](LLAMA_SERVER_DUAL_GUIDE.md) was originally tuned for the ThinkPad T420 (**10 GB DDR3**, CPU-only AVX 1.0). On your **ZenBook UX310UQ** (**~7.63 GiB DDR4**, `0 B` swap, `i5-7200U` AVX2+FMA3, **NVIDIA GeForce 940MX 2 GiB DDR3 VRAM**), make three adjustments to your local coding environment:

1. **Rebuild `llama-server` for Kaby Lake AVX2+FMA3 + Vulkan Offload:**
   - On the T420, `llama.cpp` had to disable AVX2/FMA (`-DGGML_AVX2=OFF -DGGML_FMA=OFF`), which crippled quantized dot-product speed (`Q4_K_M` / `Q8_0`).
   - On your i5-7200U, enabling `-DGGML_AVX2=ON -DGGML_FMA=ON -DGGML_F16C=ON -DGGML_BMI2=ON` roughly **2x–3x** CPU prompt-processing speed!
   - Even better: building `llama.cpp` with **`-DGGML_VULKAN=ON`** lets you offload the `Qwen 3.5 2B` (or partial layers of `Qwen 2.5 3B`) weights directly into the **NVIDIA 940MX's 2 GiB VRAM** (`-ngl 99` for 2B Q4_K_M, ~1.35 GiB VRAM!), freeing **~1.4 GiB of scarce host DDR4 RAM** for `ninja -j4` C++ builds and SandyR6!
2. **Watch Your 7.63 GiB Host RAM (Zero-Swap Discipline):**
   - With `7.63 GiB` total RAM and `0` swap, running *both* `2B @ 8k` and `3B @ 16k` purely in CPU RAM simultaneously alongside Qt/Wayland + `g++ -j4` can hit OOM (`g++` compiling `main_window.cpp` or `supports.cpp` peaks at ~600–900 MiB per thread!).
   - Either offload the active model to the 940MX's 2 GiB VRAM, run **one** `llama-server` lane at a time (or `-j2` during heavy C++ compiles), or add a small 4 GiB `zram` / swapfile safety cushion on Linux.
3. **The "Anti-Meat-Proxy" Workflow With `sandy-ai-native` + `AI_MAP.md`:**
   - **Step A (You, 0 AI):** Read [AI_MAP.md](AI_MAP.md) + the relevant Tier-2 map (`docs/maps/core.md`), open the target file, and write the `.hpp` struct/function declarations and your test assertions in `tests/` **by hand**.
   - **Step B (2B @ 8k Tutor Mode):** Ask Qwen 2B small, pointed questions (*"Explain the difference between `_mm256_fmadd_ps` and `_mm256_fmsub_ps` with an example"*, or *"Review my 40-line `scalar_geom.cpp` for edge cases when `count == 0`"*).
   - **Step C (3B @ 16k Multi-File Reviewer):** Load at most 2–3 small `< 2,500`-token files + `docs/maps/core.md` to cross-check signatures, CMake target wiring, or subtle float tolerances.
   - **Step D (Hardware Truth):** Always close the loop with `ctest`, `objdump -d`, ASan/UBSan, and `python3 scripts/check_token_budget.py`. Trust compilers, disassemblers, and unit tests—never a language model's confidence!

---

## 9. Visual Hardware & Memory Diagrams (Keep These Mental Pictures!)

When reading or writing C/C++ in SandyR6, keep these five physical memory pictures in your head. Almost every bug or 10x performance gap comes down to one of them.

### 9.1 AoS vs. SoA in a 64-Byte DDR4 Cache Line
```text
Classic C Array-of-Structs (AoS): struct Vertex { float x,y,z, nx,ny,nz; }; // 24 bytes
One 64-byte DDR4 cache-line burst brings in ONLY 2.66 vertices (and wastes half on normals!):
+----+----+----+----+----+----+----+----+----+----+----+----+----+----+----+----+
| x0 | y0 | z0 |nx0 |ny0 |nz0 | x1 | y1 | z1 |nx1 |ny1 |nz1 | x2 | y2 | z2 |nx2 |
+----+----+----+----+----+----+----+----+----+----+----+----+----+----+----+----+
|<----------- 24 B ---------->|<----------- 24 B ---------->|<--- split! ------>|

SandyR6 Structure-of-Arrays (SoA): AlignedVector<float> vx, vy, vz; (64-byte aligned)
One 64-byte DDR4 cache-line burst brings in 16 CONTIGUOUS X-coordinates = TWO full AVX/AVX2 registers!
vx[] @ 0x...00 (64B aligned):
+----+----+----+----+----+----+----+----+----+----+----+----+----+----+----+----+
| x0 | x1 | x2 | x3 | x4 | x5 | x6 | x7 | x8 | x9 |x10 |x11 |x12 |x13 |x14 |x15 |
+----+----+----+----+----+----+----+----+----+----+----+----+----+----+----+----+
|<------ __m256 ymm0 (32 bytes) ------->|<------ __m256 ymm1 (32 bytes) ------->|
```

### 9.2 IEEE-754 `float` Anatomy (32 Bits)
```text
Bit:  31  30      23 22                                            0
     +---+----------+-----------------------------------------------+
     | S | Exponent |                   Mantissa                    |
     +---+----------+-----------------------------------------------+
      1b     8 bits                      23 bits

Value = (-1)^S * 2^(Exponent - 127) * (1 + Mantissa / 2^23)

Why (k + 127) << 23 builds exact 2^k in integer registers:
  S = 0, Exponent = k + 127, Mantissa = 0  ==>  (+1) * 2^k * 1.0 = 2^k !
  - In AVX 1.0 (Sandy Bridge): 256-bit YMM registers CANNOT do integer add/shift!
    Must split into two 128-bit XMM registers (_mm_add_epi32 + _mm_slli_epi32) and recombine.
  - In AVX2 (Kaby Lake): _mm256_slli_epi32(_mm256_add_epi32(ki, bias127), 23) does all 8 lanes at once!
```

### 9.3 C Function-Pointer ISA Dispatch Table (Zero-Magic Polymorphism)
```text
                  +---------------------------+
Caller:           | avx_transform_points(...) |  (avx_math.cpp — compiled -mno-avx)
                  +-------------+-------------+
                                |
           +--------------------+--------------------+
           | count >= 16384                          | fallback (or small mesh)
           v & Vulkan 940MX ready?                   v
+----------------------+                 +-----------------------+
| GpuComputeEngine     | --(returns      | active_isa_kernels()  | (atomic enum index)
| (dlopen libvulkan)   |    false)-----> +-----------+-----------+
+----------------------+                             |
                          +--------------------------+--------------------------+
                          |                          |                          |
                          v                          v                          v
               +--------------------+     +--------------------+     +--------------------+
               | Scalar Table       |     | AVX 1.0 Table      |     | AVX2 + FMA3 Table  |
               | (scalar_*.cpp.o)   |     | (avx1_*.cpp.o)     |     | (avx2_*.cpp.o)     |
               | Flags: -mno-avx    |     | Flags: -mavx       |     | Flags: -mavx2 -mfma|
               |                    |     |   -mno-avx2        |     |   -mbmi2 -mf16c    |
               +--------------------+     +--------------------+     +--------------------+
```

### 9.4 Watertight Manifold Half-Edge Rule (Why CSG & Slicers Care)
```text
         v2
        /  \          Triangle A = (v0, v1, v2) -> directed edges: (v0->v1), (v1->v2), (v2->v0)
       / A  \         Triangle B = (v1, v0, v3) -> directed edges: (v1->v0), (v0->v3), (v3->v1)
     v0 ---- v1
       \ B  /         Shared interior edge pairs cleanly in OPPOSITE directions:
        \  /            (v0 -> v1) from A   <===>   (v1 -> v0) from B
         v3
                      - Every edge has 1 forward + 1 reverse = WATERTIGHT MANIFOLD.
                      - Missing reverse partner               = OPEN HOLE (leaks resin slices!).
                      - Two triangles both have (v0 -> v1)    = FLIPPED NORMAL / NON-MANIFOLD.
```

### 9.5 Minimal Headless Vulkan Compute Object Graph (In Plain C Ownership Order)
```text
dlopen("libvulkan.so.1")
  └── vkGetInstanceProcAddr
        └── VkInstance
              └── VkPhysicalDevice (pick DISCRETE_GPU = NVIDIA GeForce 940MX, check COMPUTE queue)
                    └── VkDevice + VkQueue
                          ├── VkCommandPool ──> VkCommandBuffer
                          ├── VkFence (CPU waits on this until GPU finishes)
                          ├── VkDescriptorSetLayout + VkPipelineLayout + VkShaderModule(.spv)
                          │     └── VkPipeline (compiled GPU machine code for Maxwell GM108M!)
                          ├── VkDescriptorPool ──> VkDescriptorSet (binds buffers 0..5 to shader)
                          └── VkBuffer + VkDeviceMemory (HOST_VISIBLE | HOST_COHERENT)
```
> **C Destruction Rule:** Always destroy children in **exact reverse order** of creation (`VkBuffer`/`VkDeviceMemory` → `VkDescriptorPool` → `VkPipeline` → `VkPipelineLayout` → `VkDescriptorSetLayout` → `VkFence` → `VkCommandPool` → `VkDevice` → `VkInstance`), and **before** `main()` returns!

---

## 10. Watching Your C Code Turn Into Assembly (The Ultimate Learning Multiplier)

The fastest way for a basic C programmer to stop feeling intimidated by compilers and SIMD is to **inspect the assembly GCC emits for a 15-line function**. Run this command on any small `.c` or `.cpp` file:

```bash
# Emit clean Intel-syntax assembly (-S) with C source lines interleaved (-fverbose-asm):
g++ -std=c++20 -O3 -mavx2 -mfma -masm=intel -fverbose-asm -S my_test.cpp -o my_test.s
less my_test.s
```

Try compiling the **exact same 6-line C loop** (`for (size_t i = 0; i < n; ++i) y[i] = a * x[i] + y[i];`) three times and diffing the `.s` files:
1. `g++ -O3 -mno-avx -masm=intel -S saxpy.cpp -o saxpy_sse2.s` → watch GCC emit 4-wide `mulps` + `addps` on `xmm` registers (128-bit).
2. `g++ -O3 -mavx -mno-avx2 -mno-fma -masm=intel -S saxpy.cpp -o saxpy_avx1.s` → watch GCC emit 8-wide `vmulps` + `vaddps` on `ymm` registers (256-bit).
3. `g++ -O3 -mavx2 -mfma -masm=intel -S saxpy.cpp -o saxpy_avx2.s` → watch both instructions fuse into a single `vfmadd213ps ymm0, ymm1, DWORD PTR [...]`!

Once you see that once with your own eyes, compiler flags (`-mavx` vs `-mavx2 -mfma`) will never feel mysterious again.

---

## 11. How to Read a 50,000-Line Codebase Without Drowning

When transitioning from 200-line C programs to a full application like SandyR6:

1. **Read `.hpp` Data Structures First, `.cpp` Functions Second:**
   - Famous quote from Linus Torvalds: *"Bad programmers worry about the code. Good programmers worry about data structures and their relationships."*
   - If you understand `Mesh` (`src/core/mesh.hpp`), `SceneObject` (`src/core/scene.hpp`), `Mat4`/`AABB` (`src/core/avx_math.hpp`), and `SliceParams` (`src/core/slicer_cxdlpv4.hpp`), 80% of the `.cpp` logic becomes obvious.
2. **Trace Bottom-Up (Leaf Modules First), Not Top-Down (`main_window.cpp` Last!):**
   - `src/ui/main_window.cpp` is 6,300+ lines of Qt buttons, sliders, menus, and status labels glueing everything together. Never start there!
   - Start at **zero-dependency leaf files**: `memory_budget.{hpp,cpp}` → `avx_math.{hpp,cpp}` → `mesh.{hpp,cpp}` → `primitives.{hpp,cpp}` → `stl_io.{hpp,cpp}`. Each of those can be understood in complete isolation.
3. **Use `tests/test_core.cpp` as Executable Documentation:**
   - Want to know how `csg_boolean`, `make_bolt`, or `slice_to_cxdlpv4` is supposed to be called? Search for its test function in `tests/test_core.cpp`! Unit tests show minimal inputs, exact function calls, and expected outputs with zero GUI noise.
4. **Measure With `perf stat` Before Guessing About Speed:**
   ```bash
   # Measure hardware instructions, CPU cycles, IPC, cache misses, and branch misses:
   perf stat -d ./build/sandyr6_tests
   ```
   - High `LLC-load-misses`? You are **DDR4 bandwidth / cache bound** (improve SoA layout, prefetching, or loop tiling).
   - Low `instructions per cycle` (`IPC < 1.0`) with few cache misses? Check for `div`/`sqrt` chains or branch mispredictions (replace `if` with branchless SIMD `cmp` + `blendv`, or fuse multiply-adds with FMA3).

---

## 12. The 12-Milestone Self-Paced Syllabus (Basic C → Building SandyR6)

Use these **12 concrete milestones** as your personal progress tracker. Only advance when you can answer the **Gate Check** without looking at notes:

| Milestone | Focus | Reading & Practice | Gate Check (Test Yourself!) |
|---|---|---|---|
| **M1** | Binary files, fixed-width types & memory alignment | CS:APP Ch. 2; [TECHNICAL_GUIDE.md](TECHNICAL_GUIDE.md) §1 & §3; **Kata 1** (`.stl` reader in C) | Why can't you `fread(&my_struct, sizeof(my_struct), 1, fp)` on a 50-byte STL triangle without worrying about struct padding and endianness? |
| **M2** | Object files, static libraries, linker & `dlopen` | CS:APP Ch. 7; run `nm`, `ldd`, `objdump -d` on Kata 1; `man 3 dlopen` | Why does `-lvulkan` fail before `main()` when `libvulkan.so.1` is missing, whereas `dlopen("libvulkan.so.1", ...)` lets the app fall back to CPU? |
| **M3** | Function pointers & C dispatch tables | King Ch. 17.7; **Kata 2** (`main.c` + `avx1.c` + `avx2.c`) | Why must `isa_dispatch.cpp` itself be compiled with `-mno-avx -mno-avx2`, and why do we dispatch per-batch rather than per-vertex? |
| **M4** | Minimal Data-Oriented C++20 & Sanitizers | [TECHNICAL_GUIDE.md](TECHNICAL_GUIDE.md) §2; compile Kata 1/2 under `g++ -std=c++20 -fsanitize=address,undefined` | What three pointers live inside `std::vector<float>`, and what happens to old element pointers after `push_back()` triggers reallocation? |
| **M5** | 3D Vectors, Matrices, Normals & Signed Volume | Dunn & Parberry Ch. 2–5; [01_avx_math_and_memory.md](code_walkthrough/01_avx_math_and_memory.md); [02_mesh_and_primitives.md](code_walkthrough/02_mesh_and_primitives.md) | Why is `Mat4` $4 \times 4$ instead of $3 \times 3$, where do `(tx, ty, tz)` sit in OpenGL column-major order, and how does $V_0 \cdot (E_1 \times E_2) / 6$ measure resin mL? |
| **M6** | Mesh Topology, Welding, Modifiers & CSG | [03_mesh_ops_and_csg.md](code_walkthrough/03_mesh_ops_and_csg.md); [04_stl_and_obj_io.md](code_walkthrough/04_stl_and_obj_io.md) | Why does a raw binary STL have 3x duplicated vertices, how does spatial-hash welding reconnect triangles, and what defines a watertight manifold edge? |
| **M7** | Raycasting & Branchless 8-Wide SIMD | Ericson Ch. 5.3; Intel Intrinsics Guide; **Kata 3** (ASCII sphere raycaster) | How do `_mm256_cmp_ps`, `_mm256_blendv_ps`, and `_mm256_movemask_ps` replace `if / else` inside an 8-lane vector loop? |
| **M8** | AVX 1.0 → AVX2 + FMA3 + DDR4 Tuning | Algorithmica HPC (SIMD & Caches); Phases 1–5 of [AVX2_ISA_GPU_ROADMAP.md](AVX2_ISA_GPU_ROADMAP.md) | What 3 instruction-level advantages does Kaby Lake AVX2+FMA3 have over Sandy Bridge AVX 1.0 in SandyR6's curve & mesh kernels? |
| **M9** | MSLA Slicing, Supports & Resin Physics | [05_halot_r6_slicer_and_supports.md](code_walkthrough/05_halot_r6_slicer_and_supports.md); [09_engineering_lab_engines.md](code_walkthrough/09_engineering_lab_engines.md); **Kata 4** | Why does Non-Zero Winding prevent hollow voids where a support pin overlaps a model, unlike even-odd XOR rasterization? |
| **M10** | Headless Vulkan Compute & PCIe Roofline Math | Neil Henning Vulkan Compute guide; **Kata 5**; Phase 6 of [AVX2_ISA_GPU_ROADMAP.md](AVX2_ISA_GPU_ROADMAP.md) | Why is `compute_aabb` slower over PCIe on a GeForce 940MX than on CPU DDR4, and why must Vulkan cleanup happen before `exit()` tears down a `dlopen`'d NVIDIA ICD? |
| **M11** | OpenGL 3.3 Core Viewport & Qt6 Architecture | `learnopengl.com` Getting Started; [06_scene_and_viewport.md](code_walkthrough/06_scene_and_viewport.md); [07_main_window.md](code_walkthrough/07_main_window.md); **Kata 6** | Why must background worker threads (like the slicer or WiFi client) never touch `QWidget` pointers directly? |
| **M12** | Cross-Platform Mastery (WiFi Companion & Android NEON) | [11_halot_r6_wifi_companion.md](code_walkthrough/11_halot_r6_wifi_companion.md); [12_android_neon_port_and_jni.md](code_walkthrough/12_android_neon_port_and_jni.md); Phase 7 of [AVX2_ISA_GPU_ROADMAP.md](AVX2_ISA_GPU_ROADMAP.md) | How does keeping `avx_math.hpp` as a stable C-style forwarding façade allow the exact same `src/core/` C++ geometry/slicer files to run on Kaby Lake AVX2, Sandy Bridge AVX1, NVIDIA Vulkan, and Android ARM64 NEON? |
