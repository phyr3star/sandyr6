#pragma once

#include "core/avx_math.hpp"
#include "core/slicer_cxdlpv4.hpp"

#include <array>
#include <string>
#include <vector>

namespace sandyr6 {

// UV post-curing station / light source presets (nominal 405 nm irradiance at turntable surface)
enum class UvCureStationPreset : int {
    CrealityUw02Uw03     = 0, // Creality UW-02 / UW-03 Wash & Cure (~22.0 mW/cm^2)
    StandardTurntable405 = 1, // Standard 405 nm Wash & Cure Box (~14.0 mW/cm^2)
    CompactBudgetBox     = 2, // Compact / Budget UV Cure Chamber (~8.0 mW/cm^2)
    DiyUvLampStrip       = 3, // DIY 405 nm UV LED Lamp / Foil Box (~4.5 mW/cm^2)
    DirectSunlight       = 4, // Direct Midday Sunlight (~3.5 mW/cm^2 effective UV-A)
    CustomIrradiance     = 5  // User-specified custom UV irradiance (mW/cm^2)
};

// Post-curing environment & physical method
enum class CureMethod : int {
    DryAirTurntable       = 0, // Standard dry air on rotating turntable (baseline O2 inhibition)
    WaterSubmerged        = 1, // Submerged in clear water (blocks O2 quenching -> faster tack-free cure)
    HeatedUvChamber       = 2, // Heated 45-60 C UV chamber (higher radical mobility & crosslink density)
    ManualFlipNoTurntable = 3  // Stationary UV lamp / sun without turntable (+28% time, needs flips)
};

// Model internal geometry & thickness regime
enum class CurePartGeometry : int {
    AutoFromModel   = 0, // Infer characteristic thickness from 3D model volume & surface area (2V/A)
    SolidModel      = 1, // Solid printed part (subsurface curing + bulk exothermic caution)
    HollowVented    = 2, // Hollow with drain holes (outer wall + interior UV snake/soak guidance)
    ThinMiniature   = 3, // Thin-walled / fine miniature (< 2.0 mm, high over-cure warp/brittle risk)
    ThickStructural = 4  // Thick structural block (> 8.0 mm, staged multi-cycle cure recommended)
};

// Desired post-cure outcome
enum class CureTargetGoal : int {
    BalancedStandard      = 0, // Balanced strength & minimal yellowing (1.00x target dose)
    MaxStrengthFunctional = 1, // Maximum mechanical crosslinking (1.35x dose for functional loads)
    LowYellowingClear     = 2  // Cosmetic / low-yellowing finish (0.78x dose, stops once tack-free)
};

// Post-cure over-cure / yellowing / cracking risk level
enum class CureRiskLevel : int {
    Low      = 0, // Optimal cure window
    Moderate = 1, // Watch yellowing / flip evenly / hollow interior check
    High     = 2  // High cracking, warping, uncured-interior, or water-washable soak hazard
};

// Per-resin 405 nm post-curing physical & photopolymerization profile
struct ResinCureProfile {
    ResinType type                  = ResinType::Standard;
    CrealityResinPreset preset      = CrealityResinPreset::GenericFromResinType;
    const char* name                = "Standard Photopolymer";
    float base_dose_j_cm2           = 4.8f;  // Target 405 nm post-cure dose (J/cm^2) for 3.0 mm ref part in dry air @ 22 C
    float dp_mm                     = 0.145f;// Optical penetration depth Dp (mm) at 405 nm
    float oxygen_inhibition_factor  = 1.00f; // Surface O2 radical quenching sensitivity (higher = benefits more from water cure)
    float yellowing_sensitivity     = 0.50f; // 0.0 (immune) .. 1.0 (yellows rapidly on over-cure)
    float overcure_brittle_ratio    = 2.05f; // Max safe dose multiplier before cracking/embrittlement
    float optimal_cure_temp_c       = 45.0f; // Recommended heated chamber temperature (C)
    float ref_viscosity_mpa_s       = 280.0f;// Liquid viscosity @ 25 C (mPa.s) -> wash/crevice film factor
    bool  water_cure_compatible     = true;  // False for Water-Washable resins (swelling/cracking hazard in water!)
};

ResinCureProfile get_resin_cure_profile(ResinType type);
ResinCureProfile get_creality_resin_cure_profile(CrealityResinPreset preset);
ResinCureProfile blend_resin_cure_profiles(const std::vector<ResinBlendComponent>& components,
                                           std::string* out_summary = nullptr);
float get_uv_station_default_irradiance_mw_cm2(UvCureStationPreset station);
const char* uv_station_preset_name(UvCureStationPreset station);
const char* cure_method_name(CureMethod method);
const char* cure_part_geometry_name(CurePartGeometry geom);
const char* cure_target_goal_name(CureTargetGoal goal);

struct PostCureInput {
    // Material & optional multi-resin blend (synced with Anti-Snap / Exposure / Strength labs)
    ResinType resin_type                = ResinType::Standard;
    CrealityResinPreset creality_preset = CrealityResinPreset::GenericFromResinType;
    std::vector<ResinBlendComponent> resin_blend; // If non-empty (sum > 0), overrides single preset
    ResinPigment pigment                = ResinPigment::StandardGray;

    // Curing hardware & method
    UvCureStationPreset uv_station = UvCureStationPreset::CrealityUw02Uw03;
    float custom_uv_mw_cm2         = 22.0f; // Used when uv_station == CustomIrradiance (or override > 0)
    CureMethod cure_method         = CureMethod::DryAirTurntable;
    CureTargetGoal target_goal     = CureTargetGoal::BalancedStandard;
    float chamber_temp_c           = 24.0f; // Chamber/ambient temperature (10 .. 65 C)

    // Model geometry (auto-read from selected 3D mesh or scene, plus optional manual wall override)
    CurePartGeometry part_geometry = CurePartGeometry::AutoFromModel;
    bool  has_model_metrics     = false;
    float model_volume_ml       = 0.0f;    // cm^3 / mL
    float model_surface_area_mm2 = 0.0f;   // mm^2
    Vec3  model_size_mm         = {0.0f, 0.0f, 0.0f};
    float wall_thickness_mm     = 0.0f;    // <= 0 auto-derives from 2*V/A (or 3.0 mm if no model)

    // Print green-state factor
    float print_exposure_margin_pct = 0.0f; // -20% (under-exposed/soft) .. +20% (over-exposed/stiff)
};

struct PostCureEstimate {
    CureRiskLevel risk_level = CureRiskLevel::Low;

    // Headline average cure time & safe cure window (seconds)
    float recommended_cure_s       = 220.0f; // Average target cure time (s)
    float safe_min_s               = 165.0f; // Minimum tack-free cure time (s)
    float safe_max_s               = 420.0f; // Upper limit before yellowing/embrittlement (s)
    float recommended_flip_interval_s = 110.0f; // Recommended interval to flip/rotate or cool-down
    int   recommended_cycles       = 1;      // >1 for thick structural parts (staged cool-down cycles)

    // Side-by-side method comparison (seconds)
    float dry_air_cure_s           = 220.0f;
    float water_submerged_cure_s   = 160.0f;
    float heated_chamber_cure_s    = 170.0f;
    bool  water_cure_compatible    = true;

    // Effective physics breakdown
    std::string effective_blend_summary;
    float effective_uv_mw_cm2        = 22.0f;
    float effective_dose_j_cm2       = 4.84f; // Delivered UV dose at recommended_cure_s
    float effective_dp_mm            = 0.145f;
    float effective_thickness_mm     = 3.0f;  // Characteristic wall/section thickness used
    float geometry_shadow_factor     = 1.0f;  // Self-shadowing multiplier from surface complexity & size
    float surface_complexity_psi     = 1.24f; // Isoperimetric complexity index (1.0=sphere, 1.24=cube, >2=intricate)
    float yellowing_risk_index       = 0.25f; // 0.0 .. 1.0+
    float optimal_chamber_temp_c     = 45.0f;
    bool  needs_interior_uv          = false; // True for hollow parts needing interior LED snake/soak

    // 8-point AVX 1.0 / ARM64 NEON Cure Time vs. Thickness calibration curve
    static constexpr std::array<float, 8> kCurveThicknessMm = {
        1.0f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f, 10.0f, 15.0f
    };
    std::array<float, 8> curve_cure_s{};
    std::array<float, 8> curve_dose_j_cm2{};

    std::string inferred_regime_label;
    std::string advice;
};

PostCureEstimate estimate_post_cure_time(const PostCureInput& input);

// Formats seconds into a readable "M:SS (X.X min)" string for UI display
std::string format_cure_duration(float seconds);

} // namespace sandyr6
