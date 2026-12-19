# SandyR6 Android (v0.3-r0) — Native ARMv8.2-A NEON + OpenGL ES 3.2

Standalone Android NDK port of **SandyR6 v0.3-r0**, completely detached from Qt 6 and Wayland, reusing the full C++20 geometry, Blender `.obj`/`.stl`, Chitubox support, and Creality Halot R6 `.cxdlpv4` slicer core reformatted for **ARM64 NEON**.

## Target Hardware: **vivo V60 Lite 5G**
- **SoC**: MediaTek **Dimensity 7360-Turbo** (4 nm, `arm64-v8a`)
- **CPU**: Octa-core big.LITTLE — **4× ARM Cortex-A78 @ 2.5 GHz** + **4× ARM Cortex-A55 @ 2.0 GHz**
- **SIMD Flags**: `-march=armv8.2-a+fp16+dotprod+crc -mtune=cortex-a78 -O3`
  - Uses 128-bit **ARM NEON** (`float32x4_t`, 2× unrolled 8-wide hardware FMA `vfmaq_f32` / `vfmsq_f32`, single-instruction `vminvq_f32` / `vmaxvq_f32` / `vaddvq_f32`) in `app/src/main/cpp/core/neon_math.cpp`.
  - Uses **ARMv8 hardware CRC-32** (`__crc32d` / `__crc32w` / `__crc32b`) for Creality Halot R6 `.cxdlpv4` footer generation in `core/slicer_cxdlpv4.cpp`.
- **GPU**: **ARM Mali-G615 MC2** — native **OpenGL ES 3.0 / 3.2** (`GLSL #version 300 es`) renderer in `renderer/gles3_viewport.cpp` (zero Qt, zero Wayland).
- **RAM**: **8 GB / 12 GB LPDDR4X** — `core/memory_budget.cpp` dynamically caps native heap to 35% of physical RAM (2.5–4.5 GiB) with a 640 MiB Android LMKD reserve.
- **OS**: **Android 15** (API 35) with mandatory 16 KB ELF page alignment (`-Wl,-z,max-page-size=16384`).

## Build APK (Android Studio / Gradle with NDK r27+)
1. Open `sandyr6-android/` in Android Studio (or install Android SDK API 35 + NDK `27.2.12479018` + CMake `3.22.1`).
2. Build & install on your vivo V60 Lite 5G over USB debugging:
   ```bash
   ./gradlew assembleRelease
   adb install -r app/build/outputs/apk/release/app-release-unsigned.apk
   ```

## Host Verification (Linux x86_64 without Android NDK)
You can build and run the detached C++ core test suite directly on Linux:
```bash
cmake -S app/src/main/cpp -B build-host -G Ninja -DCMAKE_BUILD_TYPE=Release -DSANDYR6_ANDROID_HOST_TESTS=ON
cmake --build build-host
ctest --test-dir build-host --output-on-failure --verbose
```
