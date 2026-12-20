#include "core/isa/isa_types.hpp"

#include <algorithm>
#include <cmath>

#ifdef SANDYR6_HAS_OPENMP
#include <omp.h>
#endif

namespace sandyr6::isa_scalar {

void transform_points_copy(const float* sx, const float* sy, const float* sz,
                           float* dx, float* dy, float* dz,
                           std::size_t count, const Mat4& mat)
{
    if (count == 0) return;
    const float m00 = mat.m[0],  m01 = mat.m[4],  m02 = mat.m[8],  m03 = mat.m[12];
    const float m10 = mat.m[1],  m11 = mat.m[5],  m12 = mat.m[9],  m13 = mat.m[13];
    const float m20 = mat.m[2],  m21 = mat.m[6],  m22 = mat.m[10], m23 = mat.m[14];

#ifdef SANDYR6_HAS_OPENMP
#pragma omp parallel for schedule(static) if(count >= 16384)
#endif
    for (std::size_t i = 0; i < count; ++i) {
        const float vx = sx[i], vy = sy[i], vz = sz[i];
        dx[i] = m00 * vx + m01 * vy + m02 * vz + m03;
        dy[i] = m10 * vx + m11 * vy + m12 * vz + m13;
        dz[i] = m20 * vx + m21 * vy + m22 * vz + m23;
    }
}

AABB compute_aabb(const float* x, const float* y, const float* z, std::size_t count) {
    AABB box;
    for (std::size_t i = 0; i < count; ++i) {
        box.expand({x[i], y[i], z[i]});
    }
    return box;
}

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

#ifdef SANDYR6_HAS_OPENMP
#pragma omp parallel for reduction(+:total_area, total_vol6, total_degen) schedule(static) if(tri_count >= 4096)
#endif
    for (std::size_t t = 0; t < tri_count; ++t) {
        const Vec3 v0{vx[i0[t]], vy[i0[t]], vz[i0[t]]};
        const Vec3 v1{vx[i1[t]], vy[i1[t]], vz[i1[t]]};
        const Vec3 v2{vx[i2[t]], vy[i2[t]], vz[i2[t]]};
        const Vec3 n = (v1 - v0).cross(v2 - v0);
        total_vol6 += static_cast<double>(v0.dot(n));
        const float len_sq = n.length_sq();
        if (len_sq > 1e-20f) {
            const float len = std::sqrt(len_sq);
            total_area += 0.5 * static_cast<double>(len);
            if (out_nx && out_ny && out_nz) {
                const float inv = 1.0f / len;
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

    metrics.surface_area_mm2 = total_area;
    metrics.signed_volume_mm3 = total_vol6 / 6.0;
    metrics.degenerate_triangles = total_degen;
    return metrics;
}

RaycastHit raycast_mesh(
    const float* vx, const float* vy, const float* vz,
    const uint32_t* i0, const uint32_t* i1, const uint32_t* i2,
    std::size_t tri_count, const Ray& ray, float max_t)
{
    RaycastHit best;
    best.t = max_t;
    for (std::size_t t = 0; t < tri_count; ++t) {
        const Vec3 v0{vx[i0[t]], vy[i0[t]], vz[i0[t]]};
        const Vec3 v1{vx[i1[t]], vy[i1[t]], vz[i1[t]]};
        const Vec3 v2{vx[i2[t]], vy[i2[t]], vz[i2[t]]};
        const Vec3 e1 = v1 - v0;
        const Vec3 e2 = v2 - v0;
        const Vec3 h = ray.dir.cross(e2);
        const float det = e1.dot(h);
        if (std::fabs(det) < 1e-7f) continue;
        const float inv_det = 1.0f / det;
        const Vec3 s = ray.origin - v0;
        const float u = s.dot(h) * inv_det;
        if (u < -1e-5f || u > 1.0f + 1e-5f) continue;
        const Vec3 q = s.cross(e1);
        const float v = ray.dir.dot(q) * inv_det;
        if (v < -1e-5f || u + v > 1.0f + 1e-5f) continue;
        const float th = e2.dot(q) * inv_det;
        if (th > 1e-7f && th < best.t) {
            best.hit = true;
            best.t = th;
            best.triangle_index = static_cast<uint32_t>(t);
            best.point = ray.origin + ray.dir * th;
            best.normal = e1.cross(e2).normalized();
        }
    }
    return best;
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
    for (std::size_t i = 0; i < count; ++i) {
        const float t = (primary[i] - min_coord) * inv_span;
        const float s = std::max(0.05f, 1.0f + factor * t);
        sec_a[i] *= s;
        sec_b[i] *= s;
    }
}

void offset_along_normals(float* x, float* y, float* z,
                          const float* nx, const float* ny, const float* nz,
                          std::size_t count, float distance)
{
    for (std::size_t i = 0; i < count; ++i) {
        x[i] += nx[i] * distance;
        y[i] += ny[i] * distance;
        z[i] += nz[i] * distance;
    }
}

void lerp_vertices(float* x, float* y, float* z,
                   const float* tx, const float* ty, const float* tz,
                   std::size_t count, float lambda)
{
    const float inv = 1.0f - lambda;
    for (std::size_t i = 0; i < count; ++i) {
        x[i] = x[i] * inv + tx[i] * lambda;
        y[i] = y[i] * inv + ty[i] * lambda;
        z[i] = z[i] * inv + tz[i] * lambda;
    }
}

} // namespace sandyr6::isa_scalar
