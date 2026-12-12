#pragma once

// Native Android OpenGL ES 3.0 / 3.2 Viewport Renderer (ARM Mali-G615 MC2 tuned)
// Completely detached from Qt and Wayland.

#include "core/neon_math.hpp"
#include "core/scene.hpp"
#include "core/uv_sim.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>

namespace sandyr6::android_gfx {

enum class ShadingMode : int {
    SolidFlat = 0,
    SolidSmooth = 1,
    XRay = 2,
    Normals = 3
};

class Gles3Viewport {
public:
    explicit Gles3Viewport(Scene* scene);
    ~Gles3Viewport();

    void on_surface_created();
    void on_surface_changed(int width, int height);
    void on_draw_frame();
    void release_gl_resources();

    // Touch camera & interaction gestures
    void orbit(float dx_px, float dy_px);
    void pan(float dx_px, float dy_px);
    void zoom(float scale_factor);
    void frame_all();

    // NEON-accelerated tap picking & manual support placement
    uint64_t tap_select(float x_px, float y_px, bool set_secondary = false);
    bool tap_add_support(float x_px, float y_px, const SupportSettings& cfg);
    bool tap_delete_support(float x_px, float y_px, const SupportSettings& cfg);

    void set_shading_mode(ShadingMode m) { shading_mode_ = m; }
    void set_camera_preset(int preset) {
        switch (preset) {
        case 1: yaw_deg_ = -90.0f; pitch_deg_ = 0.0f;  break; // Front
        case 2: yaw_deg_ = 0.0f;   pitch_deg_ = 0.0f;  break; // Right
        case 3: yaw_deg_ = -90.0f; pitch_deg_ = 88.0f; break; // Top
        default: yaw_deg_ = -42.0f; pitch_deg_ = 28.0f; break; // Isometric
        }
    }
    void set_overhang_highlight(bool enabled, float angle_deg = 45.0f) {
        overhang_highlight_ = enabled;
        overhang_angle_deg_ = angle_deg;
    }

    void set_uv_sim_overlay(bool enabled, const UvLightSimResult& result) {
        uv_overlay_enabled_ = enabled;
        uv_sim_ = result;
        uv_heat_dirty_ = true;
    }
    void set_uv_sim_visible(bool enabled) {
        uv_overlay_enabled_ = enabled;
    }

    std::string gpu_info() const { return gpu_info_; }

private:
    struct MeshGpuBuffer {
        uint32_t vao = 0;
        uint32_t vbo = 0;
        int32_t vertex_count = 0;
        uint64_t revision = 0;
        bool flat_normals = true;
    };

    void setup_shaders();
    void setup_grid();
    void ensure_mesh_uploaded(const SceneObject& obj, bool flat);
    void ensure_uv_heatmap_uploaded(const SceneObject& obj);
    void draw_uv_light_gizmo(const Mat4& vp);
    void prune_unused_buffers();

    Vec3 camera_eye() const;
    Mat4 view_matrix() const;
    Mat4 proj_matrix() const;
    Ray screen_to_ray(float x_px, float y_px) const;

    Scene* scene_ = nullptr;
    int width_ = 1080;
    int height_ = 2392;

    Vec3 target_{0.0f, 0.0f, 15.0f};
    float distance_ = 130.0f;
    float yaw_deg_ = -42.0f;
    float pitch_deg_ = 28.0f;

    ShadingMode shading_mode_ = ShadingMode::SolidFlat;
    bool overhang_highlight_ = false;
    float overhang_angle_deg_ = 45.0f;

    uint32_t mesh_prog_ = 0;
    uint32_t uv_mesh_prog_ = 0;
    uint32_t line_prog_ = 0;
    uint32_t grid_vao_ = 0;
    uint32_t grid_vbo_ = 0;
    int32_t grid_vert_count_ = 0;
    uint32_t uv_heat_vao_ = 0;
    uint32_t uv_heat_vbo_ = 0;
    int32_t uv_heat_vert_count_ = 0;
    uint32_t uv_line_vao_ = 0;
    uint32_t uv_line_vbo_ = 0;
    bool uv_overlay_enabled_ = false;
    bool uv_heat_dirty_ = false;
    UvLightSimResult uv_sim_{};
    std::unordered_map<uint64_t, MeshGpuBuffer> gpu_meshes_;
    std::string gpu_info_ = "ARM Mali-G615 MC2 (OpenGL ES 3.2)";
};

} // namespace sandyr6::android_gfx
