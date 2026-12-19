#include "core/neon_math.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <thread>

#if defined(__ARM_NEON) || defined(__aarch64__)
#include <arm_neon.h>
#if defined(__linux__) || defined(__ANDROID__)
#include <asm/hwcap.h>
#include <sys/auxv.h>
#endif
#endif

#ifdef SANDYR6_HAS_OPENMP
#include <omp.h>
#endif

namespace sandyr6 {

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
} // namespace

// --- Mat4 implementation (identical column-major math for OpenGL ES 3.2) ---

Mat4 Mat4::identity() { return Mat4{}; }

Mat4 Mat4::translation(const Vec3& t) {
    Mat4 r;
    r.m[12] = t.x; r.m[13] = t.y; r.m[14] = t.z;
    return r;
}

Mat4 Mat4::scale(const Vec3& s) {
    Mat4 r;
    r.m[0] = s.x; r.m[5] = s.y; r.m[10] = s.z;
    return r;
}

Mat4 Mat4::rotation_x(float radians) {
    Mat4 r;
    float c = std::cos(radians), s = std::sin(radians);
    r.m[5] = c; r.m[9] = -s;
    r.m[6] = s; r.m[10] = c;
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
    r.m[0] = c; r.m[4] = -s;
    r.m[1] = s; r.m[5] = c;
    return r;
}

Mat4 Mat4::from_trs(const Vec3& pos, const Vec3& euler_deg, const Vec3& scl) {
    return translation(pos) *
           rotation_z(euler_deg.z * kDegToRad) *
           rotation_y(euler_deg.y * kDegToRad) *
           rotation_x(euler_deg.x * kDegToRad) *
           scale(scl);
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
#if defined(__ARM_NEON) || defined(__aarch64__)
    float32x4_t c0 = vld1q_f32(&m[0]);
    float32x4_t c1 = vld1q_f32(&m[4]);
    float32x4_t c2 = vld1q_f32(&m[8]);
    float32x4_t c3 = vld1q_f32(&m[12]);
    for (int col = 0; col < 4; ++col) {
        float32x4_t b = vld1q_f32(&rhs.m[col * 4]);
        float32x4_t acc = vmulq_laneq_f32(c0, b, 0);
        acc = vfmaq_laneq_f32(acc, c1, b, 1);
        acc = vfmaq_laneq_f32(acc, c2, b, 2);
        acc = vfmaq_laneq_f32(acc, c3, b, 3);
        vst1q_f32(&r.m[col * 4], acc);
    }
#else
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            r.m[col * 4 + row] =
                m[0 * 4 + row] * rhs.m[col * 4 + 0] +
                m[1 * 4 + row] * rhs.m[col * 4 + 1] +
                m[2 * 4 + row] * rhs.m[col * 4 + 2] +
                m[3 * 4 + row] * rhs.m[col * 4 + 3];
        }
    }
#endif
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
    // Slight epsilon pad prevents false broad-phase rejections on flat/axis-aligned geometry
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

// --- ARM64 / MediaTek Dimensity 7360-Turbo Runtime Feature Detection ---

CpuInfo detect_cpu_info() {
    CpuInfo info;
    info.logical_cores = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
#if defined(__aarch64__) || defined(__ARM_NEON)
    info.has_neon = true;
    info.has_fma = true;
#if defined(__linux__) || defined(__ANDROID__)
    unsigned long hwcap = getauxval(AT_HWCAP);
#ifdef HWCAP_ASIMD
    info.has_neon = (hwcap & HWCAP_ASIMD) != 0;
#endif
#ifdef HWCAP_FPHP
    info.has_fp16 = (hwcap & HWCAP_FPHP) != 0;
#endif
#ifdef HWCAP_ASIMDDP
    info.has_dotprod = (hwcap & HWCAP_ASIMDDP) != 0;
#endif
#ifdef HWCAP_CRC32
    info.has_crc32 = (hwcap & HWCAP_CRC32) != 0;
#endif
#endif
    info.brand = "ARM64 Cortex-A78/A55 (MediaTek Dimensity 7360-Turbo)";
    std::ifstream cpuinfo("/proc/cpuinfo");
    if (cpuinfo.is_open()) {
        std::string line;
        while (std::getline(cpuinfo, line)) {
            if (line.rfind("Hardware", 0) == 0) {
                auto colon = line.find(':');
                if (colon != std::string::npos) {
                    std::string hw = line.substr(colon + 1);
                    auto first = hw.find_first_not_of(" \t");
                    if (first != std::string::npos) info.brand = hw.substr(first);
                }
                break;
            }
        }
    }
#else
    info.brand = "Host Portable Fallback (Non-ARM64)";
#endif
    return info;
}

// --- ARMv8.2-A NEON Kernels (Cortex-A78 2x128-bit ASIMD + FMA tuned) ---

void neon_transform_points(float* x, float* y, float* z, std::size_t count, const Mat4& mat) {
    neon_transform_points_copy(x, y, z, x, y, z, count, mat);
}

void neon_transform_points_copy(const float* sx, const float* sy, const float* sz,
                                float* dx, float* dy, float* dz,
                                std::size_t count, const Mat4& mat)
{
    if (count == 0) return;

    const float m00 = mat.m[0],  m01 = mat.m[4],  m02 = mat.m[8],  m03 = mat.m[12];
    const float m10 = mat.m[1],  m11 = mat.m[5],  m12 = mat.m[9],  m13 = mat.m[13];
    const float m20 = mat.m[2],  m21 = mat.m[6],  m22 = mat.m[10], m23 = mat.m[14];

#if defined(__ARM_NEON) || defined(__aarch64__)
    // 2x unrolled 4-wide NEON loop (8 vertices per iteration) to saturate both Cortex-A78 FMA pipes
    const std::size_t simd8_end = count & ~std::size_t(7);
    const std::size_t simd4_end = count & ~std::size_t(3);

    const float32x4_t vm00 = vdupq_n_f32(m00), vm01 = vdupq_n_f32(m01), vm02 = vdupq_n_f32(m02), vm03 = vdupq_n_f32(m03);
    const float32x4_t vm10 = vdupq_n_f32(m10), vm11 = vdupq_n_f32(m11), vm12 = vdupq_n_f32(m12), vm13 = vdupq_n_f32(m13);
    const float32x4_t vm20 = vdupq_n_f32(m20), vm21 = vdupq_n_f32(m21), vm22 = vdupq_n_f32(m22), vm23 = vdupq_n_f32(m23);

    #ifdef SANDYR6_HAS_OPENMP
    #pragma omp parallel for schedule(static) if(simd8_end >= 16384)
    #endif
    for (std::size_t i = 0; i < simd8_end; i += 8) {
        float32x4_t vx0 = vld1q_f32(sx + i),     vx1 = vld1q_f32(sx + i + 4);
        float32x4_t vy0 = vld1q_f32(sy + i),     vy1 = vld1q_f32(sy + i + 4);
        float32x4_t vz0 = vld1q_f32(sz + i),     vz1 = vld1q_f32(sz + i + 4);

        float32x4_t rx0 = vfmaq_f32(vfmaq_f32(vfmaq_f32(vm03, vm00, vx0), vm01, vy0), vm02, vz0);
        float32x4_t rx1 = vfmaq_f32(vfmaq_f32(vfmaq_f32(vm03, vm00, vx1), vm01, vy1), vm02, vz1);
        float32x4_t ry0 = vfmaq_f32(vfmaq_f32(vfmaq_f32(vm13, vm10, vx0), vm11, vy0), vm12, vz0);
        float32x4_t ry1 = vfmaq_f32(vfmaq_f32(vfmaq_f32(vm13, vm10, vx1), vm11, vy1), vm12, vz1);
        float32x4_t rz0 = vfmaq_f32(vfmaq_f32(vfmaq_f32(vm23, vm20, vx0), vm21, vy0), vm22, vz0);
        float32x4_t rz1 = vfmaq_f32(vfmaq_f32(vfmaq_f32(vm23, vm20, vx1), vm21, vy1), vm22, vz1);

        vst1q_f32(dx + i, rx0); vst1q_f32(dx + i + 4, rx1);
        vst1q_f32(dy + i, ry0); vst1q_f32(dy + i + 4, ry1);
        vst1q_f32(dz + i, rz0); vst1q_f32(dz + i + 4, rz1);
    }

    for (std::size_t i = simd8_end; i < simd4_end; i += 4) {
        float32x4_t vx = vld1q_f32(sx + i);
        float32x4_t vy = vld1q_f32(sy + i);
        float32x4_t vz = vld1q_f32(sz + i);
        vst1q_f32(dx + i, vfmaq_f32(vfmaq_f32(vfmaq_f32(vm03, vm00, vx), vm01, vy), vm02, vz));
        vst1q_f32(dy + i, vfmaq_f32(vfmaq_f32(vfmaq_f32(vm13, vm10, vx), vm11, vy), vm12, vz));
        vst1q_f32(dz + i, vfmaq_f32(vfmaq_f32(vfmaq_f32(vm23, vm20, vx), vm21, vy), vm22, vz));
    }

    for (std::size_t i = simd4_end; i < count; ++i) {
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

AABB neon_compute_aabb(const float* x, const float* y, const float* z, std::size_t count) {
    AABB box;
    if (count == 0) return box;

#if defined(__ARM_NEON) || defined(__aarch64__)
    const std::size_t simd_end = count & ~std::size_t(3);
    if (simd_end > 0) {
        float32x4_t minx = vdupq_n_f32(std::numeric_limits<float>::max());
        float32x4_t miny = minx, minz = minx;
        float32x4_t maxx = vdupq_n_f32(std::numeric_limits<float>::lowest());
        float32x4_t maxy = maxx, maxz = maxx;

        for (std::size_t i = 0; i < simd_end; i += 4) {
            float32x4_t vx = vld1q_f32(x + i);
            float32x4_t vy = vld1q_f32(y + i);
            float32x4_t vz = vld1q_f32(z + i);
            minx = vminq_f32(minx, vx);
            miny = vminq_f32(miny, vy);
            minz = vminq_f32(minz, vz);
            maxx = vmaxq_f32(maxx, vx);
            maxy = vmaxq_f32(maxy, vy);
            maxz = vmaxq_f32(maxz, vz);
        }
        // Single-instruction ARMv8 horizontal vector min/max
        box.min_pt = {vminvq_f32(minx), vminvq_f32(miny), vminvq_f32(minz)};
        box.max_pt = {vmaxvq_f32(maxx), vmaxvq_f32(maxy), vmaxvq_f32(maxz)};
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

SimdMeshMetrics neon_compute_face_normals_and_metrics(
    const float* vx, const float* vy, const float* vz,
    const uint32_t* i0, const uint32_t* i1, const uint32_t* i2,
    std::size_t tri_count,
    float* out_nx, float* out_ny, float* out_nz)
{
    SimdMeshMetrics metrics;
    if (tri_count == 0) return metrics;

    double total_area = 0.0;
    double total_vol6 = 0.0;
    std::size_t total_degen = 0;

#if defined(__ARM_NEON) || defined(__aarch64__)
    const std::size_t simd_end = tri_count & ~std::size_t(3);
    const float32x4_t eps_sq = vdupq_n_f32(1e-20f);
    const float32x4_t half   = vdupq_n_f32(0.5f);
    const float32x4_t zero   = vdupq_n_f32(0.0f);
    const float32x4_t one    = vdupq_n_f32(1.0f);

    #ifdef SANDYR6_HAS_OPENMP
    #pragma omp parallel for reduction(+:total_area, total_vol6, total_degen) schedule(static) if(simd_end >= 4096)
    #endif
    for (std::size_t t = 0; t < simd_end; t += 4) {
        alignas(16) float a0x[4], a0y[4], a0z[4];
        alignas(16) float a1x[4], a1y[4], a1z[4];
        alignas(16) float a2x[4], a2y[4], a2z[4];
        for (int k = 0; k < 4; ++k) {
            uint32_t p0 = i0[t + k], p1 = i1[t + k], p2 = i2[t + k];
            a0x[k] = vx[p0]; a0y[k] = vy[p0]; a0z[k] = vz[p0];
            a1x[k] = vx[p1]; a1y[k] = vy[p1]; a1z[k] = vz[p1];
            a2x[k] = vx[p2]; a2y[k] = vy[p2]; a2z[k] = vz[p2];
        }

        float32x4_t v0x = vld1q_f32(a0x), v0y = vld1q_f32(a0y), v0z = vld1q_f32(a0z);
        float32x4_t e1x = vsubq_f32(vld1q_f32(a1x), v0x);
        float32x4_t e1y = vsubq_f32(vld1q_f32(a1y), v0y);
        float32x4_t e1z = vsubq_f32(vld1q_f32(a1z), v0z);
        float32x4_t e2x = vsubq_f32(vld1q_f32(a2x), v0x);
        float32x4_t e2y = vsubq_f32(vld1q_f32(a2y), v0y);
        float32x4_t e2z = vsubq_f32(vld1q_f32(a2z), v0z);

        // Cross product with NEON fused multiply-subtract (vfmsq_f32)
        float32x4_t nx = vfmsq_f32(vmulq_f32(e1y, e2z), e1z, e2y);
        float32x4_t ny = vfmsq_f32(vmulq_f32(e1z, e2x), e1x, e2z);
        float32x4_t nz = vfmsq_f32(vmulq_f32(e1x, e2y), e1y, e2x);

        // Signed volume contribution: v0 . (e1 x e2)
        float32x4_t vol6 = vfmaq_f32(vfmaq_f32(vmulq_f32(v0x, nx), v0y, ny), v0z, nz);
        total_vol6 += static_cast<double>(vaddvq_f32(vol6));

        float32x4_t len_sq = vfmaq_f32(vfmaq_f32(vmulq_f32(nx, nx), ny, ny), nz, nz);
        uint32x4_t valid = vcgtq_f32(len_sq, eps_sq);

        // Count degenerate lanes
        uint32x4_t invalid_ones = vandq_u32(vmvnq_u32(valid), vdupq_n_u32(1u));
        total_degen += static_cast<std::size_t>(vaddvq_u32(invalid_ones));

        float32x4_t safe_len_sq = vbslq_f32(valid, len_sq, one);
        float32x4_t len = vsqrtq_f32(safe_len_sq);
        float32x4_t area = vmulq_f32(half, vbslq_f32(valid, len, zero));
        total_area += static_cast<double>(vaddvq_f32(area));

        if (out_nx && out_ny && out_nz) {
            float32x4_t inv_len = vdivq_f32(one, len);
            vst1q_f32(out_nx + t, vbslq_f32(valid, vmulq_f32(nx, inv_len), zero));
            vst1q_f32(out_ny + t, vbslq_f32(valid, vmulq_f32(ny, inv_len), zero));
            vst1q_f32(out_nz + t, vbslq_f32(valid, vmulq_f32(nz, inv_len), one));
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
                out_nx[t] = n.x * inv; out_ny[t] = n.y * inv; out_nz[t] = n.z * inv;
            }
        } else {
            ++total_degen;
            if (out_nx && out_ny && out_nz) {
                out_nx[t] = 0.0f; out_ny[t] = 0.0f; out_nz[t] = 1.0f;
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
                out_nx[t] = n.x * inv; out_ny[t] = n.y * inv; out_nz[t] = n.z * inv;
            }
        } else {
            ++total_degen;
            if (out_nx && out_ny && out_nz) {
                out_nx[t] = 0.0f; out_ny[t] = 0.0f; out_nz[t] = 1.0f;
            }
        }
    }
#endif

    metrics.surface_area_mm2 = total_area;
    metrics.signed_volume_mm3 = total_vol6 / 6.0;
    metrics.degenerate_triangles = total_degen;
    return metrics;
}

RaycastHit neon_raycast_mesh(
    const float* vx, const float* vy, const float* vz,
    const uint32_t* i0, const uint32_t* i1, const uint32_t* i2,
    std::size_t tri_count,
    const Ray& ray,
    float max_t)
{
    RaycastHit best;
    best.t = max_t;
    if (tri_count == 0) return best;

#if defined(__ARM_NEON) || defined(__aarch64__)
    const std::size_t simd_end = tri_count & ~std::size_t(3);
    const float32x4_t orig_x = vdupq_n_f32(ray.origin.x);
    const float32x4_t orig_y = vdupq_n_f32(ray.origin.y);
    const float32x4_t orig_z = vdupq_n_f32(ray.origin.z);
    const float32x4_t dir_x  = vdupq_n_f32(ray.dir.x);
    const float32x4_t dir_y  = vdupq_n_f32(ray.dir.y);
    const float32x4_t dir_z  = vdupq_n_f32(ray.dir.z);
    const float32x4_t eps    = vdupq_n_f32(1e-7f);
    const float32x4_t bmin   = vdupq_n_f32(-1e-5f);
    const float32x4_t bmax   = vdupq_n_f32(1.0f + 1e-5f);
    const float32x4_t one    = vdupq_n_f32(1.0f);

    for (std::size_t t = 0; t < simd_end; t += 4) {
        alignas(16) float a0x[4], a0y[4], a0z[4];
        alignas(16) float a1x[4], a1y[4], a1z[4];
        alignas(16) float a2x[4], a2y[4], a2z[4];
        for (int k = 0; k < 4; ++k) {
            uint32_t p0 = i0[t + k], p1 = i1[t + k], p2 = i2[t + k];
            a0x[k] = vx[p0]; a0y[k] = vy[p0]; a0z[k] = vz[p0];
            a1x[k] = vx[p1]; a1y[k] = vy[p1]; a1z[k] = vz[p1];
            a2x[k] = vx[p2]; a2y[k] = vy[p2]; a2z[k] = vz[p2];
        }

        float32x4_t v0x = vld1q_f32(a0x), v0y = vld1q_f32(a0y), v0z = vld1q_f32(a0z);
        float32x4_t e1x = vsubq_f32(vld1q_f32(a1x), v0x);
        float32x4_t e1y = vsubq_f32(vld1q_f32(a1y), v0y);
        float32x4_t e1z = vsubq_f32(vld1q_f32(a1z), v0z);
        float32x4_t e2x = vsubq_f32(vld1q_f32(a2x), v0x);
        float32x4_t e2y = vsubq_f32(vld1q_f32(a2y), v0y);
        float32x4_t e2z = vsubq_f32(vld1q_f32(a2z), v0z);

        // h = dir x e2
        float32x4_t hx = vfmsq_f32(vmulq_f32(dir_y, e2z), dir_z, e2y);
        float32x4_t hy = vfmsq_f32(vmulq_f32(dir_z, e2x), dir_x, e2z);
        float32x4_t hz = vfmsq_f32(vmulq_f32(dir_x, e2y), dir_y, e2x);

        float32x4_t det = vfmaq_f32(vfmaq_f32(vmulq_f32(e1x, hx), e1y, hy), e1z, hz);
        uint32x4_t mask = vcgtq_f32(vabsq_f32(det), eps);
        if (vmaxvq_u32(mask) == 0) continue;

        float32x4_t inv_det = vdivq_f32(one, vbslq_f32(mask, det, one));
        float32x4_t sx = vsubq_f32(orig_x, v0x);
        float32x4_t sy = vsubq_f32(orig_y, v0y);
        float32x4_t sz = vsubq_f32(orig_z, v0z);

        float32x4_t u = vmulq_f32(vfmaq_f32(vfmaq_f32(vmulq_f32(sx, hx), sy, hy), sz, hz), inv_det);
        mask = vandq_u32(mask, vandq_u32(vcgeq_f32(u, bmin), vcleq_f32(u, bmax)));
        if (vmaxvq_u32(mask) == 0) continue;

        float32x4_t qx = vfmsq_f32(vmulq_f32(sy, e1z), sz, e1y);
        float32x4_t qy = vfmsq_f32(vmulq_f32(sz, e1x), sx, e1z);
        float32x4_t qz = vfmsq_f32(vmulq_f32(sx, e1y), sy, e1x);

        float32x4_t v = vmulq_f32(vfmaq_f32(vfmaq_f32(vmulq_f32(dir_x, qx), dir_y, qy), dir_z, qz), inv_det);
        mask = vandq_u32(mask, vandq_u32(vcgeq_f32(v, bmin), vcleq_f32(vaddq_f32(u, v), bmax)));
        if (vmaxvq_u32(mask) == 0) continue;

        float32x4_t th = vmulq_f32(vfmaq_f32(vfmaq_f32(vmulq_f32(e2x, qx), e2y, qy), e2z, qz), inv_det);
        mask = vandq_u32(mask, vandq_u32(vcgtq_f32(th, eps), vcltq_f32(th, vdupq_n_f32(best.t))));
        if (vmaxvq_u32(mask) != 0) {
            alignas(16) float t_arr[4];
            alignas(16) uint32_t m_arr[4];
            vst1q_f32(t_arr, th);
            vst1q_u32(m_arr, mask);
            for (int k = 0; k < 4; ++k) {
                if (m_arr[k] && t_arr[k] < best.t) {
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
        Vec3 e1 = v1 - v0, e2 = v2 - v0;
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
            best.hit = true; best.t = th;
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
        Vec3 e1 = v1 - v0, e2 = v2 - v0;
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
            best.hit = true; best.t = th;
            best.triangle_index = static_cast<uint32_t>(t);
            best.point = ray.origin + ray.dir * th;
            best.normal = e1.cross(e2).normalized();
        }
    }
#endif
    return best;
}

void neon_taper_vertices(float* x, float* y, float* z, std::size_t count,
                         int axis, float min_coord, float max_coord, float factor)
{
    float span = max_coord - min_coord;
    if (count == 0 || std::fabs(span) < 1e-6f) return;

    float* primary = (axis == 0) ? x : (axis == 1 ? y : z);
    float* sec_a   = (axis == 0) ? y : x;
    float* sec_b   = (axis == 2) ? y : z;
    float inv_span = 1.0f / span;

#if defined(__ARM_NEON) || defined(__aarch64__)
    const std::size_t simd_end = count & ~std::size_t(3);
    const float32x4_t vmin = vdupq_n_f32(min_coord);
    const float32x4_t vinv = vdupq_n_f32(inv_span);
    const float32x4_t vfac = vdupq_n_f32(factor);
    const float32x4_t vone = vdupq_n_f32(1.0f);
    const float32x4_t vlo  = vdupq_n_f32(0.05f);

    for (std::size_t i = 0; i < simd_end; i += 4) {
        float32x4_t t = vmulq_f32(vsubq_f32(vld1q_f32(primary + i), vmin), vinv);
        float32x4_t s = vmaxq_f32(vlo, vfmaq_f32(vone, vfac, t));
        vst1q_f32(sec_a + i, vmulq_f32(vld1q_f32(sec_a + i), s));
        vst1q_f32(sec_b + i, vmulq_f32(vld1q_f32(sec_b + i), s));
    }
    for (std::size_t i = simd_end; i < count; ++i) {
        float t = (primary[i] - min_coord) * inv_span;
        float s = std::max(0.05f, 1.0f + factor * t);
        sec_a[i] *= s; sec_b[i] *= s;
    }
#else
    for (std::size_t i = 0; i < count; ++i) {
        float t = (primary[i] - min_coord) * inv_span;
        float s = std::max(0.05f, 1.0f + factor * t);
        sec_a[i] *= s; sec_b[i] *= s;
    }
#endif
}

void neon_offset_along_normals(float* x, float* y, float* z,
                               const float* nx, const float* ny, const float* nz,
                               std::size_t count, float distance)
{
    if (count == 0) return;
#if defined(__ARM_NEON) || defined(__aarch64__)
    const std::size_t simd_end = count & ~std::size_t(3);
    const float32x4_t vd = vdupq_n_f32(distance);
    for (std::size_t i = 0; i < simd_end; i += 4) {
        vst1q_f32(x + i, vfmaq_f32(vld1q_f32(x + i), vld1q_f32(nx + i), vd));
        vst1q_f32(y + i, vfmaq_f32(vld1q_f32(y + i), vld1q_f32(ny + i), vd));
        vst1q_f32(z + i, vfmaq_f32(vld1q_f32(z + i), vld1q_f32(nz + i), vd));
    }
    for (std::size_t i = simd_end; i < count; ++i) {
        x[i] += nx[i] * distance; y[i] += ny[i] * distance; z[i] += nz[i] * distance;
    }
#else
    for (std::size_t i = 0; i < count; ++i) {
        x[i] += nx[i] * distance; y[i] += ny[i] * distance; z[i] += nz[i] * distance;
    }
#endif
}

void neon_lerp_vertices(float* x, float* y, float* z,
                        const float* tx, const float* ty, const float* tz,
                        std::size_t count, float lambda)
{
    if (count == 0) return;
    const float inv = 1.0f - lambda;
#if defined(__ARM_NEON) || defined(__aarch64__)
    const std::size_t simd_end = count & ~std::size_t(3);
    const float32x4_t vl = vdupq_n_f32(lambda);
    const float32x4_t vi = vdupq_n_f32(inv);
    for (std::size_t i = 0; i < simd_end; i += 4) {
        vst1q_f32(x + i, vfmaq_f32(vmulq_f32(vld1q_f32(x + i), vi), vld1q_f32(tx + i), vl));
        vst1q_f32(y + i, vfmaq_f32(vmulq_f32(vld1q_f32(y + i), vi), vld1q_f32(ty + i), vl));
        vst1q_f32(z + i, vfmaq_f32(vmulq_f32(vld1q_f32(z + i), vi), vld1q_f32(tz + i), vl));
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

void neon_eval_jacobs_exposure_curve(const float* cure_depths_mm,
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

#if defined(__ARM_NEON) || defined(__aarch64__)
    const std::size_t simd_end = count & ~std::size_t(3);
    const float32x4_t vbase  = vdupq_n_f32(base_s);
    const float32x4_t vscale = vdupq_n_f32(inv_dp * 1.4426950408889634f);
    const float32x4_t vymin  = vdupq_n_f32(-20.0f);
    const float32x4_t vymax  = vdupq_n_f32(16.0f);
    const float32x4_t vc6    = vdupq_n_f32(0.0001540353f);
    const float32x4_t vc5    = vdupq_n_f32(0.0013333558f);
    const float32x4_t vc4    = vdupq_n_f32(0.0096181291f);
    const float32x4_t vc3    = vdupq_n_f32(0.0555041087f);
    const float32x4_t vc2    = vdupq_n_f32(0.2402265070f);
    const float32x4_t vc1    = vdupq_n_f32(0.6931471806f);
    const float32x4_t vc0    = vdupq_n_f32(1.0f);
    const int32x4_t   vbias  = vdupq_n_s32(127);

    for (std::size_t i = 0; i < simd_end; i += 4) {
        float32x4_t cd = vld1q_f32(cure_depths_mm + i);
        float32x4_t y  = vminq_f32(vymax, vmaxq_f32(vymin, vmulq_f32(cd, vscale)));
        float32x4_t kf = vrndmq_f32(y);
        float32x4_t f  = vsubq_f32(y, kf);

        float32x4_t p = vfmaq_f32(vc5, vc6, f);
        p = vfmaq_f32(vc4, p, f);
        p = vfmaq_f32(vc3, p, f);
        p = vfmaq_f32(vc2, p, f);
        p = vfmaq_f32(vc1, p, f);
        p = vfmaq_f32(vc0, p, f);

        int32x4_t ki = vcvtq_s32_f32(kf);
        float32x4_t pow2k = vreinterpretq_f32_s32(vshlq_n_s32(vaddq_s32(ki, vbias), 23));
        vst1q_f32(out_exposure_s + i, vmulq_f32(vbase, vmulq_f32(pow2k, p)));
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

void neon_eval_support_thickness_curve(const float* temps_c,
                                       float* out_tip_diam_mm,
                                       float* out_peel_mult,
                                       std::size_t count,
                                       float ref_temp_c,
                                       float viscosity_beta,
                                       float base_tip_mm,
                                       float film_and_model_factor)
{
    if (count == 0 || !temps_c || !out_tip_diam_mm || !out_peel_mult) return;
    const float safe_beta = std::clamp(viscosity_beta, 0.01f, 0.25f);
    const float safe_base = std::max(0.10f, base_tip_mm);
    const float safe_load = std::max(0.10f, film_and_model_factor);

#if defined(__aarch64__)
    const std::size_t simd_end = count & ~std::size_t(3);
    const float32x4_t vref    = vdupq_n_f32(ref_temp_c);
    const float32x4_t vdt_min = vdupq_n_f32(-6.0f);
    const float32x4_t vdt_max = vdupq_n_f32(18.0f);
    const float32x4_t vbeta2  = vdupq_n_f32(safe_beta * 1.4426950408889634f);
    const float32x4_t vcold_t = vdupq_n_f32(22.0f);
    const float32x4_t vzero   = vdupq_n_f32(0.0f);
    const float32x4_t vone    = vdupq_n_f32(1.0f);
    const float32x4_t vg_slp  = vdupq_n_f32(0.015f);
    const float32x4_t vg_min  = vdupq_n_f32(0.68f);
    const float32x4_t vload_f = vdupq_n_f32(safe_load);
    const float32x4_t vbase_d = vdupq_n_f32(safe_base);

    const float32x4_t vc6 = vdupq_n_f32(0.0001540353f);
    const float32x4_t vc5 = vdupq_n_f32(0.0013333558f);
    const float32x4_t vc4 = vdupq_n_f32(0.0096181291f);
    const float32x4_t vc3 = vdupq_n_f32(0.0555041087f);
    const float32x4_t vc2 = vdupq_n_f32(0.2402265070f);
    const float32x4_t vc1 = vdupq_n_f32(0.6931471806f);
    const int32x4_t vbias = vdupq_n_s32(127);

    for (std::size_t i = 0; i < simd_end; i += 4) {
        float32x4_t t  = vld1q_f32(temps_c + i);
        float32x4_t dt = vminq_f32(vdt_max, vmaxq_f32(vdt_min, vsubq_f32(vref, t)));
        float32x4_t y  = vmulq_f32(dt, vbeta2);
        float32x4_t kf = vrndmq_f32(y);
        float32x4_t f  = vsubq_f32(y, kf);

        float32x4_t p = vfmaq_f32(vc5, vc6, f);
        p = vfmaq_f32(vc4, p, f);
        p = vfmaq_f32(vc3, p, f);
        p = vfmaq_f32(vc2, p, f);
        p = vfmaq_f32(vc1, p, f);
        p = vfmaq_f32(vone, p, f);

        int32x4_t ki = vcvtq_s32_f32(kf);
        float32x4_t pow2k = vreinterpretq_f32_s32(vshlq_n_s32(vaddq_s32(ki, vbias), 23));
        float32x4_t visc = vmulq_f32(pow2k, p);

        float32x4_t cold_dt = vmaxq_f32(vzero, vsubq_f32(vcold_t, t));
        float32x4_t green_fac = vmaxq_f32(vg_min, vsubq_f32(vone, vmulq_f32(cold_dt, vg_slp)));

        float32x4_t load_mult = vmulq_f32(vdivq_f32(visc, green_fac), vload_f);
        float32x4_t tip_d = vmulq_f32(vbase_d, vsqrtq_f32(load_mult));

        vst1q_f32(out_peel_mult + i, load_mult);
        vst1q_f32(out_tip_diam_mm + i, tip_d);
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

void neon_eval_structural_load_curve(const float* thicknesses_mm,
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
        case 1: {
            float tc = std::min(t, half_d);
            float di = std::max(0.0f, safe_d - 2.0f * tc);
            float di2 = di * di;
            float di4 = di2 * di2;
            float fb = k_quad * (d4 - di4);
            ult_n = (k_lin > 0.0f) ? std::min(fb, k_lin * (d2 - di2)) : fb;
            break;
        }
        case 2: {
            float t2 = t * t;
            float t3 = t2 * t;
            float t4 = t2 * t2;
            ult_n = k_quad * t3;
            if (k_lin > 0.0f)  ult_n = std::min(ult_n, k_lin * t2);
            if (k_buck > 0.0f) ult_n = std::min(ult_n, k_buck * t4);
            break;
        }
        case 3: {
            float tc = std::min(t, half_d);
            float fb = k_quad * tc * tc;
            ult_n = (k_lin > 0.0f) ? std::min(fb, k_lin * tc) : fb;
            break;
        }
        case 4: {
            float tc = std::min(t, half_d * 0.95f);
            float dm = std::max(tc, safe_d - tc);
            float fr = (k_quad * tc * tc * tc) / dm;
            ult_n = (k_lin > 0.0f) ? std::min(fr, k_lin * tc * tc) : fr;
            break;
        }
        default: {
            float fb = k_quad * t * t;
            ult_n = (k_lin > 0.0f) ? std::min(fb, k_lin * t) : fb;
            break;
        }
        }
        return std::max(0.0f, ult_n * inv_sf);
    };

#if defined(__aarch64__)
    const std::size_t simd_end = count & ~std::size_t(3);
    const float32x4_t vmin_t  = vdupq_n_f32(0.05f);
    const float32x4_t vzero   = vdupq_n_f32(0.0f);
    const float32x4_t vtwo    = vdupq_n_f32(2.0f);
    const float32x4_t vd      = vdupq_n_f32(safe_d);
    const float32x4_t vhalf_d = vdupq_n_f32(half_d);
    const float32x4_t vd2     = vdupq_n_f32(d2);
    const float32x4_t vd4     = vdupq_n_f32(d4);
    const float32x4_t vkq     = vdupq_n_f32(k_quad);
    const float32x4_t vkl     = vdupq_n_f32(k_lin);
    const float32x4_t vkb     = vdupq_n_f32(k_buck);
    const float32x4_t visf    = vdupq_n_f32(inv_sf);
    const float32x4_t vinvg   = vdupq_n_f32(kInvG);

    for (std::size_t i = 0; i < simd_end; i += 4) {
        float32x4_t t = vmaxq_f32(vmin_t, vld1q_f32(thicknesses_mm + i));
        float32x4_t ult = vzero;
        if (curve_kind == 1) {
            float32x4_t tc  = vminq_f32(t, vhalf_d);
            float32x4_t di  = vmaxq_f32(vzero, vsubq_f32(vd, vmulq_f32(vtwo, tc)));
            float32x4_t di2 = vmulq_f32(di, di);
            float32x4_t di4 = vmulq_f32(di2, di2);
            float32x4_t fb  = vmulq_f32(vkq, vsubq_f32(vd4, di4));
            ult = (k_lin > 0.0f) ? vminq_f32(fb, vmulq_f32(vkl, vsubq_f32(vd2, di2))) : fb;
        } else if (curve_kind == 2) {
            float32x4_t t2 = vmulq_f32(t, t);
            float32x4_t t3 = vmulq_f32(t2, t);
            float32x4_t t4 = vmulq_f32(t2, t2);
            ult = vmulq_f32(vkq, t3);
            if (k_lin > 0.0f)  ult = vminq_f32(ult, vmulq_f32(vkl, t2));
            if (k_buck > 0.0f) ult = vminq_f32(ult, vmulq_f32(vkb, t4));
        } else if (curve_kind == 3) {
            float32x4_t tc = vminq_f32(t, vhalf_d);
            float32x4_t fb = vmulq_f32(vkq, vmulq_f32(tc, tc));
            ult = (k_lin > 0.0f) ? vminq_f32(fb, vmulq_f32(vkl, tc)) : fb;
        } else if (curve_kind == 4) {
            float32x4_t tc  = vminq_f32(t, vdupq_n_f32(half_d * 0.95f));
            float32x4_t dm  = vmaxq_f32(tc, vsubq_f32(vd, tc));
            float32x4_t tc2 = vmulq_f32(tc, tc);
            float32x4_t fr  = vdivq_f32(vmulq_f32(vkq, vmulq_f32(tc2, tc)), dm);
            ult = (k_lin > 0.0f) ? vminq_f32(fr, vmulq_f32(vkl, tc2)) : fr;
        } else {
            float32x4_t fb = vmulq_f32(vkq, vmulq_f32(t, t));
            ult = (k_lin > 0.0f) ? vminq_f32(fb, vmulq_f32(vkl, t)) : fb;
        }
        float32x4_t sn  = vmaxq_f32(vzero, vmulq_f32(ult, visf));
        float32x4_t skg = vmulq_f32(sn, vinvg);
        vst1q_f32(out_safe_newtons + i, sn);
        vst1q_f32(out_safe_kg + i, skg);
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

void neon_eval_post_cure_curve(const float* thicknesses_mm,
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

#if defined(__aarch64__)
    const std::size_t simd_end = count & ~std::size_t(3);
    const float32x4_t vmin_w = vdupq_n_f32(0.25f);
    const float32x4_t vmin_s = vdupq_n_f32(15.0f);
    const float32x4_t vinv3  = vdupq_n_f32(inv_3);
    const float32x4_t vc0    = vdupq_n_f32(c0);
    const float32x4_t vc1    = vdupq_n_f32(c1);
    const float32x4_t vc2    = vdupq_n_f32(c2);
    const float32x4_t vwsat  = vdupq_n_f32(safe_wsat);
    const float32x4_t vunit  = vdupq_n_f32(unit_s);
    const float32x4_t vmw_j  = vdupq_n_f32(mw_to_j);

    for (std::size_t i = 0; i < simd_end; i += 4) {
        float32x4_t w   = vmaxq_f32(vmin_w, vld1q_f32(thicknesses_mm + i));
        float32x4_t sq  = vsqrtq_f32(vmulq_f32(w, vinv3));
        float32x4_t sat = vdivq_f32(w, vaddq_f32(w, vwsat));
        float32x4_t sc  = vfmaq_f32(vfmaq_f32(vc0, vc1, sq), vc2, sat);
        float32x4_t cs  = vmaxq_f32(vmin_s, vmulq_f32(vunit, sc));
        float32x4_t dj  = vmulq_f32(cs, vmw_j);
        vst1q_f32(out_cure_seconds + i, cs);
        vst1q_f32(out_dose_j_cm2 + i, dj);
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
