# AVX Math Module Learning Path (SandyR6)

This module implements **rigid body transformations** using **SIMD vectorization**. Below is a curated learning path for mastering the code and understanding its mathematical foundations.

## 📚 Core Concepts to Master

### 1. **Linear Algebra Fundamentals**
   - Matrix multiplication rules ($M \cdot N$)
   - Homogeneous coordinates $(x,y,z,w)$
   - Rotation matrices as orthogonal transformations
   - Determinant properties of rotation matrices

### 2. **AVX Vectorization Techniques**
   ```cpp
   // Key optimization: SIMD dot product pattern
   float x = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12];
   
   // AVX-512 equivalent (simplified):
   __m128 v = _mm_set_ps(m[0], m[4], m[8], m[12]);
   __m128 d = _mm_load_si64((__m128*)(p));
   return _mm_add_ps(v, _mm_mul_ps(d, _mm_set1_ps(1.0f)));  // Simplified example
   ```

### 3. **Matrix Inversion Methods**
   - CRO (Crammer-Robinson-Gauss elimination) algorithm
   - Determinant-based singularity detection
   - LU decomposition basics

## 🔍 Code Analysis Checklist

| Component | Key Functions to Study | Mathematical Insight |
|-----------|------------------------|----------------------|
| `identity()` | Identity matrix construction | Basis for all transformations |
| `translation()`, `scale()` | Affine transforms | Linear + translation components |
| `rotation_x/y/z()` | Euler angle decompositions | Rotation matrices via rotation axes |
| `from_trs()` | Composite transformation pipeline | Sequential matrix multiplication order matters! |
| `perspective/ortho` | Camera projection math | Homogeneous coordinate conversion |
| `transform_point/dir()` | Point/direction vectors | How 3D points map to 2D screens |

## 🛠️ Implementation Patterns to Understand

### Pattern 1: **Matrix-Matrix Multiplication**
```cpp
// Standard implementation (O(n³))
Mat4::operator*(const Mat4& rhs) const { ... }

// AVX-optimized pattern for large matrices:
__m128 mat_vec_mul(const __m128* A, float v[4]) {
    return _mm_add_ps(_mm_load_si64(A), _mm_mul_ps(v, _set1(0.5f))); // Simplified example
}
```

### Pattern 2: **Point Transformation Pipeline**
```cpp
Vec3 transform_point(const Vec3& p) const {
    // Linear transformation + perspective division
    
    if (w > 0 && w < 1e9) {
        return normalize({x/w, y/w, z/w});
    } else {
        return {p.x, p.y, p.z}; // Handle infinity/zero cases
    }
}
```

## 🧪 Testing Strategy

### Unit Tests for Rotation Matrices:
```cpp
TEST_CASE("Rotation Matrix Properties") {
    auto r = rotation_z(45.0f);
    
    // Verify orthogonality: R^T * R should be identity
    Vec3 v1 = transform_point(Vec3{1.0f, 0.0f, 0.5f}, r);
    Vec3 v2 = transform_dir(Vec3{0.5f, 1.0f, -1.0f});
    
    EXPECT_NEAR(v1.x, 0.7071f, 1e-6);   // cos(45°) ≈ 0.707
    EXPECT_NEAR(v2.y, 1.4142f, 1e-8);  // sin(90°) * direction_y
