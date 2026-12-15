@@ -0,0 +1,157 @@
// Module: CSG Boolean Engine (Union, Difference, Intersect)
+#include "core/csg.hpp"
+#include "core/csg_bsp.hpp"
+#include "core/memory_budget.hpp"

#include <cmath>
#include <cstdint>
#include <unordered_map>

namespace sandyr6 {
using namespace csg_detail;

namespace {
std::vector<Poly> mesh_to_polys(const Mesh& m) {
    const std::size_t nv = m.vertex_count();
    AlignedVector<float> tx(nv), ty(nv), tz(nv);
    avx_transform_points_copy(m.vx.data(), m.vy.data(), m.vz.data(),
                              tx.data(), ty.data(), tz.data(), nv, identity());

    bool flip = (m.determinant_3x3() < 0.0f);
    std::vector<Poly> polys;
    polys.reserve(m.tr