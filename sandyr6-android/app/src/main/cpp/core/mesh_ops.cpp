#include "core/mesh_ops.hpp"
#include "core/memory_budget.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace sandyr6 {

namespace {
constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

struct QuantKey {
    int64_t x, y, z;
    bool operator==(const QuantKey& o) const { return x == o.x && y == o.y && z == o.z; }
};
struct QuantKeyHash {
    std::size_t operator()(const QuantKey& k) const noexcept {
        uint64_t h = static_cast<uint64_t>(k.x) * 73856093ULL ^
                     static_cast<uint64_t>(k.y) * 19349663ULL ^
                     static_cast<uint64_t>(k.z) * 83492791ULL;
        h ^= (h >> 33);
        h *= 0xff51afd7ed558ccdULL;
        h ^= (h >> 33);
        return static_cast<std::size_t>(h);
    }
};
} // namespace

void apply_transform_to_mesh(Mesh& mesh, const Mat4& mat) {
    if (mesh.empty()) return;
    avx_transform_points(mesh.vx.data(), mesh.vy.data(), mesh.vz.data(), mesh.vertex_count(), mat);
    if (mat.determinant_3x3() < 0.0f) {
        std::swap(mesh.i1, mesh.i2);
    }
    mesh.recompute_normals_and_bounds();
}

void center_and_drop_to_plate(Mesh& mesh) {
    if (mesh.empty()) return;
    mesh.local_bounds = avx_compute_aabb(mesh.vx.data(), mesh.vy.data(), mesh.vz.data(), mesh.vertex_count());
    Vec3 c = mesh.local_bounds.center();
    Mat4 t = Mat4::translation({-c.x, -c.y, -mesh.local_bounds.min_pt.z});
    apply_transform_to_mesh(mesh, t);
}

void mirror_mesh(Mesh& mesh, int axis) {
    if (mesh.empty()) return;
    Vec3 s{1.0f, 1.0f, 1.0f};
    if (axis == 0) s.x = -1.0f;
    else if (axis == 1) s.y = -1.0f;
    else s.z = -1.0f;
    apply_transform_to_mesh(mesh, Mat4::scale(s));
}

void flip_normals(Mesh& mesh) {
    if (mesh.empty()) return;
    std::swap(mesh.i1, mesh.i2);
    mesh.recompute_normals_and_bounds();
}

void taper_mesh(Mesh& mesh, int axis, float factor) {
    if (mesh.empty()) return;
    AABB b = avx_compute_aabb(mesh.vx.data(), mesh.vy.data(), mesh.vz.data(), mesh.vertex_count());
    float mn = (axis == 0) ? b.min_pt.x : (axis == 1 ? b.min_pt.y : b.min_pt.z);
    float mx = (axis == 0) ? b.max_pt.x : (axis == 1 ? b.max_pt.y : b.max_pt.z);
    avx_taper_vertices(mesh.vx.data(), mesh.vy.data(), mesh.vz.data(), mesh.vertex_count(),
                       axis, mn, mx, factor);
    mesh.recompute_normals_and_bounds();
}

void twist_mesh(Mesh& mesh, int axis, float total_angle_deg) {
    if (mesh.empty() || std::fabs(total_angle_deg) < 1e-4f) return;
    AABB b = avx_compute_aabb(mesh.vx.data(), mesh.vy.data(), mesh.vz.data(), mesh.vertex_count());
    Vec3 c = b.center();
    float mn = (axis == 0) ? b.min_pt.x : (axis == 1 ? b.min_pt.y : b.min_pt.z);
    float mx = (axis == 0) ? b.max_pt.x : (axis == 1 ? b.max_pt.y : b.max_pt.z);
    float span = mx - mn;
    if (span < 1e-6f) return;

    float total_rad = total_angle_deg * kDegToRad;
    const std::size_t nv = mesh.vertex_count();
    for (std::size_t i = 0; i < nv; ++i) {
        float px = mesh.vx[i] - c.x;
        float py = mesh.vy[i] - c.y;
        float pz = mesh.vz[i] - c.z;
        float coord = (axis == 0) ? mesh.vx[i] : (axis == 1 ? mesh.vy[i] : mesh.vz[i]);
        float t = (coord - mn) / span - 0.5f;
        float ang = t * total_rad;
        float cs = std::cos(ang), sn = std::sin(ang);
        if (axis == 2) {
            mesh.vx[i] = c.x + px * cs - py * sn;
            mesh.vy[i] = c.y + px * sn + py * cs;
        } else if (axis == 1) {
            mesh.vx[i] = c.x + px * cs + pz * sn;
            mesh.vz[i] = c.z - px * sn + pz * cs;
        } else {
            mesh.vy[i] = c.y + py * cs - pz * sn;
            mesh.vz[i] = c.z + py * sn + pz * cs;
        }
    }
    mesh.recompute_normals_and_bounds();
}

void bend_mesh(Mesh& mesh, int axis, float bend_angle_deg) {
    if (mesh.empty() || std::fabs(bend_angle_deg) < 1e-3f) return;
    AABB b = avx_compute_aabb(mesh.vx.data(), mesh.vy.data(), mesh.vz.data(), mesh.vertex_count());
    Vec3 c = b.center();
    float mn = (axis == 0) ? b.min_pt.x : (axis == 1 ? b.min_pt.y : b.min_pt.z);
    float mx = (axis == 0) ? b.max_pt.x : (axis == 1 ? b.max_pt.y : b.max_pt.z);
    float span = mx - mn;
    if (span < 1e-5f) return;

    float total_rad = bend_angle_deg * kDegToRad;
    float radius = span / total_rad; // Signed radius of curvature

    const std::size_t nv = mesh.vertex_count();
    for (std::size_t i = 0; i < nv; ++i) {
        if (axis == 2) {
            // Bend Z-axis toward +X
            float dz = mesh.vz[i] - c.z;
            float dx = mesh.vx[i] - c.x;
            float theta = dz / radius;
            float r = radius - dx;
            mesh.vx[i] = c.x + radius - r * std::cos(theta);
            mesh.vz[i] = c.z + r * std::sin(theta);
        } else if (axis == 0) {
            // Bend X-axis toward +Z
            float dx = mesh.vx[i] - c.x;
            float dz = mesh.vz[i] - c.z;
            float theta = dx / radius;
            float r = radius - dz;
            mesh.vz[i] = c.z + radius - r * std::cos(theta);
            mesh.vx[i] = c.x + r * std::sin(theta);
        } else {
            // Bend Y-axis toward +Z
            float dy = mesh.vy[i] - c.y;
            float dz = mesh.vz[i] - c.z;
            float theta = dy / radius;
            float r = radius - dz;
            mesh.vz[i] = c.z + radius - r * std::cos(theta);
            mesh.vy[i] = c.y + r * std::sin(theta);
        }
    }
    mesh.recompute_normals_and_bounds();
}

void laplacian_smooth(Mesh& mesh, int iterations, float lambda) {
    if (mesh.empty() || iterations <= 0) return;
    lambda = std::clamp(lambda, 0.01f, 0.95f);
    const std::size_t nv = mesh.vertex_count();
    const std::size_t nt = mesh.triangle_count();

    AlignedVector<float> acc_x(nv), acc_y(nv), acc_z(nv);
    std::vector<uint32_t> deg(nv);

    for (int it = 0; it < iterations; ++it) {
        std::fill(acc_x.begin(), acc_x.end(), 0.0f);
        std::fill(acc_y.begin(), acc_y.end(), 0.0f);
        std::fill(acc_z.begin(), acc_z.end(), 0.0f);
        std::fill(deg.begin(), deg.end(), 0u);

        auto add_edge = [&](uint32_t u, uint32_t v) {
            acc_x[u] += mesh.vx[v]; acc_y[u] += mesh.vy[v]; acc_z[u] += mesh.vz[v]; ++deg[u];
            acc_x[v] += mesh.vx[u]; acc_y[v] += mesh.vy[u]; acc_z[v] += mesh.vz[u]; ++deg[v];
        };

        for (std::size_t t = 0; t < nt; ++t) {
            uint32_t a = mesh.i0[t], b = mesh.i1[t], c = mesh.i2[t];
            add_edge(a, b);
            add_edge(b, c);
            add_edge(c, a);
        }

        for (std::size_t i = 0; i < nv; ++i) {
            if (deg[i] > 0) {
                float inv = 1.0f / static_cast<float>(deg[i]);
                acc_x[i] *= inv;
                acc_y[i] *= inv;
                acc_z[i] *= inv;
            } else {
                acc_x[i] = mesh.vx[i];
                acc_y[i] = mesh.vy[i];
                acc_z[i] = mesh.vz[i];
            }
        }

        // AVX blend step
        avx_lerp_vertices(mesh.vx.data(), mesh.vy.data(), mesh.vz.data(),
                          acc_x.data(), acc_y.data(), acc_z.data(), nv, lambda);
    }

    mesh.recompute_normals_and_bounds();
}

OpResult subdivide_midpoint(Mesh& mesh) {
    if (mesh.empty()) return {false, "Empty mesh."};

    // 4x triangles after subdivision; verify against 10 GB DDR3 memory budget
    uint64_t projected_bytes = mesh.memory_bytes() * 4ULL + mesh.estimated_vbo_bytes() * 4ULL;
    if (!MemoryBudget::instance().can_allocate(projected_bytes)) {
        return {false, "Subdivision would require ~" + MemoryBudget::format_bytes(projected_bytes) +
                       ", exceeding the 10 GB DDR3 RAM budget."};
    }

    const std::size_t nt = mesh.triangle_count();
    std::unordered_map<uint64_t, uint32_t> midpoint_cache;
    midpoint_cache.reserve(nt * 2);

    auto get_midpoint = [&](uint32_t u, uint32_t v) -> uint32_t {
        if (u > v) std::swap(u, v);
        uint64_t key = (static_cast<uint64_t>(u) << 32) | static_cast<uint64_t>(v);
        auto it = midpoint_cache.find(key);
        if (it != midpoint_cache.end()) return it->second;
        uint32_t m = mesh.add_vertex(
            0.5f * (mesh.vx[u] + mesh.vx[v]),
            0.5f * (mesh.vy[u] + mesh.vy[v]),
            0.5f * (mesh.vz[u] + mesh.vz[v])
        );
        midpoint_cache.emplace(key, m);
        return m;
    };

    AlignedVector<uint32_t> n0, n1, n2;
    n0.reserve(nt * 4);
    n1.reserve(nt * 4);
    n2.reserve(nt * 4);

    auto push_tri = [&](uint32_t a, uint32_t b, uint32_t c) {
        n0.push_back(a); n1.push_back(b); n2.push_back(c);
    };

    for (std::size_t t = 0; t < nt; ++t) {
        uint32_t a = mesh.i0[t], b = mesh.i1[t], c = mesh.i2[t];
        uint32_t ab = get_midpoint(a, b);
        uint32_t bc = get_midpoint(b, c);
        uint32_t ca = get_midpoint(c, a);
        push_tri(a, ab, ca);
        push_tri(ab, b, bc);
        push_tri(ca, bc, c);
        push_tri(ab, bc, ca);
    }

    mesh.i0 = std::move(n0);
    mesh.i1 = std::move(n1);
    mesh.i2 = std::move(n2);
    mesh.recompute_normals_and_bounds();
    return {true, "Subdivided to " + std::to_string(mesh.triangle_count()) + " triangles."};
}

void offset_mesh_normals(Mesh& mesh, float distance_mm) {
    if (mesh.empty() || std::fabs(distance_mm) < 1e-5f) return;
    if (mesh.vnx.size() != mesh.vertex_count()) {
        mesh.recompute_normals_and_bounds();
    }
    avx_offset_along_normals(mesh.vx.data(), mesh.vy.data(), mesh.vz.data(),
                             mesh.vnx.data(), mesh.vny.data(), mesh.vnz.data(),
                             mesh.vertex_count(), distance_mm);
    mesh.recompute_normals_and_bounds();
}

OpResult hollow_mesh(Mesh& mesh, float wall_thickness_mm) {
    if (mesh.empty()) return {false, "Empty mesh."};
    wall_thickness_mm = std::clamp(wall_thickness_mm, 0.3f, 50.0f);

    // Check 10 GB DDR3 RAM budget (doubles vertex and triangle count)
    uint64_t need = mesh.memory_bytes() * 2ULL + mesh.estimated_vbo_bytes() * 2ULL;
    if (!MemoryBudget::instance().can_allocate(need)) {
        return {false, "Hollowing exceeds 10 GB DDR3 RAM budget."};
    }

    if (mesh.vnx.size() != mesh.vertex_count()) {
        mesh.recompute_normals_and_bounds();
    }

    // Create inward-offset copy via AVX 1.0 and invert triangle winding so inner cavity faces inward
    Mesh inner = mesh;
    avx_offset_along_normals(inner.vx.data(), inner.vy.data(), inner.vz.data(),
                             inner.vnx.data(), inner.vny.data(), inner.vnz.data(),
                             inner.vertex_count(), -wall_thickness_mm);
    std::swap(inner.i1, inner.i2);

    const uint32_t base_v = static_cast<uint32_t>(mesh.vertex_count());
    const std::size_t inv = inner.vertex_count();
    const std::size_t itri = inner.triangle_count();
    mesh.reserve(base_v + inv, mesh.triangle_count() + itri);

    for (std::size_t i = 0; i < inv; ++i) {
        mesh.add_vertex(inner.vx[i], inner.vy[i], inner.vz[i]);
    }
    for (std::size_t t = 0; t < itri; ++t) {
        mesh.add_triangle(base_v + inner.i0[t], base_v + inner.i1[t], base_v + inner.i2[t]);
    }

    mesh.recompute_normals_and_bounds();
    return {true, "Hollowed shell with " + std::to_string(wall_thickness_mm) + " mm wall (" +
                  std::to_string(mesh.triangle_count()) + " tris)."};
}

void spherize_mesh(Mesh& mesh, float factor) {
    if (mesh.empty() || std::fabs(factor) < 1e-5f) return;
    factor = std::clamp(factor, -0.85f, 1.0f);

    AABB b = avx_compute_aabb(mesh.vx.data(), mesh.vy.data(), mesh.vz.data(), mesh.vertex_count());
    Vec3 c = b.center();
    const std::size_t nv = mesh.vertex_count();

    // Target radius = mean radial distance from centroid so overall object size stays intuitive
    double sum_r = 0.0;
    for (std::size_t i = 0; i < nv; ++i) {
        Vec3 d{mesh.vx[i] - c.x, mesh.vy[i] - c.y, mesh.vz[i] - c.z};
        sum_r += static_cast<double>(d.length());
    }
    float target_r = static_cast<float>(sum_r / std::max<std::size_t>(1, nv));
    if (target_r < 1e-5f) return;

    AlignedVector<float> tx(nv), ty(nv), tz(nv);
    for (std::size_t i = 0; i < nv; ++i) {
        Vec3 d{mesh.vx[i] - c.x, mesh.vy[i] - c.y, mesh.vz[i] - c.z};
        float len = d.length();
        if (len > 1e-6f) {
            Vec3 sp = c + d * (target_r / len);
            tx[i] = sp.x; ty[i] = sp.y; tz[i] = sp.z;
        } else {
            tx[i] = mesh.vx[i]; ty[i] = mesh.vy[i]; tz[i] = mesh.vz[i];
        }
    }

    // Blend current positions toward sphere target using 8-wide AVX lerp
    avx_lerp_vertices(mesh.vx.data(), mesh.vy.data(), mesh.vz.data(),
                      tx.data(), ty.data(), tz.data(), nv, factor);
    mesh.recompute_normals_and_bounds();
}

void bulge_pinch_mesh(Mesh& mesh, int axis, float strength) {
    if (mesh.empty() || std::fabs(strength) < 1e-5f) return;
    strength = std::clamp(strength, -0.85f, 2.5f);

    AABB b = avx_compute_aabb(mesh.vx.data(), mesh.vy.data(), mesh.vz.data(), mesh.vertex_count());
    Vec3 c = b.center();
    float mn = (axis == 0) ? b.min_pt.x : (axis == 1 ? b.min_pt.y : b.min_pt.z);
    float mx = (axis == 0) ? b.max_pt.x : (axis == 1 ? b.max_pt.y : b.max_pt.z);
    float span = mx - mn;
    if (span < 1e-6f) return;

    constexpr float kPi = 3.14159265358979323846f;
    const std::size_t nv = mesh.vertex_count();
    for (std::size_t i = 0; i < nv; ++i) {
        float coord = (axis == 0) ? mesh.vx[i] : (axis == 1 ? mesh.vy[i] : mesh.vz[i]);
        float t = std::clamp((coord - mn) / span, 0.0f, 1.0f);
        float bell = std::sin(t * kPi); // 0 at ends, 1 at midpoint
        float scale = std::max(0.08f, 1.0f + strength * bell);
        if (axis == 2) {
            mesh.vx[i] = c.x + (mesh.vx[i] - c.x) * scale;
            mesh.vy[i] = c.y + (mesh.vy[i] - c.y) * scale;
        } else if (axis == 1) {
            mesh.vx[i] = c.x + (mesh.vx[i] - c.x) * scale;
            mesh.vz[i] = c.z + (mesh.vz[i] - c.z) * scale;
        } else {
            mesh.vy[i] = c.y + (mesh.vy[i] - c.y) * scale;
            mesh.vz[i] = c.z + (mesh.vz[i] - c.z) * scale;
        }
    }
    mesh.recompute_normals_and_bounds();
}

void shear_mesh(Mesh& mesh, int axis, float shear_a, float shear_b) {
    if (mesh.empty() || (std::fabs(shear_a) < 1e-5f && std::fabs(shear_b) < 1e-5f)) return;

    AABB b = avx_compute_aabb(mesh.vx.data(), mesh.vy.data(), mesh.vz.data(), mesh.vertex_count());
    float base = (axis == 0) ? b.min_pt.x : (axis == 1 ? b.min_pt.y : b.min_pt.z);

    // Construct exact shear matrix and apply via 8-wide AVX transform
    Mat4 m = Mat4::identity();
    if (axis == 2) {
        m.m[8] = shear_a;   // X += shear_a * (Z - base)
        m.m[9] = shear_b;   // Y += shear_b * (Z - base)
        m.m[12] = -shear_a * base;
        m.m[13] = -shear_b * base;
    } else if (axis == 1) {
        m.m[4] = shear_a;   // X += shear_a * (Y - base)
        m.m[6] = shear_b;   // Z += shear_b * (Y - base)
        m.m[12] = -shear_a * base;
        m.m[14] = -shear_b * base;
    } else {
        m.m[1] = shear_a;   // Y += shear_a * (X - base)
        m.m[2] = shear_b;   // Z += shear_b * (X - base)
        m.m[13] = -shear_a * base;
        m.m[14] = -shear_b * base;
    }
    apply_transform_to_mesh(mesh, m);
}

namespace {
float hash3_unit(int x, int y, int z, uint32_t seed) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u ^
                 static_cast<uint32_t>(y) * 668265263u ^
                 static_cast<uint32_t>(z) * 2147483647u ^
                 (seed * 1597334677u);
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= (h >> 16);
    return (static_cast<float>(h & 0xFFFFu) / 32767.5f) - 1.0f; // [-1, 1]
}

float smooth_value_noise_3d(float x, float y, float z, uint32_t seed) {
    int ix = static_cast<int>(std::floor(x));
    int iy = static_cast<int>(std::floor(y));
    int iz = static_cast<int>(std::floor(z));
    float fx = x - static_cast<float>(ix);
    float fy = y - static_cast<float>(iy);
    float fz = z - static_cast<float>(iz);
    float ux = fx * fx * (3.0f - 2.0f * fx);
    float uy = fy * fy * (3.0f - 2.0f * fy);
    float uz = fz * fz * (3.0f - 2.0f * fz);

    auto lerp = [](float a, float b, float t) { return a + (b - a) * t; };
    float c000 = hash3_unit(ix,     iy,     iz,     seed);
    float c100 = hash3_unit(ix + 1, iy,     iz,     seed);
    float c010 = hash3_unit(ix,     iy + 1, iz,     seed);
    float c110 = hash3_unit(ix + 1, iy + 1, iz,     seed);
    float c001 = hash3_unit(ix,     iy,     iz + 1, seed);
    float c101 = hash3_unit(ix + 1, iy,     iz + 1, seed);
    float c011 = hash3_unit(ix,     iy + 1, iz + 1, seed);
    float c111 = hash3_unit(ix + 1, iy + 1, iz + 1, seed);

    float x00 = lerp(c000, c100, ux);
    float x10 = lerp(c010, c110, ux);
    float x01 = lerp(c001, c101, ux);
    float x11 = lerp(c011, c111, ux);
    return lerp(lerp(x00, x10, uy), lerp(x01, x11, uy), uz);
}
} // namespace

void displace_wave_noise_mesh(Mesh& mesh, float amplitude_mm, float frequency,
                              bool organic_noise, uint32_t seed)
{
    if (mesh.empty() || std::fabs(amplitude_mm) < 1e-5f) return;
    if (mesh.vnx.size() != mesh.vertex_count()) {
        mesh.recompute_normals_and_bounds();
    }

    const std::size_t nv = mesh.vertex_count();
    const float freq = std::max(0.01f, frequency);
    for (std::size_t i = 0; i < nv; ++i) {
        float px = mesh.vx[i], py = mesh.vy[i], pz = mesh.vz[i];
        float disp = 0.0f;
        if (organic_noise) {
            // 2-octave smooth 3D fBm value noise
            float n1 = smooth_value_noise_3d(px * freq, py * freq, pz * freq, seed);
            float n2 = smooth_value_noise_3d(px * freq * 2.0f, py * freq * 2.0f, pz * freq * 2.0f, seed + 17u);
            disp = amplitude_mm * (0.72f * n1 + 0.28f * n2);
        } else {
            // Radial + vertical harmonic fluting/ripple
            float ang = std::atan2(py, px);
            float lobes = std::max(3.0f, std::round(freq * 24.0f));
            disp = amplitude_mm * (0.65f * std::sin(ang * lobes) + 0.35f * std::cos(pz * freq * 2.0f));
        }
        mesh.vx[i] += mesh.vnx[i] * disp;
        mesh.vy[i] += mesh.vny[i] * disp;
        mesh.vz[i] += mesh.vnz[i] * disp;
    }
    mesh.recompute_normals_and_bounds();
}

OpResult radial_array_mesh(Mesh& mesh, int count, float radius_mm, int axis) {
    if (mesh.empty()) return {false, "Empty mesh."};
    count = std::clamp(count, 2, 64);

    uint64_t need = mesh.memory_bytes() * static_cast<uint64_t>(count) +
                    mesh.estimated_vbo_bytes() * static_cast<uint64_t>(count);
    if (!MemoryBudget::instance().can_allocate(need)) {
        return {false, "Radial array exceeds 10 GB DDR3 RAM budget."};
    }

    std::vector<const Mesh*> ptrs(static_cast<std::size_t>(count), &mesh);
    std::vector<Mat4> mats(static_cast<std::size_t>(count));
    constexpr float kTwoPi = 6.28318530717958647692f;

    for (int k = 0; k < count; ++k) {
        float ang = kTwoPi * static_cast<float>(k) / static_cast<float>(count);
        if (axis == 2) {
            mats[static_cast<std::size_t>(k)] = Mat4::rotation_z(ang) * Mat4::translation({radius_mm, 0.0f, 0.0f});
        } else if (axis == 1) {
            mats[static_cast<std::size_t>(k)] = Mat4::rotation_y(ang) * Mat4::translation({radius_mm, 0.0f, 0.0f});
        } else {
            mats[static_cast<std::size_t>(k)] = Mat4::rotation_x(ang) * Mat4::translation({0.0f, radius_mm, 0.0f});
        }
    }

    Mesh combined;
    OpResult r = merge_meshes(ptrs, mats, combined);
    if (!r.ok) return r;
    mesh = std::move(combined);
    return {true, "Created " + std::to_string(count) + "x radial array (" +
                  std::to_string(mesh.triangle_count()) + " tris)."};
}

OpResult planar_cut_mesh(Mesh& mesh, int axis, float plane_pos, bool keep_above, bool cap_cut) {
    if (mesh.empty()) return {false, "Empty mesh."};

    auto signed_dist = [&](const Vec3& p) -> float {
        float c = (axis == 0) ? p.x : (axis == 1 ? p.y : p.z);
        return keep_above ? (c - plane_pos) : (plane_pos - c);
    };

    Mesh out;
    out.reserve(mesh.vertex_count(), mesh.triangle_count());

    std::unordered_map<QuantKey, uint32_t, QuantKeyHash> vmap;
    auto add_w = [&](const Vec3& p) -> uint32_t {
        QuantKey k{
            static_cast<int64_t>(std::llround(p.x * 1e4)),
            static_cast<int64_t>(std::llround(p.y * 1e4)),
            static_cast<int64_t>(std::llround(p.z * 1e4))
        };
        auto it = vmap.find(k);
        if (it != vmap.end()) return it->second;
        uint32_t idx = out.add_vertex(p);
        vmap.emplace(k, idx);
        return idx;
    };

    std::vector<std::pair<uint32_t, uint32_t>> cut_segments;
    constexpr float kEps = 1e-5f;

    auto interp = [](const Vec3& a, const Vec3& b, float da, float db) -> Vec3 {
        float t = da / (da - db);
        return a + (b - a) * std::clamp(t, 0.0f, 1.0f);
    };

    for (std::size_t t = 0; t < mesh.triangle_count(); ++t) {
        Vec3 v[3] = {
            mesh.vertex(mesh.i0[t]),
            mesh.vertex(mesh.i1[t]),
            mesh.vertex(mesh.i2[t])
        };
        float d[3] = {signed_dist(v[0]), signed_dist(v[1]), signed_dist(v[2])};

        int inside[3], outside[3];
        int nin = 0, nout = 0;
        for (int k = 0; k < 3; ++k) {
            if (d[k] >= -kEps) inside[nin++] = k;
            else outside[nout++] = k;
        }

        if (nin == 0) continue;
        if (nin == 3) {
            uint32_t a = add_w(v[0]), b = add_w(v[1]), c = add_w(v[2]);
            if (a != b && b != c && c != a) out.add_triangle(a, b, c);
        } else if (nin == 1) {
            // Preserve cyclic order: i0 -> next -> next2
            int i0 = inside[0];
            int i1 = (i0 + 1) % 3;
            int i2 = (i0 + 2) % 3;
            Vec3 p01 = interp(v[i0], v[i1], d[i0], d[i1]);
            Vec3 p02 = interp(v[i0], v[i2], d[i0], d[i2]);
            uint32_t a = add_w(v[i0]), b = add_w(p01), c = add_w(p02);
            if (a != b && b != c && c != a) {
                out.add_triangle(a, b, c);
                if (b != c) cut_segments.emplace_back(b, c);
            }
        } else { // nin == 2, nout == 1
            int o = outside[0];
            int i1 = (o + 1) % 3;
            int i2 = (o + 2) % 3;
            Vec3 p1 = interp(v[o], v[i1], d[o], d[i1]);
            Vec3 p2 = interp(v[i2], v[o], d[i2], d[o]);
            uint32_t a = add_w(p1), b = add_w(v[i1]), c = add_w(v[i2]), dd = add_w(p2);
            if (a != b && b != c && c != a) out.add_triangle(a, b, c);
            if (a != c && c != dd && dd != a) out.add_triangle(a, c, dd);
            if (dd != a) cut_segments.emplace_back(dd, a);
        }
    }

    if (out.triangle_count() == 0) {
        return {false, "Cut plane removed the entire mesh."};
    }

    // Cap the cut plane using centroid fan across cut boundary segments (works cleanly for convex/star-shaped cross-sections)
    if (cap_cut && cut_segments.size() >= 3) {
        Vec3 centroid{0, 0, 0};
        for (const auto& seg : cut_segments) {
            centroid += out.vertex(seg.first);
        }
        centroid = centroid / static_cast<float>(cut_segments.size());
        if (axis == 0) centroid.x = plane_pos;
        else if (axis == 1) centroid.y = plane_pos;
        else centroid.z = plane_pos;

        uint32_t center_idx = add_w(centroid);
        // Plane outward normal points opposite to kept side
        Vec3 cap_n = (axis == 0) ? Vec3{keep_above ? -1.0f : 1.0f, 0, 0}
                   : (axis == 1) ? Vec3{0, keep_above ? -1.0f : 1.0f, 0}
                                 : Vec3{0, 0, keep_above ? -1.0f : 1.0f};

        for (const auto& [u, v] : cut_segments) {
            if (u == v || u == center_idx || v == center_idx) continue;
            Vec3 pu = out.vertex(u);
            Vec3 pv = out.vertex(v);
            Vec3 tri_n = (pv - centroid).cross(pu - centroid);
            if (tri_n.dot(cap_n) >= 0.0f) {
                out.add_triangle(center_idx, v, u);
            } else {
                out.add_triangle(center_idx, u, v);
            }
        }
    }

    out.recompute_normals_and_bounds();
    mesh = std::move(out);
    return {true, "Planar cut complete (" + std::to_string(mesh.triangle_count()) + " tris)."};
}

OpResult repair_mesh(Mesh& mesh, float weld_epsilon) {
    if (mesh.empty()) return {false, "Empty mesh."};

    const float inv_eps = 1.0f / std::max(1e-6f, weld_epsilon);
    std::unordered_map<QuantKey, uint32_t, QuantKeyHash> vmap;
    vmap.reserve(mesh.vertex_count());

    Mesh clean;
    clean.reserve(mesh.vertex_count(), mesh.triangle_count());

    auto weld = [&](float x, float y, float z) -> uint32_t {
        QuantKey k{
            static_cast<int64_t>(std::llround(static_cast<double>(x) * inv_eps)),
            static_cast<int64_t>(std::llround(static_cast<double>(y) * inv_eps)),
            static_cast<int64_t>(std::llround(static_cast<double>(z) * inv_eps))
        };
        auto it = vmap.find(k);
        if (it != vmap.end()) return it->second;
        uint32_t idx = clean.add_vertex(x, y, z);
        vmap.emplace(k, idx);
        return idx;
    };

    struct TriKey {
        uint32_t a, b, c;
        bool operator==(const TriKey& o) const noexcept { return a == o.a && b == o.b && c == o.c; }
    };
    struct TriKeyHash {
        std::size_t operator()(const TriKey& k) const noexcept {
            uint64_t h = static_cast<uint64_t>(k.a) * 73856093ULL ^
                         static_cast<uint64_t>(k.b) * 19349663ULL ^
                         static_cast<uint64_t>(k.c) * 83492791ULL;
            h ^= (h >> 33);
            h *= 0xff51afd7ed558ccdULL;
            return static_cast<std::size_t>(h ^ (h >> 33));
        }
    };
    struct TriEntry {
        uint32_t i0, i1, i2;
        int pos_count = 0;
        int neg_count = 0;
    };

    std::unordered_map<TriKey, TriEntry, TriKeyHash> tri_map;
    tri_map.reserve(mesh.triangle_count());
    std::vector<TriKey> tri_order;
    tri_order.reserve(mesh.triangle_count());

    std::size_t removed_degen = 0;
    for (std::size_t t = 0; t < mesh.triangle_count(); ++t) {
        uint32_t oa = mesh.i0[t], ob = mesh.i1[t], oc = mesh.i2[t];
        uint32_t a = weld(mesh.vx[oa], mesh.vy[oa], mesh.vz[oa]);
        uint32_t b = weld(mesh.vx[ob], mesh.vy[ob], mesh.vz[ob]);
        uint32_t c = weld(mesh.vx[oc], mesh.vy[oc], mesh.vz[oc]);
        if (a == b || b == c || c == a) {
            ++removed_degen;
            continue;
        }
        Vec3 v0 = clean.vertex(a), v1 = clean.vertex(b), v2 = clean.vertex(c);
        if ((v1 - v0).cross(v2 - v0).length_sq() < 1e-16f) {
            ++removed_degen;
            continue;
        }

        // Canonical sorted key + orientation parity (+1 even permutation, -1 odd permutation)
        uint32_t s[3] = {a, b, c};
        int parity = 1;
        if (s[0] > s[1]) { std::swap(s[0], s[1]); parity = -parity; }
        if (s[1] > s[2]) { std::swap(s[1], s[2]); parity = -parity; }
        if (s[0] > s[1]) { std::swap(s[0], s[1]); parity = -parity; }

        TriKey tk{s[0], s[1], s[2]};
        auto [it, inserted] = tri_map.emplace(tk, TriEntry{a, b, c, 0, 0});
        if (inserted) {
            tri_order.push_back(tk);
        }
        if (parity > 0) ++it->second.pos_count;
        else ++it->second.neg_count;
    }

    // Cancel opposite-winding coincident internal face pairs (e.g., abutting welded cylinder/box caps)
    // and deduplicate identical overlapping faces
    std::size_t removed_internal = 0;
    for (const TriKey& tk : tri_order) {
        const TriEntry& e = tri_map[tk];
        int net = e.pos_count - e.neg_count;
        if (net == 0) {
            removed_internal += static_cast<std::size_t>(e.pos_count + e.neg_count);
            continue;
        }
        // Emit 1 surviving face with the net surviving orientation
        if (net > 0) {
            clean.add_triangle(tk.a, tk.b, tk.c);
        } else {
            clean.add_triangle(tk.a, tk.c, tk.b);
        }
        int total_in = e.pos_count + e.neg_count;
        if (total_in > 1) {
            removed_internal += static_cast<std::size_t>(total_in - 1);
        }
    }

    // Compact away any vertices left unreferenced after degenerate/internal-cap removal
    {
        const std::size_t nv = clean.vertex_count();
        std::vector<uint32_t> remap(nv, UINT32_MAX);
        Mesh compacted;
        compacted.reserve(nv, clean.triangle_count());
        for (std::size_t t = 0; t < clean.triangle_count(); ++t) {
            uint32_t idx[3] = {clean.i0[t], clean.i1[t], clean.i2[t]};
            for (int k = 0; k < 3; ++k) {
                if (remap[idx[k]] == UINT32_MAX) {
                    remap[idx[k]] = compacted.add_vertex(clean.vx[idx[k]], clean.vy[idx[k]], clean.vz[idx[k]]);
                }
                idx[k] = remap[idx[k]];
            }
            compacted.add_triangle(idx[0], idx[1], idx[2]);
        }
        clean = std::move(compacted);
    }

    clean.recompute_normals_and_bounds();
    auto diag = clean.compute_diagnostics();
    bool flipped = false;
    if (diag.open_boundary_edges == 0 && diag.inverted_winding) {
        std::swap(clean.i1, clean.i2);
        clean.recompute_normals_and_bounds();
        flipped = true;
    }

    std::size_t verts_before = mesh.vertex_count();
    mesh = std::move(clean);

    std::string msg = "Repaired: " + std::to_string(verts_before) + " -> " +
                      std::to_string(mesh.vertex_count()) + " verts, removed " +
                      std::to_string(removed_degen) + " degenerate & " +
                      std::to_string(removed_internal) + " duplicate/internal tris";
    if (flipped) msg += ", fixed inverted winding";
    return {true, msg};
}

OpResult merge_meshes(const std::vector<const Mesh*>& meshes,
                      const std::vector<Mat4>& transforms,
                      Mesh& out_merged)
{
    if (meshes.size() != transforms.size() || meshes.empty()) {
        return {false, "No meshes to merge."};
    }

    std::size_t total_v = 0, total_t = 0;
    for (const Mesh* m : meshes) {
        if (!m) continue;
        total_v += m->vertex_count();
        total_t += m->triangle_count();
    }

    uint64_t est = static_cast<uint64_t>(total_v) * 24ULL + static_cast<uint64_t>(total_t) * 96ULL;
    if (!MemoryBudget::instance().can_allocate(est)) {
        return {false, "Merge exceeds 10 GB DDR3 RAM budget."};
    }

    out_merged.clear();
    out_merged.reserve(total_v, total_t);

    for (std::size_t idx = 0; idx < meshes.size(); ++idx) {
        const Mesh* m = meshes[idx];
        if (!m || m->empty()) continue;

        const std::size_t nv = m->vertex_count();
        const uint32_t base_v = static_cast<uint32_t>(out_merged.vertex_count());

        AlignedVector<float> tx(nv), ty(nv), tz(nv);
        avx_transform_points_copy(m->vx.data(), m->vy.data(), m->vz.data(),
                                  tx.data(), ty.data(), tz.data(), nv, transforms[idx]);
        for (std::size_t i = 0; i < nv; ++i) {
            out_merged.add_vertex(tx[i], ty[i], tz[i]);
        }

        bool flip = (transforms[idx].determinant_3x3() < 0.0f);
        for (std::size_t t = 0; t < m->triangle_count(); ++t) {
            uint32_t a = base_v + m->i0[t];
            uint32_t b = base_v + (flip ? m->i2[t] : m->i1[t]);
            uint32_t c = base_v + (flip ? m->i1[t] : m->i2[t]);
            out_merged.add_triangle(a, b, c);
        }
    }

    out_merged.recompute_normals_and_bounds();
    return {true, "Merged into " + std::to_string(out_merged.triangle_count()) + " triangles."};
}

} // namespace sandyr6
