// AVX2 + FMA3 + DDR4 prefetch transform & AABB kernels (Haswell / Skylake / Kaby Lake)
#include "core/isa/isa_types.hpp"

#include <immintrin.h>
#include <limits>

#ifdef SANDYR6_HAS_OPENMP
#include <omp.h>
#endif

namespace sandyr6::isa_avx2 {

namespace {

inline float hmin256_ps(__m256 v) {
    __m128 m = _mm_min_ps(_mm256_castps256_ps128(v), _mm256_extractf128_ps(v, 1));
    m = _mm_min_ps(m, _mm_movehl_ps(m, m));
    m = _mm_min_ss(m, _mm_shuffle_ps(m, m, 0x55));
    return _mm_cvtss_f32(m);
}

inline float hmax256_ps(__m256 v) {
    __m128 m = _mm_max_ps(_mm256_castps256_ps128(v), _mm256_extractf128_ps(v, 1));
    m = _mm_max_ps(m, _mm_movehl_ps(m, m));
    m = _mm_max_ss(m, _mm_shuffle_ps(m, m, 0x55));
    return _mm_cvtss_f32(m);
}

} // namespace

void transform_points_copy(const float* sx, const float* sy, const float* sz,
                           float* dx, float* dy, float* dz,
                           std::size_t count, const Mat4& mat)
{
    if (count == 0) return;
    const float m00 = mat.m[0],  m01 = mat.m[4],  m02 = mat.m[8],  m03 = mat.m[12];
    const float m10 = mat.m[1],  m11 = mat.m[5],  m12 = mat.m[9],  m13 = mat.m[13];
    const float m20 = mat.m[2],  m21 = mat.m[6],  m22 = mat.m[10], m23 = mat.m[14];

    const std::size_t simd_end = count & ~std::size_t(7);
    const __m256 vm00 = _mm256_set1_ps(m00), vm01 = _mm256_set1_ps(m01);
    const __m256 vm02 = _mm256_set1_ps(m02), vm03 = _mm256_set1_ps(m03);
    const __m256 vm10 = _mm256_set1_ps(m10), vm11 = _mm256_set1_ps(m11);
    const __m256 vm12 = _mm256_set1_ps(m12), vm13 = _mm256_set1_ps(m13);
    const __m256 vm20 = _mm256_set1_ps(m20), vm21 = _mm256_set1_ps(m21);
    const __m256 vm22 = _mm256_set1_ps(m22), vm23 = _mm256_set1_ps(m23);

#ifdef SANDYR6_HAS_OPENMP
#pragma omp parallel for schedule(static) if(simd_end >= 8192)
#endif
    for (std::size_t i = 0; i < simd_end; i += 8) {
        if (i + 64 < simd_end) {
            _mm_prefetch(reinterpret_cast<const char*>(sx + i + 64), _MM_HINT_T0);
            _mm_prefetch(reinterpret_cast<const char*>(sy + i + 64), _MM_HINT_T0);
            _mm_prefetch(reinterpret_cast<const char*>(sz + i + 64), _MM_HINT_T0);
        }
        __m256 vx = _mm256_loadu_ps(sx + i);
        __m256 vy = _mm256_loadu_ps(sy + i);
        __m256 vz = _mm256_loadu_ps(sz + i);

        __m256 rx = _mm256_fmadd_ps(vm00, vx, _mm256_fmadd_ps(vm01, vy, _mm256_fmadd_ps(vm02, vz, vm03)));
        __m256 ry = _mm256_fmadd_ps(vm10, vx, _mm256_fmadd_ps(vm11, vy, _mm256_fmadd_ps(vm12, vz, vm13)));
        __m256 rz = _mm256_fmadd_ps(vm20, vx, _mm256_fmadd_ps(vm21, vy, _mm256_fmadd_ps(vm22, vz, vm23)));

        _mm256_storeu_ps(dx + i, rx);
        _mm256_storeu_ps(dy + i, ry);
        _mm256_storeu_ps(dz + i, rz);
    }
    if (simd_end < count) {
        get_scalar_kernels().transform_points_copy(
            sx + simd_end, sy + simd_end, sz + simd_end,
            dx + simd_end, dy + simd_end, dz + simd_end,
            count - simd_end, mat);
    }
}

AABB compute_aabb(const float* x, const float* y, const float* z, std::size_t count) {
    AABB box;
    if (count == 0) return box;

    // 2-way unrolled 16-wide loop saturates Kaby Lake dual 256-bit load ports & DDR4 bandwidth
    const std::size_t unroll_end = count & ~std::size_t(15);
    const std::size_t simd_end   = count & ~std::size_t(7);
    if (simd_end > 0) {
        __m256 minx0 = _mm256_set1_ps(std::numeric_limits<float>::max());
        __m256 miny0 = minx0, minz0 = minx0, minx1 = minx0, miny1 = minx0, minz1 = minx0;
        __m256 maxx0 = _mm256_set1_ps(std::numeric_limits<float>::lowest());
        __m256 maxy0 = maxx0, maxz0 = maxx0, maxx1 = maxx0, maxy1 = maxx0, maxz1 = maxx0;

        for (std::size_t i = 0; i < unroll_end; i += 16) {
            __m256 vx0 = _mm256_loadu_ps(x + i), vx1 = _mm256_loadu_ps(x + i + 8);
            __m256 vy0 = _mm256_loadu_ps(y + i), vy1 = _mm256_loadu_ps(y + i + 8);
            __m256 vz0 = _mm256_loadu_ps(z + i), vz1 = _mm256_loadu_ps(z + i + 8);
            minx0 = _mm256_min_ps(minx0, vx0); maxx0 = _mm256_max_ps(maxx0, vx0);
            miny0 = _mm256_min_ps(miny0, vy0); maxy0 = _mm256_max_ps(maxy0, vy0);
            minz0 = _mm256_min_ps(minz0, vz0); maxz0 = _mm256_max_ps(maxz0, vz0);
            minx1 = _mm256_min_ps(minx1, vx1); maxx1 = _mm256_max_ps(maxx1, vx1);
            miny1 = _mm256_min_ps(miny1, vy1); maxy1 = _mm256_max_ps(maxy1, vy1);
            minz1 = _mm256_min_ps(minz1, vz1); maxz1 = _mm256_max_ps(maxz1, vz1);
        }
        minx0 = _mm256_min_ps(minx0, minx1); maxx0 = _mm256_max_ps(maxx0, maxx1);
        miny0 = _mm256_min_ps(miny0, miny1); maxy0 = _mm256_max_ps(maxy0, maxy1);
        minz0 = _mm256_min_ps(minz0, minz1); maxz0 = _mm256_max_ps(maxz0, maxz1);

        for (std::size_t i = unroll_end; i < simd_end; i += 8) {
            __m256 vx = _mm256_loadu_ps(x + i);
            __m256 vy = _mm256_loadu_ps(y + i);
            __m256 vz = _mm256_loadu_ps(z + i);
            minx0 = _mm256_min_ps(minx0, vx); maxx0 = _mm256_max_ps(maxx0, vx);
            miny0 = _mm256_min_ps(miny0, vy); maxy0 = _mm256_max_ps(maxy0, vy);
            minz0 = _mm256_min_ps(minz0, vz); maxz0 = _mm256_max_ps(maxz0, vz);
        }
        box.min_pt = {hmin256_ps(minx0), hmin256_ps(miny0), hmin256_ps(minz0)};
        box.max_pt = {hmax256_ps(maxx0), hmax256_ps(maxy0), hmax256_ps(maxz0)};
    }
    for (std::size_t i = simd_end; i < count; ++i) box.expand({x[i], y[i], z[i]});
    return box;
}

} // namespace sandyr6::isa_avx2
