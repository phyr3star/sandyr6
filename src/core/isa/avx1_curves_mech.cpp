// Strictly Sandy Bridge AVX 1.0 mechanical/post-cure curves + table export (ZERO AVX2, ZERO FMA)
#include "core/isa/isa_types.hpp"

#include <algorithm>
#include <cmath>
#include <immintrin.h>

namespace sandyr6::isa_avx1 {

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
void eval_jacobs_exposure_curve(const float*, float*, std::size_t, float, float, float);
void eval_support_thickness_curve(const float*, float*, float*, std::size_t,
                                  float, float, float, float);

void eval_structural_load_curve(const float* thicknesses_mm, float* out_safe_newtons,
                                float* out_safe_kg, std::size_t count, int curve_kind,
                                float param_d, float k_quad, float k_lin, float k_buck,
                                float inv_safety_factor)
{
    if (count == 0 || !thicknesses_mm || !out_safe_newtons || !out_safe_kg) return;
    constexpr float kInvG = 1.0f / 9.80665f;
    const float safe_d = std::max(0.5f, param_d);
    const float half_d = safe_d * 0.5f;
    const float d2 = safe_d * safe_d, d4 = d2 * d2;
    const float inv_sf = std::max(0.01f, inv_safety_factor);

    const std::size_t simd_end = count & ~std::size_t(7);
    const __m256 vmin_t = _mm256_set1_ps(0.05f), vzero = _mm256_setzero_ps();
    const __m256 vtwo   = _mm256_set1_ps(2.0f),  vd    = _mm256_set1_ps(safe_d);
    const __m256 vhd    = _mm256_set1_ps(half_d), vd2  = _mm256_set1_ps(d2), vd4 = _mm256_set1_ps(d4);
    const __m256 vkq    = _mm256_set1_ps(k_quad), vkl  = _mm256_set1_ps(k_lin), vkb = _mm256_set1_ps(k_buck);
    const __m256 visf   = _mm256_set1_ps(inv_sf), vinvg = _mm256_set1_ps(kInvG);

    for (std::size_t i = 0; i < simd_end; i += 8) {
        __m256 t = _mm256_max_ps(vmin_t, _mm256_loadu_ps(thicknesses_mm + i));
        __m256 ult = vzero;
        if (curve_kind == 1) {
            __m256 tc  = _mm256_min_ps(t, vhd);
            __m256 di  = _mm256_max_ps(vzero, _mm256_sub_ps(vd, _mm256_mul_ps(vtwo, tc)));
            __m256 di2 = _mm256_mul_ps(di, di);
            __m256 fb  = _mm256_mul_ps(vkq, _mm256_sub_ps(vd4, _mm256_mul_ps(di2, di2)));
            ult = (k_lin > 0.0f) ? _mm256_min_ps(fb, _mm256_mul_ps(vkl, _mm256_sub_ps(vd2, di2))) : fb;
        } else if (curve_kind == 2) {
            __m256 t2 = _mm256_mul_ps(t, t);
            ult = _mm256_mul_ps(vkq, _mm256_mul_ps(t2, t));
            if (k_lin > 0.0f)  ult = _mm256_min_ps(ult, _mm256_mul_ps(vkl, t2));
            if (k_buck > 0.0f) ult = _mm256_min_ps(ult, _mm256_mul_ps(vkb, _mm256_mul_ps(t2, t2)));
        } else if (curve_kind == 3) {
            __m256 tc = _mm256_min_ps(t, vhd);
            __m256 fb = _mm256_mul_ps(vkq, _mm256_mul_ps(tc, tc));
            ult = (k_lin > 0.0f) ? _mm256_min_ps(fb, _mm256_mul_ps(vkl, tc)) : fb;
        } else if (curve_kind == 4) {
            __m256 tc  = _mm256_min_ps(t, _mm256_set1_ps(half_d * 0.95f));
            __m256 dm  = _mm256_max_ps(tc, _mm256_sub_ps(vd, tc));
            __m256 tc2 = _mm256_mul_ps(tc, tc);
            __m256 fr  = _mm256_div_ps(_mm256_mul_ps(vkq, _mm256_mul_ps(tc2, tc)), dm);
            ult = (k_lin > 0.0f) ? _mm256_min_ps(fr, _mm256_mul_ps(vkl, tc2)) : fr;
        } else {
            __m256 fb = _mm256_mul_ps(vkq, _mm256_mul_ps(t, t));
            ult = (k_lin > 0.0f) ? _mm256_min_ps(fb, _mm256_mul_ps(vkl, t)) : fb;
        }
        __m256 safe_n = _mm256_max_ps(vzero, _mm256_mul_ps(ult, visf));
        _mm256_storeu_ps(out_safe_newtons + i, safe_n);
        _mm256_storeu_ps(out_safe_kg + i, _mm256_mul_ps(safe_n, vinvg));
    }
    if (simd_end < count) {
        get_scalar_kernels().eval_structural_load_curve(
            thicknesses_mm + simd_end, out_safe_newtons + simd_end, out_safe_kg + simd_end,
            count - simd_end, curve_kind, param_d, k_quad, k_lin, k_buck, inv_safety_factor);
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
    const float mw_to_j   = std::max(0.1f, uv_mw_cm2) * 0.001f;

    const std::size_t simd_end = count & ~std::size_t(7);
    const __m256 vmin_w = _mm256_set1_ps(0.25f), vmin_s = _mm256_set1_ps(15.0f);
    const __m256 vinv3  = _mm256_set1_ps(1.0f / 3.0f);
    const __m256 vc0    = _mm256_set1_ps(c0), vc1 = _mm256_set1_ps(c1), vc2 = _mm256_set1_ps(c2);
    const __m256 vwsat  = _mm256_set1_ps(safe_wsat), vunit = _mm256_set1_ps(unit_s);
    const __m256 vmw_j  = _mm256_set1_ps(mw_to_j);

    for (std::size_t i = 0; i < simd_end; i += 8) {
        __m256 w   = _mm256_max_ps(vmin_w, _mm256_loadu_ps(thicknesses_mm + i));
        __m256 sq  = _mm256_sqrt_ps(_mm256_mul_ps(w, vinv3));
        __m256 sat = _mm256_div_ps(w, _mm256_add_ps(w, vwsat));
        __m256 sc  = _mm256_add_ps(vc0, _mm256_add_ps(_mm256_mul_ps(vc1, sq), _mm256_mul_ps(vc2, sat)));
        __m256 cs  = _mm256_max_ps(vmin_s, _mm256_mul_ps(vunit, sc));
        _mm256_storeu_ps(out_cure_seconds + i, cs);
        _mm256_storeu_ps(out_dose_j_cm2 + i, _mm256_mul_ps(cs, vmw_j));
    }
    if (simd_end < count) {
        get_scalar_kernels().eval_post_cure_curve(
            thicknesses_mm + simd_end, out_cure_seconds + simd_end, out_dose_j_cm2 + simd_end,
            count - simd_end, base_cure_s, c0, c1, c2, w_sat, uv_mw_cm2);
    }
}

} // namespace sandyr6::isa_avx1

namespace sandyr6 {

const IsaKernelTable& get_avx1_kernels() noexcept {
    static const IsaKernelTable kTable = {
        IsaLevel::Avx1,
        &isa_avx1::transform_points_copy,
        &isa_avx1::compute_aabb,
        &isa_avx1::compute_face_normals_and_metrics,
        &isa_avx1::raycast_mesh,
        &isa_avx1::taper_vertices,
        &isa_avx1::offset_along_normals,
        &isa_avx1::lerp_vertices,
        &isa_avx1::eval_jacobs_exposure_curve,
        &isa_avx1::eval_support_thickness_curve,
        &isa_avx1::eval_structural_load_curve,
        &isa_avx1::eval_post_cure_curve,
    };
    return kTable;
}

} // namespace sandyr6
