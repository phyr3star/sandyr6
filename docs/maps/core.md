# Tier-2 Map: Shared C++ Core (`src/core/` & Android `core/` Mirror)

Load with `docs/AI_MAP.md`. Mirror geometry/slicer/lab files (EXCEPT `avx_math.*`, `mat4_aabb.cpp`, `isa/`, `gpu/`, `memory_budget.*`) identically to `sandyr6-android/app/src/main/cpp/core/` and keep `cmake/SandyR6Isa.cmake` in sync.

## Modular ISA Dispatch (`src/core/isa/`) & Math Shell
- Shell: `avx_math.hpp` (64B `AlignedVector`, `Vec3`/`Mat4`/`AABB`/`CpuInfo`, forwarding API), `avx_math.cpp` (GPU->ISA wrappers), `mat4_aabb.cpp`.
- Dispatch: `isa/isa_types.hpp` (`IsaLevel`, `IsaKernelTable`), `isa/isa_dispatch.cpp` (CPUID+XGETBV, `SANDYR6_FORCE_ISA`).
- Scalar Fallback (`-mno-avx`): `isa/scalar_geom.cpp`, `isa/scalar_curves.cpp`.
- AVX 1.0 Fallback (`-mavx -mno-avx2 -mno-fma`): `isa/avx1_geom.cpp`, `isa/avx1_normals.cpp`, `isa/avx1_raycast.cpp`, `isa/avx1_curves_exp.cpp`, `isa/avx1_curves_mech.cpp`.
- AVX2+FMA3+DDR4 (`-mavx2 -mfma -mbmi2 -mf16c`): `isa/avx2_xform.cpp`, `isa/avx2_deform.cpp`, `isa/avx2_normals.cpp`, `isa/avx2_raycast.cpp`, `isa/avx2_curves_exp.cpp`, `isa/avx2_curves_mech.cpp`.
- Android NEON (`sandyr6-android/app/src/main/cpp/core/`): `neon_math.{hpp,cpp}` + `avx_math.hpp` alias.

## Vulkan Compute GPU Offload (`src/core/gpu/`) & Dynamic Memory
- GPU Offload: `gpu/gpu_compute.hpp`, `gpu/vk_context.hpp`, `gpu/vk_loader.cpp` (`dlopen`), `gpu/vk_pipeline.cpp`, `gpu/vk_compute.cpp`, `gpu/gpu_compute_stub.cpp`, `gpu/shaders/{transform_points,offset_normals}.comp`, `scripts/embed_spv.py`.
- Memory: `memory_budget.{hpp,cpp}` (dynamic `/proc/meminfo` DDR4/DDR3 ceilings + discrete VRAM guard).

## Mesh, Primitives, Bolts, Modifiers, CSG, Slicer & Labs
- Mesh/Primitives/Bolts: `mesh.{hpp,cpp}`, `primitives.{hpp,cpp}`, `bolt_factory.{hpp,cpp}`.
- Ops/CSG/I/O: `mesh_ops.{hpp,cpp}`, `csg.{hpp,cpp}`, `stl_io.{hpp,cpp}`, `obj_io.{hpp,cpp}`, `scene.{hpp,cpp}`, `project_io.{hpp,cpp}`.
- Slicer/Supports/Labs: `slicer_cxdlpv4.{hpp,cpp}`, `supports.{hpp,cpp}`, `structural_calc.{hpp,cpp}`, `cure_calc.{hpp,cpp}`, `uv_sim.{hpp,cpp}`.
