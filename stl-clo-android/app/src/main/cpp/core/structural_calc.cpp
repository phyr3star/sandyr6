#include "core/structural_calc.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>

namespace stlclo {

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kG  = StructuralCalcResult::kGravityMs2; // 9.80665 N/kg

struct ModeLoads {
    float bend_ult_n = 0.0f;
    float comp_ult_n = 0.0f;
    float tens_ult_n = 0.0f;
    float deflect_per_n_mm = 0.0f; // Elastic deflection (mm) per 1 N of bending load
};

// Forward strength-of-materials solver for a given thickness `t_mm` (all units mm & MPa -> N!)
ModeLoads compute_ultimate_loads_n(StructuralShape shape,
                                   float span_mm, float width_mm, float height_mm, float t_mm,
                                   float sig_t, float sig_f, float sig_c, float mod_e)
{
    ModeLoads out;
    const float L = std::max(1.0f, span_mm);
    const float W = std::max(1.0f, width_mm);
    const float H = std::max(1.0f, height_mm);
    const float t = std::max(0.10f, t_mm);

    switch (shape) {
    case StructuralShape::PlateBeam: {
        // Rectangular plate/beam W x t over span L (3-point bending + Euler-limited axial compression + tension)
        out.bend_ult_n = (2.0f * sig_f * W * t * t) / (3.0f * L);
        const float I = (W * t * t * t) / 12.0f;
        out.deflect_per_n_mm = (L * L * L) / std::max(1e-3f, 48.0f * mod_e * I);
        const float f_crush = sig_c * W * t;
        const float f_buck  = (kPi * kPi * mod_e * I) / (L * L);
        out.comp_ult_n = std::min(f_crush, f_buck);
        out.tens_ult_n = sig_t * W * t;
        break;
    }
    case StructuralShape::BracketCantilever: {
        // Fixed-end cantilever arm of length L, width W, thickness t (4x harsher bending than 3-pt beam)
        out.bend_ult_n = (sig_f * W * t * t) / (6.0f * L);
        const float I = (W * t * t * t) / 12.0f;
        out.deflect_per_n_mm = (L * L * L) / std::max(1e-3f, 3.0f * mod_e * I);
        const float f_crush = sig_c * W * t;
        const float f_buck  = (kPi * kPi * mod_e * I) / (4.0f * L * L); // Cantilever K=2
        out.comp_ult_n = std::min(f_crush, f_buck);
        out.tens_ult_n = sig_t * W * t;
        break;
    }
    case StructuralShape::HollowBox: {
        // Hollow rectangular box L x W x H with wall thickness t
        const float t_max = 0.5f * std::min({L, W, H});
        const float tc = std::min(t, t_max);
        const float S = std::max(1.0f, std::min(L, W));
        const float B = std::max(L, W);
        // Clamped face panel bending (conservative 0.75 factor for printed corner stress concentration)
        out.bend_ult_n = (0.75f * (4.0f / 3.0f) * sig_f * B * tc * tc) / S;
        const float I_panel = (B * tc * tc * tc) / 12.0f;
        out.deflect_per_n_mm = (S * S * S) / std::max(1e-3f, 192.0f * mod_e * I_panel);

        // Perimeter wall axial compression + thin-plate wall buckling (k=4, nu=0.36)
        const float inner_l = std::max(0.0f, L - 2.0f * tc);
        const float inner_w = std::max(0.0f, W - 2.0f * tc);
        const float A_wall = std::max(0.01f, L * W - inner_l * inner_w);
        const float f_crush = sig_c * A_wall;
        const float sigma_buck = 3.78f * mod_e * (tc / H) * (tc / H);
        const float f_buck = sigma_buck * A_wall;
        out.comp_ult_n = std::min(f_crush, f_buck);
        out.tens_ult_n = sig_t * A_wall;
        break;
    }
    case StructuralShape::SolidCylinder: {
        // Solid cylinder / rod / pin: thickness `t` is the rod diameter D, `L` is length/height
        const float D = t;
        const float D2 = D * D;
        const float D3 = D2 * D;
        const float I = (kPi * D2 * D2) / 64.0f;
        const float A = 0.25f * kPi * D2;
        out.bend_ult_n = (kPi * sig_f * D3) / (8.0f * L);
        out.deflect_per_n_mm = (L * L * L) / std::max(1e-3f, 48.0f * mod_e * I);
        const float f_crush = sig_c * A;
        const float f_buck  = (kPi * kPi * mod_e * I) / (L * L);
        out.comp_ult_n = std::min(f_crush, f_buck);
        out.tens_ult_n = sig_t * A;
        break;
    }
    case StructuralShape::HollowTube: {
        // Hollow cylinder/pipe: outer diam D_o = W, wall thickness t <= D_o/2, length L
        const float Do = W;
        const float tc = std::min(t, Do * 0.5f);
        const float Di = std::max(0.0f, Do - 2.0f * tc);
        const float Do2 = Do * Do, Di2 = Di * Di;
        const float Do4 = Do2 * Do2, Di4 = Di2 * Di2;
        const float I = (kPi / 64.0f) * (Do4 - Di4);
        const float Z = (2.0f * I) / Do;
        const float A = 0.25f * kPi * (Do2 - Di2);
        out.bend_ult_n = (4.0f * sig_f * Z) / L;
        out.deflect_per_n_mm = (L * L * L) / std::max(1e-3f, 48.0f * mod_e * std::max(1e-4f, I));
        const float f_crush = sig_c * A;
        const float f_buck  = (kPi * kPi * mod_e * I) / (L * L);
        // Local thin-wall Brazier/shell buckling limit for very thin tubes
        const float sigma_local = 0.30f * mod_e * (tc / std::max(0.5f, Do * 0.5f));
        out.comp_ult_n = std::min({f_crush, f_buck, sigma_local * A});
        out.tens_ult_n = sig_t * A;
        break;
    }
    case StructuralShape::ConeFrustum: {
        // Cone / frustum / tapered post: base diameter D_b = W, top/neck diameter D_t = min(t, W), height L
        const float Db = W;
        const float Dt = std::clamp(t, 0.2f, Db);
        const float De = 0.5f * (Db + Dt);
        const float Dmin = std::min(Db, Dt);
        const float I_eff = (kPi * De * De * De * De) / 64.0f;
        const float A_min = 0.25f * kPi * Dmin * Dmin;
        // Cantilever side load at tip (checked at base and mid-taper)
        const float f_base = (kPi * sig_f * Db * Db * Db) / (32.0f * L);
        const float f_mid  = (kPi * sig_f * De * De * De) / (16.0f * L);
        out.bend_ult_n = std::min(f_base, f_mid);
        out.deflect_per_n_mm = (L * L * L) / std::max(1e-3f, 3.0f * mod_e * I_eff);
        const float f_crush = sig_c * A_min;
        const float f_buck  = (kPi * kPi * mod_e * I_eff) / (L * L);
        out.comp_ult_n = std::min(f_crush, f_buck);
        out.tens_ult_n = sig_t * A_min;
        break;
    }
    case StructuralShape::HollowSphere: {
        // Hollow sphere / dome: outer diameter D = W, wall thickness t <= D/2
        const float D = W;
        const float tc = std::min(t, D * 0.5f);
        // Knockdown Zoelly thin-shell buckling (0.35 knockdown for printed shells) + membrane crushing
        const float f_buck = 0.466f * mod_e * tc * tc;
        const float f_mem  = 0.5f * kPi * D * tc * sig_c;
        const float f_ind  = 0.5f * kPi * D * tc * sig_f * std::sqrt(tc / D);
        out.bend_ult_n = std::min(f_buck, f_ind);
        out.comp_ult_n = std::min(f_buck, f_mem);
        out.tens_ult_n = kPi * std::max(0.2f, D - tc) * tc * sig_t;
        // Point-load elastic shell stiffness: delta = F * R * sqrt(3(1-nu^2)) / (4 E t^2)
        out.deflect_per_n_mm = (0.404f * (D * 0.5f)) / std::max(1e-3f, mod_e * tc * tc);
        break;
    }
    case StructuralShape::TorusRing: {
        // Closed circular ring / handle / carabiner: outer diam D = W, cross-section diam t
        const float D = W;
        const float tc = std::min(t, D * 0.475f);
        const float Dm = std::max(tc, D - tc);
        const float f_ring_f = (kPi * kPi * sig_f * tc * tc * tc) / (16.0f * Dm);
        const float f_ring_c = (kPi * kPi * sig_c * tc * tc * tc) / (16.0f * Dm);
        const float f_tens2  = 0.5f * kPi * tc * tc * sig_t; // 2 cross-section legs
        const float f_comp2  = 0.5f * kPi * tc * tc * sig_c;
        out.bend_ult_n = std::min(f_ring_f, f_tens2);
        out.comp_ult_n = std::min(f_ring_c, f_comp2);
        out.tens_ult_n = std::min(f_ring_f, f_tens2);
        // Ring ovalization deflection under diametral load: delta = 0.149 * F * R^3 / (E * I)
        const float R = Dm * 0.5f;
        const float I = (kPi * tc * tc * tc * tc) / 64.0f;
        out.deflect_per_n_mm = (0.149f * R * R * R) / std::max(1e-4f, mod_e * I);
        break;
    }
    }
    return out;
}

float pick_mode_ultimate(const ModeLoads& m, StructuralLoadMode mode) {
    switch (mode) {
    case StructuralLoadMode::Bending:           return m.bend_ult_n;
    case StructuralLoadMode::Compression:       return m.comp_ult_n;
    case StructuralLoadMode::Tension:           return m.tens_ult_n;
    case StructuralLoadMode::CombinedWorstCase: return std::min({m.bend_ult_n, m.comp_ult_n, m.tens_ult_n});
    }
    return m.bend_ult_n;
}

} // namespace

ResinStructuralProfile get_resin_structural_profile(ResinType type) {
    switch (type) {
    case ResinType::Standard:
        return {type, "Standard Photopolymer",        42.0f, 65.0f,  70.0f, 1850.0f,  5.0f, 1.2f, 2.5f};
    case ResinType::PlantBased:
        return {type, "Plant-Based / Eco (Soybean)",  36.0f, 55.0f,  62.0f, 1500.0f,  7.0f, 1.4f, 2.5f};
    case ResinType::AbsLike:
        return {type, "ABS-Like (Tough Rigid)",       48.0f, 72.0f,  78.0f, 1950.0f, 18.0f, 1.0f, 2.0f};
    case ResinType::WaterWashable:
        return {type, "Water-Washable",               34.0f, 52.0f,  58.0f, 1650.0f,  4.0f, 1.5f, 2.8f};
    case ResinType::FastHighSpeed:
        return {type, "Fast / High-Speed (8K Rapid)", 40.0f, 60.0f,  66.0f, 1750.0f,  6.0f, 1.2f, 2.5f};
    case ResinType::ToughEngineering:
        return {type, "Tough / Engineering (Nylon)",  56.0f, 82.0f,  88.0f, 2200.0f, 32.0f, 0.9f, 1.8f};
    case ResinType::FlexibleTpu:
        return {type, "Flexible / Elastomeric (TPU)", 14.0f, 18.0f,  22.0f,   95.0f, 95.0f, 1.8f, 2.0f};
    case ResinType::CeramicFilled:
        return {type, "Ceramic-Filled / High-Density",52.0f, 88.0f, 115.0f, 3800.0f,  2.0f, 1.4f, 3.0f};
    case ResinType::CastableJewelry:
        return {type, "Castable / Jewelry Wax-Resin", 20.0f, 32.0f,  36.0f,  850.0f,  3.0f, 1.0f, 3.0f};
    }
    return get_resin_structural_profile(ResinType::Standard);
}

const char* structural_shape_name(StructuralShape shape) {
    switch (shape) {
    case StructuralShape::PlateBeam:         return "Flat Plate / Beam / Shelf";
    case StructuralShape::BracketCantilever: return "Cantilever Arm / L-Bracket";
    case StructuralShape::HollowBox:         return "Hollow Box / Enclosure";
    case StructuralShape::SolidCylinder:     return "Solid Cylinder / Rod / Pin";
    case StructuralShape::HollowTube:        return "Hollow Tube / Pipe / Sleeve";
    case StructuralShape::ConeFrustum:       return "Cone / Frustum / Tapered Post";
    case StructuralShape::HollowSphere:      return "Hollow Sphere / Dome / Shell";
    case StructuralShape::TorusRing:         return "Torus / Ring / Handle";
    }
    return "Flat Plate / Beam / Shelf";
}

StructuralShape guess_structural_shape(const std::string& name, const Vec3& size_mm) {
    std::string low = name;
    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    if (low.find("torus") != std::string::npos || low.find("ring") != std::string::npos ||
        low.find("handle") != std::string::npos)   return StructuralShape::TorusRing;
    if (low.find("sphere") != std::string::npos || low.find("dome") != std::string::npos ||
        low.find("ball") != std::string::npos)     return StructuralShape::HollowSphere;
    if (low.find("tube") != std::string::npos || low.find("pipe") != std::string::npos)
        return StructuralShape::HollowTube;
    if (low.find("cone") != std::string::npos || low.find("frustum") != std::string::npos)
        return StructuralShape::ConeFrustum;
    if (low.find("cyl") != std::string::npos || low.find("rod") != std::string::npos ||
        low.find("pin") != std::string::npos)      return StructuralShape::SolidCylinder;
    if (low.find("bracket") != std::string::npos || low.find("arm") != std::string::npos)
        return StructuralShape::BracketCantilever;
    if (low.find("plate") != std::string::npos || low.find("beam") != std::string::npos ||
        low.find("shelf") != std::string::npos)    return StructuralShape::PlateBeam;
    if (low.find("box") != std::string::npos || low.find("block") != std::string::npos ||
        low.find("case") != std::string::npos)     return StructuralShape::HollowBox;

    // Geometry-aspect fallback: thin flat objects default to PlateBeam, boxy ones to HollowBox
    float min_d = std::min({size_mm.x, size_mm.y, size_mm.z});
    float max_d = std::max({size_mm.x, size_mm.y, size_mm.z});
    if (max_d > 1e-3f && (min_d / max_d) < 0.25f) return StructuralShape::PlateBeam;
    return StructuralShape::HollowBox;
}

StructuralCalcResult evaluate_structural_capacity(const StructuralCalcInput& input) {
    const ResinStructuralProfile prof = get_resin_structural_profile(input.resin_type);

    // 1. Anisotropy orientation factor (Z-layer bonding vs continuous XY plane)
    float orient_mul = 1.00f;
    switch (input.orientation) {
    case PrintOrientation::XY_InPlane:     orient_mul = 1.00f; break;
    case PrintOrientation::Angled45:       orient_mul = 0.92f; break;
    case PrintOrientation::Z_AcrossLayers: orient_mul = 0.82f; break;
    }

    const float sig_t = prof.tensile_mpa     * orient_mul;
    const float sig_f = prof.flexural_mpa    * orient_mul;
    const float sig_c = prof.compressive_mpa * (0.5f + 0.5f * orient_mul); // compression is less layer-sensitive
    const float mod_e = prof.modulus_e_mpa;

    const float span_mm   = std::clamp(input.span_mm,   2.0f, 400.0f);
    const float width_mm  = std::clamp(input.width_mm,  2.0f, 400.0f);
    const float height_mm = std::clamp(input.height_mm, 2.0f, 400.0f);
    const float sf = (input.safety_factor >= 1.0f)
        ? std::clamp(input.safety_factor, 1.0f, 10.0f)
        : prof.recommended_sf;
    const float target_kg = std::clamp(input.target_load_kg, 0.01f, 5000.0f);
    const float target_n  = target_kg * kG;

    // Max physically meaningful thickness for this geometric figure
    float max_t = 50.0f;
    switch (input.shape) {
    case StructuralShape::HollowBox:
        max_t = 0.5f * std::min({span_mm, width_mm, height_mm});
        break;
    case StructuralShape::HollowTube:
    case StructuralShape::HollowSphere:
        max_t = 0.5f * width_mm;
        break;
    case StructuralShape::TorusRing:
        max_t = 0.475f * width_mm;
        break;
    case StructuralShape::ConeFrustum:
        max_t = width_mm;
        break;
    case StructuralShape::SolidCylinder:
    case StructuralShape::PlateBeam:
    case StructuralShape::BracketCantilever:
        max_t = std::max(40.0f, width_mm);
        break;
    }
    max_t = std::max(0.5f, max_t);

    const float cur_t = std::clamp(input.thickness_mm, 0.2f, max_t);

    // Minimum anti-warp printable wall thickness (scales gently with largest unsupported span)
    const float char_span = (input.shape == StructuralShape::HollowSphere ||
                             input.shape == StructuralShape::HollowTube ||
                             input.shape == StructuralShape::TorusRing)
        ? width_mm : std::max(span_mm, width_mm);
    const float warp_floor = (input.shape == StructuralShape::SolidCylinder)
        ? std::max(prof.min_wall_mm * 1.5f, span_mm / 35.0f)
        : std::max(prof.min_wall_mm, char_span / 35.0f);

    StructuralCalcResult out;
    out.safety_factor_used        = sf;
    out.target_load_kg            = target_kg;
    out.target_load_n             = target_n;
    out.min_printable_wall_mm     = std::min(max_t, std::round(warp_floor * 10.0f) / 10.0f);
    out.max_physical_thickness_mm = max_t;

    // 2. Forward capacity at current thickness (in Newtons & Kilograms)
    const ModeLoads cur_loads = compute_ultimate_loads_n(
        input.shape, span_mm, width_mm, height_mm, cur_t, sig_t, sig_f, sig_c, mod_e);

    out.ult_bending_n      = cur_loads.bend_ult_n;
    out.ult_bending_kg     = cur_loads.bend_ult_n / kG;
    out.safe_bending_n     = cur_loads.bend_ult_n / sf;
    out.safe_bending_kg    = out.safe_bending_n / kG;

    out.ult_compression_n  = cur_loads.comp_ult_n;
    out.ult_compression_kg = cur_loads.comp_ult_n / kG;
    out.safe_compression_n = cur_loads.comp_ult_n / sf;
    out.safe_compression_kg= out.safe_compression_n / kG;

    out.ult_tension_n      = cur_loads.tens_ult_n;
    out.ult_tension_kg     = cur_loads.tens_ult_n / kG;
    out.safe_tension_n     = cur_loads.tens_ult_n / sf;
    out.safe_tension_kg    = out.safe_tension_n / kG;

    out.governing_ult_n  = pick_mode_ultimate(cur_loads, input.load_mode);
    out.governing_ult_kg = out.governing_ult_n / kG;
    out.governing_safe_n = out.governing_ult_n / sf;
    out.governing_safe_kg= out.governing_safe_n / kG;
    out.achieved_sf      = (target_n > 1e-5f) ? (out.governing_ult_n / target_n) : sf;
    out.deflection_at_safe_mm = out.governing_safe_n * cur_loads.deflect_per_n_mm;

    switch (input.load_mode) {
    case StructuralLoadMode::Bending:           out.governing_mode_label = "Bending / Flexural"; break;
    case StructuralLoadMode::Compression:       out.governing_mode_label = "Compression / Buckling"; break;
    case StructuralLoadMode::Tension:           out.governing_mode_label = "Axial Tension / Pull"; break;
    case StructuralLoadMode::CombinedWorstCase:
        if (cur_loads.bend_ult_n <= cur_loads.comp_ult_n && cur_loads.bend_ult_n <= cur_loads.tens_ult_n)
            out.governing_mode_label = "Worst-Case (Bending)";
        else if (cur_loads.comp_ult_n <= cur_loads.tens_ult_n)
            out.governing_mode_label = "Worst-Case (Compression)";
        else
            out.governing_mode_label = "Worst-Case (Tension)";
        break;
    }

    // 3. Inverse solver: find adequate thickness `recommended_thickness_mm` for target_load at safety_factor
    const ModeLoads max_loads = compute_ultimate_loads_n(
        input.shape, span_mm, width_mm, height_mm, max_t, sig_t, sig_f, sig_c, mod_e);
    const float max_safe_n = pick_mode_ultimate(max_loads, input.load_mode) / sf;

    if (max_safe_n < target_n) {
        out.exceeds_solid_limit = true;
        out.recommended_thickness_mm = max_t;
    } else {
        float lo = out.min_printable_wall_mm;
        float hi = max_t;
        const float lo_safe = pick_mode_ultimate(
            compute_ultimate_loads_n(input.shape, span_mm, width_mm, height_mm, lo, sig_t, sig_f, sig_c, mod_e),
            input.load_mode) / sf;
        if (lo_safe >= target_n) {
            out.recommended_thickness_mm = lo;
        } else {
            for (int it = 0; it < 36; ++it) {
                float mid = 0.5f * (lo + hi);
                float mid_safe = pick_mode_ultimate(
                    compute_ultimate_loads_n(input.shape, span_mm, width_mm, height_mm, mid, sig_t, sig_f, sig_c, mod_e),
                    input.load_mode) / sf;
                if (mid_safe >= target_n) hi = mid;
                else                      lo = mid;
            }
            // Round up conservatively to nearest 0.1 mm
            out.recommended_thickness_mm = std::min(max_t, std::ceil(hi * 10.0f) / 10.0f);
        }
    }

    // Status classification
    if (cur_t < out.min_printable_wall_mm - 1e-3f || out.governing_ult_n < target_n) {
        out.status = StructuralStatus::Fail;
    } else if (out.governing_safe_n < target_n) {
        out.status = StructuralStatus::Marginal;
    } else {
        out.status = StructuralStatus::Pass;
    }

    // 4. 8-point AVX 1.0 / NEON thickness-vs-load curve (Newtons & Kilograms)
    const float t_hi = std::min(max_t, std::max({5.0f, cur_t * 1.6f, out.recommended_thickness_mm * 1.35f}));
    const float t_lo = std::min(t_hi * 0.25f, std::max(0.6f, out.min_printable_wall_mm * 0.75f));
    alignas(32) float batch_t[8] = {};
    alignas(32) float batch_n[8] = {};
    alignas(32) float batch_kg[8] = {};
    for (int i = 0; i < 8; ++i) {
        float u = static_cast<float>(i) / 7.0f;
        float tv = t_lo + (t_hi - t_lo) * u;
        batch_t[i] = std::clamp(std::round(tv * 10.0f) / 10.0f, 0.4f, max_t);
        out.curve_thickness_mm[i] = batch_t[i];
    }

    // Select exact AVX 1.0 vectorized kernel coefficients for this geometric figure
    int curve_kind = 0;
    float param_d = width_mm;
    float k_quad = 0.0f, k_lin = 0.0f, k_buck = 0.0f;

    switch (input.shape) {
    case StructuralShape::PlateBeam:
        curve_kind = 0;
        k_quad = (2.0f * sig_f * width_mm) / (3.0f * span_mm);
        k_lin  = (input.load_mode == StructuralLoadMode::Tension)     ? (sig_t * width_mm)
               : (input.load_mode == StructuralLoadMode::Compression) ? (sig_c * width_mm)
               : (input.load_mode == StructuralLoadMode::CombinedWorstCase ? (sig_t * width_mm) : 0.0f);
        if (input.load_mode == StructuralLoadMode::Tension || input.load_mode == StructuralLoadMode::Compression) {
            k_quad = 1e9f; // let linear axial strength govern
        }
        break;
    case StructuralShape::BracketCantilever:
        curve_kind = 0;
        k_quad = (sig_f * width_mm) / (6.0f * span_mm);
        k_lin  = (input.load_mode == StructuralLoadMode::Tension)     ? (sig_t * width_mm)
               : (input.load_mode == StructuralLoadMode::Compression) ? (sig_c * width_mm) : 0.0f;
        if (input.load_mode == StructuralLoadMode::Tension || input.load_mode == StructuralLoadMode::Compression) {
            k_quad = 1e9f;
        }
        break;
    case StructuralShape::HollowBox: {
        curve_kind = 0;
        const float S = std::max(1.0f, std::min(span_mm, width_mm));
        const float B = std::max(span_mm, width_mm);
        k_quad = (sig_f * B) / S; // 0.75 * 4/3 = 1.0
        k_lin  = 2.0f * (span_mm + width_mm) * ((input.load_mode == StructuralLoadMode::Compression) ? sig_c : sig_t);
        if (input.load_mode == StructuralLoadMode::Bending) k_lin = 0.0f;
        if (input.load_mode == StructuralLoadMode::Tension) k_quad = 1e9f;
        break;
    }
    case StructuralShape::HollowTube:
        curve_kind = 1;
        param_d = width_mm;
        k_quad = (kPi * sig_f) / (8.0f * width_mm * span_mm);
        k_lin  = 0.25f * kPi * ((input.load_mode == StructuralLoadMode::Compression) ? sig_c : sig_t);
        if (input.load_mode == StructuralLoadMode::Bending) k_lin = 0.0f;
        if (input.load_mode == StructuralLoadMode::Tension || input.load_mode == StructuralLoadMode::Compression) {
            k_quad = 1e9f;
        }
        break;
    case StructuralShape::SolidCylinder:
        curve_kind = 2;
        k_quad = (kPi * sig_f) / (8.0f * span_mm);
        k_lin  = 0.25f * kPi * ((input.load_mode == StructuralLoadMode::Compression) ? sig_c : sig_t);
        k_buck = (kPi * kPi * kPi * mod_e) / (64.0f * span_mm * span_mm);
        if (input.load_mode == StructuralLoadMode::Bending) { k_lin = 0.0f; k_buck = 0.0f; }
        if (input.load_mode == StructuralLoadMode::Tension) { k_quad = 1e9f; k_buck = 0.0f; }
        if (input.load_mode == StructuralLoadMode::Compression) { k_quad = 1e9f; }
        break;
    case StructuralShape::ConeFrustum:
        curve_kind = 2;
        k_quad = (kPi * sig_f) / (16.0f * span_mm);
        k_lin  = 0.25f * kPi * ((input.load_mode == StructuralLoadMode::Compression) ? sig_c : sig_t);
        k_buck = (kPi * kPi * kPi * mod_e) / (64.0f * span_mm * span_mm);
        if (input.load_mode == StructuralLoadMode::Bending) { k_lin = 0.0f; k_buck = 0.0f; }
        if (input.load_mode == StructuralLoadMode::Tension) { k_quad = 1e9f; k_buck = 0.0f; }
        break;
    case StructuralShape::HollowSphere:
        curve_kind = 3;
        param_d = width_mm;
        k_quad = 0.466f * mod_e;
        k_lin  = (input.load_mode == StructuralLoadMode::Tension)
            ? (kPi * width_mm * sig_t)
            : (0.5f * kPi * width_mm * sig_c);
        if (input.load_mode == StructuralLoadMode::Tension) k_quad = 1e9f;
        break;
    case StructuralShape::TorusRing:
        curve_kind = 4;
        param_d = width_mm;
        k_quad = (kPi * kPi * ((input.load_mode == StructuralLoadMode::Compression) ? sig_c : sig_f)) / 16.0f;
        k_lin  = 0.5f * kPi * ((input.load_mode == StructuralLoadMode::Compression) ? sig_c : sig_t);
        break;
    }

    avx_eval_structural_load_curve(batch_t, batch_n, batch_kg, 8,
                                   curve_kind, param_d, k_quad, k_lin, k_buck, 1.0f / sf);
    for (int i = 0; i < 8; ++i) {
        out.curve_safe_n[i]  = batch_n[i];
        out.curve_safe_kg[i] = batch_kg[i];
    }

    // 5. Practical engineering advice
    std::ostringstream adv;
    if (out.exceeds_solid_limit) {
        adv << "Target load (" << target_kg << " kg / " << static_cast<int>(std::round(target_n))
            << " N) exceeds even a solid " << prof.name << " section at SF=" << sf
            << ". Increase outer dimensions or switch to ABS-Like / Tough Engineering resin. ";
    } else if (cur_t < out.min_printable_wall_mm - 1e-3f) {
        adv << "Current thickness (" << cur_t << " mm) is below the minimum anti-warp MSLA wall ("
            << out.min_printable_wall_mm << " mm) for " << prof.name << ". ";
    } else if (out.status == StructuralStatus::Fail) {
        adv << "Current thickness (" << cur_t << " mm) would break under " << target_kg
            << " kg! Thicken to at least " << out.recommended_thickness_mm << " mm. ";
    } else if (out.status == StructuralStatus::Marginal) {
        adv << "Holds statically but below SF=" << sf << " (achieved SF="
            << std::round(out.achieved_sf * 10.0f) / 10.0f << "). Thicken to "
            << out.recommended_thickness_mm << " mm for reliable safety margin. ";
    } else {
        adv << "Adequate! Handles up to " << std::round(out.governing_safe_kg * 10.0f) / 10.0f
            << " kg (" << std::round(out.governing_safe_n * 10.0f) / 10.0f
            << " N) safely at SF=" << sf << ". ";
    }

    if (input.resin_type == ResinType::WaterWashable || input.resin_type == ResinType::CeramicFilled) {
        adv << "Brittle resin: avoid sharp 90 deg internal corners (add fillets) and shock loads. ";
    } else if (input.resin_type == ResinType::FlexibleTpu) {
        adv << "Elastomeric TPU bends far before breaking — expect high elastic deflection. ";
    }
    if (input.orientation == PrintOrientation::Z_AcrossLayers) {
        adv << "Tip: tilting 30-45 deg or orienting load along XY raises strength by +12-22%.";
    }
    out.advice = adv.str();
    return out;
}

} // namespace stlclo
