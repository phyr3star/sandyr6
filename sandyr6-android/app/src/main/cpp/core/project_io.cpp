#include "core/project_io.hpp"
#include "core/memory_budget.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <unordered_set>
#include <zlib.h>

namespace sandyr6 {

namespace {

constexpr char kSr6Magic[8] = {'S', 'R', '6', 'P', 'R', 'O', 'J', '\0'};
constexpr uint16_t kSr6Version = 1;
constexpr uint16_t kSr6FlagZlib = 0x0001;
constexpr uint32_t kSceneBinaryMagic = 0x314E4353u; // "SCN1"
constexpr uint32_t kMaxJsonHeaderBytes = 4u * 1024u * 1024u;
constexpr uint64_t kMaxScenePayloadBytes = 512ULL * 1024ULL * 1024ULL;

// --- Little-endian binary serialization helpers ---

class BinWriter {
public:
    void write_u8(uint8_t v) { buf_.push_back(v); }
    void write_u16(uint16_t v) {
        buf_.push_back(static_cast<uint8_t>(v & 0xFFu));
        buf_.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    }
    void write_u32(uint32_t v) {
        for (int i = 0; i < 4; ++i) buf_.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
    }
    void write_u64(uint64_t v) {
        for (int i = 0; i < 8; ++i) buf_.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
    }
    void write_f32(float f) {
        uint32_t u = 0;
        std::memcpy(&u, &f, sizeof(u));
        write_u32(u);
    }
    void write_vec3(const Vec3& v) {
        write_f32(v.x);
        write_f32(v.y);
        write_f32(v.z);
    }
    void write_str(const std::string& s) {
        write_u32(static_cast<uint32_t>(s.size()));
        buf_.insert(buf_.end(), s.begin(), s.end());
    }
    void write_bytes(const void* data, std::size_t n) {
        const auto* p = static_cast<const uint8_t*>(data);
        buf_.insert(buf_.end(), p, p + n);
    }
    const std::vector<uint8_t>& data() const { return buf_; }
    void reserve(std::size_t n) { buf_.reserve(n); }

private:
    std::vector<uint8_t> buf_;
};

class BinReader {
public:
    BinReader(const uint8_t* data, std::size_t len) : data_(data), len_(len) {}

    bool has(std::size_t n) const { return pos_ <= len_ && n <= (len_ - pos_); }
    std::size_t remaining() const { return (pos_ <= len_) ? (len_ - pos_) : 0; }

    bool read_u8(uint8_t& out) {
        if (!has(1)) return false;
        out = data_[pos_++];
        return true;
    }
    bool read_u16(uint16_t& out) {
        if (!has(2)) return false;
        out = static_cast<uint16_t>(data_[pos_]) | (static_cast<uint16_t>(data_[pos_ + 1]) << 8);
        pos_ += 2;
        return true;
    }
    bool read_u32(uint32_t& out) {
        if (!has(4)) return false;
        out = static_cast<uint32_t>(data_[pos_]) |
              (static_cast<uint32_t>(data_[pos_ + 1]) << 8) |
              (static_cast<uint32_t>(data_[pos_ + 2]) << 16) |
              (static_cast<uint32_t>(data_[pos_ + 3]) << 24);
        pos_ += 4;
        return true;
    }
    bool read_u64(uint64_t& out) {
        if (!has(8)) return false;
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i) v |= static_cast<uint64_t>(data_[pos_ + i]) << (i * 8);
        pos_ += 8;
        out = v;
        return true;
    }
    bool read_f32(float& out) {
        uint32_t u = 0;
        if (!read_u32(u)) return false;
        std::memcpy(&out, &u, sizeof(out));
        return true;
    }
    bool read_vec3(Vec3& out) {
        return read_f32(out.x) && read_f32(out.y) && read_f32(out.z);
    }
    bool read_str(std::string& out, uint32_t max_len = 65536u) {
        uint32_t n = 0;
        if (!read_u32(n) || n > max_len || !has(n)) return false;
        out.assign(reinterpret_cast<const char*>(data_ + pos_), n);
        pos_ += n;
        return true;
    }
    bool read_bytes(void* dst, std::size_t n) {
        if (!has(n)) return false;
        std::memcpy(dst, data_ + pos_, n);
        pos_ += n;
        return true;
    }

private:
    const uint8_t* data_ = nullptr;
    std::size_t len_ = 0;
    std::size_t pos_ = 0;
};

// --- Minimal JSON section/key parser (zero external dependencies) ---

std::string extract_json_object_body(const std::string& json, const std::string& key) {
    const std::string needle = "\"" + key + "\"";
    std::size_t pos = json.find(needle);
    if (pos == std::string::npos) return {};
    pos = json.find('{', pos + needle.size());
    if (pos == std::string::npos) return {};
    int depth = 0;
    bool in_str = false;
    bool esc = false;
    std::size_t start = pos;
    for (std::size_t i = pos; i < json.size(); ++i) {
        char c = json[i];
        if (in_str) {
            if (esc) esc = false;
            else if (c == '\\') esc = true;
            else if (c == '"') in_str = false;
        } else {
            if (c == '"') in_str = true;
            else if (c == '{') ++depth;
            else if (c == '}') {
                --depth;
                if (depth == 0) return json.substr(start, i - start + 1);
            }
        }
    }
    return {};
}

bool find_json_value_token(const std::string& obj, const std::string& key, std::string& out_tok) {
    const std::string needle = "\"" + key + "\"";
    std::size_t pos = obj.find(needle);
    while (pos != std::string::npos) {
        std::size_t colon = obj.find(':', pos + needle.size());
        if (colon == std::string::npos) return false;
        std::size_t i = colon + 1;
        while (i < obj.size() && std::isspace(static_cast<unsigned char>(obj[i]))) ++i;
        if (i >= obj.size()) return false;
        if (obj[i] == '"') {
            std::size_t j = i + 1;
            bool esc = false;
            while (j < obj.size()) {
                if (esc) esc = false;
                else if (obj[j] == '\\') esc = true;
                else if (obj[j] == '"') break;
                ++j;
            }
            out_tok = obj.substr(i + 1, j - i - 1);
            return true;
        }
        std::size_t j = i;
        while (j < obj.size() && obj[j] != ',' && obj[j] != '}' && obj[j] != ']' &&
               !std::isspace(static_cast<unsigned char>(obj[j]))) {
            ++j;
        }
        out_tok = obj.substr(i, j - i);
        return !out_tok.empty();
    }
    return false;
}

void read_json_float(const std::string& obj, const std::string& key, float& target) {
    std::string tok;
    if (!find_json_value_token(obj, key, tok)) return;
    try {
        float v = std::stof(tok);
        if (std::isfinite(v)) target = v;
    } catch (...) {}
}

void read_json_int(const std::string& obj, const std::string& key, int& target) {
    std::string tok;
    if (!find_json_value_token(obj, key, tok)) return;
    try {
        target = static_cast<int>(std::llround(std::stod(tok)));
    } catch (...) {}
}

void read_json_u32(const std::string& obj, const std::string& key, uint32_t& target) {
    int v = static_cast<int>(target);
    read_json_int(obj, key, v);
    if (v >= 0) target = static_cast<uint32_t>(v);
}

void read_json_u16(const std::string& obj, const std::string& key, uint16_t& target) {
    int v = static_cast<int>(target);
    read_json_int(obj, key, v);
    if (v >= 0 && v <= 65535) target = static_cast<uint16_t>(v);
}

void read_json_bool(const std::string& obj, const std::string& key, bool& target) {
    std::string tok;
    if (!find_json_value_token(obj, key, tok)) return;
    if (tok == "true" || tok == "1") target = true;
    else if (tok == "false" || tok == "0") target = false;
}

void serialize_scene_binary(const Scene& scene, BinWriter& w) {
    w.write_u32(kSceneBinaryMagic);
    w.write_u64(scene.next_id());
    w.write_u64(scene.next_group_id());
    w.write_u64(scene.next_pin_id_val());
    w.write_u64(scene.selected_id());
    w.write_u64(scene.secondary_id());

    const auto& sel_ids = scene.selected_ids();
    w.write_u32(static_cast<uint32_t>(sel_ids.size()));
    for (uint64_t sid : sel_ids) w.write_u64(sid);

    const auto& grps = scene.groups();
    w.write_u32(static_cast<uint32_t>(grps.size()));
    for (const auto& g : grps) {
        w.write_u64(g.id);
        w.write_str(g.name);
        w.write_u8(g.visible ? 1u : 0u);
        w.write_u8(g.collapsed ? 1u : 0u);
    }

    const auto& objs = scene.objects();
    w.write_u32(static_cast<uint32_t>(objs.size()));
    for (const auto& o : objs) {
        w.write_u64(o.id);
        w.write_str(o.name);
        w.write_vec3(o.position);
        w.write_vec3(o.rotation_deg);
        w.write_vec3(o.scale);
        w.write_f32(o.color[0]);
        w.write_f32(o.color[1]);
        w.write_f32(o.color[2]);
        w.write_u8(o.visible ? 1u : 0u);
        w.write_u8(o.locked ? 1u : 0u);
        w.write_u8(o.is_support_mesh ? 1u : 0u);
        w.write_u64(o.group_id);
        w.write_u64(o.support_parent_id);

        w.write_u32(static_cast<uint32_t>(o.support_pins.size()));
        for (const auto& p : o.support_pins) {
            w.write_u64(p.id);
            w.write_vec3(p.tip_pos);
            w.write_vec3(p.tip_normal);
            w.write_vec3(p.neck_pos);
            w.write_vec3(p.knee_pos);
            w.write_vec3(p.base_pos);
            w.write_u8(p.hits_model_base ? 1u : 0u);
            w.write_u8(p.is_manual ? 1u : 0u);
            w.write_u8(p.merged_into_trunk ? 1u : 0u);
            w.write_f32(p.top_diameter_mm);
            w.write_f32(p.mid_diameter_mm);
            w.write_f32(p.bottom_diameter_mm);
            w.write_f32(p.bottom_height_mm);
            w.write_f32(p.contact_depth_mm);
        }

        const uint32_t nv = static_cast<uint32_t>(o.mesh.vertex_count());
        const uint32_t nt = static_cast<uint32_t>(o.mesh.triangle_count());
        w.write_u32(nv);
        w.write_u32(nt);
        if (nv > 0) {
            w.write_bytes(o.mesh.vx.data(), nv * sizeof(float));
            w.write_bytes(o.mesh.vy.data(), nv * sizeof(float));
            w.write_bytes(o.mesh.vz.data(), nv * sizeof(float));
        }
        if (nt > 0) {
            w.write_bytes(o.mesh.i0.data(), nt * sizeof(uint32_t));
            w.write_bytes(o.mesh.i1.data(), nt * sizeof(uint32_t));
            w.write_bytes(o.mesh.i2.data(), nt * sizeof(uint32_t));
        }
    }
}

bool deserialize_scene_binary(const uint8_t* data, std::size_t len, Scene& out_scene,
                              std::size_t& out_obj_count, std::size_t& out_grp_count,
                              std::size_t& out_total_tris, std::string& out_error) {
    BinReader r(data, len);
    uint32_t magic = 0;
    if (!r.read_u32(magic) || magic != kSceneBinaryMagic) {
        out_error = "Corrupt .sr6 scene payload magic.";
        return false;
    }

    uint64_t next_id = 1, next_gid = 1, next_pid = 1, sel_id = 0, sec_id = 0;
    if (!r.read_u64(next_id) || !r.read_u64(next_gid) || !r.read_u64(next_pid) ||
        !r.read_u64(sel_id) || !r.read_u64(sec_id)) {
        out_error = "Truncated .sr6 scene header.";
        return false;
    }

    uint32_t sel_cnt = 0;
    if (!r.read_u32(sel_cnt) || sel_cnt > 100000u) {
        out_error = "Invalid selection table in .sr6 project.";
        return false;
    }
    std::vector<uint64_t> sel_ids(sel_cnt);
    for (uint32_t i = 0; i < sel_cnt; ++i) {
        if (!r.read_u64(sel_ids[i])) {
            out_error = "Truncated selection table in .sr6 project.";
            return false;
        }
    }

    uint32_t grp_cnt = 0;
    if (!r.read_u32(grp_cnt) || grp_cnt > 50000u) {
        out_error = "Invalid group count in .sr6 project.";
        return false;
    }
    std::vector<SceneGroup> grps;
    grps.reserve(grp_cnt);
    for (uint32_t i = 0; i < grp_cnt; ++i) {
        SceneGroup g;
        uint8_t vis = 1, col = 0;
        if (!r.read_u64(g.id) || !r.read_str(g.name) || !r.read_u8(vis) || !r.read_u8(col)) {
            out_error = "Truncated group entry in .sr6 project.";
            return false;
        }
        g.visible = (vis != 0);
        g.collapsed = (col != 0);
        grps.push_back(std::move(g));
    }

    uint32_t obj_cnt = 0;
    if (!r.read_u32(obj_cnt) || obj_cnt > 100000u) {
        out_error = "Invalid object count in .sr6 project.";
        return false;
    }
    std::vector<SceneObject> objs;
    objs.reserve(obj_cnt);
    std::size_t total_tris = 0;

    for (uint32_t i = 0; i < obj_cnt; ++i) {
        SceneObject o;
        uint8_t vis = 1, lck = 0, issup = 0;
        if (!r.read_u64(o.id) || !r.read_str(o.name) ||
            !r.read_vec3(o.position) || !r.read_vec3(o.rotation_deg) || !r.read_vec3(o.scale) ||
            !r.read_f32(o.color[0]) || !r.read_f32(o.color[1]) || !r.read_f32(o.color[2]) ||
            !r.read_u8(vis) || !r.read_u8(lck) || !r.read_u8(issup) ||
            !r.read_u64(o.group_id) || !r.read_u64(o.support_parent_id)) {
            out_error = "Truncated scene object metadata in .sr6 project.";
            return false;
        }
        o.visible = (vis != 0);
        o.locked = (lck != 0);
        o.is_support_mesh = (issup != 0);

        uint32_t pin_cnt = 0;
        if (!r.read_u32(pin_cnt) || pin_cnt > 200000u) {
            out_error = "Invalid support pin count in .sr6 project.";
            return false;
        }
        o.support_pins.resize(pin_cnt);
        for (uint32_t pi = 0; pi < pin_cnt; ++pi) {
            auto& p = o.support_pins[pi];
            uint8_t hmb = 0, man = 0, mt = 0;
            if (!r.read_u64(p.id) ||
                !r.read_vec3(p.tip_pos) || !r.read_vec3(p.tip_normal) ||
                !r.read_vec3(p.neck_pos) || !r.read_vec3(p.knee_pos) || !r.read_vec3(p.base_pos) ||
                !r.read_u8(hmb) || !r.read_u8(man) || !r.read_u8(mt) ||
                !r.read_f32(p.top_diameter_mm) || !r.read_f32(p.mid_diameter_mm) ||
                !r.read_f32(p.bottom_diameter_mm) || !r.read_f32(p.bottom_height_mm) ||
                !r.read_f32(p.contact_depth_mm)) {
                out_error = "Truncated support pin data in .sr6 project.";
                return false;
            }
            p.hits_model_base = (hmb != 0);
            p.is_manual = (man != 0);
            p.merged_into_trunk = (mt != 0);
        }

        uint32_t nv = 0, nt = 0;
        if (!r.read_u32(nv) || !r.read_u32(nt)) {
            out_error = "Truncated mesh header in .sr6 project.";
            return false;
        }
        const uint64_t est_bytes = static_cast<uint64_t>(nv) * 24ULL + static_cast<uint64_t>(nt) * 24ULL;
        if (!MemoryBudget::instance().can_allocate(est_bytes)) {
            out_error = "Project mesh exceeds available RAM budget (" + MemoryBudget::format_bytes(est_bytes) + ").";
            return false;
        }
        o.mesh.vx.resize(nv);
        o.mesh.vy.resize(nv);
        o.mesh.vz.resize(nv);
        o.mesh.i0.resize(nt);
        o.mesh.i1.resize(nt);
        o.mesh.i2.resize(nt);
        if (nv > 0) {
            if (!r.read_bytes(o.mesh.vx.data(), nv * sizeof(float)) ||
                !r.read_bytes(o.mesh.vy.data(), nv * sizeof(float)) ||
                !r.read_bytes(o.mesh.vz.data(), nv * sizeof(float))) {
                out_error = "Truncated vertex buffer in .sr6 project.";
                return false;
            }
        }
        if (nt > 0) {
            if (!r.read_bytes(o.mesh.i0.data(), nt * sizeof(uint32_t)) ||
                !r.read_bytes(o.mesh.i1.data(), nt * sizeof(uint32_t)) ||
                !r.read_bytes(o.mesh.i2.data(), nt * sizeof(uint32_t))) {
                out_error = "Truncated triangle index buffer in .sr6 project.";
                return false;
            }
            for (uint32_t ti = 0; ti < nt; ++ti) {
                if (o.mesh.i0[ti] >= nv || o.mesh.i1[ti] >= nv || o.mesh.i2[ti] >= nv) {
                    out_error = "Out-of-bounds triangle index in .sr6 project.";
                    return false;
                }
            }
        }
        o.mesh.recompute_normals_and_bounds();
        total_tris += nt;
        objs.push_back(std::move(o));
    }

    out_obj_count = objs.size();
    out_grp_count = grps.size();
    out_total_tris = total_tris;
    out_scene.load_serialized_state(std::move(objs), std::move(grps),
                                    next_id, next_gid, next_pid,
                                    sel_id, sec_id, sel_ids, true);
    return true;
}

} // namespace

std::string serialize_project_settings_json(const ProjectSettings& s) {
    std::ostringstream o;
    o << std::fixed << std::setprecision(4);
    auto bstr = [](bool v) { return v ? "true" : "false"; };

    o << "{\n";
    o << "  \"format\": \"sr6\",\n";
    o << "  \"formatVersion\": " << kSr6Version << ",\n";
    o << "  \"app\": \"SandyR6\",\n";

    o << "  \"slice\": {"
      << "\"layerHeightMm\":" << s.slice.layer_height_mm
      << ",\"bottomLayers\":" << s.slice.bottom_layer_count
      << ",\"bottomExposureS\":" << s.slice.bottom_exposure_s
      << ",\"normalExposureS\":" << s.slice.normal_exposure_s
      << ",\"bottomLightOffS\":" << s.slice.bottom_light_off_s
      << ",\"lightOffDelayS\":" << s.slice.light_off_delay_s
      << ",\"bottomLiftHeightMm\":" << s.slice.bottom_lift_height_mm
      << ",\"bottomLiftSpeedMmM\":" << s.slice.bottom_lift_speed_mm_m
      << ",\"liftHeightMm\":" << s.slice.lift_height_mm
      << ",\"liftSpeedMmM\":" << s.slice.lift_speed_mm_m
      << ",\"retractSpeedMmM\":" << s.slice.retract_speed_mm_m
      << ",\"lightPwm\":" << s.slice.light_pwm
      << ",\"bottomLightPwm\":" << s.slice.bottom_light_pwm
      << ",\"antiAliasing\":" << s.slice.anti_aliasing
      << ",\"resinDensityGml\":" << s.slice.resin_density_g_ml
      << ",\"resinCostPerLiter\":" << s.slice.resin_cost_per_liter
      << ",\"autoCenterXy\":" << bstr(s.slice.auto_center_xy)
      << ",\"autoDropZ\":" << bstr(s.slice.auto_drop_z)
      << "},\n";

    o << "  \"supports\": {"
      << "\"zLiftMm\":" << s.supports.z_lift_mm
      << ",\"overhangAngleDeg\":" << s.supports.overhang_angle_deg
      << ",\"minSpacingMm\":" << s.supports.min_spacing_mm
      << ",\"densityPercent\":" << s.supports.density_percent
      << ",\"cantileverReachMm\":" << s.supports.cantilever_reach_mm
      << ",\"topDiameterMm\":" << s.supports.top_diameter_mm
      << ",\"topLengthMm\":" << s.supports.top_length_mm
      << ",\"contactDepthMm\":" << s.supports.contact_depth_mm
      << ",\"midDiameterMm\":" << s.supports.mid_diameter_mm
      << ",\"bottomDiameterMm\":" << s.supports.bottom_diameter_mm
      << ",\"bottomHeightMm\":" << s.supports.bottom_height_mm
      << ",\"touchBuildplateOnly\":" << bstr(s.supports.touch_buildplate_only)
      << ",\"crossBracing\":" << bstr(s.supports.cross_bracing)
      << ",\"braceMaxDistMm\":" << s.supports.brace_max_dist_mm
      << ",\"braceDiameterMm\":" << s.supports.brace_diameter_mm
      << ",\"addRaft\":" << bstr(s.supports.add_raft)
      << ",\"raftThicknessMm\":" << s.supports.raft_thickness_mm
      << ",\"raftMarginMm\":" << s.supports.raft_margin_mm
      << ",\"radialSegments\":" << s.supports.radial_segments
      << ",\"enableSliceVerify\":" << bstr(s.supports.enable_slice_verify)
      << ",\"enableYBranches\":" << bstr(s.supports.enable_y_branches)
      << ",\"autoInternalFallback\":" << bstr(s.supports.auto_internal_fallback)
      << ",\"enableLeadingEdgeRails\":" << bstr(s.supports.enable_leading_edge_rails)
      << "},\n";

    o << "  \"resinShared\": {"
      << "\"crealityPreset\":" << s.resin_shared.creality_preset
      << ",\"useBlend\":" << bstr(s.resin_shared.use_blend)
      << ",\"blend1Preset\":" << s.resin_shared.blend_presets[0]
      << ",\"blend1Pct\":" << s.resin_shared.blend_pcts[0]
      << ",\"blend2Preset\":" << s.resin_shared.blend_presets[1]
      << ",\"blend2Pct\":" << s.resin_shared.blend_pcts[1]
      << ",\"blend3Preset\":" << s.resin_shared.blend_presets[2]
      << ",\"blend3Pct\":" << s.resin_shared.blend_pcts[2]
      << ",\"resinType\":" << s.resin_shared.resin_type
      << ",\"pigment\":" << s.resin_shared.pigment
      << ",\"roomTempC\":" << s.resin_shared.room_temp_c
      << ",\"humidityPct\":" << s.resin_shared.humidity_pct
      << ",\"vatFilm\":" << s.resin_shared.vat_film
      << ",\"fepAgePrints\":" << s.resin_shared.fep_age_prints
      << ",\"cavityType\":" << s.resin_shared.cavity_type
      << ",\"tiltDeg\":" << s.resin_shared.tilt_deg
      << ",\"expMarginPct\":" << s.resin_shared.exp_margin_pct
      << "},\n";

    o << "  \"exposure\": {"
      << "\"densityGml\":" << s.exposure.density_g_ml
      << ",\"pricePerLiter\":" << s.exposure.price_per_liter
      << ",\"bottleMl\":" << s.exposure.bottle_ml
      << ",\"washLossPct\":" << s.exposure.wash_loss_pct
      << ",\"crealityPreset\":" << s.exposure.creality_preset
      << ",\"useBlend\":" << bstr(s.exposure.use_blend)
      << ",\"resinType\":" << s.exposure.resin_type
      << ",\"pigment\":" << s.exposure.pigment
      << ",\"tempC\":" << s.exposure.temp_c
      << ",\"uvMwCm2\":" << s.exposure.uv_mw_cm2
      << ",\"lcdAgeHours\":" << s.exposure.lcd_age_hours
      << "},\n";

    o << "  \"structural\": {"
      << "\"crealityPreset\":" << s.structural.creality_preset
      << ",\"useBlend\":" << bstr(s.structural.use_blend)
      << ",\"resinType\":" << s.structural.resin_type
      << ",\"postCure\":" << s.structural.post_cure
      << ",\"loadDuration\":" << s.structural.load_duration
      << ",\"serviceTempC\":" << s.structural.service_temp_c
      << ",\"shape\":" << s.structural.shape
      << ",\"loadMode\":" << s.structural.load_mode
      << ",\"orientation\":" << s.structural.orientation
      << ",\"spanMm\":" << s.structural.span_mm
      << ",\"widthMm\":" << s.structural.width_mm
      << ",\"heightMm\":" << s.structural.height_mm
      << ",\"thicknessMm\":" << s.structural.thickness_mm
      << ",\"targetLoadKg\":" << s.structural.target_load_kg
      << ",\"safetyFactor\":" << s.structural.safety_factor
      << "},\n";

    o << "  \"postCure\": {"
      << "\"crealityPreset\":" << s.post_cure.creality_preset
      << ",\"useBlend\":" << bstr(s.post_cure.use_blend)
      << ",\"resinType\":" << s.post_cure.resin_type
      << ",\"pigment\":" << s.post_cure.pigment
      << ",\"uvStation\":" << s.post_cure.uv_station
      << ",\"customUvMw\":" << s.post_cure.custom_uv_mw
      << ",\"cureMethod\":" << s.post_cure.cure_method
      << ",\"targetGoal\":" << s.post_cure.target_goal
      << ",\"partGeometry\":" << s.post_cure.part_geometry
      << ",\"wallThicknessMm\":" << s.post_cure.wall_thickness_mm
      << ",\"chamberTempC\":" << s.post_cure.chamber_temp_c
      << ",\"expMarginPct\":" << s.post_cure.exp_margin_pct
      << "},\n";

    o << "  \"uvSim\": {"
      << "\"showOverlay\":" << bstr(s.uv_sim.show_overlay)
      << ",\"lampPosX\":" << s.uv_sim.lamp_pos_x
      << ",\"lampPosY\":" << s.uv_sim.lamp_pos_y
      << ",\"lampPosZ\":" << s.uv_sim.lamp_pos_z
      << ",\"lampOpticalWatts\":" << s.uv_sim.lamp_optical_watts
      << ",\"beamHalfAngleDeg\":" << s.uv_sim.beam_half_angle_deg
      << ",\"foilBouncePct\":" << s.uv_sim.foil_bounce_pct
      << ",\"turntable360\":" << bstr(s.uv_sim.turntable_360)
      << ",\"enableSelfShadows\":" << bstr(s.uv_sim.enable_self_shadows)
      << ",\"liveDiySync\":" << bstr(s.uv_sim.live_diy_sync)
      << "}\n";

    o << "}\n";
    return o.str();
}

bool parse_project_settings_json(const std::string& json, ProjectSettings& s) {
    s = ProjectSettings{};
    if (json.empty() || json.find('{') == std::string::npos) return false;

    if (auto obj = extract_json_object_body(json, "slice"); !obj.empty()) {
        read_json_float(obj, "layerHeightMm", s.slice.layer_height_mm);
        read_json_u32(obj, "bottomLayers", s.slice.bottom_layer_count);
        read_json_float(obj, "bottomExposureS", s.slice.bottom_exposure_s);
        read_json_float(obj, "normalExposureS", s.slice.normal_exposure_s);
        read_json_float(obj, "bottomLightOffS", s.slice.bottom_light_off_s);
        read_json_float(obj, "lightOffDelayS", s.slice.light_off_delay_s);
        read_json_float(obj, "bottomLiftHeightMm", s.slice.bottom_lift_height_mm);
        read_json_float(obj, "bottomLiftSpeedMmM", s.slice.bottom_lift_speed_mm_m);
        read_json_float(obj, "liftHeightMm", s.slice.lift_height_mm);
        read_json_float(obj, "liftSpeedMmM", s.slice.lift_speed_mm_m);
        read_json_float(obj, "retractSpeedMmM", s.slice.retract_speed_mm_m);
        read_json_u16(obj, "lightPwm", s.slice.light_pwm);
        read_json_u16(obj, "bottomLightPwm", s.slice.bottom_light_pwm);
        read_json_u32(obj, "antiAliasing", s.slice.anti_aliasing);
        read_json_float(obj, "resinDensityGml", s.slice.resin_density_g_ml);
        read_json_float(obj, "resinCostPerLiter", s.slice.resin_cost_per_liter);
        read_json_bool(obj, "autoCenterXy", s.slice.auto_center_xy);
        read_json_bool(obj, "autoDropZ", s.slice.auto_drop_z);
    }

    if (auto obj = extract_json_object_body(json, "supports"); !obj.empty()) {
        read_json_float(obj, "zLiftMm", s.supports.z_lift_mm);
        read_json_float(obj, "overhangAngleDeg", s.supports.overhang_angle_deg);
        read_json_float(obj, "minSpacingMm", s.supports.min_spacing_mm);
        read_json_float(obj, "densityPercent", s.supports.density_percent);
        read_json_float(obj, "cantileverReachMm", s.supports.cantilever_reach_mm);
        read_json_float(obj, "topDiameterMm", s.supports.top_diameter_mm);
        read_json_float(obj, "topLengthMm", s.supports.top_length_mm);
        read_json_float(obj, "contactDepthMm", s.supports.contact_depth_mm);
        read_json_float(obj, "midDiameterMm", s.supports.mid_diameter_mm);
        read_json_float(obj, "bottomDiameterMm", s.supports.bottom_diameter_mm);
        read_json_float(obj, "bottomHeightMm", s.supports.bottom_height_mm);
        read_json_bool(obj, "touchBuildplateOnly", s.supports.touch_buildplate_only);
        read_json_bool(obj, "crossBracing", s.supports.cross_bracing);
        read_json_float(obj, "braceMaxDistMm", s.supports.brace_max_dist_mm);
        read_json_float(obj, "braceDiameterMm", s.supports.brace_diameter_mm);
        read_json_bool(obj, "addRaft", s.supports.add_raft);
        read_json_float(obj, "raftThicknessMm", s.supports.raft_thickness_mm);
        read_json_float(obj, "raftMarginMm", s.supports.raft_margin_mm);
        read_json_int(obj, "radialSegments", s.supports.radial_segments);
        read_json_bool(obj, "enableSliceVerify", s.supports.enable_slice_verify);
        read_json_bool(obj, "enableYBranches", s.supports.enable_y_branches);
        read_json_bool(obj, "autoInternalFallback", s.supports.auto_internal_fallback);
        read_json_bool(obj, "enableLeadingEdgeRails", s.supports.enable_leading_edge_rails);
    }

    if (auto obj = extract_json_object_body(json, "resinShared"); !obj.empty()) {
        read_json_int(obj, "crealityPreset", s.resin_shared.creality_preset);
        read_json_bool(obj, "useBlend", s.resin_shared.use_blend);
        read_json_int(obj, "blend1Preset", s.resin_shared.blend_presets[0]);
        read_json_int(obj, "blend1Pct", s.resin_shared.blend_pcts[0]);
        read_json_int(obj, "blend2Preset", s.resin_shared.blend_presets[1]);
        read_json_int(obj, "blend2Pct", s.resin_shared.blend_pcts[1]);
        read_json_int(obj, "blend3Preset", s.resin_shared.blend_presets[2]);
        read_json_int(obj, "blend3Pct", s.resin_shared.blend_pcts[2]);
        read_json_int(obj, "resinType", s.resin_shared.resin_type);
        read_json_int(obj, "pigment", s.resin_shared.pigment);
        read_json_float(obj, "roomTempC", s.resin_shared.room_temp_c);
        read_json_int(obj, "humidityPct", s.resin_shared.humidity_pct);
        read_json_int(obj, "vatFilm", s.resin_shared.vat_film);
        read_json_int(obj, "fepAgePrints", s.resin_shared.fep_age_prints);
        read_json_int(obj, "cavityType", s.resin_shared.cavity_type);
        read_json_int(obj, "tiltDeg", s.resin_shared.tilt_deg);
        read_json_int(obj, "expMarginPct", s.resin_shared.exp_margin_pct);
    }

    if (auto obj = extract_json_object_body(json, "exposure"); !obj.empty()) {
        read_json_float(obj, "densityGml", s.exposure.density_g_ml);
        read_json_float(obj, "pricePerLiter", s.exposure.price_per_liter);
        read_json_float(obj, "bottleMl", s.exposure.bottle_ml);
        read_json_float(obj, "washLossPct", s.exposure.wash_loss_pct);
        read_json_int(obj, "crealityPreset", s.exposure.creality_preset);
        read_json_bool(obj, "useBlend", s.exposure.use_blend);
        read_json_int(obj, "resinType", s.exposure.resin_type);
        read_json_int(obj, "pigment", s.exposure.pigment);
        read_json_float(obj, "tempC", s.exposure.temp_c);
        read_json_float(obj, "uvMwCm2", s.exposure.uv_mw_cm2);
        read_json_int(obj, "lcdAgeHours", s.exposure.lcd_age_hours);
    }

    if (auto obj = extract_json_object_body(json, "structural"); !obj.empty()) {
        read_json_int(obj, "crealityPreset", s.structural.creality_preset);
        read_json_bool(obj, "useBlend", s.structural.use_blend);
        read_json_int(obj, "resinType", s.structural.resin_type);
        read_json_int(obj, "postCure", s.structural.post_cure);
        read_json_int(obj, "loadDuration", s.structural.load_duration);
        read_json_int(obj, "serviceTempC", s.structural.service_temp_c);
        read_json_int(obj, "shape", s.structural.shape);
        read_json_int(obj, "loadMode", s.structural.load_mode);
        read_json_int(obj, "orientation", s.structural.orientation);
        read_json_float(obj, "spanMm", s.structural.span_mm);
        read_json_float(obj, "widthMm", s.structural.width_mm);
        read_json_float(obj, "heightMm", s.structural.height_mm);
        read_json_float(obj, "thicknessMm", s.structural.thickness_mm);
        read_json_float(obj, "targetLoadKg", s.structural.target_load_kg);
        read_json_float(obj, "safetyFactor", s.structural.safety_factor);
    }

    if (auto obj = extract_json_object_body(json, "postCure"); !obj.empty()) {
        read_json_int(obj, "crealityPreset", s.post_cure.creality_preset);
        read_json_bool(obj, "useBlend", s.post_cure.use_blend);
        read_json_int(obj, "resinType", s.post_cure.resin_type);
        read_json_int(obj, "pigment", s.post_cure.pigment);
        read_json_int(obj, "uvStation", s.post_cure.uv_station);
        read_json_float(obj, "customUvMw", s.post_cure.custom_uv_mw);
        read_json_int(obj, "cureMethod", s.post_cure.cure_method);
        read_json_int(obj, "targetGoal", s.post_cure.target_goal);
        read_json_int(obj, "partGeometry", s.post_cure.part_geometry);
        read_json_float(obj, "wallThicknessMm", s.post_cure.wall_thickness_mm);
        read_json_float(obj, "chamberTempC", s.post_cure.chamber_temp_c);
        read_json_int(obj, "expMarginPct", s.post_cure.exp_margin_pct);
    }

    if (auto obj = extract_json_object_body(json, "uvSim"); !obj.empty()) {
        read_json_bool(obj, "showOverlay", s.uv_sim.show_overlay);
        read_json_float(obj, "lampPosX", s.uv_sim.lamp_pos_x);
        read_json_float(obj, "lampPosY", s.uv_sim.lamp_pos_y);
        read_json_float(obj, "lampPosZ", s.uv_sim.lamp_pos_z);
        read_json_float(obj, "lampOpticalWatts", s.uv_sim.lamp_optical_watts);
        read_json_float(obj, "beamHalfAngleDeg", s.uv_sim.beam_half_angle_deg);
        read_json_int(obj, "foilBouncePct", s.uv_sim.foil_bounce_pct);
        read_json_bool(obj, "turntable360", s.uv_sim.turntable_360);
        read_json_bool(obj, "enableSelfShadows", s.uv_sim.enable_self_shadows);
        read_json_bool(obj, "liveDiySync", s.uv_sim.live_diy_sync);
    }

    return true;
}

ProjectIoResult save_sr6_project_raw_json(const std::string& path,
                                          const Scene& scene,
                                          const std::string& settings_json,
                                          int compression_level) {
    ProjectIoResult res;
    if (settings_json.size() > kMaxJsonHeaderBytes) {
        res.message = "Project JSON header exceeds maximum allowed size.";
        return res;
    }

    BinWriter raw_scene;
    serialize_scene_binary(scene, raw_scene);
    const auto& raw_buf = raw_scene.data();

    uLongf comp_bound = ::compressBound(static_cast<uLong>(raw_buf.size()));
    std::vector<uint8_t> comp_buf(comp_bound);
    int zlvl = std::clamp(compression_level, 0, 9);
    int zrc = ::compress2(comp_buf.data(), &comp_bound, raw_buf.data(),
                          static_cast<uLong>(raw_buf.size()), zlvl);
    if (zrc != Z_OK) {
        res.message = "zlib compression failed (code " + std::to_string(zrc) + ").";
        return res;
    }
    comp_buf.resize(static_cast<std::size_t>(comp_bound));

    BinWriter file_buf;
    file_buf.reserve(32 + settings_json.size() + comp_buf.size() + 4);
    file_buf.write_bytes(kSr6Magic, 8);
    file_buf.write_u16(kSr6Version);
    file_buf.write_u16(kSr6FlagZlib);
    file_buf.write_u32(static_cast<uint32_t>(settings_json.size()));
    file_buf.write_u64(static_cast<uint64_t>(raw_buf.size()));
    file_buf.write_u64(static_cast<uint64_t>(comp_buf.size()));
    if (!settings_json.empty()) file_buf.write_bytes(settings_json.data(), settings_json.size());
    if (!comp_buf.empty()) file_buf.write_bytes(comp_buf.data(), comp_buf.size());

    uint32_t crc = static_cast<uint32_t>(
        ::crc32(::crc32(0L, Z_NULL, 0), file_buf.data().data(),
                static_cast<uInt>(file_buf.data().size())));
    file_buf.write_u32(crc);

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        res.message = "Failed to open project file for writing: " + path;
        return res;
    }
    out.write(reinterpret_cast<const char*>(file_buf.data().data()),
              static_cast<std::streamsize>(file_buf.data().size()));
    if (!out.good()) {
        res.message = "I/O error while writing project file: " + path;
        return res;
    }

    res.ok = true;
    res.format_version = kSr6Version;
    res.object_count = scene.objects().size();
    res.group_count = scene.groups().size();
    res.total_triangles = scene.total_triangles();
    res.uncompressed_bytes = raw_buf.size();
    res.compressed_bytes = file_buf.data().size();
    res.crc32 = crc;
    res.message = "Saved .sr6 project (" + std::to_string(res.object_count) + " objects, " +
                  std::to_string(res.group_count) + " groups, " +
                  std::to_string(res.total_triangles) + " tris, " +
                  MemoryBudget::format_bytes(res.compressed_bytes) + ").";
    return res;
}

ProjectIoResult load_sr6_project_raw_json(const std::string& path,
                                          Scene& out_scene,
                                          std::string& out_settings_json) {
    ProjectIoResult res;
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        res.message = "Failed to open .sr6 project file: " + path;
        return res;
    }
    const std::streamoff fsize = in.tellg();
    if (fsize < 36) {
        res.message = "File is too small to be a valid .sr6 project.";
        return res;
    }
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<std::size_t>(fsize));
    if (!in.read(reinterpret_cast<char*>(bytes.data()), fsize)) {
        res.message = "Failed to read .sr6 project file.";
        return res;
    }

    // Verify full-file CRC-32 footer
    const std::size_t body_len = bytes.size() - 4;
    uint32_t stored_crc = static_cast<uint32_t>(bytes[body_len]) |
                          (static_cast<uint32_t>(bytes[body_len + 1]) << 8) |
                          (static_cast<uint32_t>(bytes[body_len + 2]) << 16) |
                          (static_cast<uint32_t>(bytes[body_len + 3]) << 24);
    uint32_t computed_crc = static_cast<uint32_t>(
        ::crc32(::crc32(0L, Z_NULL, 0), bytes.data(), static_cast<uInt>(body_len)));
    if (stored_crc != computed_crc) {
        res.message = "CRC-32 checksum mismatch — .sr6 project file is corrupted.";
        return res;
    }

    BinReader hdr(bytes.data(), body_len);
    char magic[8] = {};
    uint16_t version = 0, flags = 0;
    uint32_t json_len = 0;
    uint64_t raw_len = 0, comp_len = 0;
    if (!hdr.read_bytes(magic, 8) || std::memcmp(magic, kSr6Magic, 8) != 0) {
        res.message = "Invalid .sr6 magic signature.";
        return res;
    }
    if (!hdr.read_u16(version) || !hdr.read_u16(flags) || !hdr.read_u32(json_len) ||
        !hdr.read_u64(raw_len) || !hdr.read_u64(comp_len)) {
        res.message = "Truncated .sr6 header.";
        return res;
    }
    if (version == 0 || version > kSr6Version) {
        res.message = "Unsupported .sr6 format version " + std::to_string(version) + ".";
        return res;
    }
    if (json_len > kMaxJsonHeaderBytes || raw_len > kMaxScenePayloadBytes ||
        32ULL + json_len + comp_len != body_len) {
        res.message = "Invalid .sr6 section lengths.";
        return res;
    }

    out_settings_json.assign(reinterpret_cast<const char*>(bytes.data() + 32), json_len);
    const uint8_t* payload_ptr = bytes.data() + 32 + json_len;

    std::vector<uint8_t> raw_buf;
    const uint8_t* scene_ptr = payload_ptr;
    std::size_t scene_len = static_cast<std::size_t>(comp_len);
    if ((flags & kSr6FlagZlib) != 0) {
        if (!MemoryBudget::instance().can_allocate(raw_len)) {
            res.message = "Uncompressed .sr6 scene exceeds RAM budget.";
            return res;
        }
        raw_buf.resize(static_cast<std::size_t>(raw_len));
        uLongf dest_len = static_cast<uLongf>(raw_len);
        int zrc = ::uncompress(raw_buf.data(), &dest_len, payload_ptr, static_cast<uLong>(comp_len));
        if (zrc != Z_OK || dest_len != raw_len) {
            res.message = "zlib decompression failed while loading .sr6 project (code " +
                          std::to_string(zrc) + ").";
            return res;
        }
        scene_ptr = raw_buf.data();
        scene_len = raw_buf.size();
    }

    std::size_t obj_cnt = 0, grp_cnt = 0, total_tris = 0;
    std::string err;
    if (!deserialize_scene_binary(scene_ptr, scene_len, out_scene, obj_cnt, grp_cnt, total_tris, err)) {
        res.message = err;
        return res;
    }

    res.ok = true;
    res.format_version = version;
    res.object_count = obj_cnt;
    res.group_count = grp_cnt;
    res.total_triangles = total_tris;
    res.uncompressed_bytes = raw_len;
    res.compressed_bytes = bytes.size();
    res.crc32 = computed_crc;
    res.message = "Loaded .sr6 project (" + std::to_string(obj_cnt) + " objects, " +
                  std::to_string(grp_cnt) + " groups, " +
                  std::to_string(total_tris) + " tris).";
    return res;
}

ProjectIoResult save_sr6_project(const std::string& path,
                                 const Scene& scene,
                                 const ProjectSettings& settings,
                                 int compression_level) {
    return save_sr6_project_raw_json(path, scene, serialize_project_settings_json(settings), compression_level);
}

ProjectIoResult load_sr6_project(const std::string& path,
                                 Scene& out_scene,
                                 ProjectSettings& out_settings) {
    std::string json;
    ProjectIoResult res = load_sr6_project_raw_json(path, out_scene, json);
    if (!res.ok) return res;
    parse_project_settings_json(json, out_settings);
    return res;
}

std::size_t count_selection_attached_supports(const Scene& scene) {
    std::size_t attached = 0;
    (void)collect_scene_export_objects(scene, true, false, &attached);
    return attached;
}

std::vector<const SceneObject*> collect_scene_export_objects(
    const Scene& scene,
    bool selected_only,
    bool include_attached_supports,
    std::size_t* out_attached_supports_available) {
    std::vector<const SceneObject*> result;
    std::size_t attached_avail = 0;

    if (!selected_only) {
        for (const auto& o : scene.objects()) {
            if (o.visible && !o.mesh.empty()) {
                result.push_back(&o);
            }
        }
        if (out_attached_supports_available) *out_attached_supports_available = 0;
        return result;
    }

    std::unordered_set<uint64_t> selected_set;
    for (const SceneObject* o : scene.selected_objects()) {
        if (o && !o->mesh.empty()) {
            selected_set.insert(o->id);
        }
    }

    std::unordered_set<uint64_t> emitted;
    for (const SceneObject* o : scene.selected_objects()) {
        if (!o || o->mesh.empty()) continue;
        if (emitted.insert(o->id).second) {
            result.push_back(o);
        }
        if (!o->is_support_mesh) {
            const SceneObject* sup = scene.find_support_object_for(o->id);
            if (sup && !sup->mesh.empty() && selected_set.find(sup->id) == selected_set.end()) {
                ++attached_avail;
                if (include_attached_supports && emitted.insert(sup->id).second) {
                    result.push_back(sup);
                }
            }
        }
    }

    if (out_attached_supports_available) *out_attached_supports_available = attached_avail;
    return result;
}

} // namespace sandyr6
