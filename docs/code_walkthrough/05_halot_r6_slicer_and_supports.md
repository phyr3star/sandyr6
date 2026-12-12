# SandyR6 v0.3 Code Walkthrough — Part 5: Creality Halot R6 Slicer (`.cxdlpv4`) & Resin Supports

This walkthrough covers every single line of the resin slicing engine and Chitubox-style support generator in SandyR6 v0.3:

1. [slicer_cxdlpv4.hpp](file:///home/alia/Documents/Repos/sandyr6/src/core/slicer_cxdlpv4.hpp) (lines 1–181)
2. [slicer_cxdlpv4.cpp](file:///home/alia/Documents/Repos/sandyr6/src/core/slicer_cxdlpv4.cpp) (lines 1–1117)
3. [supports.hpp](file:///home/alia/Documents/Repos/sandyr6/src/core/supports.hpp) (lines 1–92)
4. [supports.cpp](file:///home/alia/Documents/Repos/sandyr6/src/core/supports.cpp) (lines 1–645)

---

## Core C/C++ & Algorithmic Foundations Used Here

Before diving line-by-line, here are the systems-programming and geometry concepts that power these four files:

### 1. Endianness, Bit Shifting, and Strict-Aliasing-Safe Float Serialization
- **Endianness** defines the byte order of multi-byte integers in a file or memory:
  - **Little-Endian (LE)**: Least significant byte first. For `0x12345678`, bytes are `78 56 34 12`. Most of `.cxdlpv4`'s main header and layer tables are LE.
  - **Big-Endian (BE)**: Most significant byte first. For `0x12345678`, bytes are `12 34 56 78`. The `.cxdlpv4` file prefix strings, format version, and trailing CRC-32 footer are BE.
- **Bit shifting & masking**: Extracting byte `k` uses `(v >> (8 * k)) & 0xFF`. Reconstructing an integer promotes each `uint8_t` to `uint16_t`/`uint32_t` before left-shifting (`<<`) and bitwise-ORing (`|`) to avoid C++ integer promotion pitfalls.
- **Float serialization via `std::memcpy`**: Writing `*(uint32_t*)&f` violates C++ strict aliasing rules (undefined behavior). Instead, `std::memcpy(&u, &f, 4)` copies the 4 IEEE-754 bytes into a `uint32_t` legally; modern compilers optimize it into a single register move (`movd`).

### 2. CRC-32/IEEE0 Polynomial Math & Lookup Table
A Cyclic Redundancy Check treats the entire byte stream as coefficients of a giant polynomial over $\mathrm{GF}(2)$ (arithmetic modulo 2, where addition and subtraction are both XOR `^`) and computes the remainder when divided by a generator polynomial.
- Standard IEEE 802.3 CRC-32 uses polynomial `0x04C11DB7`, whose bit-reflected (LSB-first) form is `0xEDB88320`.
- Processing 1 bit at a time: if the LSB (`c & 1`) is 1, shift right by 1 and XOR with `0xEDB88320`; otherwise just shift right by 1.
- Repeating 8 times for each of the 256 possible byte values (`0..255`) precomputes a 256-entry table so runtime CRC updates process **8 bits per loop iteration**: `crc = table[(crc ^ byte) & 0xFF] ^ (crc >> 8)`.
- **Halot R6 quirk (`IEEE0`)**: Standard Ethernet/ZIP CRC-32 starts with `crc = 0xFFFFFFFF` and XORs the final result with `0xFFFFFFFF`. Creality's Halot R6 firmware uses **`init = 0x00000000` and `xorout = 0x00000000`** — verified byte-for-byte against native Halot Box `.cxdlpv4` output (`0xef9f6ab9`).

### 3. Run-Length Encoding (RLE)
A single Halot R6 LCD frame is $1620 \times 2560 = 4,147,200$ pixels (~4.15 MB uncompressed). A 2,000-layer print would take >8 GB uncompressed! Because resin slices contain huge spans of solid black (`0`) and solid white (`127`), RLE shrinks layers by 50–200×:
- **Layer 7-bit Grayscale RLE**: Bit 7 (`0x80`) of the color byte flags whether a run-length header follows. Bits `6..0` (`0x7F`) store the 7-bit pixel intensity `0..127`. When bit 7 is set, the next byte's leading 1-bits encode how many bytes make up the run length (1, 2, 3, or 4 bytes, up to `0x0FFFFFFF` = 268,435,455 pixels).
- **8-byte word-skip optimization**: Multiplying a byte `raw` by `0x0101010101010101ULL` splats that byte across all 8 lanes of a `uint64_t`, allowing `encode_cxdlp_layer_rle` to skip uniform background/interior spans 8 pixels at a time via `std::memcpy`.
- **Preview RGB565 RLE**: Each pixel is 16-bit RGB565 (`RRRRR GGGGGG BBBBB`). Creality repurposes **bit 5 (`0x0020`, the LSB of the 6-bit green channel)** as a repeat flag. If bit 5 is set and the next `uint16_t` has upper nibble `0x3` (`(cnt_raw & 0xF000) == 0x3000`), the pixel repeats `(cnt_raw & 0x0FFF) + 1` times (max 4095).

### 4. Active Edge Table (AET) Scanline Rasterization & SSAA
After intersecting a horizontal plane $z = z_{\text{sample}}$ with every triangle in a layer bucket, we obtain unordered 2D contour segments.
- **Half-open interval rule `[ymin, ymax)`**: An edge contributes an X-crossing on scanline $y_s$ if and only if $y_{\min} \le y_s < y_{\max}$. This guarantees shared polygon vertices are counted **exactly once**, preventing horizontal streak artifacts.
- **Even-Odd parity fill**: Sort all X-crossings on a scanline; fill pairs `[x[0], x[1])`, `[x[2], x[3])`, etc.
- **Active Edge Table (AET)**: Sorting all edges once by `ymin` and maintaining a compact list of currently crossing edges makes each scanline $O(\text{active edges})$ instead of $O(\text{all edges})$.
- **Supersampled Anti-Aliasing (2×2 or 4×4 SSAA)**: Evaluates `aa` sub-scanlines per pixel row and accumulates sub-pixel hits (`0..aa²`) per pixel column, mapping hit fraction to 7-bit grayscale `0..127`.

### 5. OpenMP & Thread-Local Buffers
Inside `#pragma omp parallel`, variables declared inside the parallel block exist **once per CPU thread**. Each core reuses its own `segs` vector and 4.15 MB `gray_fb` framebuffer across hundreds of layers, then immediately RLE-compresses into `out_job.layers[l].rle_data`. Peak RAM stays ~4 MB × thread count instead of 4.15 MB × layer count.

### 6. Procedural Support Geometry & 3D Ray-Segment Distance
- **Orthonormal Basis**: Given unit axis $\mathbf{w}$, pick a non-parallel reference vector (`+Z` unless $|w_z| \ge 0.9$, else `+X`), compute $\mathbf{u} = \widehat{\mathbf{ref} \times \mathbf{w}}$, then $\mathbf{v} = \widehat{\mathbf{w} \times \mathbf{u}}$ to sweep circular cross-sections around arbitrary 3D segments.
- **Ray-to-Segment Distance**: Given ray $P(s) = O + s\mathbf{u}$ ($s \ge 0$) and segment $Q(t) = A + t\mathbf{v}$ ($t \in [0, 1]$), minimizing $\|P(s) - Q(t)\|^2$ yields a $2 \times 2$ linear system with determinant $\Delta = (\mathbf{u}\cdot\mathbf{u})(\mathbf{v}\cdot\mathbf{v}) - (\mathbf{u}\cdot\mathbf{v})^2$, clamped to $t \in [0, 1]$ and $s \ge 0$.

---

## File 1: `src/core/slicer_cxdlpv4.hpp` (Lines 1–181)

### Relationships in SandyR6
- **Includes**:
  - [avx_math.hpp](file:///home/alia/Documents/Repos/sandyr6/src/core/avx_math.hpp) (`Vec3`, `Mat4`, `AABB`, `AlignedVector`, `avx_transform_points_copy`, `avx_compute_aabb`)
  - [mesh.hpp](file:///home/alia/Documents/Repos/sandyr6/src/core/mesh.hpp) (`Mesh`, `MeshMetrics`)
- **Implemented by**: [slicer_cxdlpv4.cpp](file:///home/alia/Documents/Repos/sandyr6/src/core/slicer_cxdlpv4.cpp)
- **Called / Included by**:
  - [main_window.hpp](file:///home/alia/Documents/Repos/sandyr6/src/ui/main_window.hpp) & [main_window.cpp](file:///home/alia/Documents/Repos/sandyr6/src/ui/main_window.cpp): invokes `slice_meshes_for_halot_r6` (L1396), `write_cxdlpv4_file` (L1474), `decode_cxdlp_layer_rle` (L1550 for interactive slice preview dialog), `inspect_cxdlpv4_file` (L1638), and `estimate_halot_r6_print` (L2401).
  - [test_core.cpp](file:///home/alia/Documents/Repos/sandyr6/tests/test_core.cpp): unit & integration tests verifying native reference `.cxdlpv4` checksums, RLE round-trips, dense-mesh slicing, cancellation, and print estimates (L214–475).

### Line-by-Line Walkthrough

- **Lines 1–12**: `#pragma once` include guard; includes `core/avx_math.hpp` and `core/mesh.hpp`, plus standard headers `<cstddef>`, `<cstdint>`, `<functional>` (for `std::function` progress callback), `<string>`, `<vector>`. Opens `namespace sandyr6`.
- **Lines 14–25 (`struct HalotR6Profile`)**: Compile-time hardware constants for the Creality Halot R6 monochrome MSLA printer, verified against native Halot Box `.cxdlpv4` output:
  - L16–18: Magic string `"CXSW3DV2"`, binary format version `4`, machine identifier `"HALOT-R6"`.
  - L19–20: LCD pixel resolution `1620` (X) × `2560` (Y) = 4,147,200 pixels per layer.
  - L21–24: Physical build volume `82.62 mm × 130.56 mm × 160.0 mm`, matching exact `0.051 mm` (51 µm) square pixel pitch ($1620 \times 0.051 = 82.62$, $2560 \times 0.051 = 130.56$).
- **Lines 26–46 (`struct HalotR6SliceSettings`)**: User-configurable slicing and resin parameters with sensible Halot R6 defaults:
  - L28–31: `layer_height_mm` (`0.05f`), `bottom_layer_count` (`4` burn-in layers for build-plate adhesion), `bottom_exposure_s` (`25.0f` s), `normal_exposure_s` (`1.8f` s).
  - L32–33: `bottom_light_off_s` (`0.0f`), `light_off_delay_s` (`4.0f` s resin settle delay before UV turns on).
  - L34–38: Z-axis peel/retract kinematics: bottom lift (`6.0 mm` at `60 mm/min`), normal lift (`5.0 mm` at `120 mm/min`), and retract speed (`60 mm/min`).
  - L39–41: UV LED PWM brightness (`255` = 100% for normal and bottom layers) and supersampling anti-aliasing level (`1` = off, `2` = 2×2, `4` = 4×4).
  - L42–43: Resin physics & economics: `resin_density_g_ml` (`1.10 g/mL`) and `resin_cost_per_liter` (`30.0`).
  - L44–45: Convenience auto-placement toggles: `auto_center_xy` (center combined bounding box onto plate origin) and `auto_drop_z` (drop lowest vertex to `Z = 0.0 mm`).
- **Lines 47–59 (`struct SlicedLayer`)**: Compact in-memory representation of one sliced layer:
  - L50–56: Per-layer `z_mm`, `exposure_s`, `light_off_s`, `lift_height_mm`, `lift_speed_mm_m`, `retract_speed_mm_m`, and `light_pwm`.
  - L57: `cured_pixels` — sum of full-pixel equivalents cured on this layer (used for accurate voxel-based volume calculation and trimming empty top layers).
  - L58: `rle_data` — 7-bit grayscale RLE byte stream (stored compressed in memory to keep RAM usage tiny).
- **Lines 60–78 (`struct SlicedJob`)**: Complete sliced print job ready for previewing in UI or writing to `.cxdlpv4`:
  - L62–68: Snapshot of `settings`, resolution/dimensions copied from `HalotR6Profile`, and computed `total_height_mm`.
  - L69–72: Post-slice totals: `volume_ml`, `weight_g`, `cost`, `estimated_print_time_s`.
  - L73: `layers` vector of `SlicedLayer`.
  - L75–77: Uncompressed RGB565 thumbnail pixel arrays (`300×300` large preview and `120×120` small preview) displayed on the Halot R6 LCD touchscreen.
- **Lines 79–84 (`struct SliceResult`)**: Status return object containing `ok`, human-readable `message`, and `clipped_to_build_volume` warning flag if geometry exceeded the Halot R6 envelope.
- **Lines 85–87 (`SliceProgressFn`)**: Callback alias `std::function<bool(std::size_t, std::size_t)>` receiving `(completed_layers, total_layers)`; returning `false` triggers cooperative cancellation across OpenMP threads.
- **Lines 88–99**: Primary pipeline API declarations:
  - L90–95: `slice_meshes_for_halot_r6(...)` slices a list of `const Mesh*` + parallel world `Mat4` transforms into `out_job`.
  - L98: `write_cxdlpv4_file(path, job)` serializes `job` into a compliant `.cxdlpv4` binary file on disk.
- **Lines 100–127 (`struct Cxdlpv4FileInfo`)**: Metadata and verification report returned by `inspect_cxdlpv4_file`: status (`ok`, `error`), prefix strings (`magic`, `version`, `machine_name`), geometry/exposure metadata (L108–121), preview dimensions (L122–123), and CRC verification (`checksum_valid`, `stored_crc32`, `computed_crc32`).
- **Lines 128–143**: Low-level codec and inspector declarations:
  - L130: `cxdlpv4_crc32_ieee0` — computes the Halot R6 footer checksum.
  - L133–135: `encode_cxdlp_layer_rle` / `decode_cxdlp_layer_rle` — 7-bit grayscale layer RLE codec.
  - L138–140: `encode_cxdlp_preview_rle` / `decode_cxdlp_preview_rle` — RGB565 preview thumbnail RLE codec.
  - L143: `inspect_cxdlpv4_file(path, verify_all_layers)` — parses header/CRC and optionally decodes every preview and layer to verify structural integrity.
- **Lines 144–181 (`struct PrintEstimate` & `estimate_halot_r6_print`)**: Fast analytical pre-slice estimator (runs interactively in UI without rasterizing layers):
  - L147–154: Geometry presence, build-volume fit flag, `size_mm`, `print_height_mm`, and layer counts (`total_layers`, `bottom_layers`, `normal_layers`).
  - L156–161: Time breakdown in seconds (`bottom_exposure_total_s`, `normal_exposure_total_s`, `light_off_total_s`, `z_motion_total_s`, `total_print_time_s`).
  - L163–171: Resin breakdown (`model_volume_ml`, `support_volume_ml`, `wash_loss_ml`, `total_resin_ml`, `total_weight_g`, `estimated_cost`, `bottle_percent`).
  - L173–179: `estimate_halot_r6_print(...)` taking meshes, transforms, per-mesh `is_support_flags`, settings, `wash_loss_percent` (default 5%), and `bottle_size_ml` (default 1000 mL).
  - L181: Closes `namespace sandyr6`.

---

## File 2: `src/core/slicer_cxdlpv4.cpp` (Lines 1–1117)

### Relationships in SandyR6
- **Includes**: [slicer_cxdlpv4.hpp](file:///home/alia/Documents/Repos/sandyr6/src/core/slicer_cxdlpv4.hpp), [memory_budget.hpp](file:///home/alia/Documents/Repos/sandyr6/src/core/memory_budget.hpp) (checks the 10 GB DDR3 RAM budget before allocating the serialized file buffer), and `<omp.h>` when `SANDYR6_HAS_OPENMP` is enabled.
- **Calls into**: `avx_transform_points_copy`, `avx_compute_aabb`, `Mat4::look_at`, `Mat4::ortho`, `Mat4::transform_point`, `Mat4::determinant_3x3`, `MemoryBudget::instance().can_allocate`, `MemoryBudget::format_bytes`.
- **Called by**: [main_window.cpp](file:///home/alia/Documents/Repos/sandyr6/src/ui/main_window.cpp) (Slice, Export `.cxdlpv4`, Inspect `.cxdlpv4`, Slice Preview Dialog, live Print Estimator) and [test_core.cpp](file:///home/alia/Documents/Repos/sandyr6/tests/test_core.cpp).

### Exact `.cxdlpv4` Binary Layout Reference
Every offset written by `write_cxdlpv4_file` (L744–870) and read by `inspect_cxdlpv4_file` (L903–998):

| File Offset | Size (bytes) | Endianness | Contents |
| :--- | :--- | :--- | :--- |
| `0x0000` | `4 + 9` | BE len + ASCIIZ | `magic_len = 9`, `"CXSW3DV2\0"` |
| `0x000D` | `2` | BE `u16` | `formatVersion = 4` |
| `0x000F` | `4 + 9` | BE len + ASCIIZ | `mach_len = 9`, `"HALOT-R6\0"` |
| `0x001C` | `80` | LE | **Main Header**: `resX(u16)`, `resY(u16)`, `dispW(f32)`, `dispH(f32)`, `machZ(f32)`, `totalH(f32)`, `layerH(f32)`, `bottomCnt(u32)`, `prevLargeOff(u32)` `@0x38`, `layerTableOff(u32)` `@0x3C`, `layerCount(u32)` `@0x40`, `prevSmallOff(u32)` `@0x44`, `printTimeS(u32)` `@0x48`, `projType(u32=0)` `@0x4C`, `printParamsOff(u32)` `@0x50`, `printParamsSize(u32=68)` `@0x54`, `aaLevel(u32)` `@0x58`, `lightPWM(u16)` `@0x5C`, `bottomPWM(u16)` `@0x5E`, `encKey(u32=0)` `@0x60`, `slicerCfgOff(u32)` `@0x64`, `slicerCfgSize(u32=76)` `@0x68` |
| `prevLargeOff` | `32 + N` | LE header + RLE | **Large Preview (300×300)**: `w(u32)`, `h(u32)`, `dataOff(u32)`, `dataLen(u32)`, `16×0` padding, RGB565 RLE stream |
| `prevSmallOff` | `32 + M` | LE header + RLE | **Small Preview (120×120)**: `w(u32)`, `h(u32)`, `dataOff(u32)`, `dataLen(u32)`, `16×0` padding, RGB565 RLE stream |
| `printParamsOff` | `68 + 12` | LE | **Print Params + 12-byte ext**: lift/retract speeds & heights, volume, weight, cost, light-off delays, bottom count, exposures, stage-2 zeros, `waitMode=1`, extension `(0, 53, 0)` |
| `slicerCfgOff` | `76` | LE | **Slicer Extra Config**: `14×0`, `bottomExposure(f32)` `@+56`, `normalExposure(f32)` `@+60`, `3×0` |
| `layerTableOff` | `40 × L` | LE | **Layer Definition Table**: per layer `z(f32)`, `exp(f32)`, `lightOff(f32)`, `dataOff(u32)`, `dataLen(u32 = 44+rle)`, `20×0` |
| `dataOff[i]` | `44 + rle[i]` | LE floats + RLE | **Layer Data Block**: 11 `f32` motion/PWM parameters + 7-bit grayscale RLE stream |
| `EOF - 4` | `4` | BE `u32` | **Footer**: `CRC-32/IEEE0` over bytes `[0 .. EOF-4)` |

### Line-by-Line Walkthrough

#### Includes & Binary Serialization Helpers (Lines 1–85)
- **Lines 1–18**: Includes `slicer_cxdlpv4.hpp`, `memory_budget.hpp`, standard headers (`<algorithm>`, `<array>`, `<atomic>`, `<cmath>`, `<cstring>`, `<fstream>`, `<limits>`), and conditionally `<omp.h>` if `SANDYR6_HAS_OPENMP` is defined. Opens `namespace sandyr6` and an anonymous `namespace` for internal file-scoped helpers.
- **Lines 20–40 (`put_u16_le`, `put_u16_be`, `put_u32_le`, `put_u32_be`)**: Portable endian-explicit serializers appending bytes to `std::vector<uint8_t>`:
  - `put_u16_le` (L21–24) pushes low byte `(v & 0xFF)` then high byte `((v >> 8) & 0xFF)`.
  - `put_u16_be` (L25–28) pushes high byte first, then low byte.
  - `put_u32_le` (L29–34) pushes bits `0..7`, `8..15`, `16..23`, `24..31`.
  - `put_u32_be` (L35–40) pushes bits `24..31` down to `0..7`.
- **Lines 41–45 (`put_f32_le`)**: Copies the 4 IEEE-754 bytes of `float f` into `uint32_t u` via `std::memcpy(&u, &f, 4)` (strict-aliasing safe), then calls `put_u32_le(out, u)`.
- **Lines 46–51 (`patch_u32_le`)**: Overwrites 4 little-endian bytes at an earlier offset `pos` in `out` — used for back-patching forward file pointers (preview offsets, layer table offset, per-layer data offsets) once their final positions are known.
- **Lines 53–76 (`get_u16_le`, `get_u16_be`, `get_u32_le`, `get_u32_be`, `get_f32_le`)**: Mirror deserializers reading from a raw `const uint8_t* p` without assuming host alignment or host endianness. `get_f32_le` (L71–76) reads a `uint32_t` via `get_u32_le` and copies its bits into a `float` via `std::memcpy`.
- **Lines 78–84 (`pack_rgb565`)**: Converts 8-bit `(r, g, b)` to 16-bit RGB565:
  - L79–81: Truncates `r` to 5 bits (`r >> 3`), `g` to 6 bits (`g >> 2`), `b` to 5 bits (`b >> 3`).
  - L82–83: Packs `(r5 << 11) | (g6 << 5) | b5` and masks with `& ~0x0020u` to clear bit 5 (the green LSB), because Creality's preview RLE decoder interprets bit 5 as the "repeat run follows" flag!

#### Software Isometric Preview Rasterizer (Lines 86–173)
- **Lines 86–95**: Internal POD structs:
  - `WorldTri` (L86–91): World-space triangle vertices (`v0, v1, v2`), unit `normal`, and cached `min_z`/`max_z` for fast layer bucketing.
  - `Seg2D` (L93–95): 2D slice contour segment `(x0, y0) -> (x1, y1)` in mm.
- **Lines 97–105 (`render_isometric_preview` setup)**:
  - L101–102: Fills the `w × h` RGB565 output buffer with dark slate background `(20, 26, 36)`.
  - L103: Early-outs if there are no triangles or invalid bounds.
  - L105: Allocates a `float` Z-buffer initialized to `+FLT_MAX` for per-pixel depth testing.
- **Lines 107–118 (Camera & Lighting)**:
  - L107–108: Computes bounding-box `center` and bounding sphere `radius` (minimum 1.0 mm).
  - L110–115: Positions an orthographic camera along normalized isometric vector `(0.62, -0.62, 0.48)` at distance `3 * radius`, builds `view = Mat4::look_at(eye, center, +Z)` and `proj = Mat4::ortho(-1.25r, 1.25r, -1.25r, 1.25r, 0.1, 10r)`, and multiplies `vp = proj * view`.
  - L117: Defines normalized directional `key_light` matching the OpenGL viewport's key light.
- **Lines 119–130 (Projection & Edge Function lambdas)**:
  - L119–126 (`to_screen`): Transforms world point `p` into NDC `[-1, 1]³` via `vp.transform_point(p)`, maps X to `[0, w-1]`, flips Y to top-down `[0, h-1]`, and preserves `ndc.z` for depth sorting.
  - L128–130 (`edge_fn`): Computes the 2D signed cross product $(c_x - a_x)(b_y - a_y) - (c_y - a_y)(b_x - a_x)$, which equals twice the signed area of triangle $(a, b, c)$.
- **Lines 132–172 (Per-Triangle Barycentric Rasterization)**:
  - L133–138: Projects the 3 vertices to screen space; skips degenerate/edge-on triangles with $|area| < 10^{-4}$.
  - L140–143: Computes pixel bounding box clamped to `[0, w-1] × [0, h-1]`.
  - L145–151: Two-sided Lambertian shading (`|N · L|`) mapped to `0.28..1.0`, tinted CAD sky-blue `(96, 196, 245)`, and packed into RGB565.
  - L153–170: Iterates over pixel centers `(px + 0.5, py + 0.5)` inside the triangle's bounding box. Computes normalized barycentric coordinates `w0, w1, w2 = 1 - w0 - w1`. If all three are `>= 0` (works for both CW and CCW screen winding because `inv_area` carries the sign of `area`), interpolates `z`, and updates `zbuf[idx]` and `out_rgb565[idx]` if closer than the previous fragment.

#### Active Edge Table (AET) Scanline Rasterizer with SSAA (Lines 174–314)
- **Lines 174–186 (`rasterize_layer_gray7` signature & initialization)**:
  - Zero-fills `out_gray7` (`res_x * res_y` bytes), resets `out_cured_pixels = 0`, and returns immediately if `segs` is empty.
- **Lines 188–215 (Convert mm Segments to Pixel-Space Edges)**:
  - L188–192 (`PixSeg`): Stores `ymin`, `ymax`, `x_at_ymin`, and `inv_slope` ($dx / dy$).
  - L198–204: Converts mm coordinates `[-half_w_mm, +half_w_mm]` into pixel coordinates `[0, res_x]` via `(x + half_w_mm) * inv_pitch` (and similarly for Y). Skips horizontal edges (`|dy| < 1e-6`) since horizontal segments never cross scanlines.
  - L205–209: Orients each edge bottom-to-top (`py0 <= py1`, `dy > 0`).
  - L210: Clips edges wholly above or below `[0, res_y)`.
  - L211–214: Pushes `PixSeg` and narrows the tight scanline window `[global_y_min, global_y_max]` so empty rows outside the model are never even iterated.
  - L215: Early return if no edges remain inside the build plate.
- **Lines 217–226 (Edge Table Sort & AET Buffers)**:
  - L218–220: Sorts `psegs` once by ascending `ymin`.
  - L222–226: Pre-reserves `active` edge list, `crossings` X-intercept list, and `next_edge` cursor.
- **Lines 228–248 (`advance_active_and_crossings` lambda)**:
  - L230–235: Sweeps `next_edge` forward, inserting every edge with `ymin <= ys` (skipping edges already ended with `ymax <= ys`).
  - L237–247: In a single in-place compaction pass over `active`, checks `e.ymax > ys` (enforcing the exact half-open interval `[ymin, ymax)`). Surviving edges compute their X crossing `e.x_at_ymin + (ys - e.ymin) * e.inv_slope` and are compacted into `active[write_idx++]`.
  - L247: Shrinks `active` to `write_idx`, pruning expired edges in $O(\text{active})$.
- **Lines 250–267 (Fast Path: No Anti-Aliasing, `aa_level <= 1`)**:
  - L252–256: For each scanline `y` in `[global_y_min, global_y_max]`, samples pixel center `ys = y + 0.5`, gathers crossings, skips if `< 2`, and sorts X-crossings ascending.
  - L257–265: Pairs crossings `(k, k+1)` via the even-odd rule. Pixel `x` has center `x + 0.5`, so `x + 0.5 >= x_left` means `x >= ceil(x_left - 0.5)` and `x + 0.5 < x_right` means `x < ceil(x_right - 0.5)`. Clamps to `[0, res_x]`, fills the run with `std::memset(row + x_start, 127, count)` (max 7-bit brightness), and accumulates `cured`.
  - L267: Stores `out_cured_pixels = cured`.
- **Lines 268–312 (Supersampled Anti-Aliasing Path: 2×2 or 4×4 SSAA)**:
  - L270–274: Selects `aa = 4` (16 sub-samples/pixel) or `aa = 2` (4 sub-samples/pixel), `max_hits = aa * aa`, `sub_step = 1 / aa`, and allocates per-row hit counter `row_acc(res_x)`.
  - L276–298: For each pixel row `y`, clears `row_acc` and tracks dirty span `[min_px, max_px]`. Loops over `sy = 0..aa-1` at sub-scanlines `y + (sy + 0.5) / aa`. Notice `ys` increases monotonically across both `y` and `sy`, so the single AET sweep stays exact! For each crossing pair, scales X by `aa` to compute covered sub-pixel indices `[sx0, sx1)`, maps each sub-pixel `sx` to its parent pixel `sx / aa`, and increments `row_acc[sx / aa]`.
  - L299–308: Converts non-zero pixel hit counts `h` in `[min_px, max_px]` into rounded 7-bit grayscale `(h * 127 + max_hits / 2) / max_hits` and accumulates `total_sub_hits`.
  - L310: Stores full-pixel-equivalent cured area `total_sub_hits / max_hits`.
- **Lines 314**: Closes anonymous namespace.

#### CRC-32/IEEE0 Checksum (Lines 316–336)
- **Lines 318–329**: Initializes a thread-safe C++11 function-local `static std::array<uint32_t, 256> table` via an immediately-invoked lambda. For each byte `i` (`0..255`), shifts right 8 times, XORing with reflected IEEE polynomial `0xEDB88320u` whenever the LSB is 1.
- **Lines 331–335**: Starts `crc = 0x00000000u` (not `0xFFFFFFFF`), folds every input byte with `table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8)`, and returns `crc` directly without final XOR.

#### 7-Bit Grayscale Layer RLE Codec (Lines 338–427)
- **Lines 340–383 (`encode_cxdlp_layer_rle`)**:
  - L341–344: Clears and reserves `out_rle` (4 KB initial guess) and scans `i` from `0` to `pixel_count`.
  - L345–348: Reads `raw = gray7_pixels[i]`, masks 7-bit color `c = raw & 0x7F`, initializes `run = 1`, caps `max_run` at `0x0FFFFFFF` (28-bit maximum encodable run).
  - L350–357: **Fast 64-bit word skip**: Constructs `pat64 = raw * 0x0101010101010101ULL` (8 identical bytes). While at least 8 bytes remain in `max_run`, copies 8 bytes into `uint64_t w` via `std::memcpy`; if `w == pat64`, advances `run += 8`, otherwise breaks to the scalar tail loop.
  - L358–360: Scalar tail finishes counting identical 7-bit pixels.
  - L361–363: Single pixel (`run == 1`): emits 1 byte `c` (bit 7 = `0`).
  - L364–380: Multi-pixel run (`run >= 2`): emits `c | 0x80` (bit 7 = `1`), followed by big-endian variable-length count:
    - `run <= 0x7F` (127): 1 byte `0xxxxxxx` (L365–366).
    - `run <= 0x3FFF` (16,383): 2 bytes `10xxxxxx xxxxxxxx` (L367–369).
    - `run <= 0x1FFFFF` (2,097,151): 3 bytes `110xxxxx xxxxxxxx xxxxxxxx` (L370–373).
    - `run <= 0x0FFFFFFF` (268,435,455): 4 bytes `1110xxxx xxxxxxxx xxxxxxxx xxxxxxxx` (L374–379).
  - L381: Advances `i += run`.
- **Lines 385–427 (`decode_cxdlp_layer_rle`)**:
  - L388–391: Zero-initializes `out_gray7(expected_pixels, 0)` (so runs of black `color == 0` don't even need `memset`!).
  - L392–394: Reads control byte `b`, extracts `color = b & 0x7F`, defaults `run = 1`.
  - L395–419: If bit 7 of `b` is set, bounds-checks and decodes the 1-, 2-, 3-, or 4-byte prefix length by inspecting the leading bits of `b2` (`0x80`, `0xC0`, `0xE0`, `0xF0`). Rejects invalid prefix `1111xxxx` or truncated input by returning `false`.
  - L420–424: Rejects overflow (`pos + run > expected_pixels`); if `color != 0`, fills `out_gray7 + pos` via `std::memset`; advances `pos += run`.
  - L426: Returns `true` only if the stream decoded to **exact** `expected_pixels`.

#### RGB565 Preview Thumbnail RLE Codec (Lines 429–475)
- **Lines 431–450 (`encode_cxdlp_preview_rle`)**:
  - L432–435: Clears and reserves `out_rle` (`pixel_count / 4`).
  - L436–441: Masks bit 5 off pixel `px = rgb565[i] & ~0x0020u` and counts consecutive matching pixels up to `run < 4095` (since `run - 1` fits in 12 bits: `0..4094`, matching native Halot Box).
  - L442–448: If `run == 1`, emits `px` as LE `u16`. If `run >= 2`, emits `px | 0x0020u` (setting the repeat bit) followed by `0x3000u | (run - 1u)` as LE `u16`. Advances `i += run`.
- **Lines 452–475 (`decode_cxdlp_preview_rle`)**:
  - L455–460: Reserves `expected_pixels`, reads 2-byte LE `val`.
  - L461–470: If bit 5 (`0x0020`) is set and at least 2 bytes remain, peeks `cnt_raw`. If its upper nibble is `0x3000`, consumes `cnt_raw`, computes `cnt = (cnt_raw & 0x0FFF) + 1`, bounds-checks against `expected_pixels`, and appends `cnt` copies of `val & ~0x0020u`.
  - L471–473: Otherwise appends a single pixel `val & ~0x0020u`.
  - L474: Returns `true` iff exact pixel count matches `expected_pixels`.

#### Main Halot R6 Slicer (`slice_meshes_for_halot_r6`, Lines 477–709)
- **Lines 479–499 (Input Validation & Triangle Count)**:
  - L486–488: Rejects empty mesh list or mismatched `meshes.size() != transforms.size()`.
  - L490: Clamps layer height `lh` to `[0.01, 0.25]` mm.
  - L493–499: Sums triangle counts across all meshes; rejects if `total_tris == 0`.
- **Lines 501–536 (Step 1: AVX World Transform & Triangle Assembly)**:
  - L505–513: For each mesh, allocates 32-byte aligned `AlignedVector<float>` arrays `tx, ty, tz`, transforms all vertices into world space with `avx_transform_points_copy`, computes world AABB with `avx_compute_aabb`, and expands `world_bounds`.
  - L515–531: Checks `flip = (transforms[idx].determinant_3x3() < 0.0f)` (negative-scale mirror transform flips triangle winding!). Swaps `i1`/`i2` when mirrored so face normals stay outward. Computes unnormalized cross product `n = (v1 - v0) × (v2 - v0)`, skips zero-area degenerate triangles (`length_sq < 1e-16`), and pushes `WorldTri` with normalized normal and `min_z`/`max_z`.
  - L534–536: Rejects if no valid triangles survived.
- **Lines 538–576 (Auto-Placement, Clipping Check, & Layer Count)**:
  - L539–547: Computes XY centering shift (`-center.x`, `-center.y`) if `auto_center_xy`, and Z drop shift (`-min_pt.z`) if `auto_drop_z`.
  - L549–561: If any shift component exceeds `1e-6`, translates all `WorldTri` vertices and `min_z`/`max_z` in-place and recomputes `world_bounds`.
  - L563–567: Sets `clipped = true` if the shifted bounds exceed Halot R6's `[-41.31, +41.31] × [-65.28, +65.28] × [0, 160.0]` mm envelope.
  - L569–575: Clamps `max_z` to `160.0 mm`, rejects models wholly below `Z = 0`, and computes `layer_count = max(1, ceil(max_z / lh))`.
- **Lines 577–596 (Step 2: Triangle Z-Bucketing & Job Initialization)**:
  - L578–590: Allocates `layer_buckets[layer_count]`. For each triangle `ti`, skips triangles outside `[0, max_z]`, maps `[min_z, max_z]` to layer index range `[l0, l1]`, and inserts `ti` into every layer whose mid-layer plane `z_sample = (l + 0.5) * lh` intersects `[t.min_z, t.max_z]`. This turns $O(L \times T)$ slicing into $O(\sum \text{active tris})$.
  - L592–596: Resets `out_job`, stores settings and clamped `lh`, computes `total_height_mm`, and resizes `out_job.layers` to `layer_count` so OpenMP threads can write to `out_job.layers[l]` lock-free.
- **Lines 598–600 (Step 3: Touchscreen Previews)**:
  - Renders the `300×300` large preview and `120×120` small preview via `render_isometric_preview`.
- **Lines 602–676 (Step 4: OpenMP Parallel Slicing, Rasterization, and RLE Compression)**:
  - L603–605: Precomputes `inv_pitch = 1 / 0.051f` and creates lock-free `std::atomic` counters `done_layers` and `cancelled`.
  - L607–615: Starts OpenMP parallel region. Each thread allocates its own reusable `segs` (reserved to 2048) and `gray_fb` (4.15 MB once reused across all layers on that core).
  - L616–620: `#pragma omp for schedule(dynamic, 4)` distributes 4-layer chunks dynamically so threads hitting dense layers don't starve threads on sparse layers. Immediately skips remaining iterations if `cancelled` is set.
  - L622–645 (Triangle–Plane Intersection): For each triangle `ti` in `layer_buckets[l]`, classifies its 3 vertices as `above[i] = (v[i].z >= z_sample)`. If all 3 are above or all 3 below (`n_above == 0 || 3`), skips (also safely excludes exact-coplanar top/bottom vertices via the `>=` rule!). Otherwise exactly 2 of the 3 edges cross `z_sample`; linearly interpolates intersection points `pts[0], pts[1]` and pushes a `Seg2D`.
  - L647–650: Rasterizes `segs` into thread-local `gray_fb` and counts `cured_px`.
  - L652–662: Populates `out_job.layers[l]` with bottom vs. normal exposure/lift/light-off/PWM parameters, `z_mm = (l + 1) * lh`, `cured_pixels`, and immediately compresses `gray_fb` into `sl.rle_data` via `encode_cxdlp_layer_rle`.
  - L664–669: Atomically increments `done_layers` and invokes `progress_cb(done, layer_count)`; if the user clicks Cancel (`false`), sets `cancelled = true`.
  - L673–676: After the parallel barrier, clears `out_job.layers` and returns failure if cancelled.
- **Lines 678–709 (Steps 5 & 6: Trim Empty Top Layers & Post-Slice Totals)**:
  - L679–682: Pops trailing empty layers (`cured_pixels == 0`, keeping at least 1 layer) and updates `total_height_mm`.
  - L685–692: Sums `total_cured_px` and per-layer print duration (`exposure_s + light_off_s + lift_s + retract_s`, converting mm/min to mm/s via `/ 60.0` with a 5 s fallback if speed `<= 1`).
  - L694–700: Multiplies `total_cured_px` by single-voxel volume `0.051 * 0.051 * lh` mm³, divides by `1000.0` for `volume_ml` ($1\text{ mL} = 1000\text{ mm}^3$), multiplies by `resin_density_g_ml` for `weight_g`, multiplies by `resin_cost_per_liter / 1000` for `cost`, and rounds `estimated_print_time_s`.
  - L702–708: Builds and returns `SliceResult` with `ok = true`, `clipped_to_build_volume`, and summary string.

#### Exact `.cxdlpv4` Binary Writer (`write_cxdlpv4_file`, Lines 711–883)
- **Lines 713–716**: Refuses to write if `job.layers` is empty.
- **Lines 718–731**: RLE-encodes the `300×300` and `120×120` preview thumbnails (falling back to solid background color if either preview vector wasn't populated).
- **Lines 733–742 (Memory Budget Check)**: Estimates exact serialized byte size (`1024 + previews + layers * 84 + sum(rle_data)`), verifies it against `MemoryBudget::instance().can_allocate(est_size)` (10 GB DDR3 guard), and pre-reserves `buf` so writing triggers zero reallocations.
- **Lines 744–754 (Section 1 — Big-Endian Prefix)**: Writes BE length `9` + `"CXSW3DV2\0"`, BE version `4`, BE length `9` + `"HALOT-R6\0"` (28 bytes total, ending at `0x001C`).
- **Lines 756–778 (Section 2 — 80-Byte Little-Endian Main Header at `0x001C..0x006B`)**: Writes resolution, display mm, machine Z, total height, layer height, bottom layer count, placeholder `0`s recording byte offsets `off_prev_large_hdr` (`0x38`), `off_layer_table` (`0x3C`), `off_prev_small_hdr` (`0x44`), `off_print_params` (`0x50`), `off_slicer_cfg` (`0x64`), plus layer count, estimated time, `projectionType = 0`, `printParamsSize = 68`, `anti_aliasing` (0 when off), `light_pwm`, `bottom_light_pwm`, `encryptionKey = 0`, and `slicerConfigSize = 76`.
- **Lines 780–798 (Sections 3 & 4 — Large & Small Previews)**: Records current offset, back-patches the main header pointer via `patch_u32_le`, writes 32-byte preview header (`w`, `h`, `data_pos = hdr_pos + 32`, `rle_size`, 16 zero padding bytes), and appends the RGB565 RLE stream.
- **Lines 800–823 (Section 5 — Print Parameters Block)**: Back-patches `off_print_params`, writes 68 bytes of lift/retract/volume/weight/cost/delay/exposure/waitMode fields (L803–819) plus the 12-byte extension `(0, 53, 0)` matching reference Halot R6 files (L821–823).
- **Lines 825–831 (Section 6 — Slicer Extra Config Block, 76 bytes)**: Back-patches `off_slicer_cfg`, writes 14 zero `u32`s (`+0..+55`), `bottom_exposure_s` (`+56`), `normal_exposure_s` (`+60`), and 3 trailing zero `u32`s (`+64..+75`).
- **Lines 833–846 (Section 7 — Layer Definition Table)**: Back-patches `off_layer_table`. For each layer writes 40 bytes: `z_mm`, `exposure_s`, `light_off_s`, placeholder `0` (saving its offset in `layer_off_patches[i]`), `44 + rle_data.size()`, and 20 zero bytes.
- **Lines 848–866 (Section 8 — Layer Data Blocks)**: For each layer, back-patches `layer_off_patches[i]` with `buf.size()`, writes the 44-byte (11-float) per-layer motion/light header (`lift_height`, `lift_speed`, `0`, `0`, `retract_speed`, `0`, `0`, `0`, `0`, `0`, `light_pwm`), and appends `sl.rle_data`.
- **Lines 868–870 (Section 9 — CRC-32/IEEE0 Footer)**: Computes `cxdlpv4_crc32_ieee0(buf.data(), buf.size())` over the entire payload and appends it as a 4-byte Big-Endian `u32`.
- **Lines 872–883 (Disk Write)**: Opens `path` in binary truncate mode, writes `buf` in a single `out.write(...)` call, checks `out.good()`, and returns a formatted byte-size confirmation message.

#### `.cxdlpv4` Inspector & Validator (`inspect_cxdlpv4_file`, Lines 885–1002)
- **Lines 887–901**: Opens file at EOF (`std::ios::ate`) to measure `sz`, rejects files `< 128` bytes, seeks back to `0`, and reads the entire file into `std::vector<uint8_t> data`.
- **Lines 903–906**: Reads the last 4 bytes BE as `stored_crc32`, recomputes `computed_crc32` over `[0 .. size - 4)`, and sets `checksum_valid`.
- **Lines 908–925**: Parses BE-length-prefixed `magic` (stripping trailing `\0` via `magic_len - 1`), BE `version`, and `machine_name`, with strict bounds checks to prevent buffer over-reads on corrupt files.
- **Lines 927–941**: Reads all Main Header fields at fixed offsets `+0..+52` from `pos`.
- **Lines 943–976**: Safely bounds-checks and parses large preview header, small preview header, and print parameters block (`volume_ml`, `weight_g`, `exposure_s`, `bottom_exposure_s`). When `verify_all_layers` is true, also fully decodes both RGB565 previews to confirm exact pixel counts.
- **Lines 978–998**: When `verify_all_layers` is true, verifies the 40-byte Layer Definition Table isn't truncated, then loops over every layer `0..layer_count-1`, validates `dlen >= 44` and `doff + dlen <= data.size() - 4`, and decodes `rle_data` (starting at `doff + 44`) into `fb`, ensuring every single layer decodes to `res_x * res_y` pixels.
- **Lines 1000–1001**: Marks `info.ok = true` and returns `info`.

#### Fast Pre-Slice Estimator (`estimate_halot_r6_print`, Lines 1004–1117)
- **Lines 1004–1015**: Validates non-empty, equal-length `meshes`, `transforms`, and `is_support_flags` vectors.
- **Lines 1017–1044 (Bounds & Exact World Volume)**:
  - L1026–1037: Transforms the 8 corners of each mesh's cached `local_bounds` (bit-indexing `(c & 1)`, `(c & 2)`, `(c & 4)`) into world space to build `combined` AABB in $O(1)$ per mesh instead of scanning millions of vertices!
  - L1039–1043: Scales cached `local signed_volume_mm3` by `|det(upper 3×3)|` (exact Jacobian determinant of an affine transform) and separates `support_vol_mm3` from `model_vol_mm3`.
- **Lines 1046–1064 (Print Height & Build-Envelope Fit)**:
  - L1046–1052: Computes `est.size_mm` and `print_height_mm` respecting `auto_drop_z`.
  - L1054–1064: Checks `fits_halot_r6` with a `0.05 mm` floating-point tolerance against either centered size (`auto_center_xy`) or absolute plate coordinates (`[-hx, +hx] × [-hy, +hy]`).
- **Lines 1066–1070**: Clamps `lh` and height, computes `total_layers`, `bottom_layers = min(total_layers, bottom_layer_count)`, and `normal_layers`.
- **Lines 1072–1100 (Detailed Motion & Exposure Time Model)**:
  - L1073–1078: Computes `bottom_exposure_total_s`, `normal_exposure_total_s`, and `light_off_total_s`.
  - L1080–1091: Computes single-layer bottom lift/retract and normal lift/retract durations (in seconds, converting `mm/min` to `mm/s`).
  - L1093–1100: Adds `kPerLayerOverheadS = 0.65` s/layer to model Halot R6 leadscrew acceleration/deceleration and LCD mask switching overhead, summing everything into `total_print_time_s`.
- **Lines 1102–1115 (Resin Volume, Wash Loss, Cost, & Bottle Usage)**:
  - L1103–1107: Converts $\text{mm}^3 \to \text{mL}$ (`/ 1000.0`), computes `wash_loss_ml` (clamped `0..50%` of raw resin lost during IPA washing), and `total_resin_ml`.
  - L1108–1112: Computes `total_weight_g`, `estimated_cost`, and `bottle_percent` of the configured resin bottle size.
  - L1114–1117: Returns `est` and closes `namespace sandyr6`.

---

## File 3: `src/core/supports.hpp` (Lines 1–92)

### Relationships in SandyR6
- **Includes**: [avx_math.hpp](file:///home/alia/Documents/Repos/sandyr6/src/core/avx_math.hpp) (`Vec3`, `Mat4`, `Ray`), [mesh.hpp](file:///home/alia/Documents/Repos/sandyr6/src/core/mesh.hpp) (`Mesh`).
- **Implemented by**: [supports.cpp](file:///home/alia/Documents/Repos/sandyr6/src/core/supports.cpp).
- **Included / Used by**:
  - [scene.hpp](file:///home/alia/Documents/Repos/sandyr6/src/core/scene.hpp) & [scene.cpp](file:///home/alia/Documents/Repos/sandyr6/src/core/scene.cpp): `SceneObject` stores `std::vector<SupportPin> support_pins`, and `Scene::sync_support_mesh_for` calls `build_supports_mesh` (L307).
  - [viewport.cpp](file:///home/alia/Documents/Repos/sandyr6/src/ui/viewport.cpp): calls `find_closest_support_pin` (L909, L918, L1073) for hover highlighting and click-to-delete in manual support mode.
  - [main_window.hpp](file:///home/alia/Documents/Repos/sandyr6/src/ui/main_window.hpp) & [main_window.cpp](file:///home/alia/Documents/Repos/sandyr6/src/ui/main_window.cpp): calls `generate_auto_supports` (L1755) and `build_support_pin` (L1803).
  - [test_core.cpp](file:///home/alia/Documents/Repos/sandyr6/tests/test_core.cpp): tests auto-generation, manual placement, ray-pin picking, and end-to-end slicing of supported models (L353–418).

### Line-by-Line Walkthrough

- **Lines 1–10**: `#pragma once`, includes `core/avx_math.hpp`, `core/mesh.hpp`, `<cstdint>`, `<string>`, `<vector>`. Opens `namespace sandyr6`.
- **Lines 12–16 (`enum class SupportPreset`)**: Three Chitubox-style presets: `Light` (miniatures/fine details), `Medium` (general prints), `Heavy` (large/heavy resin parts).
- **Lines 18–38 (`struct SupportSettings`)**: Full geometric & topological specification for support pillars:
  - L19–21: `z_lift_mm` (`5.0` mm lift above Z=0), `overhang_angle_deg` (`45.0°` downward threshold), `min_spacing_mm` (`3.5` mm Poisson-disc tip spacing).
  - L22–27: Pillar profile dimensions: `top_diameter_mm` (`0.50` mm tip), `top_length_mm` (`2.8` mm tapered neck), `contact_depth_mm` (`0.20` mm tip penetration into model), `mid_diameter_mm` (`1.20` mm vertical shaft), `bottom_diameter_mm` (`4.20` mm skate foot), `bottom_height_mm` (`1.00` mm beveled foot height).
  - L28–31: Routing & structural bracing: `touch_buildplate_only` (dog-leg around lower geometry to reach `Z=0` instead of anchoring on model), `cross_bracing` (X-truss struts), `brace_max_dist_mm` (`10.0` mm), `brace_diameter_mm` (`0.70` mm).
  - L32–35: Optional unified skate raft (`add_raft`, `raft_thickness_mm`, `raft_margin_mm`) and `radial_segments` (`10` cylinder facets — visually smooth at 51 µm pitch while keeping triangle counts low).
  - L37: Static factory `from_preset(SupportPreset)`.
- **Lines 40–56 (`struct SupportPin`)**: World-space data model of a single support pillar:
  - L42–47: Unique `id`, `tip_pos` (surface contact), `tip_normal` (outward unit normal), `neck_pos` (end of tapered neck), `knee_pos` (optional dog-leg bend; equals `neck_pos` on straight drops), and `base_pos` (`Z=0` on plate or lower model surface).
  - L48–49: `hits_model_base` (model-to-model anchor flag) and `is_manual` (preserved across re-runs of auto-supports).
  - L51–55: Per-pin snapshot of diameters/heights/penetration so mixed Light/Medium/Heavy manual pins coexist on the same model!
- **Lines 58–65 (`struct SupportGenResult`)**: Diagnostic return struct (`ok`, `message`, `islands_found`, `overhangs_found`, `pins_placed`, `braces_added`).
- **Lines 67–92**: Public support API:
  - L68–72: `build_support_pin` — routes a single pin from a world hit point using AVX raycasting.
  - L75–79: `generate_auto_supports` — detects unsupported resin islands + overhangs, filters via Poisson-disc spacing, and routes pins.
  - L82–84: `build_supports_mesh` — compiles all pins, X-braces, and optional beveled raft into one watertight world-space `Mesh`.
  - L88–90: `find_closest_support_pin` — returns the index of the pin closest to a viewport click ray within `max_dist_mm`, or `-1`.
  - L92: Closes `namespace sandyr6`.

---

## File 4: `src/core/supports.cpp` (Lines 1–645)

### Relationships in SandyR6
- **Includes**: [supports.hpp](file:///home/alia/Documents/Repos/sandyr6/src/core/supports.hpp), [memory_budget.hpp](file:///home/alia/Documents/Repos/sandyr6/src/core/memory_budget.hpp).
- **Calls into**: `avx_transform_points_copy`, `avx_compute_face_normals_and_metrics`, `avx_raycast_mesh`, `Mesh::add_vertex`, `Mesh::add_triangle`, `Mesh::reserve`, `Mesh::recompute_normals_and_bounds`, `MemoryBudget::instance().can_allocate`.
- **Called by**: [scene.cpp](file:///home/alia/Documents/Repos/sandyr6/src/core/scene.cpp) (`sync_support_mesh_for`), [viewport.cpp](file:///home/alia/Documents/Repos/sandyr6/src/ui/viewport.cpp) (delete-support hover & click), [main_window.cpp](file:///home/alia/Documents/Repos/sandyr6/src/ui/main_window.cpp) (Auto Supports & Manual Add Support), and [test_core.cpp](file:///home/alia/Documents/Repos/sandyr6/tests/test_core.cpp).

### Line-by-Line Walkthrough

#### Math Constants & Procedural Watertight Primitives (Lines 1–123)
- **Lines 1–15**: Includes `supports.hpp`, `memory_budget.hpp`, `<algorithm>`, `<cmath>`, `<limits>`, `<unordered_map>`. Opens `namespace sandyr6` and anonymous namespace with `kPi`, `kTwoPi`, and `kDegToRad`.
- **Lines 16–21 (`make_basis`)**: Given unit axis `w`, chooses a non-collinear reference vector (`+Z` if `|w.z| < 0.9`, else `+X`), sets `u = (ref × w).normalized()`, and `v = (w × u).normalized()`, forming a right-handed orthonormal frame `(u, v, w)`.
- **Lines 23–63 (`append_frustum`)**: Appends a closed tapered cylinder/frustum from `p0` (radius `r0`) to `p1` (radius `r1`) with `segs` radial facets:
  - L28–33: Computes axis and length, guards against zero-length/zero-radius degenerates, builds orthonormal basis `(u, v)` around `dir`.
  - L35–41: Emits two rings of `segs` vertices (`ring0` at `p0`, `ring1` at `p1`), clamping radii to `>= 0.01 mm`.
  - L43–47: Connects adjacent ring vertices into `segs` quads (2 CCW outward-facing triangles each).
  - L49–62: Optionally caps the start face (L49–55, winding `(c0, ring0[next], ring0[i])` so normal points along `-dir`) and end face (L56–62, winding `(c1, ring1[i], ring1[next])` so normal points along `+dir`), ensuring strict watertightness for resin slicing.
- **Lines 65–97 (`append_sphere`)**: Appends a watertight UV sphere (used for contact tips and smooth knee/neck joints):
  - L67–69: Adds south pole (`-radius`) and north pole (`+radius`).
  - L71–81: Generates `rings - 1` latitude rings (`phi` from $-\pi/2$ to $+\pi/2$), each with `sectors` longitude vertices (`th` from $0$ to $2\pi$).
  - L82–96: Connects south pole fan (L82–85), middle quad bands (L86–92), and north pole fan (L93–96) with consistent outward winding.
- **Lines 99–122 (`append_beveled_raft`)**: Builds a Chitubox-style rectangular skate raft at `Z = [0, thickness]`:
  - L101: Computes `bevel = min(1.0, thickness * 0.8)` so the bottom footprint is wider than the top — creating a 45° lip that makes scraping the finished print off the Halot R6 build plate easy.
  - L103–111: Adds 4 bottom vertices (`b0..b3` at `Z=0`, expanded by `bevel`) and 4 top vertices (`t0..t3` at `Z=thickness`).
  - L113–121: Adds 12 triangles (top `+Z`, bottom `-Z`, and 4 beveled side quads) forming a closed solid.

#### AVX World Raycast Helper & Single-Pin Router (Lines 124–229)
- **Lines 124–135 (`raycast_world_soa`)**: Thin wrapper invoking `avx_raycast_mesh` directly against pre-transformed Structure-of-Arrays (SoA) world vertex buffers `(wx, wy, wz)` so hundreds of pins can be routed without re-transforming the mesh per ray.
- **Lines 137–160 (`route_pin_on_world_soa` setup)**:
  - L148: Rejects points already within `0.25 mm` of the build plate (`Z=0`).
  - L150–159: Populates `out_pin` with `id`, `tip_pos`, unit `tip_normal`, `is_manual`, and diameter/depth settings snapshot.
- **Lines 161–177 (Step 1 — Tapered Neck Direction)**:
  - L161: Sets `neck_len = min(top_length_mm, max(0.4, hit_pos.z * 0.55))` so low overhangs don't punch through the build plate.
  - L164–170: Extracts horizontal component `horiz_n` of `tip_normal`. If the face is sloped (`hlen > 0.15`), tilts the neck slightly outward (`0.35 * horiz_n + (0, 0, -1)`) to avoid grazing the model wall; otherwise goes straight down `(0, 0, -1)`.
  - L171–176: Computes `neck_pt`; if it dips below `Z = 0.3 mm`, clamps it vertically at `(hit_pos.x, hit_pos.y, max(0.2, hit_pos.z * 0.5))`. Initializes `neck_pos = knee_pos = neck_pt`.
- **Lines 178–190 (Step 2 — Straight Vertical Drop Test)**:
  - L179–182: Casts a downward ray from `neck_pt - (0, 0, 0.12)` (offset by `start_eps = 0.12 mm` to avoid self-intersection) to `Z = 0`.
  - L184–189: If unobstructed (`!hit.hit`), anchors directly on the build plate at `(neck_pt.x, neck_pt.y, 0.0)` with `hits_model_base = false` and returns `true`.
- **Lines 191–228 (Step 3 — Dog-Leg Clearance Routing or Model-to-Model Anchor)**:
  - L192–220: When obstructed and `touch_buildplate_only` is enabled, tests `num_angles = 8` horizontal escape azimuths around the model (starting at `ang = 0`, aligned with outward `horiz_n`). For each angle, proposes `candidate_knee` displaced outward by `escape_dist = clamp(neck_pt.z * 0.55, 2.5, 14.0)` and slightly downward. Skips if knee is too low (`< 0.6 mm`) or segment too short (`< 0.2 mm`).
  - L209–219: Performs **two** AVX raycasts: (1) diagonal segment `neck_pt -> candidate_knee`, and (2) vertical drop `candidate_knee -> Z=0`. The first angle where both segments are completely clear becomes `out_pin.knee_pos` with `base_pos` at `Z = 0`!
  - L222: If all 8 escape directions are blocked: auto-supports reject the pin (`return false`), while manual user clicks fall through so the click never silently fails.
  - L225–228: Anchors model-to-model at `hit.point` with `hits_model_base = true`.

#### 3D Ray-to-Segment Closest Distance (Lines 231–261)
- **Lines 231–259 (`ray_to_segment_dist_3d`)**: Computes exact Euclidean distance between infinite half-ray $O + s\mathbf{u}$ ($s \ge 0$) and line segment $A + t(B - A)$ ($t \in [0, 1]$):
  - L233–241: Forms vectors $\mathbf{u}, \mathbf{v}, \mathbf{w} = O - A$, dot products $a, b, c, d, e$, and $2\times 2$ Gram determinant $\text{denom} = ac - b^2$.
  - L244–246: Parallel/degenerate case (`denom < 1e-7`): fixes $s_c = 0$ and projects $O$ onto segment $AB$ clamped to $[0, 1]$.
  - L247–255: General skew case: solves Cramer's rule for $(s_c, t_c)$, clamps $t_c \in [0, 1]$, and re-projects the clamped segment point onto the ray ($s_c = \max(0, (P_{\text{seg}} - O)\cdot \mathbf{u})$) so the result remains exact even when clamping moves the optimum onto an endpoint.
  - L256–258: Evaluates `p1`, `p2` and returns `(p1 - p2).length()`.
- **Line 261**: Closes anonymous namespace.

#### Presets & Single-Pin Public Entry Point (Lines 263–315)
- **Lines 265–300 (`SupportSettings::from_preset`)**: Configures `Light` (`0.35 mm` tip / `0.90 mm` shaft / `2.8 mm` spacing), `Medium` (`0.50` / `1.20` / `3.5`), or `Heavy` (`0.80` / `1.60` / `4.5`) presets.
- **Lines 302–315 (`build_support_pin`)**: Public entry point for manual support placement. Guards against empty mesh, transforms target vertices once via `avx_transform_points_copy`, and delegates to `route_pin_on_world_soa`.

#### Automatic Support Generator (`generate_auto_supports`, Lines 317–474)
- **Lines 317–337 (Setup & Manual Pin Preservation)**:
  - L323–327: Guards against empty mesh.
  - L330–337: If `preserve_manual_pins` is true, uses the erase-remove idiom to strip only previous auto pins (`!p.is_manual`) while keeping every user-placed manual pin intact; otherwise clears all pins.
- **Lines 339–354 (Step 1 — AVX World Transform & Face Normals)**:
  - L343–345: Transforms all `nv` vertices to world SoA buffers `(wx, wy, wz)` via AVX.
  - L347–354: Computes unit world face normals `(fnx, fny, fnz)` via `avx_compute_face_normals_and_metrics`, swapping `i1`/`i2` if `target_world.determinant_3x3() < 0` so normals remain outward on mirrored models.
- **Lines 356–385 (Step 2, Phase A — Local Z-Minima / Resin Island Detection)**:
  - L357–369: Marks every vertex as a candidate local minimum (`is_local_min = 1`). Loops over all triangle edges `(a, b)`: marks both vertices as connected (`has_neighbor = 1`), and whenever a neighbor is lower by more than `1e-4 mm`, disqualifies the higher vertex (`is_local_min = 0`).
  - L371–385: Any connected vertex still marked `is_local_min` above `kMinHeightAbovePlate = 0.35 mm` is a **resin island** (it would cure mid-air in the vat with nothing beneath it!). Adds it as a high-priority candidate with downward normal `(0, 0, -1)` and increments `res.islands_found`.
- **Lines 387–431 (Step 3, Phase B — Overhang Triangle Detection & Barycentric Grid Sampling)**:
  - L390–391: Computes `cos_thresh = -cos(clamp(overhang_angle_deg, 5, 85) * deg2rad)` (e.g. `45° -> -0.7071`; flat ceiling `fnz = -1.0 < -0.7071` always triggers). Clamps `spacing >= 0.8 mm`.
  - L393–400: Skips self-supporting faces (`fnz[t] > cos_thresh`).
  - L402–430: Measures longest triangle edge `max_edge` and picks subdivision count `subdiv = clamp(ceil(max_edge / spacing), 1, 16)`:
    - Small triangles (`subdiv == 1`, L406–416): Samples triangle centroid and all 3 vertices above `0.35 mm`.
    - Large overhang faces (`subdiv > 1`, L417–430, e.g. large flat box undersides): Sweeps a uniform barycentric grid `p = w*v0 + u*v1 + v*v2` (`i + j <= subdiv`) so wide flat undersides get evenly tiled support candidates rather than only corners.
- **Lines 433–437 (Candidate Priority Sorting)**: Sorts `candidates` with islands strictly before overhangs, and lowest-Z first within each group (bottom-up print stability).
- **Lines 439–474 (Step 4 — Spatial Poisson-Disc Filtering & Routing)**:
  - L440–442: Sets `spacing_sq` for overhangs, tighter `island_spacing_sq = min(spacing_sq, 1.5²)` so closely spaced islands are never dropped, and safety cap `kMaxAutoPins = 1500`.
  - L444–468: For each candidate, checks anisotropic distance `dx² + dy² + 0.5*dz²` against every already-placed pin (including preserved manual pins). If not too close, calls `route_pin_on_world_soa`; on success assigns `next_pin_id++`, appends pin, and increments `res.pins_placed`.
  - L470–473: Populates summary message and returns `res`.

#### Support Mesh Compiler (`build_supports_mesh`, Lines 476–623)
- **Lines 476–495 (Budgeting & Pre-Allocation)**:
  - L481–486: Clears `out_mesh`; succeeds immediately if `pins.empty()`.
  - L488–495: Clamps `radial_segments` to `[6, 24]`, estimates `est_tris = pins.size() * 160 + 256`, guards against the 10 GB DDR3 `MemoryBudget`, and pre-reserves `out_mesh`.
- **Lines 497–553 (Steps 1–4 — Per-Pin Geometry Synthesis)**:
  - L497–501: Tracks XY bounding box `[raft_min_x..raft_max_y]` of all build-plate feet for the optional raft.
  - L504–510 (Tip): Computes radii `r_top`, `r_mid`, `r_bot`. Offsets `contact_center` slightly *inward* into the model along `-tip_normal` by `min(contact_depth_mm, r_top * 0.9)` and appends a `1.15 * r_top` contact sphere for strong breakaway grip.
  - L512–514 (Neck): Appends tapered frustum `contact_center -> neck_pos` (`r_top -> r_mid`) plus a spherical joint at `neck_pos`.
  - L516–522 (Optional Dog-Leg): If `knee_pos` differs from `neck_pos` by `> 0.1 mm`, appends diagonal shaft `neck_pos -> knee_pos` and knee joint sphere, updating `col_top = knee_pos`.
  - L524–540 (Build-Plate Column & Beveled Foot): Computes clamped `foot_h`, adds vertical shaft `col_top -> foot_top` (if tall enough), adds beveled Chitubox skate foot `foot_bot -> foot_top` tapering `r_bot -> 0.72 * r_bot`, and expands raft bounds.
  - L540–552 (Model-to-Model Anchor): If `hits_model_base` is true, tapers the bottom of the column down to a small `1.1 * r_top` breakaway sphere on the lower surface (with an intermediate `lower_neck` if `col_len > 1.2 mm`).
- **Lines 555–605 (Step 5 — X-Cross-Bracing Truss)**:
  - L556–560: Runs when `cross_bracing` is enabled and `pins.size() >= 2`; defines span window `[1.6 mm, brace_max_dist_mm]`, strut radius `r_brace`, and vertical tier spacing `tier_step = 8.0 mm`.
  - L563–586: For each tall build-plate pin (`knee_pos.z >= 2.2 mm`), finds all later build-plate pins within `[min_d2, max_d2]`, sorts by XY distance, and pairs with up to its **2 closest neighbors** to form a clean, non-cluttered truss.
  - L588–604: For each pair `(i, j)`, spans from above the feet (`z_lo`) up to `min(knee_i.z, knee_j.z) - 0.3` in 8 mm vertical tiers. Each tier emits two 6-sided diagonal X-struts (`a0 -> b1` and `b0 -> a1`) and adds `2` to `res.braces_added`.
- **Lines 607–622 (Step 6 — Optional Skate Raft & Finalization)**:
  - L608–614: If `add_raft` and at least one plate foot exists, appends a beveled rectangular raft around `[raft_min_x - margin, raft_max_x + margin] × [raft_min_y - margin, raft_max_y + margin]`.
  - L616–622: Recomputes mesh normals/bounds/metrics via `out_mesh.recompute_normals_and_bounds()` (so `estimate_halot_r6_print` immediately knows the exact support resin volume!) and returns summary `res`.

#### Closest Pin Picker (`find_closest_support_pin`, Lines 625–645)
- **Lines 625–643**: Iterates over all `pins`, computes `ray_to_segment_dist_3d` against all 3 segments of each pin (`tip -> neck`, `neck -> knee`, `knee -> base`), takes `min({d1, d2, d3})`, and tracks the closest pin strictly within `max_dist_mm`. Returns its index or `-1`.
- **Line 645**: Closes `namespace sandyr6`.


---

## v0.3r1 → v0.4 Addendum — Balanced Plateau-BFS Support Engine & Live Routing

### Key Upgrades in `src/core/supports.hpp` & `src/core/supports.cpp`
1. **Density-Scaled Effective Spacing**: Added `density_percent` (`10..100%`, default `50%`) and `cantilever_reach_mm` (`1.6 mm`) to `SupportSettings`, with calibrated presets (`Light: 4.5 mm`, `Medium: 5.5 mm`, `Heavy: 7.0 mm`) and `effective_spacing_mm() = max(1.2f, min_spacing_mm * (50.0f / clamp(density_percent, 10.0f, 100.0f)))`.
2. **Spatial Vertex Welding (`0.02 mm` Grid) + Equal-Z Plateau BFS**:
   - Flat-shaded STL/OBJ/primitive meshes split vertices along sharp creases. Welding vertices by quantized world position `(llround(coord * 50.0f))` restores topological adjacency so top faces are never misidentified as floating islands.
   - Equal-Z connected components (`±0.08 mm`) are classified as true unsupported islands only if no adjacent vertex exits downward (`< seed_z - 0.08 mm`). Compact islands receive **1** high-priority anchor; large flat bottoms/rims sample at `effective_spacing_mm()` instead of `1.5 mm` spam.
3. **Cantilever Self-Support Filtering & Sparse Cross-Bracing**:
   - Skips microscopic overhang slivers (`area < 0.12 mm² && max_edge < 0.9 mm`) and overhang candidates within horizontal `cantilever_reach_mm` of a lower self-supporting wall anchor.
   - Cross-bracing sorts candidate pillar pairs by XY distance and enforces `degree <= 2` per pillar with `tier_step = 10.0 mm`, producing clean rigid trusses without spiderweb clutter.
4. **Upward-Surface Rejection & Dual-Radius Escape**:
   - `route_pin_on_world_soa()` rejects upward-facing top surfaces (`neck_dir.dot(tip_normal) < -0.10f`), checks neck clearance past `0.35 mm`, and tests two dog-leg escape radii in `touch_buildplate_only` mode.
5. **Instant Support VBO Updates (v0.4)**:
   - Because `Mesh::revision` is now globally monotonic, every `sync_support_mesh_for()` rebuild in `scene.cpp` immediately invalidates the GPU VBO and renders added/deleted/rebuilt pillars on the very next frame.


---

## v0.7 Upgrade — Non-Zero Winding Solid-Union Slicer & Supports Engine v3

In **SandyR6 v0.7**, both `src/core/slicer_cxdlpv4.cpp` and `src/core/supports.{hpp,cpp}` received a major reliability overhaul engineered specifically to cure partially printed thin-walled models (such as mechanical keyboard keycaps and miniatures).

### 1. Why Even-Odd Rasterization Carved Hollow Voids (and How Non-Zero Winding Fixes It)

Previously, `rasterize_layer_gray7()` used the classic **Even-Odd (XOR)** scanline fill rule (`for (k = 0; k + 1 < crossings.size(); k += 2)`). In C terms, even-odd flips a boolean `inside = !inside` on every edge crossing:
- `1` solid = `true` (cured resin).
- **`2` overlapping solids = `false` (BLACK uncured liquid resin hole!)**

Whenever a support tip penetrated `contact_depth_mm` (`0.20 mm`) into a model, or a joint sphere overlapped a shaft frustum, or two X-braces crossed each other, Even-Odd literally carved a black uncured gap right at the weld zone!

**How v0.7 Non-Zero Winding works (`src/core/slicer_cxdlpv4.cpp`):**
1. When slicing triangle `t` at horizontal plane `Z = z_sample`, we obtain intersection endpoints `pts[0], pts[1]`.
2. We orient segment `D = pts[1] - pts[0]` **counter-clockwise (CCW)** around the solid interior when viewed from `+Z`: its right-hand outward normal `(D.y, -D.x)` must have positive dot product with the triangle's outward normal `(N.x, N.y)`:
   ```cpp
   if (dy * t.normal.x - dx * t.normal.y < 0.0f) std::swap(pts[0], pts[1]);
   ```
3. In `rasterize_layer_gray7()`, each vertical edge carries a 1-byte signed direction `int8_t dir`:
   - `dir = +1` for a downward-going contour edge (entering solid from `-X`).
   - `dir = -1` for an upward-going contour edge (exiting solid to `+X`).
4. Walking sorted crossings left-to-right, we accumulate `int winding += crossings[k].dir;` and cure every span where **`winding != 0`**.
   - **Overlapping model + support tip**: `0 -> +1 -> +2 -> +1 -> 0` — stays solid (`!= 0`) across the entire weld!
   - **Inner hollow cavity** (e.g., hollow tube or hollowed shell): inner walls have inward-pointing normals, producing opposite contour direction (`+1 -> 0 -> +1 -> 0`) — the hollow cavity stays properly empty!
   - Adjacent touching spans clamp `x_start = std::max(prev_x_end, ...)` (and `sx0 = std::max(prev_sx1, ...)` in `2x2`/`4x4` SSAA) so pixels are never double-counted.

### 2. Supports Engine v3 (`src/core/supports.hpp` & `src/core/supports.cpp`)

- **Seamless Single-Skin Stitched Pillars (`append_continuous_tube`)**:
  Instead of stacking 7 overlapping capped primitives (contact sphere, neck frustum, neck sphere, knee sphere, shaft, foot), each pillar is swept as **one continuous parallel-transport polyline tube** with gentle miter elbow compensation (`1 / clamp(dot, 0.72, 1.0)`), hemisphere contact dome at top, and flat `Z=0` skate foot cap at bottom — zero internal overlapping caps and fewer triangles.
- **Assembly / Group-Aware `CollisionMesh`**:
  `generate_auto_supports(..., sibling_obstacles)` transforms both `target_mesh` and all sibling meshes in the active selection / `SceneGroup` into one combined AVX world-space collision mesh so multi-component OBJs (like 4-part Blender keycaps) never shoot pillars through sister parts or generate false islands along shared seams.
- **Connected Overhang-Patch Clustering**:
  Replaces the old per-triangle sliver check (`tri_area < 0.12 && max_edge < 0.9`, which dropped up to `80.7%` of fine-mesh keycap overhangs). Adjacent overhang triangles are flood-filled into connected patches and skipped **only** if the entire connected patch is microscopic (`patch_area < 0.25 mm² && patch_diam < 0.90 mm`).
- **Downward Mesh-Connected Geodesic Cantilever (Multi-Source Dijkstra)**:
  Propagates self-support distance strictly along **non-downward** welded mesh edges (`wpos[v].z >= wpos[u].z - 0.04f`) from strictly lower wall anchors, eliminating cross-air-gap and upward-Z false positives.
- **Sharp-Crease Leading-Edge Stabilizer Rails**:
  Detects overhang vertices meeting steep walls at a sharp dihedral crease (`dot(n_overhang, n_wall) < 0.50f`, `> ~60°`), placing tight stabilizer pins along rising thin edges (tilted keycap skirts) without inflating smooth spheres or tori.
- **Zero-Drop Island Guarantee + 5-Ray Shaft Clearance + Multi-Stage Routing (`route_pin_v3`)**:
  Distinct disconnected islands only check physical tip clearance (`~0.75 mm`), never wide spacing. `shaft_drop_clear()` shoots a 5-ray cylinder bundle (center + 4 perimeter rays) with slight XY nudging to keep pillars off thin walls/stems; dog-leg escape searches 12 angles × 4 steep radii; `auto_internal_fallback` anchors deeply enclosed islands with slim breakaway mini-pins rather than silently dropping them.
- **Fast 2D Slice-Verified Auto-Heal + Suction-Cup Detector (`run_coarse_slice_verification`)**:
  Rasterizes the combined mesh onto a compact `~140×140` Non-Zero Winding grid across `~80–160` layers, stamps all placed pins, detects any surviving floating 2D slice islands and snaps new guaranteed anchor pins onto their underside, and flood-fills exterior air to detect enclosed suction-cup cavities (`>= 20 mm²` across `>= 4` consecutive layers).
- **Y-Branch Tree Merging (`SupportPin::merged_into_trunk`)**:
  Merges tight neighboring build-plate pins (`0.85–3.6 mm` XY) into clean steep Y-junctions on nearby trunks (`base_pos = merge_pt`), reducing lower-cavity clutter and skate-foot overlap.
- **`SupportPreset::FineKeycap`**:
  Dedicated high-precision preset (`0.35 mm` tip, `0.95 mm` shaft, `2.6 mm` base spacing at `65%` density = `~2.0 mm` effective spacing, `0.9 mm` cantilever reach, all v3 features active).
