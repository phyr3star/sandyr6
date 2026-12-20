// Strictly Sandy Bridge AVX 1.0 + SSE4.2 face normals & mesh metrics (ZERO AVX2, ZERO FMA)
#include "core/isa/isa_types.hpp"

#include <cmath>
#include <immintrin.h>

#ifdef SANDYR6_HAS_OPENMP
#include <omp.h>
#endif

namespace sandyr6::isa_avx1 {

namespace {

inline double hsum256_ps_to_double(__m256 v) {
    alignas(32) float tmp[8];
    _mm256_store_ps(tmp, v);
    return static_cast<double>(tmp[0]) + static_cast<double>(tmp[1]) +
           static_cast<double>(tmp[2]) + static_cast<double>(tmp[3]) +
           static_cast<double>(tmp[4]) + static_cast<double>(tmp[5]) +
           static_cast<double>(tmp[6]) + static_cast<double>(tmp[7]);
}

} // namespace

AvxMeshMetrics compute_face_normals_and_metrics(
    const float* vx, const float* vy, const float* vz,
    const uint32_t* i0, const uint32_t* i1, const uint32_t* i2,
    std::size_t tri_count,
    float* out_nx, float* out_ny, float* out_nz)
{
    AvxMeshMetrics metrics;
    if (tri_count == 0) return metrics;

    double total_area = 0.0;
    double total_vol6 = 0.0;
    std::size_t total_degen = 0;

    const std::size_t simd_end = tri_count & ~std::size_t(7);
    const __m256 eps_sq = _mm256_set1_ps(1e-20f);
    const __m256 half   = _mm256_set1_ps(0.5f);
    const __m256 zero   = _mm256_setzero_ps();
    const __m256 one    = _mm256_set1_ps(1.0f);

#ifdef SANDYR6_HAS_OPENMP
#pragma omp parallel for reduction(+:total_area, total_vol6, total_degen) schedule(static) if(simd_end >= 4096)
#endif
    for (std::size_t t = 0; t < simd_end; t += 8) {
        alignas(32) float a0x[8], a0y[8], a0z[8];
        alignas(32) float a1x[8], a1y[8], a1z[8];
        alignas(32) float a2x[8], a2y[8], a2z[8];

        // Scalar gather into L1-resident aligned buffers (no AVX2 gather on Sandy Bridge)
        for (int k = 0; k < 8; ++k) {
            const uint32_t p0 = i0[t + k], p1 = i1[t + k], p2 = i2[t + k];
            a0x[k] = vx[p0]; a0y[k] = vy[p0]; a0z[k] = vz[p0];
            a1x[k] = vx[p1]; a1y[k] = vy[p1]; a1z[k] = vz[p1];
            a2x[k] = vx[p2]; a2y[k] = vy[p2]; a2z[k] = vz[p2];
        }

        __m256 v0x = _mm256_load_ps(a0x), v0y = _mm256_load_ps(a0y), v0z = _mm256_load_ps(a0z);
        __m256 e1x = _mm256_sub_ps(_mm256_load_ps(a1x), v0x);
        __m256 e1y = _mm256_sub_ps(_mm256_load_ps(a1y), v0y);
        __m256 e1z = _mm256_sub_ps(_mm256_load_ps(a1z), v0z);
        __m256 e2x = _mm256_sub_ps(_mm256_load_ps(a2x), v0x);
        __m256 e2y = _mm256_sub_ps(_mm256_load_ps(a2y), v0y);
        __m256 e2z = _mm256_sub_ps(_mm256_load_ps(a2z), v0z);

        __m256 nx = _mm256_sub_ps(_mm256_mul_ps(e1y, e2z), _mm256_mul_ps(e1z, e2y));
        __m256 ny = _mm256_sub_ps(_mm256_mul_ps(e1z, e2x), _mm256_mul_ps(e1x, e2z));
        __m256 nz = _mm256_sub_ps(_mm256_mul_ps(e1x, e2y), _mm256_mul_ps(e1y, e2x));

        __m256 vol6 = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(v0x, nx), _mm256_mul_ps(v0y, ny)),
                                    _mm256_mul_ps(v0z, nz));
        total_vol6 += hsum256_ps_to_double(vol6);

        __m256 len_sq = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(nx, nx), _mm256_mul_ps(ny, ny)),
                                      _mm256_mul_ps(nz, nz));
        __m256 valid_mask = _mm256_cmp_ps(len_sq, eps_sq, _CMP_GT_OQ);
        int mask_bits = _mm256_movemask_ps(valid_mask);
        total_degen += static_cast<std::size_t>(8 - __builtin_popcount(static_cast<unsigned>(mask_bits)));

        __m256 len = _mm256_sqrt_ps(_mm256_blendv_ps(one, len_sq, valid_mask));
        total_area += hsum256_ps_to_double(_mm256_mul_ps(half, _mm256_blendv_ps(zero, len, valid_mask)));

        if (out_nx && out_ny && out_nz) {
            __m256 inv_len = _mm256_div_ps(one, len);
            _mm256_storeu_ps(out_nx + t, _mm256_blendv_ps(zero, _mm256_mul_ps(nx, inv_len), valid_mask));
            _mm256_storeu_ps(out_ny + t, _mm256_blendv_ps(zero, _mm256_mul_ps(ny, inv_len), valid_mask));
            _mm256_storeu_ps(out_nz + t, _mm256_blendv_ps(one,  _mm256_mul_ps(nz, inv_len), valid_mask));
        }
    }

    if (simd_end < tri_count) {
        AvxMeshMetrics tail = get_scalar_kernels().compute_face_normals_and_metrics(
            vx, vy, vz, i0 + simd_end, i1 + simd_end, i2 + simd_end,
            tri_count - simd_end,
            out_nx ? out_nx + simd_end : nullptr,
            out_ny ? out_ny + simd_end : nullptr,
            out_nz ? out_nz + simd_end : nullptr);
        total_area  += tail.surface_area_mm2;
        total_vol6  += tail.signed_volume_mm3 * 6.0;
        total_degen += tail.degenerate_triangles;
    }

    metrics.surface_area_mm2 = total_area;
    metrics.signed_volume_mm3 = total_vol6 / 6.0;
    metrics.degenerate_triangles = total_degen;
    return metrics;
}

} // namespace sandyr6::isa_avx1
