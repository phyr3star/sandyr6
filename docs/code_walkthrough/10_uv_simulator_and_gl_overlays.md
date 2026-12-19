# 10 — The 3D UV Light Source Simulator & OpenGL 3.3 Overlays

This walkthrough explains the **3D UV 405 nm Light Source Simulator** and its live **OpenGL 3.3 Core** 3D visualization & **QPainter** HUD overlay in **SandyR6 v0.6rc**:

1. `src/core/uv_sim.hpp` (lines 1–64) — Input parameters and per-triangle radiometric simulation result structs
2. `src/core/uv_sim.cpp` (lines 1–285) — Cosine-power spotlight radiometry, 360° turntable pose synthesis, OpenMP + Sandy Bridge AVX 1.0 self-shadow raycasting, area-weighted statistics, and scientific UV heatmap colormapping
3. `src/ui/viewport.hpp` (lines 73–76, 134–135, 198–205) & `src/ui/viewport.cpp` (lines 132–173, 244–255, 360–364, 674–813, 935–1059, 1102–1131) — GLSL heatmap vertex/fragment shaders, interleaved VBO layout, zero-Z-fighting pass skipping, 3D UV emitter/cone/orbit gizmo, and QPainter gradient legend
4. `src/ui/main_window.cpp` (lines 1766–1899, 4105–4118, 4134–4294) — Tab 5 UI controls, quick-position presets, automatic tab overlay activation, and live synchronization with Post-Cure (*DIY 405nm LED Lamp*) and Exposure Time

> **Who this guide is for:** We assume you only know **basic C** (variables, `struct`, pointers, arrays, loops, `if`, functions). Every radiometry equation, C++20 construct, OpenMP pragma, OpenGL 3.3 buffer/shader concept, and Qt drawing step is explained from scratch—**WHAT** it is, **WHY** it is written that way, and **HOW** it works line by line.

---

## 0. Big Picture, Radiometry & OpenGL 3.3 Primer (For C Programmers)

### End-to-End Data Flow

When you adjust the UV lamp's `(X, Y, Z)` position, optical Watts, beam angle, foil bounce, turntable toggle, or self-shadow checkbox in Engineering Lab **Tab 5 (*UV Simulator*)**, data flows through four clean stages in real time:

```text
  [Tab 5 Controls in MainWindow]  (lamp X/Y/Z, Watts, beam deg, foil %, 360° turntable, shadows)
                 │
                 ▼  MainWindow::update_uv_light_simulation()
  ┌──────────────────────────────────────────────────────────────────────────┐
  │  simulate_uv_light_source()  (src/core/uv_sim.cpp)                       │
  │   • Computes cosine-power spotlight peak intensity I0 (mW/sr)            │
  │   • Generates 1 static pose or 8 virtual 360° turntable poses            │
  │   • Transforms lamp position into LOCAL mesh space via inv(world_matrix) │
  │   • OpenMP parallel loop over all triangles:                             │
  │       - Inverse-square law (1/d^2) × spotlight cos^m(α) × Lambert (N·L) │
  │       - AVX 1.0 avx_raycast_mesh() for true self-shadow occlusion        │
  │       - Reflective foil ambient bounce (with build-plate bed shielding)  │
  │   • Area-weighted average, peak, uniformity, shadowed %, RGB heatmap     │
  └──────────────────────────┬───────────────────────────────┬───────────────┘
                             │                               │
              ┌──────────────┘                               └──────────────┐
              ▼                                                             ▼
  [ViewportWidget (OpenGL 3.3 + QPainter)]                 [Engineering Lab Cross-Sync]
   1. Skips base mesh pass (zero Z-fighting!)               • Auto-updates Post-Cure Tab
   2. Interleaved VBO [Pos3|Norm3|Col3]                       when in "DIY 405nm LED Lamp"
   3. kUvHeatVertSrc + kUvHeatFragSrc shaders               • Computes live DIY cure preview
   4. draw_uv_light_gizmo() (orb + cone + orbit)            • One-click push to Post-Cure
   5. QPainter top-right UV gradient legend                   or Exposure Time tabs
```

### Radiometry in Plain English (5 Terms You Need)

3D UV post-curing is governed by **radiometry**—the physics of measuring electromagnetic power hitting a surface:

1. **Optical Power $P$ (Watts or milliwatts, $\text{mW}$):** Total 405 nm UV light energy leaving the LED per second. *(Note: A "20 W" wall-plugged DIY UV LED lamp turns ~65–75% of its electricity into heat, leaving only **5–8 W** of true 405 nm optical UV power!)*
2. **Solid Angle $\Omega$ (Steradians, $\text{sr}$):** The 3D version of an angle in radians. A full circle has $2\pi$ radians; a full 3D sphere around a point has $4\pi$ steradians, and a **hemisphere** (everything in front of a flat LED board) has **$2\pi$ steradians**.
3. **Radiant Intensity $I(\theta)$ ($\text{mW/sr}$):** How much optical power the lamp shoots per unit solid angle at angle $\theta$ away from its center aiming axis. A narrow spotlight focuses the same Watts into a tiny cone, giving a much higher peak $I_0$ than a wide floodlight.
4. **Irradiance $E$ ($\text{mW/cm}^2$):** How much UV power actually **lands** on $1\text{ cm}^2$ of your resin model! This is the exact unit used by Jacobs' Working Curve and Post-Cure dose ($\text{J/cm}^2 = \text{mW/cm}^2 \times \text{seconds} \times 0.001$).
5. **Inverse-Square Law & Lambert's Cosine Law:**
   - Moving a lamp twice as far away ($2d$) spreads the same light over $4\times$ the area, so irradiance drops as **$1/d^2$**.
   - Tilting a surface away from the light spreads the incoming beam across a larger footprint, reducing irradiance by **$\cos(\phi) = \vec{N} \cdot \vec{L}$** (where $\vec{N}$ is the triangle's outward normal and $\vec{L}$ is the unit vector pointing toward the lamp).

### OpenGL 3.3 Core in Plain English (Translated for C Programmers)

If you have never written OpenGL before, think of the GPU as a separate computer with its own fast RAM (**VRAM**) and thousands of tiny math cores:

- **VBO (Vertex Buffer Object, `GLuint vbo`):** Literally a flat C array of `float`s (`float data[N]`) uploaded from CPU RAM into GPU VRAM via `glBufferData()`. OpenGL does **not** care what the floats mean inside the VBO—it's just raw bytes!
- **VAO (Vertex Array Object, `GLuint vao`):** A saved recipe card telling the GPU how to unpack each vertex from the VBO's raw bytes. Using `glVertexAttribPointer(slot, count, GL_FLOAT, GL_FALSE, stride_bytes, offset_bytes)`, you tell the GPU: *"Each vertex is 36 bytes wide (`stride`). Bytes 0..11 are `aPos` (slot 0), bytes 12..23 are `aNormal` (slot 1), and bytes 24..35 are `aColor` (slot 2)."*
- **Vertex Shader (`kUvHeatVertSrc`):** A tiny C-like program (written in GLSL) that the GPU runs **once per triangle corner (vertex)**. Its main job is to multiply each 3D vertex position `aPos` by the `uMVP` (Model-View-Projection) matrix to find its 2D screen position `gl_Position`, and pass world position, normal, and RGB color forward to the next stage.
- **Fragment Shader (`kUvHeatFragSrc`):** A tiny GLSL program that the GPU runs **once per screen pixel** covered by a triangle! It receives smoothly interpolated inputs (`vWorldPos`, `vNormal`, `vColor`) and outputs the final pixel color `FragColor = vec4(r, g, b, alpha)`.
- **Uniforms vs. Attributes:** An **attribute** (`in vec3 aPos`) changes for every vertex (read from the VBO). A **uniform** (`uniform mat4 uMVP`) stays constant for the entire `glDrawArrays()` call (like a global parameter passed to the GPU once per object).
- **Z-Buffer & Z-Fighting:** The GPU keeps a hidden depth image ("Z-buffer") storing how far away the nearest drawn pixel is. If you draw the **same** 3D mesh twice at the exact same coordinates (e.g., once gray, once UV heatmap), tiny floating-point rounding differences make some pixels win from pass 1 and neighboring pixels win from pass 2, creating ugly flickering stripes called **Z-fighting**. We will see how SandyR6 completely eliminates Z-fighting!

---

## 1. Data Structures (`src/core/uv_sim.hpp`, lines 1–64)

### `UvLightSimInput` (lines 12–22)
Every knob on Tab 5 maps directly to one field of this plain struct:
- `lamp_pos_mm` (default `{0.0f, -65.0f, 95.0f}`): 3D world position of the UV LED emitter in millimeters (in front of and above the build plate center).
- `auto_aim_model` (`true`) & `aim_target_mm`: When `true`, the simulator automatically aims the spotlight center at the selected model's world bounding-box center.
- `lamp_optical_watts` (`6.0f` W): True 405 nm optical UV power (clamped `0.2..100.0 W`).
- `beam_half_angle_deg` (`55.0f`°): Half-angle at which the LED beam intensity drops to 50% (a standard 110° LED has a 55° half-angle!).
- `foil_bounce_pct` (`15.0f`%): Diffuse reflective bounce from an aluminum-foil-lined or mirrored curing box (`0..60%`).
- `turntable_360` (`false`) & `turntable_steps` (`8`): Averages irradiance over `4..16` evenly spaced azimuthal rotations around the model's vertical Z-axis.
- `enable_self_shadows` (`true`): Enables per-triangle AVX 1.0 raycasting so arms, overhangs, and walls cast real UV shadows onto the model itself!

### `UvLightSimResult` (lines 24–51)
Stores both the summary statistics and the per-triangle visualization buffers:
- **Ownership & Cache Metadata:** `valid`, `object_id`, `mesh_revision` — lets `ViewportWidget` confirm the heatmap still belongs to the right object and triangle count.
- **Radiometric Metrics ($\text{mW/cm}^2$):**
  - `avg_irradiance_mw_cm2`: Area-weighted mean across the *entire* 3D surface.
  - `lit_avg_irradiance_mw_cm2`: Area-weighted mean across *illuminated* faces receiving $\ge 0.5\text{ mW/cm}^2$.
  - `effective_diy_uv_mw_cm2`: The headline irradiance fed into Post-Cure's *DIY 405nm LED Lamp* preset.
  - `max_irradiance_mw_cm2` (hotspot) & `min_irradiance_mw_cm2` (coldest shadow).
  - `uniformity_pct`: `100 * avg / max` (100% would mean perfectly even illumination everywhere).
  - `shadowed_area_pct`: Percentage of total model surface area receiving `< 1.0 mW/cm²` (under-cured danger zones).
  - `heatmap_scale_max_mw`: Upper anchor of the heatmap color scale (`max(6.0, max_irradiance_mw_cm2)`).
- **Per-Triangle Arrays (length == `mesh.triangle_count()`):**
  - `std::vector<float> tri_irradiance_mw`
  - `std::vector<Vec3> tri_heatmap_rgb` (each `Vec3` holds `{R, G, B}` floats in `[0.0, 1.0]`).

---

## 2. Scientific UV Heatmap Colormap (`src/core/uv_sim.cpp`, lines 14–42)

```cpp
Vec3 uv_irradiance_to_rgb(float mw_cm2, float scale_max_mw) {
    if (mw_cm2 <= 0.15f) {
        return {0.09f, 0.07f, 0.16f}; // Deep shadow indigo
    }
    const float denom = std::max(3.0f, scale_max_mw);
    // Mild sqrt compression makes low-to-mid UV gradients easy to inspect visually
    const float u = std::clamp(std::sqrt(mw_cm2 / denom), 0.0f, 1.0f);

    const Vec3 c0{0.10f, 0.08f, 0.20f}; // Shadow / <0.5 mW
    const Vec3 c1{0.42f, 0.12f, 0.78f}; // 405nm Deep Violet
    const Vec3 c2{0.10f, 0.56f, 0.96f}; // Electric Blue-Cyan
    const Vec3 c3{0.16f, 0.92f, 0.62f}; // Strong Cure Cyan-Emerald
    const Vec3 c4{1.00f, 0.94f, 0.28f}; // Peak Hotspot Yellow

    if (u < 0.25f) return lerp3(c0, c1, u / 0.25f);
    if (u < 0.50f) return lerp3(c1, c2, (u - 0.25f) / 0.25f);
    if (u < 0.78f) return lerp3(c2, c3, (u - 0.50f) / 0.28f);
    return lerp3(c3, c4, (u - 0.78f) / 0.22f);
}
```

### Why Square-Root Compression (`std::sqrt(mw_cm2 / denom)`)?
Suppose a lamp sits close to the top of a figurine: the very top receives a **40 mW/cm²** hotspot, while the sides receive **4 mW/cm²** (good curing) and recessed areas receive **0.8 mW/cm²** (weak curing).
- With a **linear** map (`mw / 40`), 4 mW/cm² sits at `0.10` and 0.8 mW/cm² sits at `0.02`—almost the entire model would look identically dark purple!
- With **`std::sqrt(mw / 40)`**, 4 mW/cm² maps to $\sqrt{0.10} \approx 0.32$ (vivid violet-blue) and 0.8 mW/cm² maps to $\sqrt{0.02} \approx 0.14$ (clearly distinct from deep shadow `0.0`), while the 40 mW/cm² hotspot still hits `1.00` (bright warning yellow)!
- Notice also line 253: `out.heatmap_scale_max_mw = std::max(6.0f, out.max_irradiance_mw_cm2)`. Anchoring the denominator to at least `6.0 mW/cm²` ensures a very weak, far-away lamp stays visually dark violet instead of tricking you with false bright yellow!

---

## 3. The 3D Radiometric & Self-Shadowing Engine (`src/core/uv_sim.cpp`, lines 44–285)

Let's walk through all 6 stages of `simulate_uv_light_source()` step by step.

### Stage 1: World AABB & Auto-Aim Target (lines 54–70)
Loops over every local mesh vertex `(mesh.vx[v], mesh.vy[v], mesh.vz[v])`, transforms it into world space via `world_matrix.transform_point(...)`, and expands `AABB world_box`. If `input.auto_aim_model` is true, `aim_target = world_box.center()`. `out.distance_to_center_mm` records the Euclidean distance from the lamp to the model center.

### Stage 2: Cosine-Power Radiometric Spotlight Conservation (lines 71–83)

How do real LED datasheets model directional emitters? With a **cosine-power distribution** over the forward hemisphere ($\theta \in [0, \pi/2]$):

$$I(\theta) = I_0 \cos^m(\theta)$$

Two mathematical problems must be solved so the simulator **conserves real optical Watts**:

1. **Find the focus exponent $m$ (`beam_exp_m`, line 76) from the beam half-angle $\theta_{1/2}$:**
   By definition, at the half-angle $\theta_{1/2}$, intensity has dropped to half its peak ($I(\theta_{1/2}) = 0.5 I_0$):
   $$\cos^m(\theta_{1/2}) = 0.5 \quad\Longrightarrow\quad m \ln(\cos \theta_{1/2}) = \ln(0.5) \quad\Longrightarrow\quad m = \frac{\ln(0.5)}{\ln(\cos \theta_{1/2})}$$
   - Check with numbers: For a wide 60° half-angle ($\cos 60^\circ = 0.5$), $m = \frac{\ln 0.5}{\ln 0.5} = 1.0$ (classic Lambertian LED!). For a tight 20° spotlight ($\cos 20^\circ \approx 0.9397$), $m \approx 11.1$ (sharp focused beam!). Clamped to `[0.5, 40.0]`.

2. **Find peak on-axis intensity $I_0$ (`i0_mw_sr`, line 77) so total hemispherical power equals $P_{\text{mW}}$:**
   Integrating $I(\theta) = I_0 \cos^m(\theta)$ over the forward hemisphere ($2\pi$ around azimuth $\phi$, and $\sin\theta\, d\theta$ over polar angle $\theta \in [0, \pi/2]$):
   $$P_{\text{mW}} = \int_0^{2\pi} \!\! d\phi \int_0^{\pi/2} I_0 \cos^m(\theta)\sin(\theta)\, d\theta = 2\pi I_0 \left[-\frac{\cos^{m+1}(\theta)}{m+1}\right]_0^{\pi/2} = \frac{2\pi I_0}{m + 1}$$
   Solving for $I_0$ gives line 77 verbatim:
   ```cpp
   const float i0_mw_sr = ((beam_exp_m + 1.0f) * power_mw) / (2.0f * kPi);
   ```
   **Why this is awesome:** Narrowing the beam angle automatically boosts `i0_mw_sr` proportionally to `(m + 1)`, so energy is physically conserved—narrow beams create brighter hotspots at the center and darker edges, just like a real UV flashlight!

3. **Ambient Chamber Reference Irradiance (lines 80–82):**
   Converts distance from `mm` to `cm` (`center_d_cm = max(1.0f, distance_to_center_mm * 0.1f)`) and computes `ref_center_mw = i0_mw_sr / (center_d_cm * center_d_cm)` to scale diffuse aluminum-foil chamber reflections.

### Stage 3: Virtual Lamp Poses, 360° Turntable & World-to-Local Inversion (lines 84–115)

```cpp
const int n_steps = input.turntable_360 ? std::clamp(input.turntable_steps, 4, 16) : 1;
bool inv_ok = false;
const Mat4 inv_world = world_matrix.inverted(&inv_ok);
const bool do_shadows = input.enable_self_shadows && inv_ok && (nt <= 65000);
const bool high_poly_shadow = (nt > 12000);
```

Look closely at **two clever engineering optimizations** here:

1. **Spinning the Lamp Instead of Spinning the Mesh (lines 99–115):**
   Physically, a turntable rotates the 3D model $360^\circ$ around its vertical Z-axis while the UV lamp stays fixed. Mathematically, keeping the model fixed and orbiting the lamp around `model_center` at angles $\theta_s = \frac{2\pi s}{N}$ (`x' = x*cos - y*sin`, `y' = x*sin + y*cos`, `z' = z`) produces **100% identical radiometry and shadows**, without ever modifying or copying the mesh!
2. **World-to-Local Inverse Transform for AVX Raycasting (line 113):**
   `avx_raycast_mesh()` (covered in Chapter 01) traces rays directly against the mesh's untouched local-space Structure-of-Arrays buffers (`mesh.vx`, `mesh.vy`, `mesh.vz`). Instead of allocating and transforming 50,000 triangles into world space for shadow raycasting, line 113 transforms the **single lamp position** into local mesh space once per pose: `Vec3 lp = inv_world.transform_point(wp);`!
3. **Interactive Latency Guards (lines 93–95):**
   Because self-shadowing traces rays against all $N_t$ triangles ($O(N_t^2)$ brute-force AVX), `do_shadows` disables itself above `65,000` triangles, and for dense meshes (`nt > 12,000`) `high_poly_shadow` traces shadows on every even turntable step (`s % 2 == 0`) to keep slider dragging snappy on Sandy Bridge laptops.

### Stage 4: OpenMP Parallel Per-Triangle Irradiance & AVX Self-Shadows (lines 117–209)

```cpp
#ifdef SANDYR6_HAS_OPENMP
#pragma omp parallel for schedule(dynamic, 64) if(nt >= 1024)
#endif
for (std::size_t t = 0; t < nt; ++t) { ... }
```

- **OpenMP for C Programmers:** `#pragma omp parallel for` automatically splits the `for` loop across all CPU cores (e.g., 4–8 threads on a Sandy Bridge Core i7).
  - Why `schedule(dynamic, 64)` instead of static splitting? Because back-facing triangles skip raycasting at line 171 (`if (ndotl <= 0.005f) continue;`) and finish in nanoseconds, whereas front-facing triangles invoke `avx_raycast_mesh()`. Dynamic 64-triangle chunks hand new work to whichever core finishes early so no core sits idle!
  - Why `if(nt >= 1024)`? For tiny primitives (like a 12-triangle cube), thread launch overhead would exceed the math cost, so small meshes run single-threaded.
  - Why is it thread-safe without mutex locks? Because every thread writes exclusively to its own index `t` in `tri_areas[t]` and `out.tri_irradiance_mw[t]`, while reading only `const` mesh and `poses` arrays!

Inside the loop for triangle `t`:
1. **World Triangle Area, Unit Normal & Centroid (lines 138–155):**
   - Cross product `wn_raw = (wb - wa).cross(wc - wa)` has length equal to $2 \times \text{Area}$.
   - So `area_mm2 = 0.5f * wn_raw.length()` and `wn = wn_raw / (2.0f * area_mm2)`—reusing the length we already computed without a second `sqrt()`! Degenerate slivers (`area_mm2 < 1e-8f`) get `0.0f` and skip.
   - Centroid `wc_pt = (wa + wb + wc) / 3.0f` is the center point of triangle `t` where irradiance is sampled.
2. **Direct Spotlight & Back-Face Culling (lines 163–176):**
   - `l_dir = (pose.world_pos - wc_pt) / dist_mm`: unit vector from triangle toward lamp.
   - `ndotl = wn.dot(l_dir)`: Lambert's cosine factor. If `<= 0.005f`, the triangle faces *away* from the lamp and gets zero direct light.
   - `cos_alpha = (-l_dir).dot(pose.world_aim_dir)`: cosine of the angle between the lamp's optical axis and the ray pointing from lamp to triangle (`-l_dir`). If `<= 0.01f`, the triangle is behind the emitter.
3. **Self-Shadow Occlusion Ray & Shadow-Acne Prevention (lines 178–194):**
   ```cpp
   Ray shadow_ray;
   shadow_ray.origin = lc_pt + ln * 0.06f;
   shadow_ray.dir = l_vec / l_dist;
   RaycastHit hit = avx_raycast_mesh(
       mesh.vx.data(), mesh.vy.data(), mesh.vz.data(),
       mesh.i0.data(), mesh.i1.data(), mesh.i2.data(),
       nt, shadow_ray, l_dist - 0.12f);
   if (hit.hit && hit.triangle_index != static_cast<uint32_t>(t)) {
       occluded = true;
   }
   ```
   **Why the `+ ln * 0.06f` offset and `l_dist - 0.12f` max distance?**
   In 3D raytracing, launching a shadow ray directly from a triangle's mathematical surface `lc_pt` often causes floating-point precision noise to hit the triangle itself (a notorious artifact called **shadow acne**). Nudging the origin **0.06 mm outward** along the local normal `ln`, double-checking `hit.triangle_index != t`, and stopping the ray `0.12 mm` short of the lamp eliminates false self-hits completely!
4. **Radiometric Direct Irradiance (lines 196–201):**
   ```cpp
   const float d_cm = std::max(0.8f, dist_mm * 0.1f);
   const float angular = std::pow(cos_alpha, beam_exp_m);
   const float direct_mw = (i0_mw_sr * angular / (d_cm * d_cm)) * ndotl;
   irr_sum += direct_mw;
   ```
   Combines all three radiometric laws in one crisp line: $E = \frac{I_0 \cos^m(\alpha)}{d_{\text{cm}}^2} (\vec{N}\cdot\vec{L})$.
5. **Foil Chamber Diffuse Bounce & Build-Plate Shielding (lines 204–208):**
   ```cpp
   const float bed_shield = (wc_pt.z < 0.35f && wn.z < -0.5f) ? 0.15f : 1.0f;
   const float bounce_mw = ref_center_mw * bounce_frac * (0.35f + 0.45f * (0.5f + 0.5f * wn.z)) * bed_shield;
   out.tri_irradiance_mw[t] = irr_sum * inv_steps + bounce_mw;
   ```
   - `0.5f + 0.5f * wn.z` remaps the vertical normal component `wn.z` from `[-1, +1]` to `[0, 1]`, giving upper/side faces slightly stronger foil reflection (`0.80x`) than undersides (`0.35x`).
   - Any flat underside resting right on the turntable/plate (`wc_pt.z < 0.35 mm` and facing down `wn.z < -0.5`) is shielded down to `15%` bounce (`bed_shield = 0.15f`)—accurately showing why you must flip parts to cure their bottom!

### Stage 5: Area-Weighted Radiometric Aggregation (lines 211–256)

**Why area-weighting is essential:** In an STL mesh, a flat base might be made of 2 huge triangles (500 mm² each), while a tiny rounded rivet might contain 200 microscopic triangles (0.1 mm² each). Averaging per-triangle without weighting by `area` would let the tiny rivet dominate the average!

Instead, lines 212–237 accumulate `weighted_irr += area * irr` in `double` precision (avoiding float32 summation drift over tens of thousands of triangles) and divide by `total_area_mm2`:
- `total_surface_area_cm2 = total_area_mm2 * 0.01` ($1\text{ cm}^2 = 100\text{ mm}^2$).
- `lit_avg_irradiance_mw_cm2`: Area-weighted mean of all faces receiving $\ge 0.5\text{ mW/cm}^2$.
- `shadowed_area_pct`: Area percentage receiving `< 1.0 mW/cm²`.
- **`effective_diy_uv_mw_cm2` (lines 247–250):**
  - When **Turntable 360°** is ON: `0.75 * avg + 0.25 * lit_avg` (the whole perimeter rotates through the beam).
  - When **Static Lamp** is ON: `0.40 * avg + 0.60 * lit_avg` (weights the lit face more heavily because the Post-Cure tab's `ManualFlipNoTurntable` mode assumes you flip the model during curing!).
- Lines 254–256 populate `out.tri_heatmap_rgb[t]` using `uv_irradiance_to_rgb()`.

### Stage 6: Actionable Placement Advice (lines 258–283)
Checks three real-world curing hazards:
- **Hotspot Warning (`max > 38.0 mW/cm²`):** Risk of rapid yellowing & thermal warping → suggests backing lamp up to `90–140 mm`.
- **Shadowing Warning (`>= 35%` static or `>= 20%` turntable):** Suggests enabling Turntable 360° or flipping upside-down halfway.
- **Weak UV (`effective < 2.0 mW/cm²`):** Suggests moving lamp closer or lining the curing box with aluminum foil (`+20–35%` bounce).

---

## 4. OpenGL 3.3 Core UV Heatmap Shaders & Interleaved VBO

**Files:** `src/ui/viewport.hpp` (lines 73–76, 134–135, 198–205) and `src/ui/viewport.cpp` (lines 132–173, 244–255, 360–364, 674–727, 935–1040)

### 4.1 The UV Heatmap Shaders (`viewport.cpp`, lines 132–173)

Compiled once during `ViewportWidget::setup_shaders()` (`lines 360–363`) into `uv_mesh_shader_`:

#### Vertex Shader: `kUvHeatVertSrc` (lines 132–153)
```glsl
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec3 aColor;

uniform mat4 uMVP;
uniform mat4 uModel;
uniform mat3 uNormalMat;

out vec3 vWorldPos;
out vec3 vNormal;
out vec3 vColor;

void main() {
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorldPos = wp.xyz;
    vNormal = normalize(uNormalMat * aNormal);
    vColor = aColor;
    gl_Position = uMVP * vec4(aPos, 1.0);
}
```
- **`layout(location = 0/1/2)`:** Connects directly to `glVertexAttribPointer(0, ...)`, `(1, ...)`, and `(2, ...)` in our VAO.
- **Why `uNormalMat` instead of just multiplying normals by `uModel`?**
  If the user scales a sphere non-uniformly (e.g., $2\times$ wider in X, $1\times$ in Z), multiplying surface normals directly by `uModel` tilts them the *wrong* way so they are no longer perpendicular to the triangles! Linear algebra shows normals must be transformed by the **inverse-transpose** of the upper-left $3 \times 3$ model matrix (`model.inverted().transposed()`, computed at lines 1021–1026).

#### Fragment Shader: `kUvHeatFragSrc` (lines 155–173)
```glsl
#version 330 core
in vec3 vWorldPos;
in vec3 vNormal;
in vec3 vColor;

uniform vec3 uCamPos;
out vec4 FragColor;

void main() {
    vec3 N = normalize(vNormal);
    if (!gl_FrontFacing) N = -N;
    vec3 V = normalize(uCamPos - vWorldPos);
    vec3 keyDir = normalize(vec3(0.45, -0.35, 0.82));
    float diff = 0.72 + 0.28 * max(dot(N, keyDir), 0.0);
    float rim  = pow(1.0 - max(dot(N, V), 0.0), 3.0) * 0.14;
    FragColor = vec4(vColor * diff + vec3(0.45, 0.30, 0.85) * rim, 1.0);
}
```
Look at the deliberate visual design choices here:
1. **`if (!gl_FrontFacing) N = -N;`:** Built-in OpenGL variable `gl_FrontFacing` is `false` when looking at the back side of an open or hollowed shell. Flipping `N` guarantees inside walls still shade cleanly instead of turning pitch black!
2. **Why `diff = 0.72 + 0.28 * max(dot(N, keyDir), 0.0)`?**
   If we used full dramatic lighting (`0.0` to `1.0`), a bright yellow UV hotspot on the camera-shadowed side of a model would turn dark brown and lie about the irradiance! Keeping ambient lighting high (`0.72`) with only `28%` directional shading preserves **scientific color accuracy** against the legend while still letting your eyes read 3D curvature and edges.
3. **405 nm Violet Fresnel Rim Glow (`rim`):**
   `dot(N, V)` is `1.0` where the surface faces the camera directly and `0.0` along the silhouette grazing edge. Raising `1.0 - dot(N, V)` to the 3rd power (`pow(..., 3.0)`) creates a subtle `14%` violet outline (`vec3(0.45, 0.30, 0.85)`) along silhouettes so even deep-shadowed dark-indigo surfaces remain crisp against the dark viewport background!

### 4.2 Interleaved VBO Upload (`ensure_uv_heatmap_uploaded`, lines 674–727)

When `set_uv_sim_overlay()` is called (`lines 244–249`), it sets `uv_heat_dirty_ = true` and requests a repaint via `update()`. On the next `paintGL()`, `ensure_uv_heatmap_uploaded()` packs every triangle's 3 corners into one contiguous `std::vector<float> interleaved(nt * 27)`:

```text
  Memory layout of ONE vertex (9 floats = 36 bytes = STRIDE):
  ┌────────────┬────────────┬────────────┬────────────┬────────────┬────────────┬──────────┬──────────┬──────────┐
  │  float[0]  │  float[1]  │  float[2]  │  float[3]  │  float[4]  │  float[5]  │ float[6] │ float[7] │ float[8] │
  │   Pos.x    │   Pos.y    │   Pos.z    │  Norm.x    │  Norm.y    │  Norm.z    │  Col.r   │  Col.g   │  Col.b   │
  └────────────┴────────────┴────────────┴────────────┴────────────┴────────────┴──────────┴──────────┴──────────┘
  ▲                                      ▲                                      ▲
  Byte offset = 0 (nullptr)              Byte offset = 3*sizeof(float) = 12     Byte offset = 6*sizeof(float) = 24
  Attribute slot 0 (aPos)                Attribute slot 1 (aNormal)             Attribute slot 2 (aColor)

  Each triangle = 3 vertices × 9 floats = 27 floats (108 bytes).
```

**Why "interleaved" (`Pos|Norm|Col` per vertex) instead of 3 separate arrays?**
Because the GPU fetches one vertex's position, normal, and color from a **single contiguous 36-byte cache line**! And because `uv_sim_` assigns one flat irradiance color `uv_sim_.tri_heatmap_rgb[t]` and one face normal `(fnx, fny, fnz)` per triangle `t`, expanding indexed triangles into `nt * 3` non-indexed vertices gives razor-sharp per-triangle shadow boundaries with zero color bleeding across edges.

Look at the exact VBO upload & attribute binding (lines 713–723):
```cpp
glBindVertexArray(uv_heat_buf_.vao);
glBindBuffer(GL_ARRAY_BUFFER, uv_heat_buf_.vbo);
glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(interleaved.size() * sizeof(float)),
             interleaved.data(), GL_DYNAMIC_DRAW);
glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 9 * sizeof(float), nullptr);
glEnableVertexAttribArray(0);
glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 9 * sizeof(float), reinterpret_cast<void*>(3 * sizeof(float)));
glEnableVertexAttribArray(1);
glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, 9 * sizeof(float), reinterpret_cast<void*>(6 * sizeof(float)));
glEnableVertexAttribArray(2);
glBindVertexArray(0);
```
- **`GL_DYNAMIC_DRAW`:** Hints to the OpenGL driver that this buffer's contents will be re-uploaded frequently as the user drags UV X/Y/Z sliders (unlike the static build-plate grid which uses `GL_STATIC_DRAW`).
- **GPU Cleanup (`~ViewportWidget()`, lines 201–219):** When the window closes, `makeCurrent()` activates the OpenGL context so `glDeleteBuffers(1, &uv_heat_buf_.vbo)`, `glDeleteVertexArrays(1, &uv_heat_buf_.vao)`, and `uv_mesh_shader_.reset()` cleanly free all VRAM without leaking driver handles.

### 4.3 Preventing Z-Fighting: Comparing Two Techniques in `paintGL()` (lines 932–1040)

In `ViewportWidget::paintGL()`, you can see **both** classic OpenGL anti-Z-fighting strategies right next to each other:

1. **Strategy A — `glPolygonOffset` (used by `WireframeOverlay`, lines 983–1001):**
   When drawing wireframe lines *on top of* filled gray triangles of the same mesh, lines 984–985 call `glEnable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(1.0f, 1.0f);` during the filled pass. That pushes filled triangles slightly deeper into the Z-buffer so the wireframe pass drawn second never flickers through them.
2. **Strategy B — Skipping the Base Mesh Pass Completely (used by UV Heatmap, lines 935–940 & 1012–1040):**
   ```cpp
   const bool render_as_uv_heat = uv_overlay_enabled_ && uv_sim_.valid &&
                                  obj.id == uv_sim_.object_id &&
                                  uv_sim_.tri_heatmap_rgb.size() == obj.mesh.triangle_count() &&
                                  shading_mode_ != ShadingMode::Wireframe;
   if (render_as_uv_heat) continue;
   ```
   **Why skipping the base pass is even better than `glPolygonOffset` here:**
   - The UV heatmap completely replaces the object's solid shading—there is zero reason to draw the gray mesh underneath it first!
   - Skipping the base pass guarantees **0% Z-fighting at every zoom level** (even extreme close-ups or far-away views where `glPolygonOffset` can occasionally break down), **AND** cuts GPU vertex/fragment work in half for the simulated model!
   - All *other* objects in the scene (such as support pillars or secondary models) still draw normally in the base pass, while the simulated object draws in the dedicated `uv_mesh_shader_` pass right afterward (lines 1013–1040).

---

## 5. The 3D UV Emitter, Beam Cone & Turntable Gizmo

**File:** `src/ui/viewport.cpp` (`ViewportWidget::draw_uv_light_gizmo`, lines 729–813)

To make the invisible 3D lamp coordinates `(X, Y, Z)` instantly intuitive in the viewport, `draw_uv_light_gizmo()` draws a crisp 3D wireframe light rig using the shared `dyn_line_buf_` (interleaved `6 floats/vertex`: `Pos3 + Col3`) and `line_shader_`:

### Step 1: Building a Gimbal-Lock-Safe Orthonormal Basis (lines 732–741)
To draw a circular spotlight cone perpendicular to the aiming ray `dir = normalize(aim - lamp)`, we need two perpendicular unit vectors `right` and `up`:
```cpp
Vec3 up_ref = (std::fabs(dir.z) < 0.92f) ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{1.0f, 0.0f, 0.0f};
Vec3 right = dir.cross(up_ref).normalized();
Vec3 up    = right.cross(dir).normalized();
```
**Why check `std::fabs(dir.z) < 0.92f`?**
The cross product of two parallel vectors is `{0, 0, 0}`! If the user places the UV lamp directly overhead (`Top (0, 0, 120)`), `dir` is `{0, 0, -1}`, which is parallel to world-up `{0, 0, 1}`. Swapping `up_ref` to `{1, 0, 0}` whenever `|dir.z| >= 0.92` prevents division-by-zero collapse (gimbal lock) so the spotlight cone circle stays perfectly round directly overhead!

### Step 2: The Four 3D Gizmo Primitives (lines 748–800)

Every line segment is pushed into `std::vector<float> lines` via `push_line(lines, a, b, color)` (which appends 12 floats = 2 vertices × 6 floats):

1. **Glowing 405 nm UV Emitter Orb (lines 749–762):**
   - Radius scales smoothly with camera distance: `r = std::clamp(distance_ * 0.032f, 3.5f, 9.0f)` so the orb never looks microscopic when zoomed out or huge when zoomed in.
   - Draws **3 orthogonal 24-segment circles** (XY, XZ, YZ planes) in violet `uv_ring {0.62, 0.30, 1.00}` plus a 3-axis glowing star in `uv_core {0.85, 0.65, 1.00}`.
2. **Center Aim Beam & Spotlight Cone (lines 764–779):**
   - Draws the center beam line from `lamp` to `aim`.
   - Cone length `cone_len = clamp(dist * 0.78, 12, 160)` and cone base radius `cone_rad = min(cone_len * tan(clamp(beam_half_angle_deg, 12, 75) * kDegToRad), 110)` visually match the exact spotlight angle!
   - Draws a 24-segment base ring (`cone_center + right*(cone_rad*cos) + up*(cone_rad*sin)`) in electric cyan `uv_cone {0.34, 0.72, 1.00}` and connects **8 radial struts** (`if (i % 3 == 0)`) from the `lamp` apex to the ring.
3. **Vertical Drop-Line to `Z = 0` Build Plate + Floor Crosshair (lines 781–785):**
   - Draws a muted purple plumb-line from `(lamp.x, lamp.y, lamp.z)` straight down to `(lamp.x, lamp.y, 0.0)` with a 10 mm `+` crosshair on the build plate—giving your brain immediate 3D depth perception of where the lamp floats in space!
4. **Dashed 360° Turntable Orbit Ring (lines 787–800):**
   - Active only when `uv_sim_.turntable_360` is true and horizontal radius `orb_r = hypot(lamp.x - aim.x, lamp.y - aim.y) > 2.0f`.
   - Notice the loop step **`for (int i = 0; i < 36; i += 2)`**: drawing segment `(i -> i+1)` and skipping `(i+1 -> i+2)` produces a clean **18-dash emerald circle** `{0.26, 0.90, 0.72}` at height `lamp.z` showing the lamp's virtual 360° orbit path!

### Step 3: Drawing `GL_LINES` (lines 802–812)
Binds `line_shader_`, uploads `uVP` (View × Projection matrix), streams `lines` into `dyn_line_buf_.vbo`, sets `glLineWidth(1.5f)`, and issues `glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(lines.size() / 6))` (dividing float count by 6 floats per vertex).

---

## 6. The 2D QPainter UV Legend HUD (`src/ui/viewport.cpp`, lines 1062–1143)

After all 3D OpenGL passes finish inside `paintGL()`, Qt's `QOpenGLWidget` lets you open a standard 2D `QPainter p(this)` directly on top of the 3D framebuffer!

When `uv_overlay_enabled_ && uv_sim_.valid` (lines 1102–1131):
1. **Card Geometry (`lines 1103–1108`):** Anchors a semi-transparent dark-violet card (`248 × 54 px`) in the top-right corner (`x = width() - 248 - 12`, `y = 10`) with a crisp violet 1 px border (`QColor(135, 110, 235)`).
2. **Live Status Header (`lines 1109–1115`):** Renders `UV 405nm @ (X, Y, Z) mm | Eff E mW/cm²` using `uv_sim_.lamp_pos_mm` and `uv_sim_.effective_diy_uv_mw_cm2`.
3. **Matching 5-Stop `QLinearGradient` Bar (`lines 1117–1124`):**
   ```cpp
   QLinearGradient grad(bar.left(), bar.top(), bar.right(), bar.top());
   grad.setColorAt(0.00, QColor(24, 18, 42));    // Matches c0 {0.10, 0.08, 0.20}
   grad.setColorAt(0.25, QColor(108, 30, 198));  // Matches c1 {0.42, 0.12, 0.78}
   grad.setColorAt(0.50, QColor(26, 144, 245));  // Matches c2 {0.10, 0.56, 0.96}
   grad.setColorAt(0.78, QColor(42, 235, 158));  // Matches c3 {0.16, 0.92, 0.62}
   grad.setColorAt(1.00, QColor(255, 240, 72));  // Matches c4 {1.00, 0.94, 0.28}
   ```
   Notice that the stop positions (`0.00, 0.25, 0.50, 0.78, 1.00`) and RGB values match `uv_irradiance_to_rgb()` in `uv_sim.cpp`!
4. **Scale Labels (`lines 1125–1130`):** Prints `"0 (Shadow)"`, midpoint `heatmap_scale_max_mw * 0.5f`, and peak `heatmap_scale_max_mw` (`mW`) directly beneath the bar, then closes the painter with `p.end()`.

---

## 7. Live UI Wiring & Cross-Lab Integration (`src/ui/main_window.cpp`)

**File:** `src/ui/main_window.cpp` (lines 1766–1899, 4105–4118, 4134–4294)

1. **Auto-Enable 3D Overlay When Clicking Tab 5 (`lines 1890–1898`):**
   When `eng_lab_tabs_->currentChanged` fires with `idx == 4` (*UV Simulator*), it automatically checks `uv_overlay_cb_` (which runs `update_uv_light_simulation()` and lights up the 3D heatmap & gizmo immediately!).
2. **Quick-Position Preset Buttons (`lines 1791–1806`):**
   The `add_uv_pos_btn` lambda updates all three X/Y/Z spinboxes with `blockSignals(true/false)` so changing all 3 coordinates triggers **only one** AVX raycast simulation instead of three! Built-in presets:
   - `Top (0,0,120)`: `(0, 0, 120)` mm
   - `Front 45°`: `(0, -75, 85)` mm
   - `Side Close`: `(55, 0, 45)` mm
   - `Box Corner`: `(65, -65, 95)` mm
3. **Bi-Directional Live Link With Post-Cure (*DIY 405nm LED Lamp*):**
   - **Forward sync (`update_uv_light_simulation()`, lines 4169–4176):** Whenever `uv_live_diy_sync_cb_` is checked AND Tab 4 (*Post-Cure*) is set to `UvCureStationPreset::DiyUvLampStrip` (index 3), moving the 3D UV lamp immediately updates `cure_uv_mw_spin_` (with `blockSignals`) and recalculates Tab 4's cure timer!
   - **Reverse sync (`on_cure_station_changed()`, lines 4109–4112):** If you already ran a UV simulation and later switch Tab 4's dropdown to *DIY 405nm LED Lamp*, it automatically pulls `last_uv_sim_.effective_diy_uv_mw_cm2` instead of the generic `4.5 mW/cm²` fallback!
   - **Instant DIY Preview (`lines 4179–4200`):** Even while staying on Tab 5, `update_uv_light_simulation()` builds a `PostCureInput` using the active resin/blend + simulated irradiance and calls `estimate_post_cure_time()` so Tab 5's headline displays `Est. DIY Cure: M:SS` live as you move the lamp!
4. **One-Click Sync Buttons:**
   - `on_uv_sync_to_post_cure_diy()` (`lines 4256–4282`): Switches Tab 4 to `DiyUvLampStrip`, transfers `effective_diy_uv_mw_cm2`, sets `CureMethod` to `DryAirTurntable` or `ManualFlipNoTurntable` matching `turntable_360`, updates Post-Cure, and jumps to Tab 4 (`setCurrentIndex(3)`).
   - `on_uv_push_to_exposure()` (`lines 4284–4294`): Clamps simulated irradiance to `[1.0, 20.0] mW/cm²`, pushes it into Tab 2's `est_uv_mw_spin_`, recalculates Jacobs' Working Curve, and jumps to Tab 2 (`setCurrentIndex(1)`).

---

## 8. How to Modify or Extend This Yourself

### Recipe 1: Change the UV Heatmap Colormap (e.g., to Thermal Inferno)
Because the 3D mesh colors and the 2D HUD legend bar are defined in two places, always update **both** so the legend stays truthful:
1. **`src/core/uv_sim.cpp` (`uv_irradiance_to_rgb()`, lines 32–36):** Replace `c0..c4` with your new RGB floats (`0.0f..1.0f`):
   ```cpp
   const Vec3 c0{0.05f, 0.03f, 0.14f}; // Cold shadow
   const Vec3 c1{0.47f, 0.11f, 0.43f}; // Deep magenta
   const Vec3 c2{0.83f, 0.28f, 0.26f}; // Warm crimson
   const Vec3 c3{0.98f, 0.61f, 0.04f}; // Bright orange
   const Vec3 c4{0.99f, 0.99f, 0.64f}; // White-hot peak
   ```
2. **`src/ui/viewport.cpp` (`paintGL()`, lines 1119–1123):** Multiply each RGB float by `255` and update the matching `grad.setColorAt(...)` stops (`0.00, 0.25, 0.50, 0.78, 1.00`).

### Recipe 2: Add a New Quick-Position UV Lamp Preset Button
In **`src/ui/main_window.cpp` (lines 1803–1806)**, append one line using `add_uv_pos_btn`:
```cpp
add_uv_pos_btn("Low Angle", 0.0, -90.0, 35.0);
```

### Recipe 3: Raise the Self-Shadow Triangle Cap or Turntable Resolution
- **Higher shadow mesh cap:** In `src/core/uv_sim.cpp` line 93, raise `nt <= 65000` (e.g., to `150000` on fast multi-core CPUs) or raise `high_poly_shadow = (nt > 12000)` on line 95 if you want full-step shadows on dense sculpts.
- **Smoother 360° turntable averaging:** In `src/core/uv_sim.hpp` line 20, change `int turntable_steps = 8;` to `12` or `16` (clamped at `[4, 16]` on `uv_sim.cpp:85`).

### Recipe 4: Simulate a Dual-Lamp UV Curing Chamber (Two Opposing LED Strips)
Because `simulate_uv_light_source()` already loops over a `std::vector<LampPose> poses` (`uv_sim.cpp:97–115`), adding a second lamp on the opposite side of the model only takes ~8 lines right after line 115:
1. Mirror `rel_base` (e.g., `Vec3 rel2{-rel_base.x, -rel_base.y, rel_base.z}`), compute its world position `wp2 = model_center + rel2`, aim vector `dir2 = (target_s - wp2).normalized()`, and local position `lp2 = inv_world.transform_point(wp2)`.
2. Push `{wp2, dir2, lp2}` into `poses` alongside the first lamp's poses—and keep `inv_steps = 1.0f / n_steps` (not `1.0f / poses.size()`) so the two lamps' irradiances **add together** physically!
