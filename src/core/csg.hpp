#pragma once

#include "core/mesh.hpp"
#include "core/mesh_ops.hpp"

namespace sandyr6 {

enum class CsgOp {
    Union,
    Subtract,
    Intersect
};

// Performs CSG Boolean operation between mesh A (transformed by mat_a) and mesh B (transformed by mat_b).
// Output mesh is returned in world coordinates (identity transform).
OpResult csg_boolean(const Mesh& a, const Mat4& mat_a,
                     const Mesh& b, const Mat4& mat_b,
                     CsgOp op, Mesh& out_mesh);

} // namespace sandyr6
