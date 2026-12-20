#include "core/isa/isa_types.hpp"

#include <algorithm>
#include <cmath>

namespace sandyr6::isa_scalar {

void transform_points_copy(const float*, const float*, const float*,
                           float*, float*, float*, std::size_t, const Mat4&);
AABB compute_aabb(const float*, const float*, const float*, std::size_t);
AvxMeshMetrics compute_face_normals_and_metrics(
    const float*, const float*, const float*,
    const uint32_t*, const uint32_t*, const uint32_t*,
    std::size_t, float*, float*, float*);
RaycastHit raycast_mesh(
    const float*, const float*, const float*,
    const uint32_t*, const uint32_t*, const uint32_t*,
    std::size_t, const Ray&, float);
void taper_vertices(float*, float*, float*, std::size_t, int, float, float, float);
void offset_along_normals(float*, float*, float*, const float*, const float*, const float*,
                          std::size_t, float);
void lerp_vertices(float*, float*, float*, const float*, const float*, const float*,
                   std::size_t, float);

void eval_jacobs_exposure_curve(const float* cure_depths_mm, float* out_exposure_s,
                                std::size_t count, float ec_mj_cm2, float dp_mm,
                                float uv_mw_cm2)
{
    if (count == 0 || !cure_depths_mm || !out_exposure_s) return;
    const float base_s = std::max(0.01f, ec_mj_cm2) / std::max(0.1f, uv_mw_cm2);
    const float inv_dp = 1.0f / std::max(0.01f, dp_mm);
    for (std::size_t i = 0; i < count; ++i) {
        const float x = std::clamp(cure_depths_mm[i] * inv_dp, -14.0f, 11.0f);
        out_exposure_s[i] = base_s * std::exp(x);
    }
}

void eval_support_thickness_curve(const float* temps_c, float* out_tip_diam_mm,
                                  float* out_peel_mult, std::size_t count,
                                  float ref_temp_c, float viscosity_beta,
                                  float base_tip_mm, float film_and_model_factor)
{
    if (count == 0 || !temps_c || !out_tip_diam_mm || !out_peel_mult) return;
    const float safe_beta = std::clamp(viscosity_beta, 0.01f, 0.25f);
    const float safe_base = std::max(0.10f, base_tip_mm);
    const float safe_load = std::max(0.10f, film_and_model_factor);
    for (std::size_t i = 0; i < count; ++i) {
        const float dt = std::clamp(ref_temp_c - temps_c[i], -6.0f, 18.0f);
        const float visc = std::exp(safe_beta * dt);
        const float cold_dt = std::max(0.0f, 22.0f - temps_c[i]);
        const float green_fac = std::max(0.68f, 1.0f - 0.015f * cold_dt);
        const float load_mult = (visc / green_fac) * safe_load;
        out_peel_mult[i] = load_mult;
        out_tip_diam_mm[i] = safe_base * std::sqrt(load_mult);
    }
}

void eval_structural_load_curve(const float* thicknesses_mm, float* out_safe_newtons,
                                float* out_safe_kg, std::size_t count, int curve_kind,
                                float param_d, float k_quad, float k_lin, float k_buck,
                                float inv_safety_factor)
{
    if (count == 0 || !thicknesses_mm || !out_safe_newtons || !out_safe_kg) return;
    constexpr float kInvG = 1.0f / 9.80665f;
    const float safe_d = std::max(0.5f, param_d);
    const float half_d = safe_d * 0.5f;
    const float d2 = safe_d * safe_d;
    const float d4 = d2 * d2;
    const float inv_sf = std::max(0.01f, inv_safety_factor);

    for (std::size_t i = 0; i < count; ++i) {
        const float t = std::max(0.05f, thicknesses_mm[i]);
        float ult_n = 0.0f;
        switch (curve_kind) {
        case 1: {
            const float tc = std::min(t, half_d);
            const float di = std::max(0.0f, safe_d - 2.0f * tc);
            const float di2 = di * di;
            const float fb = k_quad * (d4 - di2 * di2);
            ult_n = (k_lin > 0.0f) ? std::min(fb, k_lin * (d2 - di2)) : fb;
            break;
        }
        case 2: {
            const float t2 = t * t;
            ult_n = k_quad * t2 * t;
            if (k_lin > 0.0f)  ult_n = std::min(ult_n, k_lin * t2);
            if (k_buck > 0.0f) ult_n = std::min(ult_n, k_buck * t2 * t2);
            break;
        }
        case 3: {
            const float tc = std::min(t, half_d);
            const float fb = k_quad * tc * tc;
            ult_n = (k_lin > 0.0f) ? std::min(fb, k_lin * tc) : fb;
            break;
        }
        case 4: {
            const float tc = std::min(t, half_d * 0.95f);
            const float dm = std::max(tc, safe_d - tc);
            const float fr = (k_quad * tc * tc * tc) / dm;
            ult_n = (k_lin > 0.0f) ? std::min(fr, k_lin * tc * tc) : fr;
            break;
        }
        default: {
            const float fb = k_quad * t * t;
            ult_n = (k_lin > 0.0f) ? std::min(fb, k_lin * t) : fb;
            break;
        }
        }
        const float sn = std::max(0.0f, ult_n * inv_sf);
        out_safe_newtons[i] = sn;
        out_safe_kg[i] = sn * kInvG;
    }
}

void eval_post_cure_curve(const float* thicknesses_mm, float* out_cure_seconds,
                          float* out_dose_j_cm2, std::size_t count, float base_cure_s,
                          float c0, float c1, float c2, float w_sat, float uv_mw_cm2)
{
    if (count == 0 || !thicknesses_mm || !out_cure_seconds || !out_dose_j_cm2) return;
    const float safe_base = std::max(5.0f, base_cure_s);
    const float safe_wsat = std::max(0.25f, w_sat);
    const float norm_3mm  = std::max(0.1f, c0 + c1 + c2 * (3.0f / (3.0f + safe_wsat)));
    const float unit_s    = safe_base / norm_3mm;
    const float inv_3     = 1.0f / 3.0f;
    const float mw_to_j   = std::max(0.1f, uv_mw_cm2) * 0.001f;

    for (std::size_t i = 0; i < count; ++i) {
        const float w = std::max(0.25f, thicknesses_mm[i]);
        const float scale = c0 + c1 * std::sqrt(w * inv_3) + c2 * (w / (w + safe_wsat));
        const float cure_s = std::max(15.0f, unit_s * scale);
        out_cure_seconds[i] = cure_s;
        out_dose_j_cm2[i]   = cure_s * mw_to_j;
    }
}

} // namespace sandyr6::isa_scalar

namespace sandyr6 {

const IsaKernelTable& get_scalar_kernels() noexcept {
    static const IsaKernelTable kTable = {
        IsaLevel::Scalar,
        &isa_scalar::transform_points_copy,
        &isa_scalar::compute_aabb,
        &isa_scalar::compute_face_normals_and_metrics,
        &isa_scalar::raycast_mesh,
        &isa_scalar::taper_vertices,
        &isa_scalar::offset_along_normals,
        &isa_scalar::lerp_vertices,
        &isa_scalar::eval_jacobs_exposure_curve,
        &isa_scalar::eval_support_thickness_curve,
        &isa_scalar::eval_structural_load_curve,
        &isa_scalar::eval_post_cure_curve,
    };
    return kTable;
}

} // namespace sandyr6
