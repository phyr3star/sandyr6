#include "core/cure_calc.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace sandyr6 {

ResinCureProfile get_resin_cure_profile(ResinType type) {
    ResinCureProfile p;
    p.type = type;
    p.preset = CrealityResinPreset::GenericFromResinType;
    switch (type) {
    case ResinType::Standard:
        p.name = "Standard Photopolymer";
        p.base_dose_j_cm2 = 4.8f;
        p.dp_mm = 0.145f;
        p.oxygen_inhibition_factor = 1.00f;
        p.yellowing_sensitivity = 0.50f;
        p.overcure_brittle_ratio = 2.05f;
        p.optimal_cure_temp_c = 45.0f;
        p.ref_viscosity_mpa_s = 280.0f;
        p.water_cure_compatible = true;
        break;
    case ResinType::PlantBased:
        p.name = "Plant-Based / Eco PLA";
        p.base_dose_j_cm2 = 4.2f;
        p.dp_mm = 0.155f;
        p.oxygen_inhibition_factor = 1.02f;
        p.yellowing_sensitivity = 0.72f;
        p.overcure_brittle_ratio = 1.75f;
        p.optimal_cure_temp_c = 40.0f;
        p.ref_viscosity_mpa_s = 320.0f;
        p.water_cure_compatible = true;
        break;
    case ResinType::AbsLike:
        p.name = "ABS-Like Tough";
        p.base_dose_j_cm2 = 6.2f;
        p.dp_mm = 0.135f;
        p.oxygen_inhibition_factor = 1.12f;
        p.yellowing_sensitivity = 0.42f;
        p.overcure_brittle_ratio = 2.45f;
        p.optimal_cure_temp_c = 50.0f;
        p.ref_viscosity_mpa_s = 420.0f;
        p.water_cure_compatible = true;
        break;
    case ResinType::WaterWashable:
        p.name = "Water-Washable";
        p.base_dose_j_cm2 = 3.6f;
        p.dp_mm = 0.150f;
        p.oxygen_inhibition_factor = 0.96f;
        p.yellowing_sensitivity = 0.62f;
        p.overcure_brittle_ratio = 1.48f; // Notorious for post-cure cracking if over-baked
        p.optimal_cure_temp_c = 36.0f;
        p.ref_viscosity_mpa_s = 260.0f;
        p.water_cure_compatible = false;  // Swells & cracks if submerged in water during cure!
        break;
    case ResinType::FastHighSpeed:
        p.name = "Fast / High-Speed";
        p.base_dose_j_cm2 = 3.4f;
        p.dp_mm = 0.170f;
        p.oxygen_inhibition_factor = 0.90f;
        p.yellowing_sensitivity = 0.55f;
        p.overcure_brittle_ratio = 1.95f;
        p.optimal_cure_temp_c = 42.0f;
        p.ref_viscosity_mpa_s = 90.0f;
        p.water_cure_compatible = true;
        break;
    case ResinType::ToughEngineering:
        p.name = "Tough / Engineering";
        p.base_dose_j_cm2 = 7.6f;
        p.dp_mm = 0.125f;
        p.oxygen_inhibition_factor = 1.22f;
        p.yellowing_sensitivity = 0.32f;
        p.overcure_brittle_ratio = 2.65f;
        p.optimal_cure_temp_c = 55.0f;
        p.ref_viscosity_mpa_s = 480.0f;
        p.water_cure_compatible = true;
        break;
    case ResinType::FlexibleTpu:
        p.name = "Flexible / Elastomeric";
        p.base_dose_j_cm2 = 8.4f;
        p.dp_mm = 0.130f;
        p.oxygen_inhibition_factor = 1.32f; // Very sticky surface in air -> big gain from water cure!
        p.yellowing_sensitivity = 0.35f;
        p.overcure_brittle_ratio = 2.40f;
        p.optimal_cure_temp_c = 45.0f;
        p.ref_viscosity_mpa_s = 550.0f;
        p.water_cure_compatible = true;
        break;
    case ResinType::CeramicFilled:
        p.name = "Ceramic-Filled";
        p.base_dose_j_cm2 = 9.0f;
        p.dp_mm = 0.095f; // High mineral scatter -> steep thickness attenuation
        p.oxygen_inhibition_factor = 1.05f;
        p.yellowing_sensitivity = 0.18f;
        p.overcure_brittle_ratio = 2.30f;
        p.optimal_cure_temp_c = 55.0f;
        p.ref_viscosity_mpa_s = 720.0f;
        p.water_cure_compatible = true;
        break;
    case ResinType::CastableJewelry:
        p.name = "Castable Wax / Jewelry";
        p.base_dose_j_cm2 = 10.5f; // Needs thorough deep cure to survive burnout without swelling
        p.dp_mm = 0.110f;
        p.oxygen_inhibition_factor = 1.25f;
        p.yellowing_sensitivity = 0.20f;
        p.overcure_brittle_ratio = 2.80f;
        p.optimal_cure_temp_c = 50.0f;
        p.ref_viscosity_mpa_s = 340.0f;
        p.water_cure_compatible = true;
        break;
    }
    return p;
}

ResinCureProfile get_creality_resin_cure_profile(CrealityResinPreset preset) {
    ResinCureProfile p;
    p.preset = preset;
    switch (preset) {
    case CrealityResinPreset::CrealityStandard:
        p = get_resin_cure_profile(ResinType::Standard);
        p.preset = preset;
        p.name = "Creality Standard UV Resin";
        p.base_dose_j_cm2 = 4.8f;
        p.dp_mm = 0.145f;
        p.ref_viscosity_mpa_s = 280.0f;
        break;
    case CrealityResinPreset::CrealityStandardPlus:
        p = get_resin_cure_profile(ResinType::Standard);
        p.preset = preset;
        p.name = "Creality Standard Resin Plus";
        p.base_dose_j_cm2 = 5.4f;
        p.dp_mm = 0.140f;
        p.yellowing_sensitivity = 0.48f;
        p.overcure_brittle_ratio = 2.15f;
        p.optimal_cure_temp_c = 48.0f;
        p.ref_viscosity_mpa_s = 350.0f;
        break;
    case CrealityResinPreset::CrealityPlantBasedPla:
        p = get_resin_cure_profile(ResinType::PlantBased);
        p.preset = preset;
        p.name = "Creality Plant-Based PLA";
        p.base_dose_j_cm2 = 4.2f;
        p.dp_mm = 0.155f;
        p.yellowing_sensitivity = 0.72f;
        p.overcure_brittle_ratio = 1.75f;
        p.optimal_cure_temp_c = 40.0f;
        p.ref_viscosity_mpa_s = 320.0f;
        break;
    case CrealityResinPreset::CrealityWaterWashable:
        p = get_resin_cure_profile(ResinType::WaterWashable);
        p.preset = preset;
        p.name = "Creality Water-Washable";
        p.base_dose_j_cm2 = 3.6f;
        p.dp_mm = 0.150f;
        p.overcure_brittle_ratio = 1.48f;
        p.optimal_cure_temp_c = 36.0f;
        p.ref_viscosity_mpa_s = 260.0f;
        p.water_cure_compatible = false;
        break;
    case CrealityResinPreset::CrealityWaterWashablePlus:
        p = get_resin_cure_profile(ResinType::WaterWashable);
        p.preset = preset;
        p.name = "Creality Water-Washable Plus";
        p.base_dose_j_cm2 = 4.0f;
        p.dp_mm = 0.148f;
        p.yellowing_sensitivity = 0.56f;
        p.overcure_brittle_ratio = 1.65f;
        p.optimal_cure_temp_c = 38.0f;
        p.ref_viscosity_mpa_s = 280.0f;
        p.water_cure_compatible = false;
        break;
    case CrealityResinPreset::CrealityAbsLike:
        p = get_resin_cure_profile(ResinType::AbsLike);
        p.preset = preset;
        p.name = "Creality ABS-Like";
        p.base_dose_j_cm2 = 6.2f;
        p.dp_mm = 0.135f;
        p.overcure_brittle_ratio = 2.45f;
        p.optimal_cure_temp_c = 50.0f;
        p.ref_viscosity_mpa_s = 420.0f;
        break;
    case CrealityResinPreset::CrealityAbsLike2:
        p = get_resin_cure_profile(ResinType::AbsLike);
        p.preset = preset;
        p.name = "Creality ABS-Like 2.0 Tough";
        p.base_dose_j_cm2 = 6.8f;
        p.dp_mm = 0.130f;
        p.oxygen_inhibition_factor = 1.16f;
        p.yellowing_sensitivity = 0.38f;
        p.overcure_brittle_ratio = 2.55f;
        p.optimal_cure_temp_c = 52.0f;
        p.ref_viscosity_mpa_s = 500.0f;
        break;
    case CrealityResinPreset::CrealityHighPrecision8K:
        p = get_resin_cure_profile(ResinType::Standard);
        p.preset = preset;
        p.name = "Creality 8K High-Precision";
        p.base_dose_j_cm2 = 4.6f;
        p.dp_mm = 0.120f; // Higher UV blocker content for sharp 8K detail
        p.yellowing_sensitivity = 0.45f;
        p.overcure_brittle_ratio = 1.95f;
        p.optimal_cure_temp_c = 44.0f;
        p.ref_viscosity_mpa_s = 250.0f;
        break;
    case CrealityResinPreset::CrealityFast:
        p = get_resin_cure_profile(ResinType::FastHighSpeed);
        p.preset = preset;
        p.name = "Creality Fast / High-Speed";
        p.base_dose_j_cm2 = 3.4f;
        p.dp_mm = 0.170f;
        p.oxygen_inhibition_factor = 0.90f;
        p.overcure_brittle_ratio = 1.95f;
        p.optimal_cure_temp_c = 42.0f;
        p.ref_viscosity_mpa_s = 85.0f;
        break;
    case CrealityResinPreset::CrealityToughRigid:
        p = get_resin_cure_profile(ResinType::ToughEngineering);
        p.preset = preset;
        p.name = "Creality Tough / Engineering";
        p.base_dose_j_cm2 = 7.6f;
        p.dp_mm = 0.125f;
        p.oxygen_inhibition_factor = 1.22f;
        p.yellowing_sensitivity = 0.32f;
        p.overcure_brittle_ratio = 2.65f;
        p.optimal_cure_temp_c = 55.0f;
        p.ref_viscosity_mpa_s = 480.0f;
        break;
    case CrealityResinPreset::CrealityFlexible:
        p = get_resin_cure_profile(ResinType::FlexibleTpu);
        p.preset = preset;
        p.name = "Creality Flexible / Elastomeric";
        p.base_dose_j_cm2 = 8.4f;
        p.dp_mm = 0.130f;
        p.oxygen_inhibition_factor = 1.32f;
        p.yellowing_sensitivity = 0.35f;
        p.overcure_brittle_ratio = 2.40f;
        p.optimal_cure_temp_c = 45.0f;
        p.ref_viscosity_mpa_s = 550.0f;
        break;
    case CrealityResinPreset::GenericFromResinType:
    default:
        p = get_resin_cure_profile(ResinType::Standard);
        break;
    }
    return p;
}

ResinCureProfile blend_resin_cure_profiles(const std::vector<ResinBlendComponent>& components,
                                           std::string* out_summary)
{
    double total_w = 0.0;
    for (const auto& c : components) {
        if (c.percent > 0.0f) total_w += static_cast<double>(c.percent);
    }
    if (total_w <= 1e-6) {
        ResinCureProfile def = get_creality_resin_cure_profile(CrealityResinPreset::CrealityStandard);
        if (out_summary) *out_summary = def.name;
        return def;
    }

    ResinCureProfile out;
    out.preset = CrealityResinPreset::GenericFromResinType;
    out.name = "Custom Resin Blend";

    double dose = 0.0;
    double inv_dp = 0.0; // Beer-Lambert optical attenuation coefficient (1/Dp) blends linearly!
    double o2 = 0.0;
    double yellow = 0.0;
    double inv_brittle = 0.0; // Conservative harmonic blend for over-cure brittle threshold
    double opt_temp = 0.0;
    double log_visc = 0.0; // Grunberg-Nissan logarithmic viscosity law
    bool all_water_compat = true;

    std::ostringstream ss;
    ss << std::fixed << std::setprecision(0);
    bool first = true;
    double max_w = -1.0;

    for (const auto& c : components) {
        if (c.percent <= 0.0f) continue;
        double w = static_cast<double>(c.percent) / total_w;
        ResinCureProfile cp = get_creality_resin_cure_profile(c.preset);
        if (w > max_w) {
            max_w = w;
            out.type = cp.type;
        }
        dose        += w * cp.base_dose_j_cm2;
        inv_dp      += w / std::max(0.02, static_cast<double>(cp.dp_mm));
        o2          += w * cp.oxygen_inhibition_factor;
        yellow      += w * cp.yellowing_sensitivity;
        inv_brittle += w / std::max(1.1, static_cast<double>(cp.overcure_brittle_ratio));
        opt_temp    += w * cp.optimal_cure_temp_c;
        log_visc    += w * std::log(std::max(10.0, static_cast<double>(cp.ref_viscosity_mpa_s)));
        if (!cp.water_cure_compatible && w >= 0.15) {
            all_water_compat = false;
        }
        if (!first) ss << " + ";
        first = false;
        ss << (w * 100.0) << "% " << cp.name;
    }

    out.base_dose_j_cm2          = static_cast<float>(dose);
    out.dp_mm                    = static_cast<float>(1.0 / std::max(1.0, inv_dp));
    out.oxygen_inhibition_factor = static_cast<float>(o2);
    out.yellowing_sensitivity    = static_cast<float>(yellow);
    out.overcure_brittle_ratio   = static_cast<float>(1.0 / std::max(0.2, inv_brittle));
    out.optimal_cure_temp_c      = static_cast<float>(opt_temp);
    out.ref_viscosity_mpa_s      = static_cast<float>(std::exp(log_visc));
    out.water_cure_compatible    = all_water_compat;

    if (out_summary) *out_summary = ss.str();
    return out;
}

float get_uv_station_default_irradiance_mw_cm2(UvCureStationPreset station) {
    switch (station) {
    case UvCureStationPreset::CrealityUw02Uw03:     return 22.0f;
    case UvCureStationPreset::StandardTurntable405: return 14.0f;
    case UvCureStationPreset::CompactBudgetBox:     return 8.0f;
    case UvCureStationPreset::DiyUvLampStrip:       return 4.5f;
    case UvCureStationPreset::DirectSunlight:       return 3.5f;
    case UvCureStationPreset::CustomIrradiance:     return 15.0f;
    }
    return 14.0f;
}

const char* uv_station_preset_name(UvCureStationPreset station) {
    switch (station) {
    case UvCureStationPreset::CrealityUw02Uw03:     return "Creality UW-02 / UW-03 (22 mW/cm²)";
    case UvCureStationPreset::StandardTurntable405: return "Standard 405nm Station (14 mW/cm²)";
    case UvCureStationPreset::CompactBudgetBox:     return "Compact / Budget UV Box (8 mW/cm²)";
    case UvCureStationPreset::DiyUvLampStrip:       return "DIY 405nm LED Lamp (4.5 mW/cm²)";
    case UvCureStationPreset::DirectSunlight:       return "Direct Sunlight (~3.5 mW/cm²)";
    case UvCureStationPreset::CustomIrradiance:     return "Custom UV Irradiance";
    }
    return "Standard 405nm Station";
}

const char* cure_method_name(CureMethod method) {
    switch (method) {
    case CureMethod::DryAirTurntable:       return "Dry Air (Turntable)";
    case CureMethod::WaterSubmerged:        return "Submerged in Water (O2-Free)";
    case CureMethod::HeatedUvChamber:       return "Heated UV Chamber (45-60 C)";
    case CureMethod::ManualFlipNoTurntable: return "Stationary Lamp / Manual Flip";
    }
    return "Dry Air (Turntable)";
}

const char* cure_part_geometry_name(CurePartGeometry geom) {
    switch (geom) {
    case CurePartGeometry::AutoFromModel:   return "Auto (From 3D Model)";
    case CurePartGeometry::SolidModel:      return "Solid Part";
    case CurePartGeometry::HollowVented:    return "Hollow (With Drain Holes)";
    case CurePartGeometry::ThinMiniature:   return "Thin-Walled / Miniature (<2mm)";
    case CurePartGeometry::ThickStructural: return "Thick Structural (>8mm)";
    }
    return "Auto (From 3D Model)";
}

const char* cure_target_goal_name(CureTargetGoal goal) {
    switch (goal) {
    case CureTargetGoal::BalancedStandard:      return "Balanced Everyday Cure";
    case CureTargetGoal::MaxStrengthFunctional: return "Max Mechanical Strength";
    case CureTargetGoal::LowYellowingClear:     return "Low-Yellowing / Cosmetic";
    }
    return "Balanced Everyday Cure";
}

std::string format_cure_duration(float seconds) {
    int total_s = std::max(0, static_cast<int>(std::round(seconds)));
    int mins = total_s / 60;
    int secs = total_s % 60;
    std::ostringstream ss;
    ss << mins << ":" << std::setw(2) << std::setfill('0') << secs
       << " (" << std::fixed << std::setprecision(1) << (seconds / 60.0f) << " min)";
    return ss.str();
}

PostCureEstimate estimate_post_cure_time(const PostCureInput& input) {
    PostCureEstimate out;

    // 1. Resolve active material profile (Blend -> Creality Preset -> Generic ResinType)
    ResinCureProfile prof;
    bool has_blend = false;
    for (const auto& c : input.resin_blend) {
        if (c.percent > 0.0f) { has_blend = true; break; }
    }
    if (has_blend) {
        prof = blend_resin_cure_profiles(input.resin_blend, &out.effective_blend_summary);
    } else if (input.creality_preset != CrealityResinPreset::GenericFromResinType) {
        prof = get_creality_resin_cure_profile(input.creality_preset);
        out.effective_blend_summary = prof.name;
    } else {
        prof = get_resin_cure_profile(input.resin_type);
        out.effective_blend_summary = prof.name;
    }
    out.water_cure_compatible = prof.water_cure_compatible;
    out.optimal_chamber_temp_c = prof.optimal_cure_temp_c;

    // 2. Pigment optical depth & yellowing modifier
    float pigment_dose_mult = 1.00f;
    float pigment_dp_mult   = 1.00f;
    float pigment_yellow_add = 0.0f;
    switch (input.pigment) {
    case ResinPigment::ClearTranslucent:
        pigment_dose_mult  = 0.85f;
        pigment_dp_mult    = 1.45f; // Deep optical penetration
        pigment_yellow_add = 0.35f; // Clear resin yellows visibly on over-cure!
        break;
    case ResinPigment::LightWhite:
        pigment_dose_mult  = 0.96f;
        pigment_dp_mult    = 1.08f;
        pigment_yellow_add = 0.25f;
        break;
    case ResinPigment::StandardGray:
        pigment_dose_mult  = 1.00f;
        pigment_dp_mult    = 1.00f;
        pigment_yellow_add = 0.00f;
        break;
    case ResinPigment::DarkBlack:
        pigment_dose_mult  = 1.28f; // Strong 405 nm photon absorption
        pigment_dp_mult    = 0.68f;
        pigment_yellow_add = -0.35f; // Black masks yellowing visually
        break;
    }
    out.effective_dp_mm = std::max(0.04f, prof.dp_mm * pigment_dp_mult);

    // 3. UV station irradiance (mW/cm^2)
    float uv_mw = (input.uv_station == UvCureStationPreset::CustomIrradiance)
        ? std::clamp(input.custom_uv_mw_cm2, 0.5f, 150.0f)
        : (input.custom_uv_mw_cm2 > 0.4f ? std::clamp(input.custom_uv_mw_cm2, 0.5f, 150.0f)
                                         : get_uv_station_default_irradiance_mw_cm2(input.uv_station));
    out.effective_uv_mw_cm2 = uv_mw;

    // 4. Model geometry analysis (characteristic thickness, isoperimetric complexity, size shadowing)
    float char_thick_mm = 3.0f;
    float psi = 1.24f; // Cube baseline
    float max_dim_mm = 0.0f;
    float min_dim_mm = 0.0f;
    if (input.has_model_metrics && input.model_volume_ml > 1e-4f && input.model_surface_area_mm2 > 1.0f) {
        double vol_mm3 = static_cast<double>(input.model_volume_ml) * 1000.0;
        double area_mm2 = static_cast<double>(input.model_surface_area_mm2);
        // Hydraulic slab thickness: for an infinite plate of thickness T, 2*V/A = T; for a sphere of diam D, 2*V/A = D/3.
        float geom_t = static_cast<float>((2.0 * vol_mm3) / area_mm2);
        // Isoperimetric complexity index: Psi = A / (4.83598 * V^(2/3)) >= 1.0 (1.0=sphere, 1.24=cube, >2.0=complex)
        double sphere_area = 4.83597586 * std::cbrt(vol_mm3 * vol_mm3);
        psi = static_cast<float>(std::clamp(area_mm2 / std::max(1.0, sphere_area), 1.0, 5.0));

        max_dim_mm = std::max({input.model_size_mm.x, input.model_size_mm.y, input.model_size_mm.z});
        min_dim_mm = std::min({input.model_size_mm.x, input.model_size_mm.y, input.model_size_mm.z});
        if (min_dim_mm > 0.2f) {
            geom_t = std::min(geom_t, min_dim_mm);
        }
        char_thick_mm = std::clamp(geom_t, 0.6f, 25.0f);
    }

    if (input.wall_thickness_mm > 0.1f) {
        char_thick_mm = std::clamp(input.wall_thickness_mm, 0.4f, 30.0f);
    }

    // Resolve effective geometry regime
    CurePartGeometry eff_geom = input.part_geometry;
    if (eff_geom == CurePartGeometry::AutoFromModel) {
        if (char_thick_mm < 2.0f) {
            eff_geom = CurePartGeometry::ThinMiniature;
            out.inferred_regime_label = "Auto -> Thin / Miniature";
        } else if (char_thick_mm > 8.0f) {
            eff_geom = CurePartGeometry::ThickStructural;
            out.inferred_regime_label = "Auto -> Thick Solid";
        } else {
            eff_geom = CurePartGeometry::SolidModel;
            out.inferred_regime_label = "Auto -> Standard Solid";
        }
    } else {
        out.inferred_regime_label = cure_part_geometry_name(eff_geom);
    }

    // Adjust characteristic thickness & interior guidance by geometry regime
    float cavity_mult = 1.00f;
    switch (eff_geom) {
    case CurePartGeometry::ThinMiniature:
        if (input.wall_thickness_mm <= 0.1f && !input.has_model_metrics) char_thick_mm = 1.4f;
        cavity_mult = 0.88f; // Thin sections cure fast and warp/embrittle if over-baked
        break;
    case CurePartGeometry::HollowVented:
        if (input.wall_thickness_mm <= 0.1f) char_thick_mm = std::clamp(char_thick_mm, 1.5f, 4.0f);
        cavity_mult = 1.05f;
        out.needs_interior_uv = true;
        break;
    case CurePartGeometry::ThickStructural:
        if (input.wall_thickness_mm <= 0.1f && !input.has_model_metrics) char_thick_mm = 10.0f;
        cavity_mult = 1.15f;
        break;
    case CurePartGeometry::SolidModel:
    case CurePartGeometry::AutoFromModel:
    default:
        cavity_mult = 1.00f;
        break;
    }
    out.effective_thickness_mm = char_thick_mm;
    out.surface_complexity_psi = psi;

    // Self-shadowing from intricate surface geometry & large chamber fill
    float shadow_mult = 1.0f + std::clamp((psi - 1.25f) * 0.085f, 0.0f, 0.25f);
    if (max_dim_mm > 85.0f) {
        shadow_mult *= (1.0f + std::clamp((max_dim_mm - 85.0f) / 300.0f, 0.0f, 0.14f));
    }
    // High-viscosity resins leave slightly thicker microscopic wash film in crevices (+0..6%)
    float visc_crevice_mult = 1.0f + std::clamp((prof.ref_viscosity_mpa_s - 250.0f) / 6000.0f, -0.02f, 0.06f);
    out.geometry_shadow_factor = shadow_mult * visc_crevice_mult;

    // 5. Target cure goal & print exposure green-state margin
    float goal_mult = 1.00f;
    switch (input.target_goal) {
    case CureTargetGoal::BalancedStandard:      goal_mult = 1.00f; break;
    case CureTargetGoal::MaxStrengthFunctional: goal_mult = 1.35f; break;
    case CureTargetGoal::LowYellowingClear:     goal_mult = 0.78f; break;
    }

    // Slightly under-exposed prints (-15%) need ~12% longer post-cure; over-exposed (+15%) need ~10% less
    float margin_clamped = std::clamp(input.print_exposure_margin_pct, -25.0f, 25.0f);
    float green_state_mult = std::clamp(1.0f - margin_clamped * 0.008f, 0.80f, 1.25f);

    // 6. Chamber temperature kinetics (Arrhenius radical mobility vs 22 C reference)
    float temp_c = std::clamp(input.chamber_temp_c, 10.0f, 65.0f);
    float effective_temp_for_dry = temp_c;
    float temp_kinetics_mult = std::clamp(1.0f - 0.0085f * (effective_temp_for_dry - 22.0f), 0.72f, 1.22f);

    // Method multipliers (reference = 1.00x Dry Air Turntable at temp_c)
    // Water submerged blocks O2 surface inhibition: cuts cure time more for O2-sensitive resins (Flex/Tough/ABS)
    float water_o2_relief = std::clamp(0.76f / std::max(0.85f, std::sqrt(prof.oxygen_inhibition_factor)), 0.60f, 0.80f);
    float heated_temp_c   = std::max(temp_c, prof.optimal_cure_temp_c);
    float heated_mult     = std::clamp(1.0f - 0.0095f * (heated_temp_c - 22.0f), 0.68f, 0.90f);
    float manual_mult     = 1.28f; // Stationary lamp needs manual flipping & extra margin

    float active_method_mult = 1.0f;
    switch (input.cure_method) {
    case CureMethod::DryAirTurntable:
        active_method_mult = temp_kinetics_mult;
        break;
    case CureMethod::WaterSubmerged:
        active_method_mult = water_o2_relief * std::clamp(1.0f - 0.005f * (temp_c - 22.0f), 0.82f, 1.12f);
        break;
    case CureMethod::HeatedUvChamber:
        active_method_mult = heated_mult;
        break;
    case CureMethod::ManualFlipNoTurntable:
        active_method_mult = manual_mult * temp_kinetics_mult;
        break;
    }

    // 7. Compute 3.0 mm reference time (seconds = Dose[J/cm^2] * 1000 / UV[mW/cm^2])
    float ref_dose_j = prof.base_dose_j_cm2 * pigment_dose_mult * cavity_mult *
                       out.geometry_shadow_factor * goal_mult * green_state_mult;
    float base_3mm_dry_s    = (ref_dose_j * 1000.0f / uv_mw) * temp_kinetics_mult;
    float base_3mm_water_s  = (ref_dose_j * 1000.0f / uv_mw) * water_o2_relief;
    float base_3mm_heated_s = (ref_dose_j * 1000.0f / uv_mw) * heated_mult;
    float base_3mm_active_s = (ref_dose_j * 1000.0f / uv_mw) * active_method_mult;

    // 8. Optical thickness attenuation parameters for the 8-wide AVX 1.0 / NEON kernel
    // Lower Dp (opaque/black/ceramic) -> steeper subsurface cure curve (larger c2, smaller w_sat)
    float dp_ratio = std::clamp(0.145f / out.effective_dp_mm, 0.55f, 2.20f);
    float c0 = 0.32f;
    float c1 = 0.44f;
    float c2 = 0.24f * dp_ratio;
    float w_sat = std::clamp(18.0f * out.effective_dp_mm, 1.4f, 4.5f);

    // Evaluate the 8-point AVX 1.0 / NEON curve across [1, 2, 3, 4, 6, 8, 10, 15] mm
    avx_eval_post_cure_curve(PostCureEstimate::kCurveThicknessMm.data(),
                             out.curve_cure_s.data(),
                             out.curve_dose_j_cm2.data(),
                             PostCureEstimate::kCurveThicknessMm.size(),
                             base_3mm_active_s, c0, c1, c2, w_sat, uv_mw);

    // Evaluate exact point values at effective_thickness_mm using the exact same formula
    auto eval_at_thickness = [&](float base_s) -> float {
        float t_in = out.effective_thickness_mm;
        float out_s = 0.0f, out_d = 0.0f;
        avx_eval_post_cure_curve(&t_in, &out_s, &out_d, 1, base_s, c0, c1, c2, w_sat, uv_mw);
        return out_s;
    };

    out.recommended_cure_s     = eval_at_thickness(base_3mm_active_s);
    out.dry_air_cure_s         = eval_at_thickness(base_3mm_dry_s);
    out.water_submerged_cure_s = eval_at_thickness(base_3mm_water_s);
    out.heated_chamber_cure_s  = eval_at_thickness(base_3mm_heated_s);
    out.effective_dose_j_cm2   = out.recommended_cure_s * uv_mw * 0.001f;

    // 9. Safe cure window, flip interval, staged cycles & yellowing/over-cure risk
    float yellow_sens = std::clamp(prof.yellowing_sensitivity + pigment_yellow_add, 0.05f, 1.15f);
    // Water cure slightly lowers yellowing due to oxygen exclusion + thermal dissipation
    if (input.cure_method == CureMethod::WaterSubmerged) {
        yellow_sens *= 0.80f;
    }
    out.yellowing_risk_index = std::clamp(yellow_sens * (goal_mult * 0.70f), 0.05f, 1.25f);

    float yellow_cap_ratio = std::clamp(2.45f - 0.85f * yellow_sens, 1.30f, 2.40f);
    float upper_ratio = std::min(prof.overcure_brittle_ratio, yellow_cap_ratio);
    out.safe_min_s = std::max(15.0f, out.recommended_cure_s * 0.74f);
    out.safe_max_s = std::max(out.recommended_cure_s * 1.15f, out.recommended_cure_s * upper_ratio);

    // Flip / cool-down interval
    if (input.cure_method == CureMethod::ManualFlipNoTurntable) {
        out.recommended_flip_interval_s = std::max(20.0f, out.recommended_cure_s * 0.25f);
    } else if (out.effective_thickness_mm >= 8.0f || out.recommended_cure_s >= 480.0f) {
        // Thick parts: staged 2-3 minute cycles with cool-down pause prevent exothermic cracking
        out.recommended_cycles = std::clamp(static_cast<int>(std::ceil(out.recommended_cure_s / 180.0f)), 2, 6);
        out.recommended_flip_interval_s = out.recommended_cure_s / static_cast<float>(out.recommended_cycles);
    } else {
        out.recommended_flip_interval_s = std::max(30.0f, out.recommended_cure_s * 0.50f);
    }

    // Risk assessment & actionable engineering advice
    std::ostringstream adv;
    int risk_score = 0;

    if (input.cure_method == CureMethod::WaterSubmerged && !prof.water_cure_compatible) {
        risk_score += 2;
        adv << "WATER-WASHABLE WARNING: Do NOT submerge Water-Washable resin in water while curing — "
               "water absorption causes swelling and delayed cracking! Dry thoroughly for 30+ min first, "
               "then cure in dry air (or use food-grade glycerin for O2-free curing). ";
    }

    if (eff_geom == CurePartGeometry::HollowVented) {
        risk_score += 1;
        adv << "HOLLOW PART: External UV cures the outer shell, but trapped uncured resin inside "
               "will outgas and split the model days later. Rinse interior 2x with IPA, dry fully, "
               "and insert a 405 nm UV LED snake/pen through drain holes for "
            << std::max(20, static_cast<int>(std::round(out.recommended_cure_s * 0.35f))) << "s. ";
    }

    if (out.effective_thickness_mm >= 8.0f && eff_geom != CurePartGeometry::HollowVented) {
        risk_score += 1;
        adv << "THICK SECTION (" << std::fixed << std::setprecision(1) << out.effective_thickness_mm
            << " mm): Run in " << out.recommended_cycles << " staged cycles of ~"
            << format_cure_duration(out.recommended_flip_interval_s)
            << " with a 2-min cool-down & flip between cycles to avoid exothermic stress cracking. ";
    }

    if (out.yellowing_risk_index >= 0.62f) {
        risk_score += 1;
        adv << "YELLOWING CAUTION: " << out.effective_blend_summary
            << " with selected pigment is prone to yellowing — do not exceed "
            << format_cure_duration(out.safe_max_s) << ". ";
    }

    if (input.cure_method == CureMethod::DryAirTurntable && prof.water_cure_compatible &&
        prof.oxygen_inhibition_factor >= 1.15f) {
        adv << "PRO TIP: This resin has high O2 surface inhibition (tacky feel in air). "
               "Submerged water-curing cuts time to " << format_cure_duration(out.water_submerged_cure_s)
            << " and eliminates surface tackiness. ";
    }

    if (input.uv_station == UvCureStationPreset::DirectSunlight) {
        adv << "SUNLIGHT: UV-A fluctuates with clouds & glass (window glass blocks ~50% UV). "
               "Rotate part every " << format_cure_duration(out.recommended_flip_interval_s)
            << " and avoid leaving thin parts in direct sun past "
            << format_cure_duration(out.safe_max_s) << ". ";
    }

    if (adv.str().empty()) {
        adv << "Wash thoroughly in IPA, let air-dry completely (no shiny wet spots before UV!), "
               "flip once at " << format_cure_duration(out.recommended_flip_interval_s)
            << " for uniform bottom curing. Safe window: "
            << format_cure_duration(out.safe_min_s) << " – " << format_cure_duration(out.safe_max_s) << ".";
    }

    out.risk_level = (risk_score >= 2) ? CureRiskLevel::High
                   : (risk_score == 1) ? CureRiskLevel::Moderate
                                       : CureRiskLevel::Low;
    out.advice = adv.str();
    return out;
}

} // namespace sandyr6
