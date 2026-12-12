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

## 5. Morph Troubleshooting

| Symptom | Cause | Fix |
|---|---|---|
| Bend / Twist / Bulge looks blocky or jagged | Too few vertices on primitive | Undo (`Ctrl+Z`), click **`Subdivide Triangles (1 -> 4)`** 1–2 times, then re-apply morph. |
| Morph happened along the wrong direction | Object had unbaked rotation in Transform tab | Undo, click **`Apply Transform (AVX)`**, then re-apply morph. |
| Mesh turns dark red in Normal Check mode | Inverted face winding | Click **`Flip Normals`** or **`Repair & Weld`**. |
| `Hollow Shell` shows self-intersecting inner walls | `Wall` thickness larger than half the thinnest section | Undo and reduce `Wall (mm)` (e.g., `1.5–2.0 mm` for small miniatures). |
| CSG Boolean warns "Select A and B first" | Only 1 object selected | Left-Click `[A]`, then **`Shift+Left-Click`** `[B]` (or select 2 items in the Outliner). |
