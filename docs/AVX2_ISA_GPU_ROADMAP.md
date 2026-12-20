# SandyR6 Refactor Roadmap: Modular ISA (Scalar → AVX 1.0 → AVX2+FMA3), DDR4 Memory & Vulkan Compute Offload

> **How to use this document (Read This First)**
>
> This roadmap is a **guided compass, not a solution manual**. There are **no copy-paste implementations** here. Every phase gives you:
> 1. **The mental model** in plain C terms (structs, function pointers, object files, memory layout, hardware queues).
> 2. **What to inspect** in the existing `dev` codebase before changing anything.
> 3. **Design questions** you should answer on paper (or in a scratch note) before writing code.
> 4. **How to split the work** so every file stays small enough for your local **Qwen 3.5 2B (8k ctx)** and **Qwen 2.5 3B (16k ctx)** workflow.
> 5. **How to verify** your work with `ctest`, `objdump`, and `scripts/check_token_budget.py`.
>
> **Golden rule for working with local 2B/3B models without becoming a "meat proxy":**
> - *You* own the architecture, struct definitions, file boundaries, and test assertions.
> - Ask your local model to explain an unfamiliar intrinsic, review one small function, or help draft one isolated leaf kernel—never ask it to redesign multiple files at once.
> - If you don't understand a line a model suggests, don't paste it. Look up the instruction or API call first.
>
> **Companion Ground-Up Curriculum:**
> - **New to pointers, `std::vector`, or `malloc`/`free`?** Start with **[C_AND_PROGRAMMING_CORNERSTONE.md](C_AND_PROGRAMMING_CORNERSTONE.md)** (only basic arrays required!).
> - If any systems C, linker/`dlopen`, cache-line, SIMD masking, 3D geometry, or Vulkan Compute concept below feels unfamiliar, pause and work through **[LEARNING_FROM_C_TO_SANDYR6.md](LEARNING_FROM_C_TO_SANDYR6.md)** (especially **Kata 2** before Phase 1, **Kata 3** before Phase 4, and **Kata 5** before Phase 6) alongside **[00_build_and_entry.md](code_walkthrough/00_build_and_entry.md)** and **[01_avx_math_and_memory.md](code_walkthrough/01_avx_math_and_memory.md)**.

---

## Hardware Context: From ThinkPad T420 → ASUS ZenBook UX310UQ

Before writing a line of code, compare the two machines your codebase must respect:

| Hardware Aspect | Old Target (ThinkPad T420) | New Primary Target (ASUS ZenBook UX310UQ) | Architectural Implication |
|---|---|---|---|
| **CPU** | Core i5-2520M (Sandy Bridge, 2C/4T) | Core i5-7200U (Kaby Lake, 2C/4T) | Supports **AVX2**, **FMA3**, **BMI1/2**, **F16C** — *must still run on AVX 1.0 & Scalar CPUs* |
| **System RAM** | 10 GB DDR3 (shared with HD 3000) | 8 GB (~7.6 GiB usable) DDR4 | **Higher bandwidth, slightly less total capacity!** Hardcoded 10 GB DDR3 ceilings are now dangerous |
| **GPU** | Intel HD 3000 (shared RAM, no Vulkan) | Intel HD 620 + **NVIDIA GeForce 940MX (2 GiB DDR3 VRAM)** | Discrete GPU available via **Vulkan Compute** (`nvidia_icd.json`), but connected over **PCIe** with slower DDR3 VRAM than GDDR5 |
| **Companion / Android** | Desktop Companion + Android arm64 NEON | Same | Keep `avx_math.hpp` public symbols stable so mirrored `src/core/` files still compile on Android NEON untouched |

---

## Local LLM & Modular Context Rules (Non-Negotiable)

Your repository already contains a token budget checker:
- Inspect `scripts/check_token_budget.py` and `docs/AI_MAP.md`.
- Run it now to see the current baseline:
  ```bash
  python3 scripts/check_token_budget.py
  ```
- **Target constraints for every file you create or refactor:**
  - Every source/header file (`.cpp`, `.hpp`, `.h`, `.c`): **`<= 2,500` est. tokens (~8,250 bytes)** so a single file + `AI_MAP.md` + prompt + full rewrite fits inside **Qwen 3.5 2B (8k ctx)**, and 3–4 related files fit inside **Qwen 2.5 3B (16k ctx)**.
  - `docs/AI_MAP.md`: **`<= 900` est. tokens (~2,970 bytes)**.
  - Every `docs/maps/*.md`: **`<= 1,400` est. tokens (~4,620 bytes)**.
- Notice that `src/core/avx_math.cpp` is currently **~14,967 est. tokens (1,217 lines)**—roughly **6x over** the 2B-8k limit. Modularizing by ISA tier and responsibility isn't just cleaner C architecture; it directly solves your local LLM context budget.

---

## Phase 0: Pre-Flight Recon & Hygiene (Do Before Coding)

### What to inspect
1. **Git hygiene check:** Read `.gitignore` all the way to the bottom. Notice anything broken or overly broad near the end of the file that would silently hide brand-new files you create under `src/`? Fix that first on your working branch so `git status` never hides your new files.
2. **Current build flags:** Read `CMakeLists.txt` and `sandyr6-companion/CMakeLists.txt`. Find where `-march=sandybridge -mavx ... -mno-avx2 -mno-fma` is applied globally.
3. **Current SIMD & memory footprint:**
   - Read `src/core/avx_math.hpp` (all public types and kernel signatures).
   - Skim `src/core/avx_math.cpp` to list every distinct kernel (count them—how many are pure vertex geometry, how many are indexed triangle mesh ops, and how many are engineering curve evaluators?).
   - Read `src/core/memory_budget.hpp` and `src/core/memory_budget.cpp`.
   - Read `sandyr6-android/app/src/main/cpp/core/avx_math.hpp` to understand *why* keeping the `avx_*` function names as thin forwarding wrappers protects the Android NEON port.
4. **Hardware probe on your UX310UQ:** Run these shell commands and record the output:
   ```bash
   lscpu | grep -E 'Model name|Flags'
   free -h
   vulkaninfo --summary | grep -A 25 'Devices:'
   which glslc glslangValidator spirv-val
   ```

### Checkpoint
Before moving to Phase 1, write down:
- The exact list of kernels in `avx_math.hpp` (grouped into logical buckets that each stay under ~7.5 KB).
- Which GPU shows up as `PHYSICAL_DEVICE_TYPE_DISCRETE_GPU` in `vulkaninfo --summary`.
- Why `CMakeLists.txt` currently forces the entire binary into a single CPU architecture.

---

## Phase 1: Understand Why Single-`-march` Fails & Design Your C Dispatch Table

### The C Systems Concept: Translation Units & Function Pointer Tables
If you compile an entire program with `-mavx2 -mfma`, the compiler is allowed to emit AVX2/FMA instructions **anywhere**—even inside `main()`, `Mat4::inverted()`, or `std::vector` loops—*before* your CPUID check ever runs. On a Sandy Bridge laptop, the OS kills the process immediately with `SIGILL` (Illegal Instruction).

The classic C solution used by FFmpeg, OpenBLAS, and Zstd has three parts:
1. **Separate Translation Units (`.cpp` files):**
   - **Baseline / Scalar TUs** compiled with `-march=x86-64 -msse2 -mno-avx -mno-avx2 -mno-fma`. Zero AVX instructions can ever appear here.
   - **AVX 1.0 TUs** compiled *only* with `-mavx -msse4.2 -mpopcnt -mno-avx2 -mno-fma` (using CMake's per-file `set_source_files_properties(... COMPILE_OPTIONS ...)`).
   - **AVX2 + FMA3 TUs** compiled *only* with `-mavx2 -mfma -mbmi2 -mf16c`.
2. **A `struct` of C Function Pointers (a "vtable" without C++ virtual inheritance):**
   - One `struct` holds one function pointer slot for each kernel (e.g., transform, AABB, normals/metrics, raycast, taper, offset, lerp, and the 4 curves).
   - Each ISA tier exposes a single getter returning a `const` reference/pointer to its populated table.
3. **One Runtime Selector (compiled in a Baseline TU!):**
   - At startup, probes the CPU, picks the best safe table (`AVX2 -> AVX1 -> Scalar`), and stores the active tier (e.g., in a `std::atomic`).
   - Thin wrappers in `avx_math.cpp` simply forward `avx_foo(...)` → `active_table().foo(...)`.

### Design Questions to Answer First
1. What `enum` values represent your ISA tiers? (Think: ordered from safest fallback to highest capability.)
2. Why MUST the `detect_cpu_info()` / dispatch `.cpp` file be compiled **without** `-mavx` or `-mavx2`?
3. What happens if someone tries to force `AVX2` at runtime on a Sandy Bridge CPU? How should your `set_active_isa(...)` function prevent `SIGILL`?
4. How could an environment variable (e.g., `SANDYR6_FORCE_ISA=scalar|avx1|avx2`) let you benchmark and test all three tiers on your UX310UQ without needing a physical ThinkPad T420 on your desk?
5. Look at `src/core/avx_math.cpp`: `Mat4` and `AABB` methods don't use SIMD intrinsics at all. If you move `Mat4` and `AABB` into their own small `.cpp` file (e.g., `mat4_aabb.cpp`), how small does `avx_math.cpp` become?

### What to Look Up
- CMake documentation for `set_source_files_properties(... PROPERTIES COMPILE_OPTIONS ...)` and `target_sources`.
- C function pointer typedefs / struct members (e.g., `void (*fn_name)(args...)`).

---

## Phase 2: Safe Runtime CPU Detection (`CPUID` + `XGETBV`)

### The Concept (and the Classic Trap!)
Reading `CPUID` leaf 1 and leaf 7 alone is **not enough** to safely execute AVX or AVX2 instructions.
- `CPUID` tells you what the **silicon** supports.
- An older OS kernel (or VM hypervisor) might not save/restore the 256-bit `YMM` registers during context switches.
- Therefore, Intel's manual specifies a **two-step handshake**:
  1. Check `CPUID` leaf 1 `ECX` for both `OSXSAVE` (bit 27) and `AVX` (bit 28).
  2. Only if `OSXSAVE` is set, execute the `xgetbv` instruction (`ECX = 0`) to read `XCR0`, and verify bits `1` and `2` (`(xcr0 & 0x6) == 0x6`, meaning the OS saves both XMM and YMM state).
  3. Only when that OS YMM check passes can you mark `AVX`, `FMA` (leaf 1 `ECX` bit 12), `F16C` (leaf 1 `ECX` bit 29), and `AVX2` (leaf 7 subleaf 0 `EBX` bit 5) as usable!

### What to Inspect
- Read `detect_cpu_info()` in `src/core/avx_math.cpp` (around lines 305–345).
- Check carefully: does the existing code guard `has_fma` behind the `xgetbv` OS YMM check, or is there a subtle bug there?

### Design Questions
1. What additional flags does your i5-7200U expose that `CpuInfo` doesn't record yet? (Hint: `BMI2` in leaf 7 `EBX` bit 8, `F16C` in leaf 1 `ECX` bit 29.)
2. When selecting the maximum supported ISA tier at startup, should `Avx2` require **both** `has_avx2` AND `has_fma`? (Think about what happens if your `avx2_*.cpp` files are compiled with `-mavx2 -mfma` and run on a hypothetical CPU with AVX2 but without FMA!)
3. What if the project is built in a legacy CMake mode (e.g., `SANDYBRIDGE_ONLY` or `SCALAR_ONLY`) where the AVX2 `.cpp` files aren't even compiled? How should compile-time macros cap `detected_max_isa()` cleanly?

### Verification
- Run `objdump -d` on your dispatch `.o` file and grep for `%ymm` — the count **must be `0`**.

---

## Phase 3: Emergency Scalar & Legacy AVX 1.0 Fallback Modules

### Goal
Before writing a single AVX2 instruction, prove your modular dispatch works end-to-end with **two** isolated tiers:
1. **Emergency Scalar (`src/core/isa/scalar_*.cpp`)**: Pure C/C++ scalar loops, compiled with `-mno-avx -mno-avx2 -mno-fma`. Zero SIMD intrinsics. This is also your **ground-truth mathematical reference** for testing SIMD accuracy!
2. **Legacy AVX 1.0 (`src/core/isa/avx1_*.cpp`)**: Move the existing Sandy Bridge AVX 1.0 kernels out of `avx_math.cpp` into small, focused files compiled strictly with `-mavx -msse4.2 -mpopcnt -mno-avx2 -mno-fma`.

### Keeping Every File Inside Qwen 2B (8k) / 3B (16k) Budgets
Don't dump all 11 kernels into one giant `avx1.cpp`! Group them so each file stays around **4–7.5 KB (`< 2,500` est. tokens)**:
- One small TU for point transforms / AABB / vertex deformers (`taper`, `offset`, `lerp`).
- Split heavy indexed-mesh ops (`compute_face_normals_and_metrics` vs `raycast_mesh`) if combining them exceeds ~8 KB.
- Split the 4 engineering curves (exponential `jacobs`/`support` vs polynomial `structural`/`post_cure`) if combining them exceeds ~8 KB.
- **Smart C trick to save lines & tokens:** Notice that every SIMD kernel has a scalar "tail loop" for the last `count % 8` elements. Instead of duplicating the scalar tail code inside every AVX1 and AVX2 file, can the SIMD tail simply call `get_scalar_kernels().<same_kernel>(ptr + simd_end, count - simd_end, ...)`? Think about which kernels can do that cleanly (and watch out for `triangle_index` offset in `raycast_mesh`!).

### Verification
- Run `python3 scripts/check_token_budget.py` on every new file you added — target **0 files over 2,500 tokens**.
- Audit every `avx1_*.o` with `objdump`:
  ```bash
  objdump -d build/CMakeFiles/sandyr6_core.dir/src/core/isa/avx1_*.cpp.o \
    | grep -cE '\b(vfmadd|vfmsub|vfnmadd|vfnmsub|vpgather|vgather|vpermd|vpermq|vpsllvd|vpsrlvd)\b'
  ```
  Result **must be `0`**.
- Audit every `scalar_*.o` with `objdump ... | grep -c '%ymm'` — result **must be `0`**.

---

## Phase 4: AVX2 + FMA3 + DDR4 Bandwidth Optimization

### What Actually Changed Between Sandy Bridge (AVX 1.0) and Kaby Lake (AVX2 + FMA3 + DDR4)?
Study the Intel Intrinsics Guide for each of these four upgrades and plan where each applies in SandyR6:

1. **FMA3 (Fused Multiply-Add): `a * b + c` in ONE instruction & ONE rounding**
   - On Sandy Bridge, `m00*vx + m01*vy + m02*vz + m03` takes 3 multiplies + 3 adds (6 vector ops). With `_mm256_fmadd_ps`, it drops to **3 instructions** with better floating-point precision!
   - Where else does `a * b ± c` appear?
     - Cross products: `a*b - c*d` → `_mm256_fmsub_ps`
     - Dot products (3-component): nested `_mm256_fmadd_ps`
     - Taper, normal offset (`p + n * d`), lerp, Horner polynomials in `exp2` (`p = p * f + c_k`), `1.0 - slope * x` (`_mm256_fnmadd_ps`).
2. **True 256-bit Integer SIMD (`_mm256_add_epi32`, `_mm256_slli_epi32`)**
   - Look closely at how `avx_eval_jacobs_exposure_curve` and `avx_eval_support_thickness_curve` compute `2^k` in `src/core/avx_math.cpp` right now!
   - Why did the Sandy Bridge version have to split a 256-bit `__m256i` into two 128-bit `__m128i` halves (`lo`/`hi`), shift each with SSE2, and re-insert them?
   - How does AVX2 collapse those 6 instructions into **2**?
3. **Hardware Vector Gather (`_mm256_i32gather_ps`)**
   - Look at `compute_face_normals_and_metrics` and `raycast_mesh` in `avx_math.cpp`. On Sandy Bridge, vertices had to be manually gathered in a scalar `for (k = 0; k < 8; ++k)` loop into stack arrays `a0x[8]`...`a2z[8]`.
   - With AVX2, you can load 8 `uint32_t` triangle indices directly into a `__m256i` (`_mm256_loadu_si256`) and gather 8 `float`s at once with `_mm256_i32gather_ps(base_ptr, idx_vec, 4)` (scale = `sizeof(float) = 4`).
   - *Benchmarking question:* Hardware gathers were slow on Haswell, much better on Skylake/Kaby Lake. Measure both on your i5-7200U!
4. **DDR4 Bandwidth & Cache-Line Alignment**
   - A modern x86 cache line is **64 bytes** (16 floats). Check `AlignedAllocator` in `src/core/avx_math.hpp` — it currently aligns to 32 bytes. Upgrading alignment to 64 bytes keeps every SoA array cache-line aligned (still a valid multiple of 32 for AVX/AVX2) and reduces split-line loads during DDR4 streaming.
   - For bandwidth-bound loops (`compute_aabb`), why does **2-way loop unrolling** (two independent `min`/`max` accumulator chains processing 16 floats per iteration) run faster on Kaby Lake's dual 256-bit load ports?
   - Explore `_mm_prefetch(..., _MM_HINT_T0)` a few cache lines ahead on large streaming vertex transforms, and test whether lowering the OpenMP `#pragma omp parallel for if(...)` threshold helps saturate dual-channel DDR4 on your 2C/4T i5-7200U.

### Verification
- Audit `avx2_*.o` with `objdump` and confirm you actually see `vfmadd*`, `vfmsub*`, and `vgatherdps` instructions (count **> 0**).
- Write a parity test that runs **all 11 kernels** under `Scalar`, `Avx1`, and `Avx2` on identical test meshes/curves (use a non-multiple-of-8 length like `103` so you test both the SIMD body AND the scalar tail!) and asserts numerical agreement within a tight tolerance.

---

## Phase 5: Dynamic DDR4 Host RAM & Discrete VRAM Memory Budget

### What to Inspect
Read `src/core/memory_budget.hpp` and `src/core/memory_budget.cpp`.
Notice what is currently hardcoded:
- `kDefaultSystemBudgetBytes = 10 GiB`
- `kDefaultAppCeilingBytes = 6.5 GiB`
- Comments assuming ThinkPad T420's 10 GB DDR3 + Intel HD 3000 shared memory.

### Why This Matters on Your ZenBook UX310UQ
Your ZenBook has **~7.63 GiB usable DDR4 RAM** (with 0 swap!) plus a separate **~2 GiB DDR3 VRAM** on the NVIDIA 940MX.
- Leaving a hardcoded `6.5 GiB` app ceiling on a `7.63 GiB` machine with 0 swap risks triggering the Linux OOM killer—especially if you also run a local Qwen model!
- Meanwhile, the GPU's VRAM is **physically separate** from host DDR4 RAM and needs its own budget tracker.

### Design Questions
1. In `MemoryBudget`'s constructor, how can you query `query_system_memory()` once and derive sensible percentages (e.g., ~65% of `total_ram_bytes` for `app_ceiling`, ~18% for `undo_ceiling`, clamped to safe min/max bounds)?
2. What new fields/methods does `MemoryBudget` need to track discrete VRAM (`vram_budget_bytes`, `vram_used_bytes`, `can_allocate_vram(bytes)`)? Why should you cap usable compute VRAM below 100% (e.g., 75%) on a 2 GiB GPU that may also drive display/OpenGL buffers?
3. How do you ensure existing callers across `scene.cpp`, `mesh_ops.cpp`, `slicer_cxdlpv4.cpp`, `project_io.cpp`, and `main_window.cpp` keep compiling with zero breaking changes?

---

## Phase 6: Headless Vulkan Compute GPU Offloading (NVIDIA GeForce 940MX DDR3)

### Why Vulkan Compute (and Why Dynamic `dlopen`)?
- Your UX310UQ already exposes the **NVIDIA GeForce 940MX** directly through `/usr/share/vulkan/icd.d/nvidia_icd.json` — and Vulkan Compute works **100% headless** (no X11/Wayland window needed, so `ctest` unit tests run directly on the 940MX!).
- **Crucial portability trick for basic C programmers:** If you link `-lvulkan` directly at compile time, your binary will refuse to start (`error while loading shared libraries: libvulkan.so.1`) on an old Sandy Bridge ThinkPad T420 without Vulkan drivers.
- Instead, use POSIX `dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL)` + `dlsym(..., "vkGetInstanceProcAddr")` with `#define VK_NO_PROTOTYPES` before `#include <vulkan/vulkan.h>`. If `libvulkan.so.1` doesn't exist, your GPU engine cleanly reports `available = false` and SandyR6 falls straight back to CPU ISA dispatch (`AVX2 -> AVX1 -> Scalar`)!

### The PCIe Breakeven Problem (940MX DDR3 Reality Check)
A discrete mobile GPU is **NOT** faster than AVX2+DDR4 for small meshes!
- Every GPU offload pays: buffer bind + PCIe upload + command submit + GPU execution + fence wait + PCIe readback.
- On a GeForce 940MX (Maxwell GM108M, 384 CUDA cores, 64-bit DDR3 VRAM over PCIe x4), transforming 500 vertices on GPU is **slower** than AVX2 on CPU. Transforming 50,000–500,000 vertices starts paying off.
- Therefore, your GPU engine **must** enforce:
  1. A tunable minimum batch threshold (e.g., `min_offload_count`, default ~`16384` vertices, overridable via env var for benchmarking).
  2. A VRAM budget check via `MemoryBudget::can_allocate_vram(...)`.
  3. A kill-switch (`set_enabled(false)` / `SANDYR6_DISABLE_GPU=1`) so CPU-only fallback is always one toggle away.

### Vulkan Compute Mental Model (In Plain C Steps)
Think of Vulkan Compute as an explicit C state machine—there is zero magic once you map the 9 steps:
1. **Load loader:** `dlopen("libvulkan.so.1")` → fetch `vkGetInstanceProcAddr` → fetch `vkCreateInstance`.
2. **Create `VkInstance`** → load the remaining ~40 function pointers via `vkGetInstanceProcAddr`.
3. **Pick `VkPhysicalDevice`:** enumerate GPUs, check each GPU's queue families for `VK_QUEUE_COMPUTE_BIT`, and **score `VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU` highest** (picks your NVIDIA 940MX over Intel HD 620!). Sum its `VK_MEMORY_HEAP_DEVICE_LOCAL_BIT` heaps to get total VRAM.
4. **Create logical `VkDevice` + `VkQueue`** for that compute queue family.
5. **Create `VkCommandPool` + `VkCommandBuffer` + `VkFence`** (for CPU-GPU synchronization).
6. **Compile GLSL 450 `.comp` shaders → SPIR-V** at build time using `glslc`:
   - Start with two clean embarrassingly-parallel SoA kernels: `transform_points.comp` (6 storage buffers: `sx/sy/sz`, `dx/dy/dz` + push constants for the 3 matrix rows & `count`) and `offset_normals.comp`.
   - Write a tiny Python build script (`scripts/embed_spv.py`) to turn `.spv` bytes into a generated C++ `uint32_t[]` header so the binary needs no external shader files at runtime.
7. **Create `VkPipeline` + `VkDescriptorSetLayout` + `VkPipelineLayout` + `VkDescriptorPool`/`VkDescriptorSet`** per shader.
8. **Dispatch a job:** allocate `HOST_VISIBLE | HOST_COHERENT` storage buffers → `vkMapMemory` + `memcpy` inputs → update descriptor set → record `vkCmdBindPipeline` / `vkCmdBindDescriptorSets` / `vkCmdPushConstants` / `vkCmdDispatch((count + 255) / 256, 1, 1)` → `vkQueueSubmit` with fence → `vkWaitForFences` → `vkMapMemory` + `memcpy` outputs → destroy buffers.
9. **Wire into `avx_math.cpp`:** Try `GpuComputeEngine` first; if it returns `false` (disabled, below PCIe threshold, no Vulkan, or VRAM limit exceeded), fall through seamlessly to `active_isa_kernels()`.

### Real-World Pitfall to Watch Out For (Save Yourself Hours!)
- **Static destruction order + `dlopen` ICD teardown on Linux/NVIDIA:** If you put `GpuComputeEngine` in a function-local `static` singleton and lazily `dlopen("libvulkan.so.1")` later, the NVIDIA ICD registers its own exit destructors *after* your singleton was constructed. At process `exit()`, Linux runs destructors in LIFO order—meaning the NVIDIA ICD can unload/invalidate its function pointers *before* `~GpuComputeEngine()` runs, causing a segfault right after `main()` returns!
  - *How to avoid it:* Provide an explicit `shutdown()` method (to call before `main()` exits), keep `libvulkan.so.1` mapped for process lifetime (don't `dlclose` NVIDIA's ICD during `__cxa_finalize`), and verify with `gdb` if a test crashes on exit!

### Keeping GPU Files Within the 2,500-Token Budget
Split the Vulkan backend into 3–4 small files (each `< 2,500` tokens):
- `gpu_compute.hpp` (public API)
- `vk_context.hpp` (internal structs & function pointer table)
- `vk_loader.cpp` (`dlopen`, device selection, init/destroy)
- `vk_pipeline.cpp` (buffer allocation & compute pipeline builder)
- `vk_compute.cpp` (descriptor binding, command buffer submit, public kernel methods)
- `gpu_compute_stub.cpp` (tiny no-op fallback when Vulkan is disabled at CMake time)

---

## Phase 7: Shared CMake Module, Companion, UI Hardware Monitor & AI Maps

1. **Deduplicate CMake (`cmake/SandyR6Isa.cmake`):**
   - Both `CMakeLists.txt` (Desktop `sandyr6`) and `sandyr6-companion/CMakeLists.txt` share `src/core/` math & memory modules.
   - Create a single CMake function that configures `SANDYR6_ISA_MODE` (`AUTO`, `SANDYBRIDGE_ONLY`, `SCALAR_ONLY`), per-TU compile options, and optional `glslc` SPIR-V compilation.
2. **Hardware Monitor UI (`src/ui/main_window.cpp`):**
   - Update the status bar and Hardware Monitor dock (`setup_status_bar()` and `update_hardware_monitor()`) so they display the live `active_isa_level()`, CPU flags (`AVX2`, `FMA`, `AVX1`, `SSE4.2`), active Vulkan compute device + VRAM, and dynamic host RAM instead of hardcoded `"AVX 1.0 (Sandy Bridge)"` / `"System DDR3"` strings.
3. **Standalone Modular Test Binary (`tests/test_isa_gpu.cpp`):**
   - Instead of bloating the already-large `tests/test_core.cpp`, add a new `< 2,500`-token test executable in CMake covering:
     - Runtime `Scalar` vs `Avx1` vs `Avx2` parity across all 11 kernels.
     - Dynamic `MemoryBudget` bounds against `/proc/meminfo`.
     - Headless Vulkan Compute parity on the NVIDIA 940MX + verification that small batches (< threshold) stay on CPU + clean `shutdown()`.
4. **Update AI Maps (`docs/AI_MAP.md`, `docs/maps/core.md`, `docs/maps/companion.md`, `docs/maps/desktop_ui_tests.md`):**
   - Document the new `src/core/isa/` and `src/core/gpu/` modules, new CMake options, and updated `objdump` audit commands.
   - Keep `AI_MAP.md <= 900` tokens and each `docs/maps/*.md <= 1,400` tokens!

---

## Phase 8: Scientific Profiling, Sanitizer Audits & Empirical PCIe Breakeven Tuning

Once everything compiles and passes functional parity, validate your work like a systems engineer rather than guessing:

1. **Sanitizer Sweep Across Every ISA Tier (Catch Hidden Out-of-Bounds / Alignment Bugs):**
   - Build a temporary Debug + Sanitizer tree in `/tmp/sandyr6-asan` with `-fsanitize=address,undefined -fno-omit-frame-pointer -g`.
   - Run your ISA test suite four times (`SANDYR6_FORCE_ISA=scalar`, `avx1`, `avx2`, and with Vulkan GPU offload active). Pay special attention to unaligned pointer casts (`reinterpret_cast<const __m256i*>`) vs. unaligned intrinsics (`_mm256_loadu_si256` / `_mm256_loadu_ps`) and tail indices when `count` is not a multiple of 8 or 16!
2. **Calculate Real Achieved DDR4 Bandwidth (GB/s):**
   - Time 100 iterations of `transform_points_copy` on `N = 1,048,576` vertices ($24\text{ bytes/vertex} = 25.16\text{ MB}$ moved per call) across `Scalar`, `AVX 1.0`, and `AVX2 + FMA3`:
     $$\text{Achieved Bandwidth (GB/s)} = \frac{100 \times N \times 24\text{ bytes}}{\text{elapsed\_seconds} \times 10^9}$$
   - Compare single-threaded vs. OpenMP (`OMP_NUM_THREADS=1` vs. `4`) and run `perf stat -d` to observe IPC, L1/LLC cache misses, and how close your Kaby Lake DDR4 channel gets to its ~25–30 GB/s practical ceiling.
3. **Measure Your Real 940MX PCIe Breakeven Curve:**
   - Sweep batch sizes $N \in \{1024, 4096, 8192, 16384, 32768, 65536, 262144, 1048576\}$ comparing **CPU AVX2+FMA3** wall time against **Vulkan 940MX** total wall time (upload + dispatch + fence wait + readback).
   - Plot or tabulate the crossover $N^*$ where Vulkan matches or beats CPU (and observe *why* persistent GPU-resident buffers beat one-shot PCIe upload+readback!). Tune your default `min_offload_count` based on your own measured numbers.

---

## Final Verification Checklist (Definition of Done)

You are done when **every single check below passes**:

- [ ] **Default Multi-ISA Build (`AUTO`):** `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build -j4 && ctest --test-dir build --output-on-failure` passes 100%.
- [ ] **Runtime Fallback Proof:** Running your ISA test binary with `SANDYR6_FORCE_ISA=scalar`, `SANDYR6_FORCE_ISA=avx1`, `SANDYR6_FORCE_ISA=avx2`, and `SANDYR6_DISABLE_GPU=1` all exit `0` and pass parity.
- [ ] **Legacy Sandy Bridge Build Proof:** Configuring with `-DSANDYR6_ISA_MODE=SANDYBRIDGE_ONLY -DSANDYR6_ENABLE_VULKAN_COMPUTE=OFF` compiles cleanly, passes tests under `AVX 1.0`, and `objdump -d` reports **`0`** AVX2/FMA/gather instructions in the entire binary.
- [ ] **Per-TU ISA Isolation Audit:**
  - `avx1_*.o` has **`0`** AVX2/FMA/gather instructions.
  - `scalar_*.o` & `isa_dispatch.o` have **`0`** `%ymm` registers.
  - `avx2_*.o` has **`> 0`** `vfmadd*`/`vfmsub*`/`vgatherdps` instructions.
- [ ] **Companion Build:** `sandyr6-companion` compiles cleanly using the shared `cmake/SandyR6Isa.cmake`.
- [ ] **Local LLM Context Budget:** Every new/refactored source file is `<= 2,500` est. tokens and all AI maps pass `python3 scripts/check_token_budget.py`.
- [ ] **Android Mirror Intact:** No mirrored files in `src/core/` broke compatibility with `sandyr6-android/app/src/main/cpp/core/avx_math.hpp`.
