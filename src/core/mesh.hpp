#pragma once

#include "core/avx_math.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

namespace sandyr6 {

struct MeshDiagnostics {
    std::size_t vertex_count = 0;
    std::size_t triangle_count = 0;
    AABB bounds;
    double surface_area_mm2 = 0.0;
    double signed_volume_mm3 = 0.0;
    double volume_cm3 = 0.0;
    double estimated_pla_grams = 0.0; // PLA density ~1.24 g/cm^3 at 100% solid
    std::size_t degenerate_triangles = 0;
    std::size_t open_boundary_edges = 0;
    std::size_t non_manifold_edges = 0;
    bool is_watertight = false;
    bool is_manifold = false;
    bool inverted_winding = false;
};

// 32-byte aligned Structure-of-Arrays (SoA) indexed triangle mesh for AVX 1.0 processing
struct Mesh {
    AlignedVector<float> vx, vy, vz;
    AlignedVector<float> vnx, vny, vnz; // Smooth vertex normals
    AlignedVector<uint32_t> i0, i1, i2; // Triangle indices
    AlignedVector<float> fnx, fny, fnz; // Per-face unit normals

    AABB local_bounds;
    AvxMeshMetrics last_metrics;
    // Globally monotonic revision ID (never collides across move-assignments, support rebuilds, or Undo/Redo)
    uint64_t revision = next_revision();

    static uint64_t next_revision() noexcept {
        static std::atomic<uint64_t> g_mesh_revision{1};
        return g_mesh_revision.fetch_add(1, std::memory_order_relaxed);
    }

    std::size_t vertex_count() const { return vx.size(); }
    std::size_t triangle_count() const { return i0.size(); }
    bool empty() const { return i0.empty() || vx.empty(); }

    void clear();
    void reserve(std::size_t verts, std::size_t tris);
    uint32_t add_vertex(float x, float y, float z);
    uint32_t add_vertex(const Vec3& p) { return add_vertex(p.x, p.y, p.z); }
    void add_triangle(uint32_t a, uint32_t b, uint32_t c);

    Vec3 vertex(std::size_t idx) const { return {vx[idx], vy[idx], vz[idx]}; }
    void set_vertex(std::size_t idx, const Vec3& p) { vx[idx] = p.x; vy[idx] = p.y; vz[idx] = p.z; }

    // Recomputes AABB, AVX face normals, smooth vertex normals, surface area & volume
    void recompute_normals_and_bounds();

    // Full watertight / manifold / 3D print check
    MeshDiagnostics compute_diagnostics() const;

    // Exact RAM footprint in bytes
    uint64_t memory_bytes() const;

    // Estimated OpenGL interleaved VBO size (3 verts/tri * 6 floats * 4 bytes for flat/smooth)
    uint64_t estimated_vbo_bytes() const;

    void mark_dirty() { revision = next_revision(); }
};

} // namespace sandyr6
