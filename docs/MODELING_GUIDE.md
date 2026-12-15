# SandyR6 v0.4 — Morph Tools & Shape Modeling Guide

This guide is the complete modeling reference for transforming simple parametric primitives (**Box, Cylinder, Cone/Frustum, UV Sphere, Torus, Hollow Tube, Base Plate**) or imported **Blender `.obj` / `.stl`** files into complex, watertight, 3D-printable parts in **SandyR6 v0.4** (on both Linux Desktop AVX 1.0 and Android ARMv8.2 NEON).

> Looking for the full application handbook (UI, viewport, slicer, supports, estimator, Android APK)? See the **[Complete User Manual](USER_MANUAL.md)**.

---

## 1. Golden Rules Before Using Any Morph Tool

1. **Subdivide First for Smooth Curves**:
   - Every morph/deformer (`Taper`, `Twist`, `Bend`, `Bulge/Pinch`, `Spherize`, `Shear`, `Fluted Wave`, `Organic Noise`, `Laplacian Smooth`) repositions **existing vertices**.
   - A default `2 × 2 × 2` box has very few intermediate vertices — bending or bulging it without subdividing creates jagged faceted segments.
   - Click **`Subdivide Triangles (1 -> 4)`** in the **Modifiers** tab **1 to 3 times** before running organic morphs. Aim for `4,000 – 50,000` triangles for silky-smooth curves on Intel Core i5-2520M while keeping Creality Halot R6 slicing fast.
2. **Bake Transforms Before Axis-Based Morphs**:
   - Axis-aligned morphs (`Taper`, `Twist`, `Bend`, `Bulge/Pinch`, `Shear`, `Radial Array`) operate in the object's **local coordinate space** along `X`, `Y`, or `Z`.
   - If you rotated or non-uniformly scaled an object in the **Transform** tab, click **`Apply Transform (AVX)`** first so the local axes match what you see on screen!
   - *(Note: `Planar Cut` automatically bakes the world transform before slicing so the `mm` cut coordinate always matches world coordinates.)*
3. **Always Verify Watertightness**:
   - Check the **Diag / HW** tab after complex morph chains, `Hollow Shell`, or `Boolean CSG`. Look for the green **`WATERTIGHT / PRINTABLE`** badge. If any open edges appear, click **`Repair & Weld`**.
4. **Undo Freely (`Ctrl+Z` / `Ctrl+Shift+Z`)**:
   - Every morph pushes a RAM-budgeted undo snapshot, so you can experiment safely with different amplitudes, axes, and combinations.

---

## 2. Complete Reference of Morph, Deform & Sculpt Tools (`Modifiers` Tab)

### 2.1 Resolution & Symmetry Tools

#### Subdivide Triangles (`1 -> 4`)
- **What it does**: Splits every triangle into 4 smaller coplanar triangles by inserting shared midpoints along each edge (exact topological sharing — preserves watertightness).
- **Memory guard**: Checks the 10 GB DDR3 RAM ceiling before allocating (`4×` triangle count per click).
- **Tip**: 1 click on a `1,440`-tri sphere produces `5,760` tris; 2 clicks produces `23,040` tris — ideal for `Organic Noise` or `Fluted Wave` sculpting.

#### Mirror (`Mirror X` / `Mirror Y` / `Mirror Z`)
- **What it does**: Reflects vertex coordinates across the chosen local plane and automatically flips triangle winding so surface normals stay outward-facing.
- **Multi-Select**: Works on all selected unlocked objects in one undo step.
- **Tip**: Combine **`Duplicate` (`Shift+D`)** + **`Mirror X`** + **`Union (A+B)`** (or **`Merge Selected`**) to build symmetrical left/right assemblies like brackets, wings, or armor plates.

---

### 2.2 Classic AVX Deformers (`AVX Deformers & Mesh Ops` Group)

All axis-dependent deformers use the **`Axis`** selector (`X Axis`, `Y Axis`, `Z Axis`) at the top of the panel.

#### Taper *(AVX 1.0 / ARM NEON)*
- **Control**: `Taper` factor (`-0.90` to `+3.00`, default `-0.35`).
- **Math**: Normalizes vertex coordinate along the chosen axis to `t ∈ [0, 1]` (bottom to top), then scales the two perpendicular axes by `s = max(0.05, 1.0 + factor * t)`.
  - `factor < 0` (e.g., `-0.50`): Narrows the top to 50% width — turns boxes into pyramids/frustums and cylinders into tapered nozzles.
  - `factor > 0` (e.g., `+0.60`): Flares the top outward — great for funnels, megaphones, lamp shades, and flanged skirts.
- **Example**: Start with a Cylinder (`30×30×40 mm`), `Axis = Z`, `Taper = -0.45` → clean truncated cone/cup.

#### Twist
- **Control**: `Twist` angle (`-720°` to `+720°`, default `45°`).
- **Math**: Rotates vertices around the chosen axis by `angle * (t - 0.5)` from bottom (`t=0`) to top (`t=1`).
- **Requires subdivision**: Yes (at least 2 subdivisions on boxes/cylinders).
- **Best uses**: Spiral vases, twisted columns, drill flutes, braided handles, screw-like decorative spindles.

#### Bend
- **Control**: `Bend` angle (`-360°` to `+360°`, default `45°`).
- **Math**: Maps the mesh's length `L` along the chosen axis onto a circular arc of radius `R = L / θ` (bending toward the secondary perpendicular axis). Positive and negative angles bend in opposite directions.
- **Requires subdivision**: Yes (2–3 subdivisions along the shaft).
- **Best uses**: Curved horns from cones, pipe elbows (`90°`) and U-bends (`180°`) from cylinders/tubes, arched handles, hooks, and crescents.

#### Laplacian Smooth *(AVX 1.0 / ARM NEON Lerp)*
- **Controls**: `Iterations` (`1`–`25`, default `2`) and `Lambda` strength (`0.05`–`0.90`, default `0.35`).
- **Math**: On each pass, computes the average position of all connected neighbor vertices and blends each vertex toward that average via `pos = pos * (1 - lambda) + avg * lambda`.
- **Note**: Smoothing slightly shrinks sharp corners; follow with a small `+0.2 mm` **`Inflate / Offset`** if you need exact outer dimensions preserved.
- **Best uses**: Softening faceted shapes after `Subdivide`, removing harsh spikes after `Organic Noise`, rounding boxy CSG junctions.

#### Inflate / Normal Offset *(AVX 1.0 / ARM NEON)*
- **Control**: `Inflate` distance (`-50.0` to `+50.0 mm`, default `+1.0 mm`).
- **Math**: Moves every vertex along its smooth area-weighted vertex normal: `v' = v + n * distance_mm`.
- **Best uses**:
  - Positive (`+0.3` to `+2.0 mm`): Thickening delicate miniature limbs, straps, or walls so they survive resin washing.
  - Negative (`-0.10` to `-0.25 mm`): Adding mechanical press-fit clearance to plugs, pegs, or keycap stems before printing.

---

### 2.3 Shape Sculpting & Morph Tools (`Shape Sculpting & Arrays` Group)

#### Bulge / Pinch
- **Control**: `Bulge` strength (`-0.80` to `+2.00`, default `+0.40`), uses `Axis`.
- **Math**: Applies a smooth half-sine radial bell curve `scale = max(0.08, 1.0 + strength * sin(π * t))` perpendicular to the chosen axis. Both ends (`t = 0` and `t = 1`) stay fixed at `1.0×`, while the midpoint (`t = 0.5`) reaches maximum expansion or pinch.
  - **Positive (`+0.20` to `+1.00`)**: Expands the middle into a barrel, vase belly, lantern, gourd, or teardrop.
  - **Negative (`-0.20` to `-0.70`)**: Pinches the middle into an hourglass, waisted chalice, or ergonomic tool grip.
- **Tip**: Chain **`Bulge (+0.45)`** + **`Taper (-0.25)`** on a subdivided cylinder to create classic ceramic amphora/vase silhouettes in two clicks.

#### Spherize *(AVX 1.0 / ARM NEON)*
- **Control**: `Spherize` factor (`-0.80` to `+1.00`, default `+0.65`).
- **Math**: Computes the mesh centroid `C` and average vertex radius `R_avg`, then interpolates each vertex's radial distance toward `R_avg`:
  - **`+1.00`**: Pure sphere projection — morphs a subdivided cube into a quad-topology sphere!
  - **`+0.30` to `+0.70`**: Pillowed / rounded dice, cushions, river pebbles, soft organic enclosures.
  - **`-0.15` to `-0.60`**: Inverse-spherize (pinches faces inward while pulling corners outward into star/spiked polyhedra).

#### Shear / Skew *(AVX 1.0 / ARM NEON)*
- **Control**: `Shear` amount (`-2.00` to `+2.00`, default `+0.35`), uses `Axis`.
- **Math**: Shifts vertices laterally proportional to their centered height along the selected axis (`secondary += (primary - mid) * shear`).
- **Best uses**: Oblique/slanted cones (beaks, shark fins, sci-fi intakes, leaning towers), angled cable ducts, slanted ergonomic mounts.

#### Hollow Shell *(AVX 1.0 / ARM NEON)*
- **Control**: `Wall` thickness (`0.50` to `25.00 mm`, default `2.00 mm`).
- **Math**: Duplicates the outer shell, offsets the inner copy inward by `-wall_thickness_mm` along smooth normals, and flips the inner copy's triangle winding so the cavity forms a valid watertight hollow solid.
- **Halot R6 Resin Savings**: Typically cuts resin consumption by **60–80%** (visible immediately in the **`Estimate`** tab!).
- **Important for Resin Printing**: Always punch at least one **3–4 mm drain hole** near the lowest point of a hollowed model using **CSG Subtract (`A - B`)** with a small cylinder to prevent suction cups and trapped uncured resin.

#### Wave / Noise Displace (`Fluted Wave` & `Organic Noise`)
- **Controls**:
  - Mode selector: **`Fluted Wave`** or **`Organic Noise`**.
  - `Amp` (`-15.0` to `+15.0 mm`, default `1.2 mm`): Peak surface displacement along smooth vertex normals.
  - `Freq` (`0.05` to `2.00`, default `0.30`): Spatial frequency of ripples/ridges.
- **How each mode works**:
  - **`Fluted Wave`**: Combines radial angular harmonics and axial sine waves along the surface — creates architectural column fluting, scalloped vases, ribbed grips, and corrugated shells.
  - **`Organic Noise`**: Deterministic 2-octave 3D value noise — transforms spheres and plates into rocks, asteroids, coral, bark texture, or rough terrain.
- **Tip**: For subtle tactile grip texture on a handle, use `Fluted Wave` with `Amp = 0.35 mm`, `Freq = 0.80`, then follow with **`Twist (45°)`**!

#### Radial Array
- **Controls**: `Array N` count (`2`–`48`, default `6`) and `R` radius (`0.0` to `500.0 mm`, default `15.0 mm`), uses `Axis`.
- **What it does**: Offsets the mesh by `R mm` radially and duplicates it `N` evenly-spaced times (`360° / N`) around the chosen axis, merging all copies into a single mesh.
- **Best uses**: Gear teeth, turbine/fan blades, crown spikes, bolt-hole cutters (use as `[B]` in **CSG Subtract**!), flower petals, circular vents.

---

### 2.4 Cutting, Merging & Boolean CSG Tools

#### Planar Cut / Slice
- **Controls**: `X / Y / Z Plane`, exact `Position (mm)`, **`Keep Above (>=)`**, **`Cap Cut Face`**.
- **What it does**: Bakes the object's transform into world mm, slices all triangles cleanly along the plane, discards the unwanted half, and optionally triangulates a watertight flat cap across the cut loop.
- **Best uses**: Flattening the bottom of organic sculpted spheres/figurines for bed adhesion, splitting models taller than `160 mm` (Halot R6 Z limit) into printable halves.

#### Merge Selected / Merge All Visible
- **Where**: **Mesh** menu or **Transform -> Quick Actions** (`Merge Selected` / `Merge All Visible`).
- **What it does**: Combines 2+ objects (with their world transforms baked) into one unified mesh. With **Multi-Select** (`Ctrl+Click`, `Shift+Click`, Marquee Box, or Outliner), **`Merge Selected`** lets you combine specific parts without touching the rest of the scene.

#### Boolean CSG (`Union A+B`, `Subtract A-B`, `Intersect A&B`)
- **Selection**: Primary object is **`[A]`** (gold bounding box), Secondary object is **`[B]`** (cyan bounding box, set via **`Shift+Left-Click`** or multi-selecting two items). Use **`Swap A <-> B`** to flip them before subtracting.
- **Result**: Produces a new watertight Boolean solid and hides the original `A` and `B` (still intact in the Outliner if you want to reuse or unhide them).

---

## 3. Multi-Select & Auto Copy Modeling Workflows

### Multi-Select Editing
- **`Ctrl + Left-Click`** in viewport: Toggle individual objects in/out of selection.
- **`Shift + Left-Click`** in viewport: Add object to selection and assign as CSG Secondary `[B]`.
- **Drag on empty viewport space**: Draw a **2D Marquee Box** to select multiple objects at once (hold `Ctrl` or `Shift` to add to existing selection).
- **Scene Outliner**: Supports full `Ctrl+Click` and `Shift+Click` range selection.
- **Group Actions**: Move (`G`), Rotate (`R`), Scale (`S`) gizmos transform all selected objects around their combined center; **`Size (mm)`**, **`Drop to Plate`**, **`Fit to Halot R6`**, **`Mirror`**, **`Apply Transform`**, **`Export Selected STL`**, and **`Auto Supports`** all operate cleanly on multi-selected assemblies!

### Batch Production with Auto Copy (`Ctrl+Shift+D`)
Once you have sculpted and supported a part (or a multi-part assembly), click **`Auto Copy / Fill Plate...`** (or press **`Ctrl+Shift+D`**):
- **Auto-Fill Build Plate**: Automatically packs the maximum number of copies onto your active build plate (`Halot R6 82.62×130.56 mm` or `220×220 mm`), checking whether auto-rotating `90°` around Z fits even more parts!
- **Fixed Copy Count** or **Custom Grid (`Cols × Rows`)**: Tile exact quantities with configurable `Part Spacing (mm)` and `Plate Margin (mm)`.
- **Support-Aware**: When **`Clone & shift resin supports with each copy`** is checked, every copy inherits cleanly shifted support pins and rebuilt support pillars — ready to slice immediately!

---

## 4. Step-by-Step Recipes: Turning Basic Shapes Into Complex Models

### Recipe 1 — Curved Organic Horn / Claw (Cone → Subdivide → Bend → Twist)
1. Left dock: set `X = 16`, `Y = 16`, `Z = 55 mm` → click **`Cone`**.
2. **Modifiers**: click **`Subdivide Triangles (1 -> 4)`** twice.
3. Set `Axis = Z Axis`, `Bend = 65 deg` → **`Bend`**.
4. Optional flair: `Twist = 40 deg` → **`Twist`**, `Bulge = 0.20` → **`Bulge/Pinch`**, `Smooth (2, 0.30)` → **`Smooth`**.
5. **Transform** → **`Drop to Plate (Z=0)`**.

### Recipe 2 — Sculpted Spiral Fluted Vase (Cylinder → Bulge → Taper → Fluted Wave → Twist → Hollow)
1. Left dock: set `X = 34`, `Y = 34`, `Z = 65 mm` → click **`Cylinder`**.
2. **Modifiers**: click **`Subdivide Triangles (1 -> 4)`** twice.
3. Silhouette: `Axis = Z`, `Bulge = 0.45` → **`Bulge/Pinch`**, then `Taper = -0.20` → **`Taper`**.
4. Texture: **`Fluted Wave`**, `Amp = 1.4 mm`, `Freq = 0.40` → **`Displace`**, then `Twist = 75 deg` → **`Twist`**.
5. Hollow inside: `Wall = 2.5 mm` → **`Hollow Shell`**.
6. Carve open mouth: spawn a `22 × 22 × 20 mm` **`Cylinder`** positioned at the top rim, select Vase `[A]` + `Shift+Click` Cylinder `[B]` → **`Subtract (A-B)`**.

### Recipe 3 — Rounded Dice / Pillowed Enclosure (Box → Subdivide → Spherize → Smooth)
1. Left dock: set `X = 24`, `Y = 24`, `Z = 24 mm` → click **`Box`**.
2. **Modifiers**: click **`Subdivide Triangles (1 -> 4)`** twice.
3. Set `Spherize = 0.40` → click **`Spherize`** (rounds corners smoothly while keeping flat-ish faces).
4. Optional: `Smooth (1 iter, 0.25)` → **`Smooth`** for bevelled edges.

### Recipe 4 — Mechanical Gear or Mounting Flange (Radial Array + CSG Union/Subtract)
1. Tooth: `X = 4`, `Y = 6`, `Z = 8 mm` → **`Box`**.
2. **Modifiers**: `Axis = Z`, `Array N = 14`, `R = 20.0 mm` → **`Radial Array`**.
3. Hub: `X = 40`, `Y = 40`, `Z = 8 mm` → **`Cylinder`**. Select Hub `[A]`, `Shift+Click` Teeth `[B]` → **`Union (A+B)`**.
4. Center bore: `X = 8`, `Y = 8`, `Z = 16 mm` → **`Cylinder`** at `Z = -4 mm`. Select Gear `[A]`, `Shift+Click` Bore `[B]` → **`Subtract (A-B)`**.
5. Check **Diag / HW** → confirm **`WATERTIGHT / PRINTABLE`**.

### Recipe 5 — Oblique Sci-Fi Fin / Angled Duct (Cone/Tube → Shear → Mirror)
1. Spawn a `20 × 20 × 45 mm` **`Cone`** (or **`Tube`** for an angled duct).
2. **Modifiers**: `Subdivide` once, set `Axis = Z`, `Shear = 0.55` → **`Shear`**.
3. Need a matching left/right pair? Press **`Shift+D`** (Duplicate) → **`Mirror X`**.

### Recipe 6 — Organic Asteroid / Rock / Relief (Sphere → Subdivide → Organic Noise → Planar Cut)
1. Spawn a `35 × 35 × 35 mm` **`Sphere`**, click **`Subdivide Triangles (1 -> 4)`** once.
2. Select **`Organic Noise`**, `Amp = 3.5 mm`, `Freq = 0.14` → **`Displace`**.
3. Click **`Smooth`** (`2 iters, 0.35`).
4. Flatten base: **Planar Cut** `Z Plane = 5.0 mm`, `Keep Above` ✓, `Cap Cut Face` ✓ → **`Execute Planar Cut`** → **`Drop to Plate (Z=0)`**.

### Recipe 7 — Production Batch of Custom Keycaps on Creality Halot R6
1. **`File -> Import STL / OBJ...`** → open `cherry_r1_outemu_components.obj` (loads all 4 components).
2. Press **`Ctrl+A`** (Select All) → **`Mesh -> Merge Selected Objects`** (or keep multi-selected as an assembly!).
3. **Supports** tab: pick **Medium**, `Support Density = 50%`, `Z-Lift = 5.0 mm` → **`+ All (Auto Supports)`** (places ~12 clean supports).
4. Press **`Ctrl+Shift+D`** (**Auto Copy / Fill Plate**) → `Auto-Fill Build Plate`, `Spacing = 3.0 mm`, `Clone supports` ✓ → fills the Halot R6 plate automatically!
5. Check **Estimate** tab for exact resin mL & print time → **Halot R6** tab → **`Slice & Preview Layers...`** → **`Save .cxdlpv4 File...`**.

---

## 5. Resin-Aware Screw Holes, Printed Threads & Mechanical Mounts (Beginner-to-Pro Tutorial)

Designing screw holes and **directly 3D-printed threads** for **MSLA photopolymer resin** (such as the Creality Halot R6) is fundamentally different from FDM filament printing. If you model resin threads using standard metal-machining or FDM PLA/PETG dimensions, the hole will weld shut during curing, the first turn will chip off, or the boss will split in half.

This tutorial assumes **zero prior experience modeling screw holes or threads**, explains every concept in plain English, focuses heavily on **directly printed screw threads in Standard UV and Plant-Based (Bio-PLA) resins**, and walks you click-by-click through building reliable threaded holes and mounts in **SandyR6**.

---

### 5.0 Screw & Thread Basics (If You Have Never Modeled a Screw Hole Before)

Before touching any 3D tools, learn the **6 measurements** every screw hole uses:

```text
         <------------ Boss Outer Diameter (OD) ------------>
         +--------+    \   Entry Chamfer (45° Cone)   /    +--------+
         |        |     \   protects fragile rim     /     |        |
         |  Boss  |      >   /\                 /\  <      |  Boss  |
         |  Wall  |     /   /  \  <-- Pitch -->/  \  \     |  Wall  |
         | (>=3mm)|    |   |    \_____________/    |  |    | (>=3mm)|
         |        |    |   |<-- Minor Ø (inner) -->|  |    |        |
         |        |    |<------ Major Ø (outer) ----->|    |        |
         |        |     \                             /    |        |
         |        |      +--- Bottom Relief Cavity --+     |        |
         |        |      |  (1.5mm extra + 1.2mm vent)=====|========|
         +--------+------+---------------------------+-----+--------+
```

1. **Nominal Size (`M6`, `M8`, etc.) & Major Diameter**: For a metric **`M6`** screw, the outermost peak-to-peak diameter of the metal threads is **`6.0 mm`**. That outer diameter is the **Major Diameter**.
2. **Minor Diameter**: The innermost valley-to-valley core diameter of the thread (for `M6 × 1.0`, the metal bolt's minor core is `~4.9 mm`).
3. **Pitch (mm per full turn)**: The vertical distance from one thread peak to the next.
   - Example: **`M3 × 0.5`** moves only `0.5 mm` per turn (**very fine — too tiny for reliable direct resin printing**).
   - Example: **`M6 × 1.0`** moves `1.0 mm` per turn (**medium-coarse — prints well in resin!**).
   - Example: **`M8 × 1.25`** or **`M10 × 1.5`** (**coarse — prints cleanly even in Standard & Plant-Based PLA resin!**).
4. **Radial Clearance (The #1 Secret to Working 3D-Printed Threads!)**:
   - If you subtract an exact `6.00 mm` bolt model from a block, a real `6.00 mm` metal screw **will NOT fit** — resin light bleed and cure shrinkage shrink the printed hole to `~5.75 mm`!
   - You must offset every thread wall outward by **`+0.10 to +0.18 mm` radially** (`+0.20 to +0.36 mm` on diameter) so the metal screw glides smoothly without splitting the resin.
5. **Lead-In Chamfer (Conical Funnel Entry)**:
   - A `45°` beveled funnel (`Cone` cutter) at the top mouth of the hole. Without it, starting a metal bolt crushes and chips the thin feather-edge of the first printed resin thread.
6. **Boss Wall & Engagement Depth**:
   - **Boss**: The raised cylinder of solid material surrounding the hole.
   - **Engagement Depth**: How deep the screw threads engage. Because resin is ~10× softer than steel, engage at least **`1.5×–2.0×` the screw diameter** (e.g., `9–12 mm` deep for `M6`) so the load spreads across `9–12` full thread turns.

> **Core 3D-Modeling Trick ("Boolean Subtraction")**: You never sculpt internal threads from scratch inside a hole! Instead, you take a **solid male screw shape** (slightly inflated for resin clearance), place it where you want the hole, and run **Boolean `Subtract (A - B)`** in SandyR6. The screw shape acts like a cookie-cutter, carving perfect negative female threads inside your part!

---

### 5.1 How Standard & Plant-Based (PLA) Resin Properties Affect Threads & Mounts

All mechanical numbers below come directly from SandyR6's **Resin & Engineering Lab (`F6 -> Strength`)**:

| Resin Class (Creality / Generic) | Elongation | Tensile / Comp. | Stiffness (`E`) | HDT | Moisture (`Hygro`) | Behavior for Directly Printed Threads |
|---|---:|---:|---:|---:|---:|---|
| **Standard UV / Standard Plus / 8K** | `5.0–7.0%` | `44–62 / 74–98 MPa` | `1900–2250 MPa` | `58–64 °C` | `0.07–0.08` *(low)* | **Crisp, sharp threads**, holds dimension well, **but brittle & notch-sensitive**. Must blunt sharp roots, use `>= 3.0 mm` boss walls, and never force a tight bolt. |
| **Plant-Based / Bio-PLA Resin** | `7.0–8.0%` | `36–40 / 62–64 MPa` | `1500–1550 MPa` | `52 °C` | **`0.38` *(high!)*** | **Softer & lower strength** than Standard (`-30%` tensile), **lower heat resistance (`52 °C`)**, and **absorbs humidity (`0.38`)** which makes tight threads swell and seize over time! Needs **extra clearance (`+0.15–0.18 mm` radial)**, **deeper thread engagement (`2.0× Ø`)**, and **quick IPA wash (no long soaking)**. |
| **Water-Washable** | `4.0–4.5%` | `34–35 / 58–60 MPa` | `1650 MPa` | `54 °C` | **`0.45–0.48` *(very high)*** | **Avoid for printed threads or load mounts** — cracks from water absorption and hoop stress. |
| **ABS-Like / ABS-Like 2.0** | `18–24%` | `48–56 / 78–88 MPa` | `1950–2080 MPa` | `64–68 °C` | `0.06` *(low)* | **Forgiving & durable** — tolerates tighter clearances and repeated fastening. |
| **Tough / Engineering** | `30–32%` | `56–58 / 88–90 MPa` | `2200–2250 MPa` | `72 °C` | `0.10` *(low)* | **Best mechanical resin** for repeated thread wear and higher clamping loads. |

#### Five Physical Rules Every Resin Modeler Must Respect
1. **Thermoset — NEVER Use Heat-Set Inserts!** Cured UV resin (Standard, Plant-Based PLA, ABS-Like, or Tough) is a **thermoset**, not a meltable thermoplastic like FDM PLA filament. Touching a soldering iron to resin chars, smokes, and cracks the boss instead of flowing. *(Note: "Plant-Based PLA Resin" is still a thermoset UV photopolymer made with bio-derived soybean/lactic oligomers — it does **NOT** melt like FDM PLA spool filament!)*
2. **Standard UV vs. Plant-Based PLA Thread Trade-Off**:
   - **Standard / 8K resin** is **harder and crisper** (`E ~ 2000 MPa`), so printed threads look razor-sharp, *but* if a screw binds even slightly, the low `5–6%` elongation causes a sudden brittle snap.
   - **Plant-Based / PLA resin** is **slightly less snappy (`7–8%` elong.)**, *but* has lower shear strength (`36–40 MPa`), higher viscosity (`320 cP` — traps uncured liquid inside fine thread valleys!), lower HDT (`52 °C` — creeps faster under bolt preload), and **high moisture absorption (`0.38`)** that swells narrow bores shut if you don't give them extra clearance.
3. **405 nm Light Bleed & Cure Shrinkage**: On the Halot R6 (`0.051 mm` XY pixels), UV light scatter + `1–3%` cure shrinkage make internal bores and female threads print **`0.15–0.30 mm` tighter in diameter** than CAD (and bottom burn-in layers bloom inward another `0.20–0.40 mm`).
4. **Resin-on-Resin Galling**: Screwing raw cured resin against raw cured resin generates high dry friction that grinds thread peaks into fine white powder. Always add a whisper of dry lubricant (PTFE spray, graphite pencil dust, or candle wax) on resin-to-resin threads.
5. **Avoid Liquid Anaerobic Threadlocker**: Standard blue/red liquid threadlockers can chemically craze and crack acrylic/PLA photopolymers. Use **Nyloc nuts**, **split washers**, or **PTFE tape** if you need vibration locking.

---

### 5.2 Directly 3D-Printed Screw Threads: Size Limits & Exact Settings (Standard vs. Plant-Based PLA)

Can you print working screw threads directly in **Standard** or **Plant-Based PLA** resin on the Creality Halot R6? **Yes — if you choose the right thread size, clearance, layer height, and wash process!**

#### Direct-Printed Female Thread Cheat Sheet (for Real Metal Bolts or Printed Screws)

| Thread Size & Pitch | Slices / Turn (`0.03 mm` Z) | Standard UV Resin Feasibility & **`Inflate` Radial Offset** | Plant-Based (PLA) Resin Feasibility & **`Inflate` Radial Offset** | Min Thread Depth | Min Boss Outer `Ø` |
|---|---:|---|---|---:|---:|
| **M3 × 0.5** | `16` | **Not recommended** (bleed welds `0.5 mm` pitch; strips easily). Use nut or bonded insert. | **Do not print** (too fine + viscous `320 cP` traps resin in valleys). | — | — |
| **M4 × 0.7** | `23` | **Light-duty only** (tiny covers/knobs). `Inflate = +0.13 mm` (`+0.26 mm Ø`), `0.025 mm` Z. | **Borderline / very light duty**. `Inflate = +0.16 mm` (`+0.32 mm Ø`), `0.025 mm` Z. | `8 mm` | `11 mm` |
| **M5 × 0.8** | `26` | **Good for light–medium lids/mounts**. `Inflate = +0.13 mm` (`+0.26 mm Ø`), `0.030 mm` Z. | **Usable for light duty**. `Inflate = +0.16 mm` (`+0.32 mm Ø`), `0.030 mm` Z. | `10 mm` | `13 mm` |
| **M6 × 1.0** | `33` | **Sweet spot! Reliable & crisp.** `Inflate = +0.12 mm` (`+0.24 mm Ø`), `0.030 mm` Z. | **Good! Reliable light–medium mount.** `Inflate = +0.16 mm` (`+0.32 mm Ø`), `0.030 mm` Z. | `11–12 mm` | `14–15 mm` |
| **M8 × 1.25** | `41` | **Very strong & smooth.** `Inflate = +0.12 mm` (`+0.24 mm Ø`), `0.030–0.040 mm` Z. | **Very reliable** (handles humidity well). `Inflate = +0.16 mm` (`+0.32 mm Ø`), `0.030–0.040 mm` Z. | `14–16 mm` | `17–18 mm` |
| **M10 × 1.5** | `50` | **Excellent** (caps, clamps, tripod/camera adapters). `Inflate = +0.12 mm`, `0.050 mm` Z OK. | **Excellent** (low stress per turn). `Inflate = +0.16 mm`, `0.050 mm` Z OK. | `16–20 mm` | `20–22 mm` |
| **M12 × 1.75 / `1/4"-20`** | `42–58` | **Excellent** (`1/4"-20` tripod mounts work great in Standard!). `Inflate = +0.13 mm`. | **Excellent** (`1/4"-20` camera/light mounts). `Inflate = +0.17 mm`. | `14–20 mm` | `16–24 mm` |

> **Why `Inflate = +0.12 mm` equals `+0.24 mm` diameter**: SandyR6's **`Inflate / Normal Offset`** moves every vertex outward along its smooth surface normal. Expanding a thread cutter outward by `+0.12 mm` on every side widens the carved female hole by `2 × 0.12 = +0.24 mm` in diameter **and** automatically rounds sharp internal roots slightly — fighting brittle cracking in Standard & Plant-Based PLA resin!

#### The 6 Golden Rules for Directly Printed Threads (Standard & Plant-Based PLA)
1. **Use `M6 × 1.0` or coarser whenever possible** (`1.0–1.75 mm` pitch). If your design forces `M2–M3`, skip printed threads and use **Tutorial B (Captive Nut)** or **Tutorial C (Bonded Brass Insert)** below.
2. **Always orient the threaded hole vertically (`Z`-axis)** on the Halot R6 build plate! Horizontal printed threads suffer overhang droop at the top arch of every thread turn, turning the bore oval so the screw binds.
3. **Drop layer height to `0.025–0.030 mm`** for `M4–M8` threads (in the **Halot R6** slicer tab). At `0.050 mm`, an `M5` thread (`0.8 mm` pitch) only gets `16` stair-steps per turn; at `0.030 mm` it gets `26+` smooth slices! *(Remember to recalculate exposure for `0.030 mm` in **`F6 -> Exposure Time`** so you don't over-expose and bloom the threads shut!)*
4. **Never leave a blind threaded hole unvented**: Add a `1.5 mm` deeper unthreaded bottom relief pocket + a `1.2 mm` side drain/air vent at the bottom. Plant-Based PLA resin (`320 cP`) is thick and stays trapped inside blind threads if IPA cannot flush straight through!
5. **Wash aggressively + Green-State Test-Fit before UV Post-Cure**:
   - Scrub/flush the threads with fresh IPA and a soft toothbrush (or syringe) right off the plate — **any tiny film of liquid resin left in the thread valleys will cure solid under UV and permanently weld the threads shut!**
   - For **Plant-Based PLA resin**, keep the IPA bath short (`2–3 min` max — never soak it for 15+ minutes or its `0.38` moisture sensitivity will swell and micro-crack the threads!) and blow completely dry with air.
   - **Pro Beginner Trick**: Once clean and dry (**before** UV post-curing), gently screw your real metal bolt in and out `1–2` times by fingers only (`no wrench!`). Green-state Standard/PLA resin gently burnishes away tiny pixel stair-steps without cracking. Brush out any tiny crumbs, then run your UV post-cure inside the **Safe Cure Window (`F6 -> Post-Cure`)** — never over-cure Standard resin into brittle glass!
6. **Keep Torque Gentle & Add a Flat Washer**: Tighten **finger-tight + 1/8 turn max**. Always put a flat steel washer under the bolt head so the clamping force spreads across the boss top rather than prying the top thread upward.

---

### 5.3 Step-by-Step Zero-Experience Tutorial: Modeling Directly Printed Screw Threads (Built-In Bolt Factory)

#### Tutorial A1 — Precision Directly Printed Female Thread (`M6` / `M8` / `1/4"-20`) Inside SandyR6

SandyR6 includes a built-in **Resin-Aware Bolt & Thread Factory** (`Add -> Bolt / Thread Factory...`, **`Ctrl+Shift+B`**, or **`Bolt...`** / **`Hole Cut...`** in the Left Dock) — zero external CAD tools or helix math required!

1. **Step 1 — Build Your Part & Reinforced Boss in SandyR6**:
   - Create your mounting plate (`Box`, e.g., `X = 30`, `Y = 24`, `Z = 6 mm`).
   - Add a raised **Boss** so an `M6` thread has a full `12 mm` engagement depth and `>= 3.5 mm` solid wall all around:
     - Spawn a **`Cylinder`**: `X = 14.5`, `Y = 14.5`, `Z = 14.0 mm` (for `M6` in Standard/PLA — leaves `~4.2 mm` wall around the `6.24 mm` hole and `2.0 mm` solid floor below a `12 mm` blind hole!).
     - Optional root fillet so the boss never snaps off the plate: spawn a short **`Cylinder`** (`X = 17.0`, `Y = 17.0`, `Z = 2.5 mm`) at the plate surface → **Modifiers**: `Axis = Z`, `Taper = -0.15` → **`Taper`**.
     - Select Plate `[A]`, `Shift+Click` Boss `[B]` → **`Union (A+B)`** (repeat with the tapered fillet collar).
2. **Step 2 — Generate a Resin-Compensated Thread Cutter (`Hole Cut...` or `Ctrl+Shift+B`)**:
   - Click **`Hole Cut...`** in the Left Dock (or **`Add -> Bolt / Thread Factory...`**).
   - Set:
     - **Part Mode**: **`Screw-Hole Thread Cutter (Subtract A-B)`**
     - **Thread Preset**: **`M6 x 1.00 (Resin Sweet Spot)`** *(or `M8`, `M10`, `1/4"-20 UNC`)*
     - **Resin Fit**:
       - Pick **`Standard UV / 8K Resin (+0.12 mm)`** for crisp Standard UV resin (`+0.24 mm Ø` clearance automatically baked in!), **OR**
       - Pick **`Plant-Based / Bio-PLA Resin (+0.16 mm)`** for Plant-Based PLA resin (`+0.32 mm Ø` clearance automatically baked in for `320 cP` viscosity & `0.38` humidity swelling!).
     - **Thread / Nut Len**: **`13.0 mm`** (for a `12 mm` deep hole, or `4 mm` taller than a through-plate).
     - **Crest/Root Flat**: keep **`16%`** (automatically flattens brittle V-notches so Standard & PLA resin won't crack!).
     - **Add 45° top entry chamfer**: keep **checked ✓** (automatically flares the top of the cutter into a `45°` funnel so the first printed thread never chips!).
   - Click **`OK`** — SandyR6 spawns a 100% watertight helical `ThreadCutter_M6x13` right on the plate!
3. **Step 3 — Position & Carve the Female Threads (`Subtract A-B`)**:
   - Move (`G`) the `ThreadCutter` so it is centered on your Boss `(X, Y)` and its top chamfer sits flush with the top face of your boss (leaving `>= 2 mm` solid floor if blind, or poking cleanly out both ends if it's a through-hole!).
   - Left-click your **Mount/Boss** (`[A]`, gold box), then **`Shift+Left-Click`** your **`ThreadCutter`** (`[B]`, cyan box) → click **`Subtract (A-B)`**!
   - *(Tip: Orbit straight down the bore or toggle `Wireframe` — you will see crisp spiral threads AND a clean `45°` lead-in chamfer carved in one click!)*
4. **Step 4 — Add a Blind-Hole Bottom Relief & Drain Vent** *(skip if it's a through-hole)*:
   - Spawn a `6.5 × 6.5 × 2.0 mm` **`Cylinder`** right at the very bottom of the threaded bore and **`Subtract (A-B)`** (gives chips/bolt tip room so the screw never bottoms out and jacks the threads apart).
   - Spawn a `1.2 × 1.2 × 12.0 mm` **`Cylinder`**, rotate `90°` on `X`, **`Apply Transform (AVX)`**, position it exiting from that bottom relief pocket out the side wall, and **`Subtract (A-B)`** so thick `320 cP` Plant-Based PLA resin flushes out cleanly during IPA washing.
5. **Step 5 — Verify & Print a 10-Minute Calibration Coupon First!**
   - Open **`Diag / HW`** → confirm green **`WATERTIGHT / PRINTABLE`** (click **`Repair & Weld`** if needed).
   - **Beginner Pro Habit**: Before printing a huge 4-hour housing, print a tiny `15 × 15 × 12 mm` test cube with **3 test holes** cut using `Custom` radial clearance `+0.10`, `+0.13`, and `+0.16 mm` in your exact Standard or Plant-Based PLA resin at `0.030 mm` layer height. Test your real screw in all three holes — pick the one that spins smoothly by hand with zero wobble, and use that exact radial clearance for your whole project!

---

#### Tutorial A2 — Printing Matching Male Bolts & Female Hex Nuts (or Threaded Caps)

If **both** the bolt and the nut/hole are printed in **Standard** or **Plant-Based PLA** resin:

1. **Go Coarse & Chunky**: Pick **`M8 x 1.25`**, **`M10 x 1.50`**, or **`M12 x 1.75`** in the Bolt Factory (`Bolt...`).
2. **Use Matching Resin Fit Presets on Both Parts**:
   - Male Bolt (`Male Bolt / Screw`): select **`Standard UV`** (`-0.06 mm` radial shrink) or **`Plant-Based PLA`** (`-0.08 mm` radial shrink), and choose your Head Style (`Hex`, `Socket Cap`, `Countersunk`, `Pan`, or `None` for a threaded stud).
   - Female Nut (`Threaded Hex Nut`) or Hole (`Thread Cutter`): select the same **`Standard UV`** (`+0.12 mm`) or **`Plant-Based PLA`** (`+0.16 mm`) preset.
   - Combined radial gap = **`0.18 mm` (`0.36 mm Ø`)** for Standard UV and **`0.24 mm` (`0.48 mm Ø`)** for Plant-Based PLA — spins cleanly without humidity lockup!
3. **Dry-Lubricate Before First Full Tightening**: Rub a dry pencil tip (graphite), candle wax, or PTFE dry spray onto the male threads — transforms gritty resin-on-resin threads into a silky twist!

---

### 5.4 Comparing All 4 Resin Fastener Methods (When NOT to Print Threads)

Directly printed threads are awesome for `M6+` caps, mounts, and light-to-medium fasteners — **but** for tiny screws (`M2–M4`) or high-load structural brackets in Standard/PLA resin, metal-on-metal methods are dramatically stronger:

| Method | Best Resins | Strength & Repeatability | When to Choose It |
|---|---|---|---|
| **A. Directly Printed Threads (`M6+` / Coarse)** | **Standard UV, Plant-Based PLA**, ABS-Like, Tough | **Medium** (light–medium loads; `M6–M12+` works cleanly with `0.03 mm` Z & `+0.12–0.16 mm` `Inflate`) | Knobs, caps, camera/tripod `1/4"-20` mounts, quick-access covers, parts where you want zero extra hardware. |
| **B. Through-Bolt + Captive Hex Nut (Strongest)** | **All resins** (especially Standard & Plant-Based PLA!) | **Highest** (resin is only in compression `62–98 MPa`; zero thread wear) | Structural brackets, load-bearing hinges, small `M2–M5` bolts, any high-clamp joint. |
| **C. Bonded Knurled Brass Insert (Best Blind Hole)** | **All resins** (Standard, PLA, ABS-Like, Tough) | **High** (unlimited screw cycles in small `M2–M5` blind holes) | Compact blind bosses where a nut won't fit and `M3` printed threads are too small. |
| **D. Green-State Hand-Tapped Hole (`M3–M6`)** | **ABS-Like / Tough ONLY** (`>= 18%` elong.) | **Medium** (not recommended for brittle Standard `5%` or soft PLA `36 MPa`) | Compact covers printed in tough engineering resins. |

---

### 5.5 Halot R6 Clearance Hole, Nut Pocket & Bonded Insert Cheat Sheet (`M2–M5`)

When using **Method B (Through-Bolt + Captive Nut)** or **Method C (Bonded Brass Insert)** instead of direct printed threads, use these Halot R6-compensated CAD diameters (`mm`). *(For **Plant-Based PLA resin**, add an extra `+0.05 to +0.10 mm` to close-fit bores to allow for moisture swelling.)*

| Metric Screw | Close Clearance Bore | Free Clearance Bore | SHCS Counterbore (`Ø × Depth`) | Captive Hex Nut Across-Flats (`AF + 0.30`) & Pocket Depth | Bonded Brass Insert Bore (`Insert OD + 0.25`) | Green-State Tap Pilot *(ABS-Like/Tough)* | Min Boss Outer `Ø` *(Standard/PLA vs. ABS-Like)* |
|---|---:|---:|---|---:|---:|---:|---|
| **M2** | `2.35 mm` | `2.55 mm` | `4.4 × 2.3 mm` | `4.30 mm` (`D = 2.0 mm`) | `3.45 mm` *(Ø3.2 ins.)* | `1.75 mm` | `8.0 / 6.5 mm` |
| **M2.5** | `2.85 mm` | `3.05 mm` | `5.2 × 2.8 mm` | `5.30 mm` (`D = 2.4 mm`) | `3.75 mm` *(Ø3.5 ins.)* | `2.20 mm` | `9.0 / 7.5 mm` |
| **M3** | `3.35 mm` | `3.60 mm` | `6.1 × 3.4 mm` | `5.80 mm` (`D = 2.8 mm`) | `4.45–4.85 mm` *(Ø4.2–4.6)* | `2.65 mm` | `10.5 / 8.5 mm` |
| **M4** | `4.40 mm` | `4.70 mm` | `7.6 × 4.4 mm` | `7.30 mm` (`D = 3.6 mm`) | `5.85–6.25 mm` *(Ø5.6–6.0)* | `3.50 mm` | `13.0 / 10.5 mm` |
| **M5** | `5.45 mm` | `5.80 mm` | `9.2 × 5.4 mm` | `8.30 mm` (`D = 4.5 mm`) | `6.85–7.25 mm` *(Ø6.6–7.0)* | `4.40 mm` | `15.5 / 12.5 mm` |

> **Edge & Wall Rule**: Keep at least **`2.5–3.0 mm` radial wall** around any bore in **Standard / Plant-Based PLA** (`>= 2.0 mm` in **ABS-Like / Tough**), and keep every hole center at least **`1.8×` the hole diameter** away from an outer edge so the bolt never tears out the side!

---

### 5.6 Step-by-Step Alternative Mounts in SandyR6 (For `M2–M5` or Heavy Loads)

#### Tutorial B — Reinforced M3 Through-Bolt Mount with Counterbore & Captive Nut Slot

Best for **Standard** and **Plant-Based PLA** when using small `M2–M5` screws or carrying heavy loads:

1. **Create the Base Flange**: Set `X = 30`, `Y = 20`, `Z = 6 mm` → **`Box`** (or **`Base Plate`**). *(Minimum `6 mm` leaves `2.8 mm` for the nut pocket + `3.2 mm` solid resin web under the bolt head.)*
2. **Optional Boss Collar + Root Fillet**: If your wall is thinner than `5 mm`, add a `10.5 × 10.5 × 7.0 mm` **`Cylinder`** boss + a `12.5 × 12.5 × 2.0 mm` flared collar (`Axis = Z`, `Taper = -0.18`), then **`Union (A+B)`**.
3. **Carve the Clearance Hole**: Spawn a `3.45 × 3.45 × 12.0 mm` **`Cylinder`** (`3.55 mm` for Plant-Based PLA), center it at `(X, Y)`, and **`Subtract (A-B)`**.
4. **Carve the Counterbore & Entry Chamfer**: Subtract a `6.1 × 6.1 × 3.6 mm` **`Cylinder`** sunk `3.4 mm` into the top face (plus an inverted `Cone` dipping `0.8 mm` into the rim to eliminate elephant's foot).
5. **Carve the Captive Nut Slot**: Spawn a **`Box`** sized `X = 5.80` (`5.90` for PLA), `Y = 12.0`, `Z = 3.0 mm` sliding in from the side edge of the part with at least `3.0 mm` of solid resin between the slot and the bolt head, then **`Subtract (A-B)`**.
6. **Multi-Bolt Circle Shortcut**: Before subtracting a single hole cutter, run **`Modifiers -> Radial Array`** (`Axis = Z`, `Array N = 4` or `6`, `R = 12.0 mm`), then subtract all holes in **one** **`Subtract (A-B)`**!
7. **Check Watertightness**: Open **`Diag / HW`** → confirm **`WATERTIGHT / PRINTABLE`**.

---

#### Tutorial C — Blind Boss for a Bonded Knurled Brass Insert (Zero Heat-Set!)

Best when you need small `M2–M5` blind threads in **Standard** or **Plant-Based PLA** resin:

1. **Oversized Boss**: For a `4.6 mm` OD M3 knurled insert (`5.0 mm` long), create a `10.5 × 10.5 × 8.5 mm` **`Cylinder`** boss + `Taper (-0.20)` base fillet → **`Union (A+B)`**.
2. **Slip-Fit Bore + Bottom Glue Relief**: Subtract a **`4.85 mm`** (`4.90 mm` for PLA) **`Cylinder`** cut **`6.5 mm` deep** (`insert_length + 1.5 mm`), plus a `0.6 mm` conical top chamfer. The brass insert must drop in by finger pressure with **zero** hammering!
3. **Side Air/Resin Vent**: Subtract a horizontal `1.2 × 1.2 × 12.0 mm` **`Cylinder`** piercing the bottom `1.5 mm` pocket out the boss side (prevents printing suction cups and lets air/excess glue escape).
4. **Bond After Washing & Curing**: Thread a waxed/greased sacrificial M3 screw into the insert, coat the outer knurls lightly with **2-part epoxy** (or thick CA gel / liquid UV resin + 405 nm UV torch for translucent parts), slide flush into the dry bore, let cure fully, and remove the sacrificial screw.

---

### 5.7 Orientation, Slicing & `F6` Engineering Lab Checklist

Before slicing to `.cxdlpv4` on the Creality Halot R6, run through these six quick checks:

1. **Print Orientation**:
   - **Vertical (`Z`-aligned)**: **Mandatory for directly printed threads (`M4–M12`)** and best for round clearance bores on the `0.051 mm` pixel grid.
   - **Tilted `30°–45°`**: OK for plain clearance holes (add `+0.10 mm` clearance), but **avoid tilting fine directly printed threads** because overhang droop distorts the upper flank of every turn.
   - **Flat on `Z = 0`**: Bottom burn-in layers bloom holes `0.2–0.4 mm` tighter — always subtract a `0.8–1.0 mm` bottom chamfer on holes touching the build plate!
2. **Layer Height & Exposure (`F6 -> Exposure Time`)**:
   - Use **`0.025–0.030 mm` layer height** for directly printed `M4–M8` threads (`0.050 mm` is fine for `M10+` and plain clearance holes).
   - Recalculate exact exposure time in **`F6 -> Exposure Time`** for your exact Creality Standard or Plant-Based PLA resin and layer height — even `+0.4 s` over-exposure blooms printed threads shut!
3. **Eliminate Suction Cups & Trapped Resin**:
   - Never face a closed blind hole straight downward toward the FEP film. Face blind threaded holes **upward**, or add a `1.2 mm` side vent so thick `320 cP` Plant-Based PLA resin drains cleanly.
4. **Verify Boss Load & Temperature (`F6 -> Strength`)**:
   - Pick **`Creality Standard UV`** or **`Creality Plant-Based PLA`** (or test an `85/15` Flexible blend!), set your **`Ambient Temp`** (watch Plant-Based PLA's **`52 °C` HDT** — keep it away from hot car dashboards or warm stepper motors!), and target **`SF >= 2.5`**.
5. **Respect the Safe Post-Cure Window (`F6 -> Post-Cure` & `UV Simulator`)**:
   - **Under-cured** Plant-Based PLA threads creep and strip easily; **over-cured** Standard UV threads turn glassy and shatter on tightening. Always use SandyR6's **Post-Cure** timer!
6. **Assembly Torque**:
   - Wash & dry completely → green-state test-fit printed threads once → post-cure → dust with dry PTFE/graphite if resin-on-resin → place a **flat metal washer** under every bolt head → tighten **finger-tight + 1/8 turn max**!

---

## 6. Morph Troubleshooting

| Symptom | Cause | Fix |
|---|---|---|
| Bend / Twist / Bulge looks blocky or jagged | Too few vertices on primitive | Undo (`Ctrl+Z`), click **`Subdivide Triangles (1 -> 4)`** 1–2 times, then re-apply morph. |
| Morph happened along the wrong direction | Object had unbaked rotation in Transform tab | Undo, click **`Apply Transform (AVX)`**, then re-apply morph. |
| Mesh turns dark red in Normal Check mode | Inverted face winding | Click **`Flip Normals`** or **`Repair & Weld`**. |
| `Hollow Shell` shows self-intersecting inner walls | `Wall` thickness larger than half the thinnest section | Undo and reduce `Wall (mm)` (e.g., `1.5–2.0 mm` for small miniatures). |
| CSG Boolean warns "Select A and B first" | Only 1 object selected | Left-Click `[A]`, then **`Shift+Left-Click`** `[B]` (or select 2 items in the Outliner). |
