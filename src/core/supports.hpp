#pragma once

#include "core/avx_math.hpp"
#include "core/mesh.hpp"
#include "core/slicer_cxdlpv4.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace stlclo {

enum class SupportPreset {
    Light,
    Medium,
    Heavy
};

struct SupportSettings {
    float z_lift_mm              = 5.0f;   // Recommended model elevation above Z=0
    float overhang_angle_deg     = 45.0f;  // Overhang threshold from horizontal (faces flatter than this get supported)
    float min_spacing_mm         = 5.5f;   // Baseline XY distance between auto support tips (at 50% density)
    float density_percent        = 50.0f;  // Chitubox-style support density (10% sparse .. 100% dense)
    float cantilever_reach_mm    = 1.6f;   // Horizontal distance cured resin self-supports from a lower wall
    float top_diameter_mm        = 0.50f;  // Contact tip diameter
    float top_length_mm          = 2.8f;   // Tapered neck length
    float contact_depth_mm       = 0.20f;  // Tip penetration into model for reliable grip
    float mid_diameter_mm        = 1.20f;  // Main cylindrical column diameter
    float bottom_diameter_mm     = 4.20f;  // Build-plate foot diameter
    float bottom_height_mm       = 1.00f;  // Build-plate beveled foot height
    bool touch_buildplate_only   = true;   // Route around model to Z=0 instead of anchoring on model
    bool cross_bracing           = true;   // Auto X-braces between nearby tall pillars
    float brace_max_dist_mm      = 12.0f;  // Max horizontal span for cross-braces
    float brace_diameter_mm      = 0.70f;  // Cross-brace strut diameter
    bool add_raft                = false;  // Add beveled skate raft under all support bases
    float raft_thickness_mm      = 0.80f;
    float raft_margin_mm         = 2.50f;
    int radial_segments          = 10;     // Cylinder sides (10 is smooth at 0.051mm Halot R6 pitch & memory-lean)

    // Effective XY spacing accounting for density_percent (50% = baseline min_spacing_mm)
    float effective_spacing_mm() const {
        float d = (density_percent < 10.0f) ? 10.0f : (density_percent > 100.0f ? 100.0f : density_percent);
        float s = min_spacing_mm * (50.0f / d);
        return (s < 1.2f) ? 1.2f : s;
    }

    static SupportSettings from_preset(SupportPreset preset);
};

// A single support pillar specification in world coordinates (mm)
struct SupportPin {
    uint64_t id = 0;
    Vec3 tip_pos;       // Contact point on model surface (world space)
    Vec3 tip_normal;    // Outward surface normal at contact point
    Vec3 neck_pos;      // End of tapered upper neck
    Vec3 knee_pos;      // Optional dog-leg bend point (equals neck_pos if straight drop)
    Vec3 base_pos;      // Bottom anchor point (Z=0 on build plate, or lower model surface)
    bool hits_model_base = false; // True if anchored on model instead of build plate
    bool is_manual = false;

    float top_diameter_mm    = 0.50f;
    float mid_diameter_mm    = 1.20f;
    float bottom_diameter_mm = 4.20f;
    float bottom_height_mm   = 1.00f;
    float contact_depth_mm   = 0.20f;
};

struct SupportGenResult {
    bool ok = false;
    std::string message;
    std::size_t islands_found = 0;
    std::size_t overhangs_found = 0;
    std::size_t pins_placed = 0;
    std::size_t braces_added = 0;
};

// Routes a single support pin from a world-space surface hit point to Z=0 (or lower surface) using AVX raycast
bool build_support_pin(const Mesh& target_mesh, const Mat4& target_world,
                       const Vec3& hit_pos, const Vec3& hit_normal,
                       const SupportSettings& settings,
                       bool is_manual, uint64_t pin_id,
                       SupportPin& out_pin);

// Automatic Chitubox-style support detection (islands + overhang faces + AVX clearance routing)
SupportGenResult generate_auto_supports(const Mesh& target_mesh, const Mat4& target_world,
                                        const SupportSettings& settings,
                                        std::vector<SupportPin>& in_out_pins,
                                        uint64_t& next_pin_id,
                                        bool preserve_manual_pins = true);

// Compiles all SupportPins (+ optional cross-bracing & raft) into a single watertight world-space Mesh
SupportGenResult build_supports_mesh(const std::vector<SupportPin>& pins,
                                     const SupportSettings& settings,
                                     Mesh& out_mesh);

// Finds the closest SupportPin to a 3D world ray (for manual click-to-delete in viewport)
// Returns index into `pins`, or -1 if none within `max_dist_mm`.
int find_closest_support_pin(const std::vector<SupportPin>& pins,
                             const Ray& world_ray,
                             float max_dist_mm = 2.5f);

// --- Anti-Snap Support Thickness Calculator (Resin Type & Room Temperature, AVX 1.0) ---

enum class VatFilmType : int {
    StandardFep = 0, // Standard FEP film (baseline peel suction)
    WornFep     = 1, // Cloudy / aged FEP film (+24% higher vat sticking force)
    NfepPfa     = 2, // nFEP / PFA release film (-18% lower peel force)
    AcfFilm     = 3  // ACF fast-release matte film (-28% lower peel force)
};

enum class ModelCavityType : int {
    Solid                    = 0, // Solid model (baseline cross-section & weight)
    HollowVented             = 1, // Hollowed with drain/vent holes (-25% peel suction & weight)
    HollowUnventedSuctionCup = 2  // Hollow without vent holes (+55% vacuum suction cup shock!)
};

enum class CrealityResinPreset : int {
    GenericFromResinType      = 0,  // Uses generic ResinType enum
    CrealityStandard          = 1,  // Creality Standard UV Resin (~280 mPa.s)
    CrealityStandardPlus      = 2,  // Creality Standard Resin Plus Rigid (~350 mPa.s, high tensile)
    CrealityPlantBasedPla     = 3,  // Creality Plant-Based / PLA-Like Eco (~320 mPa.s)
    CrealityWaterWashable     = 4,  // Creality Water-Washable (~260 mPa.s, brittle green state)
    CrealityWaterWashablePlus = 5,  // Creality Water-Washable Plus (~280 mPa.s, +20% tougher)
    CrealityAbsLike           = 6,  // Creality ABS-Like (~420 mPa.s, ductile)
    CrealityAbsLike2          = 7,  // Creality ABS-Like 2.0 Tough (~500 mPa.s, strong & viscous)
    CrealityHighPrecision8K   = 8,  // Creality 8K High-Precision (~250 mPa.s, crisp detail)
    CrealityFast              = 9,  // Creality Fast / High-Speed (~85 mPa.s, low peel drag)
    CrealityToughRigid        = 10, // Creality Tough / Engineering (~480 mPa.s, high adhesion)
    CrealityFlexible          = 11  // Creality Flexible / Elastomeric (~550 mPa.s, soft green tips)
};

constexpr int kCrealityResinPresetCount = 12;

enum class SupportRiskLevel : int {
    Low      = 0,
    Moderate = 1,
    High     = 2,
    Critical = 3
};

struct ResinSupportMechanicalProfile {
    ResinType type                = ResinType::Standard;
    CrealityResinPreset preset    = CrealityResinPreset::GenericFromResinType;
    const char* name              = "Standard Photopolymer";
    float ref_temp_c              = 25.0f;  // Optimal vat temperature (C)
    float ref_viscosity_mpa_s     = 280.0f; // Liquid viscosity at 25 C (mPa.s / cP)
    float ref_density_g_ml        = 1.12f;  // Liquid density at 25 C (g/mL)
    float green_tensile_mpa       = 14.0f;  // Un-post-cured green tensile strength (MPa)
    float viscosity_beta_per_c    = 0.068f; // Arrhenius viscosity peel-force slope (1/C)
    float fep_adhesion_factor     = 1.00f;  // Intrinsic vat film stickiness multiplier
    float brittleness_index       = 0.35f;  // 0.0 (ductile) .. 1.0 (very brittle tip snap)
    float hygroscopic_sensitivity = 0.08f;  // Sensitivity to high room humidity (Water-Washable / PLA)
    float base_tip_mm             = 0.48f;  // Baseline tip diameter at 25 C (mm)
    float base_mid_mm             = 1.15f;  // Baseline pillar shaft diameter at 25 C (mm)
    float base_contact_depth_mm   = 0.20f;  // Baseline tip penetration depth (mm)
    float base_lift_speed_mm_m    = 115.0f; // Baseline Halot R6 normal lift speed (mm/min)
    float base_bot_lift_spd_m     = 55.0f;  // Baseline Halot R6 bottom lift speed (mm/min)
    float base_lift_height_mm     = 5.5f;   // Baseline Halot R6 lift height (mm)
    float base_light_off_s        = 1.5f;   // Baseline Halot R6 light-off settle delay (s)
};

struct ResinBlendComponent {
    CrealityResinPreset preset = CrealityResinPreset::CrealityStandard;
    float percent              = 100.0f; // Arbitrary positive weight; normalized to 100%
};

ResinSupportMechanicalProfile get_resin_support_profile(ResinType type);
ResinSupportMechanicalProfile get_creality_resin_support_profile(CrealityResinPreset preset);
ResinSupportMechanicalProfile blend_resin_support_profiles(const std::vector<ResinBlendComponent>& components,
                                                           std::string* out_summary = nullptr);

struct SupportThicknessInput {
    ResinType resin_type                = ResinType::Standard;
    CrealityResinPreset creality_preset = CrealityResinPreset::GenericFromResinType;
    std::vector<ResinBlendComponent> resin_blend; // If non-empty (sum > 0), overrides single preset!

    // Environment
    float room_temp_c           = 22.0f; // Ambient / vat room temperature (10 .. 38 C)
    float room_humidity_pct     = 45.0f; // Ambient relative humidity (20 .. 90 %)

    // Vat & resin optical state
    VatFilmType vat_film        = VatFilmType::StandardFep;
    int fep_age_prints          = 10;    // Print cycles on current FEP sheet (0 .. 250)
    ResinPigment pigment        = ResinPigment::StandardGray;
    float resin_density_g_ml    = 0.0f;  // <= 0 uses preset/blend reference density

    // Active slicer / motion settings affecting peel shock
    float layer_height_mm       = 0.05f; // Active slice layer height (0.02 .. 0.10 mm)
    float exposure_margin_pct   = 0.0f;  // Exposure vs optimal (-25% under .. +25% over)
    float active_lift_speed_mm_m= 0.0f;  // <= 0 uses preset baseline; > 0 evaluates hydrodynamic peel shock
    float active_light_off_s    = -1.0f; // < 0 uses preset baseline; >= 0 evaluates resin settle penalty

    // Model geometry & orientation
    ModelCavityType cavity_type = ModelCavityType::Solid;
    float model_tilt_deg        = 25.0f; // Tilt relative to build plate (0 = flat parallel, 30-45 = optimal)
    float model_footprint_mm2   = 600.0f;// Estimated peak XY peel cross-section (mm^2)
    float model_volume_ml       = 12.0f; // Model solid volume (mL) for suspended weight
    float model_height_mm       = 35.0f; // Model Z height (mm) for pillar buckling safety
};

struct SupportThicknessEstimate {
    SupportSettings recommended_settings{};
    SupportRiskLevel risk_level          = SupportRiskLevel::Low;
    float viscosity_peel_multiplier      = 1.0f;  // Relative peel load vs 25 C Standard FEP baseline
    float estimated_peel_force_n         = 10.0f; // Estimated peak FEP separation force (N)
    float single_tip_capacity_n          = 2.5f;  // Green-state breaking force per tip (N)
    uint32_t min_recommended_pins        = 10;    // Minimum tips for target anti-snap safety factor
    float target_safety_factor           = 2.2f;  // Target anti-snap safety factor used

    // Blended / effective material state at current room temperature
    std::string effective_blend_summary;
    float effective_viscosity_mpa_s      = 320.0f;// Temp-adjusted viscosity at room_temp_c (mPa.s)
    float effective_density_g_ml         = 1.12f; // Blended liquid density (g/mL)
    float effective_green_mpa            = 14.0f; // Effective green-state tensile strength (MPa)
    std::string dominant_risk_factor;             // Top contributor to snap/vat-stick risk

    // Companion anti-snap Halot R6 motion recommendations
    float recommended_lift_speed_mm_m    = 110.0f;
    float recommended_bot_lift_speed_m   = 55.0f;
    float recommended_lift_height_mm     = 5.5f;
    float recommended_light_off_s        = 1.5f;

    // 8-point AVX room-temperature curve: [14, 16, 18, 20, 22, 24, 26, 28] C
    static constexpr std::array<float, 8> kTempCurveC = {
        14.0f, 16.0f, 18.0f, 20.0f, 22.0f, 24.0f, 26.0f, 28.0f
    };
    std::array<float, 8> curve_tip_diam_mm{};
    std::array<float, 8> curve_peel_mult{};

    std::string advice;
};

SupportThicknessEstimate estimate_support_thickness(const SupportThicknessInput& input);

// Updates existing support pins' tip/shaft/foot/contact-depth diameters in-place before rebuilding mesh
void apply_thickness_to_pins(std::vector<SupportPin>& pins, const SupportSettings& settings);

} // namespace stlclo
