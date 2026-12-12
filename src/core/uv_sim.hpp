#pragma once

#include "core/avx_math.hpp"
#include "core/mesh.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace sandyr6 {

struct UvLightSimInput {
    Vec3  lamp_pos_mm         = {0.0f, -65.0f, 95.0f}; // 3D UV source position (X, Y, Z) in mm
    bool  auto_aim_model      = true;                  // Aim lamp center directly at model world AABB center
    Vec3  aim_target_mm       = {0.0f, 0.0f, 15.0f};   // Manual aim point if auto_aim_model == false
    float lamp_optical_watts  = 6.0f;                  // 405 nm optical UV power (W; typical DIY 20W LED = ~5-8W optical)
    float beam_half_angle_deg = 55.0f;                 // Half-angle of UV emitter beam (15 .. 120 deg)
    float foil_bounce_pct     = 15.0f;                 // Chamber foil/mirror diffuse bounce (0 .. 60 %)
    bool  turntable_360       = false;                 // Average irradiance over 360-deg Z turntable rotation
    int   turntable_steps     = 8;                     // Number of azimuthal rotation steps (4 .. 16)
    bool  enable_self_shadows = true;                  // AVX 1.0 / NEON raycasted self-shadowing occlusion
};

struct UvLightSimResult {
    bool valid = false;
    uint64_t object_id = 0;
    uint64_t mesh_revision = 0;

    Vec3  lamp_pos_mm{};
    Vec3  aim_target_mm{};
    float beam_half_angle_deg   = 55.0f;
    bool  turntable_360         = false;
    float distance_to_center_mm = 0.0f;

    // Area-weighted radiometric results (405 nm mW/cm^2)
    float avg_irradiance_mw_cm2      = 0.0f; // Mean across full surface area
    float lit_avg_irradiance_mw_cm2  = 0.0f; // Mean across illuminated faces (>= 0.5 mW/cm^2)
    float effective_diy_uv_mw_cm2    = 0.0f; // Recommended irradiance for Post-Cure "DIY UV Lamp" mode
    float max_irradiance_mw_cm2      = 0.0f; // Peak hotspot intensity
    float min_irradiance_mw_cm2      = 0.0f; // Minimum intensity on model
    float uniformity_pct             = 0.0f; // 100 * avg / max (higher = more even cure)
    float shadowed_area_pct          = 0.0f; // % of total surface area receiving < 1.0 mW/cm^2
    float total_surface_area_cm2     = 0.0f;
    float heatmap_scale_max_mw       = 20.0f;

    // Per-triangle irradiance & RGB heatmap colors (length == mesh.triangle_count())
    std::vector<float> tri_irradiance_mw;
    std::vector<Vec3>  tri_heatmap_rgb;

    std::string advice;
};

// Maps 405 nm UV irradiance (mW/cm^2) to scientific UV heatmap RGB (dark shadow -> violet -> cyan -> yellow hotspot)
Vec3 uv_irradiance_to_rgb(float mw_cm2, float scale_max_mw);

// Simulates a 3D UV light source at input.lamp_pos_mm overlapping the given mesh in world space.
// Uses AVX 1.0 (desktop) / ARM64 NEON (Android) raycasting for true self-shadow occlusion.
UvLightSimResult simulate_uv_light_source(
    const Mesh& mesh,
    const Mat4& world_matrix,
    const UvLightSimInput& input,
    uint64_t object_id = 0);

} // namespace sandyr6
