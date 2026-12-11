#pragma once

#include "core/avx_math.hpp"
#include "core/slicer_cxdlpv4.hpp"

#include <array>
#include <string>

namespace stlclo {

// Geometric structural figures supported by the strength & thickness calculator
enum class StructuralShape : int {
    PlateBeam         = 0, // Flat Plate / Beam / Shelf (3-point bending + axial)
    BracketCantilever = 1, // Cantilever Arm / L-Bracket (fixed-end bending)
    HollowBox         = 2, // Hollow Box / Enclosure (wall panel bending + column wall)
    SolidCylinder     = 3, // Solid Cylinder / Rod / Dowel (thickness = diameter)
    HollowTube        = 4, // Hollow Tube / Pipe / Sleeve (outer D + wall t)
    ConeFrustum       = 5, // Cone / Frustum / Tapered Post (base D + top/wall t)
    HollowSphere      = 6, // Hollow Sphere / Dome / Shell (outer D + wall t)
    TorusRing         = 7  // Torus / Loop / Handle / Carabiner (outer D + tube diam t)
};

enum class StructuralLoadMode : int {
    Bending           = 0, // Transverse bending / shelf / arm / ring pull
    Compression       = 1, // Vertical crushing / column buckling / dome pressure
    Tension           = 2, // Direct axial pulling / loop tension
    CombinedWorstCase = 3  // Minimum (safest) of Bending, Compression, and Tension
};

enum class PrintOrientation : int {
    XY_InPlane     = 0, // Load parallel to build plate layers (1.00x strength)
    Angled45       = 1, // 45 deg tilted print (0.92x strength)
    Z_AcrossLayers = 2  // Load pulling across Z layer seams (0.82x strength)
};

enum class StructuralStatus : int {
    Pass     = 0, // Safe load >= target load and thickness >= min printable wall
    Marginal = 1, // Ultimate load >= target load, but below chosen safety factor
    Fail     = 2  // Would break or warp/fail to print reliably under target load
};

// Post-cured mechanical properties for 405 nm MSLA photopolymer resins
struct ResinStructuralProfile {
    ResinType type             = ResinType::Standard;
    const char* name           = "Standard Photopolymer";
    float tensile_mpa          = 42.0f;   // Post-cured ultimate tensile strength (MPa)
    float flexural_mpa         = 65.0f;   // Post-cured flexural strength (MPa)
    float compressive_mpa      = 70.0f;   // Post-cured compressive yield/crush strength (MPa)
    float modulus_e_mpa        = 1850.0f; // Young's / flexural modulus E (MPa)
    float elongation_pct       = 5.0f;    // Elongation at break (%)
    float min_wall_mm          = 1.2f;    // Minimum reliable printable MSLA wall thickness (mm)
    float recommended_sf       = 2.5f;    // Recommended safety factor (higher for brittle resins)
};

ResinStructuralProfile get_resin_structural_profile(ResinType type);
const char* structural_shape_name(StructuralShape shape);

// Helper to guess the closest StructuralShape from an object name & bounding box
StructuralShape guess_structural_shape(const std::string& name, const Vec3& size_mm);

struct StructuralCalcInput {
    ResinType resin_type         = ResinType::Standard;
    StructuralShape shape        = StructuralShape::PlateBeam;
    StructuralLoadMode load_mode = StructuralLoadMode::Bending;
    PrintOrientation orientation = PrintOrientation::Angled45;

    // Outer geometry dimensions (mm)
    float span_mm        = 50.0f; // Span / Length / Height (L)
    float width_mm       = 30.0f; // Width (W) or Outer Diameter (D_o)
    float height_mm      = 30.0f; // Third dimension (box height H)
    float thickness_mm   = 2.5f;  // Current wall thickness (or rod/torus cross-section diam)

    // Target working load & safety factor
    float target_load_kg = 2.0f;  // Desired safe load in kg (converted internally via 9.80665 N/kg)
    float safety_factor  = 0.0f;  // <= 0 uses resin's recommended_sf
};

struct StructuralCalcResult {
    static constexpr float kGravityMs2 = 9.80665f;

    StructuralStatus status = StructuralStatus::Pass;
    float safety_factor_used = 2.5f;
    float target_load_n      = 19.6133f;
    float target_load_kg     = 2.0f;

    // Adequate thickness recommendations (mm)
    float min_printable_wall_mm    = 1.2f; // Minimum anti-warp MSLA wall thickness (unloaded)
    float recommended_thickness_mm = 2.5f; // Adequate thickness to safely handle target_load
    float max_physical_thickness_mm = 15.0f;
    bool exceeds_solid_limit       = false; // True if even a solid section can't safely carry target load

    // Load capacities at CURRENT input.thickness_mm (Safe = Ultimate / SF)
    float safe_bending_n      = 0.0f, safe_bending_kg      = 0.0f;
    float ult_bending_n       = 0.0f, ult_bending_kg       = 0.0f;
    float safe_compression_n  = 0.0f, safe_compression_kg  = 0.0f;
    float ult_compression_n   = 0.0f, ult_compression_kg   = 0.0f;
    float safe_tension_n      = 0.0f, safe_tension_kg      = 0.0f;
    float ult_tension_n       = 0.0f, ult_tension_kg       = 0.0f;

    // Governing capacity for selected load_mode (headline numbers in N and kg)
    float governing_safe_n    = 0.0f, governing_safe_kg    = 0.0f;
    float governing_ult_n     = 0.0f, governing_ult_kg     = 0.0f;
    float achieved_sf         = 0.0f; // governing_ult_n / target_load_n
    float deflection_at_safe_mm = 0.0f; // Elastic deflection under governing safe load (mm)

    // 8-point AVX 1.0 / NEON thickness-vs-load curve (N & kg)
    std::array<float, 8> curve_thickness_mm{};
    std::array<float, 8> curve_safe_n{};
    std::array<float, 8> curve_safe_kg{};

    std::string governing_mode_label;
    std::string advice;
};

StructuralCalcResult evaluate_structural_capacity(const StructuralCalcInput& input);

} // namespace stlclo
