#include "core/supports.hpp"
#include "core/memory_budget.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <queue>
#include <tuple>
#include <unordered_map>

namespace sandyr6 {

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kDegToRad = kPi / 180.0f;

// Builds an orthonormal basis (u, v) perpendicular to unit vector `w`
void make_basis(const Vec3& w, Vec3& u, Vec3& v) {
    Vec3 ref = (std::fabs(w.z) < 0.9f) ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{1.0f, 0.0f, 0.0f};
    u = ref.cross(w).normalized();
    v = w.cross(u).normalized();
}

// Appends a watertight tapered cylinder/frustum between p0 (radius r0) and p1 (radius r1)
void append_frustum(Mesh& m, const Vec3& p0, const Vec3& p1,
                    float r0, float r1, int segs,
                    bool cap_start = true, bool cap_end = true)
{
    Vec3 axis = p1 - p0;
    float len = axis.length();
    if (len < 1e-4f || (r0 < 1e-4f && r1 < 1e-4f)) return;
    Vec3 dir = axis / len;
    Vec3 u, v;
    make_basis(dir, u, v);

    std::vector<uint32_t> ring0(segs), ring1(segs);
    for (int i = 0; i < segs; ++i) {
        float ang = kTwoPi * static_cast<float>(i) / static_cast<float>(segs);
        Vec3 radial = u * std::cos(ang) + v * std::sin(ang);
        ring0[i] = m.add_vertex(p0 + radial * std::max(0.01f, r0));
        ring1[i] = m.add_vertex(p1 + radial * std::max(0.01f, r1));
    }

    for (int i = 0; i < segs; ++i) {
        int next = (i + 1) % segs;
        m.add_triangle(ring0[i], ring0[next], ring1[next]);
        m.add_triangle(ring0[i], ring1[next], ring1[i]);
    }

    if (cap_start) {
        uint32_t c0 = m.add_vertex(p0);
        for (int i = 0; i < segs; ++i) {
            int next = (i + 1) % segs;
            m.add_triangle(c0, ring0[next], ring0[i]);
        }
    }
    if (cap_end) {
        uint32_t c1 = m.add_vertex(p1);
        for (int i = 0; i < segs; ++i) {
            int next = (i + 1) % segs;
            m.add_triangle(c1, ring1[i], ring1[next]);
        }
    }
}

// Appends a compact watertight UV sphere at `center` with `radius` (used for Chitubox contact balls & knee joints)
void append_sphere(Mesh& m, const Vec3& center, float radius, int rings, int sectors) {
    if (radius < 1e-4f) return;
    uint32_t south = m.add_vertex(center + Vec3{0.0f, 0.0f, -radius});
    uint32_t north = m.add_vertex(center + Vec3{0.0f, 0.0f,  radius});

    std::vector<std::vector<uint32_t>> rverts(rings - 1, std::vector<uint32_t>(sectors));
    for (int r = 1; r < rings; ++r) {
        float phi = -kPi * 0.5f + kPi * static_cast<float>(r) / static_cast<float>(rings);
        float z = center.z + radius * std::sin(phi);
        float xy = radius * std::cos(phi);
        for (int s = 0; s < sectors; ++s) {
            float th = kTwoPi * static_cast<float>(s) / static_cast<float>(sectors);
            rverts[r - 1][s] = m.add_vertex(center.x + xy * std::cos(th),
                                            center.y + xy * std::sin(th), z);
        }
    }
    for (int s = 0; s < sectors; ++s) {
        int next = (s + 1) % sectors;
        m.add_triangle(south, rverts[0][next], rverts[0][s]);
    }
    for (int r = 0; r < rings - 2; ++r) {
        for (int s = 0; s < sectors; ++s) {
            int next = (s + 1) % sectors;
            m.add_triangle(rverts[r][s], rverts[r][next], rverts[r + 1][next]);
            m.add_triangle(rverts[r][s], rverts[r + 1][next], rverts[r + 1][s]);
        }
    }
    for (int s = 0; s < sectors; ++s) {
        int next = (s + 1) % sectors;
        m.add_triangle(north, rverts[rings - 2][s], rverts[rings - 2][next]);
    }
}

// Appends a beveled Chitubox-style rectangular skate raft spanning [min_x, max_x] x [min_y, max_y] at Z=[0, thickness]
void append_beveled_raft(Mesh& m, float min_x, float max_x, float min_y, float max_y, float thickness) {
    float bevel = std::min(1.0f, thickness * 0.8f);
    // Bottom rectangle (slightly wider by bevel for scraper lip)
    uint32_t b0 = m.add_vertex(min_x - bevel, min_y - bevel, 0.0f);
    uint32_t b1 = m.add_vertex(max_x + bevel, min_y - bevel, 0.0f);
    uint32_t b2 = m.add_vertex(max_x + bevel, max_y + bevel, 0.0f);
    uint32_t b3 = m.add_vertex(min_x - bevel, max_y + bevel, 0.0f);
    // Top rectangle
    uint32_t t0 = m.add_vertex(min_x, min_y, thickness);
    uint32_t t1 = m.add_vertex(max_x, min_y, thickness);
    uint32_t t2 = m.add_vertex(max_x, max_y, thickness);
    uint32_t t3 = m.add_vertex(min_x, max_y, thickness);

    // Top (+Z)
    m.add_triangle(t0, t1, t2); m.add_triangle(t0, t2, t3);
    // Bottom (-Z)
    m.add_triangle(b0, b2, b1); m.add_triangle(b0, b3, b2);
    // Sides
    m.add_triangle(b0, b1, t1); m.add_triangle(b0, t1, t0);
    m.add_triangle(b1, b2, t2); m.add_triangle(b1, t2, t1);
    m.add_triangle(b2, b3, t3); m.add_triangle(b2, t3, t2);
    m.add_triangle(b3, b0, t0); m.add_triangle(b3, t0, t3);
}

// Helper: raycast in world space against a pre-transformed SoA world mesh using AVX 1.0
RaycastHit raycast_world_soa(const AlignedVector<float>& wx,
                             const AlignedVector<float>& wy,
                             const AlignedVector<float>& wz,
                             const Mesh& mesh,
                             const Ray& ray,
                             float max_t)
{
    return avx_raycast_mesh(wx.data(), wy.data(), wz.data(),
                            mesh.i0.data(), mesh.i1.data(), mesh.i2.data(),
                            mesh.triangle_count(), ray, max_t);
}

bool route_pin_on_world_soa(const AlignedVector<float>& wx,
                            const AlignedVector<float>& wy,
                            const AlignedVector<float>& wz,
                            const Mesh& mesh,
                            const Vec3& hit_pos,
                            const Vec3& hit_normal,
                            const SupportSettings& settings,
                            bool is_manual,
                            uint64_t pin_id,
                            SupportPin& out_pin)
{
    if (hit_pos.z < 0.25f) return false; // Already touching build plate

    out_pin = SupportPin{};
    out_pin.id = pin_id;
    out_pin.tip_pos = hit_pos;
    out_pin.tip_normal = hit_normal.normalized();
    out_pin.is_manual = is_manual;
    out_pin.top_diameter_mm = settings.top_diameter_mm;
    out_pin.mid_diameter_mm = settings.mid_diameter_mm;
    out_pin.bottom_diameter_mm = settings.bottom_diameter_mm;
    out_pin.bottom_height_mm = settings.bottom_height_mm;
    out_pin.contact_depth_mm = settings.contact_depth_mm;

    const float neck_len = std::min(settings.top_length_mm, std::max(0.4f, hit_pos.z * 0.55f));

    // Step 1: Compute neck direction (biased outward along horizontal normal so it exits the surface cleanly)
    Vec3 horiz_n{out_pin.tip_normal.x, out_pin.tip_normal.y, 0.0f};
    float hlen = horiz_n.length();
    Vec3 neck_dir{0.0f, 0.0f, -1.0f};
    if (hlen > 0.15f) {
        horiz_n = horiz_n / hlen;
        if (out_pin.tip_normal.z > 0.15f) {
            // Slightly upward-facing slope: angle further outward so the neck exits instead of piercing the mesh
            neck_dir = (horiz_n * 0.85f + Vec3{0.0f, 0.0f, -0.52f}).normalized();
        } else {
            neck_dir = (horiz_n * 0.35f + Vec3{0.0f, 0.0f, -1.0f}).normalized();
        }
    }
    // Reject upward-facing flat top surfaces where the neck would plunge straight into the solid
    if (neck_dir.dot(out_pin.tip_normal) < -0.10f) {
        return false;
    }

    float actual_neck_len = neck_len;
    const float start_eps = 0.12f;
    // If neck is long enough, check past the local surface neighborhood (0.35 mm) for an immediate wall/floor
    if (actual_neck_len > 0.65f) {
        constexpr float kLocalClear = 0.35f;
        Vec3 nstart = hit_pos + neck_dir * kLocalClear;
        float check_len = actual_neck_len - kLocalClear;
        RaycastHit nhit = raycast_world_soa(wx, wy, wz, mesh, Ray{nstart, neck_dir}, check_len);
        if (nhit.hit) {
            actual_neck_len = std::max(0.35f, (kLocalClear + nhit.t) * 0.65f);
        }
    }

    Vec3 neck_pt = hit_pos + neck_dir * actual_neck_len;
    if (neck_pt.z < 0.3f) {
        neck_pt = {hit_pos.x, hit_pos.y, std::max(0.2f, hit_pos.z * 0.5f)};
    }
    out_pin.neck_pos = neck_pt;
    out_pin.knee_pos = neck_pt;

    // Step 2: Check straight vertical drop from neck_pt down to Z=0 using AVX 1.0 raycast
    Ray down_ray{neck_pt + Vec3{0.0f, 0.0f, -start_eps}, {0.0f, 0.0f, -1.0f}};
    float drop_max_t = std::max(0.01f, neck_pt.z - start_eps);
    RaycastHit hit = raycast_world_soa(wx, wy, wz, mesh, down_ray, drop_max_t);

    if (!hit.hit) {
        // Clear vertical path all the way to the Halot R6 build plate!
        out_pin.base_pos = {neck_pt.x, neck_pt.y, 0.0f};
        out_pin.hits_model_base = false;
        return true;
    }

    // Step 3: Obstruction found! Either dog-leg outward to reach Z=0, or anchor model-to-model
    if (settings.touch_buildplate_only) {
        // Try angled outward escape rays around XY directions at two radii (prioritizing outward surface normal)
        Vec3 base_dir = (hlen > 0.05f) ? horiz_n : Vec3{1.0f, 0.0f, 0.0f};
        const int num_angles = 8;
        const float base_escape = std::clamp(neck_pt.z * 0.50f, 2.5f, 12.0f);
        const float escape_radii[2] = {base_escape, std::min(18.0f, base_escape * 1.65f)};
        for (float escape_dist : escape_radii) {
            for (int a = 0; a < num_angles; ++a) {
                float ang = (a == 0) ? 0.0f : (kTwoPi * static_cast<float>(a) / static_cast<float>(num_angles));
                float ca = std::cos(ang), sa = std::sin(ang);
                Vec3 d{base_dir.x * ca - base_dir.y * sa,
                       base_dir.x * sa + base_dir.y * ca, 0.0f};
                Vec3 candidate_knee = neck_pt + d * escape_dist +
                                      Vec3{0.0f, 0.0f, -std::min(neck_pt.z * 0.35f, escape_dist * 0.65f)};
                if (candidate_knee.z < 0.6f) continue;

                // Check segment neck_pt -> candidate_knee
                Vec3 seg = candidate_knee - neck_pt;
                float seg_len = seg.length();
                if (seg_len < 0.2f) continue;
                Ray seg_ray{neck_pt + (seg / seg_len) * start_eps, seg / seg_len};
                if (raycast_world_soa(wx, wy, wz, mesh, seg_ray, seg_len - start_eps).hit) continue;

                // Check vertical drop from candidate_knee -> Z=0
                Ray kdrop{candidate_knee + Vec3{0.0f, 0.0f, -start_eps}, {0.0f, 0.0f, -1.0f}};
                if (!raycast_world_soa(wx, wy, wz, mesh, kdrop, candidate_knee.z - start_eps).hit) {
                    out_pin.knee_pos = candidate_knee;
                    out_pin.base_pos = {candidate_knee.x, candidate_knee.y, 0.0f};
                    out_pin.hits_model_base = false;
                    return true;
                }
            }
        }
        // For manual placement, still allow model-to-model fallback so user's click never silently vanishes
        if (!is_manual) return false;
    }

    // Model-to-model anchor onto the lower surface
    out_pin.base_pos = hit.point;
    out_pin.hits_model_base = true;
    return true;
}

float ray_to_segment_dist_3d(const Ray& ray, const Vec3& a, const Vec3& b) {
    // Sample closest distance between ray and segment (compact & robust for short pins)
    Vec3 u = ray.dir;
    Vec3 v = b - a;
    Vec3 w = ray.origin - a;
    float a_dot = u.dot(u);
    float b_dot = u.dot(v);
    float c_dot = v.dot(v);
    float d_dot = u.dot(w);
    float e_dot = v.dot(w);
    float denom = a_dot * c_dot - b_dot * b_dot;

    float sc = 0.0f, tc = 0.0f;
    if (denom < 1e-7f) {
        sc = 0.0f;
        tc = (c_dot > 1e-7f) ? std::clamp(e_dot / c_dot, 0.0f, 1.0f) : 0.0f;
    } else {
        sc = (b_dot * e_dot - c_dot * d_dot) / denom;
        tc = (a_dot * e_dot - b_dot * d_dot) / denom;
        if (sc < 0.0f) sc = 0.0f;
        tc = std::clamp(tc, 0.0f, 1.0f);
        // Re-project sc onto ray for clamped tc
        Vec3 pt_seg = a + v * tc;
        sc = std::max(0.0f, (pt_seg - ray.origin).dot(u));
    }
    Vec3 p1 = ray.origin + u * sc;
    Vec3 p2 = a + v * tc;
    return (p1 - p2).length();
}

} // namespace

// --- Chitubox-style Light / Medium / Heavy Presets ---

SupportSettings SupportSettings::from_preset(SupportPreset preset) {
    SupportSettings s;
    switch (preset) {
    case SupportPreset::Light:
        s.top_diameter_mm     = 0.35f;
        s.top_length_mm       = 2.2f;
        s.contact_depth_mm    = 0.15f;
        s.mid_diameter_mm     = 0.90f;
        s.bottom_diameter_mm  = 3.40f;
        s.bottom_height_mm    = 0.80f;
        s.min_spacing_mm      = 4.5f;
        s.density_percent     = 50.0f;
        s.cantilever_reach_mm = 1.4f;
        s.brace_max_dist_mm   = 11.0f;
        s.brace_diameter_mm   = 0.55f;
        break;
    case SupportPreset::Medium:
        s.top_diameter_mm     = 0.50f;
        s.top_length_mm       = 2.8f;
        s.contact_depth_mm    = 0.20f;
        s.mid_diameter_mm     = 1.20f;
        s.bottom_diameter_mm  = 4.20f;
        s.bottom_height_mm    = 1.00f;
        s.min_spacing_mm      = 5.5f;
        s.density_percent     = 50.0f;
        s.cantilever_reach_mm = 1.6f;
        s.brace_max_dist_mm   = 12.0f;
        s.brace_diameter_mm   = 0.70f;
        break;
    case SupportPreset::Heavy:
        s.top_diameter_mm     = 0.80f;
        s.top_length_mm       = 3.5f;
        s.contact_depth_mm    = 0.30f;
        s.mid_diameter_mm     = 1.60f;
        s.bottom_diameter_mm  = 5.40f;
        s.bottom_height_mm    = 1.20f;
        s.min_spacing_mm      = 7.0f;
        s.density_percent     = 50.0f;
        s.cantilever_reach_mm = 1.8f;
        s.brace_max_dist_mm   = 14.0f;
        s.brace_diameter_mm   = 0.90f;
        break;
    }
    return s;
}

bool build_support_pin(const Mesh& target_mesh, const Mat4& target_world,
                       const Vec3& hit_pos, const Vec3& hit_normal,
                       const SupportSettings& settings,
                       bool is_manual, uint64_t pin_id,
                       SupportPin& out_pin)
{
    if (target_mesh.empty()) return false;
    const std::size_t nv = target_mesh.vertex_count();
    AlignedVector<float> wx(nv), wy(nv), wz(nv);
    avx_transform_points_copy(target_mesh.vx.data(), target_mesh.vy.data(), target_mesh.vz.data(),
                              wx.data(), wy.data(), wz.data(), nv, target_world);
    return route_pin_on_world_soa(wx, wy, wz, target_mesh, hit_pos, hit_normal,
                                  settings, is_manual, pin_id, out_pin);
}

SupportGenResult generate_auto_supports(const Mesh& target_mesh, const Mat4& target_world,
                                        const SupportSettings& settings,
                                        std::vector<SupportPin>& in_out_pins,
                                        uint64_t& next_pin_id,
                                        bool preserve_manual_pins)
{
    SupportGenResult res;
    if (target_mesh.empty()) {
        res.message = "Target mesh is empty.";
        return res;
    }

    // Keep manual pins if requested; clear previous auto pins
    if (preserve_manual_pins) {
        in_out_pins.erase(
            std::remove_if(in_out_pins.begin(), in_out_pins.end(),
                           [](const SupportPin& p) { return !p.is_manual; }),
            in_out_pins.end());
    } else {
        in_out_pins.clear();
    }

    const std::size_t nv = target_mesh.vertex_count();
    const std::size_t nt = target_mesh.triangle_count();

    // 1. AVX transform vertices to world space & compute AVX world face normals
    AlignedVector<float> wx(nv), wy(nv), wz(nv);
    avx_transform_points_copy(target_mesh.vx.data(), target_mesh.vy.data(), target_mesh.vz.data(),
                              wx.data(), wy.data(), wz.data(), nv, target_world);

    AlignedVector<float> fnx(nt), fny(nt), fnz(nt);
    const bool flip = (target_world.determinant_3x3() < 0.0f);
    avx_compute_face_normals_and_metrics(
        wx.data(), wy.data(), wz.data(),
        target_mesh.i0.data(),
        flip ? target_mesh.i2.data() : target_mesh.i1.data(),
        flip ? target_mesh.i1.data() : target_mesh.i2.data(),
        nt, fnx.data(), fny.data(), fnz.data());

    // 2. Spatial vertex welding (0.02 mm grid) so flat-shaded / split-normal meshes (boxes, OBJs, STLs)
    //    have exact topological connectivity across sharp creases instead of false floating-face islands.
    struct QuantKey {
        int32_t x, y, z;
        bool operator==(const QuantKey& o) const noexcept { return x == o.x && y == o.y && z == o.z; }
    };
    struct QuantHash {
        std::size_t operator()(const QuantKey& k) const noexcept {
            uint64_t h = static_cast<uint64_t>(static_cast<uint32_t>(k.x)) * 73856093ULL;
            h ^= static_cast<uint64_t>(static_cast<uint32_t>(k.y)) * 19349663ULL;
            h ^= static_cast<uint64_t>(static_cast<uint32_t>(k.z)) * 83492791ULL;
            return static_cast<std::size_t>(h);
        }
    };

    std::unordered_map<QuantKey, uint32_t, QuantHash> weld_map;
    weld_map.reserve(nv);
    std::vector<uint32_t> weld_id(nv);
    std::vector<Vec3> wpos;
    wpos.reserve(nv);

    constexpr float kWeldScale = 50.0f; // 0.02 mm welding cell
    for (std::size_t i = 0; i < nv; ++i) {
        QuantKey qk{
            static_cast<int32_t>(std::lround(wx[i] * kWeldScale)),
            static_cast<int32_t>(std::lround(wy[i] * kWeldScale)),
            static_cast<int32_t>(std::lround(wz[i] * kWeldScale))
        };
        auto [it, inserted] = weld_map.emplace(qk, static_cast<uint32_t>(wpos.size()));
        if (inserted) {
            wpos.push_back({wx[i], wy[i], wz[i]});
        } else {
            // Keep lowest Z sample for the welded vertex
            if (wz[i] < wpos[it->second].z) {
                wpos[it->second] = {wx[i], wy[i], wz[i]};
            }
        }
        weld_id[i] = it->second;
    }

    const std::size_t nw = wpos.size();
    std::vector<std::vector<uint32_t>> adj(nw);
    std::vector<uint8_t> wall_supported(nw, 0);

    const float cos_thresh = -std::cos(std::clamp(settings.overhang_angle_deg, 5.0f, 85.0f) * kDegToRad);
    const float spacing = settings.effective_spacing_mm();
    constexpr float kMinHeightAbovePlate = 0.35f;
    constexpr float kPlateauZTol = 0.08f;

    auto add_edge = [&](uint32_t u, uint32_t v) {
        if (u == v) return;
        adj[u].push_back(v);
        adj[v].push_back(u);
    };

    for (std::size_t t = 0; t < nt; ++t) {
        uint32_t wa = weld_id[target_mesh.i0[t]];
        uint32_t wb = weld_id[target_mesh.i1[t]];
        uint32_t wc = weld_id[target_mesh.i2[t]];
        add_edge(wa, wb);
        add_edge(wb, wc);
        add_edge(wc, wa);

        // If this triangle is self-supporting (wall or upward face), mark its upper vertices as
        // anchored by a downward-going self-supporting wall (enables cantilever filtering).
        if (fnz[t] >= cos_thresh) {
            float min_tri_z = std::min({wpos[wa].z, wpos[wb].z, wpos[wc].z});
            if (wpos[wa].z > min_tri_z + 0.20f) wall_supported[wa] = 1;
            if (wpos[wb].z > min_tri_z + 0.20f) wall_supported[wb] = 1;
            if (wpos[wc].z > min_tri_z + 0.20f) wall_supported[wc] = 1;
        }
    }
    for (std::size_t u = 0; u < nw; ++u) {
        if (wpos[u].z <= kMinHeightAbovePlate) wall_supported[u] = 1;
        if (!adj[u].empty()) {
            std::sort(adj[u].begin(), adj[u].end());
            adj[u].erase(std::unique(adj[u].begin(), adj[u].end()), adj[u].end());
        }
    }

    // Collect self-supporting wall anchor positions (for fast resin cantilever self-support check)
    std::vector<Vec3> wall_anchors;
    wall_anchors.reserve(nw / 4);
    for (std::size_t u = 0; u < nw; ++u) {
        if (wall_supported[u]) wall_anchors.push_back(wpos[u]);
    }
    // Sort wall anchors by Z for bounded binary-search windowing
    std::sort(wall_anchors.begin(), wall_anchors.end(),
              [](const Vec3& a, const Vec3& b) { return a.z < b.z; });

    // 3. Phase A: Connected equal-Z plateau BFS for true unsupported resin islands
    struct Candidate {
        Vec3 pos;
        Vec3 normal;
        bool is_island = false;
    };
    std::vector<Candidate> candidates;
    candidates.reserve(512);

    std::vector<uint8_t> visited(nw, 0);
    std::vector<uint32_t> comp;
    std::queue<uint32_t> q;

    for (std::size_t u = 0; u < nw; ++u) {
        if (visited[u] || adj[u].empty()) continue;
        if (wpos[u].z <= kMinHeightAbovePlate) {
            visited[u] = 1;
            continue;
        }

        // Quick rejection: if any direct neighbor is strictly lower, u cannot be a local minimum
        bool lower_found = false;
        for (uint32_t v : adj[u]) {
            if (wpos[v].z < wpos[u].z - kPlateauZTol) {
                lower_found = true;
                break;
            }
        }
        if (lower_found) {
            visited[u] = 1;
            continue;
        }

        // BFS over connected equal-Z plateau
        comp.clear();
        visited[u] = 1;
        q.push(static_cast<uint32_t>(u));
        float seed_z = wpos[u].z;
        float min_z = seed_z;
        bool has_lower_exit = false;

        while (!q.empty()) {
            uint32_t cur = q.front();
            q.pop();
            comp.push_back(cur);
            if (wpos[cur].z < min_z) min_z = wpos[cur].z;

            for (uint32_t nb : adj[cur]) {
                if (wpos[nb].z < seed_z - kPlateauZTol) {
                    has_lower_exit = true;
                } else if (!visited[nb] && std::fabs(wpos[nb].z - seed_z) <= kPlateauZTol) {
                    visited[nb] = 1;
                    q.push(nb);
                }
            }
        }

        if (has_lower_exit || comp.empty()) continue;

        // True unsupported island component! Measure XY span to distinguish point/small islands vs large flat bottoms.
        float min_x = std::numeric_limits<float>::max(), max_x = std::numeric_limits<float>::lowest();
        float min_y = std::numeric_limits<float>::max(), max_y = std::numeric_limits<float>::lowest();
        double sum_x = 0.0, sum_y = 0.0;
        for (uint32_t idx : comp) {
            const Vec3& p = wpos[idx];
            min_x = std::min(min_x, p.x); max_x = std::max(max_x, p.x);
            min_y = std::min(min_y, p.y); max_y = std::max(max_y, p.y);
            sum_x += p.x;
            sum_y += p.y;
        }
        float cx = static_cast<float>(sum_x / static_cast<double>(comp.size()));
        float cy = static_cast<float>(sum_y / static_cast<double>(comp.size()));
        float diam_xy = std::hypot(max_x - min_x, max_y - min_y);

        // Pick component vertex closest to XY centroid (guaranteed to lie on actual mesh geometry)
        uint32_t best_v = comp[0];
        float best_d2 = std::numeric_limits<float>::max();
        for (uint32_t idx : comp) {
            float dx = wpos[idx].x - cx;
            float dy = wpos[idx].y - cy;
            float d2 = dx * dx + dy * dy;
            if (d2 < best_d2) {
                best_d2 = d2;
                best_v = idx;
            }
        }

        ++res.islands_found;
        if (diam_xy <= spacing * 0.85f) {
            // Compact hanging island (chin, fingertip, stem tip): ONE dedicated high-priority anchor
            candidates.push_back({wpos[best_v], {0.0f, 0.0f, -1.0f}, true});
        } else {
            // Large flat bottom / rim plateau (e.g., lifted box, keycap rim, torus ring):
            // 1 guaranteed seed anchor + regular-spacing sampling across the plateau perimeter/vertices
            candidates.push_back({wpos[best_v], {0.0f, 0.0f, -1.0f}, true});
            for (uint32_t idx : comp) {
                if (idx != best_v) {
                    candidates.push_back({wpos[idx], {0.0f, 0.0f, -1.0f}, false});
                }
            }
        }
    }

    // 4. Phase B: Detect downward-facing overhang triangles exceeding overhang_angle_deg
    const float cantilever_mm = std::clamp(settings.cantilever_reach_mm, 0.0f, 4.0f);
    const float cantilever_sq = cantilever_mm * cantilever_mm;

    auto is_cantilever_supported = [&](const Vec3& p) -> bool {
        if (cantilever_mm <= 0.05f || wall_anchors.empty()) return false;
        // Check if a self-supporting wall anchor exists at [p.z - 2.0, p.z + 0.25] within horizontal cantilever reach
        float z_lo = p.z - 2.0f;
        float z_hi = p.z + 0.25f;
        auto it = std::lower_bound(wall_anchors.begin(), wall_anchors.end(), z_lo,
                                   [](const Vec3& a, float val) { return a.z < val; });
        for (; it != wall_anchors.end() && it->z <= z_hi; ++it) {
            float dx = p.x - it->x;
            float dy = p.y - it->y;
            if (dx * dx + dy * dy <= cantilever_sq) {
                return true;
            }
        }
        return false;
    };

    for (std::size_t t = 0; t < nt; ++t) {
        if (fnz[t] > cos_thresh) continue; // Self-supporting face

        uint32_t a = target_mesh.i0[t], b = target_mesh.i1[t], c = target_mesh.i2[t];
        Vec3 v0{wx[a], wy[a], wz[a]};
        Vec3 v1{wx[b], wy[b], wz[b]};
        Vec3 v2{wx[c], wy[c], wz[c]};
        Vec3 n{fnx[t], fny[t], fnz[t]};

        float tri_area = 0.5f * (v1 - v0).cross(v2 - v0).length();
        float max_edge = std::max({(v1 - v0).length(), (v2 - v1).length(), (v0 - v2).length()});

        // Skip microscopic bevel/chamfer slivers that are self-supporting in resin
        if (tri_area < 0.12f && max_edge < 0.9f) continue;

        int subdiv = std::clamp(static_cast<int>(std::ceil(max_edge / spacing)), 1, 12);

        if (subdiv == 1) {
            Vec3 ctr = (v0 + v1 + v2) / 3.0f;
            if (ctr.z > kMinHeightAbovePlate && !is_cantilever_supported(ctr)) {
                candidates.push_back({ctr, n, false});
                ++res.overhangs_found;
            }
        } else {
            for (int i = 0; i <= subdiv; ++i) {
                for (int j = 0; j <= subdiv - i; ++j) {
                    float u = static_cast<float>(i) / static_cast<float>(subdiv);
                    float v = static_cast<float>(j) / static_cast<float>(subdiv);
                    float w = 1.0f - u - v;
                    Vec3 p = v0 * w + v1 * u + v2 * v;
                    if (p.z > kMinHeightAbovePlate && !is_cantilever_supported(p)) {
                        candidates.push_back({p, n, false});
                        ++res.overhangs_found;
                    }
                }
            }
        }
    }

    // Prioritize true islands first, then lowest Z overhangs first (bottom-up print stability)
    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        if (a.is_island != b.is_island) return a.is_island > b.is_island;
        return a.pos.z < b.pos.z;
    });

    // 5. Spatial Poisson-disc filtering + AVX raycast routing
    const float spacing_sq = spacing * spacing;
    const float island_spacing = std::min(spacing, std::max(2.0f, spacing * 0.45f));
    const float island_spacing_sq = island_spacing * island_spacing;
    constexpr std::size_t kMaxAutoPins = 800;

    for (const auto& cand : candidates) {
        if (in_out_pins.size() >= kMaxAutoPins) break;

        float min_d2 = cand.is_island ? island_spacing_sq : spacing_sq;
        bool too_close = false;
        for (const auto& existing : in_out_pins) {
            Vec3 d = cand.pos - existing.tip_pos;
            // Emphasize horizontal XY footprint; allow separate higher overhang tiers when |dz| is large
            float d2 = d.x * d.x + d.y * d.y + 0.25f * d.z * d.z;
            if (d2 < min_d2) {
                too_close = true;
                break;
            }
        }
        if (too_close) continue;

        SupportPin pin;
        if (route_pin_on_world_soa(wx, wy, wz, target_mesh, cand.pos, cand.normal,
                                   settings, false, next_pin_id, pin))
        {
            ++next_pin_id;
            in_out_pins.push_back(pin);
            ++res.pins_placed;
        }
    }

    res.ok = true;
    res.message = "Auto-generated " + std::to_string(res.pins_placed) + " supports (" +
                  std::to_string(res.islands_found) + " islands detected).";
    return res;
}

SupportGenResult build_supports_mesh(const std::vector<SupportPin>& pins,
                                     const SupportSettings& settings,
                                     Mesh& out_mesh)
{
    SupportGenResult res;
    out_mesh.clear();
    if (pins.empty()) {
        res.ok = true;
        res.message = "No support pins to build.";
        return res;
    }

    const int segs = std::clamp(settings.radial_segments, 6, 24);
    // Estimate triangles: ~140 tris per pin + braces + raft
    std::size_t est_tris = pins.size() * 160 + 256;
    if (!MemoryBudget::instance().can_allocate(est_tris * 120ULL)) {
        res.message = "Support mesh exceeds 10 GB DDR3 RAM budget.";
        return res;
    }
    out_mesh.reserve(est_tris, est_tris);

    float raft_min_x = std::numeric_limits<float>::max();
    float raft_max_x = std::numeric_limits<float>::lowest();
    float raft_min_y = std::numeric_limits<float>::max();
    float raft_max_y = std::numeric_limits<float>::lowest();
    bool has_plate_base = false;

    for (const auto& pin : pins) {
        const float r_top = std::max(0.10f, pin.top_diameter_mm * 0.5f);
        const float r_mid = std::max(0.25f, pin.mid_diameter_mm * 0.5f);
        const float r_bot = std::max(r_mid, pin.bottom_diameter_mm * 0.5f);

        // 1. Contact tip sphere (penetrates slightly inward along -normal for strong resin bond)
        Vec3 contact_center = pin.tip_pos - pin.tip_normal * std::min(pin.contact_depth_mm, r_top * 0.9f);
        append_sphere(out_mesh, contact_center, r_top * 1.15f, 5, segs);

        // 2. Upper tapered neck (contact -> neck_pos)
        append_frustum(out_mesh, contact_center, pin.neck_pos, r_top, r_mid, segs, true, true);
        append_sphere(out_mesh, pin.neck_pos, r_mid, 5, segs);

        // 3. Optional dog-leg diagonal segment (neck_pos -> knee_pos)
        Vec3 col_top = pin.neck_pos;
        if ((pin.knee_pos - pin.neck_pos).length() > 0.1f) {
            append_frustum(out_mesh, pin.neck_pos, pin.knee_pos, r_mid, r_mid, segs, true, true);
            append_sphere(out_mesh, pin.knee_pos, r_mid, 5, segs);
            col_top = pin.knee_pos;
        }

        // 4. Main column + beveled build-plate foot (or model-to-model tip)
        if (!pin.hits_model_base) {
            float foot_h = std::min(pin.bottom_height_mm, std::max(0.2f, col_top.z * 0.5f));
            Vec3 foot_top{pin.base_pos.x, pin.base_pos.y, foot_h};
            Vec3 foot_bot{pin.base_pos.x, pin.base_pos.y, 0.0f};
            if (col_top.z > foot_h + 0.05f) {
                append_frustum(out_mesh, col_top, foot_top, r_mid, r_mid, segs, true, true);
            }
            // Beveled Chitubox skate foot
            append_frustum(out_mesh, foot_bot, foot_top, r_bot, r_bot * 0.72f, segs, true, true);

            raft_min_x = std::min(raft_min_x, pin.base_pos.x - r_bot);
            raft_max_x = std::max(raft_max_x, pin.base_pos.x + r_bot);
            raft_min_y = std::min(raft_min_y, pin.base_pos.y - r_bot);
            raft_max_y = std::max(raft_max_y, pin.base_pos.y + r_bot);
            has_plate_base = true;
        } else {
            // Model-to-model anchor: taper down to a small breakaway sphere on lower surface
            float col_len = (col_top - pin.base_pos).length();
            if (col_len > 1.2f) {
                Vec3 dir = (pin.base_pos - col_top) / col_len;
                Vec3 lower_neck = pin.base_pos - dir * std::min(1.5f, col_len * 0.35f);
                append_frustum(out_mesh, col_top, lower_neck, r_mid, r_mid, segs, true, true);
                append_frustum(out_mesh, lower_neck, pin.base_pos, r_mid, r_top, segs, true, true);
            } else {
                append_frustum(out_mesh, col_top, pin.base_pos, r_mid, r_top, segs, true, true);
            }
            append_sphere(out_mesh, pin.base_pos, r_top * 1.1f, 5, segs);
        }
    }

    // 5. Chitubox-style X-Cross-Bracing between nearby tall build-plate support shafts
    if (settings.cross_bracing && pins.size() >= 2) {
        const float max_d2 = settings.brace_max_dist_mm * settings.brace_max_dist_mm;
        const float min_d2 = 2.0f * 2.0f;
        const float r_brace = std::max(0.20f, settings.brace_diameter_mm * 0.5f);
        const float tier_step = 10.0f;

        // Collect all valid pillar pairs sorted by distance and greedily build a clean degree<=2 truss
        std::vector<std::tuple<float, std::size_t, std::size_t>> cand_edges;
        for (std::size_t i = 0; i < pins.size(); ++i) {
            if (pins[i].hits_model_base || pins[i].knee_pos.z < 2.8f) continue;
            for (std::size_t j = i + 1; j < pins.size(); ++j) {
                if (pins[j].hits_model_base || pins[j].knee_pos.z < 2.8f) continue;
                float dx = pins[i].base_pos.x - pins[j].base_pos.x;
                float dy = pins[i].base_pos.y - pins[j].base_pos.y;
                float d2 = dx * dx + dy * dy;
                if (d2 >= min_d2 && d2 <= max_d2) {
                    cand_edges.emplace_back(d2, i, j);
                }
            }
        }
        std::sort(cand_edges.begin(), cand_edges.end());

        std::vector<int> degree(pins.size(), 0);
        std::vector<std::pair<std::size_t, std::size_t>> brace_pairs;
        for (const auto& [d2, i, j] : cand_edges) {
            if (degree[i] >= 2 || degree[j] >= 2) continue;
            ++degree[i];
            ++degree[j];
            brace_pairs.emplace_back(i, j);
        }

        for (const auto& [i, j] : brace_pairs) {
            float z_top = std::min(pins[i].knee_pos.z, pins[j].knee_pos.z) - 0.3f;
            float z_lo = std::max(pins[i].bottom_height_mm, pins[j].bottom_height_mm) + 0.15f;
            if (z_top - z_lo < 1.5f) continue;

            for (float z0 = z_lo; z0 + 1.2f < z_top; z0 += tier_step) {
                float z1 = std::min(z_top, z0 + tier_step);
                Vec3 a0{pins[i].base_pos.x, pins[i].base_pos.y, z0};
                Vec3 a1{pins[i].base_pos.x, pins[i].base_pos.y, z1};
                Vec3 b0{pins[j].base_pos.x, pins[j].base_pos.y, z0};
                Vec3 b1{pins[j].base_pos.x, pins[j].base_pos.y, z1};
                // X-cross struts
                append_frustum(out_mesh, a0, b1, r_brace, r_brace, 6, true, true);
                append_frustum(out_mesh, b0, a1, r_brace, r_brace, 6, true, true);
                res.braces_added += 2;
            }
        }
    }

    // 6. Optional unified beveled skate raft at Z=[0, raft_thickness]
    if (settings.add_raft && has_plate_base) {
        float margin = std::max(0.5f, settings.raft_margin_mm);
        append_beveled_raft(out_mesh,
                            raft_min_x - margin, raft_max_x + margin,
                            raft_min_y - margin, raft_max_y + margin,
                            std::max(0.3f, settings.raft_thickness_mm));
    }

    out_mesh.recompute_normals_and_bounds();
    res.ok = true;
    res.pins_placed = pins.size();
    res.message = "Built support mesh: " + std::to_string(pins.size()) + " pillars, " +
                  std::to_string(res.braces_added) + " braces (" +
                  std::to_string(out_mesh.triangle_count()) + " tris).";
    return res;
}

int find_closest_support_pin(const std::vector<SupportPin>& pins,
                             const Ray& world_ray,
                             float max_dist_mm)
{
    int best_idx = -1;
    float best_dist = max_dist_mm;
    for (std::size_t i = 0; i < pins.size(); ++i) {
        const auto& p = pins[i];
        float d1 = ray_to_segment_dist_3d(world_ray, p.tip_pos, p.neck_pos);
        float d2 = ray_to_segment_dist_3d(world_ray, p.neck_pos, p.knee_pos);
        float d3 = ray_to_segment_dist_3d(world_ray, p.knee_pos, p.base_pos);
        float d = std::min({d1, d2, d3});
        if (d < best_dist) {
            best_dist = d;
            best_idx = static_cast<int>(i);
        }
    }
    return best_idx;
}

// --- Anti-Snap Support Thickness Calculator v2 (Creality Presets, Resin Blends & 13 Physical Factors) ---

ResinSupportMechanicalProfile get_resin_support_profile(ResinType type) {
    // Fields: type, preset, name, ref_T, visc_mPa_s, density, green_MPa, beta, fep_adh, brittle, hygro,
    //         base_tip, base_mid, base_depth, lift_spd, bot_lift_spd, lift_h, light_off
    switch (type) {
    case ResinType::FastHighSpeed:
        return {type, CrealityResinPreset::GenericFromResinType, "Fast / High-Speed (8K Rapid)",
                25.0f,  95.0f, 1.12f, 15.5f, 0.055f, 0.90f, 0.30f, 0.06f, 0.42f, 1.05f, 0.18f, 150.0f, 65.0f, 5.0f, 1.0f};
    case ResinType::Standard:
        return {type, CrealityResinPreset::GenericFromResinType, "Standard Photopolymer",
                25.0f, 280.0f, 1.12f, 14.0f, 0.068f, 1.00f, 0.38f, 0.08f, 0.48f, 1.15f, 0.20f, 120.0f, 55.0f, 5.5f, 1.5f};
    case ResinType::AbsLike:
        return {type, CrealityResinPreset::GenericFromResinType, "ABS-Like (Tough Rigid)",
                25.0f, 420.0f, 1.14f, 15.0f, 0.072f, 1.05f, 0.22f, 0.06f, 0.50f, 1.20f, 0.22f, 105.0f, 50.0f, 5.5f, 1.5f};
    case ResinType::WaterWashable:
        return {type, CrealityResinPreset::GenericFromResinType, "Water-Washable",
                25.0f, 260.0f, 1.12f, 11.8f, 0.070f, 1.06f, 0.65f, 0.45f, 0.54f, 1.25f, 0.24f, 100.0f, 50.0f, 5.5f, 1.5f};
    case ResinType::PlantBased:
        return {type, CrealityResinPreset::GenericFromResinType, "Plant-Based / Eco (PLA/Soy)",
                25.0f, 320.0f, 1.12f, 11.2f, 0.076f, 1.08f, 0.60f, 0.38f, 0.55f, 1.25f, 0.25f, 100.0f, 50.0f, 6.0f, 2.0f};
    case ResinType::ToughEngineering:
        return {type, CrealityResinPreset::GenericFromResinType, "Tough / Engineering (Nylon)",
                25.0f, 480.0f, 1.16f, 12.0f, 0.085f, 1.20f, 0.20f, 0.10f, 0.62f, 1.40f, 0.28f,  85.0f, 45.0f, 6.5f, 2.0f};
    case ResinType::CeramicFilled:
        return {type, CrealityResinPreset::GenericFromResinType, "Ceramic-Filled / High-Density",
                25.0f, 620.0f, 1.45f, 12.5f, 0.090f, 1.22f, 0.55f, 0.05f, 0.65f, 1.50f, 0.30f,  75.0f, 40.0f, 7.0f, 2.5f};
    case ResinType::CastableJewelry:
        return {type, CrealityResinPreset::GenericFromResinType, "Castable / Jewelry Wax-Resin",
                25.0f, 390.0f, 1.13f,  8.8f, 0.082f, 1.18f, 0.45f, 0.10f, 0.68f, 1.45f, 0.30f,  80.0f, 40.0f, 6.5f, 2.0f};
    case ResinType::FlexibleTpu:
        return {type, CrealityResinPreset::GenericFromResinType, "Flexible / Elastomeric (TPU)",
                25.0f, 550.0f, 1.12f,  7.5f, 0.092f, 1.28f, 0.12f, 0.08f, 0.75f, 1.60f, 0.35f,  70.0f, 35.0f, 7.5f, 2.5f};
    }
    return get_resin_support_profile(ResinType::Standard);
}

ResinSupportMechanicalProfile get_creality_resin_support_profile(CrealityResinPreset preset) {
    switch (preset) {
    case CrealityResinPreset::GenericFromResinType:
        return get_resin_support_profile(ResinType::Standard);
    case CrealityResinPreset::CrealityStandard:
        return {ResinType::Standard, preset, "Creality Standard UV",
                25.0f, 280.0f, 1.12f, 14.0f, 0.068f, 1.00f, 0.40f, 0.08f, 0.48f, 1.15f, 0.20f, 120.0f, 55.0f, 5.5f, 1.5f};
    case CrealityResinPreset::CrealityStandardPlus:
        return {ResinType::Standard, preset, "Creality Standard Plus (Rigid)",
                25.0f, 350.0f, 1.14f, 16.5f, 0.071f, 1.03f, 0.36f, 0.08f, 0.46f, 1.15f, 0.20f, 110.0f, 55.0f, 5.5f, 1.5f};
    case CrealityResinPreset::CrealityPlantBasedPla:
        return {ResinType::PlantBased, preset, "Creality Plant-Based PLA",
                25.0f, 320.0f, 1.12f, 11.4f, 0.078f, 1.09f, 0.62f, 0.38f, 0.56f, 1.26f, 0.26f,  95.0f, 48.0f, 6.0f, 2.0f};
    case CrealityResinPreset::CrealityWaterWashable:
        return {ResinType::WaterWashable, preset, "Creality Water-Washable",
                25.0f, 260.0f, 1.12f, 11.6f, 0.070f, 1.06f, 0.68f, 0.48f, 0.55f, 1.25f, 0.25f, 100.0f, 50.0f, 5.5f, 1.5f};
    case CrealityResinPreset::CrealityWaterWashablePlus:
        return {ResinType::WaterWashable, preset, "Creality Water-Washable Plus",
                25.0f, 280.0f, 1.14f, 13.8f, 0.070f, 1.04f, 0.50f, 0.40f, 0.50f, 1.20f, 0.22f, 110.0f, 52.0f, 5.5f, 1.5f};
    case CrealityResinPreset::CrealityAbsLike:
        return {ResinType::AbsLike, preset, "Creality ABS-Like",
                25.0f, 420.0f, 1.14f, 15.2f, 0.074f, 1.06f, 0.22f, 0.06f, 0.50f, 1.22f, 0.22f, 100.0f, 48.0f, 6.0f, 1.8f};
    case CrealityResinPreset::CrealityAbsLike2:
        return {ResinType::AbsLike, preset, "Creality ABS-Like 2.0",
                25.0f, 500.0f, 1.15f, 16.0f, 0.079f, 1.10f, 0.18f, 0.06f, 0.52f, 1.25f, 0.24f,  90.0f, 45.0f, 6.0f, 2.0f};
    case CrealityResinPreset::CrealityHighPrecision8K:
        return {ResinType::Standard, preset, "Creality 8K High-Precision",
                25.0f, 250.0f, 1.15f, 15.0f, 0.065f, 0.98f, 0.42f, 0.07f, 0.44f, 1.10f, 0.19f, 120.0f, 55.0f, 5.0f, 1.5f};
    case CrealityResinPreset::CrealityFast:
        return {ResinType::FastHighSpeed, preset, "Creality Fast / High-Speed",
                25.0f,  85.0f, 1.13f, 14.5f, 0.054f, 0.89f, 0.34f, 0.06f, 0.42f, 1.05f, 0.18f, 155.0f, 65.0f, 5.0f, 1.0f};
    case CrealityResinPreset::CrealityToughRigid:
        return {ResinType::ToughEngineering, preset, "Creality Tough / Engineering",
                25.0f, 480.0f, 1.16f, 13.0f, 0.084f, 1.18f, 0.20f, 0.10f, 0.60f, 1.38f, 0.27f,  85.0f, 45.0f, 6.5f, 2.0f};
    case CrealityResinPreset::CrealityFlexible:
        return {ResinType::FlexibleTpu, preset, "Creality Flexible / Elastomeric",
                25.0f, 550.0f, 1.12f,  7.8f, 0.092f, 1.28f, 0.10f, 0.08f, 0.74f, 1.58f, 0.34f,  70.0f, 35.0f, 7.5f, 2.5f};
    }
    return get_creality_resin_support_profile(CrealityResinPreset::CrealityStandard);
}

ResinSupportMechanicalProfile blend_resin_support_profiles(const std::vector<ResinBlendComponent>& components,
                                                           std::string* out_summary) {
    struct Entry {
        ResinSupportMechanicalProfile prof;
        float weight = 0.0f;
    };
    std::vector<Entry> valid;
    float sum_pct = 0.0f;
    for (const auto& c : components) {
        if (c.percent <= 0.001f) continue;
        // Merge duplicate presets cleanly
        bool merged = false;
        for (auto& e : valid) {
            if (e.prof.preset == c.preset) {
                e.weight += c.percent;
                merged = true;
                break;
            }
        }
        if (!merged) {
            valid.push_back({get_creality_resin_support_profile(c.preset), c.percent});
        }
        sum_pct += c.percent;
    }

    if (valid.empty() || sum_pct <= 0.001f) {
        auto p = get_creality_resin_support_profile(CrealityResinPreset::CrealityStandard);
        if (out_summary) *out_summary = p.name;
        return p;
    }

    for (auto& e : valid) e.weight /= sum_pct;

    if (valid.size() == 1) {
        if (out_summary) *out_summary = std::string("100% ") + valid[0].prof.name;
        return valid[0].prof;
    }

    // Grunberg-Nissan logarithmic viscosity mixing + linear/harmonic mechanical blending
    ResinSupportMechanicalProfile out{};
    out.type   = valid[0].prof.type;
    out.preset = valid[0].prof.preset;
    out.name   = "Custom Resin Blend";

    float log_visc = 0.0f;
    float lin_green = 0.0f;
    float inv_green = 0.0f;
    out.ref_temp_c = 0.0f;
    out.ref_density_g_ml = 0.0f;
    out.viscosity_beta_per_c = 0.0f;
    out.fep_adhesion_factor = 0.0f;
    out.brittleness_index = 0.0f;
    out.hygroscopic_sensitivity = 0.0f;
    out.base_tip_mm = 0.0f;
    out.base_mid_mm = 0.0f;
    out.base_contact_depth_mm = 0.0f;
    out.base_lift_speed_mm_m = 0.0f;
    out.base_bot_lift_spd_m = 0.0f;
    out.base_lift_height_mm = 0.0f;
    out.base_light_off_s = 0.0f;

    float max_w = -1.0f;
    std::string summary;
    for (std::size_t i = 0; i < valid.size(); ++i) {
        const auto& p = valid[i].prof;
        const float w = valid[i].weight;
        if (w > max_w) {
            max_w = w;
            out.type = p.type;
        }
        log_visc                    += w * std::log(std::max(30.0f, p.ref_viscosity_mpa_s));
        lin_green                   += w * p.green_tensile_mpa;
        inv_green                   += w / std::max(2.0f, p.green_tensile_mpa);
        out.ref_temp_c              += w * p.ref_temp_c;
        out.ref_density_g_ml        += w * p.ref_density_g_ml;
        out.viscosity_beta_per_c    += w * p.viscosity_beta_per_c;
        out.fep_adhesion_factor     += w * p.fep_adhesion_factor;
        out.brittleness_index       += w * p.brittleness_index;
        out.hygroscopic_sensitivity += w * p.hygroscopic_sensitivity;
        out.base_tip_mm             += w * p.base_tip_mm;
        out.base_mid_mm             += w * p.base_mid_mm;
        out.base_contact_depth_mm   += w * p.base_contact_depth_mm;
        out.base_lift_speed_mm_m    += w * p.base_lift_speed_mm_m;
        out.base_bot_lift_spd_m     += w * p.base_bot_lift_spd_m;
        out.base_lift_height_mm     += w * p.base_lift_height_mm;
        out.base_light_off_s        += w * p.base_light_off_s;

        if (!summary.empty()) summary += " + ";
        summary += std::to_string(static_cast<int>(std::round(w * 100.0f))) + "% " + p.name;
    }

    out.ref_viscosity_mpa_s = std::exp(log_visc);
    // Conservative blend tensile strength: 65% rule-of-mixtures + 35% harmonic bound with 0.97 miscibility factor
    const float harm_green = (inv_green > 1e-6f) ? (1.0f / inv_green) : lin_green;
    out.green_tensile_mpa = 0.97f * (0.65f * lin_green + 0.35f * harm_green);

    if (out_summary) *out_summary = summary;
    return out;
}

SupportThicknessEstimate estimate_support_thickness(const SupportThicknessInput& input) {
    // Resolve resin mechanical profile: Custom Blend > Creality Preset > Generic ResinType
    std::string blend_summary;
    ResinSupportMechanicalProfile prof{};
    bool has_blend = false;
    for (const auto& c : input.resin_blend) {
        if (c.percent > 0.001f) { has_blend = true; break; }
    }
    if (has_blend) {
        prof = blend_resin_support_profiles(input.resin_blend, &blend_summary);
    } else if (input.creality_preset != CrealityResinPreset::GenericFromResinType) {
        prof = get_creality_resin_support_profile(input.creality_preset);
        blend_summary = prof.name;
    } else {
        prof = get_resin_support_profile(input.resin_type);
        blend_summary = prof.name;
    }

    const float temp_c       = std::clamp(input.room_temp_c, 10.0f, 38.0f);
    const float humidity_pct = std::clamp(input.room_humidity_pct, 20.0f, 90.0f);
    const float footprint    = std::clamp(input.model_footprint_mm2, 25.0f, 12000.0f);
    const float vol_ml       = std::clamp(input.model_volume_ml, 0.2f, 800.0f);
    const float height_mm    = std::clamp(input.model_height_mm, 5.0f, 200.0f);
    const float layer_h_mm   = std::clamp(input.layer_height_mm, 0.02f, 0.10f);
    const float exp_margin   = std::clamp(input.exposure_margin_pct, -25.0f, 25.0f);
    const float tilt_deg     = std::clamp(input.model_tilt_deg, 0.0f, 60.0f);
    const int   fep_age      = std::clamp(input.fep_age_prints, 0, 250);
    const float density      = (input.resin_density_g_ml > 0.5f)
        ? std::clamp(input.resin_density_g_ml, 0.80f, 2.50f)
        : prof.ref_density_g_ml;

    // 1. Vat release film + FEP wear/slack age factor
    float film_mult = 1.00f;
    switch (input.vat_film) {
    case VatFilmType::StandardFep: film_mult = 1.00f; break;
    case VatFilmType::WornFep:     film_mult = 1.24f; break;
    case VatFilmType::NfepPfa:     film_mult = 0.82f; break;
    case VatFilmType::AcfFilm:     film_mult = 0.72f; break;
    }
    // Progressive FEP micro-clouding & tension loss over print cycles (+0% at 0..10 prints up to +18% at 200+)
    const float fep_age_mult = 1.0f + std::clamp(static_cast<float>(std::max(0, fep_age - 10)) / 190.0f, 0.0f, 1.0f) * 0.18f;
    const float total_film_mult = film_mult * fep_age_mult;

    // 2. Model geometry: cross-section suction, suspended weight, hollowing/suction-cup & tilt orientation
    float cavity_peel_mult = 1.00f;
    float cavity_mass_mult = 1.00f;
    switch (input.cavity_type) {
    case ModelCavityType::Solid:
        cavity_peel_mult = 1.00f;
        cavity_mass_mult = 1.00f;
        break;
    case ModelCavityType::HollowVented:
        cavity_peel_mult = 0.78f; // Vented hollow ring slashes XY peel cross-section & suction
        cavity_mass_mult = 0.45f;
        break;
    case ModelCavityType::HollowUnventedSuctionCup:
        cavity_peel_mult = 1.55f; // Trapped air/resin vacuum cup creates severe FEP snap shock!
        cavity_mass_mult = 0.75f;
        break;
    }

    // Orientation factor: flat 0 deg peels entire face at once (1.16x); 25-45 deg zipper-peels smoothly (0.88x)
    const float tilt_rad_norm = std::clamp(tilt_deg / 40.0f, 0.0f, 1.25f);
    const float orient_mult = (tilt_deg < 25.0f)
        ? (1.16f - (tilt_deg / 25.0f) * 0.16f)                  // 0 deg -> 1.16x, 25 deg -> 1.00x
        : (1.00f - std::min(1.0f, (tilt_deg - 25.0f) / 20.0f) * 0.12f); // 45 deg -> 0.88x
    (void)tilt_rad_norm;

    const float area_factor = std::clamp(std::pow(std::max(80.0f, footprint) / 600.0f, 0.22f), 0.82f, 1.48f);
    const float weight_g = vol_ml * cavity_mass_mult * density;
    const float mass_factor = std::clamp(1.0f + std::max(0.0f, weight_g - 15.0f) * 0.0025f, 1.0f, 1.32f);

    // 3. Pigment optical bond, layer height fatigue, exposure margin, lift speed hydrodynamic drag & rest time
    float pigment_mult = 1.00f;
    switch (input.pigment) {
    case ResinPigment::ClearTranslucent: pigment_mult = 0.94f; break;
    case ResinPigment::LightWhite:       pigment_mult = 1.00f; break;
    case ResinPigment::StandardGray:     pigment_mult = 1.02f; break;
    case ResinPigment::DarkBlack:        pigment_mult = 1.10f; break; // Shallower Dp -> slightly softer tip root
    }

    // Thinner layers (<0.05 mm) endure more peel cycles per mm with thinner green bridges
    const float layer_mult = std::clamp(std::pow(0.05f / layer_h_mm, 0.14f), 0.92f, 1.14f);

    // Exposure margin: under-exposure sharply weakens green tips; over-exposure increases FEP stick slightly
    const float exp_peel_mult = (exp_margin > 0.0f) ? (1.0f + exp_margin * 0.0048f) : 1.0f;
    const float exp_green_fac = (exp_margin < 0.0f)
        ? std::clamp(1.0f + exp_margin * 0.013f, 0.65f, 1.0f)
        : std::clamp(1.0f + exp_margin * 0.004f, 1.0f, 1.10f);

    // Hydrodynamic Stefan squeeze-film / lift-speed shock: scales as (v / v_ref)^0.38
    const float active_lift_spd = (input.active_lift_speed_mm_m > 1.0f)
        ? std::clamp(input.active_lift_speed_mm_m, 25.0f, 260.0f)
        : prof.base_lift_speed_mm_m;
    const float lift_speed_mult = std::clamp(std::pow(active_lift_spd / std::max(40.0f, prof.base_lift_speed_mm_m), 0.38f),
                                             0.84f, 1.48f);

    // Light-off settle delay penalty (when user's delay is shorter than what viscous resin needs)
    const float dt = std::clamp(prof.ref_temp_c - temp_c, -6.0f, 18.0f);
    const float visc_only = std::exp(prof.viscosity_beta_per_c * dt);
    const float eff_visc_mpa_s = prof.ref_viscosity_mpa_s * visc_only;
    const float visc_drag_norm = std::clamp(std::pow(prof.ref_viscosity_mpa_s / 280.0f, 0.16f), 0.84f, 1.18f);

    const float needed_rest_s = std::clamp(prof.base_light_off_s +
                                           (temp_c < 22.0f ? (22.0f - temp_c) * 0.22f : 0.0f) +
                                           (eff_visc_mpa_s > 600.0f ? 0.5f : 0.0f),
                                           0.8f, 6.0f);
    float light_off_mult = 1.00f;
    if (input.active_light_off_s >= 0.0f && input.active_light_off_s < needed_rest_s) {
        const float deficit = (needed_rest_s - input.active_light_off_s) / std::max(0.5f, needed_rest_s);
        light_off_mult = 1.0f + std::clamp(deficit, 0.0f, 1.0f) * 0.16f;
    }

    // Relative humidity impact on hygroscopic resins (Water-Washable & Plant-Based PLA soften above 60% RH)
    const float hum_excess = std::max(0.0f, humidity_pct - 55.0f) / 35.0f; // 0 at <=55%, 1 at 90%
    const float humidity_green_fac = std::clamp(1.0f - hum_excess * prof.hygroscopic_sensitivity * 0.28f, 0.85f, 1.0f);

    // Combined non-temperature load factor passed into Sandy Bridge AVX 1.0 / ARM NEON kernel
    const float combined_load = total_film_mult * area_factor * mass_factor *
                                cavity_peel_mult * orient_mult * pigment_mult *
                                layer_mult * exp_peel_mult * lift_speed_mult *
                                light_off_mult * visc_drag_norm /
                                std::sqrt(exp_green_fac * humidity_green_fac);

    // 4. Pack 8 room-temperature curve points + target room_temp_c into a 32-byte aligned 16-float batch
    //    and evaluate simultaneously with strict Sandy Bridge AVX 1.0 (or ARM64 NEON on Android)!
    alignas(32) float batch_temps[16] = {};
    alignas(32) float batch_tips[16]  = {};
    alignas(32) float batch_mult[16]  = {};
    for (std::size_t i = 0; i < 8; ++i) {
        batch_temps[i] = SupportThicknessEstimate::kTempCurveC[i];
    }
    for (std::size_t i = 8; i < 16; ++i) {
        batch_temps[i] = temp_c;
    }

    avx_eval_support_thickness_curve(batch_temps, batch_tips, batch_mult, 16,
                                     prof.ref_temp_c, prof.viscosity_beta_per_c,
                                     prof.base_tip_mm, combined_load);

    auto round_02 = [](float v) { return std::round(v * 50.0f) / 50.0f; };
    auto round_05 = [](float v) { return std::round(v * 20.0f) / 20.0f; };
    auto round_5  = [](float v) { return std::round(v / 5.0f) * 5.0f; };

    SupportThicknessEstimate out;
    out.effective_blend_summary   = blend_summary;
    out.effective_viscosity_mpa_s = eff_visc_mpa_s;
    out.effective_density_g_ml    = density;
    for (std::size_t i = 0; i < 8; ++i) {
        out.curve_tip_diam_mm[i] = std::clamp(round_02(batch_tips[i]), 0.30f, 1.70f);
        out.curve_peel_mult[i]   = batch_mult[i];
    }

    const float total_load = batch_mult[8];
    const float raw_tip_mm = batch_tips[8];
    out.viscosity_peel_multiplier = total_load;

    // 5. Derive complete anti-snap SupportSettings
    SupportSettings s = SupportSettings::from_preset(SupportPreset::Medium);
    const float height_buckling = std::clamp(std::pow(std::max(20.0f, height_mm) / 35.0f, 0.25f), 0.92f, 1.40f);
    const float brittle_depth_boost = 1.0f + prof.brittleness_index * 0.14f;

    s.top_diameter_mm    = std::clamp(round_02(raw_tip_mm), 0.30f, 1.70f);
    s.contact_depth_mm   = std::clamp(round_02(prof.base_contact_depth_mm * std::pow(total_load, 0.35f) * brittle_depth_boost), 0.14f, 0.60f);
    s.top_length_mm      = std::clamp(round_05(2.2f + (s.top_diameter_mm - 0.35f) * 2.0f), 2.0f, 5.0f);
    s.mid_diameter_mm    = std::clamp(round_05(prof.base_mid_mm * std::pow(total_load, 0.38f) * height_buckling), 0.85f, 2.90f);
    s.bottom_diameter_mm = std::clamp(round_05(3.2f + s.mid_diameter_mm * 1.45f), 3.2f, 8.8f);
    s.bottom_height_mm   = std::clamp(round_05(0.80f + (s.mid_diameter_mm - 1.0f) * 0.35f), 0.80f, 1.85f);
    s.brace_diameter_mm  = std::clamp(round_05(s.mid_diameter_mm * 0.58f), 0.55f, 1.45f);
    s.density_percent    = std::clamp(round_5(45.0f + (total_load - 1.0f) * 28.0f), 35.0f, 95.0f);
    s.min_spacing_mm     = std::clamp(round_05(5.8f / std::pow(total_load, 0.25f)), 2.8f, 6.5f);
    s.z_lift_mm          = (total_load >= 1.50f) ? 6.0f : 5.0f;

    s.cross_bracing = (temp_c < 22.0f || height_mm > 25.0f || total_load >= 1.15f ||
                       input.cavity_type == ModelCavityType::HollowUnventedSuctionCup);
    s.add_raft      = (total_load >= 1.35f || temp_c < 20.0f || footprint >= 1200.0f ||
                       input.cavity_type == ModelCavityType::HollowUnventedSuctionCup ||
                       prof.type == ResinType::FlexibleTpu ||
                       prof.type == ResinType::CeramicFilled);
    out.recommended_settings = s;

    // 6. Peel force vs. green-state tip tensile capacity & dominant risk identification
    const float cold_green_fac = std::max(0.68f, 1.0f - 0.015f * std::max(0.0f, 22.0f - temp_c));
    const float eff_green_mpa = prof.green_tensile_mpa * cold_green_fac * exp_green_fac * humidity_green_fac;
    out.effective_green_mpa = eff_green_mpa;

    // Typical FEP peel stress ~0.015 N/mm^2 at 25 C Standard FEP, modulated by all physical peel multipliers
    out.estimated_peel_force_n = footprint * 0.015f * prof.fep_adhesion_factor *
                                 total_film_mult * visc_only * visc_drag_norm *
                                 cavity_peel_mult * orient_mult * lift_speed_mult * exp_peel_mult;
    const float tip_area_mm2 = 0.25f * kPi * s.top_diameter_mm * s.top_diameter_mm;
    out.single_tip_capacity_n = std::max(0.25f, tip_area_mm2 * eff_green_mpa);

    // Higher safety factor for brittle resins or unvented suction cups
    float sf = 2.2f + prof.brittleness_index * 0.35f;
    if (input.cavity_type == ModelCavityType::HollowUnventedSuctionCup) sf += 0.35f;
    out.target_safety_factor = std::clamp(std::round(sf * 10.0f) / 10.0f, 2.2f, 2.8f);

    const float needed_pins = std::ceil((out.estimated_peel_force_n * out.target_safety_factor) / out.single_tip_capacity_n);
    out.min_recommended_pins = static_cast<uint32_t>(std::clamp(needed_pins, 4.0f, 300.0f));

    if (total_load >= 2.20f)      out.risk_level = SupportRiskLevel::Critical;
    else if (total_load >= 1.65f) out.risk_level = SupportRiskLevel::High;
    else if (total_load >= 1.25f) out.risk_level = SupportRiskLevel::Moderate;
    else                          out.risk_level = SupportRiskLevel::Low;

    // Identify #1 dominant risk contributor
    struct FactorScore { float score; const char* name; };
    const FactorScore factors[] = {
        {visc_only * visc_drag_norm,                   "Cold / High Resin Viscosity"},
        {cavity_peel_mult,                             "Unvented Hollow Suction Cup"},
        {total_film_mult,                              "FEP Film Stick / Wear"},
        {lift_speed_mult,                              "Fast Lift Speed Shock"},
        {orient_mult,                                  "Flat 0-deg Orientation Peel"},
        {area_factor * mass_factor,                    "Large Peel Footprint / Weight"},
        {1.0f / std::max(0.5f, exp_green_fac),         "Under-Exposed Green Tips"},
        {light_off_mult,                               "Short Light-Off Settle Delay"},
        {pigment_mult,                                 "Dark Pigment Shallow Cure"},
        {1.0f / std::max(0.5f, humidity_green_fac),    "High Room Humidity (Hygroscopic)"}
    };
    float top_score = 1.08f;
    const char* top_name = "Balanced (Nominal)";
    for (const auto& f : factors) {
        if (f.score > top_score) {
            top_score = f.score;
            top_name = f.name;
        }
    }
    out.dominant_risk_factor = top_name;

    // 7. Companion anti-snap Halot R6 motion recommendations
    const float speed_div = std::clamp(std::pow(visc_only * total_film_mult * cavity_peel_mult * visc_drag_norm, 0.52f),
                                       0.82f, 2.35f);
    out.recommended_lift_speed_mm_m  = std::clamp(round_5(prof.base_lift_speed_mm_m / speed_div), 35.0f, 165.0f);
    out.recommended_bot_lift_speed_m = std::clamp(round_5(prof.base_bot_lift_spd_m / std::sqrt(speed_div)), 25.0f, 75.0f);
    const float extra_lift = (visc_only > 1.5f ? 1.5f : (visc_only > 1.2f ? 0.5f : 0.0f)) +
                             (input.vat_film == VatFilmType::WornFep ? 1.5f : 0.0f) +
                             (fep_age >= 80 ? 1.0f : (fep_age >= 40 ? 0.5f : 0.0f)) +
                             (input.cavity_type == ModelCavityType::HollowUnventedSuctionCup ? 2.0f : 0.0f) +
                             (footprint > 2000.0f ? 1.5f : (footprint > 1000.0f ? 0.5f : 0.0f));
    out.recommended_lift_height_mm   = std::clamp(std::round((prof.base_lift_height_mm + extra_lift) * 2.0f) / 2.0f, 4.5f, 12.0f);
    out.recommended_light_off_s      = std::clamp(std::round(needed_rest_s * 2.0f) / 2.0f, 1.0f, 7.0f);

    // 8. Actionable multi-factor advice
    std::string advice;
    if (input.cavity_type == ModelCavityType::HollowUnventedSuctionCup) {
        advice += "SUCTION CUP WARNING: Add >= 2 drain/vent holes near the build-plate side of hollow cavities to cut +55% vacuum peel shock! ";
    }
    if (temp_c < 18.0f) {
        advice += "Cold room (<18 C) spikes viscosity to ~" + std::to_string(static_cast<int>(std::round(eff_visc_mpa_s))) +
                  " mPa.s: pre-warm resin bottle in a 35 C water bath to reach 25-28 C vat temp! ";
    } else if (temp_c < 22.0f) {
        advice += "Cool room (18-22 C, ~" + std::to_string(static_cast<int>(std::round(eff_visc_mpa_s))) +
                  " mPa.s): thickened tips, deeper contact bite & slower lift compensate for viscosity. ";
    }
    if (exp_margin < -5.0f) {
        advice += "Under-exposure weakens green tips severely — raise normal exposure or thicken tips. ";
    }
    if (lift_speed_mult > 1.15f) {
        advice += "Active lift speed (" + std::to_string(static_cast<int>(std::round(active_lift_spd))) +
                  " mm/m) adds peel shock — click 'Apply Safe Lift' (" +
                  std::to_string(static_cast<int>(std::round(out.recommended_lift_speed_mm_m))) + " mm/m). ";
    }
    if (tilt_deg < 15.0f && footprint >= 400.0f) {
        advice += "Flat orientation (<15 deg): tilting 30-45 deg turns simultaneous peel into gradual zipper release. ";
    }
    if (input.vat_film == VatFilmType::WornFep || fep_age >= 80) {
        advice += "Aged/worn FEP stretches & sticks: increase lift height or swap to fresh nFEP/PFA. ";
    }
    if (humidity_pct >= 68.0f && prof.hygroscopic_sensitivity >= 0.30f) {
        advice += "High humidity (>" + std::to_string(static_cast<int>(std::round(humidity_pct))) +
                  "%) softens hygroscopic PLA/Water-Washable green tips: keep exposure dialed in. ";
    }
    if (has_blend) {
        advice += "Mix thoroughly & let blend rest 5 min before printing so bubbles clear (" + blend_summary + "). ";
    }
    if (advice.empty()) {
        advice = "Optimal thermal & peel balance (~" + std::to_string(static_cast<int>(std::round(eff_visc_mpa_s))) +
                 " mPa.s). Apply thickness & safe lift for reliable prints.";
    }
    out.advice = advice;
    return out;
}

void apply_thickness_to_pins(std::vector<SupportPin>& pins, const SupportSettings& settings) {
    for (auto& p : pins) {
        p.top_diameter_mm    = settings.top_diameter_mm;
        p.mid_diameter_mm    = settings.mid_diameter_mm;
        p.bottom_diameter_mm = settings.bottom_diameter_mm;
        p.bottom_height_mm   = settings.bottom_height_mm;
        p.contact_depth_mm   = settings.contact_depth_mm;
    }
}

} // namespace sandyr6
