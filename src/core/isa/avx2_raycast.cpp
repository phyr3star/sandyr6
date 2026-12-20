// AVX2 + FMA3 + hardware gather 8-wide Möller-Trumbore raycast
#include "core/isa/isa_types.hpp"

#include <cmath>
#include <immintrin.h>

namespace sandyr6::isa_avx2 {

namespace {

inline __m256 dot3_fma(__m256 ax, __m256 ay, __m256 az, __m256 bx, __m256 by, __m256 bz) {
    return _mm256_fmadd_ps(ax, bx, _mm256_fmadd_ps(ay, by, _mm256_mul_ps(az, bz)));
}

} // namespace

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
        __m256i idx0 = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(i0 + t));
        __m256i idx1 = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(i1 + t));
        __m256i idx2 = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(i2 + t));

        __m256 v0x = _mm256_i32gather_ps(vx, idx0, 4);
        __m256 v0y = _mm256_i32gather_ps(vy, idx0, 4);
        __m256 v0z = _mm256_i32gather_ps(vz, idx0, 4);
        __m256 e1x = _mm256_sub_ps(_mm256_i32gather_ps(vx, idx1, 4), v0x);
        __m256 e1y = _mm256_sub_ps(_mm256_i32gather_ps(vy, idx1, 4), v0y);
        __m256 e1z = _mm256_sub_ps(_mm256_i32gather_ps(vz, idx1, 4), v0z);
        __m256 e2x = _mm256_sub_ps(_mm256_i32gather_ps(vx, idx2, 4), v0x);
        __m256 e2y = _mm256_sub_ps(_mm256_i32gather_ps(vy, idx2, 4), v0y);
        __m256 e2z = _mm256_sub_ps(_mm256_i32gather_ps(vz, idx2, 4), v0z);

        __m256 hx = _mm256_fmsub_ps(dir_y, e2z, _mm256_mul_ps(dir_z, e2y));
        __m256 hy = _mm256_fmsub_ps(dir_z, e2x, _mm256_mul_ps(dir_x, e2z));
        __m256 hz = _mm256_fmsub_ps(dir_x, e2y, _mm256_mul_ps(dir_y, e2x));

        __m256 det = dot3_fma(e1x, e1y, e1z, hx, hy, hz);
        __m256 non_par = _mm256_or_ps(_mm256_cmp_ps(det, eps, _CMP_GT_OQ),
                                      _mm256_cmp_ps(det, neg_eps, _CMP_LT_OQ));
        if (_mm256_movemask_ps(non_par) == 0) continue;

        __m256 inv_det = _mm256_div_ps(one, _mm256_blendv_ps(one, det, non_par));
        __m256 sx = _mm256_sub_ps(orig_x, v0x);
        __m256 sy = _mm256_sub_ps(orig_y, v0y);
        __m256 sz = _mm256_sub_ps(orig_z, v0z);

        __m256 u = _mm256_mul_ps(dot3_fma(sx, sy, sz, hx, hy, hz), inv_det);
        __m256 mask = _mm256_and_ps(non_par,
            _mm256_and_ps(_mm256_cmp_ps(u, bary_lo, _CMP_GE_OQ), _mm256_cmp_ps(u, bary_hi, _CMP_LE_OQ)));
        if (_mm256_movemask_ps(mask) == 0) continue;

        __m256 qx = _mm256_fmsub_ps(sy, e1z, _mm256_mul_ps(sz, e1y));
        __m256 qy = _mm256_fmsub_ps(sz, e1x, _mm256_mul_ps(sx, e1z));
        __m256 qz = _mm256_fmsub_ps(sx, e1y, _mm256_mul_ps(sy, e1x));

        __m256 v = _mm256_mul_ps(dot3_fma(dir_x, dir_y, dir_z, qx, qy, qz), inv_det);
        mask = _mm256_and_ps(mask,
            _mm256_and_ps(_mm256_cmp_ps(v, bary_lo, _CMP_GE_OQ),
                          _mm256_cmp_ps(_mm256_add_ps(u, v), bary_hi, _CMP_LE_OQ)));
        if (_mm256_movemask_ps(mask) == 0) continue;

        __m256 th = _mm256_mul_ps(dot3_fma(e2x, e2y, e2z, qx, qy, qz), inv_det);
        mask = _mm256_and_ps(mask,
            _mm256_and_ps(_mm256_cmp_ps(th, eps, _CMP_GT_OQ),
                          _mm256_cmp_ps(th, _mm256_set1_ps(best.t), _CMP_LT_OQ)));
        int bits = _mm256_movemask_ps(mask);
        if (bits != 0) {
            alignas(32) float t_arr[8];
            _mm256_store_ps(t_arr, th);
            for (int k = 0; k < 8; ++k) {
                if ((bits & (1 << k)) && t_arr[k] < best.t) {
                    const uint32_t ti = static_cast<uint32_t>(t + k);
                    best.hit = true;
                    best.t = t_arr[k];
                    best.triangle_index = ti;
                    best.point = ray.origin + ray.dir * best.t;
                    const uint32_t p0 = i0[ti], p1 = i1[ti], p2 = i2[ti];
                    Vec3 v0{vx[p0], vy[p0], vz[p0]};
                    Vec3 v1{vx[p1], vy[p1], vz[p1]};
                    Vec3 v2{vx[p2], vy[p2], vz[p2]};
                    best.normal = (v1 - v0).cross(v2 - v0).normalized();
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

} // namespace sandyr6::isa_avx2
