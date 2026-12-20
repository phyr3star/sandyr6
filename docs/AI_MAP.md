# SandyR6 Tier-1 Master Map

Load `--read docs/AI_MAP.md` (or `/add docs/AI_MAP.md` in `sandy-ai-native`) as the top-level repository index.

## Hard Invariants
- **Desktop x86_64 Modular ISA**: Runtime CPUID+XGETBV dispatch (`cmake/SandyR6Isa.cmake`) across **AVX2+FMA3** (`-mavx2 -mfma -mbmi2 -mf16c`), **AVX 1.0 Sandy Bridge fallback** (`-mavx -msse4.2 -mpopcnt -mno-avx2 -mno-fma`, `objdump` = `0` AVX2/FMA in `avx1_*.o` & baseline), and **Scalar fallback** (`-march=x86-64 -msse2 -mno-avx`). Override via `SANDYR6_FORCE_ISA=scalar|avx1|avx2` or `-DSANDYR6_ISA_MODE=AUTO|SANDYBRIDGE_ONLY|SCALAR_ONLY`.
- **Memory & GPU Offload**: Dynamic host RAM ceilings (`MemoryBudget`, DDR4/DDR3 auto-scaled from `/proc/meminfo`) + 64B-aligned `AlignedVector`. Optional headless **Vulkan Compute** (`dlopen("libvulkan.so.1")`) targeting discrete GPU (e.g. NVIDIA 940MX DDR3) above PCIe threshold (`16384`), auto-falling back to CPU ISA.
- **Local LLM Budget**: Keep new/edited source files `<= 2,500 est. tokens (~8,250 B)` (fits Qwen3.5 2B 8k & Qwen2.5 3B 16k). Verify via `python3 scripts/check_token_budget.py`.
- **Android arm64-v8a**: ARMv8.2-A NEON, **16 KB ELF alignment**, GLES 3.2. `src/core/` (except `avx_math.*`, `mat4_aabb.cpp`, `isa/`, `gpu/`, `memory_budget.*`) mirrors to `sandyr6-android/app/src/main/cpp/core/`.
- **Printer & Formats**: Halot R6 (`1620x2560`, `.cxdlpv4` 7-bit RLE + BE CRC-32, WiFi `:18188` DES-ECB, LAN-only). `.sr6` = JSON + zlib + CRC-32. Keep `Q_OBJECT` headers in `CMakeLists.txt`.

## Tier-2 Subsystem Maps
| Subsystem | Path | Map |
|---|---|---|
| Shared C++ Core, ISA & GPU | `src/core/` (`isa/`, `gpu/`) | `docs/maps/core.md` |
| Desktop UI & Tests | `src/ui/`, `tests/` | `docs/maps/desktop_ui_tests.md` |
| Android Modeler | `sandyr6-android/app/src/main/` | `docs/maps/android.md` |
| Desktop & Android Companion | `sandyr6-companion*` | `docs/maps/companion.md` |
| Native Agnostic AI TUI | `sandy-ai-native/` | `sandy-ai-native/README.md` |

## Build, Test & Audit (from `dev-branch/`)
- **Desktop**: `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build -j4 && ctest --test-dir build --output-on-failure`
- **Companion**: `cmake -S sandyr6-companion -B sandyr6-companion/build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build sandyr6-companion/build -j4 && ctest --test-dir sandyr6-companion/build --output-on-failure`
- **ISA Isolation Audit**: `objdump -d build/CMakeFiles/sandyr6_core.dir/src/core/isa/avx1_*.cpp.o | grep -cE '\b(vfmadd|vfmsub|vfnmadd|vfnmsub|vpgather|vpermd|vpermq|vpsllvd|vpsrlvd)\b'` -> `0`
