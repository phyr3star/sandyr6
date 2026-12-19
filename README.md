# SandyR6 v0.7 — Sandy Bridge AVX 1.0 3D STL/OBJ Modeler, Supports Engine v3, Resin & Engineering Lab, Creality Halot R6 Slicer & Offline WiFi Companion

A native C++20 + Qt 6 + OpenGL 3.3 Core 3D STL modeling application designed specifically for:

- **CPU**: Intel Core i5-2520M (Sandy Bridge, 2C/4T) using strict **Intel AVX 1.0** (`-march=sandybridge -mavx -msse4.2 -mpopcnt -mno-avx2 -mno-fma`)
- **GPU**: Intel HD Graphics 3000 (OpenGL 3.3 Core Profile, GLSL 3.30)
- **RAM**: **10 GB DDR3** unified memory budget with live `/proc/meminfo` monitoring, 32-byte aligned Structure-of-Arrays (SoA) indexed meshes, streaming STL I/O, and memory-capped Undo/Redo history
- **OS & Compositor**: **Manjaro Linux** running natively on **Wayland** under **Wayfire** (`QT_QPA_PLATFORM=wayland;xcb`)

## Features

- **STL & Blender OBJ Open / Save / Export** *(enhanced in v0.3r2)*:
  - Direct **`Save` (`Ctrl+S`)**, **`Save As (.stl / .obj)...` (`Ctrl+Shift+S`)**, and **`Save Selected As (.stl / .obj)...`** with active file tracking in the window title, supporting **Binary STL**, **ASCII STL**, and **Blender Wavefront OBJ** (both Z-Up and Y-Up, preserving multi-object `o <name>` components).
  - Import & export both **Binary STL** and **ASCII STL** (auto-detected, millimeter units, spatial-hash vertex welding).
  - Full **Blender-compatible Wavefront `.obj`** reader & writer: supports multi-object `o`/`g` component splitting (edit individual parts in the Scene Outliner!), triangles/quads/n-gons (ear-clipping triangulation), `v/vt/vn` & negative relative indices, optional Y-up→Z-up axis conversion & unit scaling, 1-click **Convert OBJ to STL...** in the UI, and headless CLI conversion (`./build/sandyr6 --convert-obj-to-stl in.obj out.stl`).
- **Parametric 3D Primitives & Exact mm Sizing**: Box, Cylinder, Cone/Frustum, UV Sphere, Torus, Hollow Tube, Base Plate with direct `X × Y × Z mm` creation inputs, a custom parametric dimensions dialog, direct `Size (mm)` scaling on existing objects (uniform or per-axis), and 1-click **Fit to Halot R6**.
- **Interactive OpenGL 3.3 Core Viewport**:
  - Orbit (`MMB` or `Alt+LMB`), Pan (`RMB` or `Shift+MMB`), Zoom (`Scroll`), Frame Selected (`F`), Frame All (`A`).
  - Camera presets (`0` Isometric, `1` Front, `3` Right, `7` Top, `5` Perspective/Orthographic toggle).
  - Shading modes: Solid Flat (CAD), Solid Smooth, Wireframe Overlay, Wireframe, X-Ray, and Normal Diagnostic (highlights inverted backfaces in red).
  - 220×220 mm 3D printer build plate grid with colored world axes.
  - **AVX 1.0 8-wide Möller–Trumbore ray-triangle picking & Multi-Select**: `LMB` selects primary `[A]`, `Ctrl+LMB` toggles multi-selection, `Shift+LMB` adds secondary `[B]` (for CSG & multi-select), drag on empty space for **2D Marquee Box Selection**, `Ctrl+A` Select All / `Ctrl+Shift+A` Deselect / `Ctrl+Shift+I` Invert, plus full Outliner `Ctrl/Shift` multi-selection.
  - Interactive 3D Transform Gizmos (`Q` Select, `G` Move, `R` Rotate, `S` Scale) supporting single objects and multi-selected assemblies around group center, with optional 1 mm Grid Snap.
- **Mesh Editing, AVX Deformers, Shape Sculpting & CSG Booleans** *(expanded in v0.3)*:
  - Classic deformers: Mirror (X/Y/Z), Taper (AVX), Twist, Bend, Laplacian Smooth (AVX lerp), Normal Offset/Inflate (AVX), Subdivide (1→4), Planar Cut/Slice with face capping, Merge All Visible, Apply/Bake Transform (AVX), Drop to Build Plate (`Z=0`), Flip Normals, Repair & Weld.
  - **v0.3 Shape Sculpting & Arrays**: **Hollow Shell** (resin wall-thickness hollowing via AVX), **Bulge/Pinch** (vase/hourglass/teardrop), **Spherize** (cube/cone→sphere morph), **Shear/Skew** (oblique cones/brackets), **Fluted Wave & Organic 3D Noise Displacement**, and **Radial Polar Array** (gears, crowns, bolt rings, petals).
  - **Multi-Select Clipboard & Auto Copy (`Ctrl+Shift+D`)**: Single & multi-object Copy/Cut/Paste/Paste-In-Place/Duplicate plus **Auto Copy / Fill Build Plate** (auto-packs max copies onto Halot R6 with 90° auto-rotation check, Fixed Copy Count, or Custom `Cols × Rows` grid — cloning resin supports and multi-part assemblies cleanly in one undo step).
  - **CSG Boolean Engine**: Union (`A + B`), Subtract (`A - B`), Intersect (`A & B`).
  - **Immediate 3D Viewport Synchronization** *(v0.4)*: Globally monotonic atomic `Mesh::revision` IDs guarantee instant GPU VBO re-uploads on every support add/delete/rebuild, Planar Cut, Radial Array, Repair, and Undo/Redo; live keyboard-tracked transform spinboxes with 800 ms Undo coalescing; and real-time XY support tracking when moving supported models.
  - **Documentation**: Read the **[Complete User Manual](docs/USER_MANUAL.md)**, the **[Morph Tools & Modeling Guide](docs/MODELING_GUIDE.md)**, and the line-by-line **[Technical Guide](docs/TECHNICAL_GUIDE.md)**.
- **Scene Outliner Grouping & Reordering** *(new in v0.7)*:
  - Non-destructive **`SceneGroup`** folders (`Ctrl+G` Group, `Ctrl+Shift+G` Ungroup, `F2` Rename) with **drag-and-drop** reordering & group assignment in the `QTreeWidget` Scene Outliner, **`↑ Up` / `↓ Down`** reorder controls, right-click context menu, group visibility toggle, and click-to-select all members — mirrored to Android JNI & `Scene` tab.
- **Supports Engine v3 (Auto, Manual & Assembly-Aware)** *(overhauled in v0.7)*:
  - **`Fine/Keycap`**, **Light**, **Medium**, and **Heavy** presets plus customizable Z-Lift, Overhang Angle, Base Spacing, **Support Density %** (`10%–100%`), Top/Mid/Bottom diameters, contact depth, dog-leg build-plate routing, sparse degree-bounded **X-cross-bracing**, and beveled skate **raft**.
  - **v3 Detection & Reliability**: Connected overhang-patch clustering (preserves 100% of high-poly keycap/miniature overhangs), strictly downward mesh-connected geodesic cantilever filtering, sharp-rim **Leading-Edge Stabilizer Rails**, **Zero-Drop Island Guarantee** with 5-ray shaft clearance and optional slim internal fallback, **Y-Branch Tree Merging** for cleaner cavities, **Assembly/Group-Aware** sibling obstacle routing, **Seamless Single-Skin** stitched support pillars, and a built-in **2D Slice-Verified Island Auto-Heal + Suction-Cup Cavity Detector**.
  - **Interactive Manual Support Mode (`P` / `-Support`)**: Analytical ray generation + watertight AVX triangle-edge raycasting, real-time routed support hover preview (green = build plate, cyan = model anchor, red = blocked/too low), live red overhang highlighting, and click-to-place / click-to-delete across all visible models — fully undoable and automatically sliced into `.cxdlpv4`!
  - **Standalone Support Mesh & Unified Repair**: Clone any `[Supports]` mesh as an independent unlocked editable 3D object (`Copy Supports as Object`) and unify/repair it with the supported model in one click (`Merge & Repair w/ Model`).
  - **Anti-Snap Support Thickness Calculator v2 (Resin Type, Blends & Room Temp, AVX 1.0)**: Models Creality resin presets + custom % blends, resin green-state strength, Arrhenius temperature-viscosity FEP peel suction, vat film (`FEP`, `Worn FEP`, `nFEP/PFA`, `ACF`), and selected model footprint/volume/height to prevent prints snapping and sticking to the vat — with 1-click **Apply Thickness** and **Apply Safe Lift**.
- **Creality Halot R6 Resin Slicer (`.cxdlpv4`)** *(upgraded to Non-Zero Winding Solid Union in v0.7)*:
  - Native **HALOT-R6** profile (`1620 × 2560 px`, `82.62 × 130.56 × 160.0 mm`, `0.051 mm` XY pitch) with matching viewport build volume wireframe.
  - Background-threaded OpenMP + AVX Active Edge Table (AET) resin slicer using **Non-Zero Winding Solid Union** (zero black XOR voids where support tips, joints, braces, rafts, or multi-part components overlap!) with optional **2×2 / 4×4 supersampled anti-aliasing** (7-bit grayscale RLE + 64-bit word-skipping encoder).
  - Software-rendered **300×300** & **120×120** RGB565 RLE touchscreen previews, full exposure/lift/retract parameters, and exact **CRC-32/IEEE0** footer verified against native Creality Halot R6 `.cxdlpv4` output.
  - Built-in interactive **Slice Layer Preview** scrubber and `.cxdlpv4` integrity inspector.
- **Live Print Time, Resin & AVX Exposure Estimator (`Estimate` tab)**:
  - **AVX 1.0 Jacobs' Working Curve Exposure Estimator**: Recommends Normal/Bottom exposure, bottom layers, light-off delay, and lift speeds based on **Resin Type** (Standard, Plant-Based/Eco, ABS-Like, Water-Washable, Fast 8K, Tough/Engineering, Flexible TPU, Ceramic-Filled, Castable), measured **Resin Density (`g/mL`)**, **Pigment**, **Temperature**, **UV Intensity**, and model XY footprint — with 1-click **Apply to Halot R6**.
  - Real-time print duration breakdown (bottom exposure, normal exposure, light-off delay, Z-axis lift/retract/settle) driven directly by all active Halot R6 printer settings.
  - Resin volume (model vs. supports + configurable wash/coat loss), weight (g), cost, bottle usage progress bar, and Halot R6 build-volume fit check.
- **Structural Thickness & Load Capacity Calculator (`Strength` tab — Newtons & Kilograms, AVX 1.0)**:
  - Calculates adequate wall/section thickness and **Safe & Breaking load capacity in Newtons (`N`) and Kilograms (`kg`)** across **9 post-cured resins** and **8 geometric figures** (*Plate/Beam, Cantilever Bracket, Hollow Box, Solid Cylinder/Rod, Hollow Tube, Cone/Frustum, Hollow Sphere/Dome, Torus/Ring*).
  - Evaluates Bending, Compression/Euler Buckling, Tension, elastic deflection, Z-layer orientation anisotropy, and an 8-point **AVX 1.0** thickness-vs-load curve — with 1-click **Read Dimensions From Selected Model** and **Send to Hollow Wall**.
- **3D Print Diagnostics & Hardware Monitor**:
  - Watertight / manifold edge checking, degenerate triangle detection, bounding dimensions (mm), surface area (cm²), signed volume (cm³), and estimated PLA filament weight (g).
  - Live CPU/AVX, OpenGL renderer, Wayland platform, and 10 GB DDR3 memory budget tracker.
- **100% Offline Creality Halot R6 WiFi Companion (Desktop Linux + Android `arm64-v8a`)** *(new in v0.5)*:
  - Standalone zero-cloud local LAN companion (`sandyr6-companion/` for Manjaro Wayland AVX 1.0 and `sandyr6-companion-android/` for vivo V60 Lite 5G Dimensity 7360-Turbo ARMv8.2-A NEON + HW-CRC32).
  - Strict RFC-1918 local-LAN guard (`ws://<printer-ip>:18188`), exact Creality Halot DES-CBC (`"a85e9d68"` + `LowerKey`) authentication, live back-and-forth telemetry & sparkline graph (zero upload required), live `PRINT_PARA_SET` parameter tuning, job controls (`START_PRINT`, `PRINT_PAUSE`, `PRINT_STOP`), ACK-paced `Qt qCompress` chunked `.cxdlpv4` upload with `CHECK_DATA` (`checkstate=1`) MD5 verification, built-in `.cxdlpv4` UV layer inspector/patcher/peak-peel scanner, and a `127.0.0.1` Virtual Simulator.

## Build & Run (Manjaro Linux)

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Launch natively under Wayfire:

```bash
./build/sandyr6
# Open an STL or Blender OBJ file directly:
./build/sandyr6 test-stls/cherry_r1_outemu_components.obj
# Or convert a Blender OBJ directly to STL from the terminal:
./build/sandyr6 --convert-obj-to-stl test-stls/cherry_r1_outemu_components.obj keycap.stl
```

## Backups & Mobile Port
- `v0.0/` contains the complete frozen v0.0 backup (source, tests, CMake files, and compiled `v0.0/build/stl-clo-v0.0` executable).
- `v0.3-r0/` contains the complete frozen v0.3-r0 backup (source, tests, docs, CMake files, and compiled `v0.3-r0/build/stl-clo-v0.3-r0` executable).
- `sandyr6-android/` contains the native **Android (ARMv8.2-A NEON + OpenGL ES 3.2)** port targeting the **vivo V60 Lite 5G (MediaTek Dimensity 7360-Turbo)**, completely detached from Qt and Wayland.
