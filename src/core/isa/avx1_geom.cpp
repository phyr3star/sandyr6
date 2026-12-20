// Strictly Sandy Bridge AVX 1.0 + SSE4.2 (ZERO AVX2, ZERO FMA)
#include "core/isa/isa_types.hpp"

#include <algorithm>
#include <cmath>
#include <immintrin.h>
#include <limits>

#ifdef SANDYR6_HAS_OPENMP
#include <omp.h>
#endif

namespace sandyr6::isa_avx1 {

namespace {

inline float hmin256_ps(__m256 v) {
    __m128 lo = _mm256_castps256_ps128(v);
    __m128 hi = _mm256_extractf128_ps(v, 1);
    __m128 m  = _mm_min_ps(lo, hi);
    m = _mm_min_ps(m, _mm_movehl_ps(m, m));
    m = _mm_min_ss(m, _mm_shuffle_ps(m, m, 0x55));
    return _mm_cvtss_f32(m);
}

inline float hmax256_ps(__m256 v) {
    __m128 lo = _mm256_castps256_ps128(v);
    __m128 hi = _mm256_extractf128_ps(v, 1);
    __m128 m  = _mm_max_ps(lo, hi);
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
#pragma omp parallel for schedule(static) if(simd_end >= 16384)
#endif
    for (std::size_t i = 0; i < simd_end; i += 8) {
        __m256 vx = _mm256_loadu_ps(sx + i);
        __m256 vy = _mm256_loadu_ps(sy + i);
        __m256 vz = _mm256_loadu_ps(sz + i);
        __m256 rx = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(vm00, vx), _mm256_mul_ps(vm01, vy)),
                                  _mm256_add_ps(_mm256_mul_ps(vm02, vz), vm03));
        __m256 ry = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(vm10, vx), _mm256_mul_ps(vm11, vy)),
                                  _mm256_add_ps(_mm256_mul_ps(vm12, vz), vm13));
        __m256 rz = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(vm20, vx), _mm256_mul_ps(vm21, vy)),
                                  _mm256_add_ps(_mm256_mul_ps(vm22, vz), vm23));
        _mm256_storeu_ps(dx + i, rx);
        _mm256_storeu_ps(dy + i, ry);
        _mm256_storeu_ps(dz + i, rz);
    }
    for (std::size_t i = simd_end; i < count; ++i) {
        const float vx = sx[i], vy = sy[i], vz = sz[i];
        dx[i] = m00 * vx + m01 * vy + m02 * vz + m03;
        dy[i] = m10 * vx + m11 * vy + m12 * vz + m13;
        dz[i] = m20 * vx + m21 * vy + m22 * vz + m23;
    }
}

AABB compute_aabb(const float* x, const float* y, const float* z, std::size_t count) {
    AABB box;
    if (count == 0) return box;
    const std::size_t simd_end = count & ~std::size_t(7);
    if (simd_end > 0) {
        __m256 minx = _mm256_set1_ps(std::numeric_limits<float>::max());
        __m256 miny = minx, minz = minx;
        __m256 maxx = _mm256_set1_ps(std::numeric_limits<float>::lowest());
        __m256 maxy = maxx, maxz = maxx;
        for (std::size_t i = 0; i < simd_end; i += 8) {
            __m256 vx = _mm256_loadu_ps(x + i);
            __m256 vy = _mm256_loadu_ps(y + i);
            __m256 vz = _mm256_loadu_ps(z + i);
            minx = _mm256_min_ps(minx, vx); maxx = _mm256_max_ps(maxx, vx);
            miny = _mm256_min_ps(miny, vy); maxy = _mm256_max_ps(maxy, vy);
            minz = _mm256_min_ps(minz, vz); maxz = _mm256_max_ps(maxz, vz);
        }
        box.min_pt = {hmin256_ps(minx), hmin256_ps(miny), hmin256_ps(minz)};
        box.max_pt = {hmax256_ps(maxx), hmax256_ps(maxy), hmax256_ps(maxz)};
    }
    for (std::size_t i = simd_end; i < count; ++i) box.expand({x[i], y[i], z[i]});
    return box;
}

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
        __m256 s = _mm256_max_ps(vlo, _mm256_add_ps(vone, _mm256_mul_ps(vfac, t)));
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
    for (std::size_t i = 0; i < simd_end; i += 8) {
        _mm256_storeu_ps(x + i, _mm256_add_ps(_mm256_loadu_ps(x + i), _mm256_mul_ps(_mm256_loadu_ps(nx + i), vd)));
        _mm256_storeu_ps(y + i, _mm256_add_ps(_mm256_loadu_ps(y + i), _mm256_mul_ps(_mm256_loadu_ps(ny + i), vd)));
        _mm256_storeu_ps(z + i, _mm256_add_ps(_mm256_loadu_ps(z + i), _mm256_mul_ps(_mm256_loadu_ps(nz + i), vd)));
    }
    for (std::size_t i = simd_end; i < count; ++i) {
        x[i] += nx[i] * distance;
        y[i] += ny[i] * distance;
        z[i] += nz[i] * distance;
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
        _mm256_storeu_ps(x + i, _mm256_add_ps(_mm256_mul_ps(_mm256_loadu_ps(x + i), vi), _mm256_mul_ps(_mm256_loadu_ps(tx + i), vl)));
        _mm256_storeu_ps(y + i, _mm256_add_ps(_mm256_mul_ps(_mm256_loadu_ps(y + i), vi), _mm256_mul_ps(_mm256_loadu_ps(ty + i), vl)));
        _mm256_storeu_ps(z + i, _mm256_add_ps(_mm256_mul_ps(_mm256_loadu_ps(z + i), vi), _mm256_mul_ps(_mm256_loadu_ps(tz + i), vl)));
    }
    for (std::size_t i = simd_end; i < count; ++i) {
        x[i] = x[i] * inv + tx[i] * lambda;
        y[i] = y[i] * inv + ty[i] * lambda;
        z[i] = z[i] * inv + tz[i] * lambda;
    }
}

} // namespace sandyr6::isa_avx1
