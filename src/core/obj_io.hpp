#pragma once

#include "core/avx_math.hpp"
#include "core/mesh.hpp"
#include "core/stl_io.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace sandyr6 {

struct ObjImportOptions {
    bool split_objects = true;        // Split Blender 'o'/'g' groups into separate editable meshes
    bool convert_y_up_to_z_up = false; // Rotate +90 deg around X (Blender Y-up export -> Z-up STL)
    float scale_factor = 1.0f;        // 1.0=mm, 10.0=cm, 25.4=inch, 1000.0=meters
    bool weld_vertices = true;        // Weld duplicate vertices per component
    float weld_epsilon = 1e-5f;
};

struct ObjComponent {
    std::string name;
    Mesh mesh;
};

struct ObjIoResult {
    bool ok = false;
    std::string error;
    std::size_t source_vertices = 0;
    std::size_t source_faces = 0;
    std::size_t output_triangles = 0;
    std::size_t component_count = 0;
};

// Loads a Blender-compatible Wavefront .obj file (triangles, quads, n-gons, negative indices, o/g groups)
ObjIoResult load_obj_file(const std::string& path,
                          std::vector<ObjComponent>& out_components,
                          const ObjImportOptions& options = {});

// Exports one or more named meshes (with transforms) to a Blender-compatible .obj file
ObjIoResult save_obj_file(const std::string& path,
                          const std::vector<std::string>& names,
                          const std::vector<const Mesh*>& meshes,
                          const std::vector<Mat4>& transforms,
                          bool convert_z_up_to_y_up = false);

// Direct one-step Blender .obj -> Binary/ASCII .stl conversion (merges all components cleanly)
StlIoResult convert_obj_to_stl(const std::string& obj_path,
                               const std::string& stl_path,
                               StlFormat stl_format = StlFormat::Binary,
                               const ObjImportOptions& options = {});

} // namespace sandyr6
