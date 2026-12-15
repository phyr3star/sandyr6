#include "core/csg.hpp"
#include "core/memory_budget.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <unordered_map>
#include <vector>

namespace sandyr6 {

namespace {

constexpr double kEps = 1e-5;
constexpr int kMaxBspDepth = 128;
constexpr std::size_t kMaxPolysBudget = 250000;

struct Vec3d {
    double x = 0, y = 0, z = 0;
    Vec3d operator+(const Vec3d& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3d operator-(const Vec3d& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3d operator-() const { return {-x, -y, -z}; }
    Vec3d operator*(double s) const { return {x * s, y * s, z * s}; }
    double dot(const Vec3d& o) const { return x * o.x + y * o.y + z * o.z; }
    Vec3d cross(const Vec3d& o) const {
        return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x};
    }
    double length() const { return std::sqrt(x * x + y * y + z * z); }
    Vec3d normalized() const {
        double l = length();
        return (l > 1e-12) ? (*this * (1.0 / l)) : Vec3d{0, 0, 1};
    }
};

struct Plane {
    Vec3d normal;
    double w = 0.0;

    static bool from_points(const Vec3d& a, const Vec3d& b, const Vec3d& c, Plane& out) {
        Vec3d n = (b - a).cross(c - a);
        double len = n.length();
        if (len < 1e-10) return false;
        out.normal = n * (1.0 / len);
        out.w = out.normal.dot(a);
        return true;
    }

    void flip() {
        normal = -normal;
        w = -w;
    }
};

struct Poly {
    std::vector<Vec3d> verts;
    Plane plane;

    void flip() {
        std::reverse(verts.begin(), verts.end());
        plane.flip();
    }
};

enum PolyClass : int {
    COPLANAR = 0,
    FRONT = 1,
    BACK = 2,
    SPANNING = 3
};

void split_polygon(const Plane& plane, const Poly& poly,
                   std::vector<Poly>& coplanar_front,
                   std::vector<Poly>& coplanar_back,
                   std::vector<Poly>& front,
                   std::vector<Poly>& back)
{
    int poly_type = 0;
    std::vector<int> types(poly.verts.size());
    for (std::size_t i = 0; i < poly.verts.size(); ++i) {
        double t = plane.normal.dot(poly.verts[i]) - plane.w;
        int type = (t < -kEps) ? BACK : ((t > kEps) ? FRONT : COPLANAR);
        poly_type |= type;
        types[i] = type;
    }

    switch (poly_type) {
    case COPLANAR:
        if (plane.normal.dot(poly.plane.normal) > 0.0) coplanar_front.push_back(poly);
        else coplanar_back.push_back(poly);
        break;
    case FRONT:
        front.push_back(poly);
        break;
    case BACK:
        back.push_back(poly);
        break;
    case SPANNING: {
        std::vector<Vec3d> f, b;
        const std::size_t n = poly.verts.size();
        for (std::size_t i = 0; i < n; ++i) {
            std::size_t j = (i + 1) % n;
            int ti = types[i], tj = types[j];
            const Vec3d& vi = poly.verts[i];
            const Vec3d& vj = poly.verts[j];
            if (ti != BACK) f.push_back(vi);
            if (ti != FRONT) b.push_back(vi);
            if ((ti | tj) == SPANNING) {
                double denom = plane.normal.dot(vj - vi);
                double t = (std::fabs(denom) > 1e-12) ? ((plane.w - plane.normal.dot(vi)) / denom) : 0.5;
                t = std::clamp(t, 0.0, 1.0);
                Vec3d v = vi + (vj - vi) * t;
                f.push_back(v);
                b.push_back(v);
            }
        }
        if (f.size() >= 3) front.push_back({std::move(f), poly.plane});
        if (b.size() >= 3) back.push_back({std::move(b), poly.plane});
        break;
    }
    default:
        break;
    }
}

struct BspNode {
    bool has_plane = false;
    Plane plane;
    std::unique_ptr<BspNode> front;
    std::unique_ptr<BspNode> back;
    std::vector<Poly> polygons;

    void invert() {
        for (auto& p : polygons) p.flip();
        if (has_plane) plane.flip();
        if (front) front->invert();
        if (back) back->invert();
        std::swap(front, back);
    }

    std::vector<Poly> clip_polygons(const std::vector<Poly>& polys, int depth, std::size_t& budget) const {
        if (!has_plane || polys.empty()) return polys;
        if (depth > kMaxBspDepth || budget > kMaxPolysBudget) return polys;

        std::vector<Poly> f, b;
        for (const auto& p : polys) {
            split_polygon(plane, p, f, b, f, b);
        }
        budget += f.size() + b.size();

        if (front) f = front->clip_polygons(f, depth + 1, budget);
        if (back)  b = back->clip_polygons(b, depth + 1, budget);
        else       b.clear();

        f.insert(f.end(), std::make_move_iterator(b.begin()), std::make_move_iterator(b.end()));
        return f;
    }

    void clip_to(const BspNode& other, std::size_t& budget) {
        polygons = other.clip_polygons(polygons, 0, budget);
        if (front) front->clip_to(other, budget);
        if (back)  back->clip_to(other, budget);
    }

    void collect_all(std::vector<Poly>& out) const {
        out.insert(out.end(), polygons.begin(), polygons.end());
        if (front) front->collect_all(out);
        if (back)  back->collect_all(out);
    }

    void build(const std::vector<Poly>& polys, int depth, std::size_t& budget) {
        if (polys.empty()) return;
        if (depth >= kMaxBspDepth || budget > kMaxPolysBudget) {
            polygons.insert(polygons.end(), polys.begin(), polys.end());
            return;
        }
        if (!has_plane) {
            // Pick middle polygon as splitter for better tree balance than index 0
            plane = polys[polys.size() / 2].plane;
            has_plane = true;
        }
        std::vector<Poly> f, b;
        for (const auto& p : polys) {
            split_polygon(plane, p, polygons, polygons, f, b);
        }
        budget += f.size() + b.size();
        if (!f.empty()) {
            if (!front) front = std::make_unique<BspNode>();
            front->build(f, depth + 1, budget);
        }
        if (!b.empty()) {
            if (!back) back = std::make_unique<BspNode>();
            back->build(b, depth + 1, budget);
        }
    }
};

std::vector<Poly> mesh_to_polys(const Mesh& m, const Mat4& mat) {
    const std::size_t nv = m.vertex_count();
    AlignedVector<float> tx(nv), ty(nv), tz(nv);
    avx_transform_points_copy(m.vx.data(), m.vy.data(), m.vz.data(),
                              tx.data(), ty.data(), tz.data(), nv, mat);

    bool flip = (mat.determinant_3x3() < 0.0f);
    std::vector<Poly> polys;
    polys.reserve(m.triangle_count());

    for (std::size_t t = 0; t < m.triangle_count(); ++t) {
        uint32_t a = m.i0[t];
        uint32_t b = flip ? m.i2[t] : m.i1[t];
        uint32_t c = flip ? m.i1[t] : m.i2[t];
        Vec3d va{tx[a], ty[a], tz[a]};
        Vec3d vb{tx[b], ty[b], tz[b]};
        Vec3d vc{tx[c], ty[c], tz[c]};
        Plane pl;
        if (Plane::from_points(va, vb, vc, pl)) {
            polys.push_back({{va, vb, vc}, pl});
        }
    }
    return polys;
}

Mesh polys_to_mesh(const std::vector<Poly>& polys) {
    Mesh out;
    out.reserve(polys.size() * 2, polys.size() * 2);

    struct VKey {
        int64_t x, y, z;
        bool operator==(const VKey& o) const { return x == o.x && y == o.y && z == o.z; }
    };
    struct VHash {
        std::size_t operator()(const VKey& k) const noexcept {
            return static_cast<std::size_t>(k.x * 73856093LL ^ k.y * 19349663LL ^ k.z * 83492791LL);
        }
    };
    std::unordered_map<VKey, uint32_t, VHash> vmap;
    vmap.reserve(polys.size() * 2);

    auto add_v = [&](const Vec3d& p) -> uint32_t {
        VKey k{
            static_cast<int64_t>(std::llround(p.x * 1e4)),
            static_cast<int64_t>(std::llround(p.y * 1e4)),
            static_cast<int64_t>(std::llround(p.z * 1e4))
        };
        auto it = vmap.find(k);
        if (it != vmap.end()) return it->second;
        uint32_t idx = out.add_vertex(static_cast<float>(p.x),
                                      static_cast<float>(p.y),
                                      static_cast<float>(p.z));
        vmap.emplace(k, idx);
        return idx;
    };

    for (const auto& p : polys) {
        if (p.verts.size() < 3) continue;
        uint32_t v0 = add_v(p.verts[0]);
        for (std::size_t i = 2; i < p.verts.size(); ++i) {
            uint32_t v1 = add_v(p.verts[i - 1]);
            uint32_t v2 = add_v(p.verts[i]);
            if (v0 != v1 && v1 != v2 && v2 != v0) {
                out.add_triangle(v0, v1, v2);
            }
        }
    }

    out.recompute_normals_and_bounds();
    return out;
}

} // namespace

OpResult csg_boolean(const Mesh& a, const Mat4& mat_a,
                     const Mesh& b, const Mat4& mat_b,
                     CsgOp op, Mesh& out_mesh)
{
    if (a.empty() || b.empty()) {
        return {false, "CSG requires two non-empty meshes."};
    }

    if (a.triangle_count() + b.triangle_count() > 60000) {
        return {false, "CSG input exceeds 60,000 triangles (capped to keep Sandy Bridge interactive and within DDR3 RAM budget)."};
    }

    auto polys_a = mesh_to_polys(a, mat_a);
    auto polys_b = mesh_to_polys(b, mat_b);

    BspNode node_a, node_b;
    std::size_t budget = 0;
    node_a.build(polys_a, 0, budget);
    node_b.build(polys_b, 0, budget);

    if (op == CsgOp::Union) {
        node_a.clip_to(node_b, budget);
        node_b.clip_to(node_a, budget);
        node_b.invert();
        node_b.clip_to(node_a, budget);
        node_b.invert();
        std::vector<Poly> b_all;
        node_b.collect_all(b_all);
        node_a.build(b_all, 0, budget);
    } else if (op == CsgOp::Subtract) {
        node_a.invert();
        node_a.clip_to(node_b, budget);
        node_b.clip_to(node_a, budget);
        node_b.invert();
        node_b.clip_to(node_a, budget);
        node_b.invert();
        std::vector<Poly> b_all;
        node_b.collect_all(b_all);
        node_a.build(b_all, 0, budget);
        node_a.invert();
    } else { // Intersect
        node_a.invert();
        node_b.clip_to(node_a, budget);
        node_b.invert();
        node_a.clip_to(node_b, budget);
        node_b.clip_to(node_a, budget);
        std::vector<Poly> b_all;
        node_b.collect_all(b_all);
        node_a.build(b_all, 0, budget);
        node_a.invert();
    }

    std::vector<Poly> result_polys;
    node_a.collect_all(result_polys);
    if (result_polys.empty()) {
        return {false, "CSG boolean produced an empty solid."};
    }

    out_mesh = polys_to_mesh(result_polys);
    if (out_mesh.empty()) {
        return {false, "CSG boolean resulted in zero valid triangles."};
    }

    // Automatically weld seams & split BSP T-junctions (never auto-cap carved holes!)
    repair_mesh(out_mesh, 1e-4f, false);

    return {true, "CSG complete: " + std::to_string(out_mesh.triangle_count()) + " triangles."};
}

} // namespace sandyr6
