# STL-CLO v0.5 — Complete Beginner's Guide to 3D Modeling & User Manual

Welcome to **STL-CLO**! Whether you have **zero prior 3D modeling experience** or you already design functional parts for MSLA resin 3D printing, this guide teaches you 3D modeling from scratch and explains **every single transform, deformer, sculpt tool, Boolean operation, strength calculator, support tool, and Creality Halot R6 slicer feature** in the program.

STL-CLO is a native C++20 3D CAD modeler, mesh sculptor, structural strength estimator, Chitubox-style resin support generator, and **Creality Halot R6 (`.cxdlpv4`)** slicer engineered for fast, deterministic performance on Linux (**Manjaro / Wayfire Wayland**, Intel Core i5-2520M AVX 1.0, 10 GB DDR3 RAM) with a detached native **Android ARM64 NEON** companion app for the **vivo V60 Lite 5G**.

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
10. [Three Guided Projects (From Zero to Print-Ready `.cxdlpv4`)](#10-three-guided-projects-from-zero-to-print-ready-cxdlpv4)

### Part IV — Production, Engineering Calculators & Printing Reference
11. [Clipboard, Duplicate & Auto Copy (Fill Build Plate)](#11-clipboard-duplicate--auto-copy-fill-build-plate)
12. [Opening, Saving & Exporting `.stl` and Blender `.obj` Files](#12-opening-saving--exporting-stl-and-blender-obj-files)
13. [Chitubox-Style Resin Supports & Anti-Snap Thickness Calculator](#13-chitubox-style-resin-supports--anti-snap-thickness-calculator)
14. [Print Time, Resin & AVX Exposure Estimator (`Estimate` Tab)](#14-print-time-resin--avx-exposure-estimator-estimate-tab)
15. [Structural Thickness & Load Capacity Calculator (`Strength` Tab — Newtons & kg)](#15-structural-thickness--load-capacity-calculator-strength-tab--newtons--kg)
16. [Creality Halot R6 Slicer (`.cxdlpv4`)](#16-creality-halot-r6-slicer-cxdlpv4)
17. [3D Print Diagnostics, Repair & 10 GB RAM Budget](#17-3d-print-diagnostics-repair--10-gb-ram-budget)
18. [Android Companion App (vivo V60 Lite 5G)](#18-android-companion-app-vivo-v60-lite-5g)
19. [Complete Keyboard & Mouse Shortcut Reference](#19-complete-keyboard--mouse-shortcut-reference)
20. [Troubleshooting & FAQ](#20-troubleshooting--faq)

---

# Part I — 3D Modeling From Zero Experience

## 1. 3D Modeling Fundamentals (Start Here if You Are Brand New)

If you have never built a 3D model before, you only need to understand **five simple concepts** to become productive right away:

### 1.1 The 3D Coordinate System (`X`, `Y`, `Z`) in Millimeters
Everything in STL-CLO lives on a virtual 3D printer build plate measured strictly in **millimeters (`mm`)**:
- **`+X` (Red Arrow)**: Left (`-X`) to Right (`+X`).
- **`+Y` (Green Arrow)**: Front (`-Y`) to Back (`+Y`).
- **`+Z` (Blue Arrow)**: Height **Up** off the build plate. **`Z = 0.0 mm`** is the flat metal build plate itself!
- **The Origin `(0, 0, 0)`**: The dead center of the build plate surface.

> **Why millimeters?** A real Creality Halot R6 resin printer cures pixels that are `0.051 mm` wide on an `82.62 × 130.56 mm` screen. When you make a `20 mm` cube in STL-CLO, it prints exactly `20.0 mm` (2 cm) wide in real life.

### 1.2 What Is a 3D Mesh? (Vertices, Edges & Triangles)
A 3D object in an `.stl` file is not filled with solid clay inside the computer — it is a hollow skin made of flat **triangles**, like an origami sculpture:
- **Vertex**: A single 3D corner point `(x, y, z)`.
- **Edge**: A straight line connecting two vertices.
- **Triangle (Face)**: Three edges forming a flat surface patch.
- **Mesh Density (Resolution)**: A plain cube only needs `12` triangles (`2` per flat side). A smooth curved handle or vase needs thousands of small triangles so the curve does not look blocky. That is why STL-CLO has **`Subdivide`** (Section 7.2) to add triangles before bending or sculpting!

### 1.3 Surface Normals ("Which Side Is the Outside?")
Every triangle has an invisible arrow called a **Normal** pointing straight out from its **outside** face. A 3D printer slicer uses normals to tell what is *solid plastic/resin* versus *empty air*.
- If normals accidentally point inward, the object is **inside-out** and will fail to slice properly.
- Switch the viewport shading dropdown to **`Normal Check`** anytime: healthy outer faces show smooth rainbow shading; **bright red faces** are inside-out and can be fixed in one click with **`Flip Normals`** or **`Repair & Weld`**.

### 1.4 Watertight (Manifold) Solids
Think of a printable 3D model like a sealed rubber balloon: if you filled it with water, **zero drops could leak out**.
- Every edge must be shared by **exactly 2 triangles**.
- No missing holes ("open boundary edges"), no floating paper-thin flaps ("non-manifold edges"), and no inside-out faces.
- Check the **`Diag / HW`** tab anytime: a green **`WATERTIGHT / PRINTABLE`** badge means your model is completely ready for 3D printing!

### 1.5 The Golden 3D Modeling Workflow in STL-CLO
Almost every 3D part you will ever design follows this simple pipeline:
1. **Start Simple**: Spawn a basic shape (**Primitive**) like a `Box`, `Cylinder`, `Cone`, or `Sphere`.
2. **Position & Size**: Use **Move / Rotate / Scale** (`Size mm`) to get the rough proportions right.
3. **Add Detail & Shape**: Use **Subdivide** + **Deformers / Sculpt Tools** (`Taper`, `Bend`, `Twist`, `Bulge`, `Hollow Shell`, `Radial Array`).
4. **Combine & Carve**: Use **Boolean CSG** (`Union` to weld shapes together, `Subtract` to drill holes/cutouts).
5. **Check Strength**: Open the **`Strength`** tab to confirm your wall thickness handles your target load in **Newtons (`N`) & kilograms (`kg`)**.
6. **Prepare to Print**: Add **Resin Supports** (using the **Anti-Snap Thickness** calculator), verify **Exposure** in **`Estimate`**, and slice to **`.cxdlpv4`**!

> **Safety Net — Unlimited Undo (`Ctrl+Z`)!** Every single move, deformer, sculpt, Boolean, support edit, and delete is recorded in Undo history (memory-capped for 10 GB RAM). Never be afraid to experiment — press **`Ctrl+Z`** to step back or **`Ctrl+Shift+Z`** to redo!

---

## 2. System Requirements, Building & Launching

### Target Hardware
- **Desktop (`stl-clo`)**: Linux (Manjaro / Wayfire Wayland, automatic X11 fallback), x86-64 CPU with **Intel AVX 1.0 + SSE4.2 + POPCNT** (tuned for **Intel Core i5-2520M Sandy Bridge**, strictly zero AVX2/FMA), **OpenGL 3.3 Core** GPU (Intel HD Graphics 3000+), **10 GB DDR3** RAM budget, Qt 6 + OpenMP.
- **Android (`stl-clo-v0.5-arm64-v8a.apk` & `halot-r6-companion-v0.5-arm64-v8a.apk`)**: **vivo V60 Lite 5G** (MediaTek Dimensity 7360-Turbo ARMv8.2-A `arm64-v8a` NEON + Mali-G615 MC2 OpenGL ES 3.2, Android 15 16 KB page alignment; minimum Android 8.0 `arm64-v8a`).

### Build & Launch (Desktop)
```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure

# Launch the GUI:
./build/stl-clo

# Open an STL or Blender OBJ directly:
./build/stl-clo test-stls/cherry_r1_outemu_components.obj

# Headless CLI conversion (Blender OBJ -> STL without opening GUI):
./build/stl-clo --convert-obj-to-stl model.obj model.stl --ascii --y-up --scale 10.0
```

---

## 3. Workspace Tour: Knowing Every Panel

The STL-CLO window is laid out in four clear areas:

1. **Top Menu Bar & Main Toolbar**:
   - Menus: `File`, `Edit`, `Add`, `Mesh`, `View`.
   - Quick buttons: `Save`, `Undo`, `Redo`, Tool modes (`Select`, `Move`, `Rotate`, `Scale`, `+Support`, `-Support`), `Snap 1mm`, Shading dropdown, `Frame All`.
2. **Left Dock (`Scene & Primitives`)**:
   - **Add Primitives (mm)**: Enter `X`, `Y`, `Z` sizes in millimeters, then click `Box`, `Cylinder`, `Cone`, `Sphere`, `Torus`, `Tube`, `Plate`, or `Custom...` (`Shift+A`).
   - **Scene Outliner**: Lists every object in your scene with its triangle count, visibility eye/checkbox, and selection tags:
     - **`[A]`** = Primary selected object (gold highlight)
     - **`[B]`** = Secondary selected object (cyan highlight — used as the cutter/second operand in Boolean CSG)
     - **`[*]`** = Additional multi-selected objects (orange highlight)
   - Quick buttons under the Outliner: `Copy`, `Paste`, `Dup`, `Ren` (Rename), `Del` (Delete).
3. **Center 3D Viewport**:
   - Interactive OpenGL 3.3 Core 3D canvas displaying your models, the **Creality Halot R6 (`82.62 × 130.56 × 160 mm`)** build envelope (or `220 × 220 mm` generic grid), colored world axes, 3D transform gizmos, red overhang preview, and HUD status.
4. **Right Dock (`Inspector & Modeling`) — 7 Tabs**:
   - **`Transform`**: Move/Rotate/Scale/Size (mm), Lock, Color, Drop to Plate, Apply Transform, Fit to Halot R6, Repair, Merge, Auto Copy.
   - **`Modifiers`**: Mirror, Subdivide, AVX Deformers, Shape Sculpting, Radial Array, Planar Cut, Boolean CSG.
   - **`Supports`**: Anti-Snap Support Thickness Calculator (Resin & Room Temp), Chitubox Presets, Auto Supports, Manual Add/Delete, Copy Supports as Standalone, Merge & Repair w/ Model.
   - **`Halot R6`**: Creality Halot R6 `.cxdlpv4` slicer parameters, Slice Preview, Quick Slice & Export, `.cxdlpv4` Verifier.
   - **`Estimate`**: Live Print Time, Resin Volume/Weight/Cost, Bottle Gauge, and **AVX Jacobs' Working Curve Exposure Estimator**.
   - **`Strength`**: **Structural Thickness & Load Capacity Calculator** (adequate wall thickness + safe & breaking loads in **Newtons `N`** and **kilograms `kg`**).
   - **`Diag / HW`**: Watertightness / mesh diagnostics + live CPU AVX / GPU / Wayland / 10 GB DDR3 RAM monitor.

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

This section explains **every transform in STL-CLO**, what it actually does to your 3D object, and when to use it.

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
- **Smart Detail**: STL-CLO automatically reverses triangle winding after mirroring so your normals stay pointing **outward** (watertight, never inside-out).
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
- **Workflow Tip**: Check the **`Strength`** tab first and click **`Send to Hollow Wall`** so your hollow wall is thick enough to handle real loads without warping or cracking. Remember to switch to **`X-Ray`** shading to inspect your hollow wall, and subtract 1–2 small `Cylinder` drain holes at the bottom (via Boolean `Subtract`) so uncured liquid resin can drain out during printing!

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

## 10. Three Guided Projects (From Zero to Print-Ready `.cxdlpv4`)

### Project 1 (Absolute Beginner): Build an Angled Desk Phone Stand
*Skills practiced: Primitives, Position, Rotate, Scale, Shear/Bend, Boolean Union & Subtract, Drop to Plate.*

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
*Skills practiced: Subdivide, Bulge, Wave Displace, Twist, Strength Calculator (N/kg), Hollow Shell, Planar Cut.*

1. Press **`Ctrl+N`**. Spawn a **`Cylinder`**: `X = 45`, `Y = 45`, `Z = 60 mm`.
2. Switch to **`Wireframe Overlay`** in the toolbar so you can see the triangles.
3. Open **`Modifiers`**: Click **`Subdivide Triangles (1 -> 4)`** **2 times** so the cylinder has plenty of smooth triangles.
4. **Sculpt a vase profile (`Bulge`)**: Axis = `Z`, Bulge Strength = `+0.35` → click **`Bulge / Pinch`**.
5. **Add spiral ribs (`Wave` + `Twist`)**:
   - Mode = `Wave (Fluted)`, `Amp = 1.2 mm`, `Freq = 12` → click **`Displace`**.
   - `Twist Angle = 45°` → click **`Twist`**.
   - Switch shading back to **`Solid Smooth`** — admire your sculpted ribbed vessel!
6. **Check Adequate Wall Thickness in Newtons & Kilograms (`Strength` Tab)**:
   - Open the **`Strength`** tab.
   - Select your **Resin Type** (e.g., `ABS-Like`), click **`Read Dimensions From Selected Model`**, choose `Hollow Tube / Pipe / Sleeve`, set Target Load = **`3.0 kg`** (`29.4 N`), and inspect the recommended wall thickness (e.g., **`2.0 mm`**).
   - Click **`Send to Hollow Wall`** — this automatically copies the safe wall thickness into `Modifiers -> Hollow Shell`!
7. **Hollow the container & open the top**:
   - Open **`Modifiers`** → click **`Hollow Shell`** (uses your exact safe wall thickness!). Switch to **`X-Ray`** shading to see the clean inner wall!
   - Under **`Planar Cut / Slice`**: Set `Z Plane`, `Pos = 55 mm`, **uncheck** `Keep Above (>=)` (keep the bottom), **uncheck** `Cap Cut Face` (leave top open!) → click **`Execute Planar Cut`**.
   - Click **`Repair & Weld`** and verify **`WATERTIGHT / PRINTABLE`** in **`Diag / HW`**!

---

### Project 3 (Zero to Real Resin Print): Preparing & Slicing for Creality Halot R6
*Skills practiced: Anti-Snap Supports (Resin & Room Temp), Manual Support Tweaking, AVX Exposure Estimator, `.cxdlpv4` Slicing.*

1. **Tilt to reduce vat suction**: Select your model and rotate it `30°–40°` around `X` or `Y` so no huge flat bottom faces the resin vat parallel.
2. **Calculate Anti-Snap Support Thickness (`Supports` Tab)**:
   - At the top of **`Supports`**, pick your **Resin Type** (e.g., `Plant-Based / Eco`), enter your actual **Room Temp** (e.g., `18 °C`), and choose your **Vat Film** (`Standard FEP`, `Aged / Worn FEP`, `nFEP / PFA`, or `ACF`).
   - Check the **Vat-Stick Risk Badge** and click **`Apply Thickness`** + **`Apply Safe Lift`**.
3. **Generate & Inspect Supports**:
   - Click **`+ All (Auto Supports)`** — STL-CLO lifts the model, detects unsupported islands & overhangs, and builds properly thickened pillars, cross-bracing, and raft!
   - Press **`P`** (`Manual Add Support`): hover over any critical red overhang edge; a **green** preview pillar shows a clean build-plate path — **Left-Click** to reinforce key corners, or **`Ctrl+Left-Click`** to delete an extra pin.
4. **Estimate Exposure & Print Time (`Estimate` Tab)**:
   - Verify your **Resin Density (`g/mL`)** from the bottle label and **Pigment / Color**.
   - Review the **AVX Jacobs' Working Curve** normal & bottom exposure times, then click **`Apply Recommended Exposure to Halot R6`**.
5. **Slice & Save `.cxdlpv4` (`Halot R6` Tab or `Ctrl+L`)**:
   - Click **`Slice & Preview Layers...`**, scrub the slider to visually verify supports touch every island cleanly, then click **`Save .cxdlpv4 File...`** and copy it to your Creality Halot R6 USB stick!

---

# Part IV — Production, Engineering Calculators & Printing Reference

## 11. Clipboard, Duplicate & Auto Copy (Fill Build Plate)

### Copy, Cut, Paste & Duplicate
- **`Ctrl+C` (Copy)** / **`Ctrl+X` (Cut)**: Copies or cuts single or multi-selected objects (including attached resin support pins) to the RAM-checked clipboard.
- **`Ctrl+V` (Paste)** / **`Shift+D` (Duplicate)**: Pastes/clones offset by `+15 mm` in X, automatically rebuilding cloned support meshes.
- **`Ctrl+Shift+V` (Paste In Place)**: Pastes at the exact original coordinates (ideal for mirroring in place or creating a matching Boolean cutter).

### Auto Copy / Fill Build Plate (`Ctrl+Shift+D`)
Open via **`Edit -> Auto Copy / Fill Build Plate...`**, **`Ctrl+Shift+D`**, or **`Transform -> Auto Copy / Fill Plate...`**:
- **`Auto-Fill Build Plate (Max Fit)`**: Calculates the maximum `(Cols × Rows)` grid fitting inside the Halot R6 (or `220×220 mm`) build plate minus margin — with **`Auto-rotate 90 deg around Z`** automatically testing `0°` vs `90°` to pack more copies!
- **`Fixed Copy Count (Add N Copies)`**: Adds `1–200` copies in a balanced grid.
- **`Custom Grid (Cols × Rows)`**: Explicit `X × Y` matrix (`1..32 × 1..32`).
- Supports multi-selected assemblies and clones/shifts resin supports with every copy in a single Undo step.

---

## 12. Opening, Saving & Exporting `.stl` and Blender `.obj` Files

### Opening & Importing
- **`Ctrl+I` (`Import STL / OBJ...`)**: Auto-detects Binary/ASCII `.stl` (millimeters, vertex-welded, comma-locale safe) and Blender `.obj` (auto-splits `o`/`g` components into separate Outliner objects, triangulates quads & concave n-gons).
- **`Ctrl+O` (`Import Blender OBJ (Options)...`)**: Convert Blender Y-Up → Z-Up (`+90° X`), apply unit scale (`mm ×1`, `cm ×10`, `inches ×25.4`, `meters ×1000`), and choose component split vs merge.
- **`File -> Convert OBJ to STL...`**: 1-click converter dialog.

### Saving & Exporting
- **`Ctrl+S` (`Save`)**: Saves directly back to the active `.stl` or `.obj` file (opens Save As on first save).
- **`Ctrl+Shift+S` (`Save As (.stl / .obj)...`)**: Choose **Binary STL**, **ASCII STL**, **Wavefront OBJ (Blender Z-Up)**, or **Wavefront OBJ (Blender Y-Up)**. `.obj` preserves individual `o <name>` components.
- **`File -> Save Selected As (.stl / .obj)...`**: Saves only selected object(s).
- **`Ctrl+E` / `Ctrl+Shift+E`**: Quick Export Selected / Export All Merged `.stl`.

---

## 13. Chitubox-Style Resin Supports & Anti-Snap Thickness Calculator

Switch to the **`Supports`** tab:
- **Anti-Snap Support Thickness Calculator (Resin & Room Temp, AVX 1.0)**:
  - Prevents prints from **snapping off supports and sticking to the vat (FEP film)**!
  - Enter **Resin Type** (synced with `Estimate` & `Strength`), **Room Temp (`10–38 °C`)**, and **Vat Film** (`Standard FEP`, `Aged / Worn FEP`, `nFEP / PFA`, `ACF`).
  - Auto-measures the selected model's XY footprint, volume, and height, evaluates an **8-wide AVX 1.0** Arrhenius viscosity-peel curve (`14–28 °C`), shows a color-coded **Vat-Stick Risk Badge**, computes adequate tip diameter, contact depth, buckling-safe mid-shaft, foot, brace diameter, density %, 2.2× safety-factor pin minimum, and peel-safe lift speed/height.
  - **`Apply Thickness`** updates all Support fields AND immediately thickens & rebuilds any existing supports on the selected model (with Undo). **`Apply Safe Lift`** sends the safe peel speeds to the Halot R6 tab.
- **Presets & Controls**: `Light` / `Medium` / `Heavy`, Z-Lift, Overhang Angle, Base Spacing, Support Density (`10–100%`), Pillar Geometry, `Touch Build Plate Only` (dog-leg routing), `Auto X-Cross-Bracing`, and `Add Beveled Skate Raft`.
- **Auto Supports (`+ All`)**: Spatial-welded equal-Z plateau BFS island detection + resin cantilever self-support filtering + AVX 1.0 raycast clearance routing.
- **Manual Add (`P`) & Manual Delete (`-Support`)**: Live routed hover preview (**Green** = plate, **Cyan** = model anchor, **Red** = blocked/too low), click to place, `Ctrl+LMB` to delete nearest pin.
- **Copy Supports as Object**: Clones the locked `[Supports]` mesh into an independent unlocked editable 3D object (`<Model> Supports (Standalone)`).
- **Merge & Repair w/ Model**: Unifies a model + its supports (or multi-selected standalone supports + model) and runs `Repair & Weld` into one watertight solid in a single Undo step.

---

## 14. Print Time, Resin & AVX Exposure Estimator (`Estimate` Tab)

- **Halot R6 Fit Badge**: Live envelope check against `82.62 × 130.56 × 160 mm`.
- **Print Time Breakdown**: Bottom exposure, normal exposure, light-off delay, and Z-axis lift/retract/settle motion from active Halot R6 settings.
- **Resin & Cost Breakdown**: Model vs Supports volume (`mL`, `g`, `%`), Wash/Coat Loss %, Resin Density, Price/L, Bottle Size gauge, and Exact Sliced voxel cross-check.
- **AVX 1.0 Resin Exposure Estimator (Jacobs' Working Curve)**:
  - Choose from **9 resin chemistries**, **4 pigments** (*Clear, Light/White, Standard Gray, Dark/Black*), exact **Resin Density (`g/mL`)**, **Resin Temp (`°C`)**, and **UV Intensity (`mW/cm²`)**.
  - Evaluates $t = (E_c / I_0) \cdot \exp(C_d / D_p)$ 8-wide in Sandy Bridge AVX 1.0 to output recommended Normal/Bottom exposure, Bottom layers, Light-Off delay, Lift speed/height, and an 8-point layer-height calibration curve, with 1-click **`Apply Recommended Exposure to Halot R6`**.

---

## 15. Structural Thickness & Load Capacity Calculator (`Strength` Tab — Newtons & kg)

Determine **how thick to make a geometric object** and **how much weight/force it can handle in Newtons (`N`) and kilograms (`kg`)**:
- **9 Post-Cured Resin Profiles**: Flexural, tensile, and compressive strength (MPa), Young's modulus ($E$), elongation, minimum printable anti-warp wall, and recommended safety factor (auto-synced with `Supports` & `Estimate`).
- **8 Geometric Figures**:
  1. `Flat Plate / Beam / Shelf` (3-point bending & axial)
  2. `Cantilever Arm / L-Bracket` (fixed-end bending — 4× higher stress than 3-point beam)
  3. `Hollow Box / Enclosure` (clamped panel bending & perimeter wall buckling)
  4. `Solid Cylinder / Rod / Pin` (diameter bending & Euler column buckling)
  5. `Hollow Tube / Pipe / Sleeve` (annular section modulus & local thin-wall buckling)
  6. `Cone / Frustum / Tapered Post` (tapered bending & axial crushing)
  7. `Hollow Sphere / Dome / Shell` (knockdown Zoelly thin-shell buckling & membrane yield)
  8. `Torus / Ring / Handle` (Castigliano curved-beam ring pull/crush)
- **Linked Target Load (`kg` ↔ `N`)**: Type in either kilograms or Newtons (`1 kg = 9.80665 N`), pick Loading Mode (`Bending`, `Compression`, `Tension`, `Combined Worst-Case`) and Print Orientation (`XY 100%`, `45° 92%`, `Z 82%`).
- **Results & 1-Click CAD Sync**: Shows `ADEQUATE / MARGINAL / UNDER-THICK` badge, **Adequate Recommended Thickness (`mm`)**, **Safe & Breaking loads in `N` and `kg`** across all 3 loading modes, elastic deflection (`mm`), and an 8-point **AVX 1.0** thickness-vs-load curve. Use **`Read Dimensions From Selected Model`**, **`Use Recommended Thickness`**, or **`Send to Hollow Wall`**.

---

## 16. Creality Halot R6 Slicer (`.cxdlpv4`)

Switch to **`Halot R6`** (`Ctrl+L`):
- Native **HALOT-R6** profile (`1620 × 2560 px`, `82.62 × 130.56 × 160.0 mm`, `0.051 mm` pitch).
- Layer Height (`0.01–0.20 mm`), Bottom/Normal Exposure, Light-Off Delay, Lift/Retract speeds & heights, **Anti-Aliasing** (`1×`, `2×2`, `4×4` 7-bit grayscale RLE), Auto-Center XY, Auto-Drop Z.
- Background-threaded OpenMP + AVX Active Edge Table rasterizer keeps Wayland/Wayfire smooth with instant cancel, embedded `300×300` & `120×120` RGB565 thumbnails, interactive **Slice Layer Preview** scrubber, and **`File -> Inspect .cxdlpv4 File...`** CRC-32/IEEE0 integrity verifier.

---

## 17. 3D Print Diagnostics, Repair & 10 GB RAM Budget

Open **`Diag / HW`**:
- **Mesh Diagnostics**: Single-object or multi-select watertightness badge, vertices/triangles, world size (`mm`), surface area (`cm²`), volume (`cm³`), open/non-manifold/degenerate counts, and mesh RAM.
- **10 GB DDR3 Hardware Monitor**: Live CPU ISA (`AVX 1.0`, `SSE4.2`), OpenGL 3.3 GPU, Wayland platform, process RSS, `/proc/meminfo` available RAM, and configurable **App RAM Ceiling** (`1.0–8.5 GiB`, default `6.5 GiB`) protecting against OOM crashes.

---

## 18. Android Companion App (vivo V60 Lite 5G)

Pre-built signed `arm64-v8a` APKs: **[stl-clo-android/stl-clo-v0.5-arm64-v8a.apk](../stl-clo-android/stl-clo-v0.5-arm64-v8a.apk)** and **[halot-r6-companion-android/halot-r6-companion-v0.5-arm64-v8a.apk](../halot-r6-companion-android/halot-r6-companion-v0.5-arm64-v8a.apk)**.
```bash
adb install -r stl-clo-android/stl-clo-v0.5-arm64-v8a.apk
adb install -r halot-r6-companion-android/halot-r6-companion-v0.5-arm64-v8a.apk
```
- **Touch**: 1-Finger Drag = Orbit · 2-Finger Drag = Pan · 2-Finger Pinch = Zoom · Tap = Select / Multi-Select / Manual Support.
- **Toolbar**: `Import STL/OBJ`, `+Box`, `+Cone`, `+Sphere`, `Copy`, `Paste`, `Auto Copy`, `Undo`, `Subdiv`, `Bulge`, `Hollow 2mm`, `Multi-Sel`, `+Auto Sup`, `Sup->Obj`, `Merge+Fix`, `Manual Sup`, `Resin Exp`, `Sup Thick`, `Strength`, `Slice Halot R6`, `Save STL`, `Save OBJ`, `Frame`.

---

## 19. Complete Keyboard & Mouse Shortcut Reference

| Shortcut | Action |
|---|---|
| `Ctrl+N` | New Scene |
| `Ctrl+S` / `Ctrl+Shift+S` | **Save** / **Save As (`.stl` / `.obj`)...** |
| `Ctrl+I` / `Ctrl+O` | Open STL/OBJ / Import Blender OBJ (with axis & unit options) |
| `Ctrl+E` / `Ctrl+Shift+E` | Export Selected STL / Export All Visible Merged STL |
| `Ctrl+L` | Slice & Preview for Creality Halot R6 (`.cxdlpv4`) |
| `Ctrl+Z` / `Ctrl+Shift+Z` | Undo / Redo |
| `Ctrl+A` / `Ctrl+Shift+A` / `Ctrl+Shift+I` | Select All / Deselect All / Invert Selection |
| `Ctrl+C` / `Ctrl+X` / `Ctrl+V` / `Ctrl+Shift+V` | Copy / Cut / Paste / Paste In Place |
| `Shift+D` / `Ctrl+Shift+D` | Duplicate / **Auto Copy (Fill Build Plate)...** |
| `Delete` / `F2` / `Shift+A` | Delete Selected / Rename / Custom Parametric Primitive Dialog |
| `Q` / `G` / `R` / `S` | Select / Move / Rotate / Scale Tool |
| `P` | Manual Add Support Mode (`Ctrl+LMB` inside deletes nearest pin) |
| `F` / `A` | Frame Selected / Frame All |
| `0` / `1` / `3` / `7` / `5` | Isometric / Front / Right / Top / Ortho-Persp Toggle |
| `LMB` / `Ctrl+LMB` / `Shift+LMB` | Pick `[A]` / Toggle Multi-Select / Add & Set CSG `[B]` |
| `Drag Empty LMB` | 2D Marquee Box Select (`+Ctrl/Shift` to add) |
| `MMB` or `Alt+LMB` / `RMB` or `Shift+MMB` | Orbit Camera / Pan Camera |

---

## 20. Troubleshooting & FAQ

- **My `Bend`, `Twist`, or `Bulge` looks jagged or straight instead of curved!**
  - Your primitive doesn't have enough intermediate vertices yet. Click **`Subdivide Triangles (1 -> 4)`** 2–3 times before applying the deformer!
- **My deformer bent along the wrong direction after I rotated the object!**
  - Deformers act on the object's local axis. Click **`Transform -> Apply Transform (AVX)`** first to bake your rotation into the mesh vertices, then run the deformer.
- **Prints are snapping off supports and sticking to the resin vat (FEP)!**
  - Open **`Supports -> Anti-Snap Support Thickness (Resin & Room Temp)`**, set your resin type, actual room temperature, and vat film, then click **`Apply Thickness`** and **`Apply Safe Lift`**. Also tilt large flat surfaces `30°–45°` and warm cold resin toward `24–26 °C`.
- **Manual support hover preview shows a RED line**:
  - The hovered spot is either `< 0.25 mm` above the build plate (click **`Lift Model`**), on an upward-facing top face, or blocked with **`Touch Build Plate Only`** checked (uncheck it to allow Cyan model-to-model anchoring).
- **Imported Blender `.obj` is sideways or tiny**:
  - Use **`File -> Import Blender OBJ (Options)...`** (`Ctrl+O`), choose **`Convert Blender Y-Up -> Z-Up (+90 deg X)`**, and select the unit scale (e.g. `Meters (x1000.0)`).
- **Wayland startup fallback**: Force X11/XCB anytime via `QT_QPA_PLATFORM=xcb ./build/stl-clo`.
- **Want deeper sculpting recipes or C++ internals?** See [MODELING_GUIDE.md](MODELING_GUIDE.md) and [TECHNICAL_GUIDE.md](TECHNICAL_GUIDE.md).
