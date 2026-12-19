#pragma once

#include "core/mesh.hpp"

#include <string>

namespace sandyr6 {

enum class StlFormat {
    Binary,
    Ascii
};

struct StlIoResult {
    bool ok = false;
    std::string error;
    StlFormat detected_format = StlFormat::Binary;
    std::size_t raw_triangles = 0;
    std::size_t welded_vertices = 0;
};

// Loads binary or ASCII STL (auto-detected), enforces RAM budget, and welds shared vertices
StlIoResult load_stl_file(const std::string& path, Mesh& out_mesh, bool weld_vertices = true, float weld_epsilon = 1e-5f);

// Saves mesh (with optional world transform applied via AVX) to Binary or ASCII STL
StlIoResult save_stl_file(const std::string& path, const Mesh& mesh, StlFormat format,
                          const Mat4* transform = nullptr, const std::string& solid_name = "sandyr6_model");

} // namespace sandyr6
