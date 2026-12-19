# Session Summary: AVX Math & Main.cpp Analysis

- **File Relationship**: `main.cpp` serves as the application entry point (CLI and GUI initialization) but **does not directly include or call** the AVX math functions found in `avx_math.hpp`. The AVX logic resides in the `sandyr6` namespace and is likely invoked internally by modules like `obj_io.hpp` or `ui/main_window.hpp` during model processing.
- **AVX Optimization Strategy**: The `avx_math.hpp` header implements **Intel AVX 1.0 (Sandy Bridge)** optimizations, processing **8 floats simultaneously** (256-bit registers) using SIMD instructions to accelerate 3D geometry calculations.
- **Key Data Structures**:
  - `AlignedAllocator`: Ensures 32-byte memory alignment for efficient AVX load/store operations.
  - `Vec3`, `Mat4`, `AABB`, `Ray`, `RaycastHit`: Core geometric and collision data structures.
  - `CpuInfo`: Structure used to detect CPU capabilities (AVX, AVX2, FMA, SSE4.2).
- **Core AVX Kernels**:
  - **Transformations**: `avx_transform_points` and `avx_transform_points_copy` apply 4x4 matrices to 8 vertices at once.
  - **Geometry Analysis**: `avx_compute_aabb` calculates bounding boxes; `avx_compute_face_normals_and_metrics` computes normals, surface area, volume, and degeneracy for 8 triangles.
  - **Ray Tracing**: `avx_raycast_mesh` performs Möller–Trumbore intersection tests for 8 triangles simultaneously.
  - **Vertex Manipulation**: Functions for tapering, normal offsetting, and lerping vertices across 8 points.
  - **Scientific Evaluators**: Specialized kernels for photopolymerization exposure, support thickness (Arrhenius), structural load curves, and post-cure UV dosing.
- **Workflow Integration**:
  1. `main.cpp` handles CLI parsing (e.g., OBJ to STL conversion) and GUI setup.
  2. Internal modules (not shown) load geometry and prepare float arrays.
  3. If AVX is detected via `detect_cpu_info`, these modules call `avx_*` functions to process data in batches of 8, significantly boosting performance for slicing, conversion, and rendering tasks.
