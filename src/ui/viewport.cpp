#include "ui/viewport.hpp"
#include "core/memory_budget.hpp"

#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <unordered_set>
#include <vector>

namespace sandyr6 {

namespace {
constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

const char* kMeshVertSrc = R"GLSL(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;

uniform mat4 uMVP;
uniform mat4 uModel;
uniform mat3 uNormalMat;

out vec3 vWorldPos;
out vec3 vNormal;

void main() {
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorldPos = wp.xyz;
    vNormal = normalize(uNormalMat * aNormal);
    gl_Position = uMVP * vec4(aPos, 1.0);
}
)GLSL";

const char* kMeshFragSrc = R"GLSL(
#version 330 core
in vec3 vWorldPos;
in vec3 vNormal;

uniform vec3 uColor;
uniform vec3 uCamPos;
uniform int uMode;       // 0=Solid, 1=WireColor, 2=XRay, 3=Normals
uniform float uSelected; // 0.0=none, 1.0=primary, 0.5=secondary
uniform float uOverhangCos; // > -1.5 enables Chitubox red overhang highlight when N.z < uOverhangCos

out vec4 FragColor;

void main() {
    if (uMode == 1) {
        FragColor = vec4(uColor, 1.0);
        return;
    }

    vec3 N = normalize(vNormal);
    bool back = !gl_FrontFacing;
    if (back) N = -N;

    if (uMode == 3) {
        // Normal diagnostic view: backfaces flash red-orange to expose inverted triangles
        if (back) {
            FragColor = vec4(0.95, 0.15, 0.12, 1.0);
        } else {
            FragColor = vec4(N * 0.5 + 0.5, 1.0);
        }
        return;
    }

    vec3 V = normalize(uCamPos - vWorldPos);

    // 3-point CAD studio lighting (key + fill + hemisphere)
    vec3 keyDir  = normalize(vec3(0.55, -0.45, 0.72));
    vec3 fillDir = normalize(vec3(-0.65, 0.55, 0.35));

    float keyDiff  = max(dot(N, keyDir), 0.0);
    float fillDiff = max(dot(N, fillDir), 0.0);
    float hemi     = 0.5 + 0.5 * N.z;

    vec3 H = normalize(keyDir + V);
    float spec = pow(max(dot(N, H), 0.0), 36.0) * 0.28;
    float rim  = pow(1.0 - max(dot(N, V), 0.0), 3.0) * 0.16;

    vec3 baseCol = uColor;
    if (back) {
        baseCol = mix(baseCol, vec3(0.75, 0.22, 0.22), 0.55);
    }
    if (uOverhangCos > -1.5 && N.z < uOverhangCos && vWorldPos.z > 0.35) {
        // Chitubox-style red overhang indicator on downward-facing surfaces
        baseCol = mix(baseCol, vec3(0.96, 0.18, 0.14), 0.78);
    }

    vec3 ambient = mix(vec3(0.14, 0.16, 0.20), vec3(0.28, 0.31, 0.36), hemi);
    vec3 lit = baseCol * (ambient + keyDiff * 0.72 + fillDiff * 0.26) + vec3(spec + rim);

    if (uSelected > 0.75) {
        lit = mix(lit, vec3(1.0, 0.78, 0.28), rim * 1.4 + 0.08);
    } else if (uSelected > 0.25) {
        lit = mix(lit, vec3(0.32, 0.90, 0.85), rim * 1.1 + 0.05);
    }

    float alpha = (uMode == 2) ? 0.42 : 1.0;
    FragColor = vec4(lit, alpha);
}
)GLSL";

const char* kLineVertSrc = R"GLSL(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aColor;

uniform mat4 uVP;
out vec3 vColor;

void main() {
    vColor = aColor;
    gl_Position = uVP * vec4(aPos, 1.0);
}
)GLSL";

const char* kLineFragSrc = R"GLSL(
#version 330 core
in vec3 vColor;
out vec4 FragColor;

void main() {
    FragColor = vec4(vColor, 1.0);
}
)GLSL";

const char* kUvHeatVertSrc = R"GLSL(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec3 aColor;

uniform mat4 uMVP;
uniform mat4 uModel;
uniform mat3 uNormalMat;

out vec3 vWorldPos;
out vec3 vNormal;
out vec3 vColor;

void main() {
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorldPos = wp.xyz;
    vNormal = normalize(uNormalMat * aNormal);
    vColor = aColor;
    gl_Position = uMVP * vec4(aPos, 1.0);
}
)GLSL";

const char* kUvHeatFragSrc = R"GLSL(
#version 330 core
in vec3 vWorldPos;
in vec3 vNormal;
in vec3 vColor;

uniform vec3 uCamPos;
out vec4 FragColor;

void main() {
    vec3 N = normalize(vNormal);
    if (!gl_FrontFacing) N = -N;
    vec3 V = normalize(uCamPos - vWorldPos);
    vec3 keyDir = normalize(vec3(0.45, -0.35, 0.82));
    float diff = 0.72 + 0.28 * max(dot(N, keyDir), 0.0);
    float rim  = pow(1.0 - max(dot(N, V), 0.0), 3.0) * 0.14;
    FragColor = vec4(vColor * diff + vec3(0.45, 0.30, 0.85) * rim, 1.0);
}
)GLSL";

void push_line(std::vector<float>& buf, const Vec3& a, const Vec3& b, const Vec3& col) {
    buf.push_back(a.x); buf.push_back(a.y); buf.push_back(a.z);
    buf.push_back(col.x); buf.push_back(col.y); buf.push_back(col.z);
    buf.push_back(b.x); buf.push_back(b.y); buf.push_back(b.z);
    buf.push_back(col.x); buf.push_back(col.y); buf.push_back(col.z);
}

float point_to_segment_dist_2d(const QPointF& p, const QPointF& a, const QPointF& b) {
    QPointF ab = b - a;
    double len_sq = ab.x() * ab.x() + ab.y() * ab.y();
    if (len_sq < 1e-6) return static_cast<float>(std::hypot(p.x() - a.x(), p.y() - a.y()));
    double t = ((p.x() - a.x()) * ab.x() + (p.y() - a.y()) * ab.y()) / len_sq;
    t = std::clamp(t, 0.0, 1.0);
    QPointF proj = a + ab * t;
    return static_cast<float>(std::hypot(p.x() - proj.x(), p.y() - proj.y()));
}

} // namespace

ViewportWidget::ViewportWidget(Scene* scene, QWidget* parent)
    : QOpenGLWidget(parent), scene_(scene)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
}

ViewportWidget::~ViewportWidget() {
    if (!gl_ready_) return;
    makeCurrent();
    for (auto& [id, buf] : gpu_meshes_) {
        if (buf.vbo) glDeleteBuffers(1, &buf.vbo);
        if (buf.vao) glDeleteVertexArrays(1, &buf.vao);
    }
    gpu_meshes_.clear();
    if (grid_buf_.vbo) glDeleteBuffers(1, &grid_buf_.vbo);
    if (grid_buf_.vao) glDeleteVertexArrays(1, &grid_buf_.vao);
    if (dyn_line_buf_.vbo) glDeleteBuffers(1, &dyn_line_buf_.vbo);
    if (dyn_line_buf_.vao) glDeleteVertexArrays(1, &dyn_line_buf_.vao);
    if (uv_heat_buf_.vbo) glDeleteBuffers(1, &uv_heat_buf_.vbo);
    if (uv_heat_buf_.vao) glDeleteVertexArrays(1, &uv_heat_buf_.vao);
    mesh_shader_.reset();
    uv_mesh_shader_.reset();
    line_shader_.reset();
    doneCurrent();
}

void ViewportWidget::set_shading_mode(ShadingMode mode) {
    shading_mode_ = mode;
    update();
}

void ViewportWidget::set_tool_mode(ToolMode mode) {
    tool_mode_ = mode;
    sup_hover_valid_ = false;
    sup_del_pin_idx_ = -1;
    if (mode == ToolMode::AddSupport || mode == ToolMode::DeleteSupport) {
        setCursor(Qt::CrossCursor);
    } else {
        setCursor(Qt::ArrowCursor);
    }
    update();
}

void ViewportWidget::set_overhang_highlight(bool enabled, float overhang_angle_deg) {
    overhang_highlight_ = enabled;
    overhang_angle_deg_ = overhang_angle_deg;
    update();
}

void ViewportWidget::set_uv_sim_overlay(bool enabled, const UvLightSimResult& result) {
    uv_overlay_enabled_ = enabled;
    uv_sim_ = result;
    uv_heat_dirty_ = true;
    update();
}

void ViewportWidget::set_uv_sim_visible(bool enabled) {
    uv_overlay_enabled_ = enabled;
    update();
}

void ViewportWidget::set_orthographic(bool ortho) {
    orthographic_ = ortho;
    update();
}

void ViewportWidget::set_build_plate(BuildPlatePreset plate) {
    if (build_plate_ == plate) return;
    build_plate_ = plate;
    if (gl_ready_) {
        makeCurrent();
        if (grid_buf_.vbo) { glDeleteBuffers(1, &grid_buf_.vbo); grid_buf_.vbo = 0; }
        if (grid_buf_.vao) { glDeleteVertexArrays(1, &grid_buf_.vao); grid_buf_.vao = 0; }
        setup_grid_geometry();
        doneCurrent();
    }
    update();
}

void ViewportWidget::set_camera_preset(CameraPreset preset) {
    switch (preset) {
    case CameraPreset::Isometric: yaw_deg_ = -42.0f; pitch_deg_ = 28.0f; break;
    case CameraPreset::Front:     yaw_deg_ = -90.0f; pitch_deg_ = 0.0f;  break;
    case CameraPreset::Back:      yaw_deg_ =  90.0f; pitch_deg_ = 0.0f;  break;
    case CameraPreset::Right:     yaw_deg_ =   0.0f; pitch_deg_ = 0.0f;  break;
    case CameraPreset::Left:      yaw_deg_ = 180.0f; pitch_deg_ = 0.0f;  break;
    case CameraPreset::Top:       yaw_deg_ = -90.0f; pitch_deg_ = 89.0f; break;
    }
    update();
}

void ViewportWidget::frame_selected() {
    if (!scene_) return;
    AABB b = scene_->selection_bounds();
    if (b.valid()) {
        target_ = b.center();
        float rad = std::max(10.0f, b.size().length() * 0.5f);
        distance_ = std::clamp(rad * 2.8f, 20.0f, 3000.0f);
        update();
        return;
    }
    frame_all();
}

void ViewportWidget::frame_all() {
    if (!scene_) return;
    AABB b = scene_->scene_bounds();
    if (b.valid()) {
        target_ = b.center();
        float rad = std::max(15.0f, b.size().length() * 0.5f);
        distance_ = std::clamp(rad * 2.6f, 25.0f, 4000.0f);
    } else {
        target_ = {0.0f, 0.0f, 15.0f};
        distance_ = 140.0f;
    }
    update();
}

void ViewportWidget::invalidate_gpu_caches() {
    for (auto& [id, buf] : gpu_meshes_) {
        buf.revision = 0;
    }
    update();
}

void ViewportWidget::initializeGL() {
    if (!initializeOpenGLFunctions()) {
        gl_renderer_info_ = "OpenGL 3.3 Core initialization failed";
        return;
    }
    gl_ready_ = true;

    const char* rend = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    const char* ver  = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    gl_renderer_info_ = QString("%1 | %2")
        .arg(rend ? rend : "Unknown GPU")
        .arg(ver ? ver : "GL 3.3");

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    setup_shaders();
    setup_grid_geometry();

    // Dynamic line VAO/VBO for gizmos & selection bounding boxes
    glGenVertexArrays(1, &dyn_line_buf_.vao);
    glGenBuffers(1, &dyn_line_buf_.vbo);
    glBindVertexArray(dyn_line_buf_.vao);
    glBindBuffer(GL_ARRAY_BUFFER, dyn_line_buf_.vbo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), nullptr);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float),
                          reinterpret_cast<void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);
}

void ViewportWidget::setup_shaders() {
    mesh_shader_ = std::make_unique<QOpenGLShaderProgram>();
    mesh_shader_->addShaderFromSourceCode(QOpenGLShader::Vertex, kMeshVertSrc);
    mesh_shader_->addShaderFromSourceCode(QOpenGLShader::Fragment, kMeshFragSrc);
    mesh_shader_->link();

    uv_mesh_shader_ = std::make_unique<QOpenGLShaderProgram>();
    uv_mesh_shader_->addShaderFromSourceCode(QOpenGLShader::Vertex, kUvHeatVertSrc);
    uv_mesh_shader_->addShaderFromSourceCode(QOpenGLShader::Fragment, kUvHeatFragSrc);
    uv_mesh_shader_->link();

    line_shader_ = std::make_unique<QOpenGLShaderProgram>();
    line_shader_->addShaderFromSourceCode(QOpenGLShader::Vertex, kLineVertSrc);
    line_shader_->addShaderFromSourceCode(QOpenGLShader::Fragment, kLineFragSrc);
    line_shader_->link();
}

void ViewportWidget::setup_grid_geometry() {
    std::vector<float> verts;
    const Vec3 minor_col{0.23f, 0.25f, 0.29f};
    const Vec3 major_col{0.34f, 0.37f, 0.43f};
    const Vec3 border_col{0.46f, 0.56f, 0.72f};
    const Vec3 vol_col{0.26f, 0.34f, 0.46f};

    if (build_plate_ == BuildPlatePreset::HalotR6) {
        // Creality Halot R6 build plate: 82.62 x 130.56 x 160.0 mm
        const float hx = 82.62f * 0.5f;   // 41.31 mm
        const float hy = 130.56f * 0.5f;  // 65.28 mm
        const float hz = 160.0f;

        for (int x = -40; x <= 40; x += 10) {
            if (x == 0) continue;
            Vec3 col = (x % 20 == 0) ? major_col : minor_col;
            push_line(verts, {static_cast<float>(x), -hy, 0.0f}, {static_cast<float>(x), hy, 0.0f}, col);
        }
        for (int y = -60; y <= 60; y += 10) {
            if (y == 0) continue;
            Vec3 col = (y % 20 == 0) ? major_col : minor_col;
            push_line(verts, {-hx, static_cast<float>(y), 0.0f}, {hx, static_cast<float>(y), 0.0f}, col);
        }

        // Exact LCD border at Z=0 and subtle build volume wireframe up to Z=160 mm
        push_line(verts, {-hx, -hy, 0.0f}, { hx, -hy, 0.0f}, border_col);
        push_line(verts, { hx, -hy, 0.0f}, { hx,  hy, 0.0f}, border_col);
        push_line(verts, { hx,  hy, 0.0f}, {-hx,  hy, 0.0f}, border_col);
        push_line(verts, {-hx,  hy, 0.0f}, {-hx, -hy, 0.0f}, border_col);

        push_line(verts, {-hx, -hy, hz}, { hx, -hy, hz}, vol_col);
        push_line(verts, { hx, -hy, hz}, { hx,  hy, hz}, vol_col);
        push_line(verts, { hx,  hy, hz}, {-hx,  hy, hz}, vol_col);
        push_line(verts, {-hx,  hy, hz}, {-hx, -hy, hz}, vol_col);
        push_line(verts, {-hx, -hy, 0.0f}, {-hx, -hy, hz}, vol_col);
        push_line(verts, { hx, -hy, 0.0f}, { hx, -hy, hz}, vol_col);
        push_line(verts, { hx,  hy, 0.0f}, { hx,  hy, hz}, vol_col);
        push_line(verts, {-hx,  hy, 0.0f}, {-hx,  hy, hz}, vol_col);

        // World axes
        push_line(verts, {-hx, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.42f, 0.20f, 0.22f});
        push_line(verts, {0.0f, 0.0f, 0.0f}, {hx,  0.0f, 0.0f}, {0.90f, 0.28f, 0.28f});
        push_line(verts, {0.0f, -hy, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.20f, 0.42f, 0.24f});
        push_line(verts, {0.0f, 0.0f, 0.0f}, {0.0f, hy,  0.0f}, {0.30f, 0.84f, 0.38f});
        push_line(verts, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 40.0f}, {0.32f, 0.56f, 0.96f});
    } else {
        // 220x220 mm generic build plate
        const int half = 110;
        for (int i = -half; i <= half; i += 10) {
            if (i == 0) continue;
            bool is_border = (i == -half || i == half);
            bool is_major = (i % 50 == 0);
            Vec3 col = is_border ? border_col : (is_major ? major_col : minor_col);
            push_line(verts, {static_cast<float>(i), -static_cast<float>(half), 0.0f},
                             {static_cast<float>(i),  static_cast<float>(half), 0.0f}, col);
            push_line(verts, {-static_cast<float>(half), static_cast<float>(i), 0.0f},
                             { static_cast<float>(half), static_cast<float>(i), 0.0f}, col);
        }
        push_line(verts, {-110.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.42f, 0.20f, 0.22f});
        push_line(verts, {   0.0f, 0.0f, 0.0f}, {110.0f, 0.0f, 0.0f}, {0.90f, 0.28f, 0.28f});
        push_line(verts, {0.0f, -110.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.20f, 0.42f, 0.24f});
        push_line(verts, {0.0f,    0.0f, 0.0f}, {0.0f, 110.0f, 0.0f}, {0.30f, 0.84f, 0.38f});
        push_line(verts, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 45.0f}, {0.32f, 0.56f, 0.96f});
    }

    grid_buf_.vertex_count = static_cast<GLsizei>(verts.size() / 6);
    glGenVertexArrays(1, &grid_buf_.vao);
    glGenBuffers(1, &grid_buf_.vbo);
    glBindVertexArray(grid_buf_.vao);
    glBindBuffer(GL_ARRAY_BUFFER, grid_buf_.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(float)),
                 verts.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), nullptr);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float),
                          reinterpret_cast<void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);
}

void ViewportWidget::ensure_mesh_uploaded(const SceneObject& obj, bool flat) {
    auto& buf = gpu_meshes_[obj.id];
    if (buf.vao != 0 && buf.revision == obj.mesh.revision && buf.flat_normals == flat) {
        return;
    }

    const Mesh& m = obj.mesh;
    const std::size_t nt = m.triangle_count();
    std::vector<float> interleaved;
    interleaved.resize(nt * 18); // 3 verts * (3 pos + 3 normal)

    const bool has_fn = (m.fnx.size() == nt);
    const bool has_vn = (m.vnx.size() == m.vertex_count());

    for (std::size_t t = 0; t < nt; ++t) {
        uint32_t idx[3] = {m.i0[t], m.i1[t], m.i2[t]};
        float fnx = has_fn ? m.fnx[t] : 0.0f;
        float fny = has_fn ? m.fny[t] : 0.0f;
        float fnz = has_fn ? m.fnz[t] : 1.0f;
        float* dst = interleaved.data() + t * 18;
        for (int k = 0; k < 3; ++k) {
            uint32_t v = idx[k];
            dst[k * 6 + 0] = m.vx[v];
            dst[k * 6 + 1] = m.vy[v];
            dst[k * 6 + 2] = m.vz[v];
            if (flat || !has_vn) {
                dst[k * 6 + 3] = fnx;
                dst[k * 6 + 4] = fny;
                dst[k * 6 + 5] = fnz;
            } else {
                dst[k * 6 + 3] = m.vnx[v];
                dst[k * 6 + 4] = m.vny[v];
                dst[k * 6 + 5] = m.vnz[v];
            }
        }
    }

    if (buf.vao == 0) {
        glGenVertexArrays(1, &buf.vao);
        glGenBuffers(1, &buf.vbo);
    }
    glBindVertexArray(buf.vao);
    glBindBuffer(GL_ARRAY_BUFFER, buf.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(interleaved.size() * sizeof(float)),
                 interleaved.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), nullptr);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float),
                          reinterpret_cast<void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);

    buf.vertex_count = static_cast<GLsizei>(nt * 3);
    buf.revision = m.revision;
    buf.flat_normals = flat;
}

void ViewportWidget::prune_unused_gpu_buffers() {
    if (!scene_) return;
    std::unordered_set<uint64_t> alive;
    for (const auto& o : scene_->objects()) alive.insert(o.id);

    for (auto it = gpu_meshes_.begin(); it != gpu_meshes_.end(); ) {
        if (alive.find(it->first) == alive.end()) {
            if (it->second.vbo) glDeleteBuffers(1, &it->second.vbo);
            if (it->second.vao) glDeleteVertexArrays(1, &it->second.vao);
            it = gpu_meshes_.erase(it);
        } else {
            ++it;
        }
    }
}

void ViewportWidget::resizeGL(int w, int h) {
    glViewport(0, 0, std::max(1, w), std::max(1, h));
}

Vec3 ViewportWidget::camera_eye() const {
    float yaw = yaw_deg_ * kDegToRad;
    float pitch = pitch_deg_ * kDegToRad;
    float cp = std::cos(pitch);
    return target_ + Vec3{
        distance_ * cp * std::cos(yaw),
        distance_ * cp * std::sin(yaw),
        distance_ * std::sin(pitch)
    };
}

Mat4 ViewportWidget::view_matrix() const {
    return Mat4::look_at(camera_eye(), target_, {0.0f, 0.0f, 1.0f});
}

Mat4 ViewportWidget::proj_matrix() const {
    float aspect = static_cast<float>(std::max(1, width())) /
                   static_cast<float>(std::max(1, height()));
    if (orthographic_) {
        float half_h = distance_ * 0.42f;
        float half_w = half_h * aspect;
        return Mat4::ortho(-half_w, half_w, -half_h, half_h, -5000.0f, 10000.0f);
    }
    return Mat4::perspective(42.0f * kDegToRad, aspect, 0.5f, 15000.0f);
}

void ViewportWidget::draw_grid_and_axes(const Mat4& vp) {
    if (!show_grid_ || grid_buf_.vertex_count == 0) return;
    line_shader_->bind();
    glUniformMatrix4fv(line_shader_->uniformLocation("uVP"), 1, GL_FALSE, vp.m);
    glBindVertexArray(grid_buf_.vao);
    glLineWidth(1.0f);
    glDrawArrays(GL_LINES, 0, grid_buf_.vertex_count);
    glBindVertexArray(0);
    line_shader_->release();
}

void ViewportWidget::draw_bbox_highlight(const Mat4& vp, const AABB& box, const Vec3& color) {
    if (!box.valid()) return;
    const Vec3& a = box.min_pt;
    const Vec3& b = box.max_pt;
    Vec3 c[8] = {
        {a.x, a.y, a.z}, {b.x, a.y, a.z}, {b.x, b.y, a.z}, {a.x, b.y, a.z},
        {a.x, a.y, b.z}, {b.x, a.y, b.z}, {b.x, b.y, b.z}, {a.x, b.y, b.z}
    };
    std::vector<float> lines;
    lines.reserve(24 * 6);
    int edges[12][2] = {
        {0,1},{1,2},{2,3},{3,0},
        {4,5},{5,6},{6,7},{7,4},
        {0,4},{1,5},{2,6},{3,7}
    };
    for (auto& e : edges) push_line(lines, c[e[0]], c[e[1]], color);

    line_shader_->bind();
    glUniformMatrix4fv(line_shader_->uniformLocation("uVP"), 1, GL_FALSE, vp.m);
    glBindVertexArray(dyn_line_buf_.vao);
    glBindBuffer(GL_ARRAY_BUFFER, dyn_line_buf_.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(lines.size() * sizeof(float)),
                 lines.data(), GL_DYNAMIC_DRAW);
    glLineWidth(1.0f);
    glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(lines.size() / 6));
    glBindVertexArray(0);
    line_shader_->release();
}

float ViewportWidget::gizmo_world_length() const {
    return std::max(6.0f, distance_ * 0.16f);
}

bool ViewportWidget::gizmo_origin(Vec3& out_origin) const {
    if (!scene_) return false;
    auto sel = scene_->selected_objects();
    if (sel.empty()) return false;
    if (sel.size() == 1) {
        if (!sel[0]->visible) return false;
        out_origin = sel[0]->position;
        return true;
    }
    AABB b = scene_->selection_bounds();
    if (!b.valid()) return false;
    out_origin = b.center();
    return true;
}

void ViewportWidget::draw_gizmo(const Mat4& vp) {
    if (!scene_ || tool_mode_ == ToolMode::Select ||
        tool_mode_ == ToolMode::AddSupport || tool_mode_ == ToolMode::DeleteSupport) return;
    Vec3 o;
    if (!gizmo_origin(o)) return;
    float len = gizmo_world_length();
    float tip = len * 0.18f;

    Vec3 cols[3] = {
        (hovered_axis_ == 0 || active_axis_ == 0) ? Vec3{1.0f, 0.95f, 0.30f} : Vec3{0.96f, 0.26f, 0.26f},
        (hovered_axis_ == 1 || active_axis_ == 1) ? Vec3{1.0f, 0.95f, 0.30f} : Vec3{0.26f, 0.92f, 0.36f},
        (hovered_axis_ == 2 || active_axis_ == 2) ? Vec3{1.0f, 0.95f, 0.30f} : Vec3{0.28f, 0.56f, 1.00f}
    };
    Vec3 dirs[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    Vec3 perpA[3] = {{0, 1, 0}, {0, 0, 1}, {1, 0, 0}};
    Vec3 perpB[3] = {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}};

    std::vector<float> lines;
    for (int a = 0; a < 3; ++a) {
        Vec3 end = o + dirs[a] * len;
        push_line(lines, o, end, cols[a]);
        if (tool_mode_ == ToolMode::Move) {
            // Arrowhead barbs
            Vec3 base = end - dirs[a] * tip;
            push_line(lines, end, base + perpA[a] * (tip * 0.45f), cols[a]);
            push_line(lines, end, base - perpA[a] * (tip * 0.45f), cols[a]);
            push_line(lines, end, base + perpB[a] * (tip * 0.45f), cols[a]);
            push_line(lines, end, base - perpB[a] * (tip * 0.45f), cols[a]);
        } else if (tool_mode_ == ToolMode::Scale) {
            // Small cube/cross handle at axis tip
            float h = tip * 0.45f;
            push_line(lines, end - perpA[a] * h, end + perpA[a] * h, cols[a]);
            push_line(lines, end - perpB[a] * h, end + perpB[a] * h, cols[a]);
        } else if (tool_mode_ == ToolMode::Rotate) {
            // Draw rotation ring perpendicular to axis
            constexpr int kSegs = 28;
            float r = len * 0.72f;
            for (int i = 0; i < kSegs; ++i) {
                float t0 = 6.2831853f * static_cast<float>(i) / kSegs;
                float t1 = 6.2831853f * static_cast<float>(i + 1) / kSegs;
                Vec3 p0 = o + perpA[a] * (r * std::cos(t0)) + perpB[a] * (r * std::sin(t0));
                Vec3 p1 = o + perpA[a] * (r * std::cos(t1)) + perpB[a] * (r * std::sin(t1));
                push_line(lines, p0, p1, cols[a]);
            }
        }
    }

    glDisable(GL_DEPTH_TEST);
    line_shader_->bind();
    glUniformMatrix4fv(line_shader_->uniformLocation("uVP"), 1, GL_FALSE, vp.m);
    glBindVertexArray(dyn_line_buf_.vao);
    glBindBuffer(GL_ARRAY_BUFFER, dyn_line_buf_.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(lines.size() * sizeof(float)),
                 lines.data(), GL_DYNAMIC_DRAW);
    glLineWidth(1.0f);
    glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(lines.size() / 6));
    glBindVertexArray(0);
    line_shader_->release();
    glEnable(GL_DEPTH_TEST);
}

void ViewportWidget::ensure_uv_heatmap_uploaded(const SceneObject& obj) {
    if (!uv_heat_dirty_ && uv_heat_buf_.vao != 0 && uv_heat_buf_.vertex_count == static_cast<GLsizei>(obj.mesh.triangle_count() * 3)) {
        return;
    }
    const Mesh& m = obj.mesh;
    const std::size_t nt = m.triangle_count();
    if (nt == 0 || uv_sim_.tri_heatmap_rgb.size() != nt) {
        uv_heat_buf_.vertex_count = 0;
        uv_heat_dirty_ = false;
        return;
    }

    std::vector<float> interleaved(nt * 27); // 3 verts * (pos3 + norm3 + col3)
    const bool has_fn = (m.fnx.size() == nt);
    for (std::size_t t = 0; t < nt; ++t) {
        uint32_t idx[3] = {m.i0[t], m.i1[t], m.i2[t]};
        float fnx = has_fn ? m.fnx[t] : 0.0f;
        float fny = has_fn ? m.fny[t] : 0.0f;
        float fnz = has_fn ? m.fnz[t] : 1.0f;
        const Vec3& col = uv_sim_.tri_heatmap_rgb[t];
        float* dst = interleaved.data() + t * 27;
        for (int k = 0; k < 3; ++k) {
            uint32_t v = idx[k];
            dst[k * 9 + 0] = m.vx[v];
            dst[k * 9 + 1] = m.vy[v];
            dst[k * 9 + 2] = m.vz[v];
            dst[k * 9 + 3] = fnx;
            dst[k * 9 + 4] = fny;
            dst[k * 9 + 5] = fnz;
            dst[k * 9 + 6] = col.x;
            dst[k * 9 + 7] = col.y;
            dst[k * 9 + 8] = col.z;
        }
    }

    if (uv_heat_buf_.vao == 0) {
        glGenVertexArrays(1, &uv_heat_buf_.vao);
        glGenBuffers(1, &uv_heat_buf_.vbo);
    }
    glBindVertexArray(uv_heat_buf_.vao);
    glBindBuffer(GL_ARRAY_BUFFER, uv_heat_buf_.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(interleaved.size() * sizeof(float)),
                 interleaved.data(), GL_DYNAMIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 9 * sizeof(float), nullptr);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 9 * sizeof(float), reinterpret_cast<void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, 9 * sizeof(float), reinterpret_cast<void*>(6 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glBindVertexArray(0);

    uv_heat_buf_.vertex_count = static_cast<GLsizei>(nt * 3);
    uv_heat_dirty_ = false;
}

void ViewportWidget::draw_uv_light_gizmo(const Mat4& vp) {
    if (!uv_overlay_enabled_ || !uv_sim_.valid) return;

    const Vec3 lamp = uv_sim_.lamp_pos_mm;
    const Vec3 aim  = uv_sim_.aim_target_mm;
    Vec3 dir = aim - lamp;
    float dist = dir.length();
    if (dist < 1e-3f) { dir = {0.0f, 0.0f, -1.0f}; dist = 50.0f; }
    else dir = dir / dist;

    Vec3 up_ref = (std::fabs(dir.z) < 0.92f) ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{1.0f, 0.0f, 0.0f};
    Vec3 right = dir.cross(up_ref).normalized();
    Vec3 up    = right.cross(dir).normalized();

    const Vec3 uv_core{0.85f, 0.65f, 1.00f};
    const Vec3 uv_ring{0.62f, 0.30f, 1.00f};
    const Vec3 uv_cone{0.34f, 0.72f, 1.00f};
    const Vec3 uv_drop{0.48f, 0.42f, 0.72f};

    std::vector<float> lines;
    // 1. Glowing 405nm UV emitter orb (3 orthogonal rings + core star)
    const float r = std::clamp(distance_ * 0.032f, 3.5f, 9.0f);
    constexpr int kSegs = 24;
    for (int i = 0; i < kSegs; ++i) {
        float a0 = 6.2831853f * static_cast<float>(i) / kSegs;
        float a1 = 6.2831853f * static_cast<float>(i + 1) / kSegs;
        float c0 = std::cos(a0), s0 = std::sin(a0), c1 = std::cos(a1), s1 = std::sin(a1);
        push_line(lines, lamp + Vec3{r * c0, r * s0, 0}, lamp + Vec3{r * c1, r * s1, 0}, uv_ring);
        push_line(lines, lamp + Vec3{r * c0, 0, r * s0}, lamp + Vec3{r * c1, 0, r * s1}, uv_ring);
        push_line(lines, lamp + Vec3{0, r * c0, r * s0}, lamp + Vec3{0, r * c1, r * s1}, uv_ring);
    }
    push_line(lines, lamp - Vec3{r * 0.7f, 0, 0}, lamp + Vec3{r * 0.7f, 0, 0}, uv_core);
    push_line(lines, lamp - Vec3{0, r * 0.7f, 0}, lamp + Vec3{0, r * 0.7f, 0}, uv_core);
    push_line(lines, lamp - Vec3{0, 0, r * 0.7f}, lamp + Vec3{0, 0, r * 0.7f}, uv_core);

    // 2. Center aim beam & spotlight cone
    push_line(lines, lamp, aim, uv_core);
    const float cone_len = std::clamp(dist * 0.78f, 12.0f, 160.0f);
    const float cone_rad = std::min(cone_len * std::tan(std::clamp(uv_sim_.beam_half_angle_deg, 12.0f, 75.0f) * kDegToRad), 110.0f);
    const Vec3 cone_center = lamp + dir * cone_len;
    constexpr int kConeSegs = 24;
    for (int i = 0; i < kConeSegs; ++i) {
        float a0 = 6.2831853f * static_cast<float>(i) / kConeSegs;
        float a1 = 6.2831853f * static_cast<float>(i + 1) / kConeSegs;
        Vec3 p0 = cone_center + right * (cone_rad * std::cos(a0)) + up * (cone_rad * std::sin(a0));
        Vec3 p1 = cone_center + right * (cone_rad * std::cos(a1)) + up * (cone_rad * std::sin(a1));
        push_line(lines, p0, p1, uv_cone);
        if (i % 3 == 0) {
            push_line(lines, lamp, p0, uv_cone);
        }
    }

    // 3. Coordinate drop-line to Z=0 build plate with floor crosshair
    const Vec3 floor_pt{lamp.x, lamp.y, 0.0f};
    push_line(lines, lamp, floor_pt, uv_drop);
    push_line(lines, floor_pt - Vec3{5.0f, 0, 0}, floor_pt + Vec3{5.0f, 0, 0}, uv_drop);
    push_line(lines, floor_pt - Vec3{0, 5.0f, 0}, floor_pt + Vec3{0, 5.0f, 0}, uv_drop);

    // 4. Turntable 360 orbit ring if turntable mode is active
    if (uv_sim_.turntable_360) {
        float orb_r = std::hypot(lamp.x - aim.x, lamp.y - aim.y);
        if (orb_r > 2.0f) {
            constexpr int kOrbSegs = 36;
            for (int i = 0; i < kOrbSegs; i += 2) {
                float a0 = 6.2831853f * static_cast<float>(i) / kOrbSegs;
                float a1 = 6.2831853f * static_cast<float>(i + 1) / kOrbSegs;
                Vec3 q0{aim.x + orb_r * std::cos(a0), aim.y + orb_r * std::sin(a0), lamp.z};
                Vec3 q1{aim.x + orb_r * std::cos(a1), aim.y + orb_r * std::sin(a1), lamp.z};
                push_line(lines, q0, q1, {0.26f, 0.90f, 0.72f});
            }
        }
    }

    line_shader_->bind();
    glUniformMatrix4fv(line_shader_->uniformLocation("uVP"), 1, GL_FALSE, vp.m);
    glBindVertexArray(dyn_line_buf_.vao);
    glBindBuffer(GL_ARRAY_BUFFER, dyn_line_buf_.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(lines.size() * sizeof(float)),
                 lines.data(), GL_DYNAMIC_DRAW);
    glLineWidth(1.5f);
    glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(lines.size() / 6));
    glLineWidth(1.0f);
    glBindVertexArray(0);
    line_shader_->release();
}

void ViewportWidget::draw_support_overlay(const Mat4& vp) {
    if (!scene_) return;
    if (tool_mode_ != ToolMode::AddSupport && tool_mode_ != ToolMode::DeleteSupport) return;

    std::vector<float> lines;
    // Draw subtle anchor dots on existing support tips across visible models
    for (const auto& obj : scene_->objects()) {
        if (obj.is_support_mesh || !obj.visible || obj.support_pins.empty()) continue;
        for (std::size_t i = 0; i < obj.support_pins.size(); ++i) {
            const auto& p = obj.support_pins[i];
            bool is_del_hover = (tool_mode_ == ToolMode::DeleteSupport &&
                                 obj.id == sup_del_model_id_ &&
                                 static_cast<int>(i) == sup_del_pin_idx_);
            if (is_del_hover) {
                Vec3 red{1.0f, 0.20f, 0.18f};
                push_line(lines, p.tip_pos, p.neck_pos, red);
                push_line(lines, p.neck_pos, p.knee_pos, red);
                push_line(lines, p.knee_pos, p.base_pos, red);
                float r = 1.6f;
                push_line(lines, p.tip_pos - Vec3{r,0,0}, p.tip_pos + Vec3{r,0,0}, red);
                push_line(lines, p.tip_pos - Vec3{0,r,0}, p.tip_pos + Vec3{0,r,0}, red);
                push_line(lines, p.tip_pos - Vec3{0,0,r}, p.tip_pos + Vec3{0,0,r}, red);
            } else {
                Vec3 col = p.is_manual ? Vec3{0.32f, 0.96f, 0.88f} : Vec3{0.96f, 0.84f, 0.28f};
                float r = 0.65f;
                push_line(lines, p.tip_pos - Vec3{r,0,0}, p.tip_pos + Vec3{r,0,0}, col);
                push_line(lines, p.tip_pos - Vec3{0,r,0}, p.tip_pos + Vec3{0,r,0}, col);
            }
        }
    }

    // Live cursor preview showing the ACTUAL routed support pillar (tip -> neck -> knee -> base)
    if (tool_mode_ == ToolMode::AddSupport && sup_hover_valid_) {
        Vec3 pt = sup_hover_pos_;
        float r = 1.25f;
        Vec3 col = !sup_hover_routed_             ? Vec3{0.98f, 0.24f, 0.22f} // Red: blocked / too close to plate
                 : sup_hover_pin_.hits_model_base ? Vec3{0.30f, 0.88f, 0.98f} // Cyan: model-to-model anchor
                                                  : Vec3{0.25f, 1.00f, 0.58f}; // Green: clean build-plate pillar
        // 3D diamond + axis crosshair at exact ray hit point
        push_line(lines, pt - Vec3{r,0,0}, pt + Vec3{r,0,0}, col);
        push_line(lines, pt - Vec3{0,r,0}, pt + Vec3{0,r,0}, col);
        push_line(lines, pt - Vec3{0,0,r}, pt + Vec3{0,0,r}, col);
        push_line(lines, pt, pt + sup_hover_normal_ * 2.5f, {1.0f, 0.92f, 0.30f});

        if (sup_hover_routed_) {
            push_line(lines, sup_hover_pin_.tip_pos, sup_hover_pin_.neck_pos, col);
            push_line(lines, sup_hover_pin_.neck_pos, sup_hover_pin_.knee_pos, col);
            push_line(lines, sup_hover_pin_.knee_pos, sup_hover_pin_.base_pos, col);

            // Draw foot circle at actual routed landing point (Z=0 or model surface)
            constexpr int kRing = 16;
            float fr = sup_hover_pin_.hits_model_base ? 0.9f : std::max(1.2f, sup_hover_pin_.bottom_diameter_mm * 0.5f);
            Vec3 bp = sup_hover_pin_.base_pos;
            for (int k = 0; k < kRing; ++k) {
                float a0 = 6.2831853f * static_cast<float>(k) / kRing;
                float a1 = 6.2831853f * static_cast<float>(k + 1) / kRing;
                push_line(lines, {bp.x + fr * std::cos(a0), bp.y + fr * std::sin(a0), bp.z + 0.08f},
                                 {bp.x + fr * std::cos(a1), bp.y + fr * std::sin(a1), bp.z + 0.08f}, col);
            }
        }
    }

    if (lines.empty()) return;
    glDisable(GL_DEPTH_TEST);
    line_shader_->bind();
    glUniformMatrix4fv(line_shader_->uniformLocation("uVP"), 1, GL_FALSE, vp.m);
    glBindVertexArray(dyn_line_buf_.vao);
    glBindBuffer(GL_ARRAY_BUFFER, dyn_line_buf_.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(lines.size() * sizeof(float)),
                 lines.data(), GL_DYNAMIC_DRAW);
    glLineWidth(1.0f); // Strictly 1.0f for OpenGL 3.3 Core Profile (Intel HD 3000)
    glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(lines.size() / 6));
    glBindVertexArray(0);
    line_shader_->release();
    glEnable(GL_DEPTH_TEST);
}

void ViewportWidget::paintGL() {
    if (!gl_ready_) return;

    glClearColor(0.115f, 0.128f, 0.152f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    Mat4 view = view_matrix();
    Mat4 proj = proj_matrix();
    Mat4 vp = proj * view;
    Vec3 cam = camera_eye();

    draw_grid_and_axes(vp);

    if (scene_) {
        prune_unused_gpu_buffers();

        const bool use_flat = (shading_mode_ == ShadingMode::SolidFlat ||
                               shading_mode_ == ShadingMode::WireframeOverlay);

        mesh_shader_->bind();
        int loc_mvp = mesh_shader_->uniformLocation("uMVP");
        int loc_model = mesh_shader_->uniformLocation("uModel");
        int loc_nmat = mesh_shader_->uniformLocation("uNormalMat");
        int loc_color = mesh_shader_->uniformLocation("uColor");
        int loc_cam = mesh_shader_->uniformLocation("uCamPos");
        int loc_mode = mesh_shader_->uniformLocation("uMode");
        int loc_sel = mesh_shader_->uniformLocation("uSelected");
        int loc_ovh = mesh_shader_->uniformLocation("uOverhangCos");

        const bool show_ovh = overhang_highlight_ ||
                              tool_mode_ == ToolMode::AddSupport ||
                              tool_mode_ == ToolMode::DeleteSupport;
        const float ovh_cos = -std::cos(std::clamp(overhang_angle_deg_, 5.0f, 85.0f) * kDegToRad);

        glUniform3f(loc_cam, cam.x, cam.y, cam.z);

        if (shading_mode_ == ShadingMode::XRay) {
            glDepthMask(GL_FALSE);
        }

        for (const auto& obj : scene_->objects()) {
            if (!obj.visible || obj.mesh.empty()) continue;

            // If UV Irradiance Heatmap overlay is active for this object (and not wireframe-only), draw it in the UV heatmap pass below
            const bool render_as_uv_heat = uv_overlay_enabled_ && uv_sim_.valid &&
                                           obj.id == uv_sim_.object_id &&
                                           uv_sim_.tri_heatmap_rgb.size() == obj.mesh.triangle_count() &&
                                           shading_mode_ != ShadingMode::Wireframe;
            if (render_as_uv_heat) continue;

            ensure_mesh_uploaded(obj, use_flat);
            const auto& buf = gpu_meshes_[obj.id];
            if (buf.vertex_count == 0) continue;

            Mat4 model = obj.world_matrix();
            Mat4 mvp = vp * model;

            // Normal matrix = transpose(inverse(upper-left 3x3 of model))
            Mat4 inv_m = model.inverted();
            Mat4 norm4 = inv_m.transposed();
            float nmat[9] = {
                norm4.m[0], norm4.m[1], norm4.m[2],
                norm4.m[4], norm4.m[5], norm4.m[6],
                norm4.m[8], norm4.m[9], norm4.m[10]
            };

            float sel_flag = 0.0f;
            if (obj.id == scene_->selected_id()) sel_flag = 1.0f;
            else if (scene_->is_selected(obj.id)) sel_flag = 0.8f;
            else if (obj.id == scene_->secondary_id()) sel_flag = 0.5f;

            glUniformMatrix4fv(loc_mvp, 1, GL_FALSE, mvp.m);
            glUniformMatrix4fv(loc_model, 1, GL_FALSE, model.m);
            glUniformMatrix3fv(loc_nmat, 1, GL_FALSE, nmat);
            glUniform1f(loc_sel, sel_flag);
            glUniform1f(loc_ovh, (show_ovh && !obj.is_support_mesh) ? ovh_cos : -2.0f);

            glBindVertexArray(buf.vao);

            if (shading_mode_ == ShadingMode::Wireframe) {
                glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
                glUniform1i(loc_mode, 1);
                if (sel_flag > 0.75f) glUniform3f(loc_color, 1.0f, 0.78f, 0.28f);
                else glUniform3f(loc_color, obj.color[0], obj.color[1], obj.color[2]);
                glDrawArrays(GL_TRIANGLES, 0, buf.vertex_count);
                glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
            } else {
                int shader_mode = 0;
                if (shading_mode_ == ShadingMode::XRay) shader_mode = 2;
                else if (shading_mode_ == ShadingMode::Normals) shader_mode = 3;

                if (shading_mode_ == ShadingMode::WireframeOverlay) {
                    glEnable(GL_POLYGON_OFFSET_FILL);
                    glPolygonOffset(1.0f, 1.0f);
                }

                glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
                glUniform1i(loc_mode, shader_mode);
                glUniform3f(loc_color, obj.color[0], obj.color[1], obj.color[2]);
                glDrawArrays(GL_TRIANGLES, 0, buf.vertex_count);

                if (shading_mode_ == ShadingMode::WireframeOverlay) {
                    glDisable(GL_POLYGON_OFFSET_FILL);
                    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
                    glUniform1i(loc_mode, 1);
                    if (sel_flag > 0.75f) glUniform3f(loc_color, 0.98f, 0.78f, 0.25f);
                    else glUniform3f(loc_color, 0.10f, 0.12f, 0.15f);
                    glDrawArrays(GL_TRIANGLES, 0, buf.vertex_count);
                    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
                }
            }

            glBindVertexArray(0);
        }

        if (shading_mode_ == ShadingMode::XRay) {
            glDepthMask(GL_TRUE);
        }
        mesh_shader_->release();

        // Draw UV Light Source Irradiance Heatmap mesh (per-triangle 405nm mW/cm^2 & self-shadows)
        if (uv_overlay_enabled_ && uv_sim_.valid && shading_mode_ != ShadingMode::Wireframe) {
            if (const SceneObject* uv_obj = scene_->find(uv_sim_.object_id)) {
                if (uv_obj->visible && !uv_obj->mesh.empty() &&
                    uv_sim_.tri_heatmap_rgb.size() == uv_obj->mesh.triangle_count()) {
                    ensure_uv_heatmap_uploaded(*uv_obj);
                    if (uv_heat_buf_.vertex_count > 0 && uv_mesh_shader_) {
                        Mat4 model = uv_obj->world_matrix();
                        Mat4 mvp = vp * model;
                        Mat4 norm4 = model.inverted().transposed();
                        float nmat[9] = {
                            norm4.m[0], norm4.m[1], norm4.m[2],
                            norm4.m[4], norm4.m[5], norm4.m[6],
                            norm4.m[8], norm4.m[9], norm4.m[10]
                        };
                        uv_mesh_shader_->bind();
                        glUniformMatrix4fv(uv_mesh_shader_->uniformLocation("uMVP"), 1, GL_FALSE, mvp.m);
                        glUniformMatrix4fv(uv_mesh_shader_->uniformLocation("uModel"), 1, GL_FALSE, model.m);
                        glUniformMatrix3fv(uv_mesh_shader_->uniformLocation("uNormalMat"), 1, GL_FALSE, nmat);
                        glUniform3f(uv_mesh_shader_->uniformLocation("uCamPos"), cam.x, cam.y, cam.z);
                        glBindVertexArray(uv_heat_buf_.vao);
                        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
                        glDrawArrays(GL_TRIANGLES, 0, uv_heat_buf_.vertex_count);
                        glBindVertexArray(0);
                        uv_mesh_shader_->release();
                    }
                }
            }
        }

        // Draw selection bounding boxes for all selected objects (primary gold, secondary cyan, multi orange)
        for (const auto& obj : scene_->objects()) {
            if (!obj.visible) continue;
            if (obj.id == scene_->selected_id()) {
                draw_bbox_highlight(vp, obj.world_aabb(), {1.0f, 0.76f, 0.24f});
            } else if (obj.id == scene_->secondary_id()) {
                draw_bbox_highlight(vp, obj.world_aabb(), {0.28f, 0.88f, 0.84f});
            } else if (scene_->is_selected(obj.id)) {
                draw_bbox_highlight(vp, obj.world_aabb(), {1.0f, 0.54f, 0.20f});
            }
        }
        if (scene_->selection_count() > 1) {
            draw_bbox_highlight(vp, scene_->selection_bounds(), {0.95f, 0.90f, 0.55f});
        }

        draw_gizmo(vp);
        draw_support_overlay(vp);
        draw_uv_light_gizmo(vp);
    }

    // Crisp HUD overlay & marquee box selection using QPainter
    QPainter p(this);
    p.setRenderHint(QPainter::TextAntialiasing);

    if (drag_kind_ == DragKind::BoxSelect && box_dragged_) {
        QRectF r = QRectF(box_start_, box_end_).normalized();
        p.fillRect(r, QColor(72, 152, 240, 48));
        QPen pen(QColor(115, 198, 255, 230), 1.5, Qt::DashLine);
        p.setPen(pen);
        p.drawRect(r);
    }

    QFont f("Sans", 9);
    p.setFont(f);

    QString tool_str = (tool_mode_ == ToolMode::Select)        ? "Select"
                     : (tool_mode_ == ToolMode::Move)          ? "Move (G)"
                     : (tool_mode_ == ToolMode::Rotate)        ? "Rotate (R)"
                     : (tool_mode_ == ToolMode::Scale)         ? "Scale (S)"
                     : (tool_mode_ == ToolMode::AddSupport)    ? "Add Supports [Manual]"
                                                               : "Delete Supports [Manual]";
    QString proj_str = orthographic_ ? "Ortho" : "Persp";
    QString plate_str = (build_plate_ == BuildPlatePreset::HalotR6)
                            ? "Halot R6 (82.62x130.56x160 mm)"
                            : "220x220 mm";
    QString sel_str = (scene_ && scene_->selection_count() > 1)
                          ? QString("  |  Selected: %1").arg(scene_->selection_count())
                          : QString();
    QString hud = QString("Tool: %1  |  View: %2  |  Plate: %3%4%5")
        .arg(tool_str)
        .arg(proj_str)
        .arg(plate_str)
        .arg(snap_to_grid_ ? QString("  |  Snap: %1 mm").arg(snap_step_mm_, 0, 'f', 1) : "")
        .arg(sel_str);

    QRect bg(10, 10, p.fontMetrics().horizontalAdvance(hud) + 20, 24);
    p.fillRect(bg, QColor(18, 22, 28, 185));
    p.setPen(QColor(220, 230, 242));
    p.drawText(bg.adjusted(10, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, hud);

    if (uv_overlay_enabled_ && uv_sim_.valid) {
        const int leg_w = 248;
        const int leg_h = 54;
        QRect lbg(width() - leg_w - 12, 10, leg_w, leg_h);
        p.fillRect(lbg, QColor(16, 18, 28, 205));
        p.setPen(QColor(135, 110, 235));
        p.drawRect(lbg);
        p.setPen(QColor(215, 205, 255));
        p.drawText(lbg.left() + 8, lbg.top() + 15,
            QString("UV 405nm @ (%1, %2, %3) mm  |  Eff %4 mW/cm²")
                .arg(uv_sim_.lamp_pos_mm.x, 0, 'f', 0)
                .arg(uv_sim_.lamp_pos_mm.y, 0, 'f', 0)
                .arg(uv_sim_.lamp_pos_mm.z, 0, 'f', 0)
                .arg(uv_sim_.effective_diy_uv_mw_cm2, 0, 'f', 1));
        // Gradient bar
        QRect bar(lbg.left() + 8, lbg.top() + 22, leg_w - 16, 12);
        QLinearGradient grad(bar.left(), bar.top(), bar.right(), bar.top());
        grad.setColorAt(0.00, QColor(24, 18, 42));
        grad.setColorAt(0.25, QColor(108, 30, 198));
        grad.setColorAt(0.50, QColor(26, 144, 245));
        grad.setColorAt(0.78, QColor(42, 235, 158));
        grad.setColorAt(1.00, QColor(255, 240, 72));
        p.fillRect(bar, grad);
        p.setPen(QColor(180, 194, 215));
        p.drawText(bar.left(), bar.bottom() + 14, "0 (Shadow)");
        p.drawText(bar.left() + bar.width() / 2 - 22, bar.bottom() + 14,
            QString("%1").arg(uv_sim_.heatmap_scale_max_mw * 0.5f, 0, 'f', 1));
        p.drawText(bar.right() - 56, bar.bottom() + 14,
            QString("%1 mW").arg(uv_sim_.heatmap_scale_max_mw, 0, 'f', 1));
    }

    QString controls = (tool_mode_ == ToolMode::AddSupport)
        ? "LMB on Red Overhang: Place Support  |  Ctrl+LMB: Delete Nearest Pin  |  MMB/Alt+LMB: Orbit  |  RMB: Pan"
        : (tool_mode_ == ToolMode::DeleteSupport)
        ? "LMB on Support Pillar: Delete Pin  |  MMB/Alt+LMB: Orbit  |  RMB: Pan  |  Esc/Q: Exit Support Mode"
        : "MMB/Alt+LMB: Orbit  |  RMB: Pan  |  LMB: Pick  |  Ctrl+LMB: Multi-Select  |  Shift+LMB: Add/CSG B  |  Drag Empty: Box Select";
    QRect cbg(10, height() - 30, p.fontMetrics().horizontalAdvance(controls) + 18, 22);
    p.fillRect(cbg, QColor(18, 22, 28, 165));
    p.setPen(QColor(170, 184, 200));
    p.drawText(cbg.adjusted(9, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, controls);
    p.end();
}

Ray ViewportWidget::screen_to_ray(const QPointF& pos) const {
    // Analytical camera ray generation (avoids float32 inv(proj*view) near/far cancellation!)
    const float w = static_cast<float>(std::max(1, width()));
    const float h = static_cast<float>(std::max(1, height()));
    const float aspect = w / h;
    const float nx = (2.0f * static_cast<float>(pos.x()) / w) - 1.0f;
    const float ny = 1.0f - (2.0f * static_cast<float>(pos.y()) / h);

    const Vec3 eye = camera_eye();
    const Vec3 forward = (target_ - eye).normalized();
    const Vec3 right = forward.cross({0.0f, 0.0f, 1.0f}).normalized();
    const Vec3 up = right.cross(forward).normalized();

    if (orthographic_) {
        const float half_h = distance_ * 0.42f;
        const float half_w = half_h * aspect;
        const Vec3 orig = eye + right * (nx * half_w) + up * (ny * half_h) - forward * 2000.0f;
        return {orig, forward};
    }

    const float tan_half_fov = std::tan(21.0f * kDegToRad); // fov_y = 42 deg
    const Vec3 dir = (forward + right * (nx * aspect * tan_half_fov) + up * (ny * tan_half_fov)).normalized();
    return {eye, dir};
}

QPointF ViewportWidget::world_to_screen(const Vec3& p, bool* visible) const {
    Mat4 vp = proj_matrix() * view_matrix();
    float x = vp.m[0] * p.x + vp.m[4] * p.y + vp.m[8] * p.z + vp.m[12];
    float y = vp.m[1] * p.x + vp.m[5] * p.y + vp.m[9] * p.z + vp.m[13];
    float w = vp.m[3] * p.x + vp.m[7] * p.y + vp.m[11] * p.z + vp.m[15];
    if (std::fabs(w) < 1e-6f) {
        if (visible) *visible = false;
        return {-1000, -1000};
    }
    if (visible) *visible = (w > 0.0f);
    float ndc_x = x / w;
    float ndc_y = y / w;
    return {
        (ndc_x * 0.5f + 0.5f) * static_cast<float>(width()),
        (0.5f - ndc_y * 0.5f) * static_cast<float>(height())
    };
}

int ViewportWidget::hit_test_gizmo(const QPointF& pos) const {
    if (!scene_ || tool_mode_ == ToolMode::Select ||
        tool_mode_ == ToolMode::AddSupport || tool_mode_ == ToolMode::DeleteSupport) return -1;
    Vec3 origin;
    if (!gizmo_origin(origin)) return -1;

    // Require at least one unlocked visible selected object
    bool any_unlocked = false;
    for (const SceneObject* o : scene_->selected_objects()) {
        if (o && o->visible && !o->locked) { any_unlocked = true; break; }
    }
    if (!any_unlocked) return -1;

    bool vis0 = false;
    QPointF s0 = world_to_screen(origin, &vis0);
    if (!vis0) return -1;

    float len = gizmo_world_length();
    Vec3 dirs[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    int best_axis = -1;
    float best_dist = 14.0f; // pixel pick tolerance

    for (int a = 0; a < 3; ++a) {
        bool vis1 = false;
        QPointF s1 = world_to_screen(origin + dirs[a] * len, &vis1);
        if (!vis1) continue;
        float d = point_to_segment_dist_2d(pos, s0, s1);
        if (d < best_dist) {
            best_dist = d;
            best_axis = a;
        }
    }
    return best_axis;
}

void ViewportWidget::mousePressEvent(QMouseEvent* event) {
    setFocus();
    last_mouse_ = event->position();

    const bool alt = (event->modifiers() & Qt::AltModifier);
    const bool shift = (event->modifiers() & Qt::ShiftModifier);

    if (event->button() == Qt::MiddleButton && shift) {
        drag_kind_ = DragKind::Pan;
        return;
    }
    if (event->button() == Qt::MiddleButton || (event->button() == Qt::LeftButton && alt)) {
        drag_kind_ = DragKind::Orbit;
        return;
    }
    if (event->button() == Qt::RightButton) {
        drag_kind_ = DragKind::Pan;
        return;
    }

    if (event->button() == Qt::LeftButton && scene_) {
        const bool ctrl = (event->modifiers() & Qt::ControlModifier);

        // Chitubox-style Manual Support Editing modes
        if (tool_mode_ == ToolMode::DeleteSupport || (tool_mode_ == ToolMode::AddSupport && ctrl)) {
            Ray ray = screen_to_ray(event->position());
            float pick_tol = std::clamp(distance_ * 0.028f, 2.0f, 10.0f);
            if (const SceneObject* target = scene_->resolve_support_target(scene_->selected_id())) {
                int idx = find_closest_support_pin(target->support_pins, ray, pick_tol);
                if (idx >= 0) {
                    uint64_t pid = target->support_pins[static_cast<std::size_t>(idx)].id;
                    sup_del_model_id_ = 0;
                    sup_del_pin_idx_ = -1;
                    emit support_delete_requested(target->id, pid);
                    update();
                    return;
                }
            }
            // Also check all models in scene if none selected
            for (const auto& o : scene_->objects()) {
                if (o.is_support_mesh || o.support_pins.empty()) continue;
                int idx = find_closest_support_pin(o.support_pins, ray, pick_tol);
                if (idx >= 0) {
                    uint64_t pid = o.support_pins[static_cast<std::size_t>(idx)].id;
                    sup_del_model_id_ = 0;
                    sup_del_pin_idx_ = -1;
                    emit support_delete_requested(o.id, pid);
                    update();
                    return;
                }
            }
            return;
        }

        if (tool_mode_ == ToolMode::AddSupport) {
            Ray ray = screen_to_ray(event->position());
            ScenePickResult pick = scene_->pick(ray, true /*ignore_support_meshes*/);
            if (pick.hit) {
                emit support_add_requested(pick.object_id, pick.hit_info.point, pick.hit_info.normal);
                update();
            } else {
                emit status_message("Click directly on a model surface (red overhangs) to place a manual support.");
            }
            return;
        }

        int axis = hit_test_gizmo(event->position());
        if (axis >= 0) {
            drag_items_.clear();
            for (SceneObject* o : scene_->selected_objects()) {
                if (o && o->visible && !o->locked) {
                    drag_items_.push_back({o->id, o->position, o->rotation_deg, o->scale});
                }
            }
            if (!drag_items_.empty()) {
                QString act = (tool_mode_ == ToolMode::Move) ? "Move"
                            : (tool_mode_ == ToolMode::Rotate) ? "Rotate" : "Scale";
                std::string label = (drag_items_.size() == 1)
                    ? (act.toStdString() + " " + scene_->find(drag_items_[0].id)->name)
                    : (act.toStdString() + " " + std::to_string(drag_items_.size()) + " objects");
                scene_->push_undo_state(label);
                drag_kind_ = DragKind::Gizmo;
                active_axis_ = axis;
                gizmo_origin(drag_pivot_);
                drag_start_param_ = 0.0f;
                update();
                return;
            }
        }

        // AVX raycast object picking (supports Ctrl+Click toggle multi-select, Shift+Click add/CSG B, and Box Select)
        Ray ray = screen_to_ray(event->position());
        ScenePickResult pick = scene_->pick(ray);
        if (pick.hit) {
            if (ctrl) {
                scene_->toggle_selected(pick.object_id);
                emit status_message(QString("Selection: %1 object(s) selected")
                                        .arg(scene_->selection_count()));
            } else if (shift) {
                if (pick.object_id != scene_->selected_id()) {
                    scene_->add_to_selection(pick.object_id, false /*keep primary A, set secondary B*/);
                    if (auto* o = scene_->find(pick.object_id)) {
                        emit status_message(QString("Added '%1' to selection (CSG B, %2 selected)")
                                                .arg(QString::fromStdString(o->name))
                                                .arg(scene_->selection_count()));
                    }
                }
            } else {
                scene_->set_selected(pick.object_id);
                if (auto* o = scene_->find(pick.object_id)) {
                    emit status_message(QString("Selected '%1' (AVX ray hit tri #%2)")
                                            .arg(QString::fromStdString(o->name))
                                            .arg(pick.hit_info.triangle_index));
                }
            }
            emit selection_changed();
            update();
        } else {
            // Start marquee box-select drag (plain click release without drag clears selection)
            drag_kind_ = DragKind::BoxSelect;
            box_start_ = event->position();
            box_end_ = box_start_;
            box_additive_ = (ctrl || shift);
            box_dragged_ = false;
            update();
        }
    }
}

void ViewportWidget::mouseMoveEvent(QMouseEvent* event) {
    QPointF delta = event->position() - last_mouse_;

    if (drag_kind_ == DragKind::Orbit) {
        yaw_deg_   -= static_cast<float>(delta.x()) * 0.42f;
        pitch_deg_ += static_cast<float>(delta.y()) * 0.42f;
        pitch_deg_ = std::clamp(pitch_deg_, -89.0f, 89.0f);
        last_mouse_ = event->position();
        update();
        return;
    }

    if (drag_kind_ == DragKind::Pan) {
        Vec3 eye = camera_eye();
        Vec3 forward = (target_ - eye).normalized();
        Vec3 right = forward.cross({0.0f, 0.0f, 1.0f}).normalized();
        Vec3 up = right.cross(forward).normalized();
        float scale = distance_ * 0.0014f;
        target_ -= right * (static_cast<float>(delta.x()) * scale);
        target_ += up    * (static_cast<float>(delta.y()) * scale);
        last_mouse_ = event->position();
        update();
        return;
    }

    if (drag_kind_ == DragKind::BoxSelect) {
        box_end_ = event->position();
        if (std::hypot(box_end_.x() - box_start_.x(), box_end_.y() - box_start_.y()) > 5.0) {
            box_dragged_ = true;
        }
        last_mouse_ = event->position();
        update();
        return;
    }

    if (drag_kind_ == DragKind::Gizmo && scene_ && active_axis_ >= 0 && !drag_items_.empty()) {
        Vec3 dirs[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        QPointF s0 = world_to_screen(drag_pivot_);
        QPointF s1 = world_to_screen(drag_pivot_ + dirs[active_axis_] * gizmo_world_length());
        QPointF axis_2d = s1 - s0;
        double axis_px = std::hypot(axis_2d.x(), axis_2d.y());
        float proj_px = 0.0f;
        if (axis_px > 2.0) {
            proj_px = static_cast<float>((delta.x() * axis_2d.x() + delta.y() * axis_2d.y()) / axis_px);
        } else {
            proj_px = static_cast<float>(delta.x() - delta.y());
        }
        drag_start_param_ += proj_px;

        const bool multi = (drag_items_.size() > 1);
        if (tool_mode_ == ToolMode::Move) {
            float mm_per_px = gizmo_world_length() / std::max(25.0f, static_cast<float>(axis_px));
            float d_mm = drag_start_param_ * mm_per_px;
            if (snap_to_grid_ && snap_step_mm_ > 0.0f) {
                d_mm = std::round(d_mm / snap_step_mm_) * snap_step_mm_;
            }
            Vec3 shift_vec = dirs[active_axis_] * d_mm;
            for (const auto& item : drag_items_) {
                if (auto* obj = scene_->find(item.id)) {
                    obj->position = item.pos + shift_vec;
                    // Visually translate attached support mesh in real time during XY move
                    if (active_axis_ == 0 || active_axis_ == 1) {
                        if (auto* sup = scene_->find_support_object_for(item.id)) {
                            sup->position = {shift_vec.x, shift_vec.y, 0.0f};
                        }
                    }
                }
            }
        } else if (tool_mode_ == ToolMode::Rotate) {
            float deg = drag_start_param_ * 0.65f;
            if (snap_to_grid_) deg = std::round(deg / 5.0f) * 5.0f;
            float rad = deg * kDegToRad;
            Mat4 rmat = (active_axis_ == 0) ? Mat4::rotation_x(rad)
                      : (active_axis_ == 1) ? Mat4::rotation_y(rad)
                                            : Mat4::rotation_z(rad);
            for (const auto& item : drag_items_) {
                if (auto* obj = scene_->find(item.id)) {
                    obj->rotation_deg = item.rot;
                    if (active_axis_ == 0) obj->rotation_deg.x += deg;
                    else if (active_axis_ == 1) obj->rotation_deg.y += deg;
                    else obj->rotation_deg.z += deg;
                    if (multi) {
                        obj->position = drag_pivot_ + rmat.transform_dir(item.pos - drag_pivot_);
                    }
                }
            }
        } else if (tool_mode_ == ToolMode::Scale) {
            float factor = std::max(0.05f, 1.0f + drag_start_param_ * 0.008f);
            if (snap_to_grid_) factor = std::max(0.1f, std::round(factor * 10.0f) / 10.0f);
            for (const auto& item : drag_items_) {
                if (auto* obj = scene_->find(item.id)) {
                    obj->scale = item.scale;
                    if (active_axis_ == 0) obj->scale.x *= factor;
                    else if (active_axis_ == 1) obj->scale.y *= factor;
                    else obj->scale.z *= factor;
                    if (multi) {
                        Vec3 rel = item.pos - drag_pivot_;
                        if (active_axis_ == 0) rel.x *= factor;
                        else if (active_axis_ == 1) rel.y *= factor;
                        else rel.z *= factor;
                        obj->position = drag_pivot_ + rel;
                    }
                }
            }
        }

        last_mouse_ = event->position();
        emit transform_changed();
        update();
        return;
    }

    // Live hover preview for manual support modes
    if (scene_ && tool_mode_ == ToolMode::AddSupport) {
        Ray ray = screen_to_ray(event->position());
        ScenePickResult pick = scene_->pick(ray, true);
        sup_hover_valid_ = pick.hit;
        sup_hover_routed_ = false;
        if (pick.hit) {
            sup_hover_obj_id_ = pick.object_id;
            sup_hover_pos_ = pick.hit_info.point;
            sup_hover_normal_ = pick.hit_info.normal;
            if (const SceneObject* target = scene_->resolve_support_target(pick.object_id)) {
                sup_hover_routed_ = build_support_pin(
                    target->mesh, target->world_matrix(),
                    sup_hover_pos_, sup_hover_normal_,
                    preview_sup_settings_, true /*manual preview*/, 0, sup_hover_pin_);
            }
        }
        update();
        return;
    }
    if (scene_ && tool_mode_ == ToolMode::DeleteSupport) {
        Ray ray = screen_to_ray(event->position());
        sup_del_model_id_ = 0;
        sup_del_pin_idx_ = -1;
        // Scale tolerance with camera distance so thin pins stay easy to hover from any zoom level
        float pick_tol = std::clamp(distance_ * 0.028f, 2.0f, 10.0f);
        for (const auto& o : scene_->objects()) {
            if (o.is_support_mesh || !o.visible || o.support_pins.empty()) continue;
            int idx = find_closest_support_pin(o.support_pins, ray, pick_tol);
            if (idx >= 0) {
                sup_del_model_id_ = o.id;
                sup_del_pin_idx_ = idx;
                break;
            }
        }
        update();
        return;
    }

    // Hover feedback for gizmo axes
    int h = hit_test_gizmo(event->position());
    if (h != hovered_axis_) {
        hovered_axis_ = h;
        setCursor(h >= 0 ? Qt::SizeAllCursor : Qt::ArrowCursor);
        update();
    }
}

void ViewportWidget::mouseReleaseEvent(QMouseEvent* event) {
    Q_UNUSED(event);
    if (drag_kind_ == DragKind::Gizmo) {
        if (scene_ && tool_mode_ == ToolMode::Move && (active_axis_ == 0 || active_axis_ == 1)) {
            for (const auto& item : drag_items_) {
                if (const auto* obj = scene_->find(item.id)) {
                    float dx = obj->position.x - item.pos.x;
                    float dy = obj->position.y - item.pos.y;
                    scene_->translate_supports_xy(item.id, dx, dy);
                }
            }
        }
        drag_items_.clear();
        emit scene_mutated();
    } else if (drag_kind_ == DragKind::BoxSelect && scene_) {
        if (!box_dragged_) {
            if (!box_additive_) {
                scene_->clear_selection();
                emit selection_changed();
            }
        } else {
            QRectF sel_rect = QRectF(box_start_, box_end_).normalized();
            std::vector<uint64_t> hits;
            for (const auto& obj : scene_->objects()) {
                if (!obj.visible || obj.is_support_mesh || obj.mesh.empty()) continue;
                AABB wb = obj.world_aabb();
                if (!wb.valid()) continue;
                const Vec3& mn = wb.min_pt;
                const Vec3& mx = wb.max_pt;
                double min_sx = 1e9, max_sx = -1e9, min_sy = 1e9, max_sy = -1e9;
                bool any_vis = false;
                for (int c = 0; c < 9; ++c) {
                    Vec3 pt = (c == 8) ? wb.center()
                                       : Vec3{(c & 1) ? mx.x : mn.x,
                                              (c & 2) ? mx.y : mn.y,
                                              (c & 4) ? mx.z : mn.z};
                    bool vis = false;
                    QPointF sp = world_to_screen(pt, &vis);
                    if (vis) {
                        any_vis = true;
                        min_sx = std::min(min_sx, sp.x());
                        max_sx = std::max(max_sx, sp.x());
                        min_sy = std::min(min_sy, sp.y());
                        max_sy = std::max(max_sy, sp.y());
                    }
                }
                if (any_vis) {
                    QRectF proj_rect(QPointF(min_sx, min_sy), QPointF(max_sx, max_sy));
                    if (sel_rect.intersects(proj_rect)) {
                        hits.push_back(obj.id);
                    }
                }
            }

            if (box_additive_) {
                for (uint64_t id : hits) scene_->add_to_selection(id, true);
            } else {
                scene_->set_selected_ids(hits);
            }
            emit status_message(QString("Box-selected %1 object(s).").arg(scene_->selection_count()));
            emit selection_changed();
        }
    }
    drag_kind_ = DragKind::None;
    box_dragged_ = false;
    active_axis_ = -1;
    update();
}

void ViewportWidget::wheelEvent(QWheelEvent* event) {
    float steps = static_cast<float>(event->angleDelta().y()) / 120.0f;
    float factor = std::pow(0.88f, steps);
    distance_ = std::clamp(distance_ * factor, 8.0f, 6000.0f);
    update();
}

} // namespace sandyr6
