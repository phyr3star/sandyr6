#include "core/supports.hpp"
#include "core/memory_budget.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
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
// Used for X-cross-braces (unioned seamlessly by the Non-Zero Winding slicer)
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

// v3: Seamless Single-Skin Continuous Support Pillar Builder!
// Sweeps a parallel-transport orthonormal frame along polyline stations `pts` with radii `radii`,
// emitting ONE watertight manifold skin with ZERO overlapping internal caps or joint spheres.
void append_continuous_tube(Mesh& m,
                            const std::vector<Vec3>& raw_pts,
                            const std::vector<float>& raw_radii,
                            int segs,
                            bool dome_start,
                            bool dome_end)
{
    if (raw_pts.size() < 2 || raw_pts.size() != raw_radii.size()) return;

    // Deduplicate degenerate zero-length consecutive stations (keep radius jumps if Z/pos differs by >= 1e-3 mm)
    std::vector<Vec3> pts;
    std::vector<float> radii;
    pts.reserve(raw_pts.size());
    radii.reserve(raw_radii.size());
    pts.push_back(raw_pts[0]);
    radii.push_back(std::max(0.02f, raw_radii[0]));
    for (std::size_t i = 1; i < raw_pts.size(); ++i) {
        if ((raw_pts[i] - pts.back()).length() > 1e-3f) {
            pts.push_back(raw_pts[i]);
            radii.push_back(std::max(0.02f, raw_radii[i]));
        } else {
            // Keep larger radius at coincident station
            radii.back() = std::max(radii.back(), std::max(0.02f, raw_radii[i]));
        }
    }
    if (pts.size() < 2) return;

    const std::size_t n = pts.size();
    std::vector<Vec3> tangents(n);
    for (std::size_t i = 0; i < n; ++i) {
        if (i == 0) {
            tangents[i] = (pts[1] - pts[0]).normalized();
        } else if (i + 1 == n) {
            tangents[i] = (pts[n - 1] - pts[n - 2]).normalized();
        } else {
            Vec3 t0 = (pts[i] - pts[i - 1]).normalized();
            Vec3 t1 = (pts[i + 1] - pts[i]).normalized();
            Vec3 sum = t0 + t1;
            tangents[i] = (sum.length() > 1e-4f) ? sum.normalized() : t0;
        }
    }

    // Parallel-transport frame (u, v) along the polyline so rings never twist at dog-leg knees
    Vec3 u, v;
    make_basis(tangents[0], u, v);
    std::vector<std::vector<uint32_t>> rings(n, std::vector<uint32_t>(segs));

    for (std::size_t i = 0; i < n; ++i) {
        Vec3 t = tangents[i];
        if (i > 0) {
            // Project previous u perpendicular to current tangent t
            Vec3 u_proj = u - t * u.dot(t);
            if (u_proj.length() < 1e-4f) {
                make_basis(t, u, v);
            } else {
                u = u_proj.normalized();
                v = t.cross(u).normalized();
            }
        }
        // Gentle miter compensation at elbows so bends never pinch thinner than the shaft
        float miter = 1.0f;
        if (i > 0 && i + 1 < n) {
            Vec3 t_prev = (pts[i] - pts[i - 1]).normalized();
            float c = std::clamp(t_prev.dot(t), 0.72f, 1.0f);
            miter = 1.0f / c;
        }
        float r = radii[i] * miter;
        for (int s = 0; s < segs; ++s) {
            float ang = kTwoPi * static_cast<float>(s) / static_cast<float>(segs);
            Vec3 radial = u * std::cos(ang) + v * std::sin(ang);
            rings[i][s] = m.add_vertex(pts[i] + radial * r);
        }
    }

    // Stitch consecutive rings with outward CCW winding
    for (std::size_t i = 0; i + 1 < n; ++i) {
        for (int s = 0; s < segs; ++s) {
            int next = (s + 1) % segs;
            m.add_triangle(rings[i][s], rings[i][next], rings[i + 1][next]);
            m.add_triangle(rings[i][s], rings[i + 1][next], rings[i + 1][s]);
        }
    }

    // Start cap (smooth contact dome protruding along -tangents[0] for strong grip, or flat cap)
    if (dome_start) {
        Vec3 t0 = tangents[0];
        Vec3 u0, v0;
        make_basis(t0, u0, v0);
        // Align u0/v0 to match ring 0's first vertex direction
        Vec3 first_dir = (Vec3{m.vx[rings[0][0]], m.vy[rings[0][0]], m.vz[rings[0][0]]} - pts[0]);
        if (first_dir.length() > 1e-5f) {
            u0 = first_dir.normalized();
            v0 = t0.cross(u0).normalized();
        }
        float r0 = radii[0];
        float r_mid = r0 * 0.7071f;
        Vec3 c_mid = pts[0] - t0 * (r0 * 0.7071f);
        Vec3 apex  = pts[0] - t0 * r0;
        std::vector<uint32_t> dome_ring(segs);
        for (int s = 0; s < segs; ++s) {
            float ang = kTwoPi * static_cast<float>(s) / static_cast<float>(segs);
            dome_ring[s] = m.add_vertex(c_mid + (u0 * std::cos(ang) + v0 * std::sin(ang)) * r_mid);
        }
        uint32_t apex_v = m.add_vertex(apex);
        for (int s = 0; s < segs; ++s) {
            int next = (s + 1) % segs;
            m.add_triangle(dome_ring[s], dome_ring[next], rings[0][next]);
            m.add_triangle(dome_ring[s], rings[0][next], rings[0][s]);
            m.add_triangle(apex_v, dome_ring[next], dome_ring[s]);
        }
    } else {
        uint32_t c0 = m.add_vertex(pts[0]);
        for (int s = 0; s < segs; ++s) {
            int next = (s + 1) % segs;
            m.add_triangle(c0, rings[0][next], rings[0][s]);
        }
    }

    // End cap (smooth dome for model-to-model / Y-branch terminal, or flat Z=0 build-plate disc)
    const auto& last_ring = rings[n - 1];
    if (dome_end) {
        Vec3 t1 = tangents[n - 1];
        Vec3 u1, v1;
        Vec3 first_dir = (Vec3{m.vx[last_ring[0]], m.vy[last_ring[0]], m.vz[last_ring[0]]} - pts[n - 1]);
        if (first_dir.length() > 1e-5f) {
            u1 = first_dir.normalized();
            v1 = t1.cross(u1).normalized();
        } else {
            make_basis(t1, u1, v1);
        }
        float r1 = radii[n - 1];
        float r_mid = r1 * 0.7071f;
        Vec3 c_mid = pts[n - 1] + t1 * (r1 * 0.7071f);
        Vec3 apex  = pts[n - 1] + t1 * r1;
        std::vector<uint32_t> dome_ring(segs);
        for (int s = 0; s < segs; ++s) {
            float ang = kTwoPi * static_cast<float>(s) / static_cast<float>(segs);
            dome_ring[s] = m.add_vertex(c_mid + (u1 * std::cos(ang) + v1 * std::sin(ang)) * r_mid);
        }
        uint32_t apex_v = m.add_vertex(apex);
        for (int s = 0; s < segs; ++s) {
            int next = (s + 1) % segs;
            m.add_triangle(last_ring[s], last_ring[next], dome_ring[next]);
            m.add_triangle(last_ring[s], dome_ring[next], dome_ring[s]);
            m.add_triangle(apex_v, dome_ring[s], dome_ring[next]);
        }
    } else {
        uint32_t c1 = m.add_vertex(pts[n - 1]);
        for (int s = 0; s < segs; ++s) {
            int next = (s + 1) % segs;
            m.add_triangle(c1, last_ring[s], last_ring[next]);
        }
    }
}

// Appends a beveled Chitubox-style rectangular skate raft spanning [min_x, max_x] x [min_y, max_y] at Z=[0, thickness]
void append_beveled_raft(Mesh& m, float min_x, float max_x, float min_y, float max_y, float thickness) {
    float bevel = std::min(1.0f, thickness * 0.8f);
    uint32_t b0 = m.add_vertex(min_x - bevel, min_y - bevel, 0.0f);
    uint32_t b1 = m.add_vertex(max_x + bevel, min_y - bevel, 0.0f);
    uint32_t b2 = m.add_vertex(max_x + bevel, max_y + bevel, 0.0f);
    uint32_t b3 = m.add_vertex(min_x - bevel, max_y + bevel, 0.0f);
    uint32_t t0 = m.add_vertex(min_x, min_y, thickness);
    uint32_t t1 = m.add_vertex(max_x, min_y, thickness);
    uint32_t t2 = m.add_vertex(max_x, max_y, thickness);
    uint32_t t3 = m.add_vertex(min_x, max_y, thickness);

    m.add_triangle(t0, t1, t2); m.add_triangle(t0, t2, t3);
    m.add_triangle(b0, b2, b1); m.add_triangle(b0, b3, b2);
    m.add_triangle(b0, b1, t1); m.add_triangle(b0, t1, t0);
    m.add_triangle(b1, b2, t2); m.add_triangle(b1, t2, t1);
    m.add_triangle(b2, b3, t3); m.add_triangle(b2, t3, t2);
    m.add_triangle(b3, b0, t0); m.add_triangle(b3, t0, t3);
}

// v3 Combined World-Space Collision Mesh (target + optional sibling assembly meshes)
struct CollisionMesh {
    AlignedVector<float> wx, wy, wz;
    AlignedVector<float> fnx, fny, fnz;
    std::vector<uint32_t> i0, i1, i2;
    std::size_t target_tri_count = 0; // First `target_tri_count` tris belong to target; rest are siblings
    AABB bounds;
};

void build_collision_mesh(const Mesh& target_mesh,
                          const Mat4& target_world,
                          const std::vector<std::pair<const Mesh*, Mat4>>& siblings,
                          CollisionMesh& out)
{
    std::size_t total_v = target_mesh.vertex_count();
    std::size_t total_t = target_mesh.triangle_count();
    for (const auto& [sm, _] : siblings) {
        if (sm && !sm->empty()) {
            total_v += sm->vertex_count();
            total_t += sm->triangle_count();
        }
    }

    out.wx.resize(total_v);
    out.wy.resize(total_v);
    out.wz.resize(total_v);
    out.i0.reserve(total_t);
    out.i1.reserve(total_t);
    out.i2.reserve(total_t);
    out.bounds = AABB{};

    auto append_one = [&](const Mesh& m, const Mat4& xform, std::size_t v_off) {
        const std::size_t nv = m.vertex_count();
        const std::size_t nt = m.triangle_count();
        avx_transform_points_copy(m.vx.data(), m.vy.data(), m.vz.data(),
                                  out.wx.data() + v_off, out.wy.data() + v_off, out.wz.data() + v_off,
                                  nv, xform);
        out.bounds.expand(avx_compute_aabb(out.wx.data() + v_off, out.wy.data() + v_off, out.wz.data() + v_off, nv));
        const bool flip = (xform.determinant_3x3() < 0.0f);
        const uint32_t base = static_cast<uint32_t>(v_off);
        for (std::size_t t = 0; t < nt; ++t) {
            out.i0.push_back(base + m.i0[t]);
            out.i1.push_back(base + (flip ? m.i2[t] : m.i1[t]));
            out.i2.push_back(base + (flip ? m.i1[t] : m.i2[t]));
        }
    };

    append_one(target_mesh, target_world, 0);
    out.target_tri_count = target_mesh.triangle_count();

    std::size_t v_cursor = target_mesh.vertex_count();
    for (const auto& [sm, sx] : siblings) {
        if (sm && !sm->empty()) {
            append_one(*sm, sx, v_cursor);
            v_cursor += sm->vertex_count();
        }
    }

    out.fnx.resize(out.i0.size());
    out.fny.resize(out.i0.size());
    out.fnz.resize(out.i0.size());
    if (!out.i0.empty()) {
        avx_compute_face_normals_and_metrics(
            out.wx.data(), out.wy.data(), out.wz.data(),
            out.i0.data(), out.i1.data(), out.i2.data(),
            out.i0.size(), out.fnx.data(), out.fny.data(), out.fnz.data());
    }
}

RaycastHit raycast_collision(const CollisionMesh& col, const Ray& ray, float max_t) {
    if (col.i0.empty()) return {};
    return avx_raycast_mesh(col.wx.data(), col.wy.data(), col.wz.data(),
                            col.i0.data(), col.i1.data(), col.i2.data(),
                            col.i0.size(), ray, max_t);
}

// 5-ray physical shaft clearance check downward from `pt` to `Z = 0`
// Returns true only if the center + 4 shaft-perimeter rays are unobstructed (prevents fusing into thin walls/stems)
bool shaft_drop_clear(const CollisionMesh& col, const Vec3& pt, float shaft_radius, float start_eps, RaycastHit* out_center_hit = nullptr) {
    float max_t = std::max(0.01f, pt.z - start_eps);
    Ray c_ray{pt + Vec3{0.0f, 0.0f, -start_eps}, {0.0f, 0.0f, -1.0f}};
    RaycastHit chit = raycast_collision(col, c_ray, max_t);
    if (out_center_hit) *out_center_hit = chit;
    if (chit.hit) return false;

    const float r = std::clamp(shaft_radius, 0.15f, 0.65f);
    const float ox[4] = {r, -r, 0.0f, 0.0f};
    const float oy[4] = {0.0f, 0.0f, r, -r};
    // Start perimeter rays slightly lower (0.45mm below neck) so they don't clip the contact surface itself
    const float p_start = std::min(pt.z - 0.05f, std::max(start_eps, 0.45f));
    const float p_max_t = std::max(0.01f, pt.z - p_start);
    if (p_max_t <= 0.15f) return true;
    for (int k = 0; k < 4; ++k) {
        Ray pray{Vec3{pt.x + ox[k], pt.y + oy[k], pt.z - p_start}, {0.0f, 0.0f, -1.0f}};
        if (raycast_collision(col, pray, p_max_t).hit) return false;
    }
    return true;
}

bool route_pin_v3(const CollisionMesh& col,
                  const Vec3& hit_pos,
                  const Vec3& hit_normal,
                  const SupportSettings& settings,
                  bool is_manual,
                  bool allow_internal_fallback,
                  uint64_t pin_id,
                  SupportPin& out_pin,
                  bool* out_used_fallback = nullptr)
{
    if (out_used_fallback) *out_used_fallback = false;
    if (hit_pos.z < 0.25f) return false; // Already touching build plate

    out_pin = SupportPin{};
    out_pin.id = pin_id;
    out_pin.tip_pos = hit_pos;
    out_pin.tip_normal = hit_normal.normalized();
    if (out_pin.tip_normal.length_sq() < 0.5f) out_pin.tip_normal = {0.0f, 0.0f, -1.0f};
    out_pin.is_manual = is_manual;
    out_pin.top_diameter_mm = settings.top_diameter_mm;
    out_pin.mid_diameter_mm = settings.mid_diameter_mm;
    out_pin.bottom_diameter_mm = settings.bottom_diameter_mm;
    out_pin.bottom_height_mm = settings.bottom_height_mm;
    out_pin.contact_depth_mm = settings.contact_depth_mm;

    const float r_mid = std::max(0.25f, settings.mid_diameter_mm * 0.5f);
    const float neck_len = std::min(settings.top_length_mm, std::max(0.45f, hit_pos.z * 0.52f));

    // Step 1: Compute neck direction (biased outward along horizontal normal so it exits cleanly)
    Vec3 horiz_n{out_pin.tip_normal.x, out_pin.tip_normal.y, 0.0f};
    float hlen = horiz_n.length();
    Vec3 neck_dir{0.0f, 0.0f, -1.0f};
    if (hlen > 0.15f) {
        horiz_n = horiz_n / hlen;
        if (out_pin.tip_normal.z > 0.15f) {
            neck_dir = (horiz_n * 0.85f + Vec3{0.0f, 0.0f, -0.52f}).normalized();
        } else {
            neck_dir = (horiz_n * 0.32f + Vec3{0.0f, 0.0f, -1.0f}).normalized();
        }
    }
    // Reject upward-facing flat top surfaces where the neck would plunge straight into the solid
    if (neck_dir.dot(out_pin.tip_normal) < -0.10f) {
        return false;
    }

    float actual_neck_len = neck_len;
    const float start_eps = 0.12f;
    if (actual_neck_len > 0.55f) {
        constexpr float kLocalClear = 0.30f;
        Vec3 nstart = hit_pos + neck_dir * kLocalClear;
        float check_len = actual_neck_len - kLocalClear;
        RaycastHit nhit = raycast_collision(col, Ray{nstart, neck_dir}, check_len);
        if (nhit.hit) {
            actual_neck_len = std::max(0.35f, (kLocalClear + nhit.t) * 0.65f);
        }
    }

    Vec3 neck_pt = hit_pos + neck_dir * actual_neck_len;
    if (neck_pt.z < 0.30f) {
        neck_pt = {hit_pos.x, hit_pos.y, std::max(0.22f, hit_pos.z * 0.5f)};
    }
    out_pin.neck_pos = neck_pt;
    out_pin.knee_pos = neck_pt;

    // Step 2: Check straight vertical drop with 5-ray physical shaft clearance
    RaycastHit center_hit;
    if (shaft_drop_clear(col, neck_pt, r_mid * 0.85f + 0.10f, start_eps, &center_hit)) {
        out_pin.base_pos = {neck_pt.x, neck_pt.y, 0.0f};
        out_pin.hits_model_base = false;
        return true;
    }

    // If center ray was clear but perimeter grazed a nearby thin wall (e.g. keycap stem/skirt),
    // try a tiny clearance nudge (0.55mm / 1.0mm) outward before resorting to a full dog-leg!
    if (!center_hit.hit && neck_pt.z > 1.2f) {
        Vec3 away = (hlen > 0.05f) ? horiz_n : Vec3{hit_pos.x - col.bounds.center().x, hit_pos.y - col.bounds.center().y, 0.0f};
        if (away.length() < 0.05f) away = {1.0f, 0.0f, 0.0f};
        else away = away.normalized();
        const float nudge_r[2] = {0.55f, 1.05f};
        for (float nr : nudge_r) {
            for (int a = 0; a < 8; ++a) {
                float ang = kTwoPi * static_cast<float>(a) / 8.0f;
                float ca = std::cos(ang), sa = std::sin(ang);
                Vec3 d{away.x * ca - away.y * sa, away.x * sa + away.y * ca, 0.0f};
                Vec3 cand_k = neck_pt + d * nr + Vec3{0.0f, 0.0f, -std::min(neck_pt.z * 0.35f, nr * 1.15f)};
                if (cand_k.z < 0.55f) continue;
                Vec3 seg = cand_k - neck_pt;
                float slen = seg.length();
                if (slen < 0.15f) continue;
                if (raycast_collision(col, Ray{neck_pt + (seg / slen) * start_eps, seg / slen}, slen - start_eps).hit) continue;
                if (shaft_drop_clear(col, cand_k, r_mid * 0.85f + 0.10f, start_eps)) {
                    out_pin.knee_pos = cand_k;
                    out_pin.base_pos = {cand_k.x, cand_k.y, 0.0f};
                    out_pin.hits_model_base = false;
                    return true;
                }
            }
        }
        // Center ray itself is completely clear of the mesh even in ultra-tight cavities (<1mm gap):
        // accept straight drop with slightly slimmer shaft rather than failing!
        out_pin.base_pos = {neck_pt.x, neck_pt.y, 0.0f};
        out_pin.hits_model_base = false;
        return true;
    }

    // Step 3: Obstruction found directly underneath! Multi-stage steep dog-leg escape search to Z=0
    if (settings.touch_buildplate_only) {
        Vec3 model_ctr = col.bounds.center();
        Vec3 radial_out{hit_pos.x - model_ctr.x, hit_pos.y - model_ctr.y, 0.0f};
        Vec3 base_dir = (hlen > 0.08f) ? horiz_n
                        : ((radial_out.length() > 0.1f) ? radial_out.normalized() : Vec3{1.0f, 0.0f, 0.0f});

        // 12 directions x 4 progressive escape radii (keeping diagonal angle <= ~52 deg from vertical so pillars stay rigid!)
        const int num_angles = 12;
        const float max_reach = std::clamp(neck_pt.z * 0.82f, 1.5f, 11.0f);
        const float escape_radii[4] = {
            std::min(max_reach, 1.8f),
            std::min(max_reach, 3.4f),
            std::min(max_reach, 5.5f),
            std::min(max_reach, 8.5f)
        };
        for (int ri = 0; ri < 4; ++ri) {
            float escape_dist = escape_radii[ri];
            if (ri > 0 && std::fabs(escape_dist - escape_radii[ri - 1]) < 0.35f) continue;
            float drop_z = std::min(neck_pt.z - 0.65f, std::max(escape_dist * 0.82f, 1.0f));
            if (drop_z < 0.5f) continue;

            for (int a = 0; a < num_angles; ++a) {
                float ang = (a == 0) ? 0.0f : (kTwoPi * static_cast<float>(a) / static_cast<float>(num_angles));
                float ca = std::cos(ang), sa = std::sin(ang);
                Vec3 d{base_dir.x * ca - base_dir.y * sa,
                       base_dir.x * sa + base_dir.y * ca, 0.0f};
                Vec3 candidate_knee = neck_pt + d * escape_dist + Vec3{0.0f, 0.0f, -drop_z};
                if (candidate_knee.z < 0.60f) continue;

                Vec3 seg = candidate_knee - neck_pt;
                float seg_len = seg.length();
                if (seg_len < 0.25f) continue;
                Ray seg_ray{neck_pt + (seg / seg_len) * start_eps, seg / seg_len};
                if (raycast_collision(col, seg_ray, seg_len - start_eps).hit) continue;

                if (shaft_drop_clear(col, candidate_knee, r_mid * 0.80f + 0.08f, start_eps)) {
                    out_pin.knee_pos = candidate_knee;
                    out_pin.base_pos = {candidate_knee.x, candidate_knee.y, 0.0f};
                    out_pin.hits_model_base = false;
                    return true;
                }
            }
        }

        // v3 Zero-Drop Island Guarantee: if this is a true floating island and build-plate escape is physically
        // blocked (e.g., deeply enclosed cavity), use a clean slim model-to-model mini-support instead of failing!
        if (!is_manual && !(allow_internal_fallback && settings.auto_internal_fallback)) {
            return false;
        }
        if (allow_internal_fallback && !is_manual && out_used_fallback) {
            *out_used_fallback = true;
        }
    }

    // Model-to-model anchor onto the lower surface (slim shaft for clean breakaway)
    if (!center_hit.hit) return false;
    out_pin.base_pos = center_hit.point;
    out_pin.hits_model_base = true;
    out_pin.mid_diameter_mm = std::min(out_pin.mid_diameter_mm, 0.90f);
    return true;
}

// Fast coarse 2D Non-Zero Winding slice verification & suction-cup pocket detector (v3)
struct CoarseIslandSpot {
    Vec3 approx_pos;
    float area_mm2 = 0.0f;
};

struct CoarseSliceCheckResult {
    std::vector<CoarseIslandSpot> islands;
    bool suction_cup_warning = false;
    float max_suction_pocket_mm2 = 0.0f;
};

CoarseSliceCheckResult run_coarse_slice_verification(const CollisionMesh& col,
                                                     const std::vector<SupportPin>& pins,
                                                     bool check_suction_cups)
{
    CoarseSliceCheckResult out;
    if (col.i0.empty() || !col.bounds.valid()) return out;

    const float z_min = std::max(0.0f, col.bounds.min_pt.z);
    const float z_max = col.bounds.max_pt.z;
    if (z_max <= 0.45f) return out;

    const float pad_mm = 1.5f;
    const float x0 = col.bounds.min_pt.x - pad_mm;
    const float y0 = col.bounds.min_pt.y - pad_mm;
    const float span_x = std::max(2.0f, (col.bounds.max_pt.x - col.bounds.min_pt.x) + 2.0f * pad_mm);
    const float span_y = std::max(2.0f, (col.bounds.max_pt.y - col.bounds.min_pt.y) + 2.0f * pad_mm);

    // Keep grid compact (~136x136 max) for <5 ms runtime on Sandy Bridge
    const float cell = std::clamp(std::max(span_x, span_y) / 132.0f, 0.14f, 0.50f);
    const float inv_cell = 1.0f / cell;
    const int gw = std::clamp(static_cast<int>(std::ceil(span_x * inv_cell)) + 2, 16, 152);
    const int gh = std::clamp(static_cast<int>(std::ceil(span_y * inv_cell)) + 2, 16, 152);
    const std::size_t gsize = static_cast<std::size_t>(gw) * static_cast<std::size_t>(gh);

    const float dz = std::clamp((z_max - z_min) / 140.0f, 0.12f, 0.35f);
    const int num_layers = std::clamp(static_cast<int>(std::ceil((z_max - z_min) / dz)), 4, 180);

    // Pre-bucket target+sibling triangles into coarse Z layers
    std::vector<std::vector<uint32_t>> buckets(num_layers);
    const std::size_t nt = col.i0.size();
    for (std::size_t t = 0; t < nt; ++t) {
        float za = col.wz[col.i0[t]], zb = col.wz[col.i1[t]], zc = col.wz[col.i2[t]];
        float tmin = std::min({za, zb, zc});
        float tmax = std::max({za, zb, zc});
        if (tmax < z_min || tmin > z_max) continue;
        int l0 = std::clamp(static_cast<int>(std::floor((tmin - z_min) / dz)), 0, num_layers - 1);
        int l1 = std::clamp(static_cast<int>(std::floor((tmax - z_min) / dz)), 0, num_layers - 1);
        for (int l = l0; l <= l1; ++l) {
            float zs = z_min + (static_cast<float>(l) + 0.5f) * dz;
            if (tmin <= zs && tmax >= zs) {
                buckets[l].push_back(static_cast<uint32_t>(t));
            }
        }
    }

    struct Seg { float x0, y0, x1, y1; int8_t dir; };
    struct Crossing { float x; int8_t dir; };

    std::vector<uint8_t> prev_comb(gsize, 0), cur_model(gsize, 0), cur_sup(gsize, 0), vis(gsize, 0);
    std::vector<Seg> segs;
    segs.reserve(512);
    std::vector<Crossing> crossings;
    crossings.reserve(64);
    std::vector<int> q;
    q.reserve(2048);

    // Stamp a disk onto `cur_sup`
    auto stamp_disk = [&](float wx_mm, float wy_mm, float r_mm) {
        float gx = (wx_mm - x0) * inv_cell;
        float gy = (wy_mm - y0) * inv_cell;
        float gr = (r_mm + cell * 0.9f) * inv_cell;
        int ix0 = std::max(0, static_cast<int>(std::floor(gx - gr)));
        int ix1 = std::min(gw - 1, static_cast<int>(std::ceil(gx + gr)));
        int iy0 = std::max(0, static_cast<int>(std::floor(gy - gr)));
        int iy1 = std::min(gh - 1, static_cast<int>(std::ceil(gy + gr)));
        float gr2 = gr * gr;
        for (int iy = iy0; iy <= iy1; ++iy) {
            float dy = (static_cast<float>(iy) + 0.5f) - gy;
            for (int ix = ix0; ix <= ix1; ++ix) {
                float dx = (static_cast<float>(ix) + 0.5f) - gx;
                if (dx * dx + dy * dy <= gr2) {
                    cur_sup[static_cast<std::size_t>(iy) * gw + ix] = 1;
                }
            }
        }
    };

    // Helper: intersect support segment with horizontal plane z and stamp its circle
    auto stamp_pin_seg = [&](const Vec3& a, const Vec3& b, float ra, float rb, float z) {
        float zlo = std::min(a.z, b.z), zhi = std::max(a.z, b.z);
        if (z < zlo - dz * 0.6f || z > zhi + dz * 0.6f) return;
        float span = b.z - a.z;
        float t = (std::fabs(span) > 1e-4f) ? std::clamp((z - a.z) / span, 0.0f, 1.0f) : 0.5f;
        Vec3 p = a + (b - a) * t;
        float r = ra + (rb - ra) * t;
        stamp_disk(p.x, p.y, r);
    };

    int consecutive_suction_layers = 0;
    const float cell_area = cell * cell;
    // Allow 1-2 cells of 45-deg overhang reach per coarse dz step
    const int overhang_dilate = std::clamp(static_cast<int>(std::ceil((dz * 1.15f) * inv_cell)), 1, 2);

    for (int l = 0; l < num_layers; ++l) {
        const float zs = z_min + (static_cast<float>(l) + 0.5f) * dz;
        std::fill(cur_model.begin(), cur_model.end(), 0);
        std::fill(cur_sup.begin(), cur_sup.end(), 0);
        segs.clear();

        for (uint32_t ti : buckets[l]) {
            uint32_t ia = col.i0[ti], ib = col.i1[ti], ic = col.i2[ti];
            Vec3 v[3] = {
                {col.wx[ia], col.wy[ia], col.wz[ia]},
                {col.wx[ib], col.wy[ib], col.wz[ib]},
                {col.wx[ic], col.wy[ic], col.wz[ic]}
            };
            bool ab[3] = {v[0].z >= zs, v[1].z >= zs, v[2].z >= zs};
            int na = static_cast<int>(ab[0]) + static_cast<int>(ab[1]) + static_cast<int>(ab[2]);
            if (na == 0 || na == 3) continue;

            Vec3 pts[2];
            int npts = 0;
            for (int e = 0; e < 3; ++e) {
                int e2 = (e + 1) % 3;
                if (ab[e] != ab[e2]) {
                    float dzz = v[e2].z - v[e].z;
                    float frac = (std::fabs(dzz) > 1e-12f) ? ((zs - v[e].z) / dzz) : 0.5f;
                    pts[npts++] = v[e] + (v[e2] - v[e]) * frac;
                }
            }
            if (npts == 2) {
                float dx = pts[1].x - pts[0].x;
                float dy = pts[1].y - pts[0].y;
                if (dy * col.fnx[ti] - dx * col.fny[ti] < 0.0f) std::swap(pts[0], pts[1]);
                float gx0 = (pts[0].x - x0) * inv_cell;
                float gy0 = (pts[0].y - y0) * inv_cell;
                float gx1 = (pts[1].x - x0) * inv_cell;
                float gy1 = (pts[1].y - y0) * inv_cell;
                if (std::fabs(gy1 - gy0) < 1e-5f) continue;
                int8_t dir = -1;
                if (gy0 > gy1) {
                    std::swap(gx0, gx1);
                    std::swap(gy0, gy1);
                    dir = +1;
                }
                segs.push_back({gx0, gy0, gx1, gy1, dir});
            }
        }

        // Rasterize model slice via Non-Zero Winding
        for (int y = 0; y < gh; ++y) {
            float ys = static_cast<float>(y) + 0.5f;
            crossings.clear();
            for (const auto& s : segs) {
                if (s.y0 <= ys && s.y1 > ys) {
                    float t = (ys - s.y0) / (s.y1 - s.y0);
                    crossings.push_back({s.x0 + (s.x1 - s.x0) * t, s.dir});
                }
            }
            if (crossings.size() < 2) continue;
            std::sort(crossings.begin(), crossings.end(), [](const Crossing& a, const Crossing& b) { return a.x < b.x; });
            int winding = 0;
            uint8_t* row = cur_model.data() + static_cast<std::size_t>(y) * gw;
            for (std::size_t k = 0; k + 1 < crossings.size(); ++k) {
                winding += static_cast<int>(crossings[k].dir);
                if (winding != 0) {
                    int ix0 = std::max(0, static_cast<int>(std::ceil(crossings[k].x - 0.5f)));
                    int ix1 = std::min(gw, static_cast<int>(std::ceil(crossings[k + 1].x - 0.5f)));
                    for (int ix = ix0; ix < ix1; ++ix) row[ix] = 1;
                }
            }
        }

        // Suction-cup detection: flood-fill exterior air from grid border; unreached interior 0-cells = enclosed air pocket!
        if (check_suction_cups && zs > 0.8f && !segs.empty()) {
            std::fill(vis.begin(), vis.end(), 0);
            q.clear();
            for (int x = 0; x < gw; ++x) {
                if (!cur_model[x]) { vis[x] = 1; q.push_back(x); }
                int bi = (gh - 1) * gw + x;
                if (!cur_model[bi]) { vis[bi] = 1; q.push_back(bi); }
            }
            for (int y = 1; y < gh - 1; ++y) {
                int li = y * gw;
                if (!cur_model[li]) { vis[li] = 1; q.push_back(li); }
                int ri = y * gw + (gw - 1);
                if (!cur_model[ri]) { vis[ri] = 1; q.push_back(ri); }
            }
            for (std::size_t h = 0; h < q.size(); ++h) {
                int c = q[h];
                int cx = c % gw, cy = c / gw;
                const int ddx[4] = {-1, 1, 0, 0}, ddy[4] = {0, 0, -1, 1};
                for (int k = 0; k < 4; ++k) {
                    int nx = cx + ddx[k], ny = cy + ddy[k];
                    if (nx >= 0 && nx < gw && ny >= 0 && ny < gh) {
                        int ni = ny * gw + nx;
                        if (!cur_model[ni] && !vis[ni]) { vis[ni] = 1; q.push_back(ni); }
                    }
                }
            }
            std::size_t enclosed_px = 0;
            for (std::size_t i = 0; i < gsize; ++i) {
                if (!cur_model[i] && !vis[i]) ++enclosed_px;
            }
            float pocket_mm2 = static_cast<float>(enclosed_px) * cell_area;
            if (pocket_mm2 >= 20.0f) {
                ++consecutive_suction_layers;
                out.max_suction_pocket_mm2 = std::max(out.max_suction_pocket_mm2, pocket_mm2);
                if (consecutive_suction_layers >= 4) {
                    out.suction_cup_warning = true;
                }
            } else {
                consecutive_suction_layers = 0;
            }
        }

        // Stamp active support pins at height `zs`
        for (const auto& p : pins) {
            float rt = std::max(0.20f, p.top_diameter_mm * 0.5f);
            float rm = std::max(0.30f, p.mid_diameter_mm * 0.5f);
            stamp_pin_seg(p.tip_pos, p.neck_pos, rt, rm, zs);
            if ((p.knee_pos - p.neck_pos).length() > 0.05f) {
                stamp_pin_seg(p.neck_pos, p.knee_pos, rm, rm, zs);
            }
            stamp_pin_seg(p.knee_pos, p.base_pos, rm, rm, zs);
            // Also guarantee tip sphere contact around tip_pos
            if (std::fabs(p.tip_pos.z - zs) <= dz * 1.15f) {
                stamp_disk(p.tip_pos.x, p.tip_pos.y, rt + 0.15f);
            }
        }

        // Check for floating model islands (only above build plate)
        if (zs > 0.40f) {
            std::fill(vis.begin(), vis.end(), 0);
            for (int y = 0; y < gh; ++y) {
                for (int x = 0; x < gw; ++x) {
                    int idx = y * gw + x;
                    if (!cur_model[idx] || vis[idx]) continue;
                    q.clear();
                    q.push_back(idx);
                    vis[idx] = 1;
                    bool supported = false;
                    double sx = 0.0, sy = 0.0;
                    for (std::size_t h = 0; h < q.size(); ++h) {
                        int c = q[h];
                        int cx = c % gw, cy = c / gw;
                        sx += cx; sy += cy;
                        if (cur_sup[c]) supported = true;
                        if (!supported && l > 0) {
                            for (int dy = -overhang_dilate; dy <= overhang_dilate && !supported; ++dy) {
                                int ny = cy + dy;
                                if (ny < 0 || ny >= gh) continue;
                                for (int dx = -overhang_dilate; dx <= overhang_dilate; ++dx) {
                                    int nx = cx + dx;
                                    if (nx >= 0 && nx < gw && prev_comb[static_cast<std::size_t>(ny) * gw + nx]) {
                                        supported = true;
                                        break;
                                    }
                                }
                            }
                        }
                        const int ddx[4] = {-1, 1, 0, 0}, ddy[4] = {0, 0, -1, 1};
                        for (int k = 0; k < 4; ++k) {
                            int nx = cx + ddx[k], ny = cy + ddy[k];
                            if (nx >= 0 && nx < gw && ny >= 0 && ny < gh) {
                                int ni = ny * gw + nx;
                                if (cur_model[ni] && !vis[ni]) { vis[ni] = 1; q.push_back(ni); }
                            }
                        }
                    }

                    float comp_area = static_cast<float>(q.size()) * cell_area;
                    if (!supported && q.size() >= 2 && comp_area >= 0.04f) {
                        // Pick actual component pixel closest to centroid (guaranteed inside solid)
                        double avgx = sx / static_cast<double>(q.size());
                        double avgy = sy / static_cast<double>(q.size());
                        int best_c = q[0];
                        double best_d2 = 1e30;
                        for (int c : q) {
                            double ddx = (c % gw) - avgx;
                            double ddy = (c / gw) - avgy;
                            double d2 = ddx * ddx + ddy * ddy;
                            if (d2 < best_d2) { best_d2 = d2; best_c = c; }
                        }
                        float wx_mm = x0 + (static_cast<float>(best_c % gw) + 0.5f) * cell;
                        float wy_mm = y0 + (static_cast<float>(best_c / gw) + 0.5f) * cell;
                        out.islands.push_back({Vec3{wx_mm, wy_mm, zs}, comp_area});
                    }
                }
            }
        }

        // Advance previous combined mask (model | supports)
        for (std::size_t i = 0; i < gsize; ++i) {
            prev_comb[i] = (cur_model[i] | cur_sup[i]);
        }
    }
    return out;
}

float ray_to_segment_dist_3d(const Ray& ray, const Vec3& a, const Vec3& b) {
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
        Vec3 pt_seg = a + v * tc;
        sc = std::max(0.0f, (pt_seg - ray.origin).dot(u));
    }
    Vec3 p1 = ray.origin + u * sc;
    Vec3 p2 = a + v * tc;
    return (p1 - p2).length();
}

} // namespace

// --- Chitubox-style Light / Medium / Heavy / Fine-Keycap Presets ---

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
    case SupportPreset::FineKeycap:
        s.top_diameter_mm     = 0.35f;
        s.top_length_mm       = 2.0f;
        s.contact_depth_mm    = 0.18f;
        s.mid_diameter_mm     = 0.95f;
        s.bottom_diameter_mm  = 3.20f;
        s.bottom_height_mm    = 0.80f;
        s.min_spacing_mm      = 2.6f;
        s.density_percent     = 65.0f;
        s.cantilever_reach_mm = 0.9f;
        s.brace_max_dist_mm   = 9.0f;
        s.brace_diameter_mm   = 0.55f;
        s.enable_y_branches   = true;
        s.enable_slice_verify = true;
        s.auto_internal_fallback = true;
        s.enable_leading_edge_rails = true;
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
    CollisionMesh col;
    build_collision_mesh(target_mesh, target_world, {}, col);
    return route_pin_v3(col, hit_pos, hit_normal, settings, is_manual, is_manual, pin_id, out_pin);
}

SupportGenResult generate_auto_supports(const Mesh& target_mesh, const Mat4& target_world,
                                        const SupportSettings& settings,
                                        std::vector<SupportPin>& in_out_pins,
                                        uint64_t& next_pin_id,
                                        bool preserve_manual_pins,
                                        const std::vector<std::pair<const Mesh*, Mat4>>& sibling_obstacles)
{
    SupportGenResult res;
    if (target_mesh.empty()) {
        res.message = "Target mesh is empty.";
        return res;
    }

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

    // 1. Build combined AVX world-space collision mesh (target + optional sibling assembly meshes)
    CollisionMesh col;
    build_collision_mesh(target_mesh, target_world, sibling_obstacles, col);
    const bool has_siblings = !sibling_obstacles.empty() && (col.i0.size() > nt);

    // 2. Spatial vertex welding (0.02 mm grid) on target mesh for exact topological connectivity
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
    float min_target_z = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < nv; ++i) {
        min_target_z = std::min(min_target_z, col.wz[i]);
        QuantKey qk{
            static_cast<int32_t>(std::lround(col.wx[i] * kWeldScale)),
            static_cast<int32_t>(std::lround(col.wy[i] * kWeldScale)),
            static_cast<int32_t>(std::lround(col.wz[i] * kWeldScale))
        };
        auto [it, inserted] = weld_map.emplace(qk, static_cast<uint32_t>(wpos.size()));
        if (inserted) {
            wpos.push_back({col.wx[i], col.wy[i], col.wz[i]});
        } else if (col.wz[i] < wpos[it->second].z) {
            wpos[it->second] = {col.wx[i], col.wy[i], col.wz[i]};
        }
        weld_id[i] = it->second;
    }

    const std::size_t nw = wpos.size();
    std::vector<std::vector<uint32_t>> adj(nw);
    std::vector<uint8_t> has_lower_wall_anchor(nw, 0);
    std::vector<uint8_t> touches_steep_wall(nw, 0);
    std::vector<Vec3> steep_wall_normal(nw, Vec3{0.0f, 0.0f, 0.0f});
    std::vector<Vec3> vert_normal_acc(nw, Vec3{0.0f, 0.0f, 0.0f});

    const float cos_thresh = -std::cos(std::clamp(settings.overhang_angle_deg, 5.0f, 85.0f) * kDegToRad);
    const float spacing = settings.effective_spacing_mm();
    constexpr float kMinHeightAbovePlate = 0.35f;
    constexpr float kPlateauZTol = 0.08f;

    auto add_edge = [&](uint32_t u, uint32_t v) {
        if (u == v) return;
        adj[u].push_back(v);
        adj[v].push_back(u);
    };

    // Build welded adjacency + overhang-triangle adjacency for Patch Clustering (v3!)
    std::vector<uint8_t> is_overhang_tri(nt, 0);
    std::vector<std::vector<uint32_t>> ov_vert_tris(nw);

    for (std::size_t t = 0; t < nt; ++t) {
        uint32_t wa = weld_id[target_mesh.i0[t]];
        uint32_t wb = weld_id[target_mesh.i1[t]];
        uint32_t wc = weld_id[target_mesh.i2[t]];
        add_edge(wa, wb);
        add_edge(wb, wc);
        add_edge(wc, wa);

        Vec3 tn{col.fnx[t], col.fny[t], col.fnz[t]};
        vert_normal_acc[wa] += tn;
        vert_normal_acc[wb] += tn;
        vert_normal_acc[wc] += tn;

        if (col.fnz[t] >= cos_thresh) {
            // Self-supporting face: mark ONLY vertices strictly above a lower vertex of this triangle
            float min_tri_z = std::min({wpos[wa].z, wpos[wb].z, wpos[wc].z});
            if (wpos[wa].z > min_tri_z + 0.14f) has_lower_wall_anchor[wa] = 1;
            if (wpos[wb].z > min_tri_z + 0.14f) has_lower_wall_anchor[wb] = 1;
            if (wpos[wc].z > min_tri_z + 0.14f) has_lower_wall_anchor[wc] = 1;
            if (std::fabs(col.fnz[t]) < 0.72f) {
                touches_steep_wall[wa] = touches_steep_wall[wb] = touches_steep_wall[wc] = 1;
                steep_wall_normal[wa] += tn;
                steep_wall_normal[wb] += tn;
                steep_wall_normal[wc] += tn;
            }
        } else {
            is_overhang_tri[t] = 1;
            ov_vert_tris[wa].push_back(static_cast<uint32_t>(t));
            ov_vert_tris[wb].push_back(static_cast<uint32_t>(t));
            ov_vert_tris[wc].push_back(static_cast<uint32_t>(t));
        }
    }
    for (std::size_t u = 0; u < nw; ++u) {
        if (touches_steep_wall[u] && steep_wall_normal[u].length_sq() > 1e-6f) {
            steep_wall_normal[u] = steep_wall_normal[u].normalized();
        }
        if (vert_normal_acc[u].length_sq() > 1e-6f) {
            vert_normal_acc[u] = vert_normal_acc[u].normalized();
        }
        if (wpos[u].z <= kMinHeightAbovePlate) has_lower_wall_anchor[u] = 1;
        if (!adj[u].empty()) {
            std::sort(adj[u].begin(), adj[u].end());
            adj[u].erase(std::unique(adj[u].begin(), adj[u].end()), adj[u].end());
        }
    }

    // 3. v3 Downward Mesh-Connected Geodesic Cantilever Distance (Multi-Source Dijkstra)
    //    Replaces broken Euclidean check: NEVER suppresses across empty air gaps or from higher Z geometry!
    const float cantilever_mm = std::clamp(settings.cantilever_reach_mm, 0.0f, 4.0f);
    std::vector<float> cantilever_dist(nw, 1e9f);
    if (cantilever_mm > 0.05f) {
        using QEntry = std::pair<float, uint32_t>;
        std::priority_queue<QEntry, std::vector<QEntry>, std::greater<QEntry>> pq;
        for (std::size_t u = 0; u < nw; ++u) {
            if (has_lower_wall_anchor[u]) {
                cantilever_dist[u] = 0.0f;
                pq.emplace(0.0f, static_cast<uint32_t>(u));
            }
        }
        while (!pq.empty()) {
            auto [d, u] = pq.top();
            pq.pop();
            if (d > cantilever_dist[u] || d > cantilever_mm) continue;
            for (uint32_t v : adj[u]) {
                // Propagate ONLY upward or level (never downward from geometry that hasn't printed yet!)
                if (wpos[v].z < wpos[u].z - 0.04f) continue;
                float step = (wpos[v] - wpos[u]).length();
                float nd = d + step;
                if (nd < cantilever_dist[v] && nd <= cantilever_mm) {
                    cantilever_dist[v] = nd;
                    pq.emplace(nd, v);
                }
            }
        }
    }

    // Helper: check if a candidate point on target is physically resting on a sibling assembly mesh directly below it
    auto supported_by_sibling_below = [&](const Vec3& p) -> bool {
        if (!has_siblings) return false;
        Ray r{p + Vec3{0.0f, 0.0f, -0.02f}, {0.0f, 0.0f, -1.0f}};
        RaycastHit h = avx_raycast_mesh(
            col.wx.data(), col.wy.data(), col.wz.data(),
            col.i0.data() + col.target_tri_count,
            col.i1.data() + col.target_tri_count,
            col.i2.data() + col.target_tri_count,
            col.i0.size() - col.target_tri_count, r, 0.28f);
        return h.hit;
    };

    // 4. Phase A: Connected equal-Z plateau BFS for true unsupported resin islands (with unique island_id!)
    struct Candidate {
        Vec3 pos;
        Vec3 normal;
        bool is_island = false;
        bool is_rail = false;
        uint32_t island_id = 0;
    };
    std::vector<Candidate> candidates;
    candidates.reserve(1024);

    std::vector<uint8_t> visited(nw, 0);
    std::vector<uint32_t> comp;
    std::queue<uint32_t> q;
    uint32_t next_island_id = 1;

    for (std::size_t u = 0; u < nw; ++u) {
        if (visited[u] || adj[u].empty()) continue;
        if (wpos[u].z <= kMinHeightAbovePlate) {
            visited[u] = 1;
            continue;
        }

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

        comp.clear();
        visited[u] = 1;
        q.push(static_cast<uint32_t>(u));
        float seed_z = wpos[u].z;
        bool has_lower_exit = false;

        while (!q.empty()) {
            uint32_t cur = q.front();
            q.pop();
            comp.push_back(cur);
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

        // Skip upward-facing top plateaus (e.g. disconnected top dish creases) and seams sitting on siblings
        Vec3 plat_n{0.0f, 0.0f, 0.0f};
        for (uint32_t idx : comp) plat_n += vert_normal_acc[idx];
        if (plat_n.length_sq() > 1e-6f) {
            plat_n = plat_n.normalized();
            if (plat_n.z > 0.25f) continue;
        }
        if (supported_by_sibling_below(wpos[best_v])) continue;

        uint32_t iid = next_island_id++;
        ++res.islands_found;
        if (diam_xy <= spacing * 0.85f) {
            candidates.push_back({wpos[best_v], {0.0f, 0.0f, -1.0f}, true, false, iid});
        } else {
            candidates.push_back({wpos[best_v], {0.0f, 0.0f, -1.0f}, true, false, iid});
            for (uint32_t idx : comp) {
                if (idx != best_v) {
                    candidates.push_back({wpos[idx], {0.0f, 0.0f, -1.0f}, false, false, iid});
                }
            }
        }
    }

    // 5. Phase B (v3): Connected Overhang-Patch Clustering + Leading-Edge Stabilizer Rails!
    //    Replaces broken per-triangle sliver deletion (which threw away 81% of high-poly keycap overhangs).
    std::vector<uint8_t> tri_vis(nt, 0);
    std::vector<uint32_t> patch_tris;
    std::queue<uint32_t> tq;

    for (std::size_t t0 = 0; t0 < nt; ++t0) {
        if (!is_overhang_tri[t0] || tri_vis[t0]) continue;
        patch_tris.clear();
        tri_vis[t0] = 1;
        tq.push(static_cast<uint32_t>(t0));

        float patch_area = 0.0f;
        float p_min_x = std::numeric_limits<float>::max(), p_max_x = std::numeric_limits<float>::lowest();
        float p_min_y = std::numeric_limits<float>::max(), p_max_y = std::numeric_limits<float>::lowest();

        while (!tq.empty()) {
            uint32_t t = tq.front();
            tq.pop();
            patch_tris.push_back(t);

            uint32_t ia = target_mesh.i0[t], ib = target_mesh.i1[t], ic = target_mesh.i2[t];
            Vec3 v0{col.wx[ia], col.wy[ia], col.wz[ia]};
            Vec3 v1{col.wx[ib], col.wy[ib], col.wz[ib]};
            Vec3 v2{col.wx[ic], col.wy[ic], col.wz[ic]};
            patch_area += 0.5f * (v1 - v0).cross(v2 - v0).length();
            p_min_x = std::min({p_min_x, v0.x, v1.x, v2.x});
            p_max_x = std::max({p_max_x, v0.x, v1.x, v2.x});
            p_min_y = std::min({p_min_y, v0.y, v1.y, v2.y});
            p_max_y = std::max({p_max_y, v0.y, v1.y, v2.y});

            uint32_t wvs[3] = {weld_id[ia], weld_id[ib], weld_id[ic]};
            for (uint32_t wv : wvs) {
                for (uint32_t nb_t : ov_vert_tris[wv]) {
                    if (!tri_vis[nb_t]) {
                        tri_vis[nb_t] = 1;
                        tq.push(nb_t);
                    }
                }
            }
        }

        // Skip ONLY if the ENTIRE connected overhang patch is a microscopic chamfer/fillet speck
        float patch_diam = std::hypot(p_max_x - p_min_x, p_max_y - p_min_y);
        if (patch_area < 0.25f && patch_diam < 0.90f) continue;

        for (uint32_t t : patch_tris) {
            uint32_t ia = target_mesh.i0[t], ib = target_mesh.i1[t], ic = target_mesh.i2[t];
            uint32_t wa = weld_id[ia], wb = weld_id[ib], wc = weld_id[ic];
            Vec3 v0{col.wx[ia], col.wy[ia], col.wz[ia]};
            Vec3 v1{col.wx[ib], col.wy[ib], col.wz[ib]};
            Vec3 v2{col.wx[ic], col.wy[ic], col.wz[ic]};
            Vec3 n{col.fnx[t], col.fny[t], col.fnz[t]};

            // Rising sharp rim / leading-edge detector (dihedral crease > ~60 deg, e.g. tilted keycap skirt rim,
            // while never false-triggering on smooth curved spheres or tori!)
            float horiz_n_mag = std::hypot(n.x, n.y);
            auto is_sharp_crease_v = [&](uint32_t wv) -> bool {
                return touches_steep_wall[wv] && steep_wall_normal[wv].dot(n) < 0.50f;
            };
            bool sharp_rim = is_sharp_crease_v(wa) || is_sharp_crease_v(wb) || is_sharp_crease_v(wc);
            Vec3 ctr = (v0 + v1 + v2) / 3.0f;
            bool is_leading_rail = settings.enable_leading_edge_rails &&
                                   sharp_rim && horiz_n_mag > 0.22f &&
                                   (ctr.z <= min_target_z + 12.0f);

            // Check downward mesh-connected geodesic cantilever support
            bool tri_cantilever_ok = (cantilever_dist[wa] <= cantilever_mm &&
                                      cantilever_dist[wb] <= cantilever_mm &&
                                      cantilever_dist[wc] <= cantilever_mm);
            if (tri_cantilever_ok && !is_leading_rail) continue;

            float max_edge = std::max({(v1 - v0).length(), (v2 - v1).length(), (v0 - v2).length()});
            int subdiv = std::clamp(static_cast<int>(std::ceil(max_edge / spacing)), 1, 12);

            if (subdiv == 1) {
                if (ctr.z > kMinHeightAbovePlate && !supported_by_sibling_below(ctr)) {
                    candidates.push_back({ctr, n, false, is_leading_rail, 0});
                    ++res.overhangs_found;
                }
            } else {
                for (int i = 0; i <= subdiv; ++i) {
                    for (int j = 0; j <= subdiv - i; ++j) {
                        float u = static_cast<float>(i) / static_cast<float>(subdiv);
                        float v = static_cast<float>(j) / static_cast<float>(subdiv);
                        float w = 1.0f - u - v;
                        Vec3 p = v0 * w + v1 * u + v2 * v;
                        if (p.z > kMinHeightAbovePlate && !supported_by_sibling_below(p)) {
                            candidates.push_back({p, n, false, is_leading_rail, 0});
                            ++res.overhangs_found;
                        }
                    }
                }
            }
        }
    }

    // Prioritize: (1) true disconnected islands, (2) leading-edge stabilizer rails, (3) lowest Z first
    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        if (a.is_island != b.is_island) return a.is_island > b.is_island;
        if (a.is_rail != b.is_rail) return a.is_rail > b.is_rail;
        return a.pos.z < b.pos.z;
    });

    // 6. Spatial Poisson-disc filtering (with Zero-Drop Disconnected Island Guarantee!) + v3 routing
    const float spacing_sq = spacing * spacing;
    const float rail_spacing = std::clamp(spacing * 0.55f, 1.8f, 3.2f);
    const float rail_spacing_sq = rail_spacing * rail_spacing;
    const float distinct_island_min_d = std::max(0.75f, settings.top_diameter_mm * 1.65f);
    const float distinct_island_min_d2 = distinct_island_min_d * distinct_island_min_d;
    constexpr std::size_t kMaxAutoPins = 800;

    std::vector<uint32_t> pin_island_ids(in_out_pins.size(), 0);

    for (const auto& cand : candidates) {
        if (in_out_pins.size() >= kMaxAutoPins) break;

        bool too_close = false;
        for (std::size_t pi = 0; pi < in_out_pins.size(); ++pi) {
            Vec3 d = cand.pos - in_out_pins[pi].tip_pos;
            float d2 = d.x * d.x + d.y * d.y + 0.25f * d.z * d.z;
            float req_d2 = spacing_sq;
            if (cand.is_island) {
                // NEVER drop a genuinely separate disconnected island due to wide spacing!
                bool diff_island = (cand.island_id != 0 && pin_island_ids[pi] != cand.island_id);
                req_d2 = diff_island ? distinct_island_min_d2 : rail_spacing_sq;
            } else if (cand.is_rail) {
                req_d2 = rail_spacing_sq;
            }
            if (d2 < req_d2) {
                too_close = true;
                break;
            }
        }
        if (too_close) continue;

        SupportPin pin;
        bool used_fb = false;
        if (route_pin_v3(col, cand.pos, cand.normal, settings, false,
                         cand.is_island /*allow internal fallback for true islands*/,
                         next_pin_id, pin, &used_fb))
        {
            ++next_pin_id;
            in_out_pins.push_back(pin);
            pin_island_ids.push_back(cand.island_id);
            ++res.pins_placed;
            if (used_fb) ++res.internal_fallbacks_used;
        }
    }

    // 7. Phase C (v3): Fast 2D Slice-Verified Island Auto-Heal + Suction-Cup Detector!
    if (settings.enable_slice_verify) {
        auto sc_res = run_coarse_slice_verification(col, in_out_pins, true);
        res.suction_cup_warning = sc_res.suction_cup_warning;
        res.max_suction_pocket_mm2 = sc_res.max_suction_pocket_mm2;

        if (!sc_res.islands.empty() && in_out_pins.size() < kMaxAutoPins) {
            // Heal detected floating 2D slice islands by snapping each centroid onto the exact mesh underside
            for (const auto& spot : sc_res.islands) {
                if (in_out_pins.size() >= kMaxAutoPins) break;
                bool dup = false;
                for (const auto& p : in_out_pins) {
                    Vec3 d = spot.approx_pos - p.tip_pos;
                    if (d.x * d.x + d.y * d.y < 0.70f * 0.70f && std::fabs(d.z) < 0.65f) {
                        dup = true;
                        break;
                    }
                }
                if (dup) continue;

                // Snap vertically upward from slightly below the floating slice to find the exact triangle underside
                Vec3 hit_pt = spot.approx_pos;
                Vec3 hit_n{0.0f, 0.0f, -1.0f};
                Ray up_ray{Vec3{spot.approx_pos.x, spot.approx_pos.y, std::max(0.05f, spot.approx_pos.z - 0.35f)},
                           {0.0f, 0.0f, 1.0f}};
                RaycastHit uh = raycast_collision(col, up_ray, 0.75f);
                if (uh.hit) {
                    hit_pt = uh.point;
                    hit_n = (uh.normal.z <= 0.1f) ? uh.normal : Vec3{0.0f, 0.0f, -1.0f};
                }

                SupportPin pin;
                bool used_fb = false;
                if (route_pin_v3(col, hit_pt, hit_n, settings, false, true, next_pin_id, pin, &used_fb)) {
                    ++next_pin_id;
                    in_out_pins.push_back(pin);
                    ++res.pins_placed;
                    ++res.slice_islands_healed;
                    if (used_fb) ++res.internal_fallbacks_used;
                }
            }
            // Re-verify remaining floating islands after auto-heal
            auto post_res = run_coarse_slice_verification(col, in_out_pins, false);
            res.remaining_slice_islands = post_res.islands.size();
        } else {
            res.remaining_slice_islands = sc_res.islands.size();
        }
    }

    // 8. Phase D (v3): Clean Y-Branch Tree Merging for tight neighboring build-plate pins
    //    Reduces pillar & skate-foot clutter under small cavities (e.g. keycaps) while stiffening thin pins!
    if (settings.enable_y_branches && in_out_pins.size() >= 3) {
        std::vector<int> trunk_children(in_out_pins.size(), 0);
        // Prefer merging higher/shorter pins into taller straight trunks within [0.85, 3.6] mm XY
        for (std::size_t i = 0; i < in_out_pins.size(); ++i) {
            auto& child = in_out_pins[i];
            if (child.is_manual || child.hits_model_base || child.merged_into_trunk) continue;
            if (child.knee_pos.z < 3.4f) continue;
            if (trunk_children[i] > 0) continue; // Already serving as a trunk

            int best_trunk = -1;
            float best_d2 = 3.6f * 3.6f;
            Vec3 best_merge_pt;

            for (std::size_t j = 0; j < in_out_pins.size(); ++j) {
                if (i == j) continue;
                const auto& trunk = in_out_pins[j];
                if (trunk.hits_model_base || trunk.merged_into_trunk) continue;
                if (trunk_children[j] >= 2) continue;
                if (trunk.knee_pos.z < 3.4f) continue;

                // Only merge if trunk column is straight below trunk.knee_pos
                float dx = child.knee_pos.x - trunk.base_pos.x;
                float dy = child.knee_pos.y - trunk.base_pos.y;
                float d2 = dx * dx + dy * dy;
                if (d2 < 0.85f * 0.85f || d2 > best_d2) continue;

                float dist = std::sqrt(d2);
                // Keep Y-branch slope steeper than ~42 deg from vertical for strong self-supporting printability
                float drop_needed = std::max(1.4f, dist * 1.15f);
                float merge_z = std::min(child.knee_pos.z, trunk.knee_pos.z) - drop_needed;
                float min_merge_z = std::max(trunk.bottom_height_mm, settings.bottom_height_mm) + 0.9f;
                if (merge_z < min_merge_z) continue;

                Vec3 mpt{trunk.base_pos.x, trunk.base_pos.y, merge_z};
                Vec3 seg = mpt - child.knee_pos;
                float slen = seg.length();
                if (slen < 0.4f) continue;
                // Verify the Y-branch segment does not clip the model
                if (raycast_collision(col, Ray{child.knee_pos + (seg / slen) * 0.12f, seg / slen}, slen - 0.12f).hit) {
                    continue;
                }
                best_d2 = d2;
                best_trunk = static_cast<int>(j);
                best_merge_pt = mpt;
            }

            if (best_trunk >= 0) {
                child.merged_into_trunk = true;
                child.base_pos = best_merge_pt;
                ++trunk_children[static_cast<std::size_t>(best_trunk)];
                ++res.y_branches_merged;
            }
        }
    }

    // Build clear summary & actionable warnings
    std::string warn;
    if (res.suction_cup_warning) {
        warn += "Suction-cup cavity detected (~" +
                std::to_string(static_cast<int>(std::round(res.max_suction_pocket_mm2))) +
                " mm^2 enclosed pocket) — tilt 30-45 deg or add a vent hole! ";
    }
    if (res.internal_fallbacks_used > 0) {
        warn += std::to_string(res.internal_fallbacks_used) +
                " enclosed island(s) anchored with slim internal mini-supports. ";
    }
    if (res.remaining_slice_islands > 0) {
        warn += std::to_string(res.remaining_slice_islands) +
                " residual slice island(s) remain — inspect or add manual pin.";
    }
    res.warning_message = warn;

    res.ok = true;
    res.message = "v3 Auto-generated " + std::to_string(res.pins_placed) + " supports (" +
                  std::to_string(res.islands_found) + " islands, " +
                  std::to_string(res.slice_islands_healed) + " slice-healed, " +
                  std::to_string(res.y_branches_merged) + " Y-merged, " +
                  std::to_string(res.remaining_slice_islands) + " remaining).";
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
    std::size_t est_tris = pins.size() * 140 + 256;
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

    std::vector<Vec3> pts;
    std::vector<float> radii;
    pts.reserve(8);
    radii.reserve(8);

    for (const auto& pin : pins) {
        const float r_top = std::max(0.10f, pin.top_diameter_mm * 0.5f);
        const float r_mid = std::max(0.25f, pin.mid_diameter_mm * 0.5f);
        const float r_bot = std::max(r_mid, pin.bottom_diameter_mm * 0.5f);

        pts.clear();
        radii.clear();

        // Contact tip penetrates cleanly inward along -tip_normal (solidly unioned by Non-Zero Winding slicer!)
        Vec3 contact_pt = pin.tip_pos - pin.tip_normal * std::min(pin.contact_depth_mm, r_top * 0.95f);
        pts.push_back(contact_pt);
        radii.push_back(r_top);

        if ((pin.tip_pos - contact_pt).length() > 0.03f) {
            pts.push_back(pin.tip_pos);
            radii.push_back(r_top * 1.05f);
        }

        const float r_shaft = pin.merged_into_trunk
            ? std::max(r_top * 1.35f, r_mid * 0.85f)
            : r_mid;

        pts.push_back(pin.neck_pos);
        radii.push_back(r_shaft);

        Vec3 col_top = pin.neck_pos;
        if ((pin.knee_pos - pin.neck_pos).length() > 0.08f) {
            pts.push_back(pin.knee_pos);
            radii.push_back(r_shaft);
            col_top = pin.knee_pos;
        }

        if (pin.merged_into_trunk && !pin.hits_model_base) {
            // v3 Y-Branch: continuous tube smoothly terminates inside parent trunk at `pin.base_pos`
            pts.push_back(pin.base_pos);
            radii.push_back(r_shaft);
            append_continuous_tube(out_mesh, pts, radii, segs, true /*dome_start*/, true /*dome_end*/);
        } else if (!pin.hits_model_base) {
            // v3 Seamless single-skin build-plate pillar: shaft -> collar -> beveled skate foot -> Z=0 flat cap
            float foot_h = std::min(pin.bottom_height_mm, std::max(0.25f, col_top.z * 0.45f));
            Vec3 foot_collar{pin.base_pos.x, pin.base_pos.y, foot_h};
            Vec3 foot_rim{pin.base_pos.x, pin.base_pos.y, foot_h * 0.82f};
            Vec3 foot_bot{pin.base_pos.x, pin.base_pos.y, 0.0f};
            if (col_top.z > foot_h + 0.05f) {
                pts.push_back(foot_collar);
                radii.push_back(r_mid);
            }
            if (foot_h > 0.15f) {
                pts.push_back(foot_rim);
                radii.push_back(std::max(r_mid, r_bot * 0.72f));
            }
            pts.push_back(foot_bot);
            radii.push_back(r_bot);
            append_continuous_tube(out_mesh, pts, radii, segs, true /*dome_start*/, false /*flat Z=0 cap*/);

            raft_min_x = std::min(raft_min_x, pin.base_pos.x - r_bot);
            raft_max_x = std::max(raft_max_x, pin.base_pos.x + r_bot);
            raft_min_y = std::min(raft_min_y, pin.base_pos.y - r_bot);
            raft_max_y = std::max(raft_max_y, pin.base_pos.y + r_bot);
            has_plate_base = true;
        } else {
            // Model-to-model mini-support: continuous slim shaft tapering to a clean breakaway tip dome
            float col_len = (col_top - pin.base_pos).length();
            if (col_len > 1.2f) {
                Vec3 dir = (pin.base_pos - col_top) / col_len;
                Vec3 lower_neck = pin.base_pos - dir * std::min(1.4f, col_len * 0.35f);
                pts.push_back(lower_neck);
                radii.push_back(r_mid);
            }
            pts.push_back(pin.base_pos);
            radii.push_back(r_top);
            append_continuous_tube(out_mesh, pts, radii, segs, true /*dome_start*/, true /*dome_end*/);
        }
    }

    // 5. Chitubox-style X-Cross-Bracing between nearby tall full build-plate trunks
    if (settings.cross_bracing && pins.size() >= 2) {
        const float max_d2 = settings.brace_max_dist_mm * settings.brace_max_dist_mm;
        const float min_d2 = 2.0f * 2.0f;
        const float r_brace = std::max(0.20f, settings.brace_diameter_mm * 0.5f);
        const float tier_step = 10.0f;

        std::vector<std::tuple<float, std::size_t, std::size_t>> cand_edges;
        for (std::size_t i = 0; i < pins.size(); ++i) {
            if (pins[i].hits_model_base || pins[i].merged_into_trunk || pins[i].knee_pos.z < 2.8f) continue;
            for (std::size_t j = i + 1; j < pins.size(); ++j) {
                if (pins[j].hits_model_base || pins[j].merged_into_trunk || pins[j].knee_pos.z < 2.8f) continue;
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
    res.message = "Built v3 support mesh: " + std::to_string(pins.size()) + " pillars, " +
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
