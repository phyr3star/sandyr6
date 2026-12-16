# Tier-2 Map: Shared C++ Core (`src/core/` & Android `core/` Mirror)

Load with `docs/AI_MAP.md`. Mirror every file EXCEPT `avx_math.*`/`memory_budget.*` identically to `sandyr6-android/app/src/main/cpp/core/` and keep `CMakeLists.txt` in sync (Desktop, Android, and Companion for `avx_math`/`mesh`/`slicer_cxdlpv4`/`memory_budget`).

## SIMD & Memory
- Desktop AVX 1.0: `avx_math.hpp`, `avx_math.cpp` (Vec3/Mat4/AABB/Ray, 8-wide xform/raycast/deform, Jacobs/Anti-Snap/Strength/Post-Cure curves, CPUID).
- Android NEON (`sandyr6-android/app/src/main/cpp/core/`): `neon_math.hpp`, `neon_math.cpp` + `avx_math.hpp` alias.
- Memory: `memory_budget.hpp`, `memory_budget.cpp` (10 GB DDR3 guard).

## Mesh, Primitives, Bolts, Modifiers, CSG & I/O
- Mesh: `mesh.hpp`, `mesh.cpp` (SoA `vx/vy/vz`, `i0/i1/i2`, revision).
- Primitives: `primitives.hpp`, `primitives.cpp` (box/cylinder/cone/plate/sphere/torus/tube).
- Bolt & Thread Factory: `bolt_factory.hpp`, `bolt_factory.cpp` (ISO M3-M12 watertight resin-aware bolts, hex/socket/countersunk heads, printable thread holes & cutters).
- Mesh Ops: `mesh_ops.hpp`, `mesh_ops.cpp` (transforms, smooth/subdiv/offset/hollow, deformers, plane cut, merge, seam-snapping & T-junction Repair & Weld with opt-in `cap_holes`).
- CSG: `csg.hpp`, `csg.cpp` (double-precision BSP Union/Subtract/Intersect + post-CSG repair).
- STL/OBJ: `stl_io.hpp`, `stl_io.cpp`; `obj_io.hpp`, `obj_io.cpp`.

## Halot R6 Slicer, Supports & Engineering Lab
- Slicer: `slicer_cxdlpv4.hpp`, `slicer_cxdlpv4.cpp` (11 Creality resin presets/blends/Jacobs, Z-bucket raster, NZW scanline, 7-bit RLE, RGB565 previews, BE CRC-32/IEEE0, print estimator).
- Supports v3 & Anti-Snap v2: `supports.hpp`, `supports.cpp` (5-ray collision, presets, routing, island/suction detection, 2D slice verify, Y-branch, Anti-Snap thickness evaluator).
- Structural Lab: `structural_calc.hpp`, `structural_calc.cpp`.
- Post-Cure Lab: `cure_calc.hpp`, `cure_calc.cpp`.
- UV Penetration Sim: `uv_sim.hpp`, `uv_sim.cpp` (OpenMP raycast + heatmap).
- Scene & `.sr6` Project I/O: `scene.hpp`, `scene.cpp`; `project_io.hpp`, `project_io.cpp`.
