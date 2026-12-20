// AVX2 + FMA3 vertex deformation kernels (taper, offset, lerp)
#include "core/isa/isa_types.hpp"

#include <algorithm>
#include <cmath>
#include <immintrin.h>

#ifdef SANDYR6_HAS_OPENMP
#include <omp.h>
#endif

namespace sandyr6::isa_avx2 {

void taper_vertices(float* x, float* y, float* z, std::size_t count,
                    int axis, float min_coord, float max_coord, float factor)
{
    const float span = max_coord - min_coord;
    if (count == 0 || std::fabs(span) < 1e-6f) return;
    float* primary = (axis == 0) ? x : (axis == 1 ? y : z);
    float* sec_a   = (axis == 0) ? y : x;
    float* sec_b   = (axis == 2) ? y : z;
    const float inv_span = 1.0f / span;

    const std::size_t simd_end = count & ~std::size_t(7);
    const __m256 vmin = _mm256_set1_ps(min_coord);
    const __m256 vinv = _mm256_set1_ps(inv_span);
    const __m256 vfac = _mm256_set1_ps(factor);
    const __m256 vone = _mm256_set1_ps(1.0f);
    const __m256 vlo  = _mm256_set1_ps(0.05f);

    for (std::size_t i = 0; i < simd_end; i += 8) {
        __m256 t = _mm256_mul_ps(_mm256_sub_ps(_mm256_loadu_ps(primary + i), vmin), vinv);
        __m256 s = _mm256_max_ps(vlo, _mm256_fmadd_ps(vfac, t, vone));
        _mm256_storeu_ps(sec_a + i, _mm256_mul_ps(_mm256_loadu_ps(sec_a + i), s));
        _mm256_storeu_ps(sec_b + i, _mm256_mul_ps(_mm256_loadu_ps(sec_b + i), s));
    }
    for (std::size_t i = simd_end; i < count; ++i) {
        const float s = std::max(0.05f, 1.0f + factor * (primary[i] - min_coord) * inv_span);
        sec_a[i] *= s;
        sec_b[i] *= s;
    }
}

void offset_along_normals(float* x, float* y, float* z,
                          const float* nx, const float* ny, const float* nz,
                          std::size_t count, float distance)
{
    if (count == 0) return;
    const std::size_t simd_end = count & ~std::size_t(7);
    const __m256 vd = _mm256_set1_ps(distance);
#ifdef SANDYR6_HAS_OPENMP
#pragma omp parallel for schedule(static) if(simd_end >= 16384)
#endif
    for (std::size_t i = 0; i < simd_end; i += 8) {
        _mm256_storeu_ps(x + i, _mm256_fmadd_ps(_mm256_loadu_ps(nx + i), vd, _mm256_loadu_ps(x + i)));
        _mm256_storeu_ps(y + i, _mm256_fmadd_ps(_mm256_loadu_ps(ny + i), vd, _mm256_loadu_ps(y + i)));
        _mm256_storeu_ps(z + i, _mm256_fmadd_ps(_mm256_loadu_ps(nz + i), vd, _mm256_loadu_ps(z + i)));
    }
    if (simd_end < count) {
        get_scalar_kernels().offset_along_normals(
            x + simd_end, y + simd_end, z + simd_end,
            nx + simd_end, ny + simd_end, nz + simd_end,
            count - simd_end, distance);
    }
}

void lerp_vertices(float* x, float* y, float* z,
                   const float* tx, const float* ty, const float* tz,
                   std::size_t count, float lambda)
{
    if (count == 0) return;
    const float inv = 1.0f - lambda;
    const std::size_t simd_end = count & ~std::size_t(7);
    const __m256 vl = _mm256_set1_ps(lambda);
    const __m256 vi = _mm256_set1_ps(inv);
    for (std::size_t i = 0; i < simd_end; i += 8) {
        _mm256_storeu_ps(x + i, _mm256_fmadd_ps(_mm256_loadu_ps(tx + i), vl, _mm256_mul_ps(_mm256_loadu_ps(x + i), vi)));
        _mm256_storeu_ps(y + i, _mm256_fmadd_ps(_mm256_loadu_ps(ty + i), vl, _mm256_mul_ps(_mm256_loadu_ps(y + i), vi)));
        _mm256_storeu_ps(z + i, _mm256_fmadd_ps(_mm256_loadu_ps(tz + i), vl, _mm256_mul_ps(_mm256_loadu_ps(z + i), vi)));
    }
    if (simd_end < count) {
        get_scalar_kernels().lerp_vertices(
            x + simd_end, y + simd_end, z + simd_end,
            tx + simd_end, ty + simd_end, tz + simd_end,
            count - simd_end, lambda);
    }
}

} // namespace sandyr6::isa_avx2
