#pragma once

#include "core/avx_math.hpp"
#include "core/scene.hpp"
#include "core/uv_sim.hpp"

#include <QOpenGLFunctions_3_3_Core>
#include <QOpenGLShaderProgram>
#include <QOpenGLWidget>

#include <memory>
#include <unordered_map>

namespace sandyr6 {

enum class ShadingMode {
    SolidFlat,
    SolidSmooth,
    WireframeOverlay,
    Wireframe,
    XRay,
    Normals
};

enum class ToolMode {
    Select,
    Move,
    Rotate,
    Scale,
    AddSupport,
    DeleteSupport
};

enum class CameraPreset {
    Isometric,
    Front,
    Right,
    Top,
    Back,
    Left
};

enum class BuildPlatePreset {
    HalotR6,    // 82.62 x 130.56 x 160 mm (1620 x 2560 px)
    Generic220  // 220 x 220 mm
};

class ViewportWidget : public QOpenGLWidget, protected QOpenGLFunctions_3_3_Core {
    Q_OBJECT

public:
    explicit ViewportWidget(Scene* scene, QWidget* parent = nullptr);
    ~ViewportWidget() override;

    void set_shading_mode(ShadingMode mode);
    ShadingMode shading_mode() const { return shading_mode_; }

    void set_tool_mode(ToolMode mode);
    ToolMode tool_mode() const { return tool_mode_; }

    void set_orthographic(bool ortho);
    bool is_orthographic() const { return orthographic_; }

    void set_show_grid(bool show) { show_grid_ = show; update(); }
    bool show_grid() const { return show_grid_; }

    void set_build_plate(BuildPlatePreset plate);
    BuildPlatePreset build_plate() const { return build_plate_; }

    void set_overhang_highlight(bool enabled, float overhang_angle_deg = 45.0f);
    bool overhang_highlight() const { return overhang_highlight_; }

    void set_uv_sim_overlay(bool enabled, const UvLightSimResult& result);
    void set_uv_sim_visible(bool enabled);
    bool uv_sim_visible() const { return uv_overlay_enabled_; }

    void set_preview_support_settings(const SupportSettings& settings) {
        preview_sup_settings_ = settings;
    }

    void set_snap_to_grid(bool snap, float step_mm = 1.0f) {
        snap_to_grid_ = snap;
        snap_step_mm_ = step_mm;
    }
    bool snap_to_grid() const { return snap_to_grid_; }

    void set_camera_preset(CameraPreset preset);
    void frame_selected();
    void frame_all();

    void invalidate_gpu_caches();
    QString gl_renderer_info() const { return gl_renderer_info_; }

signals:
    void selection_changed();
    void transform_changed();
    void scene_mutated();
    void status_message(const QString& msg);
    void support_add_requested(quint64 object_id, const Vec3& hit_pos, const Vec3& hit_normal);
    void support_delete_requested(quint64 model_id, quint64 pin_id);

protected:
    void initializeGL() override;
    void resizeGL(int w, int h) override;
    void paintGL() override;

    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    struct MeshGpuBuffer {
        GLuint vao = 0;
        GLuint vbo = 0;
        GLsizei vertex_count = 0;
        uint64_t revision = 0;
        bool flat_normals = true;
    };

    struct LineGpuBuffer {
        GLuint vao = 0;
        GLuint vbo = 0;
        GLsizei vertex_count = 0;
    };

    void setup_shaders();
    void setup_grid_geometry();
    void ensure_mesh_uploaded(const SceneObject& obj, bool flat);
    void prune_unused_gpu_buffers();
    void draw_grid_and_axes(const Mat4& vp);
    void draw_gizmo(const Mat4& vp);
    void draw_support_overlay(const Mat4& vp);
    void draw_uv_light_gizmo(const Mat4& vp);
    void ensure_uv_heatmap_uploaded(const SceneObject& obj);
    void draw_bbox_highlight(const Mat4& vp, const AABB& box, const Vec3& color);

    Vec3 camera_eye() const;
    Mat4 view_matrix() const;
    Mat4 proj_matrix() const;
    Ray screen_to_ray(const QPointF& pos) const;
    int hit_test_gizmo(const QPointF& pos) const;
    bool gizmo_origin(Vec3& out_origin) const;
    QPointF world_to_screen(const Vec3& p, bool* visible = nullptr) const;
    float gizmo_world_length() const;

    Scene* scene_ = nullptr;
    ShadingMode shading_mode_ = ShadingMode::SolidFlat;
    ToolMode tool_mode_ = ToolMode::Move;
    bool orthographic_ = false;
    bool show_grid_ = true;
    BuildPlatePreset build_plate_ = BuildPlatePreset::HalotR6;
    bool overhang_highlight_ = false;
    float overhang_angle_deg_ = 45.0f;
    bool snap_to_grid_ = false;
    float snap_step_mm_ = 1.0f;

    // Live manual support hover preview state (routed via actual support engine)
    SupportSettings preview_sup_settings_ = SupportSettings::from_preset(SupportPreset::Medium);
    bool sup_hover_valid_ = false;
    bool sup_hover_routed_ = false;
    uint64_t sup_hover_obj_id_ = 0;
    Vec3 sup_hover_pos_{};
    Vec3 sup_hover_normal_{0.0f, 0.0f, -1.0f};
    SupportPin sup_hover_pin_{};
    uint64_t sup_del_model_id_ = 0;
    int sup_del_pin_idx_ = -1;

    // Orbit camera state (Z-up, mm units)
    Vec3 target_{0.0f, 0.0f, 15.0f};
    float distance_ = 140.0f;
    float yaw_deg_ = -42.0f;
    float pitch_deg_ = 28.0f;

    // Mouse interaction state
    enum class DragKind { None, Orbit, Pan, Gizmo, BoxSelect };
    DragKind drag_kind_ = DragKind::None;
    QPointF last_mouse_;
    QPointF box_start_;
    QPointF box_end_;
    bool box_additive_ = false;
    bool box_dragged_ = false;
    int hovered_axis_ = -1; // -1 none, 0=X, 1=Y, 2=Z
    int active_axis_ = -1;

    struct DragStartItem {
        uint64_t id = 0;
        Vec3 pos;
        Vec3 rot;
        Vec3 scale;
    };
    std::vector<DragStartItem> drag_items_;
    Vec3 drag_pivot_{0.0f, 0.0f, 0.0f};
    float drag_start_param_ = 0.0f;

    // OpenGL 3.3 Core resources
    std::unique_ptr<QOpenGLShaderProgram> mesh_shader_;
    std::unique_ptr<QOpenGLShaderProgram> uv_mesh_shader_;
    std::unique_ptr<QOpenGLShaderProgram> line_shader_;
    LineGpuBuffer grid_buf_;
    LineGpuBuffer dyn_line_buf_;
    LineGpuBuffer uv_heat_buf_;
    bool uv_overlay_enabled_ = false;
    bool uv_heat_dirty_ = false;
    UvLightSimResult uv_sim_{};
    std::unordered_map<uint64_t, MeshGpuBuffer> gpu_meshes_;
    bool gl_ready_ = false;
    QString gl_renderer_info_;
};

} // namespace sandyr6
