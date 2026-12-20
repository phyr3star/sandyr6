// Strictly Sandy Bridge AVX 1.0 + SSE2 exponential curves (ZERO AVX2, ZERO FMA)
#include "core/isa/isa_types.hpp"

#include <algorithm>
#include <cmath>
#include <immintrin.h>

namespace sandyr6::isa_avx1 {

namespace {

// Pure AVX 1.0 + 128-bit SSE2 2^y approximation (no AVX2 256-bit integer ops or FMA)
inline __m256 avx1_exp2_ps(__m256 y) {
    const __m256 vc6 = _mm256_set1_ps(0.0001540353f);
    const __m256 vc5 = _mm256_set1_ps(0.0013333558f);
    const __m256 vc4 = _mm256_set1_ps(0.0096181291f);
    const __m256 vc3 = _mm256_set1_ps(0.0555041087f);
    const __m256 vc2 = _mm256_set1_ps(0.2402265070f);
    const __m256 vc1 = _mm256_set1_ps(0.6931471806f);
    const __m256 vc0 = _mm256_set1_ps(1.0f);
    const __m128i vbias = _mm_set1_epi32(127);

    __m256 kf = _mm256_floor_ps(y);
    __m256 f  = _mm256_sub_ps(y, kf);
    __m256 p  = _mm256_add_ps(_mm256_mul_ps(vc6, f), vc5);
    p = _mm256_add_ps(_mm256_mul_ps(p, f), vc4);
    p = _mm256_add_ps(_mm256_mul_ps(p, f), vc3);
    p = _mm256_add_ps(_mm256_mul_ps(p, f), vc2);
    p = _mm256_add_ps(_mm256_mul_ps(p, f), vc1);
    p = _mm256_add_ps(_mm256_mul_ps(p, f), vc0);

    __m256i ki = _mm256_cvttps_epi32(kf);
    __m128i lo = _mm_slli_epi32(_mm_add_epi32(_mm256_castsi256_si128(ki), vbias), 23);
    __m128i hi = _mm_slli_epi32(_mm_add_epi32(_mm256_extractf128_si256(ki, 1), vbias), 23);
    __m256 pow2k = _mm256_castsi256_ps(
        _mm256_insertf128_si256(_mm256_castsi128_si256(lo), hi, 1));
    return _mm256_mul_ps(pow2k, p);
}

} // namespace

void eval_jacobs_exposure_curve(const float* cure_depths_mm, float* out_exposure_s,
                                std::size_t count, float ec_mj_cm2, float dp_mm,
                                float uv_mw_cm2)
{
    if (count == 0 || !cure_depths_mm || !out_exposure_s) return;
    const float safe_dp = std::max(0.01f, dp_mm);
    const float base_s  = std::max(0.01f, ec_mj_cm2) / std::max(0.1f, uv_mw_cm2);
    const std::size_t simd_end = count & ~std::size_t(7);
    const __m256 vbase  = _mm256_set1_ps(base_s);
    const __m256 vscale = _mm256_set1_ps((1.0f / safe_dp) * 1.4426950408889634f);
    const __m256 vymin  = _mm256_set1_ps(-20.0f);
    const __m256 vymax  = _mm256_set1_ps(16.0f);

    for (std::size_t i = 0; i < simd_end; i += 8) {
        __m256 cd = _mm256_loadu_ps(cure_depths_mm + i);
        __m256 y  = _mm256_min_ps(vymax, _mm256_max_ps(vymin, _mm256_mul_ps(cd, vscale)));
        _mm256_storeu_ps(out_exposure_s + i, _mm256_mul_ps(vbase, avx1_exp2_ps(y)));
    }
    if (simd_end < count) {
        get_scalar_kernels().eval_jacobs_exposure_curve(
            cure_depths_mm + simd_end, out_exposure_s + simd_end,
            count - simd_end, ec_mj_cm2, dp_mm, uv_mw_cm2);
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

    const std::size_t simd_end = count & ~std::size_t(7);
    const __m256 vref    = _mm256_set1_ps(ref_temp_c);
    const __m256 vdt_min = _mm256_set1_ps(-6.0f);
    const __m256 vdt_max = _mm256_set1_ps(18.0f);
    const __m256 vbeta2  = _mm256_set1_ps(safe_beta * 1.4426950408889634f);
    const __m256 vcold_t = _mm256_set1_ps(22.0f);
    const __m256 vzero   = _mm256_setzero_ps();
    const __m256 vone    = _mm256_set1_ps(1.0f);
    const __m256 vg_slp  = _mm256_set1_ps(0.015f);
    const __m256 vg_min  = _mm256_set1_ps(0.68f);
    const __m256 vload_f = _mm256_set1_ps(safe_load);
    const __m256 vbase_d = _mm256_set1_ps(safe_base);

    for (std::size_t i = 0; i < simd_end; i += 8) {
        __m256 t    = _mm256_loadu_ps(temps_c + i);
        __m256 dt   = _mm256_min_ps(vdt_max, _mm256_max_ps(vdt_min, _mm256_sub_ps(vref, t)));
        __m256 visc = avx1_exp2_ps(_mm256_mul_ps(dt, vbeta2));
        __m256 cold = _mm256_max_ps(vzero, _mm256_sub_ps(vcold_t, t));
        __m256 gfac = _mm256_max_ps(vg_min, _mm256_sub_ps(vone, _mm256_mul_ps(cold, vg_slp)));
        __m256 lmul = _mm256_mul_ps(_mm256_div_ps(visc, gfac), vload_f);
        _mm256_storeu_ps(out_peel_mult + i, lmul);
        _mm256_storeu_ps(out_tip_diam_mm + i, _mm256_mul_ps(vbase_d, _mm256_sqrt_ps(lmul)));
    }
    if (simd_end < count) {
        get_scalar_kernels().eval_support_thickness_curve(
            temps_c + simd_end, out_tip_diam_mm + simd_end, out_peel_mult + simd_end,
            count - simd_end, ref_temp_c, viscosity_beta, base_tip_mm, film_and_model_factor);
    }
}

} // namespace sandyr6::isa_avx1
