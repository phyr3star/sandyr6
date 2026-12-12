# SandyR6 v0.7 — Complete Beginner's Guide to 3D Modeling & User Manual

Welcome to **SandyR6 v0.7** (formerly STL-CLO)! Whether you have **zero prior 3D modeling experience** or you already engineer load-bearing parts for MSLA resin 3D printing, this guide teaches you 3D modeling from scratch and explains **every single transform, Scene Outliner grouping/reordering workflow, deformer, sculpt tool, Boolean operation, Supports Engine v3 feature, Resin & Engineering Lab physics engine, Creality Halot R6 Non-Zero Winding `.cxdlpv4` slicer feature, and Offline Companion WiFi controller** in the suite.

SandyR6 is a native C++20 3D CAD modeler, mesh sculptor, 5-engine resin physics lab, **Supports Engine v3** generator, **Creality Halot R6 (`.cxdlpv4`)** Non-Zero Winding solid-union slicer, and **100% offline local-WiFi printer companion** (`sandyr6-companion`). It is engineered for fast, deterministic performance on Linux (**Manjaro / Wayfire Wayland**, Intel Core i5-2520M AVX 1.0, 10 GB DDR3 RAM) alongside detached native **Android ARM64 NEON** apps (`sandyr6-v0.7-arm64-v8a.apk` & `sandyr6-companion-v0.7-arm64-v8a.apk`) tuned for the **vivo V60 Lite 5G**.

---

## Table of Contents

### Part I — 3D Modeling From Zero Experience
1. [3D Modeling Fundamentals (Start Here if You Are Brand New)](#1-3d-modeling-fundamentals-start-here-if-you-are-brand-new)
2. [System Requirements, Building & Launching](#2-system-requirements-building--launching)
3. [Workspace Tour: Knowing Every Panel](#3-workspace-tour-knowing-every-panel)
4. [Camera Navigation, Shading Modes & Selection](#4-camera-navigation-shading-modes--selection)
5. [Creating Basic Shapes (Primitives) & Sizing in Millimeters](#5-creating-basic-shapes-primitives--sizing-in-millimeters)

### Part II — Complete Guide to Every Transform & Modifier
6. [Spatial Transforms: Move, Rotate, Scale & Bake (`Transform` Tab)](#6-spatial-transforms-move-rotate-scale--bake-transform-tab)
7. [Mesh Topology & Utility Transforms (Mirror, Subdivide, Cut, Repair, Merge)](#7-mesh-topology--utility-transforms-mirror-subdivide-cut-repair-merge)
8. [Geometric Deformers & Sculpting Transforms (`Modifiers` Tab)](#8-geometric-deformers--sculpting-transforms-modifiers-tab)
9. [Boolean CSG Transforms: Combining & Carving Shapes (`A op B`)](#9-boolean-csg-transforms-combining--carving-shapes-a-op-b)

### Part III — Step-by-Step Beginner Projects
10. [Three Guided Projects (From Zero to Printed & Post-Cured Halot R6 Part)](#10-three-guided-projects-from-zero-to-printed--post-cured-halot-r6-part)

### Part IV — Production Tools, Resin & Engineering Lab, Slicing & Companion
11. [Clipboard, Duplicate & Auto Copy (Fill Build Plate)](#11-clipboard-duplicate--auto-copy-fill-build-plate)
12. [Opening, Saving & Exporting `.stl` and Blender `.obj` Files](#12-opening-saving--exporting-stl-and-blender-obj-files)
13. [Chitubox-Style Resin Supports (`Supports` Tab)](#13-chitubox-style-resin-supports-supports-tab)
14. [Resin & Engineering Lab (`F6`) — Complete Guide to All 5 Physics Tabs](#14-resin--engineering-lab-f6--complete-guide-to-all-5-physics-tabs)
    - [14.1 Tab 1 — Anti-Snap Engine v2 (Creality Resins, `%` Blend Mixer & 13 Physical Factors)](#141-tab-1--anti-snap-engine-v2-creality-resins--blend-mixer--13-physical-factors)
    - [14.2 Tab 2 — Exposure Time v2 (Jacobs' Working Curve, FEP/LCD Aging & Calibration)](#142-tab-2--exposure-time-v2-jacobs-working-curve-feplcd-aging--calibration)
    - [14.3 Tab 3 — Structural Strength v2 (8 Figures, Newtons & kg, Post-Cure, Creep & HDT)](#143-tab-3--structural-strength-v2-8-figures-newtons--kg-post-cure-creep--hdt)
    - [14.4 Tab 4 — Average Post-Cure Time Engine (Auto Geometry, Cure Methods & Safe Window)](#144-tab-4--average-post-cure-time-engine-auto-geometry-cure-methods--safe-window)
    - [14.5 Tab 5 — 3D UV Light Source Simulator (405 nm Raycast Heatmap & DIY Lamp Sync)](#145-tab-5--3d-uv-light-source-simulator-405-nm-raycast-heatmap--diy-lamp-sync)
15. [Print Time, Resin Volume & Cost Estimator (`Print Est.` Tab)](#15-print-time-resin-volume--cost-estimator-print-est-tab)
16. [Creality Halot R6 Slicer (`.cxdlpv4`)](#16-creality-halot-r6-slicer-cxdlpv4)
17. [SandyR6 Companion (Desktop & Android) — 100% Offline Halot R6 WiFi Control](#17-sandyr6-companion-desktop--android--100-offline-halot-r6-wifi-control)
18. [3D Print Diagnostics, Repair & 10 GB RAM Budget (`Diag / HW` Tab)](#18-3d-print-diagnostics-repair--10-gb-ram-budget-diag--hw-tab)
19. [Android Apps (vivo V60 Lite 5G — Modeler & Companion)](#19-android-apps-vivo-v60-lite-5g--modeler--companion)
20. [Complete Keyboard & Mouse Shortcut Reference](#20-complete-keyboard--mouse-shortcut-reference)
21. [Troubleshooting & FAQ](#21-troubleshooting--faq)

---

# Part I — 3D Modeling From Zero Experience

## 1. 3D Modeling Fundamentals (Start Here if You Are Brand New)

If you have never built a 3D model before, you only need to understand **five simple concepts** to become productive right away:

### 1.1 The 3D Coordinate System (`X`, `Y`, `Z`) in Millimeters
Everything in SandyR6 lives on a virtual 3D printer build plate measured strictly in **millimeters (`mm`)**:
- **`+X` (Red Arrow)**: Left (`-X`) to Right (`+X`).
- **`+Y` (Green Arrow)**: Front (`-Y`) to Back (`+Y`).
- **`+Z` (Blue Arrow)**: Height **Up** off the build plate. **`Z = 0.0 mm`** is the flat metal build plate itself!
- **The Origin `(0, 0, 0)`**: The dead center of the build plate surface.

> **Why millimeters?** A real Creality Halot R6 resin printer cures pixels that are `0.051 mm` wide on an `82.62 × 130.56 mm` screen. When you make a `20 mm` cube in SandyR6, it prints exactly `20.0 mm` (2 cm) wide in real life.

### 1.2 What Is a 3D Mesh? (Vertices, Edges & Triangles)
A 3D object in an `.stl` file is not filled with solid clay inside the computer — it is a hollow skin made of flat **triangles**, like an origami sculpture:
- **Vertex**: A single 3D corner point `(x, y, z)`.
- **Edge**: A straight line connecting two vertices.
- **Triangle (Face)**: Three edges forming a flat surface patch.
- **Mesh Density (Resolution)**: A plain cube only needs `12` triangles (`2` per flat side). A smooth curved handle or vase needs thousands of small triangles so the curve does not look blocky. That is why SandyR6 has **`Subdivide`** (Section 7.2) to add triangles before bending or sculpting!

### 1.3 Surface Normals ("Which Side Is the Outside?")
Every triangle has an invisible arrow called a **Normal** pointing straight out from its **outside** face. A 3D printer slicer uses normals to tell what is *solid plastic/resin* versus *empty air*.
- If normals accidentally point inward, the object is **inside-out** and will fail to slice properly.
- Switch the viewport shading dropdown to **`Normal Check`** anytime: healthy outer faces show smooth rainbow shading; **bright red faces** are inside-out and can be fixed in one click with **`Flip Normals`** or **`Repair & Weld`**.

### 1.4 Watertight (Manifold) Solids
Think of a printable 3D model like a sealed rubber balloon: if you filled it with water, **zero drops could leak out**.
- Every edge must be shared by **exactly 2 triangles**.
- No missing holes ("open boundary edges"), no floating paper-thin flaps ("non-manifold edges"), and no inside-out faces.
- Check the **`Diag / HW`** tab anytime: a green **`WATERTIGHT / PRINTABLE`** badge means your model is completely ready for 3D printing!

### 1.5 The Golden 3D Modeling & Printing Workflow in SandyR6
Almost every 3D part you will ever design follows this end-to-end pipeline:
1. **Start Simple**: Spawn a basic shape (**Primitive**) like a `Box`, `Cylinder`, `Cone`, or `Sphere`.
2. **Position & Size**: Use **Move / Rotate / Scale** (`Size mm`) to get the rough proportions right.
3. **Add Detail & Shape**: Use **Subdivide** + **Deformers / Sculpt Tools** (`Taper`, `Bend`, `Twist`, `Bulge`, `Hollow Shell`, `Radial Array`).
4. **Combine & Carve**: Use **Boolean CSG** (`Union` to weld shapes together, `Subtract` to drill holes/cutouts).
5. **Engineer & Prepare (`Resin & Engineering Lab`, `F6`)**:
   - Check wall thickness & load capacity in **Newtons (`N`) & kilograms (`kg`)** (**`Strength`** tab).
   - Calculate peel-safe support geometry & lift speed for your exact Creality resin or `%` blend (**`Anti-Snap`** tab).
   - Generate & tweak supports (**`Supports`** tab).
   - Compute Jacobs' Working Curve exposure times (**`Exposure Time`** tab).
6. **Slice, Send & Cure**:
   - Slice to **`.cxdlpv4`** (**`Halot R6`** tab or `Ctrl+L`).
   - Send directly to your printer over 100% offline local WiFi and monitor live telemetry with **`sandyr6-companion`**.
   - Calculate safe UV post-curing time and simulate 405 nm lamp coverage (**`Post-Cure`** & **`UV Simulator`** tabs)!

> **Safety Net — Unlimited Undo (`Ctrl+Z`)!** Every single move, deformer, sculpt, Boolean, support edit, and delete is recorded in Undo history (memory-capped for 10 GB RAM). Never be afraid to experiment — press **`Ctrl+Z`** to step back or **`Ctrl+Shift+Z`** to redo!

---

## 2. System Requirements, Building & Launching

### Target Hardware
- **Desktop Suite (`sandyr6` & `sandyr6-companion`)**: Linux (Manjaro / Wayfire Wayland, automatic X11 fallback), x86-64 CPU with **Intel AVX 1.0 + SSE4.2 + POPCNT** (tuned for **Intel Core i5-2520M Sandy Bridge**, strictly zero AVX2/FMA), **OpenGL 3.3 Core** GPU (Intel HD Graphics 3000+), **10 GB DDR3** RAM budget, Qt 6 + OpenMP.
- **Android Suite (`sandyr6-v0.7-arm64-v8a.apk` & `sandyr6-companion-v0.7-arm64-v8a.apk`)**: **vivo V60 Lite 5G** (MediaTek Dimensity 7360-Turbo ARMv8.2-A `arm64-v8a` NEON + Mali-G615 MC2 OpenGL ES 3.2, Android 15 16 KB page alignment; minimum Android 8.0 `arm64-v8a`).

### Build & Launch (Desktop)
```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure

# Launch the SandyR6 3D Modeler, Engineering Lab & Slicer:
./build/sandyr6

# Open an STL or Blender OBJ directly:
./build/sandyr6 test-stls/cherry_r1_outemu_components.obj

# Launch the Standalone Offline Halot R6 Companion (optional .cxdlpv4 argument):
./build/sandyr6-companion
./build/sandyr6-companion my_print.cxdlpv4

# Headless CLI conversion (Blender OBJ -> STL without opening GUI):
./build/sandyr6 --convert-obj-to-stl model.obj model.stl --ascii --y-up --scale 10.0
```

---

## 3. Workspace Tour: Knowing Every Panel

The SandyR6 v0.7 desktop window is organized into **five clean, dedicated zones** so modeling controls stay uncluttered while deep resin physics engines have room to breathe:

1. **Top Menu Bar & Main Toolbar**:
   - **Menus**: `File`, `Edit`, `Add`, `Mesh`, `View`.
   - **Quick Buttons**: `New Scene`, `Open / Import STL / OBJ...`, `Save`, `Export Selected STL...`, `Slice for Halot R6 (.cxdlpv4)...`, `Undo`, `Redo`, Tool modes (`Select (Q)`, `Move (G)`, `Rotate (R)`, `Scale (S)`, `+Support (P)`, `-Support`), `Snap 1mm`, Shading dropdown, `Frame All`, and the **`Engineering Lab (F6)`** checkable toggle button.
2. **Left Dock (`Scene & Primitives`)**:
   - **Add Primitives (mm)**: Enter `X`, `Y`, `Z` sizes in millimeters, then click `Box`, `Cylinder`, `Cone`, `Sphere`, `Torus`, `Tube`, `Plate`, or `Custom...` (`Shift+A`).
   - **Scene Outliner (Hierarchical Tree with Grouping & Drag-Reordering)** *(new in v0.7)*: Lists every object and non-destructive **`▣ Group`** folder in your scene with triangle counts, visibility checkboxes, and selection tags:
     - **`[A]`** = Primary selected object (gold bounding box)
     - **`[B]`** = Secondary selected object (cyan bounding box — used as the cutter/second operand in Boolean CSG)
     - **`[*]`** = Additional multi-selected objects (orange bounding box)
     - **Drag & Drop**: Drag objects up or down to reorder them, drop an object onto a **`▣ Group`** folder to add it to that group, drag an object out to top-level to remove it from a group, or drag group folders to reorder groups!
     - **Group Selection & Visibility**: Click a **`▣ Group`** header to select all of its members together (for Move, Rotate, Scale, Duplicate, Delete, or Assembly-Aware Auto Supports); check/uncheck a group checkbox to hide/show every member at once; press **`F2`** on a focused group to rename it.
     - **Right-Click Context Menu**: *Select All Group Members*, *Move to Group*, *Remove from Group*, *Move Up / Move Down*, *Rename*, *Ungroup*, *Duplicate*, *Delete*.
   - Quick buttons under the Outliner:
     - Row 1: `Copy`, `Paste`, `Dup`, `Ren` (Rename), `Del` (Delete).
     - Row 2: `Group` (`Ctrl+G`), `Ungroup` (`Ctrl+Shift+G`), `↑ Up`, `↓ Down`.
3. **Center 3D Viewport**:
   - Interactive OpenGL 3.3 Core 3D canvas displaying your models, the **Creality Halot R6 (`82.62 × 130.56 × 160 mm`)** build envelope (or `220 × 220 mm` generic grid under `View`), colored world axes, 3D transform gizmos, red overhang preview, **live 3D UV Irradiance Heatmap & colorbar legend** (when using the UV Simulator), and HUD status bar.
4. **Right Dock (`Inspector & Modeling`) — 6 Focused Tabs**:
   - **`Transform`**: Move/Rotate/Scale/Size (mm), Lock, Color, Drop to Plate, Apply Transform, Fit to Halot R6, Repair, Merge, Auto Copy.
   - **`Modifiers`**: Mirror, Subdivide, AVX Deformers, Shape Sculpting, Radial Array, Planar Cut, Boolean CSG.
   - **`Supports`**: **Supports Engine v3** Presets (`Fine/Keycap` / `Light` / `Medium` / `Heavy`), quick-jump button to **Anti-Snap Engine**, Z-Lift & Overhang Detection, Pillar Geometry, Structure/Raft & v3 toggles (Slice-Verified Auto-Heal + Suction Check, Y-Branch Tree Merging, Leading-Edge Rails, Zero-Drop Internal Fallback), `+ All (Auto Supports)`, live v3 verification banner, Manual Add/Delete, Copy Supports as Object, Merge & Repair w/ Model.
   - **`Halot R6`**: Creality Halot R6 `.cxdlpv4` slicer parameters, Slice & Preview Layers, Quick Slice & Save, `.cxdlpv4` Verifier.
   - **`Print Est.`**: Live Halot R6 Fit Check, Print Time Breakdown, Resin Volume/Weight/Cost, Bottle Gauge, Wash/Coat Loss %, quick-jump button to **Exposure Time Core**, and Exact Sliced Comparison.
   - **`Diag / HW`**: Watertightness / mesh diagnostics + live CPU AVX 1.0 / GPU / Wayland / 10 GB DDR3 RAM monitor.
5. **Bottom Dock (`Resin & Engineering Lab`) — 5 Dedicated Physics Tabs (Toggle via `Engineering Lab (F6)` or `View` menu)**:
   - A separate, resizable, floating/re-dockable bottom workspace (toggleable anytime via the **`Engineering Lab (F6)`** toolbar button, keyboard **`F6`**, or the `View` / dock menu, and dockable to Bottom, Top, Left, or Right).
   - Houses **5 synced physics engines** that share your active **Creality Resin Preset** and **Custom `%` Resin Blend** in real time:
     1. **`Anti-Snap`** — Anti-Snap Support Engine v2 (13 physical factors + `%` blend mixer)
     2. **`Exposure Time`** — Jacobs' Working Curve v2 (FEP/LCD aging & 8-layer table)
     3. **`Strength`** — Structural Strength Engine v2 (8 figures, N/kg, post-cure, creep & HDT)
     4. **`Post-Cure`** — Average Post-Cure Time Engine (auto 3D geometry, cure methods & staged cool-down)
     5. **`UV Simulator`** — 3D 405 nm UV Light Source Simulator (AVX raycast heatmap & DIY lamp sync)

> **Tip for Laptop Screens**: Press **`F6`** (or click **`Engineering Lab (F6)`** in the toolbar) to collapse the bottom Engineering Lab dock whenever you want maximum vertical 3D viewport height while sculpting, then tap **`F6`** again to bring all 5 calculators right back!

---

## 4. Camera Navigation, Shading Modes & Selection

### Moving the Camera (Practice This First!)
Moving the camera **never moves your 3D models** — it only moves your eyes around the build plate.

| Action | Mouse / Key | Beginner Tip |
|---|---|---|
| **Orbit** (spin around model) | Middle-Mouse Drag (`MMB`) or **`Alt + Left-Drag`** | Great on laptops without a middle mouse button (`Alt + Left-Drag`). |
| **Pan** (slide camera sideways/up/down) | **Right-Mouse Drag (`RMB`)** or `Shift + MMB` | Use to center a small detail in view. |
| **Zoom** (move closer/farther) | **Scroll Wheel** | Scroll in to check thin edges or support tips. |
| **Frame Selected** | **`F`** | Instantly centers camera on the selected object(s). |
| **Frame All** | **`A`** | Zooms out to show everything on the build plate. |
| **Snap Views** | **`0`** Iso · **`1`** Front · **`3`** Right · **`7`** Top | Use `1`, `3`, `7` when aligning parts precisely! |
| **Perspective / Orthographic** | **`5`** | Orthographic (`5`) removes perspective distortion so you can measure straight alignments like a blueprint. |

### Shading Modes (Toolbar Dropdown)
- **`Solid Flat (CAD)`**: Shows each triangle crisply — best for mechanical CAD work and seeing mesh density.
- **`Solid Smooth`**: Blends shading across faces — best for rounded vases, handles, and organic sculpts.
- **`Wireframe Overlay`**: Shows solid shading *plus* the triangle edges — essential to check if you need to `Subdivide` before bending.
- **`Wireframe`**: Transparent edge lines only.
- **`X-Ray`**: Semi-transparent ghost view — essential for seeing inside **`Hollow Shell`** walls, internal holes, and routed supports.
- **`Normal Check`**: Highlights inverted (inside-out) faces in **bright red**.

### Selecting One or Multiple Objects
| Action | Result |
|---|---|
| **Left-Click object** | Selects it as Primary **`[A]`** (gold bounding box). |
| **`Ctrl + Left-Click`** | Adds or removes that object from **Multi-Selection**. |
| **`Shift + Left-Click`** | Adds object to selection and marks it as Secondary **`[B]`** (cyan box) for **Boolean CSG**. |
| **Left-Drag on empty background** | Draws a **2D Marquee Box** selecting all models inside it (hold `Ctrl`/`Shift` to add). |
| **Click empty background** | Deselects everything. |
| **`Ctrl+A` / `Ctrl+Shift+A` / `Ctrl+Shift+I`** | Select All / Deselect All / Invert Selection. |

> **Multi-Select Power**: Whenever 2+ objects are selected, Move/Rotate/Scale gizmos, `Size (mm)`, Copy/Paste/Auto Copy, Delete, Drop to Plate, Mirror, Repair, and Auto Supports automatically apply to the **whole group together** in one Undo step!

---

## 5. Creating Basic Shapes (Primitives) & Sizing in Millimeters

In the left dock under **Add Primitives (mm)**, type your starting `X`, `Y`, and `Z` dimensions in millimeters and click a shape:

| Primitive | What It Creates | Best Real-World Uses |
|---|---|---|
| **`Box`** | Rectangular block (`X × Y × Z mm`) | Brackets, shelves, enclosures, bases, Boolean cutting blocks. |
| **`Cylinder`** | Round column (`X/Y` = diameter, `Z` = height) | Pins, dowels, cups, shafts, drill holes (via CSG Subtract). |
| **`Cone`** | Tapered cylinder / pyramid (`X/Y` = base diam, `Z` = height) | Funnels, nozzles, spikes, horns, tapered feet, chamfers. |
| **`Sphere`** | Smooth round ball (`X/Y/Z` = diameter) | Knobs, domes (use Planar Cut in half!), ball joints, organic bases. |
| **`Torus`** | Donut / closed ring (`X/Y` = outer diam, `Z` = ring thickness) | Handles, keyrings, carabiner loops, gaskets, rounded rims. |
| **`Tube`** | Hollow pipe (`X/Y` = outer diam, `Z` = height) | Sleeves, bushings, cups, cable conduits, hollow spacers. |
| **`Plate`** | Thin flat slab (`X × Y × Z mm`) | Baseplates, mounting flanges, wall plaques, flat trays. |
| **`Custom...` (`Shift+A`)** | Parametric dialog with full control | Set exact top & bottom cone radii, tube inner wall thickness, and triangle segment count! |

---

# Part II — Complete Guide to Every Transform & Modifier

This section explains **every transform in SandyR6**, what it actually does to your 3D object, and when to use it.

## 6. Spatial Transforms: Move, Rotate, Scale & Bake (`Transform` Tab)

Spatial transforms change **where an object sits, how it points, and how big it is** without permanently altering its internal triangle layout (until you click `Apply Transform`). You can edit them either **visually with 3D Gizmos** in the viewport OR **numerically in the `Transform` tab** (live updates as you type!).

### 6.1 Position / Translate (Move) — Hotkey **`G`**
- **What it does**: Slides the entire object linearly along **X (Red)**, **Y (Green)**, or **Z (Blue)** in millimeters without changing its size, shape, or orientation.
- **How to use it**:
  - Press **`G`** and drag the Red, Green, or Blue arrow in the viewport; OR type exact coordinates in `Transform -> Position (mm)`.
  - **Live Support Tracking**: If your model already has resin supports attached, moving it sideways in **X or Y** automatically shifts all support pins and pillars right along with it in real time!
- **When to use it**: Placing two parts so they overlap for a Boolean `Union`, positioning a cylinder where you want to drill a screw hole (`Subtract`), or centering parts on the Halot R6 build plate.

### 6.2 Rotation — Hotkey **`R`**
- **What it does**: Turns the object around the **X**, **Y**, or **Z** axis in degrees (`-360°` to `+360°`):
  - **Rot X (Pitch)**: Tilts the model forward/backward around the Red X axis.
  - **Rot Y (Roll)**: Tilts the model left/right around the Green Y axis.
  - **Rot Z (Yaw)**: Spins the model flat like a turntable on the build plate around the Blue Z axis.
- **How to use it**: Press **`R`** and drag the colored rings, or type exact angles (e.g., `45°`, `90°`, `180°`) in `Transform -> Rotation (deg)`. When multiple objects are selected, dragging the Rotate gizmo rotates the whole assembly together around its shared center!
- **Resin Printing Pro Tip**: Flat parts printed parallel to the build plate create huge suction against the resin vat. Rotating a flat object **`30°–45°` around X or Y** drastically lowers peel force and gives cleaner prints!

### 6.3 Scale & Exact `Size (mm)` — Hotkey **`S`**
- **What it does**: Makes the object larger or smaller along X, Y, and Z.
  - **`Scale` (`1.00 = 100%`)**: Multiplier (`2.0` = twice as big, `0.5` = half size).
  - **`Size (mm)`**: Direct physical millimeter dimensions of the bounding box! Typing `40.0 mm` into `Size X` automatically calculates the exact scale factor for you.
  - **`Uniform Scale / Size` checkbox**:
    - **Checked (recommended for finished models)**: Editing `X` scales `Y` and `Z` proportionally so circles stay circular and faces don't distort.
    - **Unchecked**: Stretches *only* the one axis you edit (great for turning a sphere into an oval egg, or widening a box into a shelf).
- **Quick Companion — `Fit to Halot R6`**: One click scales down any oversized model (proportionally), centers it at `(0, 0)`, and rests it cleanly on `Z = 0` inside the `82.62 × 130.56 × 160 mm` Halot R6 volume with a `2 mm` margin.

### 6.4 Drop to Build Plate (`Z = 0`) & Z-Lift
- **`Drop to Build Plate (Z=0)`** (`Transform` tab): Moves the object vertically so its lowest triangle touches `Z = 0.0 mm` exactly (eliminating floating gaps or parts sunk below the floor).
- **`Lift Model`** (`Supports` tab): Elevates the model to e.g. `Z = 5.0 mm` so resin supports have room to grow cleanly underneath it.

### 6.5 Grid Snap (`Snap 1mm` Toolbar Toggle)
- **What it does**: Quantizes gizmo mouse drags to clean steps:
  - Move snaps to **`1.0 mm`** steps
  - Rotate snaps to **`5.0°`** steps
  - Scale snaps to **`0.1×`** steps
- **When to use it**: Lining up mechanical parts, snapping walls flush against each other, or rotating cleanly to `45°` or `90°`.

### 6.6 Apply / Bake Transform (AVX) — *Very Important for Beginners!*
- **What it does**: Permanently multiplies every vertex `(x, y, z)` in the mesh by its current Position, Rotation, and Scale (using AVX 1.0), and resets the inspector back to `Pos=(0,0,0), Rot=(0,0,0), Scale=(1,1,1)`. Visually nothing moves, *but the mesh's internal axes now match the world!*
- **Why does this matter?** All deformers in the `Modifiers` tab (`Taper`, `Twist`, `Bend`, `Bulge`, `Shear`) operate along the mesh's **local** X/Y/Z axes. If you rotated a cylinder `90°` on its side and want to `Bend` it along its new upright direction, click **`Apply Transform (AVX)`** first so the deformer sees its new orientation!

---

## 7. Mesh Topology & Utility Transforms (Mirror, Subdivide, Cut, Repair, Merge)

These transforms modify the structure and triangle layout of your mesh directly (located in `Modifiers` and `Transform` tabs):

### 7.1 Mirror (`Mirror X`, `Mirror Y`, `Mirror Z`)
- **What it does**: Flips the object like a mirror reflection across the X, Y, or Z plane (e.g., turning a Left-hand ergonomic grip or Left bracket into a Right-hand counterpart!).
- **Smart Detail**: SandyR6 automatically reverses triangle winding after mirroring so your normals stay pointing **outward** (watertight, never inside-out).
- **Tip for Symmetric Pairs**: Press **`Ctrl+Shift+V`** (`Paste In Place`) or **`Shift+D`** to clone the Left part, then click **`Mirror X`** on the clone to get a matching Right part!

### 7.2 Subdivide Triangles (`1 -> 4`)
- **What it does**: Splits every triangle in your mesh into **4 smaller triangles** by inserting new vertices at the midpoint of every edge.
- **Why you MUST know this transform**: A brand-new `Box` only has corners at its top and bottom — it has *no vertices in the middle*! If you try to `Bend`, `Twist`, `Bulge`, `Spherize`, or `Wave`-displace a low-poly box, it cannot curve smoothly until you give it vertices to bend with.
- **Rule of Thumb**: Click **`Subdivide (1 -> 4)`** `2` or `3` times before running smooth curves (`Bend`, `Twist`, `Bulge`, `Spherize`, `Noise`). Watch triangle count in the status bar — `5,000–50,000` triangles is super smooth and lightweight for your 10 GB RAM budget.

### 7.3 Flip Normals
- **What it does**: Reverses the front/back facing direction of every triangle in the selected mesh.
- **When to use it**: If an imported file looks inside-out or shows **bright red** in `Normal Check` shading mode.

### 7.4 Repair & Weld
- **What it does**: Cleans up broken or imported meshes in one click:
  1. Welds duplicate vertices closer than `0.0001 mm` together (closing hairline cracks).
  2. Deletes zero-area degenerate sliver triangles.
  3. Cancels opposite-winding coincident internal cap triangles (especially helpful after merging models + supports!).
  4. Strips unreferenced vertices and automatically flips inverted closed meshes so volume is positive.
- **When to use it**: After importing downloaded `.stl`/`.obj` files from the internet, or whenever `Diag / HW` warns `NON-WATERTIGHT`.

### 7.5 Merge Selected / Merge All Visible
- **What it does**: Combines multiple separate Scene Outliner objects into a **single unified mesh** (baking each object's Position/Rotation/Scale into world space).
- **Difference vs Boolean `Union`**: `Merge` combines the triangles into one object instantaneously without re-cutting overlapping interior faces (ideal for non-overlapping parts or resin slicers that handle overlapping shells cleanly). Use Boolean **`Union (A+B)`** when you want overlapping interior walls completely removed into one clean outer skin.

### 7.6 Planar Cut / Slice
- **What it does**: Slices your 3D object cleanly along a flat mathematical plane (`X Plane`, `Y Plane`, or `Z Plane`) at the exact millimeter coordinate you specify (`Pos mm`).
- **Parameters**:
  - **`Keep Above (>=)`**: Checked keeps the upper/positive side; unchecked keeps the lower/negative side.
  - **`Cap Cut Face`**: Checked seals the open cut face with a flat solid cap so the half stays **watertight and printable**; unchecked leaves it open (useful for cutting the open top off a `Hollow Shell` cup or vase!).
- **Best Uses**: Cutting a sphere into a flat-bottomed dome (`Z Plane` at `0 mm`), slicing a huge model in two to fit the Halot R6 plate, or flattening an uneven bottom so it prints flat on `Z=0`.

---

## 8. Geometric Deformers & Sculpting Transforms (`Modifiers` Tab)

All deformers below use the **`Axis`** dropdown (`X`, `Y`, or `Z` — default `Z`, bottom-to-top) to choose the direction along which the transform acts. **Tip**: Always `Subdivide` low-poly primitives 2–3× first so curves look silky smooth!

### 8.1 Taper (AVX)
- **What it does**: Linearly shrinks (negative factor) or flares (positive factor) the object's cross-section from one end of the chosen axis to the other.
  - Example along `Z`: Bottom stays `100%` wide; top scales to `(1 + factor)`.
  - `factor = -0.5` → Top becomes half as wide (turns a `Box` into a trapezoid/keycap base, or a `Cylinder` into a frustum).
  - `factor = -1.0` → Top pinches to a sharp point (turns a `Box` into a pyramid, or `Cylinder` into a sharp cone).
  - `factor = +0.5` → Top flares 50% wider (funnel, chalice, megaphone).
- **Best Uses**: Keycap angled walls, tapered legs, funnels, cones, drafting angles for molds.

### 8.2 Twist
- **What it does**: Rotates cross-sections progressively along the chosen axis from `0°` at the start to `Angle°` at the far end — just like wringing out a towel or twisting a licorice stick.
- **Parameters**: `Angle (deg)` (`-720°` to `+720°`).
  - `90°` = subtle quarter-turn spiral.
  - `180°–360°` = dramatic twisted vase, corkscrew column, or braided handle.
- **Best Uses**: Spiral vases (combine with `Wave` fluting!), ergonomic twisted tool handles, decorative pillars, screw-like art forms.

### 8.3 Bend
- **What it does**: Curves a straight object smoothly into a circular arc along the chosen axis!
- **Parameters**: `Angle (deg)` (`-360°` to `+360°`).
  - `45°` = gentle curve (curved wall hook, horn tip, ergonomic grip).
  - `90°` = right-angle elbow / L-bracket / pipe elbow.
  - `180°` = U-shaped arch / horseshoe / C-hook / handle.
  - `360°` = curls a straight bar all the way around into a closed ring!
- **Best Uses**: Turning straight cylinders into curved horns/pipes/hooks, turning flat plates into curved shields, brackets, or arches.

### 8.4 Laplacian Smooth (AVX)
- **What it does**: Gently moves every vertex partway toward the average position of its neighboring vertices — like sanding sharp edges with fine sandpaper or melting wax slightly.
- **Parameters**:
  - `Iterations` (`1`–`20`): How many smoothing passes to run.
  - `Lambda` (`0.05`–`0.90`): Strength of each pass (`0.3` = gentle softening; `0.6` = heavy rounding).
- **Best Uses**: Rounding off harsh edges after `Noise` sculpting, softening low-poly transitions, creating organic pebbles, grips, or statues. *(Note: heavy smoothing slightly shrinks sharp corners.)*

### 8.5 Inflate / Normal Offset (AVX)
- **What it does**: Pushes every single surface vertex outward (`+mm`) or inward (`-mm`) straight along its own outward surface normal.
- **Difference vs `Scale`**: `Scale` multiplies size from the center (which shifts holes and distorts thin walls unevenly). **`Inflate / Offset`** adds or subtracts an **exact uniform millimeter skin** everywhere equally!
- **Best Uses**:
  - `+0.5 mm` to thicken a whole delicate miniature or armor piece evenly.
  - `-0.15 mm` to `-0.25 mm` on a pin or peg so it slides cleanly into a resin-printed hole (clearance tolerance!).

### 8.6 Hollow Shell (AVX)
- **What it does**: Converts a solid 3D object into a **watertight hollow shell** with an exact inner wall thickness (`Wall mm`, e.g., `2.0 mm`) by generating an inverted inner cavity offset inward along vertex normals.
- **Why it is huge for Resin Printing**:
  1. Cuts liquid resin consumption by **50%–80%**!
  2. Dramatically reduces cross-sectional suction force against the resin vat (preventing prints from snapping off supports!).
- **Workflow Tip**: Check **`Resin & Engineering Lab -> Strength`** first and click **`Send to Hollow Wall`** so your hollow wall is thick enough to handle real loads without warping or cracking. Remember to switch to **`X-Ray`** shading to inspect your hollow wall, and subtract 1–2 small `Cylinder` drain/vent holes near the lowest point (via Boolean `Subtract`) so uncured liquid resin can drain out during printing and you never form an unvented suction cup!

### 8.7 Spherize
- **What it does**: Blends every vertex smoothly from its current shape toward a perfect sphere enclosing the object.
- **Parameters**: `Factor` (`0.0` = unchanged, `0.5` = half-rounded "squircle" / rounded die / pebble, `1.0` = full sphere).
- **Best Uses**: Turning a subdivided `Box` into a super-clean rounded cube/dice/cushion (`0.35`–`0.60`), turning a `Cone` into a teardrop/acorn, or rounding harsh blocks into sleek modern housings.

### 8.8 Bulge / Pinch
- **What it does**: Swells the middle of the object outward (`+` positive strength) or squeezes the waist inward (`-` negative strength) along a smooth bell curve along the chosen axis, while keeping the top and bottom ends anchored!
- **Parameters**: `Strength` (`-0.90` to `+2.00`):
  - `+0.40` to `+0.80` (**Bulge**): Turns a cylinder into a barrel, vase, bottle, egg, or potion flask.
  - `-0.35` to `-0.65` (**Pinch**): Turns a cylinder into an hourglass, spool, waisted grip, or chess pawn stem.
- **Best Uses**: Vases, bottles, chess pieces, ergonomic tool grips, sculpted figurines, pulleys/spools.

### 8.9 Shear / Skew
- **What it does**: Slides cross-sections progressively sideways as you move along the chosen axis — turning vertical walls into slanted parallelograms while keeping the top and bottom faces flat and parallel!
- **Parameters**: `Amount` (`-2.0` to `+2.0`, sideways shift relative to height).
- **Best Uses**: Oblique cones, angled aerodynamic fins, slanted monitor/phone stands, angled wall brackets, stylized italic shapes.

### 8.10 Wave & Organic Noise Displace
- **What it does**: Sculpts surface relief directly onto the mesh by displacing vertices outward/inward in a pattern:
  - **`Wave (Fluted)`**: Creates crisp periodic vertical ribs, grooves, ripples, or gear-like flutes around the shape.
  - **`Organic Noise`**: Creates natural 3D procedural bumps, stone/rock textures, bark, terrain, or hammered metal finishes.
- **Parameters**:
  - `Amp (mm)`: Depth/height of the ridges or bumps in millimeters (`0.5`–`3.0 mm`).
  - `Freq`: Number of waves/flutes or detail frequency (`4`–`16`).
- **Best Uses**: Knurled/grippy knobs, fluted Greek columns, ribbed vases (combine `Wave` + `Twist`!), rocky miniature bases (`Noise` + `Smooth`).

### 8.11 Radial Polar Array
- **What it does**: Stamps **`N` copies** of your selected shape evenly around a `360°` circle of radius **`R (mm)`**, rotating each copy outward to face radially around the circle!
- **Parameters**:
  - `N` (`2`–`48`): Number of copies around the circle.
  - `R (mm)`: Distance from the center to each copy (`0 mm` rotates copies in place like star/propeller blades; `15 mm` arranges them in a ring!).
- **Best Uses**: Gear teeth (array 1 tapered box `N=16, R=12 mm`, then Boolean `Union` with a central cylinder!), bolt-hole patterns (array cylinders, then Boolean `Subtract` from a flange!), crowns, flower petals, fan blades, spoked wheels.

---

## 9. Boolean CSG Transforms: Combining & Carving Shapes (`A op B`)

**Boolean CSG** (Constructive Solid Geometry) is the secret superpower of CAD modeling — it lets you build almost any mechanical part by **welding** simple shapes together and **carving holes** out of them!

### How to Select Operands `A` and `B`
1. **Left-Click** your main object → it becomes **`A (Primary)`** (gold box, shown in `Modifiers -> Boolean CSG`).
2. **`Shift + Left-Click`** your second/cutter object → it becomes **`B (Secondary)`** (cyan box).
3. Make sure `A` and `B` **physically overlap** in 3D space (orbit around with `MMB` to verify!).
4. Click one of the three Boolean operations:

| Operation | Symbol | What It Does | Real-World Example |
|---|---|---|---|
| **`Union (A+B)`** | `A ∪ B` | Fuses `A` and `B` into **one single watertight solid**, removing hidden interior overlapping walls. | Welding gear teeth onto a hub, fusing a handle onto a mug, joining a base plate to a bracket. |
| **`Subtract (A-B)`** | `A \ B` | **Carves `B` out of `A`** like a cookie cutter or drill bit (`B` disappears, leaving its exact negative cavity inside `A`). | Drilling screw holes with a `Cylinder`, cutting cable slots with a `Box`, carving a magnet pocket or drain hole! |
| **`Intersect (A&B)`** | `A ∩ B` | Keeps **ONLY** the region where `A` and `B` overlap, discarding everything else. | Creating rounded bevels on a cube by intersecting a `Box` with a slightly larger `Sphere`! |
| **`Swap A <-> B`** | `A ↔ B` | Swaps which object is `A` and which is `B` (useful if you accidentally selected the drill bit first before `Subtract`). | Instant fix if you picked `[B]` and `[A]` backwards. |

> **Beginner CSG Checklist**: Both `A` and `B` should be watertight solids (all built-in primitives are!). Avoid lining up two flat faces at the *exact* same millimeter when subtracting — extend your cutting cylinder `1–2 mm` past the top and bottom of the wall so it punches cleanly all the way through!

---

# Part III — Step-by-Step Beginner Projects

## 10. Three Guided Projects (From Zero to Printed & Post-Cured Halot R6 Part)

### Project 1 (Absolute Beginner): Build an Angled Desk Phone Stand
*Skills practiced: Primitives, Position, Rotate, Scale, Boolean Union & Subtract, Drop to Plate.*

1. **Clear the starter scene**: Press **`Ctrl+N`** (`File -> New Scene`).
2. **Create the flat base**:
   - Left dock `Add Primitives`: Set `X = 55`, `Y = 70`, `Z = 5 mm` → click **`Box`**.
   - Rename it (`F2`) to `Base`.
3. **Create the slanted backrest**:
   - Set `X = 55`, `Y = 6`, `Z = 75 mm` → click **`Box`**, rename to `Backrest`.
   - In **`Transform`**: Set `Pos Y = 12 mm`, `Pos Z = 36 mm`, `Rot X = -20°` (tilts backward comfortably for viewing).
4. **Create the front lip (keeps phone from sliding off)**:
   - Set `X = 55`, `Y = 5`, `Z = 14 mm` → click **`Box`**, rename to `Front Lip`.
   - Set `Pos Y = -32 mm`, `Pos Z = 9 mm`.
5. **Weld all three pieces into one solid (`Union`)**:
   - Left-click `Base` (`[A]`), `Shift + Left-Click` `Backrest` (`[B]`) → `Modifiers -> Union (A+B)`.
   - Left-click the merged stand (`[A]`), `Shift + Left-Click` `Front Lip` (`[B]`) → `Union (A+B)`.
6. **Carve a charging-cable slot (`Subtract`)**:
   - Spawn a `Box` with `X = 16`, `Y = 30`, `Z = 24 mm`. Move it to `Pos Y = -30`, `Pos Z = 14 mm` so it passes cleanly through the center of `Front Lip`.
   - Left-click your stand (`[A]`), `Shift + Left-Click` the slot box (`[B]`) → click **`Subtract (A-B)`**!
7. **Check & Save**:
   - Click **`Drop to Build Plate (Z=0)`** in `Transform`.
   - Open **`Diag / HW`**: Confirm green **`WATERTIGHT / PRINTABLE`**.
   - Press **`Ctrl+S`** to save as `phone_stand.stl`!

---

### Project 2 (Sculpting & Structural Strength): Load-Bearing Fluted Container
*Skills practiced: Subdivide, Bulge, Wave Displace, Twist, Engineering Lab Strength v2 (N/kg), Hollow Shell, Planar Cut.*

1. Press **`Ctrl+N`**. Spawn a **`Cylinder`**: `X = 45`, `Y = 45`, `Z = 60 mm`.
2. Switch to **`Wireframe Overlay`** in the toolbar so you can see the triangles.
3. Open **`Modifiers`**: Click **`Subdivide Triangles (1 -> 4)`** **2 times** so the cylinder has plenty of smooth triangles.
4. **Sculpt a vase profile (`Bulge`)**: Axis = `Z`, Bulge Strength = `+0.35` → click **`Bulge / Pinch`**.
5. **Add spiral ribs (`Wave` + `Twist`)**:
   - Mode = `Wave (Fluted)`, `Amp = 1.2 mm`, `Freq = 12` → click **`Displace`**.
   - `Twist Angle = 45°` → click **`Twist`**.
   - Switch shading back to **`Solid Smooth`** — admire your sculpted ribbed vessel!
6. **Check Adequate Wall Thickness in Newtons & Kilograms (`Resin & Engineering Lab -> Strength`)**:
   - Ensure the bottom **`Resin & Engineering Lab`** dock is visible (press **`F6`** if hidden) and select the **`Strength`** tab.
   - Select your **Creality Resin** (e.g., `Creality ABS-Like 2.0 Tough (~500 mPa.s)`), set **Post-Cure State** = `Standard UV Post-Cure (100%)`, **Load Duration** = `Sustained Static Creep (-38%)`, and **Service Temp** = `24 °C`.
   - Click **`Read Dimensions From Selected Model`**, choose `Hollow Tube / Pipe / Sleeve`, set Target Load = **`3.0 kg`** (`29.4 N`), and read the recommended wall thickness (e.g., **`2.0 mm`**).
   - Click **`Send to Hollow Wall`** — this automatically copies the safe wall thickness into `Modifiers -> Hollow Shell`!
7. **Hollow the container & open the top**:
   - Open **`Modifiers`** → click **`Hollow Shell`** (uses your exact safe wall thickness!). Switch to **`X-Ray`** shading to inspect the clean inner wall!
   - Under **`Planar Cut / Slice`**: Set `Z Plane`, `Pos = 55 mm`, **uncheck** `Keep Above (>=)` (keep the bottom), **uncheck** `Cap Cut Face` (leave top open!) → click **`Execute Planar Cut`**.
   - Click **`Repair & Weld`** and verify **`WATERTIGHT / PRINTABLE`** in **`Diag / HW`**!

---

### Project 3 (Complete End-to-End Halot R6 Workflow): Support, Slice, Send Over Offline WiFi & Post-Cure
*Skills practiced: Anti-Snap v2, Resin Blending, Auto + Manual Supports, Exposure Time v2, `.cxdlpv4` Slicing, SandyR6 Companion Offline WiFi Send & Live Monitoring, Post-Cure Engine & 3D UV Light Source Simulator.*

1. **Orient the model to cut vat suction**:
   - Open your finished model (such as `phone_stand.stl` from Project 1 or any `.stl`/`.obj`).
   - Select it and rotate **`30°–40°` around X or Y** so no large flat bottom lies parallel to the FEP film.
   - Click **`Transform -> Fit to Halot R6`** if it needs centering inside `82.62 × 130.56 × 160 mm`.
2. **Run Anti-Snap Engine v2 (`Resin & Engineering Lab -> Anti-Snap`, `F6`)**:
   - Choose your bottle under **Creality Resin** (e.g., `Creality Plant-Based PLA (~320 mPa.s)`) — OR check **`Enable Custom Resin Mix (% Blend)`** and click **`30 PLA/70 Std`** if you mix 30% Plant-Based PLA with 70% Standard UV!
   - Enter your real workshop **Temp / Hum** (e.g., `22 °C` / `45 %RH`), **Vat / FEP Age** (e.g., `Standard FEP`, `20 prints`), **Pigment** (`Standard Gray`), **Cavity / Vent** (`Solid Model` or `Hollow + Drain/Vent Holes`), and **Tilt** (`35 deg tilt`).
   - Read the **Vat-Stick Risk Badge** and **Top Risk Driver**, then click **`Apply Thickness to Supports`** and **`Apply Safe Lift to Halot R6`**.
3. **Generate & reinforce supports (`Supports` Tab)**:
   - Click **`+ All (Auto Supports)`** — SandyR6 lifts the model (`Z = 5.0 mm`), detects islands & overhangs, and builds anti-snap pillars, X-cross-bracing, and a beveled skate raft!
   - Press **`P`** (`Manual Add Support`) and check the red overhang zones: hover over critical bottom corners until you see a **green** build-plate preview line, then **Left-Click** to reinforce them (or **`Ctrl+Left-Click`** to delete an unneeded pin).
4. **Calibrate exposure (`Resin & Engineering Lab -> Exposure Time`)**:
   - Your Creality resin preset (or `%` blend), pigment, temp, humidity, and FEP age are already synced automatically!
   - Confirm your **UV Intensity** (`5.0 mW/cm²` for Halot R6) and **LCD / UV Age** (`hrs`).
   - Review the **Jacobs' Working Curve** normal/bottom exposure and click **`Apply Recommended Exposure & Lift to Halot R6`**.
   - Glance at the **`Print Est.`** tab on the right dock to verify total print time, resin `mL`/`g`, and cost.
5. **Slice & verify `.cxdlpv4` (`Halot R6` Tab or `Ctrl+L`)**:
   - Click **`Slice & Preview Layers...`**, scrub through the layers to verify every island sits on a support tip, then click **`Save .cxdlpv4 File...`** (e.g., `phone_stand_r6.cxdlpv4`).
6. **Beam & monitor 100% offline with `sandyr6-companion`**:
   - Launch `./build/sandyr6-companion` (or open **SandyR6 Companion** on your Android phone).
   - Keep **`Strict LAN-Only`** checked, click **`Scan WiFi`** (or type your Halot R6 IP on port `18188`), enter your 1–8 character **HALOT BOX Password**, and click **`Connect`**.
   - Drag and drop `phone_stand_r6.cxdlpv4` into the left panel — verify the green **`CRC32 OK`** badge and optionally click **`Find Peak Peel Layer`** to double-check suction!
   - Click **`Send & Start Print`**! Watch the **Hero Print HUD** (`REMAINING TIME`, `CURRENT LAYER`, and remaining-time-referenced `ELAPSED (PRINT)`), the **3D Model Miniature**, and the **Current Layer Slice** track your real print layer-by-layer!
7. **Post-cure safely (`Post-Cure` & `UV Simulator` Tabs)**:
   - After washing and thoroughly drying your printed part, click **`Resin & Engineering Lab -> Post-Cure`**.
   - Your selected 3D model's exact volume, surface area, characteristic thickness ($2V/A$), and self-shadowing complexity ($\Psi$) are read automatically!
   - If you use a commercial station (like `Creality UW-02 / UW-03`), pick it and read your **Average Cure Time**, **Safe Window**, and flip/cool-down schedule.
   - If you use a **DIY 405 nm UV LED lamp**, switch to the **`UV Simulator`** tab! Position your virtual 405 nm lamp at `(X, Y, Z)` mm (e.g., `Front 45°`), set its optical wattage (`6.0 W`), beam angle (`±55°`), and foil bounce (`15%`), inspect the live **3D UV Irradiance Heatmap** in the viewport for dark indigo shadow pockets, toggle **`360° Turntable Rotation Avg`** if you use a turntable, and click **`Sync to Post-Cure (DIY UV Lamp)`** for an exact DIY cure timer!

---

# Part IV — Production Tools, Resin & Engineering Lab, Slicing & Companion

## 11. Clipboard, Duplicate & Auto Copy (Fill Build Plate)

### Copy, Cut, Paste & Duplicate
- **`Ctrl+C` (Copy)** / **`Ctrl+X` (Cut)**: Copies or cuts single or multi-selected objects (including attached resin support pins) to the RAM-checked clipboard.
- **`Ctrl+V` (Paste)** / **`Shift+D` (Duplicate)**: Pastes/clones offset by `+15 mm` in X, automatically rebuilding cloned support meshes.
- **`Ctrl+Shift+V` (Paste In Place)**: Pastes at the exact original coordinates (ideal for mirroring in place or creating a matching Boolean cutter).

### Auto Copy / Fill Build Plate (`Ctrl+Shift+D`)
Open via **`Edit -> Auto Copy / Fill Build Plate...`**, **`Ctrl+Shift+D`**, or **`Transform -> Auto Copy / Fill Plate...`**:
- **`Auto-Fill Build Plate (Max Fit)`**: Calculates the maximum `(Cols × Rows)` grid fitting inside the Halot R6 (`82.62 × 130.56 mm`) or `220×220 mm` build plate minus margin — with **`Auto-rotate 90 deg around Z`** automatically testing `0°` vs `90°` to pack more copies!
- **`Fixed Copy Count (Add N Copies)`**: Adds `1–200` copies in a balanced grid.
- **`Custom Grid (Cols × Rows)`**: Explicit `X × Y` matrix (`1..32 × 1..32`).
- Supports multi-selected assemblies and clones/shifts resin supports with every copy in a single Undo step.

---

## 12. Opening, Saving & Exporting `.stl` and Blender `.obj` Files

### Opening & Importing
- **`Ctrl+I` (`Open / Import STL / OBJ...`)**: Auto-detects Binary/ASCII `.stl` (millimeters, vertex-welded, comma-locale safe) and Blender `.obj` (auto-splits `o`/`g` components into separate Outliner objects, triangulates quads & concave n-gons).
- **`Ctrl+O` (`Import Blender OBJ (Options)...`)**: Convert Blender Y-Up → Z-Up (`+90° X`), apply unit scale (`mm ×1`, `cm ×10`, `inches ×25.4`, `meters ×1000`), and choose component split vs merge.
- **`File -> Convert OBJ to STL...`**: 1-click converter dialog.

### Saving & Exporting
- **`Ctrl+S` (`Save`)**: Saves directly back to the active `.stl` or `.obj` file (opens Save As on first save).
- **`Ctrl+Shift+S` (`Save As (.stl / .obj)...`)**: Choose **Binary STL**, **ASCII STL**, **Wavefront OBJ (Blender Z-Up)**, or **Wavefront OBJ (Blender Y-Up)**. `.obj` preserves individual `o <name>` components.
- **`File -> Save Selected As (.stl / .obj)...`**: Saves only selected object(s).
- **`Ctrl+E` / `Ctrl+Shift+E`**: Quick Export Selected / Export All Merged `.stl`.

---

## 13. Supports Engine v3 — Resin Supports (`Supports` Tab)

Switch to the **`Supports`** tab in the right dock to generate, verify, and manually edit MSLA supports. **Supports Engine v3** (introduced in **v0.7**) was rebuilt from the ground up to eliminate partially built keycaps, miniatures, and thin-walled resin prints:

- **Supports Engine v3 Presets**:
  - **`Fine/Keycap`** *(new in v0.7)*: Purpose-built for keycaps, miniatures, and thin shells (`0.35 mm` clean-breakaway tips, `0.95 mm` slim shafts, `2.0 mm` effective spacing, Y-branch tree merging, leading-edge rails, and 2D slice verification enabled).
  - **`Light`** / **`Medium`** / **`Heavy`**: Classic Chitubox-compatible profiles for light detail, general parts, and heavy mechanical prints.
- **Quick Engineering Jump**: Click **`Open Anti-Snap Engine (Engineering Lab)...`** to jump straight to Tab 1 of the bottom Engineering Lab dock to size supports scientifically for your resin & room temperature.
- **Overhang Detection & Z-Lift**:
  - `Z-Lift Height` (`0–40 mm`, default `5.0 mm`) + **`Lift Model`** button.
  - `Overhang Angle` (`10–80°`, default `45°`), `Base Spacing` (`1.5–25 mm`), `Support Density` (`10–100%`), and **`Highlight Overhangs (Red)`** live shader preview.
- **Pillar Geometry**: Fine-tune `Top Tip Diam`, `Top Neck Len`, `Contact Depth`, `Mid Shaft Diam`, `Bottom Foot Diam`, and `Bottom Foot H`. All pillars are generated as **seamless single-skin stitched watertight tubes** (zero internal overlapping sphere caps or detached knee shards).
- **Structure, Build Plate & v3 Engine Toggles**:
  - **`Touch Build Plate Only`**: Multi-stage 12-direction steep dog-leg routing with **5-ray physical shaft clearance** so shafts never graze or fuse into thin walls or keycap cross-stems.
  - **`Auto X-Cross-Bracing`**: Connects tall adjacent full trunks with diagonal X-braces to stop lateral wobble during vat peel.
  - **`Add Beveled Skate Raft`**: Adds a chamfered `Z = 0` raft for rock-solid plate adhesion and easy spatula removal.
  - **`v3 Slice-Verified Auto-Heal + Suction Check`**: After placing pins, runs a fast coarse 2D Non-Zero Winding slice scan over your model + supports, **automatically injects anchor pins at any surviving floating islands**, reports **`Remaining Floating Islands: 0`** in the green verification banner, and raises an amber **`⚠ SUCTION CUP`** alert if an enclosed air cavity (such as a flat-oriented keycap underside) will trap resin vacuum on the FEP!
  - **`v3 Y-Branch Tree Merging`**: Automatically merges tight neighboring pins (`0.85–3.6 mm` apart) into shared trunks so tight cavities aren't overcrowded with redundant pillars and skate feet.
  - **`v3 Leading-Edge / Thin-Rim Stabilizer Rails`**: Detects sharp dihedral overhang rims (`> 60°` crease, like tilted keycap skirts) and places tight stabilizer pins along rising edges so starter corners never curl or delaminate.
  - **`v3 Zero-Drop Internal Mini-Support Fallback`**: If a true enclosed floating island has zero clear exit path to the build plate, places a slim breakaway internal pin instead of silently dropping the island to fail in the vat.
- **Assembly / Group-Aware Auto Supports (`+ All`)**:
  - Connected **Overhang-Patch Clustering** preserves 100% of fine high-poly mesh overhangs (such as 24,576-triangle Blender keycaps), paired with strictly downward mesh-connected geodesic cantilever filtering.
  - Whenever multiple objects are selected or belong to the same **`▣ Group`** in the Scene Outliner (e.g. a 4-component Blender keycap OBJ), sibling meshes are automatically included as collision & anchor geometry so top-dish pillars never shoot through the stem or skirt!
- **Manual Add (`P`) & Manual Delete (`-Support`)**: Live routed hover preview (**Green** = clear to build plate, **Cyan** = model-to-model anchor, **Red** = blocked/too low/upward-facing). Left-click to place; **`Ctrl+LMB`** inside Manual Add deletes the nearest pin.
- **Standalone & Unify Tools**:
  - **`Copy Supports as Object`**: Clones the locked `[Supports]` mesh into an independent unlocked editable 3D object (`<Model> Supports (Standalone)`).
  - **`Merge & Repair w/ Model`**: Unifies a model + its supports (or multi-selected standalone supports + model) and runs `Repair & Weld` into one watertight solid in a single Undo step.

> **Best Practice for Keycaps & Hollow Cups**: Tilt your keycap **`35°–45°`** (so the hollow cavity opens downward and the v3 suction-cup warning disappears), select **`Fine/Keycap`**, click **`+ All (Auto Supports)`**, confirm **`Remaining Floating Islands: 0`** in the green banner, then slice to `.cxdlpv4`!

---

## 14. Resin & Engineering Lab (`F6`) — Complete Guide to All 5 Physics Tabs

Press **`F6`** (or click **`Engineering Lab (F6)`** in the top toolbar) to show or hide the dedicated **Resin & Engineering Lab** dock at the bottom of the window.

All **5 tabs** run Sandy Bridge **AVX 1.0** (Desktop) / **ARM64 NEON** (Android) vectorized physics models and **stay automatically synchronized**: selecting a **Creality Resin Preset** or enabling a **Custom `%` Resin Blend** in any tab instantly updates the material chemistry, viscosity, density, strength, and post-cure kinetics across the entire lab!

### 14.1 Tab 1 — Anti-Snap Engine v2 (Creality Resins, `%` Blend Mixer & 13 Physical Factors)

Prevents the #1 resin printing failure: **models snapping off support tips and sticking as flat pancakes on the FEP vat film!**

#### Creality Resin Presets & Custom `%` Resin Blend Mixer
- **11 Built-In Creality Resin Presets** (plus `Generic Chemistry` fallback with 9 generic types):
  1. `Creality Standard UV (~280 mPa.s)`
  2. `Creality Standard Plus Rigid (~350 mPa.s)`
  3. `Creality Plant-Based PLA (~320 mPa.s)`
  4. `Creality Water-Washable (~260 mPa.s)`
  5. `Creality Water-Washable Plus (~280 mPa.s)`
  6. `Creality ABS-Like (~420 mPa.s)`
  7. `Creality ABS-Like 2.0 Tough (~500 mPa.s)`
  8. `Creality 8K High-Precision (~250 mPa.s)`
  9. `Creality Fast / High-Speed (~85 mPa.s)`
  10. `Creality Tough / Engineering (~480 mPa.s)`
  11. `Creality Flexible / Elastomeric (~550 mPa.s)`
- **Custom `%` Resin Blend Mixer**:
  - Check **`Enable Custom Resin Mix (% Blend)`** to mix up to **3 Creality resins** by percentage (automatically normalized if percentages don't sum to 100%). For example: **30% Creality Plant-Based PLA + 70% Creality Standard UV** computes blended viscosity (Arrhenius log-mixing), green strength, density, exposure constants, post-cure dose, and mechanical modulus!
  - **4 Quick-Mix Presets**:
    - **`30 PLA/70 Std`**: Low-odor, easier-peeling everyday mix.
    - **`50 PLA/50 Std+`**: Higher rigidity with reduced odor.
    - **`20 ABS2/80 Std`**: Budget toughness boost for miniatures & thin edges.
    - **`15 Flx/85 ABS2`**: Classic impact-resistant "drop-proof" tabletop/mechanical blend.

#### The 13 Physical Factors Modeled
| # | Input / Factor | Where Set | What It Does Physically |
|---|---|---|---|
| 1 | **Resin Chemistry / `%` Blend** | `Creality Resin` / Blend Mixer | Sets base viscosity (`mPa·s`), green-state tensile strength (`MPa`), and density (`g/mL`). |
| 2 | **Room / Vat Temp (`10–38 °C`)** | `Temp / Hum` | Cold resin thickens exponentially (Arrhenius law), multiplying viscous suction against the FEP. |
| 3 | **Relative Humidity (`20–90 %RH`)** | `Temp / Hum` | High humidity (>65% RH) slightly plasticizes green photopolymer, especially Water-Washable & Plant-Based resins. |
| 4 | **Vat Release Film** | `Vat / FEP Age` | `Standard FEP` (baseline), `Worn/Cloudy FEP (+24% peel)`, `nFEP / PFA (-18% peel)`, `ACF Matte (-28% peel)`. |
| 5 | **FEP Age (`0–250 prints`)** | `Vat / FEP Age` | Tracks micro-scratches & stretch that raise adhesion and require taller lift height to peel cleanly. |
| 6 | **Pigment / Color** | `Pigment` | `Clear / Translucent`, `Light / White`, `Standard Gray`, `Dark / Black` (affects green-state cure depth & tip stiffness). |
| 7 | **Cavity / Venting** | `Cavity / Vent` | `Solid Model`, `Hollow + Drain/Vent Holes (-22% peel)`, or **`Hollow UNVENTED Suction Cup (+55%!)`** (triggers critical suction warning!). |
| 8 | **Model Tilt Angle (`0–60°`)** | `Tilt / Exp` | Flat horizontal surfaces (`0–10°`) pull a huge cross-section at once; `30–45°` peels gradually. |
| 9 | **Exposure Margin (`-25%..+25%`)** | `Tilt / Exp` | Under-exposed prints (`-%`) have soft green support tips that snap easily; over-exposed (`+%`) adhere harder to FEP. |
| 10 | **Layer Height (`mm`)** | Synced from `Halot R6` tab | Thinner layers cure crisper tips; thicker layers (`0.08–0.10 mm`) carry higher peel volume per step. |
| 11 | **Active Lift Speed (`mm/min`)** | Synced from `Halot R6` tab | Faster lift spikes hydrodynamic Stefan suction force quadratically in viscous resin. |
| 12 | **Active Light-Off Rest (`s`)** | Synced from `Halot R6` tab | Short rest times don't let thick resin finish flowing out before UV fires, causing blooming & weak tip necks. |
| 13 | **Selected 3D Model Geometry** | Auto-measured from Viewport | Automatically measures the selected model's XY footprint (`mm²`), volume (`mL`), Z height (`mm`), and current pin count! |

#### How to Read the Output & Act on It
- **Vat-Stick Risk Badge**: Color-coded **`LOW`** (green), **`MODERATE`** (amber), **`HIGH SNAP RISK`** (orange), or **`CRITICAL`** (red) with exact peel multiplier (`e.g., 1.85x peel load`).
- **Top Risk Driver**: Calls out the single biggest culprit (e.g., *Unvented Suction Cup*, *Cold Viscous Resin*, or *Worn FEP*) so you know what to fix first.
- **Pin Budget & Peel Force**: Compares your placed pins against `Rec. Min Pins` using single-tip green capacity (`N`) vs. estimated layer peel force (`N`) at the target safety factor (`~2.2×`).
- **AVX Temp Curve `[14/18/22/26 °C]`**: Shows how much thinner your support tips can be (leaving smaller marks!) simply by warming your room or resin vat!
- **1-Click Actions**:
  - **`Apply Thickness to Supports`**: Copies recommended tip, contact depth, mid-shaft, foot, brace diameter, density, spacing, bracing, and raft settings into the `Supports` tab — **and immediately thickens & rebuilds existing pins** on your selected model (with full Undo!).
  - **`Apply Safe Lift to Halot R6`**: Sends the peel-safe lift height, lift speed, bottom lift speed, and light-off rest delay straight to the `Halot R6` slicer tab.

---

### 14.2 Tab 2 — Exposure Time v2 (Jacobs' Working Curve, FEP/LCD Aging & Calibration)

Computes scientifically grounded bottom and normal UV exposure times using **Jacobs' Working Curve**:
$$t_{\text{exp}} = \frac{E_c}{I_{\text{eff}}} \cdot \exp\!\left(\frac{C_d}{D_p}\right)$$

#### Inputs
- **Creality Resin / `%` Blend Sync**: Automatically synced with Tab 1 (or check **`Use Active Custom Mix (% Blend from Anti-Snap Tab)`**).
- **Pigment / Color**: Synced with Anti-Snap (`Clear` cures deeper; `Dark / Black` absorbs 405 nm UV faster, lowering $D_p$ and needing longer exposure).
- **Resin Density (`g/mL`)**: Auto-populated from the active Creality preset (editable in Generic mode — check your bottle label, typically `1.08–1.20 g/mL`). Also drives exact gram weight in **`Print Est.`**.
- **Resin Temp (`10–38 °C`)** & **Humidity**: Synced with Anti-Snap; cold resin slows photopolymerization kinetics and needs slightly more exposure + longer Light-Off rest.
- **UV Intensity (`1.0–20.0 mW/cm²`)**: Default **`5.0 mW/cm²`** (Creality Halot R6 405 nm integral light source). Can also be populated directly from Tab 5's **3D UV Simulator**.
- **LCD / UV Age (`0–3000 hrs`)** + **FEP Age**: Models real-world optical attenuation (~10% UV decay per `1000` printing hours plus cloudy/worn FEP transmission loss), showing you **Effective UV (`mW/cm²`)** reaching the resin!

#### Outputs & 1-Click Action
- Shows active resin/blend fluid viscosity (`mPa·s`), density, effective UV, **Recommended Normal Exposure (`s`)**, **Bottom Exposure (`s`) & Bottom Layers**, **Light-Off Delay (`s`)**, **Lift Height & Speed**, Jacobs constants (`Ec`, `Dp`, target cure depth `Cd`), and an **8-layer AVX calibration curve** (`0.02 / 0.03 / 0.05 / 0.08 / 0.10 mm`).
- Click **`Apply Recommended Exposure & Lift to Halot R6`** to load every single parameter into the `Halot R6` slicer tab in one click!

---

### 14.3 Tab 3 — Structural Strength v2 (8 Figures, Newtons & kg, Post-Cure, Creep & HDT)

Tells you **how thick to make a functional 3D part** and **exactly how much load it handles in Newtons (`N`) and kilograms (`kg`)** before bending too far or snapping.

#### Inputs
- **Creality Resin / `%` Blend Sync**: Uses full post-cured flexural strength, tensile strength, compressive strength, Young's modulus ($E$), elongation, and **Heat Deflection Temperature (HDT)** for every Creality preset or custom `%` blend!
- **Post-Cure State**:
  - `Green / Uncured (~40% strength)` — fresh off the build plate before UV curing.
  - `Standard UV Post-Cure (100%)` — normal wash & cure baseline.
  - `Optimal UV + Heat 50 C (+12%)` — peak crosslink density for mechanical parts.
  - `Over-Cured / Brittle (-10%, +SF)` — warns against brittle fracture & increases required safety factor!
- **Load Duration**:
  - `Short-Term / Momentary (100%)` — brief lift or test load.
  - `Sustained Static Creep (-38%)` — shelves, hooks, and brackets holding weight 24/7 (photopolymers slowly creep under constant load!).
  - `Cyclic / Repeated Flex (-42%)` — clips, hinges, latches, and vibrating mounts (fatigue derating).
  - `Impact / Drop Shock (Ductility)` — penalizes brittle rigid resins and rewards high-elongation blends like `15 Flx/85 ABS2`!
- **Service Temp (`0–75 °C`)**: Compares operating temperature (e.g., `55 °C` inside a parked car) against the resin's **HDT** and applies thermal softening derating automatically!
- **8 Geometric Figures**:
  1. `Flat Plate / Beam / Shelf` (3-point bending & axial)
  2. `Cantilever Arm / L-Bracket` (fixed-end bending — 4× higher stress than a supported beam!)
  3. `Hollow Box / Enclosure` (clamped panel bending & wall buckling)
  4. `Solid Cylinder / Rod / Pin` (diameter bending & Euler column buckling)
  5. `Hollow Tube / Pipe / Sleeve` (annular section modulus & thin-wall local buckling)
  6. `Cone / Frustum / Tapered Post` (tapered bending & axial crushing)
  7. `Hollow Sphere / Dome / Shell` (Zoelly thin-shell buckling & membrane yield)
  8. `Torus / Ring / Handle` (Castigliano curved-beam ring pull/crush)
- **Load Mode & Orientation**: Choose `Bending / Flexural`, `Compression / Buckling`, `Axial Tension / Pull`, or `Combined Worst-Case`, plus print orientation (`XY In-Plane 100%`, `Angled 45 deg 92%`, `Z Across Layers 82%`).
- **Dimensions (`L / W(D) / H`), `Wall / SF`, and Linked Target Load (`kg` ↔ `N`)**: Typing in either kilograms or Newtons (`1 kg = 9.80665 N`) updates the other instantaneously.

#### Outputs & 1-Click CAD Actions
- **Status Badge**: **`ADEQUATE`** (green), **`MARGINAL`** (amber), or **`UNDER-THICK / WOULD BREAK`** (red).
- **Headline & Breakdown**: Displays **Adequate Thickness (`mm`)**, minimum anti-warp printable wall, **Safe & Breaking Loads in `N` and `kg`** across Bending, Compression, and Tension, elastic deflection (`mm`), achieved vs. target Safety Factor, real-world combined derating `%`, and an **AVX Thickness Curve**.
- **3 Time-Saving CAD Buttons**:
  - **`Read Dimensions From Selected Model`**: Auto-detects the shape type and fills `L / W / H` & initial wall thickness straight from your selected 3D model!
  - **`Use Recommended Thickness`**: Sets the calculator's Wall spinbox to the exact adequate thickness so you can inspect the updated safety margin and deflection.
  - **`Send to Hollow Wall`**: Copies the recommended safe wall thickness straight into **`Modifiers -> Hollow Shell`**!

---

### 14.4 Tab 4 — Average Post-Cure Time Engine (Auto Geometry, Cure Methods & Safe Window)

Under-cured resin stays tacky, weak, and skin-irritating; over-cured resin turns brittle, warps, cracks, or yellows. Tab 4 calculates the **exact safe post-cure time** for your specific 3D model, resin, and UV lamp!

#### Inputs
- **Creality Resin / `%` Blend & Pigment**: Synced with the lab (`Clear` cures fast but yellows easily; `Dark / Black` needs `+28%` longer cure time to penetrate deeper).
- **UV Cure Source (6 Presets + Custom `mW/cm²`)**:
  - `Creality UW-02 / UW-03 (22 mW/cm²)`
  - `Standard 405nm Station (14 mW/cm²)`
  - `Compact / Budget UV Box (8 mW/cm²)`
  - **`DIY 405nm LED Lamp (4.5 mW/cm²)`** — *auto-links live with Tab 5's 3D UV Simulator!*
  - `Direct Sunlight (~3.5 mW/cm²)`
  - `Custom UV Irradiance` (`0.5–150 mW/cm²`)
- **Cure Method (4 Modes)**:
  - **`Dry Air (Rotating Turntable)`**: Standard everyday curing.
  - **`Submerged in Water (O2-Free, Faster & Tack-Free)`**: Eliminates oxygen inhibition on the surface for a silky, zero-tack finish in less time!
    > **Automatic Water-Washable Protection**: If your active resin or `%` blend contains **Creality Water-Washable / Water-Washable Plus**, SandyR6 automatically flags **`NOT COMPATIBLE (Water-Washable cracks!)`** and displays a red **`HIGH CRACK / SOAK / OVER-CURE HAZARD`** warning! Never water-cure water-washable resin.
  - **`Heated UV Chamber (45–60 C, Max Crosslink)`**: Combines heat + 405 nm UV for peak mechanical strength and HDT.
  - **`Stationary Lamp / Manual Flip (+28% Time)`**: Accounts for uneven single-sided illumination when you flip the part by hand.
- **Target Goal**: `Balanced Everyday Cure (1.0x)`, `Max Mechanical Strength (1.35x)`, or `Low-Yellowing / Clear Cosmetic (0.78x)`.
- **Part Geometry & Auto-Read**:
  - Leave `Wall` at **`Auto (Model)`** (`0.0 mm`) and click **`Auto-Read Selected 3D Model`** (also updates live as you select objects!). SandyR6 computes exact volume $V$, surface area $A$, **characteristic thickness** $t_{\text{char}} = 2V/A$, and **self-shadowing complexity** $\Psi$ (how deeply recesses and overhangs block UV light!).
  - Or manually choose `Solid Part`, `Hollow (With Drain Holes — Needs Interior UV)`, `Thin-Walled / Miniature (< 2 mm)`, or `Thick Structural (> 8 mm, Staged Cycles)`.
- **Chamber Temp (`10–65 °C`) & Green-State Print Exposure Margin (`-25%..+25%`)**: Under-exposed green prints automatically receive extra post-cure dose.

#### Reading the Output
- **Risk Badge**: **`OPTIMAL CURE WINDOW`** (green), **`WATCH YELLOWING / GEOMETRY`** (amber), or **`HIGH CRACK / SOAK / OVER-CURE HAZARD`** (red).
- **Headline**: Shows **Average Cure Time**, **Safe Window (`min – max`)**, and either a **Flip / Rotate interval** OR **Staged Cool-Down Cycles** (`e.g., 3 cycles × 3m 00s — cool 2 min between`) for thick >8 mm parts to prevent exothermic thermal cracking!
- **Method Comparison**: Compares `Dry Air`, `Water-Submerged`, and `Heated Chamber` side-by-side.
- **8-Point AVX Cure Curve vs. Thickness**: Instant lookup table for **`1 / 2 / 3 / 4 / 6 / 8 / 10 / 15 mm`** walls.

---

### 14.5 Tab 5 — 3D UV Light Source Simulator (405 nm Raycast Heatmap & DIY Lamp Sync)

Using a DIY 405 nm UV lamp, flashlight, or homemade foil-lined curing box? Tab 5 traces real 3D rays (accelerated with **AVX 1.0** on desktop and **ARM64 NEON** on Android) from a virtual UV lamp onto every triangle of your selected 3D model so you can **see exact hotspots and hidden shadow pockets right in the 3D viewport!**

#### Placing & Configuring Your Virtual 405 nm Light Source
- **`Show 3D UV Light Source & Heatmap on Model`**: Automatically turns ON when you click the **`UV Simulator`** tab (toggle off anytime to return to normal shading).
- **UV Pos `(X, Y, Z)` in mm**: Place the lamp anywhere in 3D space (`X/Y: -300..+300 mm`, `Z: 5..350 mm`), or click one of the **4 Quick Position presets**:
  - **`Top (0,0,120)`**: Overhead lamp shining straight down.
  - **`Front 45°`**: Angled gooseneck desk lamp (`0, -75, 85 mm`).
  - **`Side Close`**: Close-range side exposure (`55, 0, 45 mm`).
  - **`Box Corner`**: Corner-mounted LED strip inside a curing box (`65, -65, 95 mm`).
- **Lamp & Chamber Specs**:
  - **Power (`0.5–60 W` optical, default `6.0 W`)**: Enter **405 nm UV optical output wattage**, not wall plug watts! *(Rule of thumb: a typical "20 W" electrical DIY 405 nm LED lamp outputs ~5–8 W of real UV optical power.)*
  - **Beam Half-Angle (`15–120°`, default `±55°`)**: Narrow spot (`25–35°`) vs. wide flood (`55–75°`).
  - **Foil Bounce (`0–60%`, default `15%`)**: Ambient reflected UV inside an aluminum-foil or mirror-lined curing box! Set `0%` for an open desk, `25–45%` for a foil-lined box.
- **Simulation Toggles**:
  - **`360° Turntable Rotation Avg`**: Averages raycast irradiance around a full `360°` rotation so you can compare a static lamp vs. adding a solar/motorized turntable!
  - **`AVX Self-Shadow Raycast`**: Traces occlusion rays against your own mesh triangles so overhangs, recessed pockets, and under-chins accurately show shadowed regions!
  - **`Auto-Link with Post-Cure 'DIY 405nm LED Lamp' Mode`** (ON by default): Whenever Post-Cure is set to `DIY 405nm LED Lamp`, moving your 3D UV lamp updates your Post-Cure timer live!

#### Reading the Live 3D OpenGL UV Irradiance Heatmap & Colorbar Legend
In the 3D viewport, you will see:
1. A **3D UV Lamp Gizmo** at `(X, Y, Z)` with an aim vector and beam cone pointing at your model.
2. **Per-Triangle 3D Irradiance Heatmap** painted directly onto your model:
   - **Dark Indigo (`0 mW/cm²`)**: Self-shadowed or back-facing — receives almost zero direct UV (needs flipping, foil bounce, or a turntable!).
   - **Deep Violet → Blue**: Low-to-moderate UV curing intensity.
   - **Cyan-Green**: Strong, even curing zone.
   - **Bright Yellow**: Intense peak / **Hotspot** (if Peak exceeds `38 mW/cm²`, the status badge turns red: **`HOTSPOT RISK`** — move the lamp farther away to prevent localized warping or yellowing!).
3. **Top-Right Viewport Colorbar Legend**: Displays lamp `(X, Y, Z)` coordinates, effective `mW/cm²`, and the calibrated indigo→violet→blue→cyan-green→yellow scale bar.

#### 1-Click Sync Actions
- **`Sync to Post-Cure (DIY UV Lamp)`**: Switches Tab 4 (`Post-Cure`) to `DIY 405nm LED Lamp`, transfers your exact simulated `Effective DIY UV (mW/cm²)`, sets Dry Air Turntable vs. Manual Flip automatically, and jumps to Tab 4!
- **`Push UV mW/cm² to Exposure Time`**: Sends the simulated irradiance straight into Tab 2 (`Exposure Time`) if you are calibrating a custom light source.

---

## 15. Print Time, Resin Volume & Cost Estimator (`Print Est.` Tab)

Open **`Print Est.`** in the right dock for a live, zero-wait production summary synced with your active `Halot R6` settings and `Exposure Time` resin density:
- **Halot R6 Fit Badge**: Green fit check (or red out-of-bounds warning) against `82.62 × 130.56 × 160 mm`.
- **Headline Cards**: Total Estimated Print Time and Total Resin (`mL` & `g`).
- **Print Time Breakdown**: Bottom exposure, normal exposure, light-off delay, and Z-axis lift/retract/settle time.
- **Resin Volume, Weight & Cost Breakdown**: Separates **Model** vs. **Supports** resin consumption (`mL`, `g`, `%`), factors in **Wash/Coat Loss (`%`)**, **Resin Price (`/L`)**, and **Bottle Size (`mL`)** with a visual bottle usage progress bar.
- **Exact Sliced Comparison**: After running **`Compute Exact Slice & Preview...`**, compares the fast AVX mesh estimate against the exact rasterized `.cxdlpv4` voxel volume!

---

## 16. Creality Halot R6 Slicer (`.cxdlpv4`)

Switch to **`Halot R6`** in the right dock (or press **`Ctrl+L`**):
- Native **HALOT-R6** profile (`1620 × 2560 px`, `82.62 × 130.56 × 160.0 mm`, `0.051 mm` XY pixel pitch).
- **Exposure & Layer Parameters**: Layer Height (`0.01–0.20 mm`), Bottom Layers (`0–50`), Bottom Exposure (`s`), Normal Exposure (`s`), Light-Off Delay (`s`), and **Anti-Aliasing** (`Off (1x crisp)`, `2x2 SSAA (smooth)`, `4x4 SSAA (ultra)` 7-bit grayscale RLE).
- **Motion & Placement**: Bottom Lift Height, Lift Height, Bottom Lift Speed, Lift Speed, Retract Speed, `Auto-Center XY on Halot R6 Plate`, and `Auto-Drop Min Z to 0.0 mm`.
- **Background-Threaded Non-Zero Winding Solid-Union Slicer** *(upgraded in v0.7)*: OpenMP + AVX Active Edge Table rasterizer using **Non-Zero Winding** (oriented CCW 2D contours from 3D face normals), guaranteeing that overlapping support tips (`contact_depth_mm`), Y-branches, cross-braces, rafts, and multi-component assemblies **always fuse solidly with zero black XOR voids** while preserving inner cavities (hollow tubes/shells). Keeps Wayland/Wayfire silky smooth with instant cancel, embedded `300×300` & `120×120` RGB565 touchscreen thumbnails, interactive **Slice Layer Preview** scrubber, and **`Inspect / Verify Existing .cxdlpv4...`** CRC-32/IEEE0 integrity checker.

---

## 17. SandyR6 Companion (Desktop & Android) — 100% Offline Halot R6 WiFi Control

**SandyR6 Companion** (`./build/sandyr6-companion` on Linux Desktop, and `sandyr6-companion-v0.7-arm64-v8a.apk` on Android) is a dedicated, **100% offline local WiFi** control center and `.cxdlpv4` inspector for the **Creality Halot R6** — with **zero Creality Cloud account, zero internet traffic, and zero telemetry tracking**.

### 17.1 Connecting Over Local WiFi (`:18188`)
1. Connect your Linux PC or Android phone to the **same local WiFi router** as your Creality Halot R6.
2. On the Halot R6 touchscreen, note two things:
   - Your printer's **LAN IP address** (e.g., `192.168.1.105` under `Settings -> Network`).
   - Your **HALOT BOX Password** (`Settings -> Print Settings -> HALOT BOX -> Password`).
   > **Important Creality Firmware Rule**: The Halot R6 password **must be 1 to 8 characters** (e.g., `123456`). Creality's DES token validator always returns **`TOKEN_ERROR`** if the password is longer than 8 characters or does not match!
3. In SandyR6 Companion's top bar:
   - Keep **`Strict LAN-Only`** checked (enforces RFC1918 local-only networking so zero packets can ever leave your home LAN).
   - Click **`Scan WiFi`** to auto-discover Halot R6 printers on port **`18188`**, or type the IP directly.
   - Enter your 1–8 character **HALOT BOX Password** and click **`Connect`**.

### 17.2 Live Back-and-Forth Telemetry (No File Upload Needed!)
The moment you connect, live bidirectional telemetry streams immediately — **even if a print was already started from a USB stick or touchscreen!**
- **Telemetry Controls**: Toggle **`Live Sync`**, **`Auto-Reconnect`**, poll interval (`0.5 s` to `5.0 s`, default `2.5 s`), Protocol Dialect (`Auto (Halot+Sync)`, `Halot Box Native`, `Extended Sync`), and manual **`Ping / Sync`**.
- **Link Health Badge**: Displays live status (`LIVE` / `SLOW` / `STALE` / `TOKEN_ERROR`), `TX` & `RX` packet counters, round-trip latency **`RTT (ms)`**, WiFi signal **`RSSI (dBm)`**, and heartbeat sequence `#`.
- **Live Telemetry Sparkline Graph**: Plots real-time `WiFi RTT (ms)`, `Progress (%)` (or `Z-Pos mm`), and `LED Temp (°C)` when reported by firmware.

### 17.3 Hero Print HUD & Remaining-Time-Referenced Elapsed Timer
Three large high-contrast HUD cards give you instant across-the-room print status:
1. **`REMAINING TIME`**: Live countdown reported by the Halot R6 (`HH:MM:SS` / `Xm Ys`) plus active job filename.
2. **`CURRENT LAYER`**: Live `Current / Total` layer counter alongside percentage complete and live `Z (mm)` height.
3. **`ELAPSED (PRINT)`**: Smart **Pause-Synced, Remaining-Time-Referenced (`PRINTING (REF REM)`)** timer:
   - Anchors directly to your Halot R6's remaining-time decrements (and matching local `.cxdlpv4` total duration if loaded), so even if you connect **mid-print**, it calculates realistic elapsed printing time instead of starting from `00:00:00`!
   - Automatically **freezes** cleanly whenever the printer enters **`PAUSED`**, and resumes seamlessly without counting paused wall-clock minutes when the print resumes!

### 17.4 Live 3D Model Miniature & Current Layer Slice Preview
Directly below the progress bar sits the **Enlarged Dual Live Preview Strip**:
- **Left Slot (`3D Model Miniature`, `196×196`)**: Displays the embedded RGB565 3D thumbnail of the active job.
- **Right Slot (`Current Layer Slice`, `196×196`)**: Renders the **exact 1620×2560 monochrome UV slice** currently curing on your Halot R6 LCD, advancing automatically as each layer finishes!
- **Why click `Open Matching .cxdlpv4...`?** Creality's Halot R6 local WiFi protocol (`:18188`) reports layer numbers and filenames, **but does not stream thumbnail bitmaps or layer RLE images back from printer flash**. If you started a print from USB or a previous session, simply click **`Open Matching .cxdlpv4...`** (or drag-and-drop the matching `.cxdlpv4` file from your disk/phone) — once the filename matches the printer's active job, both the 3D miniature and live layer slice lock on immediately!

### 17.5 Live Printer Controls, Z-Axis Jog, Vat Clean & On-Printer Files
- **Live Printer Parameter Sync (`No Upload Required`)**: Click **`Read From Printer`** to fetch live exposure, bottom exposure, light-off, lift height/speed, bottom layers, and UV PWM — or adjust values and click **`Push Live to Printer`** mid-print!
- **Active Print Job Control**: `Pause`, `Resume`, `Stop Print` (with confirmation), and `Refresh`.
- **Z-Axis Build Plate Control**: Precision jog buttons (`Z +0.1`, `+1.0`, `+10`, `+50 mm`, `-0.1`, `-1.0`, `-10 mm`), **`Home Z`**, and emergency **`Stop Z Motor`**.
- **Vat Clean & UV LCD Maintenance**: Set **`Vat Clean Time` (`5–60 s`)** → **`Run Vat Clean`** (cures a thin sheet across the vat bottom to peel out debris after a failed print), **`UV Screen Test` (`5–30 s`)**, and instant **`UV OFF`**.
- **`Printer Files` Tab (`/mnt/UDISK/`)**: Browse all `.cxdlpv4` files stored on the Halot R6, click **`Start Print Selected`**, or **`Delete Selected`** to free storage.
- **`WiFi JSON Log` Tab**: Inspect every timestamped `TX`/`RX` JSON frame, send custom raw JSON commands (e.g., `{"cmd":"VERSION_CHECK"}`), or click **`Copy Log`** for troubleshooting.

### 17.6 Offline `.cxdlpv4` Viewer, Peak-Peel Scanner, Parameter Patcher & Upload
On the **Left Panel** (Desktop) or **`.cxdlpv4` Tab** (Android):
- **Open or Drag-and-Drop any `.cxdlpv4`**: Instantly verifies the **`CRC-32/IEEE0`** footer (`CRC32 OK` green badge vs. red mismatch), displays embedded `300×300` preview, layer count, print Z height, exposure, estimated duration, and resin volume/weight.
- **UV Layer Mask Inspector**: Scrub every `1620 × 2560` monochrome layer, hit **`Play`** to animate the print from bottom burn-in to top, and view per-layer UV cured area (`mm²` & pixels) and RLE size.
- **`Find Peak Peel Layer`**: Scans every RLE layer offline to locate the single largest FEP suction cross-section (`mm²` & `%` of LCD) plus exact voxel resin volume (`mL`), and jumps straight to that layer so you can inspect supports and suction cups before wasting resin!
- **Offline `.cxdlpv4` Exposure Patcher**: Tweak `Normal Exp`, `Bottom Exp`, `Light-Off`, `Lift Height`, `Lift Speed`, and `Retract` **without re-slicing** — click **`Save Patched .cxdlpv4...`** to write a ready-to-print file with a freshly recomputed **CRC-32/IEEE0** checksum!
- **Direct Local WiFi Send**: Choose transport (**`WS Chunked (:18188)`** or **`HTTP POST /upload`**) and click **`Send to Halot R6`** or **`Send & Start Print`** (with live progress bar & **`Cancel`** button).

### 17.7 Built-in Virtual Halot R6 Simulator (`Virtual Sim` on `127.0.0.1`)
Click **`Virtual Sim`** in the top bar (Desktop or Android) to launch an embedded local Halot R6 emulator on **`127.0.0.1`**! It accepts real WebSocket connections, authenticates tokens, simulates printing layers, pause/resume, live parameter sync, Z-jogging, vat clean, and `.cxdlpv4` uploads — letting you test the entire workflow 100% offline before touching your physical printer.

---

## 18. 3D Print Diagnostics, Repair & 10 GB RAM Budget (`Diag / HW` Tab)

Open **`Diag / HW`** in the right dock:
- **Mesh Diagnostics**: Single-object or multi-select watertightness badge (`WATERTIGHT / PRINTABLE`, `INVERTED NORMALS`, or `NON-WATERTIGHT`), vertices/triangles, world dimensions (`mm`), surface area (`cm²`), volume (`cm³`), open/non-manifold/degenerate counts, and mesh RAM.
- **10 GB DDR3 Hardware Monitor**: Live CPU ISA (`AVX 1.0`, `SSE4.2`, SandyBridge), OpenGL 3.3 GPU renderer, Wayland platform, tracked meshes/VBO/Undo bytes, process RSS, `/proc/meminfo` available RAM, and configurable **App RAM Ceiling** (`1.0–8.5 GiB`, default `6.5 GiB`) protecting against OOM crashes.

---

## 19. Android Apps (vivo V60 Lite 5G — Modeler & Companion)

Two pre-built signed `arm64-v8a` APKs (optimized for **MediaTek Dimensity 7360-Turbo ARMv8.2-A NEON**, **Mali-G615 MC2 OpenGL ES 3.2**, and Android 15 16 KB page alignment):
- **SandyR6 3D Modeler, Engineering Lab & Slicer**: [`sandyr6-android/sandyr6-v0.7-arm64-v8a.apk`](../sandyr6-android/sandyr6-v0.7-arm64-v8a.apk)
- **SandyR6 Companion (Offline Halot R6 WiFi Controller)**: [`sandyr6-companion-android/sandyr6-companion-v0.7-arm64-v8a.apk`](../sandyr6-companion-android/sandyr6-companion-v0.7-arm64-v8a.apk)

```bash
adb install -r sandyr6-android/sandyr6-v0.7-arm64-v8a.apk
adb install -r sandyr6-companion-android/sandyr6-companion-v0.7-arm64-v8a.apk
```

### 19.1 SandyR6 Android Modeler (`sandyr6-v0.7-arm64-v8a.apk`)
- **Touch Controls**: 1-Finger Drag = Orbit · 2-Finger Drag = Pan · 2-Finger Pinch = Zoom · Tap = Select / Multi-Select / Manual Support (`+Pin` / `-Pin`).
- **Top Quick-Action Bar**: Always-reachable `Undo`, `Redo`, `Delete`, `Frame`, Touch Tool cycle (`Orbit` / `Multi` / `+Pin` / `-Pin`), and Shading cycle (`Flat` / `Smooth` / `X-Ray` / `Norm`).
- **Full-Screen Viewport + 8-Tab Toggleable Bottom Drawer**: Starts collapsed for maximum 3D canvas area; tap any tab to open the drawer and tap the active tab again (or **`3D ▾`**) to collapse it back:
  1. **`Scene`**: Import STL/OBJ, Save STL/OBJ, Copy/Cut/Paste/Dup, Select All/Deselect/Delete/Clear All, Auto Copy (`Fill Halot Plate`, `Fixed Count`, `Custom Grid`), Camera Presets (`Iso`, `Front`, `Right`, `Top`), and interactive **Grouped Scene Outliner** (`Group Sel` / `Ungroup Sel`, `▣ Group` headers with tap-to-select-all & visibility toggle, long-press multi-select, `↑`/`↓` item & group reordering, `[A]`, `[B]`, Eye, Del).
  2. **`Create`**: Exact millimeter primitives (`+Box`, `+Cylinder`, `+Cone`, `+Sphere`, `+Torus`, `+Tube`, `+Plate`) and **CSG Booleans** (`Union A+B`, `Subtract A-B`, `Intersect A&B`).
  3. **`Transform`**: Exact Position/Rotation/Scale, `Drop Z=0`, `Fit Halot R6`, `Scale to Exact mm` (Uniform toggle), `Bake Transform`, `Mirror X/Y`, `Flip Norm`, and `Repair`.
  4. **`Morphs`**: ARM NEON `Subdivide 1->4`, `Taper`, `Twist`, `Bend`, `Bulge/Pinch`, `Spherize`, `Shear/Skew`, `Smooth x2`, `Hollow Shell`, `Normal Offset`, `Fluted Wave`, `3D Noise`, `Radial Array`, and `Planar Cut`.
  5. **`Supports`**: **Supports Engine v3** (`+Fine/Keycap`, `+Light`, `+Medium`, `+Heavy` presets with Y-branch merging, slice verification, suction-cup alerts & assembly-aware routing), `Clear Sup`, `Manual +Pin`/`-Pin`, `Sup -> Obj`, `Merge+Fix`, `Red Overhangs` overlay, and custom Auto Support geometry (`Z-Lift`, `Overhang`, `Density`, `Tip/Shaft/Foot`, `Skate Raft`, `X-Bracing`).
  6. **`Print Est.`**: Live Halot R6 fit, print time, resin volume/cost, and bottle gauge.
  7. **`Resin Lab`** *(5 synced sub-tabs matching Desktop!)*:
     - **`Anti-Snap`** (Creality presets, custom `%` blend mixer, 13 physical factors, Apply Thickness & Sync Lift)
     - **`Exp`** (Jacobs' Working Curve v2, FEP/LCD aging, Apply to Slice tab)
     - **`Strength`** (8 figures, N/kg loads, post-cure, creep/fatigue/impact, HDT)
     - **`Cure`** (Average Post-Cure Time Engine, auto 3D model metrics, safe window & water-washable check)
     - **`UV Sim`** (3D 405 nm UV Light Source Simulator with NEON raycast & 1-tap Sync to Post-Cure DIY / Push to Exposure)
  8. **`Slice`**: Native ARM NEON + OpenMP **Non-Zero Winding Solid-Union** Creality Halot R6 `.cxdlpv4` slicer (`1620 × 2560`, synced with `Resin Lab`!), ready to open directly in **SandyR6 Companion Android** and beam over WiFi!

### 19.2 SandyR6 Companion Android (`sandyr6-companion-v0.7-arm64-v8a.apk`)
4 clean mobile tabs with full feature parity with Desktop Companion:
1. **`Printer`**: `Strict LAN-Only`, `Scan WiFi`, IP/Port/PIN connect, `Virtual Sim` (`127.0.0.1`), `TOKEN_ERROR` alert banner, **Hero Print HUD** (`REMAINING TIME`, `CURRENT LAYER`, pause-synced `ELAPSED`), **Live 3D Model Miniature & Current Layer Slice** (`Open Matching .cxdlpv4`), live sparkline graph, Live Parameter Sync (`Read`/`Push`), Job Controls, Z-Jog, and Vat Clean / UV Test.
2. **`.cxdlpv4`**: Open any sliced file, verify `CRC-32`, scrub & play `1620×2560` UV layers, **`Find Peak Peel Layer`**, offline **Exposure Patcher** (`Save Patched .cxdlpv4`), and **`Send to Halot R6`** / **`Send & Start Print`**.
3. **`Files`**: Browse, start, or delete files on Halot R6 storage.
4. **`WiFi Log`**: Live raw WebSocket JSON log, copy-to-clipboard, and custom JSON sender.

---

## 20. Complete Keyboard & Mouse Shortcut Reference

| Shortcut | Action |
|---|---|
| `F6` | **Toggle `Resin & Engineering Lab` Bottom Dock** (5 physics tabs) |
| `Ctrl+N` | New Scene |
| `Ctrl+S` / `Ctrl+Shift+S` | **Save** / **Save As (`.stl` / `.obj`)...** |
| `Ctrl+I` / `Ctrl+O` | Open STL/OBJ / Import Blender OBJ (with axis & unit options) |
| `Ctrl+E` / `Ctrl+Shift+E` | Export Selected STL / Export All Visible Merged STL |
| `Ctrl+L` | Slice & Preview for Creality Halot R6 (`.cxdlpv4`) |
| `Ctrl+Z` / `Ctrl+Shift+Z` | Undo / Redo |
| `Ctrl+A` / `Ctrl+Shift+A` / `Ctrl+Shift+I` | Select All / Deselect All / Invert Selection |
| `Ctrl+C` / `Ctrl+X` / `Ctrl+V` / `Ctrl+Shift+V` | Copy / Cut / Paste / Paste In Place |
| `Shift+D` / `Ctrl+Shift+D` | Duplicate / **Auto Copy (Fill Build Plate)...** |
| `Ctrl+G` / `Ctrl+Shift+G` | **Group Selected** / **Ungroup Selected** in Scene Outliner |
| `Delete` / `F2` / `Shift+A` | Delete Selected / Rename Object or Group / Custom Parametric Primitive Dialog |
| `Q` / `G` / `R` / `S` | Select / Move / Rotate / Scale Tool |
| `P` | Manual Add Support Mode (`Ctrl+LMB` inside deletes nearest pin) |
| `F` / `A` | Frame Selected / Frame All |
| `0` / `1` / `3` / `7` / `5` | Isometric / Front / Right / Top / Ortho-Persp Toggle |
| `LMB` / `Ctrl+LMB` / `Shift+LMB` | Pick `[A]` / Toggle Multi-Select / Add & Set CSG `[B]` |
| `Drag Empty LMB` | 2D Marquee Box Select (`+Ctrl/Shift` to add) |
| `MMB` or `Alt+LMB` / `RMB` or `Shift+MMB` | Orbit Camera / Pan Camera |

---

## 21. Troubleshooting & FAQ

- **My Creality Plant-Based / PLA resin prints keep snapping off supports or failing in a cool room!**
  - Plant-Based PLA resin (`~320 mPa·s` at 25 °C) thickens rapidly below `20 °C`, spiking suction forces and starving thin support necks. **Pre-warm the sealed resin bottle in a warm water bath (or use a vat heater) to `25–30 °C`**, give it a gentle mix, and run **`Resin & Engineering Lab -> Anti-Snap`** at your true room temp (`F6`) to thicken tips and slow lift speed (`Apply Thickness` + `Apply Safe Lift`). Mixing **`30 PLA/70 Std`** in the Blend Mixer also lowers peel drag significantly!
- **My Water-Washable resin part cracked or split hours/days after post-curing!**
  - **NEVER submerge Water-Washable resin in water during UV post-curing** and never soak it for long periods during washing! Water-washable photopolymers absorb moisture osmotically, swelling the outer skin while the core cures and shrinks — causing severe hairline cracking. Always rinse briefly (`1–2 min`), **air-dry completely** (until matte and bone dry, including hollow interiors!), and cure in **Dry Air** using the **`Post-Cure`** tab's Safe Window (which automatically warns you if `Submerged in Water` is chosen with Water-Washable resin).
- **SandyR6 Companion shows `TOKEN_ERROR` when connecting to my Creality Halot R6!**
  - On your Halot R6 touchscreen, open **`Settings -> Print Settings -> HALOT BOX -> Password`**. Make sure the password is **1 to 8 characters** (Creality firmware rejects passwords longer than 8 characters with `TOKEN_ERROR` even if typed identically!) and enter the exact same PIN in Companion. Stick to simple letters/digits (`e.g., 123456`).
- **Companion says `Not Loaded` in the Live 3D Model Miniature / Current Layer Slice while printing!**
  - Creality's Halot R6 local WiFi protocol (`:18188`) only broadcasts progress, layer index, remaining seconds, and active filename — **it does not stream preview thumbnails or layer bitmaps back from the printer's flash storage**. Simply click **`Open Matching .cxdlpv4...`** (or drag-and-drop the exact `.cxdlpv4` file currently printing) and both the enlarged 3D miniature and live layer-by-layer UV slice will sync immediately!
- **My `Bend`, `Twist`, or `Bulge` looks jagged or straight instead of curved!**
  - Your primitive doesn't have enough intermediate vertices yet. Click **`Modifiers -> Subdivide Triangles (1 -> 4)`** 2–3 times before applying the deformer!
- **My deformer bent along the wrong direction after I rotated the object!**
  - Deformers act on the object's local axis. Click **`Transform -> Apply Transform (AVX)`** first to bake your rotation into the mesh vertices, then run the deformer.
- **Prints are snapping off supports and sticking to the resin vat (FEP)!**
  - Open **`Resin & Engineering Lab -> Anti-Snap`** (`F6`), select your Creality resin or `%` blend, verify all environmental/vat/cavity inputs (watch out for **`Hollow UNVENTED Suction Cup`**!), and click **`Apply Thickness to Supports`** and **`Apply Safe Lift to Halot R6`**. Also tilt large flat surfaces `30°–45°` and run **`Find Peak Peel Layer`** in SandyR6 Companion to check for huge suction spikes.
- **Manual support hover preview shows a RED line!**
  - The hovered spot is either `< 0.25 mm` above the build plate (click **`Lift Model`**), on an upward-facing top face, or obstructed while **`Touch Build Plate Only`** is checked (uncheck it to allow Cyan model-to-model anchoring).
- **My UV Simulator heatmap shows big dark indigo areas or a red `HOTSPOT RISK` badge!**
  - Dark indigo (`< 1 mW/cm²`) means parts of your model are self-shadowed or facing away from your single lamp: enable **`360° Turntable Rotation Avg`** (and use a turntable in real life), add aluminum foil walls (`Foil Bounce 25–40%`), or plan manual flips every few minutes. If **`HOTSPOT RISK`** (`> 38 mW/cm²`) appears, move your UV lamp farther back (increase `Z` or `Y` distance) so the closest surface does not yellow or warp.
- **Imported Blender `.obj` is sideways or tiny!**
  - Use **`File -> Import Blender OBJ (Options)...`** (`Ctrl+O`), choose **`Convert Blender Y-Up -> Z-Up (+90 deg X)`**, and select the unit scale (e.g., `Meters (x1000.0)`).
- **Wayland startup fallback**: Force X11/XCB anytime via `QT_QPA_PLATFORM=xcb ./build/sandyr6` or `QT_QPA_PLATFORM=xcb ./build/sandyr6-companion`.
- **Want deeper sculpting recipes or C++ internals?** See [MODELING_GUIDE.md](MODELING_GUIDE.md) and [TECHNICAL_GUIDE.md](TECHNICAL_GUIDE.md).
