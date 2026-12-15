#include "core/bolt_factory.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace sandyr6 {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kSqrt3 = 1.73205080756887729353f;

inline float smoothstep01(float x) {
    float t = std::clamp(x, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Compute XY along a regular hexagon (flat-to-flat = across_flats) at angular step i.
// Corners sit at i = 0, S/6, 2S/6, ... (theta = k * 60 deg) so hex edges are exact straight lines.
inline void hex_xy_at_step(int i, int segs, float across_flats, float& ox, float& oy) {
    const float circum_r = across_flats / kSqrt3;
    const int per_side = std::max(1, segs / 6);
    const int side = (i / per_side) % 6;
    const float frac = static_cast<float>(i % per_side) / static_cast<float>(per_side);
    const float a0 = kTwoPi * static_cast<float>(side) / 6.0f;
    const float a1 = kTwoPi * static_cast<float>((side + 1) % 6) / 6.0f;
    ox = circum_r * (std::cos(a0) * (1.0f - frac) + std::cos(a1) * frac);
    oy = circum_r * (std::sin(a0) * (1.0f - frac) + std::sin(a1) * frac);
}

// Add a ring of S vertices at fixed Z on a circle of radius r.
std::vector<uint32_t> add_circle_ring(Mesh& m, int segs, float r, float z) {
    std::vector<uint32_t> ring(static_cast<std::size_t>(segs));
    for (int i = 0; i < segs; ++i) {
        const float ang = kTwoPi * static_cast<float>(i) / static_cast<float>(segs);
        ring[static_cast<std::size_t>(i)] = m.add_vertex(r * std::cos(ang), r * std::sin(ang), z);
    }
    return ring;
}

// Add a ring of S vertices at fixed Z along a regular hexagon of given across-flats.
std::vector<uint32_t> add_hex_ring(Mesh& m, int segs, float across_flats, float z) {
    std::vector<uint32_t> ring(static_cast<std::size_t>(segs));
    for (int i = 0; i < segs; ++i) {
        float x = 0.0f, y = 0.0f;
        hex_xy_at_step(i, segs, across_flats, x, y);
        ring[static_cast<std::size_t>(i)] = m.add_vertex(x, y, z);
    }
    return ring;
}

// Connect lower ring A to upper ring B with outward-facing CCW quads (or inward if flip == true).
void stitch_rings(Mesh& m, const std::vector<uint32_t>& a, const std::vector<uint32_t>& b, bool flip = false) {
    const int segs = static_cast<int>(a.size());
    for (int i = 0; i < segs; ++i) {
        const int next = (i + 1) % segs;
        uint32_t a0 = a[static_cast<std::size_t>(i)];
        uint32_t a1 = a[static_cast<std::size_t>(next)];
        uint32_t b1 = b[static_cast<std::size_t>(next)];
        uint32_t b0 = b[static_cast<std::size_t>(i)];
        if (!flip) {
            m.add_triangle(a0, a1, b1);
            m.add_triangle(a0, b1, b0);
        } else {
            m.add_triangle(a0, b1, a1);
            m.add_triangle(a0, b0, b1);
        }
    }
}

void cap_ring(Mesh& m, const std::vector<uint32_t>& ring, float z, bool face_up) {
    const uint32_t c = m.add_vertex(0.0f, 0.0f, z);
    const int segs = static_cast<int>(ring.size());
    for (int i = 0; i < segs; ++i) {
        const int next = (i + 1) % segs;
        if (face_up) m.add_triangle(c, ring[static_cast<std::size_t>(i)], ring[static_cast<std::size_t>(next)]);
        else         m.add_triangle(c, ring[static_cast<std::size_t>(next)], ring[static_cast<std::size_t>(i)]);
    }
}

struct ThreadGeom {
    float r_major = 3.0f;
    float r_minor = 2.4f;
    float pitch = 1.0f;
    float flat = 0.16f;
    int segs = 36;
    int turns = 10;
};

// Build a watertight helical open tube between bottom horizontal ring B and top horizontal ring T.
// If internal == false (Bolt / ThreadCutter): tooth grows OUTWARD r_minor -> r_major, B/T at r_cap < r_minor.
// If internal == true  (Nut bore):            tooth grows INWARD  r_major -> r_minor, B/T at r_cap > r_major.
void build_helical_section(
    Mesh& m,
    const ThreadGeom& tg,
    float z_bot,
    float& out_z_top,
    bool internal,
    std::vector<uint32_t>& out_bot_ring,
    std::vector<uint32_t>& out_top_ring)
{
    const int S = tg.segs;
    const int turns = std::max(2, tg.turns);
    const int N = turns * S; // number of angular steps along the full helix
    const float P = tg.pitch;
    const float tooth_h = std::max(0.05f, tg.r_major - tg.r_minor);
    const float flat = std::clamp(tg.flat, 0.08f, 0.30f);
    const float flank = 0.5f - flat;

    // 4 axial stations per pitch:
    //   0: root start (0)
    //   1: root end   (flat)
    //   2: crest start(flat + flank)
    //   3: crest end  (flat + flank + flat)
    // Note: station 4 of turn t IS station 0 of turn t+1!
    const float st_z[4] = {0.0f, flat * P, (flat + flank) * P, (2.0f * flat + flank) * P};
    const float st_amp[4] = {0.0f, 0.0f, 1.0f, 1.0f};

    // Base radius (where tooth fades to 0) and cap ring radius (strictly offset so start/end fans are non-degenerate)
    const float r_base = internal ? tg.r_major : tg.r_minor;
    const float chamfer_dr = std::min(0.18f * P, internal ? (0.25f * tg.r_major) : (0.22f * tg.r_minor));
    const float r_cap = internal ? (r_base + std::max(0.04f, chamfer_dr))
                                 : std::max(0.15f, r_base - std::max(0.04f, chamfer_dr));
    const float cap_dz = std::max(0.06f, 0.18f * P);

    const float z_h0 = z_bot + cap_dz;
    // Total helix spans from z_h0 (at step 0, st 0) to z_h0 + (turns + 1) * P (at step N, st 0).
    out_z_top = z_h0 + static_cast<float>(turns + 1) * P + cap_dz;

    // Horizontal bottom & top rings
    out_bot_ring = add_circle_ring(m, S, r_cap, z_bot);
    out_top_ring = add_circle_ring(m, S, r_cap, out_z_top);

    // Allocate helical vertex grid:
    //   p0[0..N]     : station 0 along steps 0..N (note: p0[s + S] is the upper boundary of step s!)
    //   p1[0..N]     : station 1
    //   p2[0..N]     : station 2
    //   p3[0..N]     : station 3
    // Wait: at step s (0..N-1), the top of station 3 connects to p0[s + S] ONLY for s <= N - S!
    // For the final turn (s = N - S .. N), we also allocate p0_top[0..S] at z + P so every step 0..N-1
    // has 4 full quads with shared vertices between turn t and turn t+1!
    const int total_p0 = N + S + 1;
    std::vector<uint32_t> p0(static_cast<std::size_t>(total_p0));
    std::vector<uint32_t> p1(static_cast<std::size_t>(N + 1));
    std::vector<uint32_t> p2(static_cast<std::size_t>(N + 1));
    std::vector<uint32_t> p3(static_cast<std::size_t>(N + 1));

    const float fade_steps = static_cast<float>(std::max(4, S / 2));

    auto tooth_env = [&](int step) -> float {
        if (step <= 0 || step >= N) return 0.0f;
        float e_lo = smoothstep01(static_cast<float>(step) / fade_steps);
        float e_hi = smoothstep01(static_cast<float>(N - step) / fade_steps);
        return std::min(e_lo, e_hi);
    };

    // Create p0[0..N+S] (always at r_base, smooth circular root/major helix)
    for (int step = 0; step <= N + S; ++step) {
        const float ang = kTwoPi * static_cast<float>(step % S) / static_cast<float>(S);
        const float z = z_h0 + P * static_cast<float>(step) / static_cast<float>(S);
        p0[static_cast<std::size_t>(step)] = m.add_vertex(r_base * std::cos(ang), r_base * std::sin(ang), z);
    }

    // Create p1, p2, p3 along steps 0..N
    for (int step = 0; step <= N; ++step) {
        const float ang = kTwoPi * static_cast<float>(step % S) / static_cast<float>(S);
        const float ca = std::cos(ang), sa = std::sin(ang);
        const float z0 = z_h0 + P * static_cast<float>(step) / static_cast<float>(S);
        const float env = tooth_env(step);
        auto make_r = [&](int st) {
            float dr = env * st_amp[st] * tooth_h;
            return internal ? (r_base - dr) : (r_base + dr);
        };
        float r1 = make_r(1), r2 = make_r(2), r3 = make_r(3);
        p1[static_cast<std::size_t>(step)] = m.add_vertex(r1 * ca, r1 * sa, z0 + st_z[1]);
        p2[static_cast<std::size_t>(step)] = m.add_vertex(r2 * ca, r2 * sa, z0 + st_z[2]);
        p3[static_cast<std::size_t>(step)] = m.add_vertex(r3 * ca, r3 * sa, z0 + st_z[3]);
    }

    auto add_quad = [&](uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
        if (!internal) {
            m.add_triangle(a, b, c);
            m.add_triangle(a, c, d);
        } else {
            m.add_triangle(a, c, b);
            m.add_triangle(a, d, c);
        }
    };

    auto add_tri = [&](uint32_t a, uint32_t b, uint32_t c) {
        if (!internal) m.add_triangle(a, b, c);
        else           m.add_triangle(a, c, b);
    };

    // 1. Main helical ribbon: 4 profile bands for each angular step 0..N-1
    for (int s = 0; s < N; ++s) {
        std::size_t i0 = static_cast<std::size_t>(s);
        std::size_t i1 = static_cast<std::size_t>(s + 1);
        std::size_t u0 = static_cast<std::size_t>(s + S);
        std::size_t u1 = static_cast<std::size_t>(s + S + 1);
        add_quad(p0[i0], p0[i1], p1[i1], p1[i0]);
        add_quad(p1[i0], p1[i1], p2[i1], p2[i0]);
        add_quad(p2[i0], p2[i1], p3[i1], p3[i0]);
        add_quad(p3[i0], p3[i1], p0[u1], p0[u0]);
    }

    // 2. Bottom skirt: connect out_bot_ring[0..S-1] to p0[0..S]
    for (int i = 0; i < S; ++i) {
        int next = (i + 1) % S;
        add_quad(out_bot_ring[static_cast<std::size_t>(i)],
                 out_bot_ring[static_cast<std::size_t>(next)],
                 p0[static_cast<std::size_t>(i + 1)],
                 p0[static_cast<std::size_t>(i)]);
    }
    // Close the vertical start seam at step 0 (p0[0] -> p1[0] -> p2[0] -> p3[0] -> p0[S]) using out_bot_ring[0]
    add_tri(out_bot_ring[0], p0[0], p1[0]);
    add_tri(out_bot_ring[0], p1[0], p2[0]);
    add_tri(out_bot_ring[0], p2[0], p3[0]);
    add_tri(out_bot_ring[0], p3[0], p0[static_cast<std::size_t>(S)]);

    // 3. Top skirt: connect p0[N..N+S] to out_top_ring[0..S-1]
    for (int i = 0; i < S; ++i) {
        int next = (i + 1) % S;
        add_quad(p0[static_cast<std::size_t>(N + i)],
                 p0[static_cast<std::size_t>(N + i + 1)],
                 out_top_ring[static_cast<std::size_t>(next)],
                 out_top_ring[static_cast<std::size_t>(i)]);
    }
    // Close the vertical end seam at step N (p0[N+S] -> p3[N] -> p2[N] -> p1[N] -> p0[N]) using out_top_ring[0]
    const std::size_t iN = static_cast<std::size_t>(N);
    add_tri(out_top_ring[0], p0[static_cast<std::size_t>(N + S)], p3[iN]);
    add_tri(out_top_ring[0], p3[iN], p2[iN]);
    add_tri(out_top_ring[0], p2[iN], p1[iN]);
    add_tri(out_top_ring[0], p1[iN], p0[iN]);
}

} // namespace

float recommended_bolt_clearance_mm(BoltResinFit resin_fit, BoltPartKind kind) {
    const bool is_female = (kind == BoltPartKind::ThreadCutter || kind == BoltPartKind::Nut);
    switch (resin_fit) {
    case BoltResinFit::Nominal:       return 0.0f;
    case BoltResinFit::StandardUV:    return is_female ? 0.12f : -0.06f;
    case BoltResinFit::PlantBasedPLA: return is_female ? 0.16f : -0.08f;
    case BoltResinFit::AbsLikeTough:  return is_female ? 0.10f : -0.05f;
    case BoltResinFit::Custom:        return is_female ? 0.12f : 0.0f;
    }
    return 0.0f;
}

float recommended_min_boss_od_mm(const BoltParams& params, BoltResinFit resin_fit) {
    float radial_wall = 3.0f;
    if (resin_fit == BoltResinFit::PlantBasedPLA) radial_wall = 3.5f;
    else if (resin_fit == BoltResinFit::AbsLikeTough) radial_wall = 2.2f;
    float eff_major = params.major_diameter_mm + 2.0f * std::max(0.0f, params.clearance_mm);
    return eff_major + 2.0f * radial_wall;
}

BoltParams make_bolt_preset(BoltPreset preset, BoltPartKind kind, BoltResinFit resin_fit) {
    BoltParams p;
    p.part_kind = kind;
    p.head_type = (kind == BoltPartKind::ThreadCutter) ? BoltHeadType::None : BoltHeadType::Hex;
    p.clearance_mm = recommended_bolt_clearance_mm(resin_fit, kind);
    p.crest_flat_ratio = 0.16f;
    p.add_entry_chamfer = true;
    p.segments = 36;

    switch (preset) {
    case BoltPreset::M3:
        p.major_diameter_mm = 3.0f; p.pitch_mm = 0.50f;
        p.thread_length_mm = (kind == BoltPartKind::Nut) ? 2.4f : 10.0f;
        p.head_diameter_mm = 5.5f; p.head_height_mm = 2.0f; p.entry_chamfer_mm = 0.6f;
        break;
    case BoltPreset::M4:
        p.major_diameter_mm = 4.0f; p.pitch_mm = 0.70f;
        p.thread_length_mm = (kind == BoltPartKind::Nut) ? 3.2f : 12.0f;
        p.head_diameter_mm = 7.0f; p.head_height_mm = 2.8f; p.entry_chamfer_mm = 0.8f;
        break;
    case BoltPreset::M5:
        p.major_diameter_mm = 5.0f; p.pitch_mm = 0.80f;
        p.thread_length_mm = (kind == BoltPartKind::Nut) ? 4.0f : 14.0f;
        p.head_diameter_mm = 8.0f; p.head_height_mm = 3.5f; p.entry_chamfer_mm = 0.9f;
        break;
    case BoltPreset::M6:
    case BoltPreset::Custom:
        p.major_diameter_mm = 6.0f; p.pitch_mm = 1.00f;
        p.thread_length_mm = (kind == BoltPartKind::Nut) ? 5.0f : 16.0f;
        p.head_diameter_mm = 10.0f; p.head_height_mm = 4.0f; p.entry_chamfer_mm = 1.1f;
        break;
    case BoltPreset::M8:
        p.major_diameter_mm = 8.0f; p.pitch_mm = 1.25f;
        p.thread_length_mm = (kind == BoltPartKind::Nut) ? 6.5f : 20.0f;
        p.head_diameter_mm = 13.0f; p.head_height_mm = 5.3f; p.entry_chamfer_mm = 1.3f;
        break;
    case BoltPreset::M10:
        p.major_diameter_mm = 10.0f; p.pitch_mm = 1.50f;
        p.thread_length_mm = (kind == BoltPartKind::Nut) ? 8.0f : 24.0f;
        p.head_diameter_mm = 16.0f; p.head_height_mm = 6.4f; p.entry_chamfer_mm = 1.5f;
        break;
    case BoltPreset::M12:
        p.major_diameter_mm = 12.0f; p.pitch_mm = 1.75f;
        p.thread_length_mm = (kind == BoltPartKind::Nut) ? 10.0f : 28.0f;
        p.head_diameter_mm = 18.0f; p.head_height_mm = 7.5f; p.entry_chamfer_mm = 1.7f;
        break;
    case BoltPreset::QuarterInch20:
        p.major_diameter_mm = 6.35f; p.pitch_mm = 1.27f;
        p.thread_length_mm = (kind == BoltPartKind::Nut) ? 5.6f : 16.0f;
        p.head_diameter_mm = 11.1f; p.head_height_mm = 4.2f; p.entry_chamfer_mm = 1.2f;
        break;
    }
    return p;
}

std::string format_bolt_object_name(const BoltParams& params) {
    char buf[64];
    const char* pfx = (params.part_kind == BoltPartKind::ThreadCutter) ? "ThreadCutter"
                    : (params.part_kind == BoltPartKind::Nut)          ? "HexNut"
                                                                       : "Bolt";
    if (std::fabs(params.major_diameter_mm - 6.35f) < 0.05f && std::fabs(params.pitch_mm - 1.27f) < 0.05f) {
        std::snprintf(buf, sizeof(buf), "%s_1-4-20", pfx);
    } else if (std::fabs(params.major_diameter_mm - std::round(params.major_diameter_mm)) < 0.05f) {
        std::snprintf(buf, sizeof(buf), "%s_M%.0fx%.0f", pfx,
                      std::round(params.major_diameter_mm), std::round(params.thread_length_mm));
    } else {
        std::snprintf(buf, sizeof(buf), "%s_D%.1fx%.0f", pfx,
                      params.major_diameter_mm, std::round(params.thread_length_mm));
    }
    return buf;
}

Mesh make_bolt(const BoltParams& in_params) {
    BoltParams p = in_params;
    p.major_diameter_mm = std::clamp(p.major_diameter_mm, 2.0f, 100.0f);
    p.pitch_mm = std::clamp(p.pitch_mm, 0.35f, p.major_diameter_mm * 0.45f);
    p.thread_length_mm = std::max(p.pitch_mm * 2.5f, p.thread_length_mm);
    p.shank_length_mm = std::max(0.0f, p.shank_length_mm);
    p.crest_flat_ratio = std::clamp(p.crest_flat_ratio, 0.08f, 0.30f);

    // Round angular divisions to a clean multiple of 6 so hex heads/nuts share exact vertices
    int segs = std::clamp(p.segments, 18, 60);
    segs = std::max(18, ((segs + 3) / 6) * 6);

    // ISO 60° fundamental thread height H = sqrt(3)/2 * P; effective radial depth ~= 0.5413 * P (for 1/8..1/4 flat)
    const float h_tooth = 0.5413f * p.pitch_mm;
    const float r_major = std::max(0.5f, 0.5f * p.major_diameter_mm + p.clearance_mm);
    const float r_minor = std::max(0.25f, r_major - h_tooth);

    // Auto ISO head/nut sizing if 0
    const float auto_af = p.major_diameter_mm * 1.65f;
    const float head_d = (p.head_diameter_mm > 0.1f) ? p.head_diameter_mm : auto_af;
    const float head_h = (p.head_height_mm > 0.1f) ? p.head_height_mm : (p.major_diameter_mm * 0.68f);

    const float cap_dz = std::max(0.06f, 0.18f * p.pitch_mm);
    int turns = std::max(2, static_cast<int>(std::round((p.thread_length_mm - 2.0f * cap_dz) / p.pitch_mm)) - 1);

    ThreadGeom tg;
    tg.r_major = r_major;
    tg.r_minor = r_minor;
    tg.pitch = p.pitch_mm;
    tg.flat = p.crest_flat_ratio;
    tg.segs = segs;
    tg.turns = turns;

    Mesh m;
    std::vector<uint32_t> bot_ring, top_ring;
    float z_top = 0.0f;

    // -------------------------------------------------------------------------
    // MODE 1: Threaded Hex Nut (Watertight internal helical bore + chamfered hex exterior)
    // -------------------------------------------------------------------------
    if (p.part_kind == BoltPartKind::Nut) {
        build_helical_section(m, tg, 0.0f, z_top, /*internal=*/true, bot_ring, top_ring);
        const float min_af = (r_major + std::max(1.2f, 0.35f * p.major_diameter_mm)) * 2.0f;
        const float af = std::max(head_d, min_af);
        const float ch = std::min(0.15f * z_top, 0.08f * af);
        const float af_ch = std::max(r_major * 2.15f, af - 2.0f * ch);

        auto ob0 = add_hex_ring(m, segs, af_ch, 0.0f);
        auto ob1 = add_hex_ring(m, segs, af, ch);
        auto ot1 = add_hex_ring(m, segs, af, z_top - ch);
        auto ot0 = add_hex_ring(m, segs, af_ch, z_top);

        // Outer hex wall + bevels (outward)
        stitch_rings(m, ob0, ob1, false);
        stitch_rings(m, ob1, ot1, false);
        stitch_rings(m, ot1, ot0, false);

        // Bottom annulus (-Z: inner -> outer, normal points -Z)
        stitch_rings(m, bot_ring, ob0, false);
        // Top annulus (+Z: outer -> inner, normal points +Z)
        stitch_rings(m, ot0, top_ring, false);

        m.recompute_normals_and_bounds();
        return m;
    }

    // -------------------------------------------------------------------------
    // MODE 2 & 3: Male Bolt OR Screw-Hole Thread Cutter (CSG Subtract A-B)
    // -------------------------------------------------------------------------
    build_helical_section(m, tg, 0.0f, z_top, /*internal=*/false, bot_ring, top_ring);
    cap_ring(m, bot_ring, 0.0f, /*face_up=*/false);

    std::vector<uint32_t> cur_ring = top_ring;
    float cur_z = z_top;

    // ThreadCutter: add optional 45° flared entry chamfer cone + small top extension for clean CSG cut!
    if (p.part_kind == BoltPartKind::ThreadCutter) {
        if (p.add_entry_chamfer) {
            const float ch = std::clamp(p.entry_chamfer_mm, 0.3f, p.major_diameter_mm * 0.5f);
            auto r_neck = add_circle_ring(m, segs, r_major, cur_z + 0.08f);
            stitch_rings(m, cur_ring, r_neck);
            cur_ring = r_neck; cur_z += 0.08f;

            auto r_flare = add_circle_ring(m, segs, r_major + ch, cur_z + ch);
            stitch_rings(m, cur_ring, r_flare);
            cur_ring = r_flare; cur_z += ch;

            // Extra 0.6 mm lip above chamfer so Boolean Subtract clears the top face cleanly
            auto r_lip = add_circle_ring(m, segs, r_major + ch, cur_z + 0.6f);
            stitch_rings(m, cur_ring, r_lip);
            cur_ring = r_lip; cur_z += 0.6f;
        }
        cap_ring(m, cur_ring, cur_z, /*face_up=*/true);
        m.recompute_normals_and_bounds();
        return m;
    }

    // Optional smooth unthreaded shank above the thread
    if (p.shank_length_mm > 0.05f) {
        const float r_shank = r_major;
        auto sh0 = add_circle_ring(m, segs, r_shank, cur_z + 0.1f);
        auto sh1 = add_circle_ring(m, segs, r_shank, cur_z + p.shank_length_mm);
        stitch_rings(m, cur_ring, sh0);
        stitch_rings(m, sh0, sh1);
        cur_ring = sh1;
        cur_z += p.shank_length_mm;
    }

    // Optional Bolt Head
    if (p.head_type == BoltHeadType::None) {
        cap_ring(m, cur_ring, cur_z, /*face_up=*/true);
    } else if (p.head_type == BoltHeadType::Hex) {
        const float af = std::max(head_d, r_major * 2.4f);
        const float ch = std::min(0.20f * head_h, 0.08f * af);
        const float af_top = std::max(r_major * 2.1f, af - 2.0f * ch);
        auto h0 = add_hex_ring(m, segs, af, cur_z);
        auto h1 = add_hex_ring(m, segs, af, cur_z + head_h - ch);
        auto h2 = add_hex_ring(m, segs, af_top, cur_z + head_h);
        stitch_rings(m, cur_ring, h0);
        stitch_rings(m, h0, h1);
        stitch_rings(m, h1, h2);
        cap_ring(m, h2, cur_z + head_h, /*face_up=*/true);
    } else if (p.head_type == BoltHeadType::SocketCap) {
        const float hr = std::max(head_d * 0.5f, r_major * 1.25f);
        const float hh = (p.head_height_mm > 0.1f) ? p.head_height_mm : p.major_diameter_mm;
        const float ch = std::min(0.15f * hh, 0.12f * hr);
        auto c0 = add_circle_ring(m, segs, hr, cur_z);
        auto c1 = add_circle_ring(m, segs, hr, cur_z + hh - ch);
        auto c2 = add_circle_ring(m, segs, std::max(r_major, hr - ch), cur_z + hh);
        stitch_rings(m, cur_ring, c0);
        stitch_rings(m, c0, c1);
        stitch_rings(m, c1, c2);
        cap_ring(m, c2, cur_z + hh, /*face_up=*/true);
    } else if (p.head_type == BoltHeadType::Countersunk) {
        const float hr = std::max(head_d * 0.5f, r_major * 1.55f);
        const float cone_h = std::max(0.5f, hr - r_major); // 90° total included angle (45° slope)
        const float lip = std::max(0.25f, 0.08f * p.major_diameter_mm);
        auto c0 = add_circle_ring(m, segs, r_major, cur_z + 0.05f);
        auto c1 = add_circle_ring(m, segs, hr, cur_z + cone_h);
        auto c2 = add_circle_ring(m, segs, hr, cur_z + cone_h + lip);
        stitch_rings(m, cur_ring, c0);
        stitch_rings(m, c0, c1);
        stitch_rings(m, c1, c2);
        cap_ring(m, c2, cur_z + cone_h + lip, /*face_up=*/true);
    } else { // Pan (domed rounded head)
        const float hr = std::max(head_d * 0.5f, r_major * 1.35f);
        const float hh = head_h;
        auto base = add_circle_ring(m, segs, hr, cur_z);
        stitch_rings(m, cur_ring, base);
        cur_ring = base;
        constexpr int kDomeRings = 4;
        for (int k = 1; k <= kDomeRings; ++k) {
            float phi = (0.44f * kPi) * static_cast<float>(k) / static_cast<float>(kDomeRings);
            float rk = std::max(0.2f, hr * std::cos(phi));
            float zk = cur_z + hh * std::sin(phi);
            auto dr = add_circle_ring(m, segs, rk, zk);
            stitch_rings(m, cur_ring, dr);
            cur_ring = dr;
        }
        cap_ring(m, cur_ring, cur_z + hh, /*face_up=*/true);
    }

    m.recompute_normals_and_bounds();
    return m;
}

} // namespace sandyr6
