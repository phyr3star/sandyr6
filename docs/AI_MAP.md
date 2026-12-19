# SandyR6 Tier-1 Master Map

Load `--read docs/AI_MAP.md` (or `/add docs/AI_MAP.md` in `sandy-ai-native`) as the top-level repository index.

## Hard Invariants
- **Desktop x86_64**: Sandy Bridge i5-2520M — strict **AVX 1.0** (`-march=sandybridge -mavx -msse4.2 -mpopcnt -mno-avx2 -mno-fma`). Zero AVX2/FMA/F16C (`objdump` = `0`). <= 10 GB DDR3 (`MemoryBudget`). Qt6/Wayland + GL 3.3 Core.
- **Android arm64-v8a**: Dimensity 7360-Turbo — ARMv8.2-A NEON (`+fp16+dotprod+crc`), **16 KB ELF alignment** (`max-page-size=16384`), GLES 3.2. `src/core/` (except `avx_math.*`, `memory_budget.*`) mirrors identically to `sandyr6-android/app/src/main/cpp/core/` (no libstdc++-only float `from_chars`).
- **Printer & Formats**: Halot R6 (`1620x2560`, `82.62x130.56x160 mm`, `.cxdlpv4` 7-bit RLE + BE CRC-32, WiFi `:18188` DES-ECB + `START_FILE`/`START_DATA`/`CHECK_DATA`, LAN-only). `.sr6` = JSON + zlib scene + CRC-32.
- **Qt AUTOMOC**: Keep `Q_OBJECT` headers in `CMakeLists.txt`. Never touch `../v0.0/` or `../v0.3-r0/`.

## Tier-2 Subsystem Maps
| Subsystem | Path | Map |
|---|---|---|
| Shared C++ Core | `src/core/` + Android `core/` | `docs/maps/core.md` |
| Desktop UI & Tests | `src/ui/`, `tests/` | `docs/maps/desktop_ui_tests.md` |
| Android Modeler | `sandyr6-android/app/src/main/` | `docs/maps/android.md` |
| Desktop & Android Companion | `sandyr6-companion*` | `docs/maps/companion.md` |
| Native Agnostic AI TUI | `sandy-ai-native/` | `sandy-ai-native/README.md` |

## Build, Test & Audit (from `dev-branch/`)
- **Desktop**: `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build -j4 && ctest --test-dir build --output-on-failure`
- **Companion**: `cmake -S sandyr6-companion -B sandyr6-companion/build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build sandyr6-companion/build -j4 && ctest --test-dir sandyr6-companion/build --output-on-failure`
- **Native AI TUI**: `cmake -S sandy-ai-native -B sandy-ai-native/build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build sandy-ai-native/build -j4 && ctest --test-dir sandy-ai-native/build --output-on-failure`
- **Android Host Tests**: `cmake -S sandyr6-android/app/src/main/cpp -B sandyr6-android/build-host -G Ninja -DSANDYR6_ANDROID_HOST_TESTS=ON -DCMAKE_BUILD_TYPE=Release && cmake --build sandyr6-android/build-host -j4 && ctest --test-dir sandyr6-android/build-host --output-on-failure` (Companion: `-DHALOT_ANDROID_HOST_TESTS=ON`)
- **ISA Audit**: `objdump -d build/sandyr6 | grep -cE '\b(vfmadd|vfmsub|vfnmadd|vfnmsub|vpgather|vpermd|vpermq|vpsllvd|vpsrlvd)\b'` -> `0`
