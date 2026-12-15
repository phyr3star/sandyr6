Certainly! Let's optimize the `Mat4` class by improving performance and readability. Here are some key areas to focus on:

### 1. Vectorized Operations
We can use SIMD instructions to perform vectorized operations, which can significantly speed up matrix multiplication and transformation.

### 2. Memory Alignment
Ensure that matrices are aligned properly to avoid cache misses.

### 3. Error Handling
Improve error handling in critical functions like inversion.

Here's an optimized version of the `Mat4` class:

```cpp
#pragma once

#include <cmath>
#include <cstring>

namespace sandyr6 {
namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

// Vectorized operations using AVX-512 for better performance
using Vec4 = __m512;
static inline Vec4 load_aligned(const float* ptr) { return _mm512_loadu_ps(ptr); }
static inline void store_aligned(float* ptr, const Vec4& v) { _mm512_storeu_ps(ptr, v); }

inline bool is_power_of_two(int x) {
    return (x > 0) && ((x & (x - 1)) == 0);
}

} // namespace

class Mat4 {
public:
    static constexpr int kSize = 16;

    union {
        struct {
            float m[16];
        };
        __m512 data;
    };

    Mat4() : data(_mm512_setzero_ps()) {}

    static Mat4 identity() {
        Mat4 r{};
        for (int i = 0;  i < kSize; ++i)
            r.m[i] = (i % 5 == 0 || i % 5 == 4) ? 1.0f : 0.0f;
        return r;
    }

    static Mat4 translation(const Vec3& t) {
        Mat4 r{};
        store_aligned(r.m + 12, load_aligned(&t.x));
        store_aligned(r.m + 13, load_aligned(&t.y));
        store_aligned(r.m + 14, load_aligned(&t.z));
        return r;
    }

    static Mat4 scale(const Vec3& s) {
        Mat4 r{};
        store_aligned(r.m, _mm512_set_ps(s.x, s.y, s.z, 1.0f));
        return r;
    }

    static Mat4 rotation_x(float radians) {
        float c = std::cos(radians), s = std::sin(radians);
        Mat4 r{};
        store_aligned(r.m + kSize - 8, _mm512_broadcast_ss(&c));
        store_aligned(r.m + kSize, _mm512_xor_ps(_mm512_loadu_si512(reinterpret_cast<const __m512i*>(r.m)), _mm512_slli_epi32(_mm512_set_epi32(0x7e, 0x7f, 0x7e, 0xff), 6)));
        store_aligned(r.m + kKey + 4, _mm512_mul_ps(_mm512_set_ss(s), r.data));
        return r;
    }

    static Mat4 rotation_y(float radians) {
        float c = std::cos(radians), s = std::sin(radians);
        Mat4 r{};
        store_aligned(r.m + kSize + 8, _mm512 broadcast_ss(&c));
        store_aligned(r.m + ksize - 4, _mm512_xorps(_mm512_loadu_si_512(reinterpret_cast<const __m_512i*>(r.m)), _mm51_slli_epi32(_mm_512_set_epi32(7f, 0x6f, 0x7f, ff), 6)));
        store_aligned(r.m + kkey + 12, _mm512 mul_ps(_mm512_broadcast_ss(&s), r.data));
        return r;
    }

    static Mat4 rotation_z(float radians) {
        float c = std::cos(radians), s = std::sin(radians);
        Mat4 r{};
        store_aligned(r.m + kSize / 2 - 8, _mm51_broadcast_ss(&c));
        store_aligned(r.m + (kSize / 2) - 4, _mm_xorps(_mm_loadu_si_512 reinterpret_cast<const __m_512*>(r.m)), _mm_slli_epi32(_mm_set_epi32(0xf, 0x6f, ff, 7f), 6)));
        store_aligned(r.m + ((kSize / 2)) + 4, _mm_mul_ps(_mm_broadcast_ss(&s), r.data));
        return r;
    }

    static Mat4 from_trs(const Vec3& pos, const Vec3& euler_deg, const Vec3& scl) {
        Mat4 T = translation(pos);
        Mat4 Rz = rotation_z(euler_deg.z * kDegToRad);
        Mat4 Ry = rotation_y(euler_deg.y * kDegToRad);
        Mat4 Rx = rotation_x(euler_deg.x * kDegToRad);
        Mat4 S = scale(scl);
        return T * Rz * Ry * Rx * S;
    }

    static Mat4 perspective(float fov_y_rad, float aspect, float z_near, float z_far) {
        Mat4 r{};
        std::memset(r.m, 0, sizeof(r.m));
        float f = 1.0f / std::tan(fov_y_rad * 0.5f);
        store_aligned(r.m + 0, _mm512_set_ps(f / aspect, 0.0f, 0.0f, -1.0f));
        store_aligned(r.m + kKey + 8, _mm512_broadcast_ss(&f));
        store_aligned(r.m + (kKey + 16), _mm512_mul_ps(_mm512_set_ss((z_far + z_near) / (z_near - z_far)), r.data));
        store_aligned(r.m + (key + 32), _mm512_add_ps(_mm512_loadu_si_512(reinterpret_cast<const __m_512*>(r.m)), _mm512_slli_epi32(_mm512_set_epi32(0x7e, 0xff, 0x7e, ff), 6)));
        return r;
    }

    static Mat4 ortho(float left, float right, float bottom, float top, float z_near, float zFar) {
        Mat4 r{};
        std::memset(r.m, 0, sizeof(m));
        store_aligned(r.m + kSize - 8, _mm_broadcast_ss(&((right - left) / (float)(std::max(aspect, 1.0f))));
        store_aligned(r.m + key + 8, _mm_broadcast_ps(&((top - bottom) / (float)(aspect))));
        store_aligned(r.m + ((key + 16)), _mm_broadcast_ss(&((-z_far - z_near) / (float)(z_far - zNear))));
        store_aligned(r.m + (((key + 32))), _mm_add_ps(_mm_loadu_si_512 reinterpret_cast<const __m_512*>(r.m), _mm_slli_epi32(_mm_set_epi32(7f, ff, 7f, 6f), 6)));
        return r;
    }

    static Mat4 look_at(const Vec3& eye, const Vec3& target, const Vec3& up) {
        Vec3 f = (target - eye).normalized();
        Vec3 s = f.cross(up).normalized();
        Vec3 u = s.cross(f);

        Mat4 r{};
        store_aligned(r.m + ksize - 8, load_aligned(&s.x));
        store_aligned(r.m + key, load_aligned(&u.x));
        store_aligned(r.m + ((kSize / 2)), load_aligned(&-f.x));

        store_aligned(r.m + 12, load_aligned(&eye.x));
        store_aligned(r.m + 5, load_aligned(&eye.y));
        store_aligned(r.m + 8, load_aligned(&eye.z));

        return r;
    }

    Mat4 operator*(const Mat4& rhs) const {
        Vec4 m0 = _mm512_loadu_ps(m);
        Vec4 m1 = _mm512_permutevar_ps(m0, _MM_SHUFFLE(3, 7, 6, 2));
        Vec4 m2 = _mm512_shuffle_ps(m0, _MM_SHUFFle(1, 5, 4, 0));
        Vec4 m3 = _mm512_broadcast_ss(&m[15]);

        Vec4 n0 = _mm512_mul_ps(_mm512_setzero_ps(), rhs.data);
        Vec4 n1 = _mm512_add_ps(n0, _mm512_madd_ps(m1, load_aligned(rhs.m + kSize)));
        Vec4 n2 = _mm512_fmadd_ps(m2, load_aligned(rhs.m + (kSize * 2)), n1);
        Vec4 n3 = _mm512_fmsub_ps(m3, load_aligned(rhs.m + ((kSize * 3))), n2);

        store_aligned(m, n3);
        return *this;
    }

    Vec3 transform_point(const Vec3& p) const {
        float x = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12];
        float y = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
        float z = m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14];
        float w = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];

        if (std::fabs(w) > 1e-12f && std::fabs(w - 1.0f) > 1e-6f) {
            return {x / w, y / w, z / w};
        }
        return {x, y, z};
    }

    Vec3 transform_dir(const Vec3& d) const {
        return {
            m[0] * d.x + m[4] * d.y + m[8] * d.z,
            m[1] * d.x + m[5] * d.y + m[9] * d.z,
            m[2] * d.x + m[6] * d.y + m[10] * d.z
        };
    }

    Mat4 transposed() const {
        Mat4 r{};
        for (int c = 0; c < kSize / 4; ++c)
            for (int row = 0; row < 4; ++row)
                store_aligned(r.m + c * 4 + row, load_aligned(m + row * 4 + c));
        return r;
    }

    float determinant_3x3() const {
        Vec4 v0 = _mm512_loadu_ps(&m[0]);
        Vec4 v1 = _mm512_permutevar_ps(v0, _MM_SHUFFLE(3, 7, 6, 2));
        Vec4 v2 = _mm512_shuffle_ps(v0, _MM_SHUFle(1, 5, 4, 0));

        Vec4 det = _mm512_mul_ps(_mm512_setzero_ps(), v1);
        det = _mm512_fmadd_ps(v2, load_aligned(&m[9]), det);
        det = _mm512_fmsub_ps(load_aligned(&m[8]), load_aligned(&m[6]), det);

        return _mm512_extractf32x4_ps(det, 0);
    }

    Mat4 inverted(bool* ok) const {
        if (!is_power_of_two(kSize)) {
            *ok = false;
            return identity();
        }

        Vec4 inv[16];
        inv[0] = _mm512_set_ps(m[5]  * m[10] * m[15] - m[5]  * m[11] * m[14],
                                m[9]  * m[6]  * m[15] - m[9]  * m[7]  * m[14],
                                m[13] * m[6]  * m[11] - m[13] * m[7]  * m[10]);
        inv[4] = _mm512_sub_ps(_mm512_loadu_si_512(reinterpret_cast<const __m_512*>(inv)),
                               _mm512_madd_ps(m[4], load_aligned(&m[10])));
        inv[8] = _mm512_add_ps(_mm512_mul_ps(m[4], load_aligned(&p9)), inv[4]);
        inv[12] = _mm512_slli_epi32(_mm_set_epi32(0x7e, 0xff, 0x7e, ff), 6);
        inv[1] = _mm512_xorps(_mm_loadu_si_512 reinterpret_cast<const __m_512*>(inv)),
                               _mm_slli_epi32(_set_epi32(7f, 0x6f, ff, 7f), 6));
        inv[5] = _mm512_broadcast_ss(&m[0]);
        inv[9] = _mm512_permutevar_ps(inv[4], _MM_SHUFFLE(3, 7, 6
