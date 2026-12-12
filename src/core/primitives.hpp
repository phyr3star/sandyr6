#pragma once

#include "core/mesh.hpp"

namespace sandyr6 {

// All dimensions are in millimeters (mm), Z-up coordinate system (standard for 3D printing/STL).
// All generated primitives are watertight, manifold, and have outward CCW normals.

Mesh make_box(float width = 30.0f, float depth = 30.0f, float height = 30.0f,
              int segs_x = 1, int segs_y = 1, int segs_z = 1);

Mesh make_cylinder(float radius = 15.0f, float height = 30.0f, int segments = 36);

Mesh make_cone(float bottom_radius = 15.0f, float top_radius = 0.0f,
               float height = 30.0f, int segments = 36);

Mesh make_sphere(float radius = 15.0f, int rings = 20, int sectors = 36);

Mesh make_torus(float major_radius = 18.0f, float minor_radius = 6.0f,
                int major_segments = 36, int minor_segments = 20);

Mesh make_tube(float outer_radius = 16.0f, float inner_radius = 10.0f,
               float height = 25.0f, int segments = 36);

Mesh make_plate(float width = 60.0f, float depth = 60.0f, float thickness = 3.0f,
                int segs_x = 4, int segs_y = 4);

} // namespace sandyr6
