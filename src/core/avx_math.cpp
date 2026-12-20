#include "core/avx_math.hpp"
#include "core/gpu/gpu_compute.hpp"
#include "core/isa/isa_types.hpp"

namespace sandyr6 {

void avx_transform_points(float* x, float* y, float* z, std::size_t count, const Mat4& mat) {
    avx_transform_points_copy(x, y, z, x, y, z, count, mat);
}

void avx_transform_points_copy(const float* sx, const float* sy, const float* sz,
                               float* dx, float* dy, float* dz,
                               std::size_t count, const Mat4& mat) {
    if (GpuComputeEngine::instance().transform_points_copy(sx, sy, sz, dx, dy, dz, count, mat)) return;
    active_isa_kernels().transform_points_copy(sx, sy, sz, dx, dy, dz, count, mat);
}

AABB avx_compute_aabb(const float* x, const float* y, const float* z, std::size_t count) {
    return active_isa_kernels().compute_aabb(x, y, z, count);
}

AvxMeshMetrics avx_compute_face_normals_and_metrics(
    const float* vx, const float* vy, const float* vz,
    const uint32_t* i0, const uint32_t* i1, const uint32_t* i2,
    std::size_t tri_count, float* out_nx, float* out_ny, float* out_nz) {
    return active_isa_kernels().compute_face_normals_and_metrics(
        vx, vy, vz, i0, i1, i2, tri_count, out_nx, out_ny, out_nz);
}

RaycastHit avx_raycast_mesh(
    const float* vx, const float* vy, const float* vz,
    const uint32_t* i0, const uint32_t* i1, const uint32_t* i2,
    std::size_t tri_count, const Ray& ray, float max_t) {
    return active_isa_kernels().raycast_mesh(vx, vy, vz, i0, i1, i2, tri_count, ray, max_t);
}

void avx_taper_vertices(float* x, float* y, float* z, std::size_t count,
                        int axis, float min_coord, float max_coord, float factor) {
    active_isa_kernels().taper_vertices(x, y, z, count, axis, min_coord, max_coord, factor);
}

void avx_offset_along_normals(float* x, float* y, float* z,
                              const float* nx, const float* ny, const float* nz,
                              std::size_t count, float distance) {
    if (GpuComputeEngine::instance().offset_along_normals(x, y, z, nx, ny, nz, count, distance)) return;
    active_isa_kernels().offset_along_normals(x, y, z, nx, ny, nz, count, distance);
}

void avx_lerp_vertices(float* x, float* y, float* z,
                       const float* tx, const float* ty, const float* tz,
                       std::size_t count, float lambda) {
    active_isa_kernels().lerp_vertices(x, y, z, tx, ty, tz, count, lambda);
}

void avx_eval_jacobs_exposure_curve(const float* cd, float* out, std::size_t n,
                                    float ec, float dp, float uv) {
    active_isa_kernels().eval_jacobs_exposure_curve(cd, out, n, ec, dp, uv);
}

void avx_eval_support_thickness_curve(const float* t, float* tip, float* peel, std::size_t n,
                                      float ref_t, float beta, float base_tip, float fac) {
    active_isa_kernels().eval_support_thickness_curve(t, tip, peel, n, ref_t, beta, base_tip, fac);
}

void avx_eval_structural_load_curve(const float* th, float* out_n, float* out_kg, std::size_t n,
                                    int kind, float d, float kq, float kl, float kb, float isf) {
    active_isa_kernels().eval_structural_load_curve(th, out_n, out_kg, n, kind, d, kq, kl, kb, isf);
}

void avx_eval_post_cure_curve(const float* th, float* out_s, float* out_j, std::size_t n,
                              float base_s, float c0, float c1, float c2, float wsat, float uv) {
    active_isa_kernels().eval_post_cure_curve(th, out_s, out_j, n, base_s, c0, c1, c2, wsat, uv);
}

} // namespace sandyr6
