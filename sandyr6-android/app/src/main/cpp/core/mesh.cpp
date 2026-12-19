#include "core/mesh.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace sandyr6 {

void Mesh::clear() {
    vx.clear(); vy.clear(); vz.clear();
    vnx.clear(); vny.clear(); vnz.clear();
    i0.clear(); i1.clear(); i2.clear();
    fnx.clear(); fny.clear(); fnz.clear();
    local_bounds = AABB{};
    last_metrics = AvxMeshMetrics{};
    mark_dirty();
}

void Mesh::reserve(std::size_t verts, std::size_t tris) {
    vx.reserve(verts); vy.reserve(verts); vz.reserve(verts);
    vnx.reserve(verts); vny.reserve(verts); vnz.reserve(verts);
    i0.reserve(tris); i1.reserve(tris); i2.reserve(tris);
    fnx.reserve(tris); fny.reserve(tris); fnz.reserve(tris);
}

uint32_t Mesh::add_vertex(float x, float y, float z) {
    uint32_t idx = static_cast<uint32_t>(vx.size());
    vx.push_back(x);
    vy.push_back(y);
    vz.push_back(z);
    return idx;
}

void Mesh::add_triangle(uint32_t a, uint32_t b, uint32_t c) {
    i0.push_back(a);
    i1.push_back(b);
    i2.push_back(c);
}

void Mesh::recompute_normals_and_bounds() {
    const std::size_t nv = vertex_count();
    const std::size_t nt = triangle_count();

    local_bounds = avx_compute_aabb(vx.data(), vy.data(), vz.data(), nv);

    fnx.resize(nt);
    fny.resize(nt);
    fnz.resize(nt);

    last_metrics = avx_compute_face_normals_and_metrics(
        vx.data(), vy.data(), vz.data(),
        i0.data(), i1.data(), i2.data(),
        nt,
        fnx.data(), fny.data(), fnz.data());

    // Accumulate area-weighted smooth vertex normals
    vnx.assign(nv, 0.0f);
    vny.assign(nv, 0.0f);
    vnz.assign(nv, 0.0f);

    for (std::size_t t = 0; t < nt; ++t) {
        uint32_t a = i0[t], b = i1[t], c = i2[t];
        Vec3 v0{vx[a], vy[a], vz[a]};
        Vec3 v1{vx[b], vy[b], vz[b]};
        Vec3 v2{vx[c], vy[c], vz[c]};
        Vec3 area_n = (v1 - v0).cross(v2 - v0); // Magnitude = 2 * area
        vnx[a] += area_n.x; vny[a] += area_n.y; vnz[a] += area_n.z;
        vnx[b] += area_n.x; vny[b] += area_n.y; vnz[b] += area_n.z;
        vnx[c] += area_n.x; vny[c] += area_n.y; vnz[c] += area_n.z;
    }

    for (std::size_t i = 0; i < nv; ++i) {
        float lx = vnx[i], ly = vny[i], lz = vnz[i];
        float len_sq = lx * lx + ly * ly + lz * lz;
        if (len_sq > 1e-20f) {
            float inv = 1.0f / std::sqrt(len_sq);
            vnx[i] = lx * inv;
            vny[i] = ly * inv;
            vnz[i] = lz * inv;
        } else {
            vnx[i] = 0.0f; vny[i] = 0.0f; vnz[i] = 1.0f;
        }
    }

    mark_dirty();
}

MeshDiagnostics Mesh::compute_diagnostics() const {
    MeshDiagnostics d;
    d.vertex_count = vertex_count();
    d.triangle_count = triangle_count();
    d.bounds = local_bounds;
    d.surface_area_mm2 = last_metrics.surface_area_mm2;
    d.signed_volume_mm3 = last_metrics.signed_volume_mm3;
    d.volume_cm3 = std::fabs(last_metrics.signed_volume_mm3) / 1000.0;
    d.estimated_pla_grams = d.volume_cm3 * 1.24;
    d.degenerate_triangles = last_metrics.degenerate_triangles;
    d.inverted_winding = (last_metrics.signed_volume_mm3 < -1e-4);

    // Undirected edge counting for manifold & watertight check
    std::unordered_map<uint64_t, uint32_t> edge_counts;
    edge_counts.reserve(triangle_count() * 2);

    auto pack_edge = [](uint32_t u, uint32_t v) -> uint64_t {
        if (u > v) std::swap(u, v);
        return (static_cast<uint64_t>(u) << 32) | static_cast<uint64_t>(v);
    };

    for (std::size_t t = 0; t < triangle_count(); ++t) {
        uint32_t a = i0[t], b = i1[t], c = i2[t];
        if (a == b || b == c || c == a) continue;
        ++edge_counts[pack_edge(a, b)];
        ++edge_counts[pack_edge(b, c)];
        ++edge_counts[pack_edge(c, a)];
    }

    for (const auto& [edge, count] : edge_counts) {
        if (count == 1) {
            ++d.open_boundary_edges;
        } else if (count > 2) {
            ++d.non_manifold_edges;
        }
    }

    d.is_manifold = (d.non_manifold_edges == 0 && d.triangle_count > 0);
    d.is_watertight = (d.is_manifold && d.open_boundary_edges == 0 && d.degenerate_triangles == 0);
    return d;
}

uint64_t Mesh::memory_bytes() const {
    uint64_t v_bytes = (vx.capacity() + vy.capacity() + vz.capacity() +
                        vnx.capacity() + vny.capacity() + vnz.capacity()) * sizeof(float);
    uint64_t i_bytes = (i0.capacity() + i1.capacity() + i2.capacity()) * sizeof(uint32_t);
    uint64_t f_bytes = (fnx.capacity() + fny.capacity() + fnz.capacity()) * sizeof(float);
    return v_bytes + i_bytes + f_bytes;
}

uint64_t Mesh::estimated_vbo_bytes() const {
    // 3 vertices per triangle * 6 floats (pos + normal) * 4 bytes = 72 bytes/tri
    return static_cast<uint64_t>(triangle_count()) * 72ULL;
}

} // namespace sandyr6
