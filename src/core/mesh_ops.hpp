#pragma once

#include "core/mesh.hpp"

#include <string>
#include <vector>

namespace sandyr6 {

struct OpResult {
    bool ok = true;
    std::string message;
};

// Bake a 4x4 transform into mesh vertices via AVX 1.0 (handles negative scale winding flip)
void apply_transform_to_mesh(Mesh& mesh, const Mat4& mat);

// Center mesh XY on origin and place bottom at Z=0
void center_and_drop_to_plate(Mesh& mesh);

// Mirror across axis (0=X, 1=Y, 2=Z) preserving outward normals
void mirror_mesh(Mesh& mesh, int axis);

// Flip all face windings
void flip_normals(Mesh& mesh);

// AVX linear taper along axis (0=X, 1=Y, 2=Z), factor e.g. -0.5..+1.0
void taper_mesh(Mesh& mesh, int axis, float factor);

// Twist around axis (0=X, 1=Y, 2=Z) by total_angle_deg from min to max
void twist_mesh(Mesh& mesh, int axis, float total_angle_deg);

// Bend along axis (0=X, 1=Y, 2=Z) by bend_angle_deg
void bend_mesh(Mesh& mesh, int axis, float bend_angle_deg);

// Laplacian smoothing with AVX lerp blend
void laplacian_smooth(Mesh& mesh, int iterations = 2, float lambda = 0.35f);

// 1-to-4 midpoint subdivision (checks 10 GB DDR3 memory budget before allocating)
OpResult subdivide_midpoint(Mesh& mesh);

// AVX vertex offset along smooth normals (inflate/deflate in mm)
void offset_mesh_normals(Mesh& mesh, float distance_mm);

// Hollows a solid mesh into a resin-printable shell with `wall_thickness_mm` (outer + inverted inner wall)
OpResult hollow_mesh(Mesh& mesh, float wall_thickness_mm = 2.0f);

// Morphs vertices smoothly toward/away from a sphere around the mesh centroid (factor in [-0.8, 1.0])
void spherize_mesh(Mesh& mesh, float factor = 0.65f);

// Sinusoidal bell-curve radial bulge (>0) or waist pinch (<0) along axis (0=X, 1=Y, 2=Z)
void bulge_pinch_mesh(Mesh& mesh, int axis, float strength = 0.35f);

// Linear shear/skew along axis (0=X, 1=Y, 2=Z) displacing the two orthogonal axes
void shear_mesh(Mesh& mesh, int axis, float shear_a = 0.35f, float shear_b = 0.0f);

// Displaces vertices along smooth normals using deterministic 3D sine wave or organic value noise
void displace_wave_noise_mesh(Mesh& mesh, float amplitude_mm = 1.5f, float frequency = 0.35f,
                              bool organic_noise = false, uint32_t seed = 42);

// Clones a mesh radially `count` times around `axis` (0=X,1=Y,2=Z) offset by `radius_mm`
OpResult radial_array_mesh(Mesh& mesh, int count = 6, float radius_mm = 15.0f, int axis = 2);

// Planar slice/cut along axis (0=X, 1=Y, 2=Z) at plane_pos; keeps >= plane_pos if keep_above
OpResult planar_cut_mesh(Mesh& mesh, int axis, float plane_pos, bool keep_above = true, bool cap_cut = true);

// Repair: weld duplicate vertices, snap seam cracks, split T-junctions & fix winding.
// Hole capping is OFF by default so carved holes/cutouts are never accidentally sealed; pass cap_holes=true to fill open loops.
OpResult repair_mesh(Mesh& mesh, float weld_epsilon = 1e-4f, bool cap_holes = false);

// Combine multiple meshes (with their world transforms) into a single mesh
OpResult merge_meshes(const std::vector<const Mesh*>& meshes,
                      const std::vector<Mat4>& transforms,
                      Mesh& out_merged);

} // namespace sandyr6
