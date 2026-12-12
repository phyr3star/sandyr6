# 12 — Android ARM64 NEON Port, Zero-Qt Forwarding Header, JNI Bridge, OpenGL ES 3.2, and Kotlin UI

This chapter is a ground-up technical walkthrough of **SandyR6 Android v0.6rc** — the 100% native Android port of the SandyR6 3D CAD, Chitubox-style support generator, Resin Engineering Lab, and Creality Halot R6 `.cxdlpv4` slicer, tuned for **ARMv8.2-A 64-bit (`arm64-v8a`)** mobile SoCs (specifically the vivo V60 Lite 5G's **MediaTek Dimensity 7360-Turbo**: 4× Cortex-A78 @ 2.5 GHz + 4× Cortex-A55 @ 2.0 GHz + ARM Mali-G615 MC2 GPU).

We cover every layer from bare ARM64 silicon up to the Android touchscreen:
1. `sandyr6-android/app/src/main/cpp/CMakeLists.txt` (lines 1–93) — Android NDK cross-compilation, static OpenMP, and **Android 15 16 KB ELF page alignment**
2. `sandyr6-android/app/src/main/cpp/core/avx_math.hpp` (109 lines) & `core/neon_math.{hpp,cpp}` (247 + 1,119 lines) — the **zero-Qt forwarding header** trick and ARMv8.2-A NEON SIMD kernels
3. `sandyr6-android/app/src/main/cpp/jni/native_bridge.cpp` (1,271 lines) & `java/com/sandyr6/android/NativeEngine.kt` (155 lines) — **JNI (Java Native Interface)** from C fundamentals, multi-thread `std::mutex` protection, and JSON marshaling
4. `sandyr6-android/app/src/main/cpp/renderer/gles3_viewport.{hpp,cpp}` (121 + 699 lines) & `ViewportGLView.kt` (108 lines) — **OpenGL ES 3.2** vs. Desktop GL 3.3 Core and multi-touch interaction
5. `java/com/sandyr6/android/UiKit.kt` (245 lines), `CalculatorTabs.kt` (985 lines), & `MainActivity.kt` (804 lines) — programmatic Kotlin UI, collapsible drawer, `ResinLabTabController`, and Android SAF file I/O

> **Prerequisite assumption:** This guide assumes you only know **basic C** (pointers, structs, bitmasks, loops, functions, and basic memory layout). Every C++20, ARM64 NEON intrinsic, ELF linker flag, JNI symbol rule, OpenGL ES shader rule, and Kotlin language construct is explained gently from first principles.

---

## 1. Architecture Overview & Android NDK Build (`CMakeLists.txt`)

### 1.1 One C++ Core, Two Completely Different Computers

Look at the remarkable architectural split in SandyR6 v0.6rc:

```text
  ┌─────────────────────────────────────────────────────────────────────┐
  │       SHARED ZERO-QT C++20 CORE (14 modules, unchanged logic!)      │
  │  mesh • primitives • mesh_ops • csg • stl_io • obj_io • supports    │
  │  slicer_cxdlpv4 • structural_calc • cure_calc • uv_sim • scene      │
  └───────────────────┬─────────────────────────────┬───────────────────┘
                      │ #include "core/avx_math.hpp"│
          ┌───────────▼───────────┐     ┌───────────▼──────────────┐
          │   Desktop Linux x64   │     │   Android ARM64-v8a      │
          │ Intel i5-2520M (AVX1) │     │ Dimensity 7360-Turbo     │
          ├───────────────────────┤     ├──────────────────────────┤
          │ core/avx_math.cpp     │     │ core/avx_math.hpp (shim) │
          │ (256-bit __m256 AVX1) │     │   └─► core/neon_math.cpp │
          │                       │     │       (128-bit NEON+FMA) │
          ├───────────────────────┤     ├──────────────────────────┤
          │ Desktop OpenGL 3.3    │     │ OpenGL ES 3.2 (Mali)     │
          │ + Qt6 Widgets GUI     │     │ + JNI + Kotlin Native UI │
          └───────────────────────┘     └──────────────────────────┘
```

### 1.2 Android NDK `CMakeLists.txt` & Android 15 16 KB ELF Page Alignment

Open `sandyr6-android/app/src/main/cpp/CMakeLists.txt` (lines 1–93). When Android Studio / Gradle builds the APK, it runs **cross-compilation**: your x86_64 Linux PC runs Clang from the **Android NDK** to emit **ARM64 machine code** packaged inside a dynamic shared library named `libsandyr6_android.so`.

Let's examine every critical flag in `CMakeLists.txt`:

#### ARMv8.2-A CPU Architecture Flags (Lines 15–22)
```cmake
if(ANDROID AND CMAKE_ANDROID_ARCH_ABI STREQUAL "arm64-v8a")
    list(APPEND SANDYR6_ARM_FLAGS
        -march=armv8.2-a+fp16+dotprod+crc
        -mtune=cortex-a78
        -fno-math-errno
    )
endif()
```
- `-march=armv8.2-a+fp16+dotprod+crc`: Unlocks ARMv8.2-A instructions present on Cortex-A78/A55: 128-bit NEON with hardware FMA, half-precision FP16, dot-product, and hardware IEEE 802.3 CRC-32 (`__crc32d`/`__crc32b`).
- `-mtune=cortex-a78`: Schedules instructions for Cortex-A78's dual 128-bit NEON FMA pipelines.
- `-fno-math-errno`: Allows `std::sqrt` to inline straight to ARM64's `fsqrt` instruction without checking C's global `errno`.

#### Why `-static-openmp` Is Essential on Android (Lines 63–69)
```cmake
if(OpenMP_CXX_FOUND)
    target_link_libraries(sandyr6_android_core PUBLIC OpenMP::OpenMP_CXX)
    target_compile_definitions(sandyr6_android_core PUBLIC SANDYR6_HAS_OPENMP=1)
    if(ANDROID)
        target_link_options(sandyr6_android_core INTERFACE -static-openmp)
    endif()
endif()
```
On desktop Linux, `/usr/lib/libgomp.so` is already installed on the OS. On Android, devices do **not** ship `libomp.so` in `/system/lib64/`! Linking OpenMP dynamically causes `UnsatisfiedLinkError: dlopen failed: library "libomp.so" not found` at launch unless you bundle it separately. Passing `-static-openmp` statically links the OpenMP thread-pool runtime straight into `libsandyr6_android.so` so `#pragma omp parallel for` works out of the box on every ARM64 phone.

#### Android 15 (API 35) **16 KB ELF Page Alignment** (`-Wl,-z,max-page-size=16384`, Line 85)
```cmake
# Android 15 (API 35) 16 KB ELF page alignment requirement
target_link_options(sandyr6_android PRIVATE -Wl,-z,max-page-size=16384)
```
What is an **ELF page size** in C/OS terms?
- When Linux or Android loads a compiled `.so` shared library into memory (`dlopen` → `mmap`), the OS kernel maps the file in fixed-size chunks called **virtual memory pages** (historically **4 KB = 4,096 bytes**).
- Inside an ELF `.so` file, code (`PT_LOAD` executable segment) and writable global variables (`PT_LOAD` read-write segment) must live on separate memory pages so the CPU's MMU can mark code `R-X` (read/execute, non-writable) and data `RW-` (read/write, non-executable).
- Starting with **Android 15 (API 35)** and modern ARM64 hardware, phones can run the Linux kernel with **16 KB (16,384-byte) pages** to reduce TLB (Translation Lookaside Buffer) misses and boost memory throughput.
- If your `.so` was linked with 4 KB segment alignment (`Align = 0x1000`), a 16 KB Android kernel **cannot map the read-only code and read-write data onto separate 16 KB pages** — so `System.loadLibrary("sandyr6_android")` immediately crashes with `dlopen failed`!
- Passing `-Wl,-z,max-page-size=16384` tells the linker (`lld`) to pad every ELF `PT_LOAD` segment boundary to a multiple of **16,384 bytes (`0x4000`)**. It works seamlessly on **both** 4 KB and 16 KB Android devices (since 16,384 is an exact multiple of 4,096)!

#### Shared Library & System Libraries (Lines 71–86)
- `add_library(sandyr6_android SHARED ...)` compiles `gles3_viewport.cpp` + `jni/native_bridge.cpp` and links against `sandyr6_android_core` plus four Android NDK libraries:
  - `GLESv3` (OpenGL ES 3.x GPU commands)
  - `EGL` (window-surface/context management)
  - `android` (native Android framework APIs)
  - `log` (`__android_log_print` for `adb logcat` diagnostics)
- Lines 88–93 (`SANDYR6_ANDROID_HOST_TESTS`) let you compile and run `sandyr6_android_core` unit tests right on your Linux PC without even needing an Android phone!

---

## 2. The Zero-Qt Forwarding Header & ARMv8.2-A NEON Engine (`avx_math.hpp` → `neon_math.{hpp,cpp}`)

### 2.1 How the Zero-Qt Forwarding Header Works (`core/avx_math.hpp`)

All 14 shared geometry and engineering files (`mesh.cpp`, `csg.cpp`, `supports.cpp`, `slicer_cxdlpv4.cpp`, `structural_calc.cpp`, `cure_calc.cpp`, `uv_sim.cpp`, etc.) were originally written on Linux desktop calling functions named `avx_transform_points()`, `avx_compute_aabb()`, `avx_raycast_mesh()`, `avx_eval_jacobs_exposure_curve()`, etc.

If you naively `#ifdef __aarch64__` every single call site across 14 files, the codebase turns into an unreadable maze of preprocessor branches. Instead, SandyR6 Android uses a clean **109-line header-only forwarding shim** at `sandyr6-android/app/src/main/cpp/core/avx_math.hpp`:

```cpp
#pragma once
#include "core/neon_math.hpp"

namespace sandyr6 {

inline void avx_transform_points(float* x, float* y, float* z, std::size_t count, const Mat4& mat) {
    neon_transform_points(x, y, z, count, mat);
}
// ... (all 12 avx_* entry points forwarded to neon_*!)
}
```
And in `core/neon_math.hpp` (line 182):
```cpp
using AvxMeshMetrics = SimdMeshMetrics; // Source-level compatibility with reused core modules
```
Because every wrapper is marked `inline` inside the header, the C++ compiler replaces every call to `avx_transform_points(...)` directly with a direct call to `neon_transform_points(...)` at compile time — **zero extra function-call instructions, zero runtime overhead, and 100% shared business logic between Intel Sandy Bridge and MediaTek Dimensity!**

### 2.2 Intel Sandy Bridge AVX 1.0 vs. ARMv8.2-A NEON (For C Programmers)

**SIMD** stands for **Single Instruction, Multiple Data**: instead of adding 1 `float` per CPU instruction (`c = a + b`), the CPU packs multiple 32-bit `float`s side-by-side into one wide vector register and adds all of them in **one single clock cycle**.

| Hardware Feature | Desktop: Intel Core i5-2520M (Sandy Bridge AVX 1.0) | Android: MediaTek Dimensity 7360-Turbo (ARMv8.2-A NEON) |
|---|---|---|
| **Vector Register Width** | 256-bit (`__m256` = **8 floats**) | 128-bit (`float32x4_t` = **4 floats**) |
| **Number of Vector Registers** | 16 (`ymm0`–`ymm15`) | **32** (`v0`–`v31`) — twice as many, great for 2× unrolling! |
| **Hardware FMA (`a + b*c`)** | **NO** (2 separate ops: `vmulps` + `vaddps`, 2 roundings) | **YES** (`vfmaq_f32` / `vfmsq_f32`, 1 cycle, single rounding!) |
| **Horizontal Vector Reduction** | Manual shuffle + add cascade | **Single instruction!** (`vaddvq_f32`, `vminvq_f32`, `vmaxvq_f32`) |
| **L1/L2 Cache Line Size** | 64 bytes | 64 bytes (`AlignedAllocator<T, 64>` via `posix_memalign`) |
| **Hardware IEEE 802.3 CRC-32** | Software table (SSE4.2 is Castagnoli only) | **Hardware `__crc32d` / `__crc32b`** |

### 2.3 Cache-Line Alignment & Runtime Feature Detection (`neon_math.hpp` & `neon_math.cpp`)

1. **`AlignedAllocator<T, 64>` (`neon_math.hpp`, lines 21–60):**
   In C, `malloc()` only guarantees 8- or 16-byte alignment. `AlignedAllocator` calls POSIX `posix_memalign(&ptr, 64, bytes)` (rounding `bytes` up to a multiple of 64) so every `AlignedVector<float>` (our SoA vertex arrays `vx`, `vy`, `vz`) begins exactly on a 64-byte Cortex-A78 cache line boundary! That avoids split cache-line penalties when loading 16-byte NEON vectors (`vld1q_f32`).
2. **`detect_cpu_info()` (`neon_math.cpp`, lines 283–324):**
   Reads the Linux kernel's auxiliary hardware capability bitmask via `getauxval(AT_HWCAP)` (`HWCAP_ASIMD`, `HWCAP_FPHP`, `HWCAP_ASIMDDP`, `HWCAP_CRC32`), queries `std::thread::hardware_concurrency()` (8 logical cores on Dimensity 7360-Turbo), and parses `"Hardware : ..."` from `/proc/cpuinfo`.

### 2.4 Anatomy of SandyR6's NEON SIMD Kernels & Tail-Handling Patterns (`neon_math.cpp`)

Let's examine the five core NEON programming patterns used throughout `neon_math.cpp` so you can write your own SIMD kernels!

#### Pattern 1: 2× Unrolled 4-Wide Loop + Bitmask Tail Handling (`neon_transform_points_copy`, Lines 332–394)
Why does `neon_transform_points_copy` process **8 vertices per iteration** (`2 × float32x4_t`) even though NEON registers hold 4 floats? Because ARM Cortex-A78 has **two parallel 128-bit FMA execution pipes**! Feeding two independent chains (`vx0`/`vx1`) keeps both pipelines 100% saturated every cycle:

```cpp
// Bitmask trick to round 'count' DOWN to a multiple of 8 and a multiple of 4:
//   ~7 in binary = ...1111_1000  (clears bottom 3 bits -> largest multiple of 8 <= count)
//   ~3 in binary = ...1111_1100  (clears bottom 2 bits -> largest multiple of 4 <= count)
const std::size_t simd8_end = count & ~std::size_t(7);
const std::size_t simd4_end = count & ~std::size_t(3);

// Broadcast each matrix scalar into all 4 lanes of a NEON register:
const float32x4_t vm00 = vdupq_n_f32(m00), ...;

#pragma omp parallel for schedule(static) if(simd8_end >= 16384)
for (std::size_t i = 0; i < simd8_end; i += 8) {
    float32x4_t vx0 = vld1q_f32(sx + i),     vx1 = vld1q_f32(sx + i + 4);
    float32x4_t vy0 = vld1q_f32(sy + i),     vy1 = vld1q_f32(sy + i + 4);
    float32x4_t vz0 = vld1q_f32(sz + i),     vz1 = vld1q_f32(sz + i + 4);

    // Three chained hardware FMAs: m03 + m00*vx + m01*vy + m02*vz
    float32x4_t rx0 = vfmaq_f32(vfmaq_f32(vfmaq_f32(vm03, vm00, vx0), vm01, vy0), vm02, vz0);
    float32x4_t rx1 = vfmaq_f32(vfmaq_f32(vfmaq_f32(vm03, vm00, vx1), vm01, vy1), vm02, vz1);
    // ... same for ry0/ry1 and rz0/rz1 ...
    vst1q_f32(dx + i, rx0); vst1q_f32(dx + i + 4, rx1);
}
// Tail 1: remaining 4 vertices (if count % 8 >= 4)
for (std::size_t i = simd8_end; i < simd4_end; i += 4) { /* 4-wide NEON */ }
// Tail 2: remaining 0..3 vertices (plain scalar C loop)
for (std::size_t i = simd4_end; i < count; ++i) { /* scalar fallback */ }
```
Notice the three-tier loop structure: **8-wide unrolled NEON → 4-wide NEON cleanup → 1-wide scalar tail**. Every count from `0` to `10,000,000` is handled cleanly without ever reading past the end of the array!

#### Pattern 2: Single-Instruction Horizontal Reductions (`neon_compute_aabb`, Lines 396–432)
To find the min/max bounding box of a mesh, NEON tracks 4 running minimums in parallel (`minx = vminq_f32(minx, vx)`). At the end of the loop, ARMv8 collapses all 4 lanes of `minx` into one scalar `float` in **a single instruction**:
```cpp
box.min_pt = {vminvq_f32(minx), vminvq_f32(miny), vminvq_f32(minz)};
box.max_pt = {vmaxvq_f32(maxx), vmaxvq_f32(maxy), vmaxvq_f32(maxz)};
```

#### Pattern 3: Branchless SIMD Masking (`neon_compute_face_normals_and_metrics`, Lines 434–554)
Inside a 4-wide SIMD loop, you cannot write `if (len_sq > eps)` because lane 0 might be valid while lane 2 is a degenerate zero-area triangle! Instead, NEON uses **bitmask selection (`vbslq_f32`)**:
```cpp
// Compare all 4 lanes: valid[k] = 0xFFFFFFFF if len_sq[k] > eps_sq, else 0x00000000
uint32x4_t valid = vcgtq_f32(len_sq, eps_sq);

// Count invalid lanes without a branch: invert bits (~valid), mask to 1, horizontal sum!
uint32x4_t invalid_ones = vandq_u32(vmvnq_u32(valid), vdupq_n_u32(1u));
total_degen += static_cast<std::size_t>(vaddvq_u32(invalid_ones));

// Avoid divide-by-zero / sqrt(0): substitute 1.0f in degenerate lanes!
float32x4_t safe_len_sq = vbslq_f32(valid, len_sq, one); // Bitwise Select: valid ? len_sq : one
float32x4_t len         = vsqrtq_f32(safe_len_sq);
```

#### Pattern 4: Branchless Raycast Early-Out (`neon_raycast_mesh`, Lines 556–696)
When tapping a 100,000-triangle model on your phone screen, `neon_raycast_mesh()` tests **4 triangles simultaneously** using the Möller–Trumbore algorithm with hardware `vfmsq_f32` (fused multiply-subtract) cross products. After each stage (parallel check, `u` barycentric check, `v` check), it runs:
```cpp
if (vmaxvq_u32(mask) == 0) continue; // If ALL 4 lanes missed, skip the rest of the math!
```
On 99.9% of triangle batches, all 4 lanes miss at the very first `u` check, so `vmaxvq_u32(mask) == 0` skips the remaining cross products and divisions instantly!

#### Pattern 5: Vectorized `exp(x)` Using IEEE-754 Float Bit-Twiddling (`neon_eval_jacobs_exposure_curve`, Lines 789–844)
NEON has no hardware `vexpq_f32` instruction — calling scalar `std::exp()` breaks SIMD vectorization. Instead, SandyR6 evaluates Jacobs' Law $t = (E_c / I_{\text{UV}}) \cdot e^{C_d / D_p}$ across 4 cure depths at once using the identity:
$$e^x = 2^{x \cdot \log_2 e} = 2^{k + f} = 2^k \cdot 2^f, \quad \text{where } k = \lfloor y \rfloor \in \mathbb{Z},\; f = y - k \in [0, 1)$$
1. **`2^f` (fractional part, lines 823–828):** Evaluated to single-precision accuracy via a degree-6 Horner polynomial using 6 chained `vfmaq_f32` instructions!
2. **`2^k` (integer power of 2, lines 830–831):** In IEEE-754 32-bit `float`, bits 23..30 store the exponent biased by `127`, and bits 0..22 store the mantissa (`0` for an exact power of 2!). So constructing the float `2^k` requires **zero floating-point math** — just add `127`, shift left by 23 bits, and reinterpret the 32 bits as a `float`:
   ```cpp
   int32x4_t   ki    = vcvtq_s32_f32(kf);
   float32x4_t pow2k = vreinterpretq_f32_s32(vshlq_n_s32(vaddq_s32(ki, vbias), 23));
   ```
   The exact same technique accelerates viscosity/temperature curves in `neon_eval_support_thickness_curve` (lines 846–929), while `neon_eval_structural_load_curve` (lines 931–1057) and `neon_eval_post_cure_curve` (lines 1059–1117) compute the 8-point engineering curves in two 4-wide NEON passes!

---

## 3. JNI (Java Native Interface) From C Fundamentals (`native_bridge.cpp` & `NativeEngine.kt`)

Android's UI runs in **Kotlin** (compiled to JVM/Dalvik bytecode executed by the **ART** — Android Runtime). Our geometry engine, OpenGL ES renderer, and slicer run in **native ARM64 C++** inside `libsandyr6_android.so`. The bridge between the two worlds is **JNI (Java Native Interface)**.

### 3.1 How Kotlin `external fun` Maps to C++ `extern "C" JNIEXPORT ... JNICALL`

Look at `NativeEngine.kt` (lines 1–33):
```kotlin
package com.sandyr6.android

object NativeEngine {
    init {
        System.loadLibrary("sandyr6_android") // Calls Linux dlopen("libsandyr6_android.so")
    }

    @JvmStatic external fun nativeAddPrimitive(kind: Int, xMm: Float, yMm: Float, zMm: Float): Long
}
```
And look at the matching C++ implementation in `jni/native_bridge.cpp` (lines 68, 215–217):
```cpp
extern "C" {

JNIEXPORT jlong JNICALL Java_com_sandyr6_android_NativeEngine_nativeAddPrimitive(
    JNIEnv*, jclass, jint kind, jfloat xMm, jfloat yMm, jfloat zMm)
{ ... }

}
```
Let's dissect **every single keyword** from C fundamentals:
1. **`object NativeEngine` + `@JvmStatic`:** In Kotlin, `object` creates a singleton class. `@JvmStatic` tells the Kotlin compiler to expose each `external fun` as a true Java `static` method on `com.sandyr6.android.NativeEngine` (matching JNI's static `jclass` parameter).
2. **`extern "C"`:** C++ normally "mangles" function names in the compiled ELF symbol table to encode parameter types (e.g., `_Z18nativeAddPrimitiveifff`). Android's ART runtime uses POSIX `dlsym()` to look up a plain unmangled C symbol name. Wrapping all JNI entry points in `extern "C" { ... }` turns off C++ name mangling!
3. **`JNIEXPORT` & `JNICALL`:** Macros from `<jni.h>`. On Android Linux, `JNIEXPORT` expands to `__attribute__((visibility("default")))`, forcing the linker to export the function in the `.so`'s dynamic symbol table even if hidden visibility is enabled.
4. **The Exact Symbol Naming Formula:**
   $$\texttt{Java\_} + \underbrace{\texttt{com\_sandyr6\_android}}_{\text{package (dots} \to \text{underscores)}} + \texttt{\_} + \underbrace{\texttt{NativeEngine}}_{\text{class}} + \texttt{\_} + \underbrace{\texttt{nativeAddPrimitive}}_{\text{method name}}$$
   *(Warning: If a method name itself ever contained an underscore `_`, JNI requires escaping it as `_1` — which is why all 45+ functions in `NativeEngine.kt` use camelCase with zero underscores!)*
5. **The Two Hidden First Arguments (`JNIEnv* env, jclass clazz`):**
   - `JNIEnv* env` is a pointer to a C **vtable (struct of function pointers)** unique to the *current thread*, letting C++ allocate Java strings, read arrays, or throw Java exceptions. Never cache a `JNIEnv*` across threads!
   - `jclass` is a handle to `NativeEngine.class` (for non-static methods this would be `jobject thiz`, i.e., `this`).
6. **Primitive Type Mapping:**

| Kotlin Type | JNI C Type (`<jni.h>`) | Underlying C Size | Notes |
|---|---|---|---|
| `Boolean` | `jboolean` | `uint8_t` (1 B) | Compare with `!= JNI_FALSE` (return `JNI_TRUE` / `JNI_FALSE`) |
| `Int` | `jint` | `int32_t` (4 B) | Exact 32-bit signed int |
| `Long` | `jlong` | `int64_t` (8 B) | Used for 64-bit `SceneObject` IDs (`uint64_t`) |
| `Float` | `jfloat` | `float` (4 B) | IEEE-754 single precision |
| `String` | `jstring` | opaque pointer | Converted via `JNIEnv*` functions (see below!) |

### 3.2 Safe String Conversion (`jstring` ↔ `std::string`)

Java/Kotlin `String` objects live inside ART's garbage-collected heap as UTF-16, whereas C++ wants null-terminated UTF-8 `const char*`. Look at `jstr_to_std()` (`native_bridge.cpp`, lines 46–52):
```cpp
std::string jstr_to_std(JNIEnv* env, jstring js) {
    if (!js) return {};
    const char* p = env->GetStringUTFChars(js, nullptr); // Pins/copies UTF-8 buffer from ART
    std::string out(p ? p : "");                         // Copy into C++ std::string
    if (p) env->ReleaseStringUTFChars(js, p);            // CRITICAL: frees the JNI pin!
    return out;
}
```
If you forget `ReleaseStringUTFChars`, every call leaks native memory (and can pin ART's garbage collector!). Returning a string back to Kotlin is a single line:
```cpp
return env->NewStringUTF(ss.str().c_str()); // Allocates a fresh GC-managed Java String
```

### 3.3 Why `std::mutex mtx` Protects `EngineState` Across Three Android Threads!

Look at `EngineState` and `eng()` (`native_bridge.cpp`, lines 29–44):
```cpp
struct EngineState {
    std::mutex mtx;
    sandyr6::Scene scene;
    sandyr6::android_gfx::Gles3Viewport viewport{&scene};
    sandyr6::HalotR6SliceSettings slice_settings;
    sandyr6::SupportSettings support_settings = ...;

    EngineState() {
        scene.add_object("Starter Block", sandyr6::make_box(30.0f, 30.0f, 20.0f, 2, 2, 2), false);
    }
};

EngineState& eng() {
    static EngineState state; // C++11+ guarantees thread-safe one-time initialization!
    return state;
}
```
Why does **every single JNI function** begin with `std::lock_guard<std::mutex> lk(eng().mtx);`?

Because on Android, **three independent OS threads** call into `native_bridge.cpp` concurrently:

```text
  Thread 1: Android Main / UI Thread
    └─ Calls nativeGetStatusSummary(), nativeGetSceneObjectsJson()
       during refreshSceneUi()

  Thread 2: GLSurfaceView GLThread (owns the OpenGL ES 3.2 context!)
    └─ Calls nativeOnDrawFrame(), nativeOrbit(), nativePan(),
       nativeZoom(), nativeTapSelect(), nativeUndo(), nativeAddPrimitive()

  Thread 3: MainActivity bgExecutor (Executors.newSingleThreadExecutor)
    └─ Calls heavy jobs so UI never freezes (ANR):
       nativeImportModel(), nativeSliceHalotR6Full(), nativeCsgBoolean(),
       nativeAutoSupportsCustom(), nativeRunUvLightSimJson(), Resin Lab calculators
```

Without a mutex, `bgExecutor` could be deleting or subdividing a mesh inside `eng().scene` at the exact microsecond `GLThread` is iterating `scene_->objects()` inside `on_draw_frame()` — causing a **data race** and immediate `SIGSEGV` crash!

> **C++ RAII Note for C Programmers:** In C (`<pthread.h>`), you call `pthread_mutex_lock(&mtx)` at the top of a function and must remember to call `pthread_mutex_unlock(&mtx)` before **every single early `return`** (otherwise the app deadlocks permanently!). C++'s `std::lock_guard<std::mutex> lk(eng().mtx);` locks the mutex in its constructor and **automatically unlocks it in its destructor** the instant the function returns (even on early `return` or exceptions).

### 3.4 Why Complex Results Pass JSON Strings Across JNI

Look at `nativeGetSceneObjectsJson()` (lines 132–169) or `nativeEvaluateStructuralStrengthV2Json()` (lines 1012–1100): why does C++ build a compact JSON string via `std::ostringstream` + `json_esc()` instead of creating Kotlin data-class objects directly via JNI?

Think about what creating a 24-field Kotlin struct via raw JNI would require:
1. `FindClass("com/sandyr6/android/StructuralResult")`
2. `GetMethodID(cls, "<init>", "(Ljava/lang/String;FFFFFFF...)V")` — one typo in that signature string crashes the app!
3. Every time you add a field or enable Android R8/ProGuard code minification, those reflection signatures silently break unless you maintain fragile `-keep` rules.
4. Crossing the JNI boundary 25 times per object in a loop is slow.

By returning a single compact **JSON string** across **one** JNI call (`env->NewStringUTF(ss.str().c_str())`) and parsing it with Android's built-in `org.json.JSONObject`:
- Adding a new metric (like `"hdtC"` or `"uniformityPct"`) takes 1 line in C++ and 1 `j.optDouble("hdtC")` call in Kotlin.
- It is 100% immune to R8/ProGuard obfuscation.
- Serializing a 1 KB JSON string takes < 15 microseconds — completely invisible compared to millisecond geometry/render work!

---

## 4. OpenGL ES 3.2 Native Viewport (`gles3_viewport.{hpp,cpp}` & `ViewportGLView.kt`)

### 4.1 Desktop OpenGL 3.3 Core vs. Mobile OpenGL ES 3.2 (ARM Mali-G615 MC2)

If you read Chapter 06 (`06_scene_and_viewport.md`), you already understand how SandyR6 desktop renders 3D meshes with VAOs, VBOs, and MVP matrices. When porting to Android's **OpenGL ES 3.0 / 3.2**, four important differences apply:

| Aspect | Desktop OpenGL 3.3 Core (Qt) | Android OpenGL ES 3.2 (`gles3_viewport.cpp`) |
|---|---|---|
| **GLSL Version Header** | `#version 330 core` | `#version 300 es` + **mandatory** `precision highp float;` (lines 17–18) |
| **Wireframe Rendering** | `glPolygonMode(GL_FRONT_AND_BACK, GL_LINE)` | **Does not exist in OpenGL ES!** Grids, build volume cages, and UV lamp gizmos must be emitted explicitly as vertex pairs with `glDrawArrays(GL_LINES, ...)` (`push_line`, line 172). |
| **Context Survival** | Usually persists until window closes | Android may **destroy & recreate** the EGL context on app switch/rotation! `ViewportGLView.kt` sets `preserveEGLContextOnPause = true` (line 41), AND `on_surface_created()` (lines 200–215) clears `gpu_meshes_` and resets shader/VAO handles so stale integer IDs from a dead context are never drawn. |
| **Frame Pacing & Battery** | Redraws on Qt `update()` | `renderMode = RENDERMODE_WHEN_DIRTY` (`ViewportGLView.kt`, line 54): GPU sleeps at **0% usage** while idle and only draws frames when `requestRender()` is triggered by touch or edits! |

### 4.2 The Three Shader Programs & Lazy GPU Buffer Caching (`gles3_viewport.cpp`)

`Gles3Viewport` compiles three GLSL ES 3.00 shader programs (`setup_shaders`, lines 217–221):
1. **`mesh_prog_` (`kMeshVertES3` / `kMeshFragES3`, lines 17–85):**
   - Takes interleaved 6-float vertices `[x, y, z, nx, ny, nz]` (`location = 0` position, `location = 1` normal).
   - Computes two-light studio lighting (`keyDir` + `fillDir`) + Z-up hemisphere ambient (`0.5 + 0.5 * N.z`) + Blinn-Phong specular (`pow(dot(N, H), 36)`) + Fresnel rim glow.
   - **Backface detection:** `!gl_FrontFacing` flips the normal and blends red `(0.75, 0.22, 0.22)` so inverted triangles are immediately visible!
   - **Chitubox Red Overhang Highlight (lines 73–75):** When `uOverhangCos > -1.5`, any surface above the bed (`vWorldPos.z > 0.35`) whose downward normal satisfies `N.z < -cos(overhang_angle_deg)` is painted bright crimson `(0.96, 0.18, 0.14)`.
   - **Selection Rim Highlight (lines 80–81):** Gold rim for primary `[A]` (`uSelected > 0.75`), cyan rim for secondary `[B]` (`uSelected > 0.25`), and alpha `0.42` with `glDepthMask(GL_FALSE)` in `XRay` mode (`uMode == 2`).
2. **`line_prog_` (`kLineVertES3` / `kLineFragES3`, lines 87–106):**
   - Renders the Halot R6 build plate grid (`82.62 × 130.56 mm`), 160 mm Z-volume cage, RGB XYZ axes (`setup_grid`, lines 223–274), and the dynamic 3D UV lamp gizmo (3 orthogonal rings + beam cone + floor drop crosshair + optional 360° dashed turntable orbit in `draw_uv_light_gizmo`, lines 381–464).
3. **`uv_mesh_prog_` (`kUvHeatVertES3` / `kUvHeatFragES3`, lines 108–144):**
   - Takes 9-float interleaved vertices `[x, y, z, nx, ny, nz, r, g, b]` (`ensure_uv_heatmap_uploaded`, lines 329–379) to render per-triangle 405 nm UV irradiance heatmaps directly onto the active 3D model.

**Smart GPU Caching (`ensure_mesh_uploaded` & `prune_unused_buffers`, lines 282–327, 466–479):**
Every `SceneObject` has an incrementing `obj.mesh.revision` counter. `gpu_meshes_` maps `object_id → MeshGpuBuffer{vao, vbo, vertex_count, revision, flat_normals}`. On each frame, if `buf.revision == obj.mesh.revision && buf.flat_normals == flat`, it skips re-uploading entirely and draws straight from GPU VRAM! When objects are deleted, `prune_unused_buffers()` calls `glDeleteBuffers`/`glDeleteVertexArrays` so GPU memory never leaks.

### 4.3 Multi-Touch Gestures & Ray Picking (`ViewportGLView.kt` & `screen_to_ray`)

Look at `ViewportGLView.kt` (lines 57–107):
- **Pinch-to-Zoom:** `ScaleGestureDetector` forwards `detector.scaleFactor` to `queueEvent { NativeEngine.nativeZoom(factor) }`, dividing `distance_` and clamping to `[10, 4000] mm`.
- **Two-Finger Drag (Pan):** Tracks the midpoint `((x0+x1)/2, (y0+y1)/2)` when `ev.pointerCount >= 2` and sends `nativePan(dx, dy)`.
- **One-Finger Drag (Orbit):** Once finger travel exceeds a 12-pixel deadzone (`hypot(ev.x - downX, ev.y - downY) > 12f`), sends `nativeOrbit(dx, dy)` (`yaw -= dx * 0.35`, `pitch = clamp(pitch + dy * 0.35, -89, 89)`).
- **Single Tap (`!moved && !twoFinger`):** Dispatches according to `activeTool` (`OrbitSelect`, `MultiSelect`, `AddSupport`, `DeleteSupport`). On the C++ side, `screen_to_ray()` (`gles3_viewport.cpp`, lines 634–648) converts pixel `(x_px, y_px)` into Normalized Device Coordinates `nx ∈ [-1, 1]`, `ny ∈ [1, -1]`, constructs a world-space `Ray` through the camera's 42° FOV frustum, and fires it into `scene_->pick()` → **NEON 4-wide Möller–Trumbore raycast**!

---

## 5. Kotlin Programmatic UI Architecture (`UiKit.kt`, `CalculatorTabs.kt`, `MainActivity.kt`)

### 5.1 A 60-Second Kotlin Cheat Sheet for C Programmers

If you have never read Kotlin before, only six small idioms appear in SandyR6 Android:
- **`val x = 5`** is C `const int x = 5;` (immutable reference); **`var y = 5`** is mutable.
- **`object UiKit { ... }`** is a namespace + singleton struct whose functions are called like `UiKit.makeBtn(...)`.
- **`EditText(ctx).apply { textSize = 12.5f; isSingleLine = true }`** creates an object, runs a configuration block where `this` is the new object, and returns the object (eliminating repetitive `ed->...; ed->...;` lines!).
- **Trailing lambdas:** When the last parameter of a function is a callback `onClick: () -> Unit`, Kotlin lets you write the braces outside the parentheses:
  ```kotlin
  UiKit.makeBtn(this, "Undo", "#252E3A") { runNative { NativeEngine.nativeUndo() } }
  ```
- **Null safety (`?.` and `?:`):** `ed.text.toString().toFloatOrNull() ?: 2.0f` parses text to `Float?` (nullable float); if the user typed invalid text or left it blank, the Elvis operator `?:` cleanly falls back to `2.0f` instead of crashing!
- **`lateinit var`:** Promises the compiler that a non-null field (like `glView`) will be initialized inside `onCreate()` before first use.

### 5.2 Why 100% Programmatic UI (`UiKit.kt`) Instead of Android XML Layouts?

Android apps traditionally scatter UI across dozens of verbose XML files (`res/layout/*.xml`) plus `findViewById()` glue code. SandyR6 Android builds **100% of its UI programmatically in Kotlin** using `UiKit.kt` (245 lines):
- **`dp(ctx, v)` (line 121):** Converts density-independent pixels (`dp`) to physical screen pixels using `displayMetrics.density`, so buttons stay the exact same physical millimeter size on 1080p and 1440p phones.
- **`roundBg(ctx, fillHex, strokeHex, radiusDp)` (line 123):** Builds crisp rounded dark-theme `GradientDrawable` cards and buttons with zero bitmap assets.
- **Composable Layout Primitives:** `makeCard` (vertical card with `#9EC4F0` title), `makeBtn`, `makeNumEdit` (numeric soft keyboard via `TYPE_CLASS_NUMBER | TYPE_NUMBER_FLAG_DECIMAL`), `makeSpinner` (dark-themed dropdown), `makeCheck`, `makeRow` (equal-weight horizontal `LinearLayout` with `weight = 1f`), `makeLabeled` (tiny label stacked above input), and `makeResultBox` (monospace telemetry output box).
- **Single Source of Truth for Dropdown Indices:** `UiKit` holds all string arrays (`RESIN_NAMES`, `CREALITY_RESINS`, `VAT_FILMS`, `SHAPE_NAMES`, `CURE_STATIONS`, etc.) in the **exact 0-based enum order** expected by C++ (`native_bridge.cpp`)!

### 5.3 Collapsible Bottom Drawer, SAF File I/O & `ResinLabTabController` (`MainActivity.kt` & `CalculatorTabs.kt`)

Open `MainActivity.kt` (lines 129–277). The screen is a vertical `LinearLayout` with four clean zones:
1. **Top Quick Bar (`topWrap`, lines 138–168):** Live `statusBar` (populated by `NativeEngine.nativeGetStatusSummary()`) + 6 always-reachable buttons (`Undo`, `Redo`, `Delete`, `Frame`, `Orbit/Multi/+Pin/-Pin` touch tool cycler, `Flat/Smooth/X-Ray/Norm` shading cycler).
2. **Persistent Full-Screen OpenGL ES 3.2 Viewport (`glView`, lines 171–172):** Weight `1.15f`.
3. **Collapsible Tool Drawer (`drawerFrame`, lines 175–243):** Starts `View.GONE` (`activeTabIdx = -1`) so you get a **full-screen 3D viewport** on launch! Tapping any of the 8 bottom tabs (`Scene`, `Create`, `Transform`, `Morphs`, `Supports`, `Print Est.`, `Resin Lab`, `Slice`) expands the drawer; tapping the active tab again (or the `3D ▾` button) collapses it back to full screen (`toggleTab()`, lines 600–618).
4. **Horizontal Scrollable Bottom Tab Strip (`tabBarWrap`, lines 246–273).**

#### Modular Controllers & Cross-Tab Synchronization (`CalculatorTabs.kt`)
Rather than stuffing 2,000 lines into `MainActivity.kt`, the five engineering calculators live in clean controller classes inside `CalculatorTabs.kt`:
- **`SupportsTabController`** (lines 29–270): Builds both the `Supports` placement view AND the `Anti-Snap` v2 view (with 3-resin custom `% Blend` mixer and quick-mix preset buttons). Exposes `blendSnapshot(): ResinBlendSnapshot` (lines 183–197) so the other calculators automatically inherit your active Creality resin mix, room temperature, humidity, and FEP age!
- **`EstimateTabController`** (lines 272–457): Builds both `Print Est.` and `Exp` (Jacobs' Exposure v2). Clicking **Apply to Halot R6 Slicer** invokes the `onApplyExposureToSlicer` callback in `MainActivity.kt` (lines 194–202), immediately copying the calculated exposure, light-off, and lift settings into the `Slice` tab's input fields!
- **`StrengthTabController`** (lines 459–623): Evaluates Safe & Breaking loads (N / kg) + 8-point NEON thickness curve, and includes **"Send Rec. Wall → Hollow Shell"** which calls `nativeApplyModifier(7, 2, lastRecWallMm, 0f)` directly!
- **`CureTimeTabController`** (lines 625–789) & **`UvSimTabController`** (lines 791–936): Simulates a 3D 405 nm UV lamp with live OpenGL ES heatmap; clicking **"Sync → Post-Cure (DIY Lamp)"** pushes the measured effective mW/cm² directly into `CureTimeTabController` and switches the sub-tab automatically (`resinLabCtrl.selectSub(3)`).
- **`ResinLabTabController`** (lines 938–985): Hosts all five calculators (`Anti-Snap`, `Exp`, `Strength`, `Cure`, `UV Sim`) inside one clean sub-tabbed `FrameLayout` so the main bottom bar stays uncluttered.

#### Android Storage Access Framework (SAF) & Threading Helpers (`MainActivity.kt`)
- **Zero Storage Permissions Required (lines 73–127):** Modern Android forbids apps from directly opening `/sdcard/...` paths via C `fopen()`. Instead, `MainActivity` registers `ActivityResultContracts.OpenDocument()` and `CreateDocument(...)` launchers. On `bgExecutor`, Kotlin copies the user-selected `content://` URI into a temporary file inside the app's private `cacheDir` (where C++ `std::ifstream`/`std::ofstream` has full POSIX access!), runs `nativeImportModel` / `nativeExportStl` / `nativeSliceHalotR6Full`, and streams the output file back to the user's chosen `Uri`.
- **Two Dispatch Helpers (lines 695–714):**
  - `runNative { ... }` posts fast scene/camera mutations onto **`GLThread`** via `glView.queueEvent`, then requests a redraw and refreshes the Scene Outliner on the UI thread.
  - `runNativeMsg { ... }` runs heavy CPU operations (slicing, CSG, auto-supports, UV raycasting, calculators) on **`bgExecutor`** so the UI stays 60/120 FPS responsive, then triggers `glView.requestRender()`, `refreshSceneUi()`, and shows the returned status toast on the UI thread.

---

## 6. How to Modify or Extend This Yourself (Practical Cookbook)

### Recipe 1: Add a Brand-New JNI Function End-to-End (C++ → Kotlin)
Suppose you want to expose a new `nativeScaleUniform(factor: Float): Boolean` function:
1. **Declare in `NativeEngine.kt`** (`sandyr6-android/app/src/main/java/com/sandyr6/android/NativeEngine.kt`):
   ```kotlin
   @JvmStatic external fun nativeScaleUniform(factor: Float): Boolean
   ```
2. **Implement in `jni/native_bridge.cpp`** inside `extern "C" { ... }`:
   ```cpp
   JNIEXPORT jboolean JNICALL Java_com_sandyr6_android_NativeEngine_nativeScaleUniform(
       JNIEnv*, jclass, jfloat factor)
   {
       std::lock_guard<std::mutex> lk(eng().mtx);
       auto* o = eng().scene.selected();
       if (!o || o->locked || factor <= 0.01f) return JNI_FALSE;
       eng().scene.push_undo_state("Uniform Scale");
       o->scale *= factor;
       return JNI_TRUE;
   }
   ```
3. **Call from Kotlin UI** (e.g., inside `MainActivity.kt`):
   ```kotlin
   UiKit.makeBtn(this, "Scale 2x", "#2F5D8C") {
       runNative { NativeEngine.nativeScaleUniform(2.0f) }
   }
   ```
   *(Remember: camelCase only — no underscores in the Kotlin method name — and ALWAYS lock `eng().mtx`!)*

### Recipe 2: Add a New ARM64 NEON SIMD Kernel + Forwarding Wrapper
1. Declare `void neon_my_op(float* data, std::size_t count, float k);` in `core/neon_math.hpp`.
2. Implement it in `core/neon_math.cpp` using the 4-wide NEON + scalar tail pattern:
   ```cpp
   void neon_my_op(float* data, std::size_t count, float k) {
   #if defined(__ARM_NEON) || defined(__aarch64__)
       const std::size_t simd_end = count & ~std::size_t(3);
       const float32x4_t vk = vdupq_n_f32(k);
       for (std::size_t i = 0; i < simd_end; i += 4) {
           vst1q_f32(data + i, vmulq_f32(vld1q_f32(data + i), vk));
       }
       for (std::size_t i = simd_end; i < count; ++i) data[i] *= k;
   #else
       for (std::size_t i = 0; i < count; ++i) data[i] *= k;
   #endif
   }
   ```
3. Add the `inline` forwarding shim `avx_my_op(...)` in `core/avx_math.hpp` so any shared desktop/Android core file can call `avx_my_op` transparently!

### Recipe 3: Add a New Sub-Tab Inside `ResinLabTabController`
1. Create a new controller class in `CalculatorTabs.kt` with a `fun buildView(): View` returning a `ScrollView` built with `UiKit.makeCard`, `UiKit.makeRow`, etc.
2. Pass `myCtrl.buildView()` into `ResinLabTabController(...)` in `MainActivity.kt` (line 218).
3. In `ResinLabTabController` (`CalculatorTabs.kt`, lines 947–955), append your view to `subViews` and add a short label string to `labels`.

### Recipe 4: Add a New 3D Shading Mode in `gles3_viewport.cpp` (e.g., MatCap / Rim-Only Inspection)
1. Add the enum value to `ShadingMode` in `renderer/gles3_viewport.hpp` (line 16).
2. Update the clamp range in `nativeSetShadingMode` (`native_bridge.cpp`, line 111) and add a new `if (uMode == 4)` branch in `kMeshFragES3` (`gles3_viewport.cpp`, line 55).
3. In `MainActivity.kt` (`cycleShadingMode`, line 644), expand `% 4` to `% 5` and add the new short label to `labels`.

### Recipe 5: Verify 16 KB ELF Page Alignment & Run Host Core Tests on Linux
You can test all shared NEON-refactored core math, CSG, supports, calculators, and `.cxdlpv4` slicing directly on your Linux PC without an Android phone:
```bash
cmake -B build-android-host -S dev-branch/sandyr6-android/app/src/main/cpp \
    -DSANDYR6_ANDROID_HOST_TESTS=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build-android-host -j$(nproc)
ctest --test-dir build-android-host --output-on-failure
```
And after building the Android APK (`./gradlew assembleRelease`), you can verify Android 15 16 KB ELF alignment on the compiled `libsandyr6_android.so` with GNU `readelf`:
```bash
readelf -l app/build/intermediates/cmake/release/obj/arm64-v8a/libsandyr6_android.so | grep -A1 LOAD
```
Every `LOAD` segment should show `Align 0x4000` (`16384` bytes)!


---

## v0.7 Android Port Updates (Scene Grouping, Reordering & Supports Engine v3)

All v0.7 core improvements (`scene.*`, `slicer_cxdlpv4.cpp` Non-Zero Winding solid union, and `supports.*` Supports Engine v3) are mirrored verbatim under `sandyr6-android/app/src/main/cpp/core/` and compiled with ARMv8.2-A NEON (`-march=armv8.2-a+fp16+dotprod+crc -mtune=cortex-a78`):

- **Scene Grouping & Reordering JNI (`jni/native_bridge.cpp` & `NativeEngine.kt`)**:
  - `nativeGetSceneObjectsJson()` now includes `"groupId"` per object plus a top-level `"groups": [{id, name, visible, collapsed, count}]` array.
  - Added 9 new JNI methods: `nativeGroupSelected`, `nativeUngroup`, `nativeUngroupSelected`, `nativeSelectGroup`, `nativeSetGroupVisible`, `nativeRenameGroup`, `nativeAssignObjectGroup`, `nativeMoveObjectOrder`, and `nativeMoveGroupOrder`.
  - Updated the `Scene` tab in `MainActivity.kt` with **`Group Sel`** / **`Ungroup Sel`**, indented `▣ Group (N)` header cards (tap to select all members, `↑`/`↓`, `On/Off`, `Ungrp`), long-press multi-select toggle, and per-object `↑`/`↓` reorder buttons.
- **Supports Engine v3 on Android (`native_bridge.cpp` & `CalculatorTabs.kt`)**:
  - `nativeAutoSupports(3)` triggers `SupportPreset::FineKeycap` via the new **`+Fine/Keycap`** button in the `Supports` tab.
  - `nativeAutoSupportsCustom` now supports multi-selected/grouped assemblies (passing sibling meshes as `sibling_obstacles`), lifts the whole assembly together, and returns the full v3 summary including Y-branch merges, slice-healed islands, remaining islands, and any suction-cup warning directly in the toast/status output.
- **v0.7 Release APKs**: `versionName = "0.7-android"`, `sandyr6-android` (`versionCode = 10` -> `sandyr6-v0.7-arm64-v8a.apk`) and `sandyr6-companion-android` (`versionCode = 5` -> `sandyr6-companion-v0.7-arm64-v8a.apk`).
