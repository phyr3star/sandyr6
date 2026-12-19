#pragma once

#include "core/cure_calc.hpp"
#include "core/scene.hpp"
#include "core/slicer_cxdlpv4.hpp"
#include "core/structural_calc.hpp"
#include "core/supports.hpp"
#include "core/uv_sim.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace sandyr6 {

struct ProjectResinSharedSettings {
    int creality_preset = 1; // Creality Standard UV Resin
    bool use_blend = false;
    std::array<int, 3> blend_presets = {3, 1, 7};
    std::array<int, 3> blend_pcts = {30, 70, 0};
    int resin_type = 0;
    int pigment = 2;
    float room_temp_c = 22.0f;
    int humidity_pct = 45;
    int vat_film = 0;
    int fep_age_prints = 10;
    int cavity_type = 0;
    int tilt_deg = 25;
    int exp_margin_pct = 0;
};

struct ProjectExposureSettings {
    float density_g_ml = 1.12f;
    float price_per_liter = 30.0f;
    float bottle_ml = 1000.0f;
    float wash_loss_pct = 5.0f;
    int creality_preset = 1;
    bool use_blend = false;
    int resin_type = 0;
    int pigment = 2;
    float temp_c = 22.0f;
    float uv_mw_cm2 = 5.0f;
    int lcd_age_hours = 0;
};

struct ProjectStructuralSettings {
    int creality_preset = 1;
    bool use_blend = false;
    int resin_type = 2;
    int post_cure = 1;
    int load_duration = 0;
    int service_temp_c = 22;
    int shape = 0;
    int load_mode = 0;
    int orientation = 1;
    float span_mm = 50.0f;
    float width_mm = 30.0f;
    float height_mm = 30.0f;
    float thickness_mm = 2.5f;
    float target_load_kg = 2.0f;
    float safety_factor = 0.0f;
};

struct ProjectPostCureSettings {
    int creality_preset = 1;
    bool use_blend = false;
    int resin_type = 0;
    int pigment = 2;
    int uv_station = 0;
    float custom_uv_mw = 22.0f;
    int cure_method = 0;
    int target_goal = 0;
    int part_geometry = 0;
    float wall_thickness_mm = 0.0f;
    float chamber_temp_c = 24.0f;
    int exp_margin_pct = 0;
};

struct ProjectUvSimSettings {
    bool show_overlay = false;
    float lamp_pos_x = 0.0f;
    float lamp_pos_y = -65.0f;
    float lamp_pos_z = 95.0f;
    float lamp_optical_watts = 6.0f;
    float beam_half_angle_deg = 55.0f;
    int foil_bounce_pct = 15;
    bool turntable_360 = false;
    bool enable_self_shadows = true;
    bool live_diy_sync = false;
};

struct ProjectSettings {
    HalotR6SliceSettings slice;
    SupportSettings supports = SupportSettings::from_preset(SupportPreset::Medium);
    ProjectResinSharedSettings resin_shared;
    ProjectExposureSettings exposure;
    ProjectStructuralSettings structural;
    ProjectPostCureSettings post_cure;
    ProjectUvSimSettings uv_sim;
};

struct ProjectIoResult {
    bool ok = false;
    std::string message;
    uint16_t format_version = 1;
    std::size_t object_count = 0;
    std::size_t group_count = 0;
    std::size_t total_triangles = 0;
    uint64_t uncompressed_bytes = 0;
    uint64_t compressed_bytes = 0;
    uint32_t crc32 = 0;
};

// Serializes/parses ProjectSettings to/from a compact cross-platform JSON header
std::string serialize_project_settings_json(const ProjectSettings& settings);
bool parse_project_settings_json(const std::string& json, ProjectSettings& out_settings);

// Saves/loads a .sr6 compressed binary project container (Header + JSON + zlib scene + CRC-32)
ProjectIoResult save_sr6_project(const std::string& path,
                                 const Scene& scene,
                                 const ProjectSettings& settings,
                                 int compression_level = 6);

ProjectIoResult load_sr6_project(const std::string& path,
                                 Scene& out_scene,
                                 ProjectSettings& out_settings);

// Raw-JSON variants (used by Android JNI to preserve the exact cross-platform JSON header)
ProjectIoResult save_sr6_project_raw_json(const std::string& path,
                                          const Scene& scene,
                                          const std::string& settings_json,
                                          int compression_level = 6);

ProjectIoResult load_sr6_project_raw_json(const std::string& path,
                                          Scene& out_scene,
                                          std::string& out_settings_json);

// Counts attached [Supports] objects belonging to currently selected models (excluding already-selected supports)
std::size_t count_selection_attached_supports(const Scene& scene);

// Collects objects for .stl/.obj export (entire visible scene, or selected objects +/- attached [Supports])
std::vector<const SceneObject*> collect_scene_export_objects(
    const Scene& scene,
    bool selected_only,
    bool include_attached_supports,
    std::size_t* out_attached_supports_available = nullptr);

} // namespace sandyr6
