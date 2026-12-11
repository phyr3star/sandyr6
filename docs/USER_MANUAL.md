# STL-CLO v0.4 — Complete User Manual

**STL-CLO** is a native C++20 3D CAD modeler, mesh sculptor, Chitubox-style resin support generator, print estimator, and **Creality Halot R6 (`.cxdlpv4`)** slicer engineered for lightweight speed and deterministic precision on Linux (**Manjaro / Wayfire Wayland**, Intel Core i5-2520M AVX 1.0, 10 GB DDR3 RAM) with a detached native **Android ARM64 NEON** companion app for the **vivo V60 Lite 5G**.

---

## Table of Contents
1. [System Requirements & Target Hardware](#1-system-requirements--target-hardware)
2. [Building, Launching & CLI Mode](#2-building-launching--cli-mode)
3. [Workspace Overview](#3-workspace-overview)
4. [Viewport Navigation & Display Modes](#4-viewport-navigation--display-modes)
5. [Selection & Multi-Selection](#5-selection--multi-selection)
6. [Creating Primitives & Exact Millimeter Sizing](#6-creating-primitives--exact-millimeter-sizing)
7. [Transforms, Gizmos & Snapping](#7-transforms-gizmos--snapping)
8. [Clipboard, Duplicate & Auto Copy (Fill Build Plate)](#8-clipboard-duplicate--auto-copy-fill-build-plate)
9. [Importing & Exporting STL and Blender OBJ Files](#9-importing--exporting-stl-and-blender-obj-files)
10. [Morph Tools, Mesh Modifiers & Boolean CSG](#10-morph-tools-mesh-modifiers--boolean-csg)
11. [Chitubox-Style Resin Supports (Auto & Manual)](#11-chitubox-style-resin-supports-auto--manual)
12. [Print Time & Resin Estimator](#12-print-time--resin-estimator)
13. [Creality Halot R6 Slicer (`.cxdlpv4`)](#13-creality-halot-r6-slicer-cxdlpv4)
14. [3D Print Diagnostics, Repair & 10 GB RAM Budget](#14-3d-print-diagnostics-repair--10-gb-ram-budget)
15. [Android Companion App (vivo V60 Lite 5G)](#15-android-companion-app-vivo-v60-lite-5g)
16. [Complete Keyboard & Mouse Shortcut Reference](#16-complete-keyboard--mouse-shortcut-reference)
17. [Troubleshooting & FAQ](#17-troubleshooting--faq)

---

## 1. System Requirements & Target Hardware

### Desktop Edition (`stl-clo`)
- **Operating System**: Linux (tested on **Manjaro Linux** under **Wayfire** Wayland compositor; automatic fallback to X11/XCB via `QT_QPA_PLATFORM=wayland;xcb`).
- **CPU**: Any x86-64 CPU with **Intel AVX 1.0 + SSE4.2 + POPCNT** — specifically tuned for **Intel Core i5-2520M (Sandy Bridge)** with zero AVX2/FMA instructions (`-march=sandybridge -mavx -msse4.2 -mpopcnt -mno-avx2 -mno-fma`).
- **GPU**: OpenGL **3.3 Core Profile** (GLSL 3.30), tuned for **Intel HD Graphics 3000** (strict `1.0f` core line widths, lightweight VBOs).
- **RAM**: Designed for a **10 GB DDR3** unified memory ceiling with live `/proc/meminfo` monitoring and RAM-capped Undo/Redo snapshots.
- **Dependencies**: Qt 6 (`Widgets`, `OpenGL`, `OpenGLWidgets`), OpenMP, CMake 3.20+, Ninja/GCC C++20.

### Android Edition (`stl-clo-v0.4-arm64-v8a.apk`)
- **Device Target**: **vivo V60 Lite 5G** (MediaTek Dimensity 7360-Turbo octa-core, ARMv8.2-A `arm64-v8a` with NEON + FMA + FP16 + DotProd + hardware CRC32, ARM Mali-G615 MC2 OpenGL ES 3.2, Android 15 with 16 KB ELF page alignment).
- **Minimum Android Version**: Android 8.0 (API 26) `arm64-v8a`, OpenGL ES 3.0+.

---

## 2. Building, Launching & CLI Mode

### Build from Source (Desktop)
```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

### Launch the GUI
```bash
./build/stl-clo
```
You can also open any `.stl` or Blender `.obj` file directly from the command line or Wayfire file association:
```bash
./build/stl-clo test-stls/cherry_r1_outemu_components.obj
```

### Headless CLI OBJ → STL Converter
Convert Blender `.obj` files to Binary or ASCII `.stl` without opening a window:
```bash
# Binary STL (default)
./build/stl-clo --convert-obj-to-stl model.obj model.stl

# ASCII STL with Blender Y-up -> Z-up rotation and scale factor
./build/stl-clo --convert-obj-to-stl model.obj model.stl --ascii --y-up --scale 10.0
```

---

## 3. Workspace Overview

The STL-CLO window is divided into four zones:
1. **Top Menu Bar & Main Toolbar**: File I/O, Edit/Selection/Auto Copy, Primitives, Mesh/CSG, View presets, Undo/Redo, Tool buttons (`Select`, `Move`, `Rotate`, `Scale`, `+Support`, `-Support`), `Snap 1mm`, Shading mode selector, and `Frame All`.
2. **Left Dock (`Scene & Primitives`)**:
   - **Add Primitives (mm)**: Direct `X / Y / Z (mm)` size inputs + 1-click spawn buttons (`Box`, `Cylinder`, `Cone`, `Sphere`, `Torus`, `Tube`, `Plate`, `Custom...`).
   - **Scene Outliner**: Lists every object with triangle count, visibility checkbox, and selection tags (`[A]` Primary, `[B]` Secondary/CSG B, `[*]` Multi-selected). Includes quick `Copy`, `Paste`, `Dup`, `Ren`, `Del` buttons.
3. **Center 3D Viewport**: OpenGL 3.3 Core interactive canvas showing the build plate (default **Creality Halot R6 `82.62 × 130.56 × 160 mm`** wireframe or **Generic `220 × 220 mm`**), world axes (`+X` Red, `+Y` Green, `+Z` Blue), 3D models, transform gizmos, overhang highlights, and HUD status bars.
4. **Right Dock (`Inspector & Modeling`)** — 6 organized tabs:
   - **Transform**: Position, Rotation, Scale, direct `Size (mm)`, Lock, Color, and Quick Actions (`Drop to Plate`, `Apply Transform`, `Fit to Halot R6`, `Flip Normals`, `Repair & Weld`, `Merge Selected`, `Merge All Visible`, `Auto Copy / Fill Plate...`).
   - **Modifiers**: Mirror, AVX Deformers (`Taper`, `Twist`, `Bend`, `Smooth`, `Inflate`, `Subdivide`), Shape Sculpting & Arrays (`Bulge/Pinch`, `Spherize`, `Shear`, `Hollow Shell`, `Displace`, `Radial Array`), `Planar Cut`, and `Boolean CSG`.
   - **Supports**: Chitubox-style `Light / Medium / Heavy` presets, Z-Lift, Overhang Angle, Base Spacing, **Support Density %**, Pillar Geometry, Build-Plate/Bracing/Raft toggles, `+ All (Auto Supports)`, and `Manual Add (P)` / `Manual Delete`.
   - **Estimate**: Live print duration breakdown, resin mL / grams / cost, bottle progress bar, and Halot R6 fit indicator.
   - **Halot R6**: Complete Creality Halot R6 `.cxdlpv4` slicer parameters, `Slice & Preview Layers...`, `Quick Slice & Export .cxdlpv4...`, and `.cxdlpv4` file verifier.
   - **Diag / HW**: Watertightness diagnostics (single or combined multi-selection) + live CPU/GPU/Wayland/10 GB DDR3 RAM budget monitor.

---

## 4. Viewport Navigation & Display Modes

### Camera Controls
| Action | Mouse / Key |
|---|---|
| **Orbit** | Middle Mouse Drag (`MMB`) or `Alt + Left-Click Drag` |
| **Pan** | Right Mouse Drag (`RMB`) or `Shift + MMB Drag` |
| **Zoom** | Mouse Scroll Wheel |
| **Frame Selected** | `F` (frames single object or full multi-selected group) |
| **Frame All** | `A` |
| **Camera Presets** | `0` Isometric · `1` Front · `3` Right · `7` Top |
| **Perspective / Orthographic** | `5` |

### Shading Modes (Toolbar Dropdown)
- **Solid Flat (CAD)**: Crisp faceted shading — ideal for inspecting hard-surface geometry and CAD chamfers.
- **Solid Smooth**: Interpolated smooth vertex normals — ideal for organic sculpts and figurines.
- **Wireframe Overlay**: Solid shading with triangle edge overlay — great for checking mesh density before morphing.
- **Wireframe**: Pure edge wireframe.
- **X-Ray**: Semi-transparent view — essential for inspecting internal `Hollow Shell` walls, drain holes, and hidden supports.
- **Normal Check**: Colors outward faces by normal direction and highlights inverted backfaces in bright red.

### Build Plate Presets (`View` Menu)
- **Creality Halot R6 (`82.62 × 130.56 × 160 mm`)**: Default; displays the exact monochrome LCD border and 160 mm Z envelope.
- **Generic `220 × 220 mm`**: Standard FDM/large build plate grid.

---

## 5. Selection & Multi-Selection

STL-CLO supports full single and multi-object selection across both the 3D viewport and the Scene Outliner:

| Method | Behavior |
|---|---|
| **Left-Click object** | Single-selects object as Primary **`[A]`** (gold bounding box). |
| **`Ctrl + Left-Click` object** | Toggles that object in/out of the multi-selection. |
| **`Shift + Left-Click` object** | Adds object to multi-selection and sets it as Secondary **`[B]`** (cyan bounding box) for Boolean CSG. |
| **Drag on empty viewport space** | Draws a **2D Marquee Box** selecting all visible models inside/touching the box. Hold `Ctrl` or `Shift` while dragging to add to existing selection. |
| **Click empty viewport space** | Clears selection. |
| **Outliner `Ctrl+Click` / `Shift+Click`** | Multi-select individual rows or contiguous ranges in the Scene Outliner while preserving scroll & anchor position. |
| **`Ctrl+A`** | **Select All** visible models. |
| **`Ctrl+Shift+A`** | **Deselect All**. |
| **`Ctrl+Shift+I`** | **Invert Selection**. |

### Visual Indicators
- **Gold box + `[A]`**: Primary active object.
- **Cyan box + `[B]`**: Secondary object (CSG operand `B`).
- **Orange box + `[*]`**: Additional multi-selected objects, enclosed by a soft yellow combined group bounding box.
- **Top HUD & Status Bar**: Displays `Selected: N` whenever 2 or more objects are selected.

### Multi-Select-Aware Actions
When multiple objects are selected, **Move/Rotate/Scale gizmos**, **Inspector Position/Rotation/Scale/Size (mm)**, **Copy/Cut/Paste**, **Duplicate**, **Auto Copy**, **Delete**, **Drop to Plate**, **Fit to Halot R6**, **Apply Transform**, **Export Selected STL**, **Merge Selected**, **Color**, **Lock**, **Mirror/Flip/Repair**, and **Auto/Clear/Lift Supports** all act cleanly across the entire selected group in a single Undo step!

---

## 6. Creating Primitives & Exact Millimeter Sizing

### Spawning Primitives
1. Enter desired **`X`**, **`Y`**, and **`Z (mm)`** dimensions in the left dock under **Add Primitives (mm)**.
2. Click **`Box`**, **`Cylinder`**, **`Cone`**, **`Sphere`**, **`Torus`**, **`Tube`**, or **`Plate`**.
3. For advanced parameters (separate top/bottom cone diameters, custom ring/segment counts, inner/outer tube radii), click **`Custom...`** or press **`Shift+A`**.

### Resizing Existing Models in Millimeters
1. Select one object — or multi-select an entire multi-part assembly (e.g., all 4 parts of a Blender keycap!).
2. In the **Transform** tab, edit **`Size (mm)`** (`X`, `Y`, or `Z`).
   - **`Uniform Scale / Size` checked**: Scales all axes proportionally (and scales group offsets from center so multi-part assemblies stay perfectly aligned).
   - **`Uniform Scale / Size` unchecked**: Stretches only the edited axis.
3. Click **`Fit to Halot R6`** to automatically scale down (if oversized), center XY, and drop Z=0 inside the Halot R6 volume with a 2 mm safety margin.

---

## 7. Transforms, Gizmos & Snapping

### Interactive 3D Gizmos
Switch tools via the toolbar or hotkeys:
- **`Q`** — Select only (no gizmo handles)
- **`G`** — **Move** (Red = X, Green = Y, Blue = Z arrows)
- **`R`** — **Rotate** (X/Y/Z rings; rotates multi-selected assemblies around their group center)
- **`S`** — **Scale** (X/Y/Z axis handles; scales multi-selected assemblies around their group center)

### Grid Snap (`Snap 1mm`)
Toggle **`Snap 1mm`** on the toolbar to snap:
- Move drags to **`1.0 mm`** increments
- Rotate drags to **`5.0°`** increments
- Scale drags to **`0.1×`** increments

### Baking Transforms (`Apply Transform (AVX)`)
Click **`Apply Transform (AVX)`** in the **Transform** tab (or **Edit** menu) to multiply all mesh vertices by the world transform matrix using AVX 1.0 SIMD and reset Position=`(0,0,0)`, Rotation=`(0,0,0)`, Scale=`(1,1,1)`. Always bake transforms before running axis-aligned morphs (`Taper`, `Twist`, `Bend`, `Bulge`, `Shear`) if the object has been rotated.

---

## 8. Clipboard, Duplicate & Auto Copy (Fill Build Plate)

### Copy, Cut, Paste & Duplicate
- **`Ctrl+C` (Copy)**: Copies the selected object (or all multi-selected models, including their resin support pins) to the internal RAM-checked clipboard.
- **`Ctrl+X` (Cut)**: Copies selection to clipboard and deletes it in one undo step.
- **`Ctrl+V` (Paste)**: Pastes copied object(s) offset by `+15 mm` in X per successive paste (rebuilding any cloned support meshes).
- **`Ctrl+Shift+V` (Paste In Place)**: Pastes copied object(s) at the exact original coordinates (ideal for creating a Boolean cutter or mirrored counterpart in place).
- **`Shift+D` (Duplicate)**: Immediately clones selected object(s) `+15 mm` in X.

### Auto Copy / Fill Build Plate (`Ctrl+Shift+D`)
Designed for rapid batch resin printing on the **Creality Halot R6** (or `220 × 220 mm` plate). Open via **`Edit -> Auto Copy / Fill Build Plate...`**, **`Ctrl+Shift+D`**, or **`Transform -> Quick Actions -> Auto Copy / Fill Plate...`**.

- **Three Layout Modes**:
  1. **`Auto-Fill Build Plate (Max Fit)`**: Computes the maximum grid `(Cols × Rows)` that fits inside the active plate minus **`Plate Margin`**. When **`Auto-rotate 90 deg around Z if more copies fit`** is enabled, STL-CLO automatically compares `0°` vs `90°` orientations and picks whichever fits more parts!
  2. **`Fixed Copy Count (Add N Copies)`**: Adds an exact number (`1`–`200`) of additional copies arranged cleanly in a balanced grid.
  3. **`Custom Grid (Cols × Rows)`**: Explicit `X × Y` matrix (`1..32 × 1..32`).
- **Live Layout Preview**: Shows the exact `(Cols × Rows) = Total` count and whether 90° auto-rotation is triggered before you click OK.
- **Multi-Select & Support-Aware**:
  - Multi-select a multi-part assembly (e.g., 4-component keycap) and Auto Copy treats the whole assembly as one unit!
  - With **`Clone & shift resin supports with each copy`** checked, every copy receives shifted support pins and rebuilt support pillars automatically.
  - Checked against the **10 GB DDR3 RAM budget** and fully revertible with a single **`Ctrl+Z`**.

---

## 9. Importing & Exporting STL and Blender OBJ Files

### Importing
- **`Ctrl+I` (`File -> Import STL / OBJ...`)**:
  - **Binary & ASCII `.stl`**: Auto-detected, vertex-welded, millimeter units, comma-locale safe (`es_CL.UTF-8` etc.).
  - **Blender `.obj`**: Automatically splits multi-object `o` / `g` components into separate editable Scene Outliner items, triangulates quads and concave n-gons via ear-clipping, and supports `v/vt/vn` and negative indices.
- **`Ctrl+O` (`File -> Import Blender OBJ (Options)...`)**: Lets you choose:
  - Keep Z-Up vs convert Blender Y-Up → Z-Up (`+90° X`)
  - Unit scaling (`mm ×1`, `cm ×10`, `inches ×25.4`, `meters ×1000`)
  - Split `o`/`g` components vs merge into one mesh
- **`File -> Convert OBJ to STL...`**: Direct 1-click converter dialog from `.obj` to Binary or ASCII `.stl` with optional auto-load into viewport.

### Saving & Exporting (`.stl` & `.obj`)
- **`Ctrl+S` (`File -> Save` / Toolbar `Save`)**: Immediately saves the active scene back to the currently open or last-saved `.stl` (Binary/ASCII) or `.obj` (Z-Up/Y-Up) file. If the scene has not been saved yet, opens **Save As...**.
- **`Ctrl+Shift+S` (`File -> Save As (.stl / .obj)...`)**: Unified save dialog letting you pick **Binary STL (`.stl`)**, **ASCII STL (`.stl`)**, **Wavefront OBJ - Blender Z-Up (`.obj`)**, or **Wavefront OBJ - Blender Y-Up (`.obj`)**. Multi-object scenes merge automatically for `.stl` and preserve individual `o <name>` components for `.obj`.
- **`File -> Save Selected As (.stl / .obj)...`**: Saves only the currently selected object(s) in any of the four `.stl`/`.obj` formats without changing the active document path.
- **`Ctrl+E` (`Export Selected STL...`)**: Exports the selected object (or merges all multi-selected objects into one STL!) as Binary or ASCII `.stl`.
- **`Ctrl+Shift+E` (`Export All Merged STL...`)**: Exports all visible objects merged in world space as a single `.stl`.
- **`File -> Export Blender OBJ...`**: Exports all visible scene objects with preserved component names (`o <name>`) back to a Blender-compatible `.obj`.

---

## 10. Morph Tools, Mesh Modifiers & Boolean CSG

The **Modifiers** tab transforms basic primitives and imported meshes into complex models:

| Category | Tools |
|---|---|
| **Symmetry & Resolution** | `Mirror X/Y/Z`, `Subdivide Triangles (1 -> 4)` |
| **AVX Deformers** | `Taper`, `Twist`, `Bend`, `Laplacian Smooth`, `Inflate / Normal Offset` |
| **Shape Sculpting & Arrays** | `Bulge / Pinch`, `Spherize`, `Shear`, `Hollow Shell`, `Fluted Wave` & `Organic Noise Displace`, `Radial Array` |
| **Cutting & Booleans** | `Planar Cut / Slice` (with optional capping), `Merge Selected`, `Merge All Visible`, `Boolean CSG` (`Union A+B`, `Subtract A-B`, `Intersect A&B`, `Swap A <-> B`) |

For exact parameter formulas, axis tips, and 7 step-by-step sculpting recipes (horns, fluted vases, rounded dice, gears, oblique fins, organic rocks, keycap batches), see the dedicated **[Morph Tools & Shape Modeling Guide](MODELING_GUIDE.md)**.

---

## 11. Chitubox-Style Resin Supports (Auto & Manual)

Switch to the **`Supports`** tab in the right dock to prepare models for MSLA resin printing.

### Presets & Parameters
- **Presets**: **`Light`** (`0.35 mm` tip, `4.5 mm` base spacing), **`Medium`** (`0.50 mm` tip, `5.5 mm` base spacing), **`Heavy`** (`0.80 mm` tip, `7.0 mm` base spacing).
- **Z-Lift Height (`mm`)**: Elevates selected model(s) above `Z=0` (`Lift Model` button, or auto-applied on first `+ All` if resting on the plate).
- **Overhang Angle (`deg`)**: Faces flatter than this angle (default `45°`) highlight in **red** when `Highlight Overhangs (Red)` or manual support mode is active.
- **Base Spacing (`mm`) & Support Density (`10%–100%`, default `50%`)**: Controls auto-support spacing (`effective_spacing = base_spacing * (50 / density)`). Lowering to `25%` halves support density; raising to `100%` doubles it.
- **Pillar Geometry**: Customize Top Tip Diameter, Top Neck Length, Contact Depth (penetration into model), Mid Shaft Diameter, Bottom Foot Diameter, and Bottom Foot Height.
- **Structure Options**:
  - **`Touch Build Plate Only`**: Automatically dog-legs support shafts outward around lower geometry to land on `Z=0`.
  - **`Auto X-Cross-Bracing`**: Builds a clean degree-≤2 rigid X-truss between tall neighboring pillars.
  - **`Add Beveled Skate Raft`**: Adds a unified scraper-lip raft at `Z=0` for maximum plate adhesion.

### Automatic Support Generation (`+ All (Auto Supports)`)
Uses **spatial-welded equal-Z plateau BFS** to detect true unsupported resin islands (preventing flat-bottom island spam and false top-face islands), skips microscopic self-supporting bevels, applies **resin cantilever self-support filtering** near lower walls, and routes every pillar via 8-wide AVX 1.0 raycasting. Works on single or multi-selected models.

### Interactive Manual Support Mode (`P` / `-Support`)
- **Manual Add (`P`)**:
  - Overhangs automatically highlight in red.
  - Hovering over any visible model runs real-time support routing and displays a color-coded **live preview pillar + landing circle**:
    - **Green**: Clean route to `Z=0` build plate (straight or dog-legged).
    - **Cyan**: Model-to-model anchor onto a lower surface.
    - **Red**: Blocked, upward-facing top surface, or too close to plate (`< 0.25 mm`).
  - **Left-Click** to place a manual support pin (preserved when re-running `+ All`!).
  - **`Ctrl + Left-Click`** while in Add mode deletes the nearest support pin immediately.
- **Manual Delete (`-Support`)**: Hover highlights the closest support pillar in bright red across all visible models (zoom-scaled tolerance); **Left-Click** deletes it.
- **Rebuild Mesh / Clear Supports**: Re-generates support geometry after changing tip/shaft/raft dimensions, or clears all supports for selected model(s).
- **Copy Supports as Object (`Supports` tab / `Mesh` menu)**: Clones the locked `[Supports]` mesh into an independent, unlocked standalone 3D object (`<Model> Supports (Standalone)`) so you can edit, transform, sculpt, mirror, export, or repair it independently of the support pin generator.
- **Merge & Repair w/ Model (`Supports` tab / `Mesh -> Merge & Repair Selected (Model + Supports)`)**: Merges either a selected model with its attached `[Supports]` mesh — or any multi-selected combination (such as the supported model + your edited standalone supports object) — into one unified solid and automatically runs **Repair & Weld** (vertex welding, degenerate-triangle removal, winding check), hiding the originals cleanly inside a single Undo step.

### Anti-Snap Support Thickness Calculator (Resin Type & Room Temp)
If your prints are **snapping off supports and sticking to the vat (FEP film)**, use the **`Anti-Snap Support Thickness (Resin & Room Temp)`** panel at the top of the **`Supports`** tab:
- Select your **Resin Type** (synced automatically with the `Estimate` tab), current **Room Temp (`10–38 °C`)**, and **Vat Film** (`Standard FEP`, `Aged / Worn FEP`, `nFEP / PFA`, or `ACF`).
- STL-CLO measures the selected model's XY footprint, volume, and height, then runs an **8-wide AVX 1.0** Arrhenius viscosity-peel curve (`14–28 °C`) to compute:
  - Color-coded **Vat-Stick Risk Badge** (`LOW`, `MODERATE`, `HIGH SNAP RISK`, `CRITICAL`),
  - Recommended **Top Tip Diameter**, **Contact Depth** (deeper tip bite resists clean detachment), **Mid Shaft Diameter** (buckling-safe for tall prints), **Bottom Foot**, **Brace Diameter**, **Support Density %**, **Cross-Bracing**, and **Skate Raft**,
  - Minimum pin count for a **2.2× tensile safety factor** against FEP separation force,
  - Companion **Anti-Snap Lift Speed, Lift Height, and Light-Off Delay**.
- Click **`Apply Thickness`** to populate all Support tab fields (and immediately thicken & rebuild any existing supports on the selected model with Undo), and click **`Apply Safe Lift`** to transfer the anti-snap peel speeds to the Halot R6 slicer.

---

## 12. Print Time & Resin Estimator

Open the **`Estimate`** tab for real-time printing feedback (updates automatically whenever you move, scale, hollow, support, Auto Copy, or tweak Halot R6 slicer settings):
- **Build Volume Fit Badge**: Green **`FITS HALOT R6`** or red **`EXCEEDS HALOT R6 VOLUME`** with exact print envelope `(X × Y × Z mm)`.
- **Estimated Print Time**: Total duration + full breakdown of Bottom Exposure, Normal Exposure, Total UV Exposure, Light-Off Delay, and Z-Axis Lift & Retract travel time.
- **Estimated Resin & Cost**:
  - Separates **Model Resin** vs **Supports Resin** (`mL`, `g`, and `%`) + configurable **Wash / Coat Loss %**.
  - Configurable **Resin Density (`g/mL`)**, **Resin Price (`$/L`)**, and **Bottle Size (`mL`)** with a visual bottle-usage bar and estimated prints per bottle.
- **Exact Voxel Cross-Check**: After slicing in the Halot R6 tab, displays the exact voxelized resin volume and time from the generated `.cxdlpv4` layers.
- **Resin Chemistry, Density & Exposure Estimator (AVX Jacobs' Working Curve)**:
  - Choose from **9 resin types** (*Standard, Plant-Based / Eco, ABS-Like, Water-Washable, Fast / 8K Rapid, Tough / Engineering, Flexible / TPU, Ceramic-Filled, Castable Jewelry*), **Pigment / Color** (*Clear, Light/White, Standard Gray, Dark/Black*), exact **Resin Density (`g/mL`)**, **Resin Vat Temp (`°C`)**, and **UV Intensity (`mW/cm²`)**.
  - Evaluates **Jacobs' Working Curve** ($t = (E_c / I_0)\cdot \exp(C_d / D_p)$) across an 8-point layer-height matrix using **Sandy Bridge AVX 1.0** (`__m256`) (or ARMv8.2 NEON on Android) to recommend **Normal Exposure**, **Bottom Exposure**, **Bottom Layers**, **Light-Off Delay**, and **Lift Speed/Height**.
  - Click **`Apply Recommended Exposure to Halot R6`** to transfer all computed exposure and motion parameters straight into the slicer in one click.

---

## 12.5. Structural Thickness & Load Capacity Calculator (`Strength` Tab — Newtons & Kilograms)

Open the **`Strength`** tab to determine the **adequate wall or section thickness** for a 3D-printed resin object and how much load it can safely handle in **Newtons (`N`)** and **kilograms (`kg`)**:
- **Resin Type**: Uses post-cured mechanical datasheet baselines (flexural, tensile, compressive strength, Young's modulus, elongation, and recommended safety factor) across all **9 resin chemistries** (automatically synced with the `Supports` and `Estimate` tabs).
- **Geometric Figures**: Choose from **8 structural geometries**:
  1. `Flat Plate / Beam / Shelf` (3-point bending & axial)
  2. `Cantilever Arm / L-Bracket` (fixed-end bending)
  3. `Hollow Box / Enclosure` (clamped panel bending & perimeter wall buckling)
  4. `Solid Cylinder / Rod / Pin` (diameter bending & Euler column buckling)
  5. `Hollow Tube / Pipe / Sleeve` (annular section modulus & local thin-wall buckling)
  6. `Cone / Frustum / Tapered Post` (tapered bending & axial crushing)
  7. `Hollow Sphere / Dome / Shell` (knockdown Zoelly shell buckling & membrane yield)
  8. `Torus / Ring / Handle` (Castigliano curved-beam ring pull/crush)
- **Target Load (`kg` / `N`) & Print Orientation**: Enter your target load in either **kilograms** or **Newtons** (linked live at `1 kg = 9.80665 N`), select `Bending`, `Compression`, `Tension`, or `Combined Worst-Case`, and account for Z-layer print anisotropy (`XY In-Plane 100%`, `Angled 45° 92%`, `Z Across Layers 82%`).
- **Live Readout & AVX 1.0 Curve**: Displays a color-coded status badge (`ADEQUATE`, `MARGINAL`, `UNDER-THICK`), recommended adequate thickness, minimum anti-warp printable wall, **Safe & Breaking loads in both `N` and `kg`** across Bending / Compression / Tension, elastic deflection (`mm`), and an 8-point AVX 1.0 thickness-vs-load progression.
- **1-Click CAD Integration**: Click **`Read Dimensions From Selected Model`** to import the active object's size and auto-detect its shape, **`Use Recommended Thickness`** to verify the safe margin, or **`Send to Hollow Wall`** to set `Modifiers -> Hollow Shell` directly to the recommended wall thickness.

---

## 13. Creality Halot R6 Slicer (`.cxdlpv4`)

Switch to the **`Halot R6`** tab (or press **`Ctrl+L`**) to generate print-ready **`.cxdlpv4`** files verified against native Creality Halot R6 output:
- **Native Printer Profile**: `HALOT-R6` · `1620 × 2560 px` · `82.62 × 130.56 × 160.0 mm` · `0.051 mm` XY pitch.
- **Configurable Parameters**:
  - Layer Height (`0.01`–`0.20 mm`, default `0.05 mm`)
  - Bottom Burn-In Layers (`0`–`20`, default `4`) & Bottom Exposure (`s`)
  - Normal Exposure (`s`) & Light-Off Delay (`s`)
  - Bottom Lift Height/Speed, Normal Lift Height/Speed, and Retract Speed (`mm/min`)
  - **Anti-Aliasing**: `Off (1x)`, `2x2 Supersampled`, or `4x4 Supersampled` (7-bit grayscale RLE).
  - Auto-Center XY on plate & Auto-Drop to `Z=0`.
- **Threaded Non-Blocking Engine**: Slicing runs on a dedicated background worker with OpenMP + AVX Active Edge Table rasterization, keeping Wayfire/Wayland completely responsive with instant cancellation.
- **Built-in Slice Layer Preview**: Scrub through every layer with exact UV cured area (`mm²` and pixels), RLE compressed size, and the embedded **300×300 RGB565** Halot R6 touchscreen thumbnail before saving.
- **Integrity Verifier (`File -> Inspect .cxdlpv4 File...`)**: Opens any `.cxdlpv4` file (yours or Creality's) and verifies header magic, machine profile, both thumbnails, all layer RLE streams, and the **CRC-32/IEEE0** footer checksum.

---

## 14. 3D Print Diagnostics, Repair & 10 GB RAM Budget

Open the **`Diag / HW`** tab to inspect mesh quality and system health:
- **Mesh Diagnostics**:
  - Single object: Watertightness badge, vertex/triangle counts, world dimensions (`mm`), surface area (`cm²`), volume (`cm³`), open boundary edges, non-manifold edges, degenerate triangles, and mesh RAM footprint.
  - Multi-selection: Combined object count, total vertices/triangles, combined bounding box, total volume, and aggregate mesh RAM.
- **Repair & Weld**: Welds duplicate vertices (`0.0001 mm` tolerance), strips degenerate/unused vertices, and automatically flips inverted closed meshes so volume is positive.
- **10 GB DDR3 Hardware & RAM Monitor**:
  - Displays live CPU ISA (`AVX 1.0`, `SSE4.2`), OpenGL 3.3 GPU renderer, Wayland platform, process RSS, and system available DDR3 RAM from `/proc/meminfo`.
  - **App RAM Ceiling** spinner (`1.0`–`8.5 GiB`, default `6.5 GiB`): Guards subdivision, CSG, supports, paste, Auto Copy, and Undo history so STL-CLO never triggers Linux OOM killer on 10 GB machines.

---

## 15. Android Companion App (vivo V60 Lite 5G)

The detached Android native port lives in [stl-clo-android/](../stl-clo-android/) with a pre-built signed `arm64-v8a` APK at **[stl-clo-android/stl-clo-v0.4-arm64-v8a.apk](../stl-clo-android/stl-clo-v0.4-arm64-v8a.apk)**.

### Installing on Android
```bash
adb install -r stl-clo-android/stl-clo-v0.4-arm64-v8a.apk
```
*(Or copy the `.apk` to your phone and tap to install.)*

### Touch Controls & Toolbar
- **1-Finger Drag**: Orbit 3D camera
- **2-Finger Drag**: Pan camera
- **2-Finger Pinch**: Zoom in/out
- **Tap**: Select object (or toggle multi-selection when **`Multi-Sel`** is active, or place/delete manual supports when **`Manual Sup`** is active)
- **Bottom Scrollable Bar**: `Import STL/OBJ`, `+Box`, `+Cone`, `+Sphere`, `Copy`, `Paste`, **`Auto Copy`** (1-tap Halot R6 Auto-Fill!), `Undo`, `Subdiv`, `Bulge`, `Hollow 2mm`, `Multi-Sel`, `+Auto Sup`, `Manual Sup`, `Slice Halot R6`, **`Save STL`** & **`Save OBJ`** (native Android file-picker save to Downloads/Documents), and `Frame`.

---

## 16. Complete Keyboard & Mouse Shortcut Reference

| Shortcut | Action |
|---|---|
| `Ctrl+N` | New Scene |
| `Ctrl+S` / `Ctrl+Shift+S` | **Save** / **Save As (`.stl` / `.obj`)...** |
| `Ctrl+I` | Open / Import STL / OBJ |
| `Ctrl+O` | Import Blender OBJ (with axis/unit options) |
| `Ctrl+E` | Export Selected STL (merges multi-selection automatically) |
| `Ctrl+Shift+E` | Export All Visible Merged STL |
| `Ctrl+L` | Slice & Preview for Creality Halot R6 (`.cxdlpv4`) |
| `Ctrl+Z` / `Ctrl+Shift+Z` | Undo / Redo |
| `Ctrl+A` / `Ctrl+Shift+A` / `Ctrl+Shift+I` | Select All / Deselect All / Invert Selection |
| `Ctrl+C` / `Ctrl+X` | Copy / Cut selected object(s) |
| `Ctrl+V` / `Ctrl+Shift+V` | Paste / Paste In Place |
| `Shift+D` | Duplicate Selected |
| `Ctrl+Shift+D` | **Auto Copy / Fill Build Plate...** |
| `Delete` | Delete Selected object(s) |
| `F2` | Rename Selected object |
| `Shift+A` | Open Parametric Primitive (`Custom...`) dialog |
| `Q` / `G` / `R` / `S` | Select / Move / Rotate / Scale Tool |
| `P` | Manual Add Support Mode (`Ctrl+LMB` inside deletes nearest pin) |
| `F` / `A` | Frame Selected / Frame All |
| `0` / `1` / `3` / `7` / `5` | Isometric / Front / Right / Top / Ortho-Persp Toggle |
| `LMB` / `Ctrl+LMB` / `Shift+LMB` | Pick `[A]` / Toggle Multi-Select / Add & Set CSG `[B]` |
| `Drag Empty LMB` | 2D Marquee Box Select (`+Ctrl/Shift` to add) |
| `MMB` or `Alt+LMB` | Orbit Camera |
| `RMB` or `Shift+MMB` | Pan Camera |

---

## 17. Troubleshooting & FAQ

- **Wayland window fails to start or GL context error on remote/headless session**:
  - STL-CLO prefers native Wayland (`wayland;xcb`). Force X11 fallback with `QT_QPA_PLATFORM=xcb ./build/stl-clo`.
- **Manual support hover preview shows a RED line**:
  - The hovered point is either closer than `0.25 mm` to the build plate (use **`Lift Model`** first), on an upward-facing top surface, or obstructed with **`Touch Build Plate Only`** checked (uncheck it to allow model-to-model anchoring, shown in Cyan).
- **Imported Blender `.obj` is lying on its side or tiny**:
  - Use **`File -> Import Blender OBJ (Options)...`** (`Ctrl+O`), select **`Convert Blender Y-Up -> Z-Up (+90 deg X)`**, and pick the source unit scale (e.g., `Meters (x1000.0)` if exported in Blender meters).
- **Auto Copy says "Part is too large to fit more than 1 copy"**:
  - Either reduce **`Part Spacing`** / **`Plate Margin`**, scale down the model via **`Size (mm)`** or **`Fit to Halot R6`**, or switch to **`Fixed Copy Count`** / **`Custom Grid`** mode (or switch View → Build Plate to `Generic 220x220 mm`).
- **Want to understand the C++ source code line by line?**
  - See [docs/TECHNICAL_GUIDE.md](TECHNICAL_GUIDE.md) and the 9-chapter [docs/code_walkthrough/](code_walkthrough/) series.
