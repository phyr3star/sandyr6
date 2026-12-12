#include "core/primitives.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace sandyr6 {

namespace {
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kPi = 3.14159265358979323846f;

// Helper to weld shared vertices cleanly on parametric grids (e.g., subdivided box faces)
struct GridKey {
    int64_t x, y, z;
    bool operator==(const GridKey& o) const { return x == o.x && y == o.y && z == o.z; }
};
struct GridKeyHash {
    std::size_t operator()(const GridKey& k) const noexcept {
        return static_cast<std::size_t>(k.x * 73856093LL ^ k.y * 19349663LL ^ k.z * 83492791LL);
    }
};
} // namespace

Mesh make_box(float width, float depth, float height, int segs_x, int segs_y, int segs_z) {
    width = std::max(0.1f, width);
    depth = std::max(0.1f, depth);
    height = std::max(0.1f, height);
    segs_x = std::clamp(segs_x, 1, 64);
    segs_y = std::clamp(segs_y, 1, 64);
    segs_z = std::clamp(segs_z, 1, 64);

    Mesh m;
    std::unordered_map<GridKey, uint32_t, GridKeyHash> vmap;

    auto add_welded = [&](float x, float y, float z) -> uint32_t {
        GridKey k{
            static_cast<int64_t>(std::llround(x * 1e4)),
            static_cast<int64_t>(std::llround(y * 1e4)),
            static_cast<int64_t>(std::llround(z * 1e4))
        };
        auto it = vmap.find(k);
        if (it != vmap.end()) return it->second;
        uint32_t idx = m.add_vertex(x, y, z);
        vmap.emplace(k, idx);
        return idx;
    };

    float hx = width * 0.5f;
    float hy = depth * 0.5f;
    float z0 = 0.0f;
    float z1 = height;

    auto add_face = [&](Vec3 origin, Vec3 u_axis, Vec3 v_axis, int nu, int nv) {
        std::vector<uint32_t> grid((nu + 1) * (nv + 1));
        for (int j = 0; j <= nv; ++j) {
            float fv = static_cast<float>(j) / static_cast<float>(nv);
            for (int i = 0; i <= nu; ++i) {
                float fu = static_cast<float>(i) / static_cast<float>(nu);
                Vec3 p = origin + u_axis * fu + v_axis * fv;
                grid[j * (nu + 1) + i] = add_welded(p.x, p.y, p.z);
            }
        }
        for (int j = 0; j < nv; ++j) {
            for (int i = 0; i < nu; ++i) {
                uint32_t a = grid[j * (nu + 1) + i];
                uint32_t b = grid[j * (nu + 1) + (i + 1)];
                uint32_t c = grid[(j + 1) * (nu + 1) + (i + 1)];
                uint32_t d = grid[(j + 1) * (nu + 1) + i];
                m.add_triangle(a, b, c);
                m.add_triangle(a, c, d);
            }
        }
    };

    // Outward CCW faces (u x v points outward)
    // +Z (top)
    add_face({-hx, -hy, z1}, {width, 0, 0}, {0, depth, 0}, segs_x, segs_y);
    // -Z (bottom)
    add_face({-hx, hy, z0}, {width, 0, 0}, {0, -depth, 0}, segs_x, segs_y);
    // +Y (back)
    add_face({hx, hy, z0}, {-width, 0, 0}, {0, 0, height}, segs_x, segs_z);
    // -Y (front)
    add_face({-hx, -hy, z0}, {width, 0, 0}, {0, 0, height}, segs_x, segs_z);
    // +X (right)
    add_face({hx, -hy, z0}, {0, depth, 0}, {0, 0, height}, segs_y, segs_z);
    // -X (left)
    add_face({-hx, hy, z0}, {0, -depth, 0}, {0, 0, height}, segs_y, segs_z);

    m.recompute_normals_and_bounds();
    return m;
}

Mesh make_cylinder(float radius, float height, int segments) {
    return make_cone(radius, radius, height, segments);
}

Mesh make_cone(float bottom_radius, float top_radius, float height, int segments) {
    bottom_radius = std::max(0.0f, bottom_radius);
    top_radius = std::max(0.0f, top_radius);
    if (bottom_radius < 1e-4f && top_radius < 1e-4f) bottom_radius = 10.0f;
    height = std::max(0.1f, height);
    segments = std::clamp(segments, 3, 256);

    Mesh m;
    const bool has_bottom = bottom_radius > 1e-4f;
    const bool has_top = top_radius > 1e-4f;

    uint32_t bot_center = m.add_vertex(0.0f, 0.0f, 0.0f);
    uint32_t top_center = m.add_vertex(0.0f, 0.0f, height);

    std::vector<uint32_t> bot_ring;
    std::vector<uint32_t> top_ring;
    if (has_bottom) bot_ring.resize(segments);
    if (has_top) top_ring.resize(segments);

    for (int i = 0; i < segments; ++i) {
        float ang = kTwoPi * static_cast<float>(i) / static_cast<float>(segments);
        float c = std::cos(ang), s = std::sin(ang);
        if (has_bottom) bot_ring[i] = m.add_vertex(bottom_radius * c, bottom_radius * s, 0.0f);
        if (has_top)    top_ring[i] = m.add_vertex(top_radius * c, top_radius * s, height);
    }

    for (int i = 0; i < segments; ++i) {
        int next = (i + 1) % segments;
        if (has_bottom && has_top) {
            // Side quad
            m.add_triangle(bot_ring[i], bot_ring[next], top_ring[next]);
            m.add_triangle(bot_ring[i], top_ring[next], top_ring[i]);
            // Bottom cap (-Z)
            m.add_triangle(bot_center, bot_ring[next], bot_ring[i]);
            // Top cap (+Z)
            m.add_triangle(top_center, top_ring[i], top_ring[next]);
        } else if (has_bottom && !has_top) {
            // Pointed cone upwards
            m.add_triangle(bot_ring[i], bot_ring[next], top_center);
            m.add_triangle(bot_center, bot_ring[next], bot_ring[i]);
        } else {
            // Pointed cone downwards
            m.add_triangle(bot_center, top_ring[next], top_ring[i]);
            m.add_triangle(top_center, top_ring[i], top_ring[next]);
        }
    }

    m.recompute_normals_and_bounds();
    return m;
}

Mesh make_sphere(float radius, int rings, int sectors) {
    radius = std::max(0.1f, radius);
    rings = std::clamp(rings, 4, 128);
    sectors = std::clamp(sectors, 6, 256);

    Mesh m;
    // Place sphere sitting on Z=0 (center at Z=radius)
    const float cz = radius;

    uint32_t south_pole = m.add_vertex(0.0f, 0.0f, cz - radius);
    uint32_t north_pole = m.add_vertex(0.0f, 0.0f, cz + radius);

    // Intermediate rings: 1 .. rings-1
    std::vector<std::vector<uint32_t>> ring_verts(rings - 1, std::vector<uint32_t>(sectors));
    for (int r = 1; r < rings; ++r) {
        float phi = -kPi * 0.5f + kPi * static_cast<float>(r) / static_cast<float>(rings);
        float z = cz + radius * std::sin(phi);
        float xy = radius * std::cos(phi);
        for (int s = 0; s < sectors; ++s) {
            float theta = kTwoPi * static_cast<float>(s) / static_cast<float>(sectors);
            ring_verts[r - 1][s] = m.add_vertex(xy * std::cos(theta), xy * std::sin(theta), z);
        }
    }

    // South pole cap
    for (int s = 0; s < sectors; ++s) {
        int next = (s + 1) % sectors;
        m.add_triangle(south_pole, ring_verts[0][next], ring_verts[0][s]);
    }
    // Middle bands
    for (int r = 0; r < rings - 2; ++r) {
        for (int s = 0; s < sectors; ++s) {
            int next = (s + 1) % sectors;
            uint32_t a = ring_verts[r][s];
            uint32_t b = ring_verts[r][next];
            uint32_t c = ring_verts[r + 1][next];
            uint32_t d = ring_verts[r + 1][s];
            m.add_triangle(a, b, c);
            m.add_triangle(a, c, d);
        }
    }
    // North pole cap
    for (int s = 0; s < sectors; ++s) {
        int next = (s + 1) % sectors;
        m.add_triangle(north_pole, ring_verts[rings - 2][s], ring_verts[rings - 2][next]);
    }

    m.recompute_normals_and_bounds();
    return m;
}

Mesh make_torus(float major_radius, float minor_radius, int major_segments, int minor_segments) {
    major_radius = std::max(0.5f, major_radius);
    minor_radius = std::clamp(minor_radius, 0.1f, major_radius * 0.95f);
    major_segments = std::clamp(major_segments, 6, 256);
    minor_segments = std::clamp(minor_segments, 4, 128);

    Mesh m;
    const float cz = minor_radius; // Sit on Z=0
    m.reserve(major_segments * minor_segments, major_segments * minor_segments * 2);

    for (int i = 0; i < major_segments; ++i) {
        float u = kTwoPi * static_cast<float>(i) / static_cast<float>(major_segments);
        float cu = std::cos(u), su = std::sin(u);
        for (int j = 0; j < minor_segments; ++j) {
            float v = kTwoPi * static_cast<float>(j) / static_cast<float>(minor_segments);
            float cv = std::cos(v), sv = std::sin(v);
            float r = major_radius + minor_radius * cv;
            m.add_vertex(r * cu, r * su, cz + minor_radius * sv);
        }
    }

    auto idx = [&](int i, int j) -> uint32_t {
        return static_cast<uint32_t>((i % major_segments) * minor_segments + (j % minor_segments));
    };

    for (int i = 0; i < major_segments; ++i) {
        for (int j = 0; j < minor_segments; ++j) {
            uint32_t a = idx(i, j);
            uint32_t b = idx(i + 1, j);
            uint32_t c = idx(i + 1, j + 1);
            uint32_t d = idx(i, j + 1);
            m.add_triangle(a, b, c);
            m.add_triangle(a, c, d);
        }
    }

    m.recompute_normals_and_bounds();
    return m;
}

Mesh make_tube(float outer_radius, float inner_radius, float height, int segments) {
    outer_radius = std::max(0.5f, outer_radius);
    inner_radius = std::clamp(inner_radius, 0.1f, outer_radius - 0.1f);
    height = std::max(0.1f, height);
    segments = std::clamp(segments, 4, 256);

    Mesh m;
    std::vector<uint32_t> ob(segments), ot(segments), ib(segments), it(segments);

    for (int i = 0; i < segments; ++i) {
        float ang = kTwoPi * static_cast<float>(i) / static_cast<float>(segments);
        float c = std::cos(ang), s = std::sin(ang);
        ob[i] = m.add_vertex(outer_radius * c, outer_radius * s, 0.0f);
        ot[i] = m.add_vertex(outer_radius * c, outer_radius * s, height);
        ib[i] = m.add_vertex(inner_radius * c, inner_radius * s, 0.0f);
        it[i] = m.add_vertex(inner_radius * c, inner_radius * s, height);
    }

    for (int i = 0; i < segments; ++i) {
        int next = (i + 1) % segments;
        // Outer wall (outward)
        m.add_triangle(ob[i], ob[next], ot[next]);
        m.add_triangle(ob[i], ot[next], ot[i]);
        // Inner wall (inward toward axis)
        m.add_triangle(ib[next], ib[i], it[i]);
        m.add_triangle(ib[next], it[i], it[next]);
        // Top annulus (+Z)
        m.add_triangle(it[i], ot[i], ot[next]);
        m.add_triangle(it[i], ot[next], it[next]);
        // Bottom annulus (-Z)
        m.add_triangle(ib[next], ob[next], ob[i]);
        m.add_triangle(ib[next], ob[i], ib[i]);
    }

    m.recompute_normals_and_bounds();
    return m;
}

Mesh make_plate(float width, float depth, float thickness, int segs_x, int segs_y) {
    return make_box(width, depth, std::max(0.2f, thickness), segs_x, segs_y, 1);
}

} // namespace sandyr6
