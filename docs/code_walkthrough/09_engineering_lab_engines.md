# 09 — The Engineering Lab Engines (AVX 1.0 Curves, Resin Mixing & Physics Solvers)

This walkthrough explains the four physics-driven **Resin & Engineering Lab** engines introduced and expanded in **SandyR6 v0.6rc**, along with their shared **Sandy Bridge AVX 1.0** SIMD curve evaluators, **Creality resin presets**, **multi-resin `%` blending laws**, and **cross-tab Qt UI synchronization**:

1. `src/core/avx_math.hpp` (lines 211–270) & `src/core/avx_math.cpp` (lines 859–1215) — Four 8-wide Sandy Bridge AVX 1.0 engineering curve kernels
2. `src/core/slicer_cxdlpv4.hpp` (lines 181–301) & `src/core/slicer_cxdlpv4.cpp` (lines 1117–1441) — **Resin Exposure Time Engine v2** (Jacobs' Working Curve, Creality presets, `%` blends, viscosity & optical aging)
3. `src/core/supports.hpp` (lines 103–209) & `src/core/supports.cpp` (lines 859–1329) — **Anti-Snap Support Thickness Engine v2** (13 physical factors, Creality presets, `%` blends, Arrhenius viscosity & Stefan peel shock)
4. `src/core/structural_calc.hpp` (lines 1–159) & `src/core/structural_calc.cpp` (lines 1–777) — **Structural Strength & Thickness Engine v2** (8 3D shapes, creep/HDT/cure derating, 36-iteration bisection inverse solver)
5. `src/core/cure_calc.hpp` (lines 1–148) & `src/core/cure_calc.cpp` (lines 1–678) — **Average Post-Cure Time Engine** (isoperimetric complexity $\Psi$, hydraulic slab thickness $2V/A$, $O_2$ inhibition, water-washable crack guard)
6. `src/ui/main_window.cpp` (lines 1118–1911, 4083–4132, 4400–4965) — Bottom dock `eng_lab_dock_`, cross-tab preset/blend synchronization, and live 3D model metric extraction

> **Who this guide is for:** We assume you only know **basic C** (`int`, `float`, `struct`, pointers, arrays, `for` loops, `if`/`switch`, functions). Every C++20 language construct, photopolymer chemistry equation, mechanical engineering formula, and x86 SIMD intrinsic is explained from first principles—**WHAT** it is, **WHY** it is written that way, and **HOW** it works step-by-step—so you can read, verify, and modify the software yourself.

---

## 0. Big Picture & C-to-C++20 Survival Guide

### How All Four Engineering Engines Fit Together

In **SandyR6 v0.6rc**, the bottom **Resin & Engineering Lab** dock (`eng_lab_dock_`) hosts five tabs. The first four tabs share a unified resin chemistry & physics architecture (Tab 5, the 3D UV Light Source Simulator, is covered in Chapter 10):

```text
  ┌───────────────────────────────────────────────────────────────────────────┐
  │                 MainWindow::eng_lab_dock_ (QDockWidget)                   │
  │                                                                           │
  │   Tab 1: Anti-Snap   │  Tab 2: Exposure  │  Tab 3: Strength │ Tab 4: Cure │
  │   (supports.cpp)     │ (slicer_cxdlpv4)  │ (structural_calc)│ (cure_calc) │
  └──────────┬───────────┴─────────┬─────────┴─────────┬────────┴──────┬──────┘
             │                     │                   │               │
             └──────────┬──────────┴─────────┬─────────┘               │
                        ▼                    ▼                         ▼
             ┌───────────────────────────────────────────────────────────────┐
             │  Shared Material Resolution (12 Creality Presets + % Blends)  │
             │   Priority: resin_blend > creality_preset > generic ResinType │
             │   Mixing laws: Grunberg-Nissan log(η), Beer-Lambert 1/Dp,     │
             │                Halpin-Tsai (Voigt+Reuss), H2O crack check     │
             └──────────────────────────────┬────────────────────────────────┘
                                            │  Packs 8 or 16 floats into
                                            │  alignas(32) stack arrays
                                            ▼
             ┌───────────────────────────────────────────────────────────────┐
             │      Sandy Bridge AVX 1.0 8-Wide Curve Kernels (avx_math)     │
             │   • avx_eval_jacobs_exposure_curve    (exp via SSE2 bitshift) │
             │   • avx_eval_support_thickness_curve  (Arrhenius exp + sqrt)  │
             │   • avx_eval_structural_load_curve    (5 shape families)      │
             │   • avx_eval_post_cure_curve          (sqrt + saturation)     │
             └───────────────────────────────────────────────────────────────┘
```

### C++20 Constructs You Will See (Translated to Basic C)

Before diving into the physics and SIMD code, here is a quick dictionary mapping every modern C++ feature used in these files back to plain C:

| C++20 Feature | Plain-C Mental Model | Why SandyR6 Uses It |
|---|---|---|
| `enum class ResinType : int { Standard = 0, ... };` | Like a C `enum`, except its values live inside a scope (`ResinType::Standard`) and will **not** silently convert to `int` unless you explicitly write `static_cast<int>(x)`. | Prevents accidental bugs like passing a `ResinPigment` where a `VatFilmType` was expected, and avoids name collisions across headers. |
| `std::array<float, 8>` | Literally a `struct { float data[8]; };` on the stack (zero heap allocation!). | Unlike raw C arrays, it knows its own `.size()`, does not decay unexpectedly into a bare pointer, and can be copied with `=`. You get the raw `float*` for C/AVX functions via `.data()`. |
| `std::vector<T>` | A C struct `{ T* ptr; size_t len; size_t cap; }` backed by `malloc`/`realloc` that automatically calls `free()` when it leaves scope. | Holds variable-length lists like `std::vector<ResinBlendComponent>` without manual `malloc`/`free` leaks. |
| `std::clamp(x, lo, hi)` | `if (x < lo) return lo; if (x > hi) return hi; return x;` | Keeps user inputs and physical multipliers inside safe ranges so formulas never divide by zero or overflow `exp()`. |
| `constexpr` / `static constexpr` | Like a C `#define` constant, except it has a real C type (`float`, `int`) and is checked by the compiler. | `static constexpr float kGravityMs2 = 9.80665f;` puts the constant neatly inside `StructuralCalcResult` with zero runtime memory overhead. |
| `alignas(32) float buf[16]` | Tells the compiler: "Place this stack array at a memory address divisible by 32 bytes." | 256-bit AVX registers are 32 bytes wide (`8 × 4 bytes`). 32-byte alignment ensures loads never cross a CPU cache-line boundary. |
| `for (const auto& c : vec)` | Identical to `for (size_t i = 0; i < vec.size(); ++i) { const T& c = vec[i]; ... }` | Cleaner, impossible to get an off-by-one index bug, and `const &` avoids copying each struct. |
| Lambda `[&](float v) { return ...; }` | A small anonymous helper function written right inside another function. `[&]` means "let this mini-function read local variables by reference"; `[]` means "capture nothing." | Used for tiny one-off rounding helpers like `auto round_01 = [](float v) { return std::round(v * 10.0f) / 10.0f; };` without cluttering the whole file. |
| `std::ostringstream ss;` | A dynamically growing text buffer you write into with `<<` (instead of C `snprintf(buf, sizeof(buf), ...)`). Call `ss.str()` to extract the final `std::string`. | Eliminates fixed-size char buffer overflow bugs when building multi-sentence engineering advice strings. |

---

## 1. The Four Sandy Bridge AVX 1.0 Engineering Kernels

**Files:** `src/core/avx_math.hpp` (lines 211–270) and `src/core/avx_math.cpp` (lines 859–1215)

### Why Strict "Sandy Bridge AVX 1.0" Matters

SandyR6 is explicitly engineered to run blazingly fast on **2nd-generation Intel Core ("Sandy Bridge", 2011)** CPUs and newer x86-64 machines (with a clean scalar/NEON fallback on other architectures).

What does **AVX 1.0** give us, and what does it **lack**?
- **What it HAS:** 16 huge 256-bit floating-point registers (`YMM0`..`YMM15`, represented in C/C++ by the type `__m256`). One `__m256` register holds **8 standard 32-bit `float`s** side-by-side! A single instruction like `_mm256_mul_ps(a, b)` multiplies 8 pairs of floats in 1 clock cycle.
- **What it DOES NOT HAVE:**
  1. **No AVX2** (introduced in Haswell, 2013): Sandy Bridge **cannot** do 256-bit integer arithmetic like 8-wide integer addition (`vpaddd`) or 8-wide bit-shifting (`vpslld`).
  2. **No FMA** (Fused Multiply-Add, also Haswell 2013): You must use separate `_mm256_mul_ps` and `_mm256_add_ps` calls.
  3. **No hardware `exp()` instruction:** Neither SSE2 nor AVX 1.0 has a CPU instruction to compute $e^x$ on 8 floats at once!

If the compiler ever emits an AVX2 or FMA instruction on a Sandy Bridge CPU, the OS immediately kills the program with **`SIGILL` (Illegal Instruction)**. That is why every single kernel in `avx_math.cpp` lines 859–1215 carefully sticks to **pure AVX 1.0 + SSE2**!

---

### 1.1 Kernel 1: `avx_eval_jacobs_exposure_curve` (`avx_math.cpp`, lines 859–924)

#### The Physics: Jacobs' Working Curve

In 405 nm UV resin 3D printing (MSLA/SLA), Paul Jacobs' foundational **Working Curve** equation describes how deep a UV flash cures liquid photopolymer resin:

$$C_d = D_p \cdot \ln\!\left(\frac{E}{E_c}\right)$$

Where:
- $C_d$ (**Cure Depth**, mm): How deep the resin solidifies. To bond firmly onto the previous layer without delaminating, we want $C_d$ to be thicker than the layer height (typically $1.45\times$ to $1.55\times$ `layer_height_mm`).
- $E_c$ (**Critical Exposure**, $\text{mJ/cm}^2$): The minimum UV energy needed just to start turning liquid resin into a gel (the gel point). Below $E_c$, oxygen and chemical inhibitors swallow all the free radicals and nothing cures.
- $D_p$ (**Penetration Depth**, mm): How far 405 nm light travels into the resin before its intensity drops by a factor of $1/e$ (to about 36.8%). Clear resins have a large $D_p$ (~0.17 mm); dark black or ceramic resins have a small $D_p$ (~0.095–0.118 mm).
- $E$ (**Delivered Energy Dose**, $\text{mJ/cm}^2$): Equal to UV intensity $I_{UV}$ ($\text{mW/cm}^2$) multiplied by exposure time $t$ (seconds): $E = I_{UV} \cdot t$.

Solving Jacobs' equation for the required **exposure time $t$** gives the exponential curve evaluated by this kernel:

$$t(C_d) = \frac{E_c}{I_{UV}} \cdot \exp\!\left(\frac{C_d}{D_p}\right)$$

#### Step-by-Step Walkthrough of Lines 859–924

1. **Input Sanitization & Precomputed Constants (lines 866–870):**
   ```cpp
   if (count == 0 || !cure_depths_mm || !out_exposure_s) return;
   const float safe_dp = std::max(0.01f, dp_mm);
   const float safe_uv = std::max(0.1f, uv_mw_cm2);
   const float base_s  = std::max(0.01f, ec_mj_cm2) / safe_uv;
   const float inv_dp  = 1.0f / safe_dp;
   ```
   Division is slow on CPUs, so `base_s = Ec / UV` and `inv_dp = 1.0f / Dp` are computed once outside the loop. Guarding with `std::max` guarantees we never divide by zero.

2. **Loop Bounds via Bitwise Rounding (line 874):**
   ```cpp
   const std::size_t simd_end = count & ~std::size_t(7);
   ```
   **C Bitwise Trick:** The number `7` in binary is `...00000111`. Inverting it (`~7`) produces `...11111000`. Bitwise-ANDing `count` with `~7` clears the lowest 3 bits—rounding `count` down to the largest multiple of 8! For example, if `count == 16`, `simd_end == 16` (two 8-wide iterations); if `count == 10`, `simd_end == 8` (one 8-wide iteration, then the scalar tail loop at line 914 handles elements 8 and 9).

3. **How to Compute $e^x$ in 8-Wide AVX 1.0 Without `vexpps` (lines 875–913):**
   Because computers store floats in **base 2**, computing $2^y$ is dramatically easier than computing $e^x$. Using the identity $e^x = 2^{x \cdot \log_2(e)}$ (where $\log_2(e) \approx 1.4426950408889634$):
   - **Step A — Convert to base 2 and clamp (lines 889–890):**
     ```cpp
     __m256 cd = _mm256_loadu_ps(cure_depths_mm + i);
     __m256 y  = _mm256_min_ps(vymax, _mm256_max_ps(vymin, _mm256_mul_ps(cd, vscale)));
     ```
     `vscale` is precomputed as `inv_dp * 1.4426950408889634f`. So `y = (cd / Dp) * log2(e)`. Clamping `y` to `[-20.0f, 16.0f]` guarantees $2^y$ stays comfortably inside normal IEEE-754 float range (never overflows to `Inf` or underflows to denormals). `_mm256_loadu_ps` loads 8 floats (`u` = unaligned-safe, which on Sandy Bridge runs at full speed whenever the address is aligned).
   - **Step B — Range Reduction: Split $y = k + f$ (lines 891–892):**
     ```cpp
     __m256 kf = _mm256_floor_ps(y);
     __m256 f  = _mm256_sub_ps(y, kf);
     ```
     `_mm256_floor_ps` rounds all 8 floats down to whole integers $k$, leaving a tiny fractional remainder $f \in [0, 1)$. Now:
     $$2^y = 2^{k + f} = 2^k \cdot 2^f$$
   - **Step C — Fractional Part $2^f$ via Degree-6 Horner's Method (lines 895–900):**
     Because $f$ is guaranteed to be between $0$ and $1$, a 6th-degree minimax polynomial approximates $2^f$ to better than **0.0015% error** ($< 1.5 \times 10^{-5}$):
     $$p(f) = (((((c_6 f + c_5) f + c_4) f + c_3) f + c_2) f + c_1) f + c_0$$
     This nested parenthesis layout is called **Horner's Method**. Why write it this way instead of computing `f*f`, `f*f*f`, `f*f*f*f`? Because Horner's method needs only **6 multiplies and 6 adds** total, minimizing floating-point rounding error and instruction latency! Notice the coefficients in lines 879–885 closely match the Taylor series of $2^f = \sum \frac{(\ln 2)^n}{n!} f^n$ (e.g., `vc1 = 0.6931471806f` $= \ln 2$, `vc2 = 0.2402265070f` $= (\ln 2)^2 / 2$).
   - **Step D — Exact Integer Power $2^k$ via IEEE-754 Bit Shifting in SSE2 (lines 903–909):**
     This is the signature Sandy Bridge AVX 1.0 trick! Recall how every 32-bit `float` in C is laid out in memory (IEEE-754 single precision):
     ```text
     Bit:   31       30 ........... 23       22 .................... 0
          ┌──────┬───────────────────────┬───────────────────────────┐
          │ Sign │  Exponent (bias 127)  │      Mantissa (23 bits)   │
          │  0   │       k + 127         │    00000000000000000000000│
          └──────┴───────────────────────┴───────────────────────────┘
     Value = (-1)^0 * (1.0) * 2^((k + 127) - 127) = 2^k  EXACTLY!
     ```
     If the sign bit is `0` and all 23 mantissa bits are `0`, putting the integer `k + 127` into bits 23..30 creates the **exact** floating-point bit pattern for $2^k$! In plain C on one integer, that would be `(k + 127) << 23`, then reinterpreting those 32 bits as a `float`.

     **Why the split into `lo` and `hi`?** Because Sandy Bridge AVX 1.0 lacks 256-bit integer `add` and `shift`! Look at lines 903–909:
     ```cpp
     __m256i ki = _mm256_cvttps_epi32(kf);             // AVX 1.0: convert 8 floats -> 8 int32s
     __m128i lo = _mm256_castsi256_si128(ki);          // Zero-cost view of lanes 0..3
     __m128i hi = _mm256_extractf128_si256(ki, 1);     // AVX 1.0: extract upper 128-bit lanes 4..7
     lo = _mm_slli_epi32(_mm_add_epi32(lo, vbias), 23);// SSE2: (k + 127) << 23 on lanes 0..3
     hi = _mm_slli_epi32(_mm_add_epi32(hi, vbias), 23);// SSE2: (k + 127) << 23 on lanes 4..7
     __m256 pow2k = _mm256_castsi256_ps(
         _mm256_insertf128_si256(_mm256_castsi128_si256(lo), hi, 1)); // Glue back & reinterpret as float!
     ```
     Every single intrinsic here (`_mm256_cvttps_epi32`, `_mm256_extractf128_si256`, `_mm256_insertf128_si256`, and the 128-bit SSE2 `_mm_add_epi32` / `_mm_slli_epi32`) is 100% legal on Sandy Bridge! The `_cast` intrinsics compile to **zero CPU instructions**—they only tell the C++ type system to view the same register bits as `float` instead of `int32`.
   - **Step E — Combine & Store (lines 911–912):**
     ```cpp
     __m256 res = _mm256_mul_ps(vbase, _mm256_mul_ps(pow2k, p));
     _mm256_storeu_ps(out_exposure_s + i, res);
     ```
     Computes `base_s * (2^k * 2^f)` for all 8 cure depths and writes all 8 exposure times to `out_exposure_s`.

---

### 1.2 Kernel 2: `avx_eval_support_thickness_curve` (`avx_math.cpp`, lines 926–1017)

#### The Physics: Cold Resin Viscosity, Green-State Softening & Tip Area Scaling

When a room gets cold (e.g., 14 °C vs. 25 °C), two bad things happen simultaneously in a resin vat:
1. **Arrhenius Viscosity Surge:** Liquid resin thickens exponentially as temperature drops:
   $$\text{visc\_mult}(T) = \exp\!\big(\beta \cdot \text{clamp}(T_{\text{ref}} - T,\; -6,\; 18)\big)$$
   Thicker resin creates dramatically higher suction/peel drag when lifting the cured layer off the FEP film.
2. **Cold Green-State Weakening:** Below 22 °C, freshly printed (un-post-cured) resin crosslinks less completely, losing up to 32% of its green tensile strength:
   $$\text{green\_fac}(T) = \max\!\big(0.68,\; 1.0 - 0.015 \cdot \max(0,\; 22.0 - T)\big)$$

Dividing higher peel force by weaker green strength gives the total relative load multiplier:
$$\text{load\_mult}(T) = \frac{\text{visc\_mult}(T)}{\text{green\_fac}(T)} \cdot \text{film\_and\_model\_factor}$$

Finally, why does the recommended support tip diameter scale with the **square root** of `load_mult`?
Because a cylindrical support tip resists pulling force proportional to its **circular cross-sectional area** $A = \frac{\pi}{4} d^2$! If the peel load doubles ($2\times$), we need $2\times$ the tip area, which only requires $\sqrt{2} \approx 1.414\times$ the tip diameter:
$$d_{\text{tip}}(T) = d_{\text{base}} \cdot \sqrt{\text{load\_mult}(T)}$$

#### Implementation Notes (lines 940–1016)
- Reuses the exact same **AVX 1.0 + SSE2 IEEE-754 bit-shift `exp()`** pipeline as Kernel 1 (`lines 964–985`) to evaluate `visc = exp(safe_beta * dt)` for 8 room temperatures simultaneously.
- Lines 988–992 compute `cold_dt`, `green_fac`, `load_mult` (`_mm256_div_ps`), and `tip_d` (`_mm256_sqrt_ps` — AVX 1.0 has a fast native 8-wide hardware square root!).
- Writes **two** parallel output arrays per loop iteration: `out_peel_mult[i..i+7]` and `out_tip_diam_mm[i..i+7]`.

---

### 1.3 Kernel 3: `avx_eval_structural_load_curve` (`avx_math.cpp`, lines 1019–1154)

#### Purpose
Given 8 candidate wall thicknesses (or rod diameters) `thicknesses_mm[0..7]`, this kernel evaluates the **safe working load** in both **Newtons (N)** and **Kilograms (kg = N / 9.80665)** across 5 geometric families controlled by `curve_kind`:

| `curve_kind` | Shapes Served | Vectorized Ultimate Load Formula (before $\times \text{inv\_sf}$) |
|---|---|---|
| `0` (default) | Plate/Beam, Cantilever Bracket, Hollow Box | $\min(k_{\text{quad}} t^2,\; k_{\text{lin}} t)$ |
| `1` | Hollow Tube (outer diameter $D = \text{param\_d}$) | $\min\!\big(k_{\text{quad}}(D^4 - D_i^4),\; k_{\text{lin}}(D^2 - D_i^2)\big)$, where $D_i = \max(0, D - 2\min(t, D/2))$ |
| `2` | Solid Cylinder, Cone/Frustum | $\min(k_{\text{quad}} t^3,\; k_{\text{lin}} t^2,\; k_{\text{buck}} t^4)$ |
| `3` | Hollow Sphere Shell | $\min(k_{\text{quad}} t_c^2,\; k_{\text{lin}} t_c)$, where $t_c = \min(t, D/2)$ |
| `4` | Torus Ring / Handle | $\min\!\big(\frac{k_{\text{quad}} t_c^3}{\max(t_c, D - t_c)},\; k_{\text{lin}} t_c^2\big)$, where $t_c = \min(t, 0.475 D)$ |

#### Clever Code Details (lines 1031–1153)
- **Single-source scalar lambda (`eval_scalar`, lines 1038–1084):** Instead of writing the scalar switch statement twice (once for the AVX remainder loop at line 1142 and once for the `#else` non-AVX fallback at line 1148), the author defines a local lambda `auto eval_scalar = [&](float raw_t) -> float { ... };` and calls it in both places.
- **Zero-cost disable flags:** Notice `if (k_lin > 0.0f)` and `if (k_buck > 0.0f)`. When the caller only wants bending (e.g., `StructuralLoadMode::Bending`), it simply passes `k_lin = 0.0f` and `k_buck = 0.0f` so those competing limits are ignored without needing extra `curve_kind` cases!
- **Pure AVX 1.0 floats (lines 1102–1141):** Uses only `_mm256_mul_ps`, `_mm256_sub_ps`, `_mm256_div_ps`, `_mm256_min_ps`, and `_mm256_max_ps`. Multiplies `safe_n` by `vinvg` (`1.0f / 9.80665f`) to output `out_safe_kg` simultaneously.

---

### 1.4 Kernel 4: `avx_eval_post_cure_curve` (`avx_math.cpp`, lines 1156–1215)

#### The Physics: Why Post-Cure Time Doesn't Scale Linearly With Thickness

When you put a 15 mm thick printed block inside a UV curing chamber, does it take $5\times$ longer than a 3 mm part? **No!** UV light at 405 nm only penetrates a fraction of a millimeter directly, while deeper cross-linking is driven by scattered photons, oxygen-barrier skin formation, and exothermic radical diffusion. If you used a linear scaling law, thick parts would be wildly over-baked and crack.

Instead, SandyR6 models thickness scaling with a **three-term physical curve**:

$$\text{scale}(w) = c_0 + c_1 \sqrt{\frac{w}{3.0}} + c_2 \frac{w}{w + w_{\text{sat}}}$$

- **$c_0$ (`0.32f`) — Surface Cure Floor:** Even a paper-thin 0.5 mm part still needs minimum exposure to overcome surface oxygen ($O_2$) inhibition and become tack-free.
- **$c_1 \sqrt{w / 3.0}$ (`0.44f`) — Diffusive Bulk Term:** Grows gently as $\sqrt{w}$, reflecting slower subsurface curing and self-shadowing depth.
- **$c_2 \frac{w}{w + w_{\text{sat}}}$ — Optical Saturation Term:** Approaches a finite ceiling $c_2$ once the wall becomes optically opaque ($w \gg w_{\text{sat}}$), where `c2 = 0.24 * (0.145 / eff_dp)` and `w_sat = clamp(18 * eff_dp, 1.4, 4.5)`! Opaque/black/ceramic resins (low $D_p$) have a steeper saturation ramp.

#### Normalization & Dose Output (lines 1171–1198)
```cpp
const float norm_3mm  = std::max(0.1f, c0 + c1 + c2 * (3.0f / (3.0f + safe_wsat)));
const float unit_s    = safe_base / norm_3mm;
```
Because `base_cure_s` is calibrated for a **3.0 mm reference specimen**, dividing by `norm_3mm` (which is $\text{scale}(3.0)$ since $\sqrt{3/3} = 1$) guarantees that at $w = 3.0\text{ mm}$, `unit_s * scale(3.0)` equals **`base_cure_s` exactly**! Every point is clamped to at least `15.0f` seconds (`vmin_s`), and cumulative UV dose in $\text{J/cm}^2$ is computed in parallel via:
$$\text{dose\_j} = \text{cure\_s} \times \text{uv\_mw\_cm2} \times 0.001$$
(since $1\text{ mW} \cdot 1\text{ s} = 1\text{ mJ} = 0.001\text{ J}$).

---

## 2. Resin Chemistry, Creality Presets & Physics-Accurate `%` Blending

One of the standout features of **SandyR6 v0.6rc** is that all four Engineering Lab engines understand:
1. **9 Generic Chemistries** (`ResinType`, `slicer_cxdlpv4.hpp` lines 183–193): `Standard`, `PlantBased`, `AbsLike`, `WaterWashable`, `FastHighSpeed`, `ToughEngineering`, `FlexibleTpu`, `CeramicFilled`, `CastableJewelry`.
2. **11 Specific Creality Resin Presets** (`CrealityResinPreset`, `slicer_cxdlpv4.hpp` lines 209–224): `CrealityStandard`, `CrealityStandardPlus`, `CrealityPlantBasedPla`, `CrealityWaterWashable`, `CrealityWaterWashablePlus`, `CrealityAbsLike`, `CrealityAbsLike2`, `CrealityHighPrecision8K`, `CrealityFast`, `CrealityToughRigid`, `CrealityFlexible` (plus `0 = GenericFromResinType`).
3. **Arbitrary Multi-Resin `%` Blends** (`ResinBlendComponent`, lines 226–229):
   ```cpp
   struct ResinBlendComponent {
       CrealityResinPreset preset = CrealityResinPreset::CrealityStandard;
       float percent              = 100.0f; // Arbitrary positive weight; normalized to 100%
   };
   ```
   Many real-world MSLA makers mix resins—for example, **80% Creality Standard + 20% ABS-Like 2.0** or **85% ABS-Like 2.0 + 15% Flexible**—to get crisp detail without brittle snapping.

### Resolution Priority (Shared Across All 4 Engines)

Every engine resolves its active resin profile using the exact same 3-tier fallback chain:
1. If `input.resin_blend` contains any component with `percent > 0` → call `blend_resin_*_profiles()`.
2. Else if `input.creality_preset != CrealityResinPreset::GenericFromResinType` → call `get_creality_resin_*_profile()`.
3. Else → call `get_resin_*_profile(input.resin_type)`.

Notice how every blend function first **normalizes** the user's percentages (`w = c.percent / sum_pct`) and **merges duplicate presets** (so entering `30% Standard + 30% Standard + 40% ABS` cleanly becomes `60% Standard + 40% ABS` even if the spinboxes don't add up to 100!).

### The Four Physical Mixing Laws (Why Naive Linear Averages Are Wrong!)

If you only took a plain weighted average $\sum w_i x_i$ for every property, your physics predictions would be dangerously inaccurate. SandyR6 implements **four real polymer-physics mixing laws**:

1. **Grunberg–Nissan Logarithmic Viscosity Mixing** (`slicer_cxdlpv4.cpp:1251,1268`, `supports.cpp:1007,1028`, `structural_calc.cpp:315,336`, `cure_calc.cpp:296,311`):
   $$\ln(\eta_{\text{mix}}) = \sum_i w_i \ln(\eta_i) \quad\Longrightarrow\quad \eta_{\text{mix}} = \exp\!\left(\sum_i w_i \ln(\eta_i)\right)$$
   - **Why?** Liquid viscosities combine multiplicatively (geometric mean), not linearly! Mixing 50% Creality Fast (`85 mPa·s`) with 50% Creality Flexible (`550 mPa·s`) does **not** give $(85 + 550)/2 = 317.5\text{ mPa·s}$ — the low-viscosity monomer lubricates the long flexible oligomer chains, giving $\sqrt{85 \times 550} \approx 216\text{ mPa·s}$!

2. **Beer–Lambert Linear Optical Attenuation ($1/D_p$)** (`slicer_cxdlpv4.cpp:1252,1269`, `cure_calc.cpp:291,306`):
   $$\alpha_{\text{mix}} = \frac{1}{D_{p,\text{mix}}} = \sum_i \frac{w_i}{D_{p,i}} \quad\Longrightarrow\quad D_{p,\text{mix}} = \frac{1}{\sum_i w_i / D_{p,i}}$$
   - **Why?** By the Beer–Lambert law, light intensity decays as $I(z) = I_0 e^{-\alpha z}$, where the optical absorption coefficient is $\alpha = 1/D_p$. When you mix two liquids, their light-absorbing dye/photoinitiator concentrations—and therefore their $\alpha$ values—**add linearly**, which makes $D_p$ a **harmonic mean**! Adding a small amount of high-absorption resin pulls $D_p$ down faster than a linear average would suggest.

3. **Halpin–Tsai / Voigt–Reuss Composite Mechanical Blending** (`structural_calc.cpp:328–335`, `supports.cpp:1030–1031`):
   $$\sigma_{\text{mix}} = 0.97 \cdot \Big( 0.70 \cdot \underbrace{\sum_i w_i \sigma_i}_{\text{Voigt (upper bound)}} + \; 0.30 \cdot \underbrace{\frac{1}{\sum_i w_i / \sigma_i}}_{\text{Reuss (lower bound)}} \Big)$$
   (In `supports.cpp` for green-state strength, the weights are slightly more conservative: `0.65` Voigt + `0.35` Reuss.)
   - **Why?** In polymer composites, the arithmetic mean (Voigt) assumes stiff and soft chains share strain equally (optimistic upper bound), while the harmonic mean (Reuss) assumes they share stress in series (pessimistic lower bound, dominated by the softer phase). Blending 70% Voigt + 30% Reuss and multiplying by `0.97f` (a 3% phase-interface miscibility knockdown) captures how adding 20% soft Flexible resin (`15 MPa`) to rigid Standard Plus (`62 MPa`) lowers strength more realistically than a straight line.

4. **Conservative Brittle & Water-Washable Safety Rules** (`cure_calc.cpp:294,297–299,309,312`):
   - `overcure_brittle_ratio` uses a **harmonic mean** so a brittle component pulls down the safe over-cure ceiling.
   - `water_cure_compatible` flips to `false` if **any** water-incompatible resin (like Water-Washable) makes up **`w >= 0.15` (15% or more)** of the mix—preventing water-absorption cracking even in blends!

---

## 3. Engine 1 — Resin Exposure Time Engine v2

**Files:** `src/core/slicer_cxdlpv4.hpp` (lines 181–301) and `src/core/slicer_cxdlpv4.cpp` (lines 1117–1441)

### Key Data Structures

- `ResinChemistryProfile` (`slicer_cxdlpv4.hpp:231–248`): Holds a resin's physical constants: reference density (`g/mL`), viscosity at 25 °C (`mPa·s`), Arrhenius slope `viscosity_beta_per_c` ($1/^\circ\text{C}$), `hygroscopic_sensitivity`, Jacobs parameters `ec_mj_cm2` and `dp_mm`, `overcure_factor` (typically `1.42–1.58`), `bottom_cd_factor` (`4.1–4.6`), and baseline lift/settle parameters.
- `ResinExposureInput` (`slicer_cxdlpv4.hpp:255–270`): User inputs—resin/preset/blend, `pigment`, `resin_density_g_ml` (`<= 0` auto-fills from profile), `layer_height_mm`, `ambient_temp_c`, `room_humidity_pct`, `uv_intensity_mw_cm2` (Halot R6 default `5.0 mW/cm²`), `vat_film`, `fep_age_prints`, `lcd_age_hours`, and `model_footprint_mm2`.
- `ResinExposureEstimate` (`slicer_cxdlpv4.hpp:272–298`): Recommended normal/bottom exposure, bottom layer count, light-off delay, lift/retract speeds & heights, effective physics diagnostics, an 8-point calibration curve at `kCurveLayerHeightsMm = {0.020, 0.030, 0.040, 0.050, 0.060, 0.075, 0.080, 0.100}` mm, and human-readable `advice`.

### Walkthrough of `estimate_resin_exposure()` (`slicer_cxdlpv4.cpp`, lines 1275–1441)

1. **Resolve Profile & Clamp Inputs (lines 1276–1301):** Selects blend/preset/generic profile and clamps every user input into safe physical bounds.
2. **Stage 1 — Arrhenius Viscosity & Radical Mobility (lines 1303–1308):**
   ```cpp
   const float temp_delta = std::clamp(25.0f - temp_c, -10.0f, 16.0f);
   const float visc_temp_mult = std::exp(prof.viscosity_beta_per_c * temp_delta);
   const float eff_visc_mpa_s = prof.ref_viscosity_mpa_s * visc_temp_mult;
   const float visc_ec_mul = std::clamp(std::pow(eff_visc_mpa_s / 280.0f, 0.075f), 0.90f, 1.24f);
   ```
   When liquid resin is cold and syrupy, photoinitiator free radicals diffuse more slowly through the monomer soup, mildly raising the critical exposure threshold $E_c$ (exponent `0.075f` keeps this subtle: 90%–124%).
3. **Stage 2 — Density Coupling (lines 1310–1313):**
   Higher-density resin (e.g., mineral/ceramic filler at `1.45 g/mL`) packs more oligomers and scattering particles per cubic millimeter, raising $E_c$ (`pow(density_ratio, 0.85f)`) and shortening optical penetration $D_p$ (`pow(1/density_ratio, 0.55f)`).
4. **Stage 3 — Pigment Optical Modifier (lines 1315–1323):**
   - `ClearTranslucent`: deeper penetration (`dp * 1.18`), lower gel threshold (`ec * 0.92`).
   - `LightWhite`: `dp * 1.05`, `ec * 0.98`.
   - `StandardGray`: baseline `1.00 / 1.00`.
   - `DarkBlack`: heavy 405 nm photon absorption (`dp * 0.80`, `ec * 1.10`) → longer exposures.
5. **Stage 4 — Vat Film Transmittance, FEP Micro-Haze & Mono LCD Aging (lines 1325–1336):**
   Three optical transmission factors multiply `uv_nom` to compute the **effective UV irradiance** reaching the resin (`eff_uv_mw`):
   - **Film material:** `StandardFep` (`1.00`), `WornFep` (`0.92`, cloudy), `NfepPfa` (`1.01`, ultra-clear), `AcfFilm` (`0.95`, frosted matte surface diffuses ~5% UV).
   - **FEP age micro-haze:** After 10 prints, progressive micro-scratches reduce UV transmission by up to `-7%` at 210+ prints.
   - **Mono LCD / LED aging:** Monochrome LCD polarizers and 405 nm LEDs lose roughly **10% UV output per 1,000 printing hours**, clamped to a floor of `0.65x`.
6. **Stage 5 — Thermal Polymerization & Hygroscopic Humidity (lines 1338–1341):**
   - Cold resin needs +2% $E_c$ per °C below 25 °C (`1.0 + temp_delta * 0.020`).
   - Above 55% relative humidity, hygroscopic resins (Water-Washable `0.48`, Plant-Based `0.38`) absorb atmospheric water that mildly inhibits curing (`hum_ec_mul`).
7. **Stage 6 — 16-Float AVX Batch Evaluation (lines 1352–1379):**
   Look how smartly lines 1354–1364 use `avx_eval_jacobs_exposure_curve`:
   ```cpp
   alignas(32) float batch_cd[16] = {};
   alignas(32) float batch_exp[16] = {};
   for (std::size_t i = 0; i < 8; ++i) {
       batch_cd[i] = ResinExposureEstimate::kCurveLayerHeightsMm[i] * prof.overcure_factor;
   }
   batch_cd[8] = out.target_cure_depth_mm;
   const float bot_ref_lh = std::max(0.05f, lh);
   batch_cd[9] = bot_ref_lh * prof.bottom_cd_factor + 0.14f;

   avx_eval_jacobs_exposure_curve(batch_cd, batch_exp, 16,
                                  out.effective_ec_mj_cm2, out.effective_dp_mm, eff_uv_mw);
   ```
   Instead of calling `std::exp` separately for the 8 curve points, the target normal layer, and the bottom burn-in layer, SandyR6 packs **all 10 cure depths into a single 32-byte-aligned 16-float buffer** (slots 10..15 stay zero-padded) and evaluates the entire batch in **two 8-wide AVX passes**!
   - Normal exposure `batch_exp[8]` is rounded to the nearest `0.1 s` via `round_01`.
   - Bottom burn-in exposure blends 45% theoretical Jacobs curve (`batch_exp[9]`) with 55% practical build-plate adhesion rule (`11.5 * normal_exposure_s`), rounded to `0.5 s` and clamped to `[12, 80] s`.
8. **Stage 7 — Squeeze-Film Light-Off Delay & Lift Motion Tuning (lines 1381–1401):**
   When the build plate lowers into thick/cold resin (`eff_visc_mpa_s > 250 mPa·s`), liquid takes longer to squeeze out from the thin 0.05 mm gap ("Stefan squeeze-film flow"). Firing the UV LED while resin is still moving causes **"blooming"** (fuzzy walls) and Z-squish! So `recommended_light_off_s` adds extra rest seconds proportional to `(eff_visc_mpa_s - 250) / 260`, slows down `recommended_lift_speed_mm_m`, and bumps `recommended_lift_height_mm` for large footprints (`> 1000 / 2500 mm²`) or stretchy aged FEP (`fep_age >= 40 / 80`).

---

## 4. Engine 2 — Anti-Snap Support Thickness Engine v2

**Files:** `src/core/supports.hpp` (lines 103–209) and `src/core/supports.cpp` (lines 859–1329)

Why do resin prints detach from their supports and stick to the vat FEP film ("pancaking")? Because the **peak FEP peel force** exceeded the **green-state tensile breaking strength** of the support contact tips!

`estimate_support_thickness()` (`supports.cpp:1037–1319`) models **13 distinct physical factors** to predict peel risk and automatically size every support dimension (`top_diameter_mm`, `contact_depth_mm`, `mid_diameter_mm`, `bottom_diameter_mm`, `brace_diameter_mm`, `density_percent`, `min_spacing_mm`, cross-bracing, skate raft, and safe Halot R6 lift speeds).

### The 13 Physical Factors (Lines 1055–1160)

Every factor computes a dimensionless multiplier around `1.00`:

| # | Factor | Code Variable | Physical Behavior |
|---|---|---|---|
| 1 | **Resin Chemistry / Blend** | `prof` | Sets baseline viscosity (`85–620 mPa·s`), `green_tensile_mpa` (`7.5–16.5 MPa`), `fep_adhesion_factor`, `brittleness_index`, and `base_tip_mm`. |
| 2 | **Room Temperature (Arrhenius)** | `visc_only` & `cold_green_fac` | Evaluated inside `avx_eval_support_thickness_curve`: cold resin spikes viscosity exponentially (`exp(beta * dt)`) and softens green strength below 22 °C. |
| 3 | **Relative Humidity** | `humidity_green_fac` | Above 55% RH, hygroscopic resins (Water-Washable, Plant-Based PLA) absorb moisture and lose up to 15% green strength (`lines 1151–1152`). |
| 4 | **Vat Film Material** | `film_mult` | `StandardFep` `1.00x`, `WornFep` `1.24x` (+24% stick!), `NfepPfa` `0.82x` (-18%), `AcfFilm` `0.72x` (-28%). |
| 5 | **FEP Print-Cycle Age** | `fep_age_mult` | After 10 prints, progressive stretching and micro-pitting adds up to `+18%` peel drag at 200+ prints (`line 1077`). |
| 6 | **Model Cavity / Venting** | `cavity_peel_mult`, `cavity_mass_mult` | `Solid`: `1.00x`; `HollowVented`: `0.78x` peel & `0.45x` mass; `HollowUnventedSuctionCup`: **`1.55x` vacuum suction shock!** (`lines 1083–1096`). |
| 7 | **Model Tilt Orientation** | `orient_mult` | Flat 0° faces peel all at once (`1.16x`); tilting to 25° reaches `1.00x`; 45° creates a smooth "zipper peel" (`0.88x`, `lines 1100–1102`). |
| 8 | **Peak XY Peel Footprint** | `area_factor` | Scales gently with `(footprint / 600)^0.22`, clamped to `[0.82, 1.48]` (`line 1105`). |
| 9 | **Suspended Model Weight** | `mass_factor` | `weight_g = vol_ml * cavity_mass_mult * density`; heavier hanging models (`> 15 g`) add static pull (`line 1107`). |
| 10 | **Pigment Optical Root Bond** | `pigment_mult` | Clear (`0.94x`) cures deeply into the tip root; Dark/Black (`1.10x`) has shallower $D_p$ and slightly softer roots (`lines 1110–1116`). |
| 11 | **Layer Height Fatigue** | `layer_mult` | Thinner layers (`0.02–0.03 mm`) endure more peel cycles per millimeter on thinner green bridges: `(0.05 / lh)^0.14` (`line 1119`). |
| 12 | **Exposure Margin** | `exp_peel_mult`, `exp_green_fac` | Under-exposing (`exp_margin < 0`) sharply weakens green tips (`down to 0.65x`); over-exposing (`> 0`) increases FEP stick slightly (`lines 1122–1125`). |
| 13 | **Lift Speed & Light-Off Delay** | `lift_speed_mult`, `light_off_mult` | Hydrodynamic Stefan peel shock scales as `(v / v_ref)^0.38` (`line 1131`); cutting light-off delay shorter than `needed_rest_s` adds up to `+16%` (`lines 1140–1148`). |

All non-temperature factors combine at lines 1155–1159:
```cpp
const float combined_load = total_film_mult * area_factor * mass_factor *
                            cavity_peel_mult * orient_mult * pigment_mult *
                            layer_mult * exp_peel_mult * lift_speed_mult *
                            light_off_mult * visc_drag_norm /
                            std::sqrt(exp_green_fac * humidity_green_fac);
```
Notice how `exp_green_fac` and `humidity_green_fac` sit in the **denominator** inside `sqrt`—weaker green strength raises the required load multiplier!

### 16-Float AVX Evaluation, Sizing & Force Balance (Lines 1161–1279)

1. **AVX 1.0 Batch (lines 1163–1175):** Packs the 8 fixed temperatures `kTempCurveC = {14, 16, 18, 20, 22, 24, 26, 28}` °C into `batch_temps[0..7]` and the user's current `temp_c` into `batch_temps[8..15]`, evaluating all 16 points in two 8-wide SIMD iterations via `avx_eval_support_thickness_curve()`.
2. **Deriving `SupportSettings` (lines 1195–1216):**
   - `top_diameter_mm`: `batch_tips[8]` rounded to `0.02 mm`, clamped `[0.30, 1.70] mm`.
   - `contact_depth_mm`: scales as `total_load^0.35` with an extra boost for brittle resins (`1 + brittleness * 0.14`) so tips grip deeper rather than shearing off cleanly.
   - `mid_diameter_mm`: scales as `total_load^0.38 * height_buckling` (taller prints $> 35\text{ mm}$ get thicker shafts to prevent slender column wobbling!).
   - Automatically enables `cross_bracing` when cold (`< 22 °C`), tall (`> 25 mm`), high-load (`>= 1.15x`), or unvented suction cup; automatically enables `add_raft` (beveled skate raft) under severe peel (`>= 1.35x`), cold (`< 20 °C`), large footprint (`>= 1200 mm²`), or tricky Flexible/Ceramic resins.
3. **Peel Force vs. Single-Tip Tensile Capacity (lines 1219–1236):**
   - Baseline FEP separation stress at 25 °C is `0.015 N/mm²` (15 kPa), scaled by footprint and every peel factor → `estimated_peel_force_n`.
   - One circular tip's breaking force is:
     $$F_{\text{tip}} = \underbrace{\frac{\pi}{4} d_{\text{tip}}^2}_{\text{mm}^2} \times \underbrace{\sigma_{\text{green,eff}}}_{\text{N/mm}^2\text{ (MPa)}}$$
   - Target safety factor starts at `2.2`, adding up to `+0.35` for brittle resins and `+0.35` for unvented suction cups (clamped `[2.2, 2.8]`).
   - Minimum safe pin count: `min_recommended_pins = ceil((estimated_peel_force_n * SF) / single_tip_capacity_n)` clamped `[4, 300]`.
4. **Risk Classification & `#1 Dominant Risk Driver` (lines 1238–1265):**
   - `total_load >= 2.20` → `Critical`, `>= 1.65` → `High`, `>= 1.25` → `Moderate`, else `Low`.
   - A clean C-style array of `struct FactorScore { float score; const char* name; }` scans all 10 major causes and picks the single highest contributor above `1.08f` (e.g., `"Unvented Hollow Suction Cup"` or `"Cold / High Resin Viscosity"`), telling the user *exactly* what to fix first!
5. **`apply_thickness_to_pins()` (lines 1321–1329):**
   Lets the user click **"Apply Thickness to Supports"** to thicken every already-placed `SupportPin` on the selected model in-place and immediately rebuild the 3D support mesh (with full Undo support in `main_window.cpp:4853`).

---

## 5. Engine 3 — Structural Strength & Thickness Engine v2

**Files:** `src/core/structural_calc.hpp` (lines 1–159) and `src/core/structural_calc.cpp` (lines 1–777)

How thick must a 3D-printed resin bracket, hollow box, tube, sphere, or carabiner ring be to safely carry **2.0 kg (19.6 N)** without snapping, buckling, or sagging in warm weather? That is what `evaluate_structural_capacity()` solves.

### The Unit Superpower: $\text{mm}$ and $\text{MPa}$ Give Newtons Directly!

If you remember one physics fact from this section, remember this:

$$1\text{ MPa} = 10^6\text{ N/m}^2 = \frac{10^6\text{ N}}{(1000\text{ mm})^2} = 1\text{ N/mm}^2$$

Because all lengths in SandyR6 are in **millimeters (mm)** and all resin strengths/moduli (`tensile_mpa`, `flexural_mpa`, `compressive_mpa`, `modulus_e_mpa`) are in **megapascals (MPa)**, **every single strength-of-materials formula produces exact Newtons (N) with zero unit-conversion constants!** Dividing by `kG = 9.80665f` converts Newtons to kilograms-force (`kg`).

### Step 1: The 6 Real-World Material Derating Multipliers (`structural_calc.cpp`, lines 402–486)

Datasheet tensile strength (e.g., `62 MPa` for Creality Standard Plus) is measured in a dry 22 °C lab on a freshly UV-cured flat dogbone pulled in 30 seconds. Real printed parts face harsher reality, so SandyR6 applies six physical multipliers:

1. **Print Anisotropy (`orient_mul`, lines 403–408):**
   - `XY_InPlane`: `1.00x` (load travels along continuous XY resin planes).
   - `Angled45`: `0.92x`.
   - `Z_AcrossLayers`: `0.82x` (load pulls directly across Z layer seams).
   - Notice line 485: compression uses `0.5f + 0.5f * orient_mul` (so `Z_AcrossLayers` is `0.91x` in compression, because pushing layer seams *together* hurts much less than pulling them *apart*!).
2. **Post-Cure Crosslink Density (`cure_str_mul`, `cure_mod_mul`, `cure_sf_add`, lines 411–423):**
   - `GreenUncured`: `0.40x` strength, `0.48x` stiffness, `+0.50` SF.
   - `StandardUvCure`: `1.00x` baseline.
   - `OptimalUvHeatCure` (45–60 °C UV chamber): **`1.12x` strength, `1.08x` stiffness**, `-0.10` SF.
   - `OverCuredBrittle`: `0.90x` strength, `1.05x` stiffness, `+0.40` brittle SF penalty.
3. **Load Duration — Creep, Fatigue & Impact Ductility (lines 426–442):**
   - `ShortTermMomentary`: `1.00x`.
   - `SustainedStaticCreep` (e.g., a wall shelf holding weight 24/7): UV photopolymers slowly flow ("viscoelastic creep") under constant load → **`0.62x` strength, `0.55x` effective modulus $E$**.
   - `CyclicFatigue`: repeated flexing reduces endurance limit to `0.58x` strength, `0.88x` $E$.
   - `ImpactShock`: scales linearly with the resin's `elongation_pct` (`duct = clamp((elong - 4) / 26, 0, 1)`), giving `0.54x` for brittle 4% Water-Washable up to `0.92x` for tough 30%+ Engineering/ABS-Like 2.0!
4. **Service Temperature vs. Heat Deflection Temperature (HDT, lines 445–457):**
   - Every resin profile stores `hdt_c` (e.g., `52 °C` for Plant-Based PLA, `72 °C` for Tough Engineering, `85 °C` for Ceramic-Filled).
   - Above 25 °C, as `svc_temp` approaches `hdt_c`, `frac = (svc_temp - 25) / (hdt_c - 25)` drives power-law softening (`1 - 0.50 * frac^1.35` for strength, `1 - 0.62 * frac^1.30` for modulus $E$!). Below 8 °C, cold notch embrittlement trims strength slightly while stiffening $E$ by `1.04x`.
5. **Vat Print Viscosity Micro-Void Knockdown (lines 460–469):**
   - Computes liquid vat viscosity at `print_temp_c` using Arrhenius `exp(beta * (25 - print_temp))`. If vat viscosity exceeds `550 mPa·s`, trapped microscopic air bubbles reduce strength by up to `-14%` (`visc_void_mul`) and increase minimum printable wall thickness by up to `+0.45 mm` (`visc_wall_add`).
6. **Layer Height Surface-Notch & Service Humidity (lines 472–479):**
   - Coarse `0.10 mm` layers create deeper stair-step stress-riser notches (`0.93x`); fine `0.02 mm` layers are smoother (`1.04x`).
   - Above 55% RH, hygroscopic resins soften by up to `-24%` strength / `-28%` stiffness.

### Step 2: The 8 Geometric Figures (`compute_ultimate_loads_n`, lines 22–166)

For any candidate thickness `t_mm`, `compute_ultimate_loads_n()` returns a `ModeLoads` struct containing ultimate breaking loads in **Bending**, **Compression** (taking the safer of crushing vs. buckling!), **Tension**, and **elastic deflection per Newton** (`deflect_per_n_mm`):

1. **`PlateBeam` (lines 33–43):** Rectangular beam of width $W$, thickness $t$, span $L$.
   - 3-point center-loaded bending: $F_{\text{bend}} = \frac{2 \sigma_f W t^2}{3 L}$ (since $M_{\max} = FL/4$ and section modulus $Z = W t^2 / 6$).
   - Area moment of inertia $I = W t^3 / 12$; deflection $\delta/F = \frac{L^3}{48 E I}$.
   - Compression = $\min(\text{crush } \sigma_c W t,\; \text{Euler buckling } \frac{\pi^2 E I}{L^2})$.
   - Tension = $\sigma_t W t$.
2. **`BracketCantilever` (lines 44–54):** Fixed at one end, loaded at the free tip—**4× harsher** in bending than a supported beam!
   - $F_{\text{bend}} = \frac{\sigma_f W t^2}{6 L}$, deflection $\delta/F = \frac{L^3}{3 E I}$, Euler buckling with effective length factor $K = 2$: $\frac{\pi^2 E I}{4 L^2}$.
3. **`HollowBox` (lines 55–76):** Enclosure $L \times W \times H$ with wall $t \le \frac{1}{2}\min(L, W, H)$.
   - Face panel bending uses shorter span $S = \min(L, W)$, longer edge $B = \max(L, W)$, with a conservative `0.75` printed-corner stress-concentration factor: $F_{\text{bend}} = \frac{\sigma_f B t_c^2}{S}$.
   - Wall compression checks both perimeter crushing ($\sigma_c A_{\text{wall}}$) and **thin-plate wall buckling** ($\sigma_{\text{buck}} = 3.78 E (t_c/H)^2$, classical Roark plate buckling constant $k = 4, \nu = 0.36$).
4. **`SolidCylinder` (lines 77–91):** Rod/pin of diameter $D = t$, length $L$.
   - $I = \frac{\pi D^4}{64}$, $A = \frac{\pi D^2}{4}$, 3-point bending $F_{\text{bend}} = \frac{\pi \sigma_f D^3}{8 L}$, Euler buckling $\frac{\pi^2 E I}{L^2}$.
5. **`HollowTube` (lines 92–111):** Pipe/sleeve of outer diameter $D_o = W$, inner diameter $D_i = \max(0, D_o - 2 t_c)$.
   - $I = \frac{\pi}{64}(D_o^4 - D_i^4)$, section modulus $Z = 2I / D_o$, $A = \frac{\pi}{4}(D_o^2 - D_i^2)$.
   - Compression checks **three** failure modes: crushing ($\sigma_c A$), global Euler column buckling ($\pi^2 E I / L^2$), AND **local thin-wall Brazier/shell buckling** ($\sigma_{\text{local}} = 0.30 E \frac{t_c}{D_o/2}$) so paper-thin pipes don't look artificially strong!
6. **`ConeFrustum` (lines 112–130):** Tapered post with base diameter $D_b = W$ and top diameter $D_t = \text{clamp}(t, 0.2, D_b)$, mean diameter $D_e = (D_b + D_t)/2$.
   - Side cantilever load checked at both base and mid-taper; axial crushing governed by narrowest section $A_{\min} = \frac{\pi}{4} D_{\min}^2$.
7. **`HollowSphere` (lines 131–145):** Spherical shell/dome of outer diameter $D = W$ and wall $t_c \le D/2$.
   - Uses **knockdown Zoelly thin-shell buckling** ($F_{\text{buck}} = 0.466 E t_c^2$, applying the classical 0.35 imperfection knockdown for real shells), membrane crushing ($0.5 \pi D t_c \sigma_c$), local indentation bending, and Roark point-load shell deflection $\delta/F = \frac{0.404 R}{E t_c^2}$.
8. **`TorusRing` (lines 146–163):** Closed handle/loop/carabiner with outer diameter $D = W$, tube diameter $t_c \le 0.475 D$, mean ring diameter $D_m = \max(t_c, D - t_c)$.
   - Closed-ring diametral bending ($M_{\max} = \frac{F D_m}{2\pi}$, circular section modulus $Z = \frac{\pi t_c^3}{32}$) gives $F_{\text{ring}} = \frac{\pi^2 \sigma_f t_c^3}{16 D_m}$, bounded by two-leg direct tension/compression ($0.5 \pi t_c^2 \sigma$), plus Roark ring ovalization deflection $\delta/F = \frac{0.149 R^3}{E I}$.

### Step 3: The 36-Iteration Bisection Inverse Solver (`structural_calc.cpp`, lines 588–616)

Knowing how much load your *current* thickness holds is useful—but what users really want to know is: **"How thick DO I need to make this part to safely carry `target_load_kg` at `safety_factor`?"**

For complex shapes like `HollowTube` (which mixes $D_o^4 - (D_o - 2t)^4$, $D_o^2 - (D_o - 2t)^2$, and local shell buckling $\min$), there is **no simple closed-form algebra** to invert $F(t) = F_{\text{target}}$ for $t$.

Instead, SandyR6 uses **Bisection (Binary Search on a Continuous Function)**—one of the cleanest, most rock-solid algorithms in numerical computing:

```cpp
float lo = out.min_printable_wall_mm;
float hi = max_t;
// ... (first verify max_t can hold target_n, and lo isn't already enough) ...
for (int it = 0; it < 36; ++it) {
    float mid = 0.5f * (lo + hi);
    float mid_safe = pick_mode_ultimate(
        compute_ultimate_loads_n(input.shape, span_mm, width_mm, height_mm, mid, sig_t, sig_f, sig_c, mod_e),
        input.load_mode) / sf;
    if (mid_safe >= target_n) hi = mid;   // mid is strong enough -> answer is in [lo, mid]
    else                      lo = mid;   // mid is too weak     -> answer is in [mid, hi]
}
out.recommended_thickness_mm = std::min(max_t, std::ceil(hi * 10.0f) / 10.0f);
```

**Why is this guaranteed to work?**
- Making a wall thicker *never* makes a part weaker ($F(t)$ is monotonically non-decreasing).
- Each iteration cuts the search bracket `[lo, hi]` strictly in half!
- After **36 iterations**, even a 100 mm search interval has shrunk to $100 / 2^{36} \approx 1.45 \times 10^{-9}\text{ mm}$—more accurate than 32-bit `float` precision itself—and takes less than **2 microseconds**!
- Finally, `std::ceil(hi * 10.0f) / 10.0f` conservatively rounds **up** to the nearest `0.1 mm` so you are always slightly on the safe side. If even a completely solid section (`max_t`) cannot hold `target_n`, `out.exceeds_solid_limit = true` warns the user to enlarge the part or switch to a stronger resin.

### Step 4: Shape Auto-Guessing & AVX Thickness Curve (Lines 356–382, 627–724)

- `guess_structural_shape(name, size_mm)` inspects the selected 3D object's name (lowercased) for keywords (`"torus"`, `"sphere"`, `"tube"`, `"cone"`, `"cyl"`, `"bracket"`, `"plate"`, `"box"`), and falls back to bounding-box aspect ratio: flat objects (`min_d / max_d < 0.25f`) become `PlateBeam`, boxy objects become `HollowBox`.
- Lines 628–724 generate 8 evenly spaced candidate thicknesses from `t_lo` to `t_hi`, map `input.shape` + `input.load_mode` into the AVX coefficients `(curve_kind, param_d, k_quad, k_lin, k_buck)`, and call `avx_eval_structural_load_curve()` once for all 8 points.

---

## 6. Engine 4 — Average Post-Cure Time Engine

**Files:** `src/core/cure_calc.hpp` (lines 1–148) and `src/core/cure_calc.cpp` (lines 1–678)

After washing a resin print in IPA (or water), you must UV post-cure it so it reaches full strength and loses surface tackiness—but curing too long turns clear/white parts yellow and makes thin miniatures or water-washable parts brittle and cracked!

### UV Stations, Curing Methods & Resin Cure Profiles

`cure_calc.hpp` defines six hardware irradiance presets (`get_uv_station_default_irradiance_mw_cm2`, `cure_calc.cpp:318–328`):
- `CrealityUw02Uw03`: **22.0 mW/cm²**
- `StandardTurntable405`: **14.0 mW/cm²**
- `CompactBudgetBox`: **8.0 mW/cm²**
- `DiyUvLampStrip`: **4.5 mW/cm²** *(can auto-link live to Tab 5's 3D UV Light Source Simulator!)*
- `DirectSunlight`: **~3.5 mW/cm²** effective UV-A
- `CustomIrradiance`: user-specified `0.5–150.0 mW/cm²`

Each resin's `ResinCureProfile` (`cure_calc.hpp:54–66`) stores:
- `base_dose_j_cm2` (target 405 nm dose in $\text{J/cm}^2$ for a 3.0 mm specimen in dry air at 22 °C — ranging from `3.4 J/cm²` for Fast resin up to `10.5 J/cm²` for Castable Wax)
- `dp_mm` (405 nm optical penetration depth)
- `oxygen_inhibition_factor` (`0.90` for Fast up to `1.32` for Flexible TPU—higher means air oxygen strongly quenches surface radicals, leaving the part tacky unless water-cured!)
- `yellowing_sensitivity` (`0.18` Ceramic up to `0.72` Plant-Based PLA)
- `overcure_brittle_ratio` (safe upper-bound dose multiplier before cracking—notice `WaterWashable` is only **`1.48x`**, reflecting its notorious post-cure cracking!)
- `optimal_cure_temp_c` (`36–55 °C`)
- `water_cure_compatible` (**`false`** for `WaterWashable` and `CrealityWaterWashablePlus`!)

### Walkthrough of `estimate_post_cure_time()` (`cure_calc.cpp`, lines 382–676)

1. **Material, Pigment & UV Irradiance (lines 385–436):**
   - Resolves blend/preset/generic profile.
   - Pigment modifies both optical depth and visual yellowing: `ClearTranslucent` (`dose * 0.85`, `dp * 1.45`, **`yellow_add = +0.35`**) yellows very visibly if over-cured; `DarkBlack` (`dose * 1.28`, `dp * 0.68`, `yellow_add = -0.35`) needs 28% more UV energy but hides yellowing.

2. **3D Mesh Geometry Analysis — Hydraulic Thickness & Isoperimetric Complexity $\Psi$ (lines 438–514):**
   When a 3D model is selected in the viewport, SandyR6 doesn't guess—it computes two classic geometric invariants directly from the model's volume $V$ ($\text{mm}^3$) and surface area $A$ ($\text{mm}^2$):

   - **Hydraulic Slab Thickness $t_{\text{char}} = \frac{2V}{A}$ (line 447):**
     - *Proof for intuition:* Imagine a large flat plate of face area $S$ and thickness $T$. Its volume is $V = S \cdot T$, and its total surface area (top + bottom faces) is $A = 2S$. Therefore:
       $$\frac{2V}{A} = \frac{2 S T}{2 S} = T \text{ (exact thickness!)}$$
     - For a solid sphere of diameter $D$, $\frac{2V}{A} = \frac{2 (\frac{1}{6}\pi D^3)}{\pi D^2} = \frac{D}{3}$.
     - Line 455 caps `geom_t` at `min_dim_mm` (smallest bounding-box side) and clamps to `[0.6, 25.0] mm`. If `part_geometry == AutoFromModel`, `< 2.0 mm` auto-classifies as `ThinMiniature`, `> 8.0 mm` as `ThickStructural`, else `SolidModel`.

   - **Isoperimetric Complexity Index $\Psi$ (lines 449–450):**
     Out of all 3D shapes with a given volume $V$, a **sphere** has the mathematically smallest possible surface area:
     $$A_{\text{sphere}}(V) = (36\pi)^{1/3} V^{2/3} \approx 4.83597586 \cdot V^{2/3}$$
     Dividing our mesh's actual surface area $A$ by $A_{\text{sphere}}(V)$ yields a pure, scale-independent complexity number:
     $$\Psi = \frac{A}{4.83597586 \cdot \sqrt[3]{V^2}} \ge 1.0$$
     - Sphere: $\Psi = 1.00$
     - Cube: $\Psi = 6 / 4.836 \approx 1.24$
     - Intricate tabletop miniature with wings, weapons, and deep recesses: $\Psi \approx 2.0\text{–}4.5$!
     - Line 507 turns excess complexity ($\Psi > 1.25$) into a **self-shadowing multiplier** (`+0%` up to `+25%`), line 509 adds a large-part chamber-fill penalty above `85 mm`, and line 512 adds a subtle `+0..6%` crevice wash-film factor for viscous resins.

3. **Target Goal, Green-State Margin, Temperature & Cure Method Kinetics (lines 515–553):**
   - `CureTargetGoal`: `BalancedStandard` (`1.00x`), `MaxStrengthFunctional` (`1.35x`), `LowYellowingClear` (`0.78x`).
   - `print_exposure_margin_pct`: Under-exposed prints (`-15%`) arrive softer and need ~12% longer post-cure (`1 - margin * 0.008`).
   - **Why Water-Submerged Curing is Faster (`water_o2_relief`, line 534):**
     Dissolved atmospheric oxygen ($O_2$) kills free radicals at the resin surface, creating a sticky inhibition layer. Submerging the washed part in clear water blocks $O_2$, cutting cure time by `0.76 / sqrt(oxygen_inhibition_factor)` (`0.60x–0.80x`)—an especially huge speedup for sticky Flexible TPU and Tough Engineering resins!
   - **Heated UV Chamber (`heated_mult`, lines 535–536):** Warms the resin to at least `prof.optimal_cure_temp_c` (`40–55 °C`), speeding radical mobility (`0.68x–0.90x`).
   - **Manual Flip / Stationary Lamp (`manual_mult`, line 537):** Adds `+28%` margin (`1.28x`) since the part isn't rotating continuously.

4. **AVX 1.0 Curve, Side-by-Side Comparison & Staged Cool-Down Cycles (lines 555–675):**
   - Computes 3.0 mm reference times for **all three methods** (`base_3mm_dry_s`, `base_3mm_water_s`, `base_3mm_heated_s`) plus `base_3mm_active_s`.
   - Calls `avx_eval_post_cure_curve()` once across `kCurveThicknessMm = {1, 2, 3, 4, 6, 8, 10, 15}` mm, and reuses the exact same kernel (with `count = 1`) via the lambda `eval_at_thickness` for the side-by-side comparison numbers!
   - **Safe Window (lines 593–603):** `safe_min_s = max(15, 0.74 * rec)`, and `safe_max_s` takes the **stricter** of `prof.overcure_brittle_ratio` and `yellow_cap_ratio`!
   - **Exothermic Cracking Prevention (lines 608–611):** Photopolymerization releases heat (*exothermic reaction*). If a solid part is $\ge 8.0\text{ mm}$ thick or needs $\ge 480\text{ s}$ (8 min), SandyR6 automatically splits curing into `2..6` staged cycles of ~3 minutes each (`ceil(recommended_cure_s / 180)`) with a 2-minute cool-down pause between cycles!
   - **Hazard Detection (lines 618–673):** Flags `CureRiskLevel::High` (`risk_score >= 2`) immediately if the user selects `WaterSubmerged` with a Water-Washable resin, warning them to dry 30+ minutes and cure in dry air (or food-grade glycerin) instead.

---

## 7. Cross-Tab UI Synchronization in `src/ui/main_window.cpp`

**File:** `src/ui/main_window.cpp` (lines 1118–1911, 4083–4132, 4400–4965)

### Why Cross-Tab Synchronization Matters

Imagine selecting **Creality ABS-Like 2.0** (or enabling a **30% PLA / 70% Standard** blend) on Tab 1 (*Anti-Snap*), then clicking over to Tab 2 (*Exposure Time*), Tab 3 (*Strength*), or Tab 4 (*Post-Cure*). Having to re-enter your resin four separate times would be tedious and error-prone!

### The Qt Signal-Blocking Pattern (CRITICAL C++/Qt Idiom)

In Qt, every `QComboBox`, `QCheckBox`, and `QSpinBox` emits a signal (like `currentIndexChanged` or `toggled`) whenever its value changes—**even when your own C++ code changes it programmatically!**

Look at `sync_creality_preset_across_tabs()` (`main_window.cpp:4416–4449`):
```cpp
void MainWindow::sync_creality_preset_across_tabs(int preset_idx) {
    const int idx = std::clamp(preset_idx, 0, kCrealityResinPresetCount - 1);
    const bool blending = (sup_blend_enable_cb_ && sup_blend_enable_cb_->isChecked());
    for (QComboBox* cb : {sup_creality_preset_combo_, est_creality_preset_combo_,
                          str_creality_preset_combo_, cure_creality_preset_combo_}) {
        if (cb && cb->currentIndex() != idx) {
            cb->blockSignals(true);
            cb->setCurrentIndex(idx);
            cb->blockSignals(false);
        }
    }
    ...
    update_support_thickness_estimate();
    update_exposure_estimate();
    update_structural_estimate();
    update_post_cure_estimate();
}
```
**WHY `blockSignals(true)` / `blockSignals(false)`?**
- Suppose Tab 1's combo box fires `sync_creality_preset_across_tabs(7)`.
- Without `blockSignals(true)`, calling `est_creality_preset_combo_->setCurrentIndex(7)` would immediately fire Tab 2's signal, calling `sync_creality_preset_across_tabs(7)` *again*, recalculating all four physics engines redundantly (or causing infinite recursion if values ever differed slightly)!
- By wrapping each programmatic update in `blockSignals(true)` ... `blockSignals(false)`, all four dropdowns stay visually locked in sync, and the four `update_*_estimate()` functions run **exactly once**.
- The exact same pattern is used in `sync_blend_enabled_across_tabs()` (`lines 4451–4474`), which also shows/hides the 3-component blend mixer (`sup_blend_container_`) and disables the single-preset dropdowns while blending is active.

### Live Blend Extraction & 3D World-Matrix Volume/Area Scaling

- **`active_resin_blend()` (`main_window.cpp:4400–4414`):** Reads the three blend rows (`sup_blend1..3`), skipping any row with `0 %`, and adds `+1` to each combo box's index (`cb->currentIndex() + 1`) because the blend dropdowns omit index `0` (`GenericFromResinType`).
- **World-Space Volume & Area Scaling (`main_window.cpp:4501–4503` in `update_post_cure_estimate()`):**
  When the user scales a 3D model in the viewport (e.g., $2\times$ bigger), the raw mesh vertices don't change—only `target->world_matrix()` changes! How do we compute the scaled volume and surface area without re-scanning every triangle?
  ```cpp
  double det3 = std::fabs(static_cast<double>(target->world_matrix().determinant_3x3()));
  double vol_ml = (std::fabs(target->mesh.last_metrics.signed_volume_mm3) * det3) / 1000.0;
  double area_mm2 = target->mesh.last_metrics.surface_area_mm2 * std::cbrt(det3 * det3);
  ```
  - **Linear Algebra Fact:** The determinant of the upper-left $3 \times 3$ transformation matrix (`det3`) equals the **exact volume scale factor** ($s_x \cdot s_y \cdot s_z$)! Dividing $\text{mm}^3$ by `1000.0` converts to $\text{cm}^3 = \text{mL}$.
  - For surface area, scaling uniformly by $s$ scales volume by $s^3 = \text{det3}$ and area by $s^2 = (\text{det3})^{2/3} = \sqrt[3]{\text{det3}^2}$ (`std::cbrt(det3 * det3)`).

---

## 8. How to Modify or Extend This Yourself

Here are four practical modifications you can make right away, with exact files and touchpoints:

### Recipe 1: Add a New Branded Resin Preset (e.g., `ElegooAbsLike3`)
1. **`src/core/slicer_cxdlpv4.hpp` (lines 209–224):** Append `ElegooAbsLike3 = 12` to `enum class CrealityResinPreset` and bump `kCrealityResinPresetCount` from `12` to `13`.
2. **Add its physical profile in all 4 lookup functions:**
   - `get_creality_resin_chemistry_profile()` in `src/core/slicer_cxdlpv4.cpp` (lines 1153–1192) — fill in density, viscosity, `beta`, `Ec`, `Dp`, lift speeds.
   - `get_creality_resin_support_profile()` in `src/core/supports.cpp` (lines 896–935) — fill in `green_tensile_mpa`, `brittleness_index`, base tip/mid diameters.
   - `get_creality_resin_structural_profile()` in `src/core/structural_calc.cpp` (lines 214–253) — fill in datasheet tensile/flexural/compressive MPa, modulus $E$, elongation `%`, HDT °C.
   - `get_creality_resin_cure_profile()` in `src/core/cure_calc.cpp` (lines 118–249) — fill in `base_dose_j_cm2`, `dp_mm`, `yellowing_sensitivity`, `water_cure_compatible`.
3. **`src/ui/main_window.cpp` (lines 1123–1135):** Append `"Elegoo ABS-Like 3.0 (~380 mPa.s)"` to `kCrealityResinItems`. Because all four tabs and all three blend dropdowns build from `kCrealityResinItems` and clamp against `kCrealityResinPresetCount`, the new resin automatically works everywhere—including `%` blends!

### Recipe 2: Add a New UV Cure Station Preset (e.g., `AnycubicWashCurePlus`)
1. **`src/core/cure_calc.hpp` (lines 13–20):** Insert `AnycubicWashCurePlus = 5` before `CustomIrradiance` (renumber `CustomIrradiance = 6`).
2. **`src/core/cure_calc.cpp` (lines 318–340):** Add its irradiance (e.g., `18.5f`) to `get_uv_station_default_irradiance_mw_cm2()` and its display string to `uv_station_preset_name()`.
3. **`src/ui/main_window.cpp`:**
   - Add its label to `cure_station_combo_->addItems(...)` (lines 1644–1651) in the exact same enum order.
   - Update the upper clamp in `on_cure_station_changed()` (line 4106) and `update_post_cure_estimate()` (line 4487) from `5` to `6`.

### Recipe 3: Add a Custom Quick-Mix Button to the Blend Mixer
In **`src/ui/main_window.cpp` (lines 1223–1226)**, add one line using the existing `add_qmix` lambda (indices match 0-based `kCrealityResinItems`: `0 = Std`, `1 = Std+`, `2 = PLA`, `6 = ABS2`, `8 = Fast`, `9 = Tough`, `10 = Flex`):
```cpp
add_qmix("25 Tough/75 Fast", 9, 25, 8, 75, 0, 0);
```
Recompile and you instantly have a 1-click recipe synced across all four Engineering Lab tabs!

### Recipe 4: Tune Safety Factors or Add a 9th Structural Shape
- To change default safety factors for a resin, adjust the last field (`recommended_sf`) in `get_creality_resin_structural_profile()` (`src/core/structural_calc.cpp:214–253`).
- To add a new shape (e.g., `I_Beam`): add it to `enum class StructuralShape` (`structural_calc.hpp:12–21`), add its forward bending/compression/tension/deflection case in `compute_ultimate_loads_n()` (`structural_calc.cpp:22–166`), add its `max_t` limit (lines 500–519) and AVX curve coefficients (lines 645–717), update `structural_shape_name()` (line 342), and append it to `str_shape_combo_` in `main_window.cpp:1493–1502` (updating the clamp at line 4612 from `7` to `8`).
