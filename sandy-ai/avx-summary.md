
# SandyR6 AVX Math Module Summary

## Overview

The `src/core/avx_math` module contains optimized C++ code for performing mathematical operations using the AVX (Advanced Vector Extensions) instruction set, which is supported by Sandy Bridge CPUs. This module includes functions for matrix transformations, mesh processing, and raycasting, all of which are crucial for rendering and simulation tasks in the SandyR6 project.

## Key Functions

### Mat4 Class

The `Mat4` class represents a 4x4 matrix used for various transformations such as translation, scaling, rotation, and perspective projection. The class includes methods for constructing identity matrices, translation, scaling, and rotation around axes. It also provides methods for multiplying matrices, transforming points and directions, and computing the transposed matrix.

#### Methods

- **`identity()`**: Returns an identity matrix.
- **`translation(const Vec3& t)`**: Constructs a translation matrix with the given translation vector `t`.
- **`scale(const Vec3& s)`**: Constructs a scaling matrix with the given scale vector `s`.
- **`rotation_x(float radians)`**: Constructs a rotation matrix around the x-axis by the given angle in radians.
- **`rotation_y(float radians)`**: Constructs a rotation matrix around the y-axis by the given angle in radians.
- **`rotation_z(float radians)`**: Constructs a rotation matrix around the z-axis by the given angle in radians.
- **`from_trs(const Vec3& pos, const Vec3& euler_deg, const Vec3& scl)`**: Constructs a transformation matrix from position, Euler angles (in degrees), and scale.
- **`perspective(float fov_y_rad, float aspect, float z_near, float z_far)`**: Constructs a perspective projection matrix.
- **`ortho(float left, float right, float bottom, float top, float z_near, float z_far)`**: Constructs an orthographic projection matrix.
- **`look_at(const Vec3& eye, const Vec3& target, const Vec3& up)`**: Constructs a look-at matrix for camera transformations.
- **`operator*(const Mat4& rhs)`**: Multiplies the current matrix with another matrix `rhs`.
- **`transform_point(const Vec3& p)`**: Transforms a point using the matrix.
- **`transform_dir(const Vec3& d)`**: Transforms a direction using the matrix.
- **`transposed()`**: Returns the transposed of the matrix.
- **`determinant_3x3()`**: Computes the determinant of a 3x3 submatrix.
- **`inverted(bool* ok)`**: Computes the inverse of the matrix, returning `true` if successful and `false` otherwise.

### AvxMeshMetrics Class

The `AvxMeshMetrics` class is used to store metrics related to mesh processing, such as surface area, signed volume, and number of degenerate triangles. It is returned by the `avx_compute_face_normals_and_metrics` function.

#### Methods

- **`surface_area_mm2`**: The total surface area of the mesh in square millimeters.
- **`signed_volume_mm3`**: The signed volume of the mesh in cubic millimeters.
- **`degenerate_triangles`**: The number of degenerate triangles in the mesh.

### avx_compute_face_normals_and_metrics Function

This function computes face normals and metrics for a mesh given its vertex positions, indices, and optional output arrays for normals. It uses AVX instructions to process multiple triangles simultaneously, improving performance on Sandy Bridge CPUs.

#### Parameters

- **`vx`, `vy`, `vz`**: Arrays of vertex positions (x, y, z).
- **`i0`, `i1`, `i2`**: Arrays of triangle indices.
- **`tri_count`**: The number of triangles in the mesh.
- **`out_nx`, `out_ny`, `out_nz`**: Optional output arrays for face normals.

#### Returns

- An instance of `AvxMeshMetrics` containing the computed metrics.

## Implementation Details

### AVX Instructions

The implementation uses AVX instructions to perform vectorized operations, such as matrix multiplication and cross product calculations. The code is designed to take advantage of the SIMD (Single Instruction, Multiple Data) capabilities of AVX to process multiple data points in parallel.

### SIMD Optimization

- **Matrix Multiplication**: The `operator*` method uses AVX intrinsics to perform matrix multiplication efficiently.
- **Cross Product**: The `cross` method computes the cross product of two vectors using AVX instructions.
- **Length Calculation**: The `length_sq` method calculates the squared length of a vector using AVX instructions.

### Performance Considerations

- **Parallel Processing**: The function uses OpenMP to parallelize the processing of triangles, which can significantly improve performance on multi-core CPUs.
- **Memory Alignment**: The code ensures that data is aligned to 32-byte boundaries to take advantage of AVX's alignment requirements.

## Conclusion

The `src/core/avx_math` module provides optimized C++ functions for mathematical operations using AVX instructions. These functions are essential for rendering and simulation tasks in the SandyR6 project, leveraging the power of AVX to improve performance on Sandy Bridge CPUs. The implementation details, including the use of AVX instructions and parallel processing, ensure that these functions are efficient and effective for handling complex mathematical operations in the context of 3D graphics and simulations.

---

