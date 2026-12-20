#include "core/avx_math.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace sandyr6 {

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
} // namespace

Mat4 Mat4::identity() { return Mat4{}; }

Mat4 Mat4::translation(const Vec3& t) {
    Mat4 r; r.m[12] = t.x; r.m[13] = t.y; r.m[14] = t.z; return r;
}

Mat4 Mat4::scale(const Vec3& s) {
    Mat4 r; r.m[0] = s.x; r.m[5] = s.y; r.m[10] = s.z; return r;
}

Mat4 Mat4::rotation_x(float radians) {
    Mat4 r; float c = std::cos(radians), s = std::sin(radians);
    r.m[5] = c; r.m[9] = -s; r.m[6] = s; r.m[10] = c; return r;
}

Mat4 Mat4::rotation_y(float radians) {
    Mat4 r; float c = std::cos(radians), s = std::sin(radians);
    r.m[0] = c; r.m[8] = s; r.m[2] = -s; r.m[10] = c; return r;
}

Mat4 Mat4::rotation_z(float radians) {
    Mat4 r; float c = std::cos(radians), s = std::sin(radians);
    r.m[0] = c; r.m[4] = -s; r.m[1] = s; r.m[5] = c; return r;
}

Mat4 Mat4::from_trs(const Vec3& pos, const Vec3& euler_deg, const Vec3& scl) {
    return translation(pos) * rotation_z(euler_deg.z * kDegToRad) *
           rotation_y(euler_deg.y * kDegToRad) * rotation_x(euler_deg.x * kDegToRad) * scale(scl);
}

Mat4 Mat4::perspective(float fov_y_rad, float aspect, float z_near, float z_far) {
    Mat4 r{}; std::memset(r.m, 0, sizeof(r.m));
    float f = 1.0f / std::tan(fov_y_rad * 0.5f);
    r.m[0] = f / std::max(aspect, 1e-4f); r.m[5] = f;
    r.m[10] = (z_far + z_near) / (z_near - z_far); r.m[11] = -1.0f;
    r.m[14] = (2.0f * z_far * z_near) / (z_near - z_far);
    return r;
}

Mat4 Mat4::ortho(float left, float right, float bottom, float top, float z_near, float z_far) {
    Mat4 r{}; std::memset(r.m, 0, sizeof(r.m));
    r.m[0] = 2.0f / (right - left); r.m[5] = 2.0f / (top - bottom);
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
    for (int c = 0; c < 4; ++c) {
        for (int row = 0; row < 4; ++row) {
            r.m[c * 4 + row] = m[0 * 4 + row] * rhs.m[c * 4 + 0] +
                               m[1 * 4 + row] * rhs.m[c * 4 + 1] +
                               m[2 * 4 + row] * rhs.m[c * 4 + 2] +
                               m[3 * 4 + row] * rhs.m[c * 4 + 3];
        }
    }
    return r;
}

Vec3 Mat4::transform_point(const Vec3& p) const {
    float x = m[0] * p.x + m[4] * p.y + m[8]  * p.z + m[12];
    float y = m[1] * p.x + m[5] * p.y + m[9]  * p.z + m[13];
    float z = m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14];
    float w = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
    if (std::fabs(w) > 1e-12f && std::fabs(w - 1.0f) > 1e-6f) return {x / w, y / w, z / w};
    return {x, y, z};
}

Vec3 Mat4::transform_dir(const Vec3& d) const {
    return {m[0] * d.x + m[4] * d.y + m[8]  * d.z,
            m[1] * d.x + m[5] * d.y + m[9]  * d.z,
            m[2] * d.x + m[6] * d.y + m[10] * d.z};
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
           m[8] * (m[1] * m[6]  - m[5] * m[2]);
}

Mat4 Mat4::inverted(bool* ok) const {
    float inv[16];
    inv[0]  =  m[5]*m[10]*m[15] - m[5]*m[11]*m[14] - m[9]*m[6]*m[15] + m[9]*m[7]*m[14] + m[13]*m[6]*m[11] - m[13]*m[7]*m[10];
    inv[4]  = -m[4]*m[10]*m[15] + m[4]*m[11]*m[14] + m[8]*m[6]*m[15] - m[8]*m[7]*m[14] - m[12]*m[6]*m[11] + m[12]*m[7]*m[10];
    inv[8]  =  m[4]*m[9] *m[15] - m[4]*m[11]*m[13] - m[8]*m[5]*m[15] + m[8]*m[7]*m[13] + m[12]*m[5]*m[11] - m[12]*m[7]*m[9];
    inv[12] = -m[4]*m[9] *m[14] + m[4]*m[10]*m[13] + m[8]*m[5]*m[14] - m[8]*m[6]*m[13] - m[12]*m[5]*m[10] + m[12]*m[6]*m[9];
    inv[1]  = -m[1]*m[10]*m[15] + m[1]*m[11]*m[14] + m[9]*m[2]*m[15] - m[9]*m[3]*m[14] - m[13]*m[2]*m[11] + m[13]*m[3]*m[10];
    inv[5]  =  m[0]*m[10]*m[15] - m[0]*m[11]*m[14] - m[8]*m[2]*m[15] + m[8]*m[3]*m[14] + m[12]*m[2]*m[11] - m[12]*m[3]*m[10];
    inv[9]  = -m[0]*m[9] *m[15] + m[0]*m[11]*m[13] + m[8]*m[1]*m[15] - m[8]*m[3]*m[13] - m[12]*m[1]*m[11] + m[12]*m[3]*m[9];
    inv[13] =  m[0]*m[9] *m[14] - m[0]*m[10]*m[13] - m[8]*m[1]*m[14] + m[8]*m[2]*m[13] + m[12]*m[1]*m[10] - m[12]*m[2]*m[9];
    inv[2]  =  m[1]*m[6] *m[15] - m[1]*m[7] *m[14] - m[5]*m[2]*m[15] + m[5]*m[3]*m[14] + m[13]*m[2]*m[7]  - m[13]*m[3]*m[6];
    inv[6]  = -m[0]*m[6] *m[15] + m[0]*m[7] *m[14] + m[4]*m[2]*m[15] - m[4]*m[3]*m[14] - m[12]*m[2]*m[7]  + m[12]*m[3]*m[6];
    inv[10] =  m[0]*m[5] *m[15] - m[0]*m[7] *m[13] - m[4]*m[1]*m[15] + m[4]*m[3]*m[13] + m[12]*m[1]*m[7]  - m[12]*m[3]*m[5];
    inv[14] = -m[0]*m[5] *m[14] + m[0]*m[6] *m[13] + m[4]*m[1]*m[14] - m[4]*m[2]*m[13] - m[12]*m[1]*m[6]  + m[12]*m[2]*m[5];
    inv[3]  = -m[1]*m[6] *m[11] + m[1]*m[7] *m[10] + m[5]*m[2]*m[11] - m[5]*m[3]*m[10] - m[9] *m[2]*m[7]  + m[9] *m[3]*m[6];
    inv[7]  =  m[0]*m[6] *m[11] - m[0]*m[7] *m[10] - m[4]*m[2]*m[11] + m[4]*m[3]*m[10] + m[8] *m[2]*m[7]  - m[8] *m[3]*m[6];
    inv[11] = -m[0]*m[5] *m[11] + m[0]*m[7] *m[9]  + m[4]*m[1]*m[11] - m[4]*m[3]*m[9]  - m[8] *m[1]*m[7]  + m[8] *m[3]*m[5];
    inv[15] =  m[0]*m[5] *m[10] - m[0]*m[6] *m[9]  - m[4]*m[1]*m[10] + m[4]*m[2]*m[9]  + m[8] *m[1]*m[6]  - m[8] *m[2]*m[5];

    float det = m[0]*inv[0] + m[1]*inv[4] + m[2]*inv[8] + m[3]*inv[12];
    if (std::fabs(det) < 1e-12f) { if (ok) *ok = false; return identity(); }
    if (ok) *ok = true;
    float inv_det = 1.0f / det;
    Mat4 out;
    for (int i = 0; i < 16; ++i) out.m[i] = inv[i] * inv_det;
    return out;
}

void AABB::expand(const Vec3& p) {
    min_pt.x = std::min(min_pt.x, p.x); max_pt.x = std::max(max_pt.x, p.x);
    min_pt.y = std::min(min_pt.y, p.y); max_pt.y = std::max(max_pt.y, p.y);
    min_pt.z = std::min(min_pt.z, p.z); max_pt.z = std::max(max_pt.z, p.z);
}

void AABB::expand(const AABB& other) {
    if (!other.valid()) return;
    expand(other.min_pt); expand(other.max_pt);
}

bool AABB::intersect_ray(const Vec3& orig, const Vec3& inv_dir, float t_max) const {
    if (!valid()) return false;
    constexpr float kPad = 0.05f;
    float tx1 = (min_pt.x - kPad - orig.x) * inv_dir.x, tx2 = (max_pt.x + kPad - orig.x) * inv_dir.x;
    float tmin = std::min(tx1, tx2), tmax = std::max(tx1, tx2);
    float ty1 = (min_pt.y - kPad - orig.y) * inv_dir.y, ty2 = (max_pt.y + kPad - orig.y) * inv_dir.y;
    tmin = std::max(tmin, std::min(ty1, ty2)); tmax = std::min(tmax, std::max(ty1, ty2));
    float tz1 = (min_pt.z - kPad - orig.z) * inv_dir.z, tz2 = (max_pt.z + kPad - orig.z) * inv_dir.z;
    tmin = std::max(tmin, std::min(tz1, tz2)); tmax = std::min(tmax, std::max(tz1, tz2));
    return tmax >= std::max(0.0f, tmin) && tmin <= t_max;
}

} // namespace sandyr6
