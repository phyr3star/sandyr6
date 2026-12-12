#pragma once

// Forwarding header so all reused SandyR6 core modules compile natively on ARMv8.2-A NEON
// without any x86 AVX dependency.

#include "core/neon_math.hpp"

namespace sandyr6 {

inline void avx_transform_points(float* x, float* y, float* z, std::size_t count, const Mat4& mat) {
    neon_transform_points(x, y, z, count, mat);
}

inline void avx_transform_points_copy(const float* sx, const float* sy, const float* sz,
                                      float* dx, float* dy, float* dz,
                                      std::size_t count, const Mat4& mat) {
    neon_transform_points_copy(sx, sy, sz, dx, dy, dz, count, mat);
}

inline AABB avx_compute_aabb(const float* x, const float* y, const float* z, std::size_t count) {
    return neon_compute_aabb(x, y, z, count);
}

inline SimdMeshMetrics avx_compute_face_normals_and_metrics(
    const float* vx, const float* vy, const float* vz,
    const uint32_t* i0, const uint32_t* i1, const uint32_t* i2,
    std::size_t tri_count,
    float* out_nx, float* out_ny, float* out_nz)
{
    return neon_compute_face_normals_and_metrics(vx, vy, vz, i0, i1, i2, tri_count, out_nx, out_ny, out_nz);
}

inline RaycastHit avx_raycast_mesh(
    const float* vx, const float* vy, const float* vz,
    const uint32_t* i0, const uint32_t* i1, const uint32_t* i2,
    std::size_t tri_count,
    const Ray& ray,
    float max_t = std::numeric_limits<float>::max())
{
    return neon_raycast_mesh(vx, vy, vz, i0, i1, i2, tri_count, ray, max_t);
}

inline void avx_taper_vertices(float* x, float* y, float* z, std::size_t count,
                               int axis, float min_coord, float max_coord, float factor) {
    neon_taper_vertices(x, y, z, count, axis, min_coord, max_coord, factor);
}

inline void avx_offset_along_normals(float* x, float* y, float* z,
                                     const float* nx, const float* ny, const float* nz,
                                     std::size_t count, float distance) {
    neon_offset_along_normals(x, y, z, nx, ny, nz, count, distance);
}

inline void avx_lerp_vertices(float* x, float* y, float* z,
                              const float* tx, const float* ty, const float* tz,
                              std::size_t count, float lambda) {
    neon_lerp_vertices(x, y, z, tx, ty, tz, count, lambda);
}

inline void avx_eval_jacobs_exposure_curve(const float* cure_depths_mm,
                                           float* out_exposure_s,
                                           std::size_t count,
                                           float ec_mj_cm2,
                                           float dp_mm,
                                           float uv_mw_cm2) {
    neon_eval_jacobs_exposure_curve(cure_depths_mm, out_exposure_s, count, ec_mj_cm2, dp_mm, uv_mw_cm2);
}

inline void avx_eval_support_thickness_curve(const float* temps_c,
                                             float* out_tip_diam_mm,
                                             float* out_peel_mult,
                                             std::size_t count,
                                             float ref_temp_c,
                                             float viscosity_beta,
                                             float base_tip_mm,
                                             float film_and_model_factor) {
    neon_eval_support_thickness_curve(temps_c, out_tip_diam_mm, out_peel_mult, count,
                                      ref_temp_c, viscosity_beta, base_tip_mm, film_and_model_factor);
}

inline void avx_eval_structural_load_curve(const float* thicknesses_mm,
                                           float* out_safe_newtons,
                                           float* out_safe_kg,
                                           std::size_t count,
                                           int curve_kind,
                                           float param_d,
                                           float k_quad,
                                           float k_lin,
                                           float k_buck,
                                           float inv_safety_factor) {
    neon_eval_structural_load_curve(thicknesses_mm, out_safe_newtons, out_safe_kg, count,
                                    curve_kind, param_d, k_quad, k_lin, k_buck, inv_safety_factor);
}

inline void avx_eval_post_cure_curve(const float* thicknesses_mm,
                                     float* out_cure_seconds,
                                     float* out_dose_j_cm2,
                                     std::size_t count,
                                     float base_cure_s,
                                     float c0,
                                     float c1,
                                     float c2,
                                     float w_sat,
                                     float uv_mw_cm2) {
    neon_eval_post_cure_curve(thicknesses_mm, out_cure_seconds, out_dose_j_cm2, count,
                              base_cure_s, c0, c1, c2, w_sat, uv_mw_cm2);
}

} // namespace sandyr6
