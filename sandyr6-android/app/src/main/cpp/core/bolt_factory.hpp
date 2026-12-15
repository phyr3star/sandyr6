#pragma once

#include "core/mesh.hpp"

#include <string>

namespace sandyr6 {

enum class BoltPartKind : int {
    Bolt = 0,         // Male threaded bolt / rod (with optional head & shank)
    ThreadCutter = 1, // Male cutter mesh with resin clearance + optional 45° entry chamfer for CSG Subtract (A-B)
    Nut = 2           // Female hex nut with internal helical threads + entry chamfers
};

enum class BoltHeadType : int {
    Hex = 0,
    SocketCap = 1,
    Countersunk = 2,
    Pan = 3,
    None = 4
};

enum class BoltPreset : int {
    M3 = 0,
    M4 = 1,
    M5 = 2,
    M6 = 3,
    M8 = 4,
    M10 = 5,
    M12 = 6,
    QuarterInch20 = 7, // 1/4"-20 UNC camera/tripod mount
    Custom = 8
};

enum class BoltResinFit : int {
    Nominal = 0,        // 0.00 mm (exact CAD)
    StandardUV = 1,     // +0.12 mm radial for ThreadCutter/Nut, -0.06 mm for printed Bolt
    PlantBasedPLA = 2,  // +0.16 mm radial for ThreadCutter/Nut, -0.08 mm for printed Bolt (viscosity + hygroscopic)
    AbsLikeTough = 3,   // +0.10 mm radial for ThreadCutter/Nut, -0.05 mm for printed Bolt
    Custom = 4
};

struct BoltParams {
    BoltPartKind part_kind = BoltPartKind::Bolt;
    BoltHeadType head_type = BoltHeadType::Hex;

    // Metric / UNC geometry in millimeters (mm), Z-up
    float major_diameter_mm = 6.0f;   // Nominal outer thread diameter (e.g. 6.0 for M6)
    float pitch_mm = 1.0f;            // Axial advance per 360° turn (e.g. 1.0 for M6)
    float thread_length_mm = 14.0f;   // Length of threaded section (or nut height for Nut)
    float shank_length_mm = 0.0f;     // Unthreaded cylindrical neck between thread and head

    // Head / Nut outer dimensions (0.0f => automatic ISO 4014 / 4762 / 4032 proportions)
    float head_diameter_mm = 0.0f;    // Across-flats for Hex/Nut, or OD for Cap/Pan/Countersunk
    float head_height_mm = 0.0f;      // Head thickness (ignored for Nut; uses thread_length_mm or auto)

    // Resin-aware thread profile tuning
    float clearance_mm = 0.0f;        // Radial offset (+ expands female cutter/nut bore; - shrinks male bolt)
    float crest_flat_ratio = 0.16f;   // 0.08..0.30 flat crest & root fraction (prevents brittle V-notch cracks)
    bool add_entry_chamfer = true;    // 45° funnel flare on ThreadCutter top, or tip chamfer on Bolt/Nut
    float entry_chamfer_mm = 1.0f;    // Chamfer flare size on ThreadCutter top (mm)
    int segments = 36;                // Angular resolution per turn (rounded to multiple of 6, 18..60)
};

// Populate ISO/UNC standard dimensions for a preset + resin clearance profile.
BoltParams make_bolt_preset(BoltPreset preset,
                            BoltPartKind kind = BoltPartKind::Bolt,
                            BoltResinFit resin_fit = BoltResinFit::Nominal);

// Recommended radial clearance (mm) for a given resin preset & part kind.
float recommended_bolt_clearance_mm(BoltResinFit resin_fit, BoltPartKind kind);

// Suggested minimum outer boss diameter (mm) when carving a female thread with ThreadCutter.
float recommended_min_boss_od_mm(const BoltParams& params, BoltResinFit resin_fit);

// Human-readable name (e.g., "Bolt_M6x14", "ThreadCutter_M6", "HexNut_M6").
std::string format_bolt_object_name(const BoltParams& params);

// Generate a 100% watertight, manifold, outward-CCW helical bolt, thread cutter, or hex nut mesh.
// Sits on Z = 0.0 mm (ready for build plate or Boolean CSG Subtract A-B).
Mesh make_bolt(const BoltParams& params);

} // namespace sandyr6
