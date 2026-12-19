#include "core/avx_math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <thread>

#if defined(__x86_64__) || defined(_M_X64)
#include <cpuid.h>
#include <immintrin.h>
#endif

#ifdef SANDYR6_HAS_OPENMP
#include <omp.h>
#endif

namespace sandyr6 {

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

#if defined(__AVX__)
inline float hmin256_ps(__m256 v) {
    __m128 lo = _mm256_castps256_ps128(v);
    __m128 hi = _mm256_extractf128_ps(v, 1);
    __m128 m = _mm_min_ps(lo, hi);
    __m128 shuf = _mm_movehl_ps(m, m);
    m = _mm_min_ps(m, shuf);
    shuf = _mm_shuffle_ps(m, m, 0x55);
    m = _mm_min_ss(m, shuf);
    return _mm_cvtss_f32(m);
}

inline float hmax256_ps(__m256 v) {
    __m128 lo = _mm256_castps256_ps128(v);
    __m128 hi = _mm256_extractf128_ps(v, 1);
    __m128 m = _mm_max_ps(lo, hi);
    __m128 shuf = _mm_movehl_ps(m, m);
    m = _mm_max_ps(m, shuf);
    shuf = _mm_shuffle_ps(m, m, 0x55);
    m = _mm_max_ss(m, shuf);
    return _mm_cvtss_f32(m);
}

inline double hsum256_ps_to_double(__m256 v) {
    alignas(32) float tmp[8];
    _mm256_store_ps(tmp, v);
    return static_cast<double>(tmp[0]) + static_cast<double>(tmp[1]) +
           static_cast<double>(tmp[2]) + static_cast<double>(tmp[3]) +
           static_cast<double>(tmp[4]) + static_cast<double>(tmp[5]) +
           static_cast<double>(tmp[6]) + static_cast<double>(tmp[7]);
}
#endif
} // namespace

// --- Mat4 implementation ---

Mat4 Mat4::identity() {
    return Mat4{};
}

Mat4 Mat4::translation(const Vec3& t) {
    Mat4 r;
    r.m[12] = t.x;
    r.m[13] = t.y;
    r.m[14] = t.z;
    return r;
}

Mat4 Mat4::scale(const Vec3& s) {
    Mat4 r;
    r.m[0] = s.x;
    r.m[5] = s.y;
    r.m[10] = s.z;
    return r;
}

Mat4 Mat4::rotation_x(float radians) {
    Mat4 r;
    float c = std::cos(radians), s = std::sin(radians);
    r.m[5] = c;  r.m[9] = -s;
    r.m[6] = s;  r.m[10] = c;
    return r;
}

Mat4 Mat4::rotation_y(float radians) {
    Mat4 r;
    float c = std::cos(radians), s = std::sin(radians);
    r.m[0] = c;  r.m[8] = s;
    r.m[2] = -s; r.m[10] = c;
    return r;
}

Mat4 Mat4::rotation_z(float radians) {
    Mat4 r;
    float c = std::cos(radians), s = std::sin(radians);
    r.m[0] = c;  r.m[4] = -s;
    r.m[1] = s;  r.m[5] = c;
    return r;
}

Mat4 Mat4::from_trs(const Vec3& pos, const Vec3& euler_deg, const Vec3& scl) {
    Mat4 T = translation(pos);
    Mat4 Rz = rotation_z(euler_deg.z * kDegToRad);
    Mat4 Ry = rotation_y(euler_deg.y * kDegToRad);
    Mat4 Rx = rotation_x(euler_deg.x * kDegToRad);
    Mat4 S = scale(scl);
    return T * Rz * Ry * Rx * S;
}

Mat4 Mat4::perspective(float fov_y_rad, float aspect, float z_near, float z_far) {
    Mat4 r{};
    std::memset(r.m, 0, sizeof(r.m));
    float f = 1.0f / std::tan(fov_y_rad * 0.5f);
    r.m[0] = f / std::max(aspect, 1e-4f);
    r.m[5] = f;
    r.m[10] = (z_far + z_near) / (z_near - z_far);
    r.m[11] = -1.0f;
    r.m[14] = (2.0f * z_far * z_near) / (z_near - z_far);
    return r;
}

Mat4 Mat4::ortho(float left, float right, float bottom, float top, float z_near, float z_far) {
    Mat4 r{};
    std::memset(r.m, 0, sizeof(r.m));
    r.m[0] = 2.0f / (right - left);
    r.m[5] = 2.0f / (top - bottom);
    r.m[10] = -2.0f / (z_far - z_near);
    r.m[12] = -(right + left) / (right - left);
    r.m[13] = -(top + bottom) / (top - bottom);
    r.m[14] = -(z_far + z_near) / (z_far - z_near);
    r.m[15] = 1.0f;
    return r;
}

Mat4 Mat4::look_at(const Vec3& eye, const Vec3& target, const Vec3& up) {
    Vec3 f = (target - eye).normalized();
    Vec3 s = f.cross(up).normalized();
    Vec3 u = s.cross(f);

    Mat4 r;
    r.m[0] = s.x;  r.m[4] = s.y;  r.m[8]  = s.z;  r.m[12] = -s.dot(eye);
    r.m[1] = u.x;  r.m[5] = u.y;  r.m[9]  = u.z;  r.m[13] = -u.dot(eye);
    r.m[2] = -f.x; r.m[6] = -f.y; r.m[10] = -f.z; r.m[14] = f.dot(eye);
    r.m[3] = 0.0f; r.m[7] = 0.0f; r.m[11] = 0.0f; r.m[15] = 1.0f;
    return r;
}

Mat4 Mat4::operator*(const Mat4& rhs) const {
    Mat4 r{};
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            r.m[col * 4 + row] =
                m[0 * 4 + row] * rhs.m[col * 4 + 0] +
                m[1 * 4 + row] * rhs.m[col * 4 + 1] +
                m[2 * 4 + row] * rhs.m[col * 4 + 2] +
                m[3 * 4 + row] * rhs.m[col * 4 + 3];
        }
    }
    return r;
}

Vec3 Mat4::transform_point(const Vec3& p) const {
    float x = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12];
    float y = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
    float z = m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14];
    float w = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
    if (std::fabs(w) > 1e-12f && std::fabs(w - 1.0f) > 1e-6f) {
        return {x / w, y / w, z / w};
    }
    return {x, y, z};
}

Vec3 Mat4::transform_dir(const Vec3& d) const {
    return {
        m[0] * d.x + m[4] * d.y + m[8] * d.z,
        m[1] * d.x + m[5] * d.y + m[9] * d.z,
        m[2] * d.x + m[6] * d.y + m[10] * d.z
    };
}

Mat4 Mat4::transposed() const {
    Mat4 r;
    for (int c = 0; c < 4; ++c)
        for (int row = 0; row < 4; ++row)
            r.m[c * 4 + row] = m[row * 4 + c];
    return r;
}

float Mat4::determinant_3x3() const {
    return m[0] * (m[5] * m[10] - m[9] * m[6]) -
           m[4] * (m[1] * m[10] - m[9] * m[2]) +
           m[8] * (m[1] * m[6] - m[5] * m[2]);
}

Mat4 Mat4::inverted(bool* ok) const {
    float inv[16];
    inv[0] = m[5]  * m[10] * m[15] - m[5]  * m[11] * m[14] -
             m[9]  * m[6]  * m[15] + m[9]  * m[7]  * m[14] +
             m[13] * m[6]  * m[11] - m[13] * m[7]  * m[10];
    inv[4] = -m[4]  * m[10] * m[15] + m[4]  * m[11] * m[14] +
              m[8]  * m[6]  * m[15] - m[8]  * m[7]  * m[14] -
              m[12] * m[6]  * m[11] + m[12] * m[7]  * m[10];
    inv[8] = m[4]  * m[9] * m[15] - m[4]  * m[11] * m[13] -
             m[8]  * m[5] * m[15] + m[8]  * m[7]  * m[13] +
             m[12] * m[5] * m[11] - m[12] * m[7]  * m[9];
    inv[12] = -m[4]  * m[9] * m[14] + m[4]  * m[10] * m[13] +
               m[8]  * m[5] * m[14] - m[8]  * m[6]  * m[13] -
               m[12] * m[5] * m[10] + m[12] * m[6]  * m[9];

    inv[1] = -m[1]  * m[10] * m[15] + m[1]  * m[11] * m[14] +
              m[9]  * m[2]  * m[15] - m[9]  * m[3]  * m[14] -
              m[13] * m[2]  * m[11] + m[13] * m[3]  * m[10];
    inv[5] = m[0]  * m[10] * m[15] - m[0]  * m[11] * m[14] -
             m[8]  * m[2]  * m[15] + m[8]  * m[3]  * m[14] +
             m[12] * m[2]  * m[11] - m[12] * m[3]  * m[10];
    inv[9] = -m[0]  * m[9] * m[15] + m[0]  * m[11] * m[13] +
              m[8]  * m[1] * m[15] - m[8]  * m[3]  * m[13] -
              m[12] * m[1] * m[11] + m[12] * m[3]  * m[9];
    inv[13] = m[0]  * m[9] * m[14] - m[0]  * m[10] * m[13] -
              m[8]  * m[1] * m[14] + m[8]  * m[2]  * m[13] +
              m[12] * m[1] * m[10] - m[12] * m[2]  * m[9];

    inv[2] = m[1]  * m[6] * m[15] - m[1]  * m[7] * m[14] -
             m[5]  * m[2] * m[15] + m[5]  * m[3] * m[14] +
             m[13] * m[2] * m[7]  - m[13] * m[3] * m[6];
    inv[6] = -m[0]  * m[6] * m[15] + m[0]  * m[7] * m[14] +
              m[4]  * m[2] * m[15] - m[4]  * m[3] * m[14] -
              m[12] * m[2] * m[7]  + m[12] * m[3] * m[6];
    inv[10] = m[0]  * m[5] * m[15] - m[0]  * m[7] * m[13] -
              m[4]  * m[1] * m[15] + m[4]  * m[3] * m[13] +
              m[12] * m[1] * m[7]  - m[12] * m[3] * m[5];
    inv[14] = -m[0]  * m[5] * m[14] + m[0]  * m[6] * m[13] +
               m[4]  * m[1] * m[14] - m[4]  * m[2] * m[13] -
               m[12] * m[1] * m[6]  + m[12] * m[2] * m[5];

    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] +
              m[5] * m[2] * m[11] - m[5] * m[3] * m[10] -
              m[9] * m[2] * m[7]  + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] -
             m[4] * m[2] * m[11] + m[4] * m[3] * m[10] +
             m[8] * m[2] * m[7]  - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] +
               m[4] * m[1] * m[11] - m[4] * m[3] * m[9] -
               m[8] * m[1] * m[7]  + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] -
              m[4] * m[1] * m[10] + m[4] * m[2] * m[9] +
              m[8] * m[1] * m[6]  - m[8] * m[2] * m[5];

    float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (std::fabs(det) < 1e-12f) {
        if (ok) *ok = false;
        return identity();
    }
    if (ok) *ok = true;
    float inv_det = 1.0f / det;
    Mat4 out;
    for (int i = 0; i < 16; ++i) out.m[i] = inv[i] * inv_det;
    return out;
}

// --- AABB ---

void AABB::expand(const Vec3& p) {
    min_pt.x = std::min(min_pt.x, p.x);
    min_pt.y = std::min(min_pt.y, p.y);
    min_pt.z = std::min(min_pt.z, p.z);
    max_pt.x = std::max(max_pt.x, p.x);
    max_pt.y = std::max(max_pt.y, p.y);
    max_pt.z = std::max(max_pt.z, p.z);
}

void AABB::expand(const AABB& other) {
    if (!other.valid()) return;
    expand(other.min_pt);
    expand(other.max_pt);
}

bool AABB::intersect_ray(const Vec3& orig, const Vec3& inv_dir, float t_max) const {
    if (!valid()) return false;
    // Slight epsilon pad prevents false rejections on thin/axis-aligned planes and ortho views
    constexpr float kPad = 0.05f;
    float tx1 = (min_pt.x - kPad - orig.x) * inv_dir.x;
    float tx2 = (max_pt.x + kPad - orig.x) * inv_dir.x;
    float tmin = std::min(tx1, tx2);
    float tmax = std::max(tx1, tx2);

    float ty1 = (min_pt.y - kPad - orig.y) * inv_dir.y;
    float ty2 = (max_pt.y + kPad - orig.y) * inv_dir.y;
    tmin = std::max(tmin, std::min(ty1, ty2));
    tmax = std::min(tmax, std::max(ty1, ty2));

    float tz1 = (min_pt.z - kPad - orig.z) * inv_dir.z;
    float tz2 = (max_pt.z + kPad - orig.z) * inv_dir.z;
    tmin = std::max(tmin, std::min(tz1, tz2));
    tmax = std::min(tmax, std::max(tz1, tz2));

    return tmax >= std::max(0.0f, tmin) && tmin <= t_max;
}

// --- CPUID Detection ---

CpuInfo detect_cpu_info() {
    CpuInfo info;
    info.logical_cores = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
#if defined(__x86_64__) || defined(_M_X64)
    unsigned int eax = 0, ebx = 0, ecx = 0, edx = 0;
    if (__get_cpuid(1, &eax, &ebx, &ecx, &edx)) {
        info.has_sse42 = (ecx & (1u << 20)) != 0;
        bool osxsave = (ecx & (1u << 27)) != 0;
        bool avx_bit = (ecx & (1u << 28)) != 0;
        info.has_fma = (ecx & (1u << 12)) != 0;
        if (osxsave && avx_bit) {
            unsigned int xcr0_lo = 0, xcr0_hi = 0;
            __asm__ volatile("xgetbv" : "=a"(xcr0_lo), "=d"(xcr0_hi) : "c"(0));
            info.has_avx = ((xcr0_lo & 0x6u) == 0x6u);
        }
    }
    if (__get_cpuid_count(7, 0, &eax, &ebx, &ecx, &edx)) {
        info.has_avx2 = info.has_avx && ((ebx & (1u << 5)) != 0);
    }
    char brand_buf[49] = {};
    unsigned int max_ext = __get_cpuid_max(0x80000000u, nullptr);
    if (max_ext >= 0x80000004u) {
        for (unsigned int i = 0; i < 3; ++i) {
            __get_cpuid(0x80000002u + i, &eax, &ebx, &ecx, &edx);
            std::memcpy(brand_buf + i * 16 + 0, &eax, 4);
            std::memcpy(brand_buf + i * 16 + 4, &ebx, 4);
            std::memcpy(brand_buf + i * 16 + 8, &ecx, 4);
            std::memcpy(brand_buf + i * 16 + 12, &edx, 4);
        }
        std::string s(brand_buf);
        auto first = s.find_first_not_of(' ');
        if (first != std::string::npos) s = s.substr(first);
        info.brand = s;
    } else {
        info.brand = "x86_64 CPU";
    }
#else
    info.brand = "Generic CPU";
#endif
    return info;
}

// --- AVX 1.0 Kernels (Strictly Sandy Bridge compatible: NO AVX2, NO FMA) ---

void avx_transform_points(float* x, float* y, float* z, std::size_t count, const Mat4& mat) {
    avx_transform_points_copy(x, y, z, x, y, z, count, mat);
}

void avx_transform_points_copy(const float* sx, const float* sy, const float* sz,
                               float* dx, float* dy, float* dz,
                               std::size_t count, const Mat4& mat) {
    if (count == 0) return;

    const float m00 = mat.m[0],  m01 = mat.m[4],  m02 = mat.m[8],  m03 = mat.m[12];
    const float m10 = mat.m[1],  m11 = mat.m[5],  m12 = mat.m[9],  m13 = mat.m[13];
    const float m20 = mat.m[2],  m21 = mat.m[6],  m22 = mat.m[10], m23 = mat.m[14];

#if defined(__AVX__)
    const std::size_t simd_end = count & ~std::size_t(7);
    const __m256 vm00 = _mm256_set1_ps(m00), vm01 = _mm256_set1_ps(m01), vm02 = _mm256_set1_ps(m02), vm03 = _mm256_set1_ps(m03);
    const __m256 vm10 = _mm256_set1_ps(m10), vm11 = _mm256_set1_ps(m11), vm12 = _mm256_set1_ps(m12), vm13 = _mm256_set1_ps(m13);
    const __m256 vm20 = _mm256_set1_ps(m20), vm21 = _mm256_set1_ps(m21), vm22 = _mm256_set1_ps(m22), vm23 = _mm256_set1_ps(m23);

    #ifdef SANDYR6_HAS_OPENMP
    #pragma omp parallel for schedule(static) if(simd_end >= 16384)
    #endif
    for (std::size_t i = 0; i < simd_end; i += 8) {
        __m256 vx = _mm256_loadu_ps(sx + i);
        __m256 vy = _mm256_loadu_ps(sy + i);
        __m256 vz = _mm256_loadu_ps(sz + i);

        // Pure AVX 1.0 multiply + add (Sandy Bridge has 1 mul/cycle + 1 add/cycle on separate ports!)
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
        float vx = sx[i], vy = sy[i], vz = sz[i];
        dx[i] = m00 * vx + m01 * vy + m02 * vz + m03;
        dy[i] = m10 * vx + m11 * vy + m12 * vz + m13;
        dz[i] = m20 * vx + m21 * vy + m22 * vz + m23;
    }
#else
    for (std::size_t i = 0; i < count; ++i) {
        float vx = sx[i], vy = sy[i], vz = sz[i];
        dx[i] = m00 * vx + m01 * vy + m02 * vz + m03;
        dy[i] = m10 * vx + m11 * vy + m12 * vz + m13;
        dz[i] = m20 * vx + m21 * vy + m22 * vz + m23;
    }
#endif
}

AABB avx_compute_aabb(const float* x, const float* y, const float* z, std::size_t count) {
    AABB box;
    if (count == 0) return box;

#if defined(__AVX__)
    const std::size_t simd_end = count & ~std::size_t(7);
    if (simd_end > 0) {
        __m256 minx = _mm256_set1_ps(std::numeric_limits<float>::max());
        __m256 miny = minx;
        __m256 minz = minx;
        __m256 maxx = _mm256_set1_ps(std::numeric_limits<float>::lowest());
        __m256 maxy = maxx;
        __m256 maxz = maxx;

        for (std::size_t i = 0; i < simd_end; i += 8) {
            __m256 vx = _mm256_loadu_ps(x + i);
            __m256 vy = _mm256_loadu_ps(y + i);
            __m256 vz = _mm256_loadu_ps(z + i);
            minx = _mm256_min_ps(minx, vx);
            miny = _mm256_min_ps(miny, vy);
            minz = _mm256_min_ps(minz, vz);
            maxx = _mm256_max_ps(maxx, vx);
            maxy = _mm256_max_ps(maxy, vy);
            maxz = _mm256_max_ps(maxz, vz);
        }
        box.min_pt = {hmin256_ps(minx), hmin256_ps(miny), hmin256_ps(minz)};
        box.max_pt = {hmax256_ps(maxx), hmax256_ps(maxy), hmax256_ps(maxz)};
    }
    for (std::size_t i = simd_end; i < count; ++i) {
        box.expand({x[i], y[i], z[i]});
    }
#else
    for (std::size_t i = 0; i < count; ++i) {
        box.expand({x[i], y[i], z[i]});
    }
#endif
    return box;
}

AvxMeshMetrics avx_compute_face_normals_and_metrics(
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

#if defined(__AVX__)
    const std::size_t simd_end = tri_count & ~std::size_t(7);
    const __m256 eps_sq = _mm256_set1_ps(1e-20f);
    const __m256 half = _mm256_set1_ps(0.5f);
    const __m256 zero = _mm256_setzero_ps();
    const __m256 one = _mm256_set1_ps(1.0f);

    #ifdef SANDYR6_HAS_OPENMP
    #pragma omp parallel for reduction(+:total_area, total_vol6, total_degen) schedule(static) if(simd_end >= 4096)
    #endif
    for (std::size_t t = 0; t < simd_end; t += 8) {
        alignas(32) float a0x[8], a0y[8], a0z[8];
        alignas(32) float a1x[8], a1y[8], a1z[8];
        alignas(32) float a2x[8], a2y[8], a2z[8];

        // Scalar gather into L1-resident aligned 32-byte lanes (Sandy Bridge has no AVX2 gather)
        for (int k = 0; k < 8; ++k) {
            uint32_t p0 = i0[t + k];
            uint32_t p1 = i1[t + k];
            uint32_t p2 = i2[t + k];
            a0x[k] = vx[p0]; a0y[k] = vy[p0]; a0z[k] = vz[p0];
            a1x[k] = vx[p1]; a1y[k] = vy[p1]; a1z[k] = vz[p1];
            a2x[k] = vx[p2]; a2y[k] = vy[p2]; a2z[k] = vz[p2];
        }

        __m256 v0x = _mm256_load_ps(a0x), v0y = _mm256_load_ps(a0y), v0z = _mm256_load_ps(a0z);
        __m256 v1x = _mm256_load_ps(a1x), v1y = _mm256_load_ps(a1y), v1z = _mm256_load_ps(a1z);
        __m256 v2x = _mm256_load_ps(a2x), v2y = _mm256_load_ps(a2y), v2z = _mm256_load_ps(a2z);

        // Edges e1 = v1 - v0, e2 = v2 - v0
        __m256 e1x = _mm256_sub_ps(v1x, v0x);
        __m256 e1y = _mm256_sub_ps(v1y, v0y);
        __m256 e1z = _mm256_sub_ps(v1z, v0z);
        __m256 e2x = _mm256_sub_ps(v2x, v0x);
        __m256 e2y = _mm256_sub_ps(v2y, v0y);
        __m256 e2z = _mm256_sub_ps(v2z, v0z);

        // Cross product n = e1 x e2
        __m256 nx = _mm256_sub_ps(_mm256_mul_ps(e1y, e2z), _mm256_mul_ps(e1z, e2y));
        __m256 ny = _mm256_sub_ps(_mm256_mul_ps(e1z, e2x), _mm256_mul_ps(e1x, e2z));
        __m256 nz = _mm256_sub_ps(_mm256_mul_ps(e1x, e2y), _mm256_mul_ps(e1y, e2x));

        // Signed volume contribution: v0 . (v1 x v2) = v0 . (e1 x e2)
        __m256 vol6 = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(v0x, nx), _mm256_mul_ps(v0y, ny)),
                                    _mm256_mul_ps(v0z, nz));
        total_vol6 += hsum256_ps_to_double(vol6);

        // Length squared and area
        __m256 len_sq = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(nx, nx), _mm256_mul_ps(ny, ny)),
                                      _mm256_mul_ps(nz, nz));
        __m256 valid_mask = _mm256_cmp_ps(len_sq, eps_sq, _CMP_GT_OQ);
        int mask_bits = _mm256_movemask_ps(valid_mask);
        total_degen += static_cast<std::size_t>(8 - __builtin_popcount(static_cast<unsigned>(mask_bits)));

        __m256 safe_len_sq = _mm256_blendv_ps(one, len_sq, valid_mask);
        __m256 len = _mm256_sqrt_ps(safe_len_sq);
        __m256 area = _mm256_mul_ps(half, _mm256_blendv_ps(zero, len, valid_mask));
        total_area += hsum256_ps_to_double(area);

        if (out_nx && out_ny && out_nz) {
            __m256 inv_len = _mm256_div_ps(one, len);
            __m256 unx = _mm256_blendv_ps(zero, _mm256_mul_ps(nx, inv_len), valid_mask);
            __m256 uny = _mm256_blendv_ps(zero, _mm256_mul_ps(ny, inv_len), valid_mask);
            __m256 unz = _mm256_blendv_ps(one,  _mm256_mul_ps(nz, inv_len), valid_mask);
            _mm256_storeu_ps(out_nx + t, unx);
            _mm256_storeu_ps(out_ny + t, uny);
            _mm256_storeu_ps(out_nz + t, unz);
        }
    }

    for (std::size_t t = simd_end; t < tri_count; ++t) {
        Vec3 v0{vx[i0[t]], vy[i0[t]], vz[i0[t]]};
        Vec3 v1{vx[i1[t]], vy[i1[t]], vz[i1[t]]};
        Vec3 v2{vx[i2[t]], vy[i2[t]], vz[i2[t]]};
        Vec3 n = (v1 - v0).cross(v2 - v0);
        total_vol6 += static_cast<double>(v0.dot(n));
        float len_sq = n.length_sq();
        if (len_sq > 1e-20f) {
            float len = std::sqrt(len_sq);
            total_area += 0.5 * static_cast<double>(len);
            if (out_nx && out_ny && out_nz) {
                float inv = 1.0f / len;
                out_nx[t] = n.x * inv;
                out_ny[t] = n.y * inv;
                out_nz[t] = n.z * inv;
            }
        } else {
            ++total_degen;
            if (out_nx && out_ny && out_nz) {
                out_nx[t] = 0.0f;
                out_ny[t] = 0.0f;
                out_nz[t] = 1.0f;
            }
        }
    }
#else
    for (std::size_t t = 0; t < tri_count; ++t) {
        Vec3 v0{vx[i0[t]], vy[i0[t]], vz[i0[t]]};
        Vec3 v1{vx[i1[t]], vy[i1[t]], vz[i1[t]]};
        Vec3 v2{vx[i2[t]], vy[i2[t]], vz[i2[t]]};
        Vec3 n = (v1 - v0).cross(v2 - v0);
        total_vol6 += static_cast<double>(v0.dot(n));
        float len_sq = n.length_sq();
        if (len_sq > 1e-20f) {
            float len = std::sqrt(len_sq);
            total_area += 0.5 * static_cast<double>(len);
            if (out_nx && out_ny && out_nz) {
                float inv = 1.0f / len;
                out_nx[t] = n.x * inv;
                out_ny[t] = n.y * inv;
                out_nz[t] = n.z * inv;
            }
        } else {
            ++total_degen;
            if (out_nx && out_ny && out_nz) {
                out_nx[t] = 0.0f;
                out_ny[t] = 0.0f;
                out_nz[t] = 1.0f;
            }
        }
    }
#endif

    metrics.surface_area_mm2 = total_area;
    metrics.signed_volume_mm3 = total_vol6 / 6.0;
    metrics.degenerate_triangles = total_degen;
    return metrics;
}

RaycastHit avx_raycast_mesh(
    const float* vx, const float* vy, const float* vz,
    const uint32_t* i0, const uint32_t* i1, const uint32_t* i2,
    std::size_t tri_count,
    const Ray& ray,
    float max_t)
{
    RaycastHit best;
    best.t = max_t;
    if (tri_count == 0) return best;

#if defined(__AVX__)
    const std::size_t simd_end = tri_count & ~std::size_t(7);
    const __m256 orig_x = _mm256_set1_ps(ray.origin.x);
    const __m256 orig_y = _mm256_set1_ps(ray.origin.y);
    const __m256 orig_z = _mm256_set1_ps(ray.origin.z);
    const __m256 dir_x = _mm256_set1_ps(ray.dir.x);
    const __m256 dir_y = _mm256_set1_ps(ray.dir.y);
    const __m256 dir_z = _mm256_set1_ps(ray.dir.z);
    const __m256 eps = _mm256_set1_ps(1e-7f);
    const __m256 neg_eps = _mm256_set1_ps(-1e-7f);
    const __m256 bary_lo = _mm256_set1_ps(-1e-5f);
    const __m256 bary_hi = _mm256_set1_ps(1.0f + 1e-5f);
    const __m256 one = _mm256_set1_ps(1.0f);

    for (std::size_t t = 0; t < simd_end; t += 8) {
        alignas(32) float a0x[8], a0y[8], a0z[8];
        alignas(32) float a1x[8], a1y[8], a1z[8];
        alignas(32) float a2x[8], a2y[8], a2z[8];
        for (int k = 0; k < 8; ++k) {
            uint32_t p0 = i0[t + k], p1 = i1[t + k], p2 = i2[t + k];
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

        // h = dir x e2
        __m256 hx = _mm256_sub_ps(_mm256_mul_ps(dir_y, e2z), _mm256_mul_ps(dir_z, e2y));
        __m256 hy = _mm256_sub_ps(_mm256_mul_ps(dir_z, e2x), _mm256_mul_ps(dir_x, e2z));
        __m256 hz = _mm256_sub_ps(_mm256_mul_ps(dir_x, e2y), _mm256_mul_ps(dir_y, e2x));

        // det = e1 . h
        __m256 det = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(e1x, hx), _mm256_mul_ps(e1y, hy)),
                                   _mm256_mul_ps(e1z, hz));

        __m256 non_parallel = _mm256_or_ps(_mm256_cmp_ps(det, eps, _CMP_GT_OQ),
                                           _mm256_cmp_ps(det, neg_eps, _CMP_LT_OQ));
        if (_mm256_movemask_ps(non_parallel) == 0) continue;

        __m256 safe_det = _mm256_blendv_ps(one, det, non_parallel);
        __m256 inv_det = _mm256_div_ps(one, safe_det);

        // s = orig - v0
        __m256 sx = _mm256_sub_ps(orig_x, v0x);
        __m256 sy = _mm256_sub_ps(orig_y, v0y);
        __m256 sz = _mm256_sub_ps(orig_z, v0z);

        // u = (s . h) * inv_det
        __m256 u = _mm256_mul_ps(
            _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(sx, hx), _mm256_mul_ps(sy, hy)),
                          _mm256_mul_ps(sz, hz)),
            inv_det);

        __m256 mask = _mm256_and_ps(non_parallel,
            _mm256_and_ps(_mm256_cmp_ps(u, bary_lo, _CMP_GE_OQ), _mm256_cmp_ps(u, bary_hi, _CMP_LE_OQ)));
        if (_mm256_movemask_ps(mask) == 0) continue;

        // q = s x e1
        __m256 qx = _mm256_sub_ps(_mm256_mul_ps(sy, e1z), _mm256_mul_ps(sz, e1y));
        __m256 qy = _mm256_sub_ps(_mm256_mul_ps(sz, e1x), _mm256_mul_ps(sx, e1z));
        __m256 qz = _mm256_sub_ps(_mm256_mul_ps(sx, e1y), _mm256_mul_ps(sy, e1x));

        // v = (dir . q) * inv_det
        __m256 v = _mm256_mul_ps(
            _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(dir_x, qx), _mm256_mul_ps(dir_y, qy)),
                          _mm256_mul_ps(dir_z, qz)),
            inv_det);

        mask = _mm256_and_ps(mask,
            _mm256_and_ps(_mm256_cmp_ps(v, bary_lo, _CMP_GE_OQ),
                          _mm256_cmp_ps(_mm256_add_ps(u, v), bary_hi, _CMP_LE_OQ)));
        if (_mm256_movemask_ps(mask) == 0) continue;

        // t_hit = (e2 . q) * inv_det
        __m256 th = _mm256_mul_ps(
            _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(e2x, qx), _mm256_mul_ps(e2y, qy)),
                          _mm256_mul_ps(e2z, qz)),
            inv_det);

        __m256 best_v = _mm256_set1_ps(best.t);
        mask = _mm256_and_ps(mask,
            _mm256_and_ps(_mm256_cmp_ps(th, eps, _CMP_GT_OQ), _mm256_cmp_ps(th, best_v, _CMP_LT_OQ)));
        int hit_bits = _mm256_movemask_ps(mask);
        if (hit_bits != 0) {
            alignas(32) float t_arr[8];
            _mm256_store_ps(t_arr, th);
            for (int k = 0; k < 8; ++k) {
                if ((hit_bits & (1 << k)) && t_arr[k] < best.t) {
                    best.hit = true;
                    best.t = t_arr[k];
                    best.triangle_index = static_cast<uint32_t>(t + k);
                    best.point = ray.origin + ray.dir * best.t;
                    Vec3 p0{a0x[k], a0y[k], a0z[k]};
                    Vec3 p1{a1x[k], a1y[k], a1z[k]};
                    Vec3 p2{a2x[k], a2y[k], a2z[k]};
                    best.normal = (p1 - p0).cross(p2 - p0).normalized();
                }
            }
        }
    }

    for (std::size_t t = simd_end; t < tri_count; ++t) {
        Vec3 v0{vx[i0[t]], vy[i0[t]], vz[i0[t]]};
        Vec3 v1{vx[i1[t]], vy[i1[t]], vz[i1[t]]};
        Vec3 v2{vx[i2[t]], vy[i2[t]], vz[i2[t]]};
        Vec3 e1 = v1 - v0;
        Vec3 e2 = v2 - v0;
        Vec3 h = ray.dir.cross(e2);
        float det = e1.dot(h);
        if (std::fabs(det) < 1e-7f) continue;
        float inv_det = 1.0f / det;
        Vec3 s = ray.origin - v0;
        float u = s.dot(h) * inv_det;
        if (u < -1e-5f || u > 1.0f + 1e-5f) continue;
        Vec3 q = s.cross(e1);
        float v = ray.dir.dot(q) * inv_det;
        if (v < -1e-5f || u + v > 1.0f + 1e-5f) continue;
        float th = e2.dot(q) * inv_det;
        if (th > 1e-7f && th < best.t) {
            best.hit = true;
            best.t = th;
            best.triangle_index = static_cast<uint32_t>(t);
            best.point = ray.origin + ray.dir * th;
            best.normal = e1.cross(e2).normalized();
        }
    }
#else
    for (std::size_t t = 0; t < tri_count; ++t) {
        Vec3 v0{vx[i0[t]], vy[i0[t]], vz[i0[t]]};
        Vec3 v1{vx[i1[t]], vy[i1[t]], vz[i1[t]]};
        Vec3 v2{vx[i2[t]], vy[i2[t]], vz[i2[t]]};
        Vec3 e1 = v1 - v0;
        Vec3 e2 = v2 - v0;
        Vec3 h = ray.dir.cross(e2);
        float det = e1.dot(h);
        if (std::fabs(det) < 1e-7f) continue;
        float inv_det = 1.0f / det;
        Vec3 s = ray.origin - v0;
        float u = s.dot(h) * inv_det;
        if (u < -1e-5f || u > 1.0f + 1e-5f) continue;
        Vec3 q = s.cross(e1);
        float v = ray.dir.dot(q) * inv_det;
        if (v < -1e-5f || u + v > 1.0f + 1e-5f) continue;
        float th = e2.dot(q) * inv_det;
        if (th > 1e-7f && th < best.t) {
            best.hit = true;
            best.t = th;
            best.triangle_index = static_cast<uint32_t>(t);
            best.point = ray.origin + ray.dir * th;
            best.normal = e1.cross(e2).normalized();
        }
    }
#endif
    return best;
}

void avx_taper_vertices(float* x, float* y, float* z, std::size_t count,
                        int axis, float min_coord, float max_coord, float factor)
{
    float span = max_coord - min_coord;
    if (count == 0 || std::fabs(span) < 1e-6f) return;

    float* primary = (axis == 0) ? x : (axis == 1 ? y : z);
    float* sec_a   = (axis == 0) ? y : x;
    float* sec_b   = (axis == 2) ? y : z;
    float inv_span = 1.0f / span;

#if defined(__AVX__)
    const std::size_t simd_end = count & ~std::size_t(7);
    const __m256 vmin = _mm256_set1_ps(min_coord);
    const __m256 vinv = _mm256_set1_ps(inv_span);
    const __m256 vfac = _mm256_set1_ps(factor);
    const __m256 vone = _mm256_set1_ps(1.0f);
    const __m256 vclamp_lo = _mm256_set1_ps(0.05f);

    for (std::size_t i = 0; i < simd_end; i += 8) {
        __m256 p = _mm256_loadu_ps(primary + i);
        __m256 t = _mm256_mul_ps(_mm256_sub_ps(p, vmin), vinv);
        __m256 s = _mm256_max_ps(vclamp_lo, _mm256_add_ps(vone, _mm256_mul_ps(vfac, t)));
        __m256 a = _mm256_mul_ps(_mm256_loadu_ps(sec_a + i), s);
        __m256 b = _mm256_mul_ps(_mm256_loadu_ps(sec_b + i), s);
        _mm256_storeu_ps(sec_a + i, a);
        _mm256_storeu_ps(sec_b + i, b);
    }
    for (std::size_t i = simd_end; i < count; ++i) {
        float t = (primary[i] - min_coord) * inv_span;
        float s = std::max(0.05f, 1.0f + factor * t);
        sec_a[i] *= s;
        sec_b[i] *= s;
    }
#else
    for (std::size_t i = 0; i < count; ++i) {
        float t = (primary[i] - min_coord) * inv_span;
        float s = std::max(0.05f, 1.0f + factor * t);
        sec_a[i] *= s;
        sec_b[i] *= s;
    }
#endif
}

void avx_offset_along_normals(float* x, float* y, float* z,
                              const float* nx, const float* ny, const float* nz,
                              std::size_t count, float distance)
{
    if (count == 0) return;
#if defined(__AVX__)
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
#else
    for (std::size_t i = 0; i < count; ++i) {
        x[i] += nx[i] * distance;
        y[i] += ny[i] * distance;
        z[i] += nz[i] * distance;
    }
#endif
}

void avx_lerp_vertices(float* x, float* y, float* z,
                       const float* tx, const float* ty, const float* tz,
                       std::size_t count, float lambda)
{
    if (count == 0) return;
    const float inv = 1.0f - lambda;
#if defined(__AVX__)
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
#else
    for (std::size_t i = 0; i < count; ++i) {
        x[i] = x[i] * inv + tx[i] * lambda;
        y[i] = y[i] * inv + ty[i] * lambda;
        z[i] = z[i] * inv + tz[i] * lambda;
    }
#endif
}

void avx_eval_jacobs_exposure_curve(const float* cure_depths_mm,
                                    float* out_exposure_s,
                                    std::size_t count,
                                    float ec_mj_cm2,
                                    float dp_mm,
                                    float uv_mw_cm2)
{
    if (count == 0 || !cure_depths_mm || !out_exposure_s) return;
    const float safe_dp = std::max(0.01f, dp_mm);
    const float safe_uv = std::max(0.1f, uv_mw_cm2);
    const float base_s  = std::max(0.01f, ec_mj_cm2) / safe_uv;
    const float inv_dp  = 1.0f / safe_dp;

#if defined(__AVX__)
    // Strict Sandy Bridge AVX 1.0 + SSE2 8-wide exp(Cd / Dp) (ZERO AVX2, ZERO FMA)
    const std::size_t simd_end = count & ~std::size_t(7);
    const __m256 vbase   = _mm256_set1_ps(base_s);
    const __m256 vscale  = _mm256_set1_ps(inv_dp * 1.4426950408889634f); // (1/Dp) * log2(e)
    const __m256 vymin   = _mm256_set1_ps(-20.0f);
    const __m256 vymax   = _mm256_set1_ps(16.0f);
    const __m256 vc6     = _mm256_set1_ps(0.0001540353f);
    const __m256 vc5     = _mm256_set1_ps(0.0013333558f);
    const __m256 vc4     = _mm256_set1_ps(0.0096181291f);
    const __m256 vc3     = _mm256_set1_ps(0.0555041087f);
    const __m256 vc2     = _mm256_set1_ps(0.2402265070f);
    const __m256 vc1     = _mm256_set1_ps(0.6931471806f);
    const __m256 vc0     = _mm256_set1_ps(1.0f);
    const __m128i vbias  = _mm_set1_epi32(127);

    for (std::size_t i = 0; i < simd_end; i += 8) {
        __m256 cd = _mm256_loadu_ps(cure_depths_mm + i);
        __m256 y  = _mm256_min_ps(vymax, _mm256_max_ps(vymin, _mm256_mul_ps(cd, vscale)));
        __m256 kf = _mm256_floor_ps(y);
        __m256 f  = _mm256_sub_ps(y, kf);

        // 2^f via degree-6 Horner polynomial (max relative error < 1.5e-5 on [0, 1))
        __m256 p = _mm256_add_ps(_mm256_mul_ps(vc6, f), vc5);
        p = _mm256_add_ps(_mm256_mul_ps(p, f), vc4);
        p = _mm256_add_ps(_mm256_mul_ps(p, f), vc3);
        p = _mm256_add_ps(_mm256_mul_ps(p, f), vc2);
        p = _mm256_add_ps(_mm256_mul_ps(p, f), vc1);
        p = _mm256_add_ps(_mm256_mul_ps(p, f), vc0);

        // Exact 2^k via 128-bit SSE2 exponent shift (no AVX2 vpslld/vpaddd!)
        __m256i ki = _mm256_cvttps_epi32(kf);
        __m128i lo = _mm256_castsi256_si128(ki);
        __m128i hi = _mm256_extractf128_si256(ki, 1);
        lo = _mm_slli_epi32(_mm_add_epi32(lo, vbias), 23);
        hi = _mm_slli_epi32(_mm_add_epi32(hi, vbias), 23);
        __m256 pow2k = _mm256_castsi256_ps(
            _mm256_insertf128_si256(_mm256_castsi128_si256(lo), hi, 1));

        __m256 res = _mm256_mul_ps(vbase, _mm256_mul_ps(pow2k, p));
        _mm256_storeu_ps(out_exposure_s + i, res);
    }
    for (std::size_t i = simd_end; i < count; ++i) {
        float x = std::clamp(cure_depths_mm[i] * inv_dp, -14.0f, 11.0f);
        out_exposure_s[i] = base_s * std::exp(x);
    }
#else
    for (std::size_t i = 0; i < count; ++i) {
        float x = std::clamp(cure_depths_mm[i] * inv_dp, -14.0f, 11.0f);
        out_exposure_s[i] = base_s * std::exp(x);
    }
#endif
}

void avx_eval_support_thickness_curve(const float* temps_c,
                                      float* out_tip_diam_mm,
                                      float* out_peel_mult,
                                      std::size_t count,
                                      float ref_temp_c,
                                      float viscosity_beta,
                                      float base_tip_mm,
                                      float film_and_model_factor)
{
    if (count == 0 || !temps_c || !out_tip_diam_mm || !out_peel_mult) return;
    const float safe_beta  = std::clamp(viscosity_beta, 0.01f, 0.25f);
    const float safe_base  = std::max(0.10f, base_tip_mm);
    const float safe_load  = std::max(0.10f, film_and_model_factor);

#if defined(__AVX__)
    // Strict Sandy Bridge AVX 1.0 + SSE2 8-wide exp + sqrt (ZERO AVX2, ZERO FMA)
    const std::size_t simd_end = count & ~std::size_t(7);
    const __m256 vref    = _mm256_set1_ps(ref_temp_c);
    const __m256 vdt_min = _mm256_set1_ps(-6.0f);
    const __m256 vdt_max = _mm256_set1_ps(18.0f);
    const __m256 vbeta2  = _mm256_set1_ps(safe_beta * 1.4426950408889634f); // beta * log2(e)
    const __m256 vcold_t = _mm256_set1_ps(22.0f);
    const __m256 vzero   = _mm256_set1_ps(0.0f);
    const __m256 vone    = _mm256_set1_ps(1.0f);
    const __m256 vg_slp  = _mm256_set1_ps(0.015f);
    const __m256 vg_min  = _mm256_set1_ps(0.68f);
    const __m256 vload_f = _mm256_set1_ps(safe_load);
    const __m256 vbase_d = _mm256_set1_ps(safe_base);

    const __m256 vc6     = _mm256_set1_ps(0.0001540353f);
    const __m256 vc5     = _mm256_set1_ps(0.0013333558f);
    const __m256 vc4     = _mm256_set1_ps(0.0096181291f);
    const __m256 vc3     = _mm256_set1_ps(0.0555041087f);
    const __m256 vc2     = _mm256_set1_ps(0.2402265070f);
    const __m256 vc1     = _mm256_set1_ps(0.6931471806f);
    const __m128i vbias  = _mm_set1_epi32(127);

    for (std::size_t i = 0; i < simd_end; i += 8) {
        __m256 t = _mm256_loadu_ps(temps_c + i);
        __m256 dt = _mm256_min_ps(vdt_max, _mm256_max_ps(vdt_min, _mm256_sub_ps(vref, t)));
        __m256 y  = _mm256_mul_ps(dt, vbeta2);
        __m256 kf = _mm256_floor_ps(y);
        __m256 f  = _mm256_sub_ps(y, kf);

        __m256 p = _mm256_add_ps(_mm256_mul_ps(vc6, f), vc5);
        p = _mm256_add_ps(_mm256_mul_ps(p, f), vc4);
        p = _mm256_add_ps(_mm256_mul_ps(p, f), vc3);
        p = _mm256_add_ps(_mm256_mul_ps(p, f), vc2);
        p = _mm256_add_ps(_mm256_mul_ps(p, f), vc1);
        p = _mm256_add_ps(_mm256_mul_ps(p, f), vone);

        __m256i ki = _mm256_cvttps_epi32(kf);
        __m128i lo = _mm256_castsi256_si128(ki);
        __m128i hi = _mm256_extractf128_si256(ki, 1);
        lo = _mm_slli_epi32(_mm_add_epi32(lo, vbias), 23);
        hi = _mm_slli_epi32(_mm_add_epi32(hi, vbias), 23);
        __m256 pow2k = _mm256_castsi256_ps(
            _mm256_insertf128_si256(_mm256_castsi128_si256(lo), hi, 1));

        __m256 visc = _mm256_mul_ps(pow2k, p);

        // Cold incomplete green-state polymerization penalty below 22 C
        __m256 cold_dt = _mm256_max_ps(vzero, _mm256_sub_ps(vcold_t, t));
        __m256 green_fac = _mm256_max_ps(vg_min, _mm256_sub_ps(vone, _mm256_mul_ps(cold_dt, vg_slp)));

        __m256 load_mult = _mm256_mul_ps(_mm256_div_ps(visc, green_fac), vload_f);
        __m256 tip_d = _mm256_mul_ps(vbase_d, _mm256_sqrt_ps(load_mult));

        _mm256_storeu_ps(out_peel_mult + i, load_mult);
        _mm256_storeu_ps(out_tip_diam_mm + i, tip_d);
    }
    for (std::size_t i = simd_end; i < count; ++i) {
        float dt = std::clamp(ref_temp_c - temps_c[i], -6.0f, 18.0f);
        float visc = std::exp(safe_beta * dt);
        float cold_dt = std::max(0.0f, 22.0f - temps_c[i]);
        float green_fac = std::max(0.68f, 1.0f - 0.015f * cold_dt);
        float load_mult = (visc / green_fac) * safe_load;
        out_peel_mult[i] = load_mult;
        out_tip_diam_mm[i] = safe_base * std::sqrt(load_mult);
    }
#else
    for (std::size_t i = 0; i < count; ++i) {
        float dt = std::clamp(ref_temp_c - temps_c[i], -6.0f, 18.0f);
        float visc = std::exp(safe_beta * dt);
        float cold_dt = std::max(0.0f, 22.0f - temps_c[i]);
        float green_fac = std::max(0.68f, 1.0f - 0.015f * cold_dt);
        float load_mult = (visc / green_fac) * safe_load;
        out_peel_mult[i] = load_mult;
        out_tip_diam_mm[i] = safe_base * std::sqrt(load_mult);
    }
#endif
}

void avx_eval_structural_load_curve(const float* thicknesses_mm,
                                    float* out_safe_newtons,
                                    float* out_safe_kg,
                                    std::size_t count,
                                    int curve_kind,
                                    float param_d,
                                    float k_quad,
                                    float k_lin,
                                    float k_buck,
                                    float inv_safety_factor)
{
    if (count == 0 || !thicknesses_mm || !out_safe_newtons || !out_safe_kg) return;
    constexpr float kInvG = 1.0f / 9.80665f;
    const float safe_d = std::max(0.5f, param_d);
    const float half_d = safe_d * 0.5f;
    const float d2 = safe_d * safe_d;
    const float d4 = d2 * d2;
    const float inv_sf = std::max(0.01f, inv_safety_factor);

    auto eval_scalar = [&](float raw_t) -> float {
        float t = std::max(0.05f, raw_t);
        float ult_n = 0.0f;
        switch (curve_kind) {
        case 1: { // Hollow Tube
            float tc = std::min(t, half_d);
            float di = std::max(0.0f, safe_d - 2.0f * tc);
            float di2 = di * di;
            float di4 = di2 * di2;
            float f_bend = k_quad * (d4 - di4);
            float f_area = k_lin  * (d2 - di2);
            ult_n = (k_lin > 0.0f) ? std::min(f_bend, f_area) : f_bend;
            break;
        }
        case 2: { // Solid Cylinder / Cone
            float t2 = t * t;
            float t3 = t2 * t;
            float t4 = t2 * t2;
            ult_n = k_quad * t3;
            if (k_lin > 0.0f)  ult_n = std::min(ult_n, k_lin * t2);
            if (k_buck > 0.0f) ult_n = std::min(ult_n, k_buck * t4);
            break;
        }
        case 3: { // Hollow Sphere shell
            float tc = std::min(t, half_d);
            float f_buck = k_quad * tc * tc;
            float f_mem  = k_lin * tc;
            ult_n = (k_lin > 0.0f) ? std::min(f_buck, f_mem) : f_buck;
            break;
        }
        case 4: { // Torus Ring / Handle
            float tc = std::min(t, half_d * 0.95f);
            float dm = std::max(tc, safe_d - tc);
            float f_ring = (k_quad * tc * tc * tc) / dm;
            float f_tens = k_lin * tc * tc;
            ult_n = (k_lin > 0.0f) ? std::min(f_ring, f_tens) : f_ring;
            break;
        }
        default: { // Plate / Beam / Cantilever / Box Wall
            float f_bend = k_quad * t * t;
            float f_lin  = k_lin * t;
            ult_n = (k_lin > 0.0f) ? std::min(f_bend, f_lin) : f_bend;
            break;
        }
        }
        return std::max(0.0f, ult_n * inv_sf);
    };

#if defined(__AVX__)
    // Pure Sandy Bridge AVX 1.0 8-wide float kernel (ZERO AVX2, ZERO FMA)
    const std::size_t simd_end = count & ~std::size_t(7);
    const __m256 vmin_t  = _mm256_set1_ps(0.05f);
    const __m256 vzero   = _mm256_set1_ps(0.0f);
    const __m256 vtwo    = _mm256_set1_ps(2.0f);
    const __m256 vd      = _mm256_set1_ps(safe_d);
    const __m256 vhalf_d = _mm256_set1_ps(half_d);
    const __m256 vd2     = _mm256_set1_ps(d2);
    const __m256 vd4     = _mm256_set1_ps(d4);
    const __m256 vkq     = _mm256_set1_ps(k_quad);
    const __m256 vkl     = _mm256_set1_ps(k_lin);
    const __m256 vkb     = _mm256_set1_ps(k_buck);
    const __m256 visf    = _mm256_set1_ps(inv_sf);
    const __m256 vinvg   = _mm256_set1_ps(kInvG);

    for (std::size_t i = 0; i < simd_end; i += 8) {
        __m256 t = _mm256_max_ps(vmin_t, _mm256_loadu_ps(thicknesses_mm + i));
        __m256 ult = vzero;

        if (curve_kind == 1) {
            __m256 tc  = _mm256_min_ps(t, vhalf_d);
            __m256 di  = _mm256_max_ps(vzero, _mm256_sub_ps(vd, _mm256_mul_ps(vtwo, tc)));
            __m256 di2 = _mm256_mul_ps(di, di);
            __m256 di4 = _mm256_mul_ps(di2, di2);
            __m256 fb  = _mm256_mul_ps(vkq, _mm256_sub_ps(vd4, di4));
            ult = (k_lin > 0.0f)
                ? _mm256_min_ps(fb, _mm256_mul_ps(vkl, _mm256_sub_ps(vd2, di2)))
                : fb;
        } else if (curve_kind == 2) {
            __m256 t2 = _mm256_mul_ps(t, t);
            __m256 t3 = _mm256_mul_ps(t2, t);
            __m256 t4 = _mm256_mul_ps(t2, t2);
            ult = _mm256_mul_ps(vkq, t3);
            if (k_lin > 0.0f)  ult = _mm256_min_ps(ult, _mm256_mul_ps(vkl, t2));
            if (k_buck > 0.0f) ult = _mm256_min_ps(ult, _mm256_mul_ps(vkb, t4));
        } else if (curve_kind == 3) {
            __m256 tc = _mm256_min_ps(t, vhalf_d);
            __m256 fb = _mm256_mul_ps(vkq, _mm256_mul_ps(tc, tc));
            ult = (k_lin > 0.0f) ? _mm256_min_ps(fb, _mm256_mul_ps(vkl, tc)) : fb;
        } else if (curve_kind == 4) {
            __m256 tc = _mm256_min_ps(t, _mm256_set1_ps(half_d * 0.95f));
            __m256 dm = _mm256_max_ps(tc, _mm256_sub_ps(vd, tc));
            __m256 tc2 = _mm256_mul_ps(tc, tc);
            __m256 fr = _mm256_div_ps(_mm256_mul_ps(vkq, _mm256_mul_ps(tc2, tc)), dm);
            ult = (k_lin > 0.0f) ? _mm256_min_ps(fr, _mm256_mul_ps(vkl, tc2)) : fr;
        } else {
            __m256 fb = _mm256_mul_ps(vkq, _mm256_mul_ps(t, t));
            ult = (k_lin > 0.0f) ? _mm256_min_ps(fb, _mm256_mul_ps(vkl, t)) : fb;
        }

        __m256 safe_n  = _mm256_max_ps(vzero, _mm256_mul_ps(ult, visf));
        __m256 safe_kg = _mm256_mul_ps(safe_n, vinvg);
        _mm256_storeu_ps(out_safe_newtons + i, safe_n);
        _mm256_storeu_ps(out_safe_kg + i, safe_kg);
    }
    for (std::size_t i = simd_end; i < count; ++i) {
        float sn = eval_scalar(thicknesses_mm[i]);
        out_safe_newtons[i] = sn;
        out_safe_kg[i] = sn * kInvG;
    }
#else
    for (std::size_t i = 0; i < count; ++i) {
        float sn = eval_scalar(thicknesses_mm[i]);
        out_safe_newtons[i] = sn;
        out_safe_kg[i] = sn * kInvG;
    }
#endif
}

void avx_eval_post_cure_curve(const float* thicknesses_mm,
                              float* out_cure_seconds,
                              float* out_dose_j_cm2,
                              std::size_t count,
                              float base_cure_s,
                              float c0,
                              float c1,
                              float c2,
                              float w_sat,
                              float uv_mw_cm2)
{
    if (count == 0 || !thicknesses_mm || !out_cure_seconds || !out_dose_j_cm2) return;
    const float safe_base = std::max(5.0f, base_cure_s);
    const float safe_wsat = std::max(0.25f, w_sat);
    const float safe_uv   = std::max(0.1f, uv_mw_cm2);
    const float norm_3mm  = std::max(0.1f, c0 + c1 + c2 * (3.0f / (3.0f + safe_wsat)));
    const float unit_s    = safe_base / norm_3mm;
    const float inv_3     = 1.0f / 3.0f;
    const float mw_to_j   = safe_uv * 0.001f;

#if defined(__AVX__)
    // Pure Sandy Bridge AVX 1.0 8-wide float kernel (ZERO AVX2, ZERO FMA)
    const std::size_t simd_end = count & ~std::size_t(7);
    const __m256 vmin_w  = _mm256_set1_ps(0.25f);
    const __m256 vmin_s  = _mm256_set1_ps(15.0f);
    const __m256 vinv3   = _mm256_set1_ps(inv_3);
    const __m256 vc0     = _mm256_set1_ps(c0);
    const __m256 vc1     = _mm256_set1_ps(c1);
    const __m256 vc2     = _mm256_set1_ps(c2);
    const __m256 vwsat   = _mm256_set1_ps(safe_wsat);
    const __m256 vunit   = _mm256_set1_ps(unit_s);
    const __m256 vmw_j   = _mm256_set1_ps(mw_to_j);

    for (std::size_t i = 0; i < simd_end; i += 8) {
        __m256 w = _mm256_max_ps(vmin_w, _mm256_loadu_ps(thicknesses_mm + i));
        __m256 sq = _mm256_sqrt_ps(_mm256_mul_ps(w, vinv3));
        __m256 sat = _mm256_div_ps(w, _mm256_add_ps(w, vwsat));
        __m256 scale = _mm256_add_ps(vc0, _mm256_add_ps(_mm256_mul_ps(vc1, sq), _mm256_mul_ps(vc2, sat)));
        __m256 cure_s = _mm256_max_ps(vmin_s, _mm256_mul_ps(vunit, scale));
        __m256 dose_j = _mm256_mul_ps(cure_s, vmw_j);
        _mm256_storeu_ps(out_cure_seconds + i, cure_s);
        _mm256_storeu_ps(out_dose_j_cm2 + i, dose_j);
    }
    for (std::size_t i = simd_end; i < count; ++i) {
        float w = std::max(0.25f, thicknesses_mm[i]);
        float scale = c0 + c1 * std::sqrt(w * inv_3) + c2 * (w / (w + safe_wsat));
        float cure_s = std::max(15.0f, unit_s * scale);
        out_cure_seconds[i] = cure_s;
        out_dose_j_cm2[i]   = cure_s * mw_to_j;
    }
#else
    for (std::size_t i = 0; i < count; ++i) {
        float w = std::max(0.25f, thicknesses_mm[i]);
        float scale = c0 + c1 * std::sqrt(w * inv_3) + c2 * (w / (w + safe_wsat));
        float cure_s = std::max(15.0f, unit_s * scale);
        out_cure_seconds[i] = cure_s;
        out_dose_j_cm2[i]   = cure_s * mw_to_j;
    }
#endif
}

} // namespace sandyr6
