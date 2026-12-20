// Strictly Sandy Bridge AVX 1.0 + SSE4.2 8-wide Möller-Trumbore raycast (ZERO AVX2, ZERO FMA)
#include "core/isa/isa_types.hpp"

#include <cmath>
#include <immintrin.h>

namespace sandyr6::isa_avx1 {

RaycastHit raycast_mesh(
    const float* vx, const float* vy, const float* vz,
    const uint32_t* i0, const uint32_t* i1, const uint32_t* i2,
    std::size_t tri_count, const Ray& ray, float max_t)
{
    RaycastHit best;
    best.t = max_t;
    if (tri_count == 0) return best;

    const std::size_t simd_end = tri_count & ~std::size_t(7);
    const __m256 orig_x  = _mm256_set1_ps(ray.origin.x);
    const __m256 orig_y  = _mm256_set1_ps(ray.origin.y);
    const __m256 orig_z  = _mm256_set1_ps(ray.origin.z);
    const __m256 dir_x   = _mm256_set1_ps(ray.dir.x);
    const __m256 dir_y   = _mm256_set1_ps(ray.dir.y);
    const __m256 dir_z   = _mm256_set1_ps(ray.dir.z);
    const __m256 eps     = _mm256_set1_ps(1e-7f);
    const __m256 neg_eps = _mm256_set1_ps(-1e-7f);
    const __m256 bary_lo = _mm256_set1_ps(-1e-5f);
    const __m256 bary_hi = _mm256_set1_ps(1.0f + 1e-5f);
    const __m256 one     = _mm256_set1_ps(1.0f);

    for (std::size_t t = 0; t < simd_end; t += 8) {
        alignas(32) float a0x[8], a0y[8], a0z[8], a1x[8], a1y[8], a1z[8], a2x[8], a2y[8], a2z[8];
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

        __m256 hx = _mm256_sub_ps(_mm256_mul_ps(dir_y, e2z), _mm256_mul_ps(dir_z, e2y));
        __m256 hy = _mm256_sub_ps(_mm256_mul_ps(dir_z, e2x), _mm256_mul_ps(dir_x, e2z));
        __m256 hz = _mm256_sub_ps(_mm256_mul_ps(dir_x, e2y), _mm256_mul_ps(dir_y, e2x));

        __m256 det = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(e1x, hx), _mm256_mul_ps(e1y, hy)),
                                   _mm256_mul_ps(e1z, hz));
        __m256 non_par = _mm256_or_ps(_mm256_cmp_ps(det, eps, _CMP_GT_OQ),
                                      _mm256_cmp_ps(det, neg_eps, _CMP_LT_OQ));
        if (_mm256_movemask_ps(non_par) == 0) continue;

        __m256 inv_det = _mm256_div_ps(one, _mm256_blendv_ps(one, det, non_par));
        __m256 sx = _mm256_sub_ps(orig_x, v0x);
        __m256 sy = _mm256_sub_ps(orig_y, v0y);
        __m256 sz = _mm256_sub_ps(orig_z, v0z);

        __m256 u = _mm256_mul_ps(_mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(sx, hx), _mm256_mul_ps(sy, hy)),
                                               _mm256_mul_ps(sz, hz)), inv_det);
        __m256 mask = _mm256_and_ps(non_par,
            _mm256_and_ps(_mm256_cmp_ps(u, bary_lo, _CMP_GE_OQ), _mm256_cmp_ps(u, bary_hi, _CMP_LE_OQ)));
        if (_mm256_movemask_ps(mask) == 0) continue;

        __m256 qx = _mm256_sub_ps(_mm256_mul_ps(sy, e1z), _mm256_mul_ps(sz, e1y));
        __m256 qy = _mm256_sub_ps(_mm256_mul_ps(sz, e1x), _mm256_mul_ps(sx, e1z));
        __m256 qz = _mm256_sub_ps(_mm256_mul_ps(sx, e1y), _mm256_mul_ps(sy, e1x));

        __m256 v = _mm256_mul_ps(_mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(dir_x, qx), _mm256_mul_ps(dir_y, qy)),
                                               _mm256_mul_ps(dir_z, qz)), inv_det);
        mask = _mm256_and_ps(mask,
            _mm256_and_ps(_mm256_cmp_ps(v, bary_lo, _CMP_GE_OQ),
                          _mm256_cmp_ps(_mm256_add_ps(u, v), bary_hi, _CMP_LE_OQ)));
        if (_mm256_movemask_ps(mask) == 0) continue;

        __m256 th = _mm256_mul_ps(_mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(e2x, qx), _mm256_mul_ps(e2y, qy)),
                                                _mm256_mul_ps(e2z, qz)), inv_det);
        mask = _mm256_and_ps(mask,
            _mm256_and_ps(_mm256_cmp_ps(th, eps, _CMP_GT_OQ),
                          _mm256_cmp_ps(th, _mm256_set1_ps(best.t), _CMP_LT_OQ)));
        int bits = _mm256_movemask_ps(mask);
        if (bits != 0) {
            alignas(32) float t_arr[8];
            _mm256_store_ps(t_arr, th);
            for (int k = 0; k < 8; ++k) {
                if ((bits & (1 << k)) && t_arr[k] < best.t) {
                    best.hit = true;
                    best.t = t_arr[k];
                    best.triangle_index = static_cast<uint32_t>(t + k);
                    best.point = ray.origin + ray.dir * best.t;
                    Vec3 p0{a0x[k], a0y[k], a0z[k]}, p1{a1x[k], a1y[k], a1z[k]}, p2{a2x[k], a2y[k], a2z[k]};
                    best.normal = (p1 - p0).cross(p2 - p0).normalized();
                }
            }
        }
    }

    if (simd_end < tri_count) {
        RaycastHit tail = get_scalar_kernels().raycast_mesh(
            vx, vy, vz, i0 + simd_end, i1 + simd_end, i2 + simd_end,
            tri_count - simd_end, ray, best.t);
        if (tail.hit && tail.t < best.t) {
            tail.triangle_index += static_cast<uint32_t>(simd_end);
            best = tail;
        }
    }
    return best;
}

} // namespace sandyr6::isa_avx1
