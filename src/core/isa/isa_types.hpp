#pragma once

#include "core/avx_math.hpp"

#include <cstddef>
#include <cstdint>

namespace sandyr6 {

// Runtime-selectable CPU ISA tiers (ordered from safest fallback to fastest SIMD).
enum class IsaLevel : uint8_t {
    Scalar = 0, // Emergency portable fallback (zero AVX/AVX2/FMA)
    Avx1   = 1, // Legacy Sandy Bridge AVX 1.0 + SSE4.2 (zero AVX2/FMA)
    Avx2   = 2  // Haswell / Skylake / Kaby Lake AVX2 + FMA3 + BMI2
};

const char* isa_level_name(IsaLevel lvl) noexcept;

// C-style function-pointer dispatch table implemented independently by each ISA TU.
struct IsaKernelTable {
    IsaLevel level = IsaLevel::Scalar;

    void (*transform_points_copy)(
        const float* sx, const float* sy, const float* sz,
        float* dx, float* dy, float* dz,
        std::size_t count, const Mat4& mat) = nullptr;

    AABB (*compute_aabb)(
        const float* x, const float* y, const float* z,
        std::size_t count) = nullptr;

    AvxMeshMetrics (*compute_face_normals_and_metrics)(
        const float* vx, const float* vy, const float* vz,
        const uint32_t* i0, const uint32_t* i1, const uint32_t* i2,
        std::size_t tri_count,
        float* out_nx, float* out_ny, float* out_nz) = nullptr;

    RaycastHit (*raycast_mesh)(
        const float* vx, const float* vy, const float* vz,
        const uint32_t* i0, const uint32_t* i1, const uint32_t* i2,
        std::size_t tri_count, const Ray& ray, float max_t) = nullptr;

    void (*taper_vertices)(
        float* x, float* y, float* z, std::size_t count,
        int axis, float min_coord, float max_coord, float factor) = nullptr;

    void (*offset_along_normals)(
        float* x, float* y, float* z,
        const float* nx, const float* ny, const float* nz,
        std::size_t count, float distance) = nullptr;

    void (*lerp_vertices)(
        float* x, float* y, float* z,
        const float* tx, const float* ty, const float* tz,
        std::size_t count, float lambda) = nullptr;

    void (*eval_jacobs_exposure_curve)(
        const float* cure_depths_mm, float* out_exposure_s, std::size_t count,
        float ec_mj_cm2, float dp_mm, float uv_mw_cm2) = nullptr;

    void (*eval_support_thickness_curve)(
        const float* temps_c, float* out_tip_diam_mm, float* out_peel_mult,
        std::size_t count, float ref_temp_c, float viscosity_beta,
        float base_tip_mm, float film_and_model_factor) = nullptr;

    void (*eval_structural_load_curve)(
        const float* thicknesses_mm, float* out_safe_newtons, float* out_safe_kg,
        std::size_t count, int curve_kind, float param_d,
        float k_quad, float k_lin, float k_buck, float inv_safety_factor) = nullptr;

    void (*eval_post_cure_curve)(
        const float* thicknesses_mm, float* out_cure_seconds, float* out_dose_j_cm2,
        std::size_t count, float base_cure_s, float c0, float c1, float c2,
        float w_sat, float uv_mw_cm2) = nullptr;
};

// Kernel table providers (each defined in its own ISA-isolated translation unit).
const IsaKernelTable& get_scalar_kernels() noexcept;
const IsaKernelTable& get_avx1_kernels() noexcept;
const IsaKernelTable& get_avx2_kernels() noexcept;

// Runtime dispatch control (thread-safe).
IsaLevel detected_max_isa_level() noexcept;
IsaLevel active_isa_level() noexcept;
bool is_isa_supported(IsaLevel lvl) noexcept;
bool set_active_isa_level(IsaLevel lvl) noexcept;
const IsaKernelTable& active_isa_kernels() noexcept;

} // namespace sandyr6
