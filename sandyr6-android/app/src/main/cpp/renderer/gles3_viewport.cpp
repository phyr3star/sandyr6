#include "renderer/gles3_viewport.hpp"

#include <GLES3/gl3.h>
#include <android/log.h>

#include <algorithm>
#include <cmath>
#include <unordered_set>
#include <vector>

namespace sandyr6::android_gfx {

namespace {
constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
constexpr const char* kLogTag = "SANDYR6_GLES3";

const char* kMeshVertES3 = R"GLSL(#version 300 es
precision highp float;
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

const char* kMeshFragES3 = R"GLSL(#version 300 es
precision highp float;
in vec3 vWorldPos;
in vec3 vNormal;

uniform vec3 uColor;
uniform vec3 uCamPos;
uniform int uMode;          // 0=Solid, 2=XRay, 3=Normals
uniform float uSelected;    // 0.0=none, 1.0=primary, 0.5=secondary
uniform float uOverhangCos; // > -1.5 enables Chitubox red overhang highlight

out vec4 FragColor;

void main() {
    vec3 N = normalize(vNormal);
    bool back = !gl_FrontFacing;
    if (back) N = -N;

    if (uMode == 3) {
        FragColor = back ? vec4(0.95, 0.15, 0.12, 1.0) : vec4(N * 0.5 + 0.5, 1.0);
        return;
    }

    vec3 V = normalize(uCamPos - vWorldPos);
    vec3 keyDir  = normalize(vec3(0.55, -0.45, 0.72));
    vec3 fillDir = normalize(vec3(-0.65, 0.55, 0.35));

    float keyDiff  = max(dot(N, keyDir), 0.0);
    float fillDiff = max(dot(N, fillDir), 0.0);
    float hemi     = 0.5 + 0.5 * N.z;
    vec3 H = normalize(keyDir + V);
    float spec = pow(max(dot(N, H), 0.0), 36.0) * 0.28;
    float rim  = pow(1.0 - max(dot(N, V), 0.0), 3.0) * 0.16;

    vec3 baseCol = uColor;
    if (back) baseCol = mix(baseCol, vec3(0.75, 0.22, 0.22), 0.55);
    if (uOverhangCos > -1.5 && N.z < uOverhangCos && vWorldPos.z > 0.35) {
        baseCol = mix(baseCol, vec3(0.96, 0.18, 0.14), 0.78);
    }

    vec3 ambient = mix(vec3(0.14, 0.16, 0.20), vec3(0.28, 0.31, 0.36), hemi);
    vec3 lit = baseCol * (ambient + keyDiff * 0.72 + fillDiff * 0.26) + vec3(spec + rim);

    if (uSelected > 0.75) lit = mix(lit, vec3(1.0, 0.78, 0.28), rim * 1.4 + 0.08);
    else if (uSelected > 0.25) lit = mix(lit, vec3(0.32, 0.90, 0.85), rim * 1.1 + 0.05);

    FragColor = vec4(lit, (uMode == 2) ? 0.42 : 1.0);
}
)GLSL";

const char* kLineVertES3 = R"GLSL(#version 300 es
precision highp float;
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aColor;
uniform mat4 uVP;
out vec3 vColor;
void main() {
    vColor = aColor;
    gl_Position = uVP * vec4(aPos, 1.0);
}
)GLSL";

const char* kLineFragES3 = R"GLSL(#version 300 es
precision highp float;
in vec3 vColor;
out vec4 FragColor;
void main() {
    FragColor = vec4(vColor, 1.0);
}
)GLSL";

const char* kUvHeatVertES3 = R"GLSL(#version 300 es
precision highp float;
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

const char* kUvHeatFragES3 = R"GLSL(#version 300 es
precision highp float;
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

GLuint compile_shader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "Shader compile error: %s", log);
    }
    return s;
}

GLuint link_program(const char* vs_src, const char* fs_src) {
    GLuint vs = compile_shader(GL_VERTEX_SHADER, vs_src);
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, fs_src);
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    return prog;
}

void push_line(std::vector<float>& buf, const Vec3& a, const Vec3& b, const Vec3& col) {
    buf.push_back(a.x); buf.push_back(a.y); buf.push_back(a.z);
    buf.push_back(col.x); buf.push_back(col.y); buf.push_back(col.z);
    buf.push_back(b.x); buf.push_back(b.y); buf.push_back(b.z);
    buf.push_back(col.x); buf.push_back(col.y); buf.push_back(col.z);
}
} // namespace

Gles3Viewport::Gles3Viewport(Scene* scene) : scene_(scene) {}
Gles3Viewport::~Gles3Viewport() { release_gl_resources(); }

void Gles3Viewport::release_gl_resources() {
    for (auto& [id, buf] : gpu_meshes_) {
        if (buf.vbo) glDeleteBuffers(1, &buf.vbo);
        if (buf.vao) glDeleteVertexArrays(1, &buf.vao);
    }
    gpu_meshes_.clear();
    if (grid_vbo_) { glDeleteBuffers(1, &grid_vbo_); grid_vbo_ = 0; }
    if (grid_vao_) { glDeleteVertexArrays(1, &grid_vao_); grid_vao_ = 0; }
    if (uv_heat_vbo_) { glDeleteBuffers(1, &uv_heat_vbo_); uv_heat_vbo_ = 0; }
    if (uv_heat_vao_) { glDeleteVertexArrays(1, &uv_heat_vao_); uv_heat_vao_ = 0; }
    if (uv_line_vbo_) { glDeleteBuffers(1, &uv_line_vbo_); uv_line_vbo_ = 0; }
    if (uv_line_vao_) { glDeleteVertexArrays(1, &uv_line_vao_); uv_line_vao_ = 0; }
    if (mesh_prog_) { glDeleteProgram(mesh_prog_); mesh_prog_ = 0; }
    if (uv_mesh_prog_) { glDeleteProgram(uv_mesh_prog_); uv_mesh_prog_ = 0; }
    if (line_prog_) { glDeleteProgram(line_prog_); line_prog_ = 0; }
}

void Gles3Viewport::on_surface_created() {
    gpu_meshes_.clear();
    uv_heat_vao_ = 0; uv_heat_vbo_ = 0; uv_heat_vert_count_ = 0; uv_heat_dirty_ = true;
    uv_line_vao_ = 0; uv_line_vbo_ = 0;
    const char* rend = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    const char* ver  = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    gpu_info_ = std::string(rend ? rend : "Mali-G615") + " | " + (ver ? ver : "GLES 3.2");

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    setup_shaders();
    setup_grid();
}

void Gles3Viewport::setup_shaders() {
    mesh_prog_    = link_program(kMeshVertES3, kMeshFragES3);
    uv_mesh_prog_ = link_program(kUvHeatVertES3, kUvHeatFragES3);
    line_prog_    = link_program(kLineVertES3, kLineFragES3);
}

void Gles3Viewport::setup_grid() {
    std::vector<float> verts;
    const float hx = 82.62f * 0.5f;
    const float hy = 130.56f * 0.5f;
    const float hz = 160.0f;
    const Vec3 minor_col{0.23f, 0.25f, 0.29f};
    const Vec3 major_col{0.34f, 0.37f, 0.43f};
    const Vec3 border_col{0.46f, 0.56f, 0.72f};
    const Vec3 vol_col{0.26f, 0.34f, 0.46f};

    for (int x = -40; x <= 40; x += 10) {
        if (x == 0) continue;
        push_line(verts, {static_cast<float>(x), -hy, 0.0f}, {static_cast<float>(x), hy, 0.0f},
                  (x % 20 == 0) ? major_col : minor_col);
    }
    for (int y = -60; y <= 60; y += 10) {
        if (y == 0) continue;
        push_line(verts, {-hx, static_cast<float>(y), 0.0f}, {hx, static_cast<float>(y), 0.0f},
                  (y % 20 == 0) ? major_col : minor_col);
    }
    // Halot R6 build plate + 160 mm volume cage
    push_line(verts, {-hx,-hy,0},{hx,-hy,0}, border_col);
    push_line(verts, { hx,-hy,0},{hx, hy,0}, border_col);
    push_line(verts, { hx, hy,0},{-hx,hy,0}, border_col);
    push_line(verts, {-hx, hy,0},{-hx,-hy,0}, border_col);
    push_line(verts, {-hx,-hy,hz},{hx,-hy,hz}, vol_col);
    push_line(verts, { hx,-hy,hz},{hx, hy,hz}, vol_col);
    push_line(verts, { hx, hy,hz},{-hx,hy,hz}, vol_col);
    push_line(verts, {-hx, hy,hz},{-hx,-hy,hz}, vol_col);
    push_line(verts, {-hx,-hy,0},{-hx,-hy,hz}, vol_col);
    push_line(verts, { hx,-hy,0},{ hx,-hy,hz}, vol_col);
    push_line(verts, { hx, hy,0},{ hx, hy,hz}, vol_col);
    push_line(verts, {-hx, hy,0},{-hx, hy,hz}, vol_col);
    // Axes
    push_line(verts, {0,0,0}, {hx,0,0}, {0.90f, 0.28f, 0.28f});
    push_line(verts, {0,0,0}, {0,hy,0}, {0.30f, 0.84f, 0.38f});
    push_line(verts, {0,0,0}, {0,0,40}, {0.32f, 0.56f, 0.96f});

    grid_vert_count_ = static_cast<int32_t>(verts.size() / 6);
    glGenVertexArrays(1, &grid_vao_);
    glGenBuffers(1, &grid_vbo_);
    glBindVertexArray(grid_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, grid_vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(float)),
                 verts.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), nullptr);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float),
                          reinterpret_cast<void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);
}

void Gles3Viewport::on_surface_changed(int width, int height) {
    width_ = std::max(1, width);
    height_ = std::max(1, height);
    glViewport(0, 0, width_, height_);
}

void Gles3Viewport::ensure_mesh_uploaded(const SceneObject& obj, bool flat) {
    auto& buf = gpu_meshes_[obj.id];
    if (buf.vao != 0 && buf.revision == obj.mesh.revision && buf.flat_normals == flat) return;

    const Mesh& m = obj.mesh;
    const std::size_t nt = m.triangle_count();
    std::vector<float> interleaved(nt * 18);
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
            dst[k * 6 + 3] = (flat || !has_vn) ? fnx : m.vnx[v];
            dst[k * 6 + 4] = (flat || !has_vn) ? fny : m.vny[v];
            dst[k * 6 + 5] = (flat || !has_vn) ? fnz : m.vnz[v];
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

    buf.vertex_count = static_cast<int32_t>(nt * 3);
    buf.revision = m.revision;
    buf.flat_normals = flat;
}

void Gles3Viewport::ensure_uv_heatmap_uploaded(const SceneObject& obj) {
    if (!uv_heat_dirty_ && uv_heat_vao_ != 0 && uv_heat_vert_count_ == static_cast<int32_t>(obj.mesh.triangle_count() * 3)) {
        return;
    }
    const Mesh& m = obj.mesh;
    const std::size_t nt = m.triangle_count();
    if (nt == 0 || uv_sim_.tri_heatmap_rgb.size() != nt) {
        uv_heat_vert_count_ = 0;
        uv_heat_dirty_ = false;
        return;
    }
    std::vector<float> interleaved(nt * 27);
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
    if (uv_heat_vao_ == 0) {
        glGenVertexArrays(1, &uv_heat_vao_);
        glGenBuffers(1, &uv_heat_vbo_);
    }
    glBindVertexArray(uv_heat_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, uv_heat_vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(interleaved.size() * sizeof(float)),
                 interleaved.data(), GL_DYNAMIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 9 * sizeof(float), nullptr);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 9 * sizeof(float), reinterpret_cast<void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, 9 * sizeof(float), reinterpret_cast<void*>(6 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glBindVertexArray(0);
    uv_heat_vert_count_ = static_cast<int32_t>(nt * 3);
    uv_heat_dirty_ = false;
}

void Gles3Viewport::draw_uv_light_gizmo(const Mat4& vp) {
    if (!uv_overlay_enabled_ || !uv_sim_.valid || !line_prog_) return;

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
    const float r = std::clamp(distance_ * 0.036f, 4.0f, 10.0f);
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

    push_line(lines, lamp, aim, uv_core);
    const float cone_len = std::clamp(dist * 0.78f, 12.0f, 160.0f);
    const float cone_rad = std::min(cone_len * std::tan(std::clamp(uv_sim_.beam_half_angle_deg, 12.0f, 75.0f) * kDegToRad), 110.0f);
    const Vec3 cone_center = lamp + dir * cone_len;
    for (int i = 0; i < kSegs; ++i) {
        float a0 = 6.2831853f * static_cast<float>(i) / kSegs;
        float a1 = 6.2831853f * static_cast<float>(i + 1) / kSegs;
        Vec3 p0 = cone_center + right * (cone_rad * std::cos(a0)) + up * (cone_rad * std::sin(a0));
        Vec3 p1 = cone_center + right * (cone_rad * std::cos(a1)) + up * (cone_rad * std::sin(a1));
        push_line(lines, p0, p1, uv_cone);
        if (i % 3 == 0) push_line(lines, lamp, p0, uv_cone);
    }

    const Vec3 floor_pt{lamp.x, lamp.y, 0.0f};
    push_line(lines, lamp, floor_pt, uv_drop);
    push_line(lines, floor_pt - Vec3{5.0f, 0, 0}, floor_pt + Vec3{5.0f, 0, 0}, uv_drop);
    push_line(lines, floor_pt - Vec3{0, 5.0f, 0}, floor_pt + Vec3{0, 5.0f, 0}, uv_drop);

    if (uv_sim_.turntable_360) {
        float orb_r = std::hypot(lamp.x - aim.x, lamp.y - aim.y);
        if (orb_r > 2.0f) {
            constexpr int kOrb = 36;
            for (int i = 0; i < kOrb; i += 2) {
                float a0 = 6.2831853f * static_cast<float>(i) / kOrb;
                float a1 = 6.2831853f * static_cast<float>(i + 1) / kOrb;
                push_line(lines,
                    {aim.x + orb_r * std::cos(a0), aim.y + orb_r * std::sin(a0), lamp.z},
                    {aim.x + orb_r * std::cos(a1), aim.y + orb_r * std::sin(a1), lamp.z},
                    {0.26f, 0.90f, 0.72f});
            }
        }
    }

    if (uv_line_vao_ == 0) {
        glGenVertexArrays(1, &uv_line_vao_);
        glGenBuffers(1, &uv_line_vbo_);
    }
    glUseProgram(line_prog_);
    glUniformMatrix4fv(glGetUniformLocation(line_prog_, "uVP"), 1, GL_FALSE, vp.m);
    glBindVertexArray(uv_line_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, uv_line_vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(lines.size() * sizeof(float)),
                 lines.data(), GL_DYNAMIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), nullptr);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(lines.size() / 6));
    glBindVertexArray(0);
}

void Gles3Viewport::prune_unused_buffers() {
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

Vec3 Gles3Viewport::camera_eye() const {
    float yaw = yaw_deg_ * kDegToRad;
    float pitch = pitch_deg_ * kDegToRad;
    float cp = std::cos(pitch);
    return target_ + Vec3{distance_ * cp * std::cos(yaw),
                          distance_ * cp * std::sin(yaw),
                          distance_ * std::sin(pitch)};
}

Mat4 Gles3Viewport::view_matrix() const {
    return Mat4::look_at(camera_eye(), target_, {0.0f, 0.0f, 1.0f});
}

Mat4 Gles3Viewport::proj_matrix() const {
    float aspect = static_cast<float>(width_) / static_cast<float>(height_);
    return Mat4::perspective(42.0f * kDegToRad, aspect, 0.5f, 10000.0f);
}

void Gles3Viewport::on_draw_frame() {
    glClearColor(0.115f, 0.128f, 0.152f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    Mat4 vp = proj_matrix() * view_matrix();
    Vec3 cam = camera_eye();

    // Draw Halot R6 build plate grid
    if (line_prog_ && grid_vert_count_ > 0) {
        glUseProgram(line_prog_);
        glUniformMatrix4fv(glGetUniformLocation(line_prog_, "uVP"), 1, GL_FALSE, vp.m);
        glBindVertexArray(grid_vao_);
        glDrawArrays(GL_LINES, 0, grid_vert_count_);
        glBindVertexArray(0);
    }

    if (!scene_ || !mesh_prog_) return;
    prune_unused_buffers();

    glUseProgram(mesh_prog_);
    GLint loc_mvp   = glGetUniformLocation(mesh_prog_, "uMVP");
    GLint loc_model = glGetUniformLocation(mesh_prog_, "uModel");
    GLint loc_nmat  = glGetUniformLocation(mesh_prog_, "uNormalMat");
    GLint loc_color = glGetUniformLocation(mesh_prog_, "uColor");
    GLint loc_cam   = glGetUniformLocation(mesh_prog_, "uCamPos");
    GLint loc_mode  = glGetUniformLocation(mesh_prog_, "uMode");
    GLint loc_sel   = glGetUniformLocation(mesh_prog_, "uSelected");
    GLint loc_ovh   = glGetUniformLocation(mesh_prog_, "uOverhangCos");

    glUniform3f(loc_cam, cam.x, cam.y, cam.z);
    const bool use_flat = (shading_mode_ == ShadingMode::SolidFlat);
    const float ovh_cos = -std::cos(std::clamp(overhang_angle_deg_, 5.0f, 85.0f) * kDegToRad);
    int mode_i = (shading_mode_ == ShadingMode::XRay) ? 2 : (shading_mode_ == ShadingMode::Normals ? 3 : 0);
    if (shading_mode_ == ShadingMode::XRay) glDepthMask(GL_FALSE);

    for (const auto& obj : scene_->objects()) {
        if (!obj.visible || obj.mesh.empty()) continue;
        const bool render_uv_heat = uv_overlay_enabled_ && uv_sim_.valid &&
                                    obj.id == uv_sim_.object_id &&
                                    uv_sim_.tri_heatmap_rgb.size() == obj.mesh.triangle_count();
        if (render_uv_heat) continue;
        ensure_mesh_uploaded(obj, use_flat);
        const auto& buf = gpu_meshes_[obj.id];
        if (buf.vertex_count == 0) continue;

        Mat4 model = obj.world_matrix();
        Mat4 mvp = vp * model;
        Mat4 norm4 = model.inverted().transposed();
        float nmat[9] = {
            norm4.m[0], norm4.m[1], norm4.m[2],
            norm4.m[4], norm4.m[5], norm4.m[6],
            norm4.m[8], norm4.m[9], norm4.m[10]
        };
        float sel = (obj.id == scene_->selected_id()) ? 1.0f
                  : (scene_->is_selected(obj.id) ? 0.8f
                  : (obj.id == scene_->secondary_id() ? 0.5f : 0.0f));

        glUniformMatrix4fv(loc_mvp, 1, GL_FALSE, mvp.m);
        glUniformMatrix4fv(loc_model, 1, GL_FALSE, model.m);
        glUniformMatrix3fv(loc_nmat, 1, GL_FALSE, nmat);
        glUniform3f(loc_color, obj.color[0], obj.color[1], obj.color[2]);
        glUniform1i(loc_mode, mode_i);
        glUniform1f(loc_sel, sel);
        glUniform1f(loc_ovh, (overhang_highlight_ && !obj.is_support_mesh) ? ovh_cos : -2.0f);

        glBindVertexArray(buf.vao);
        glDrawArrays(GL_TRIANGLES, 0, buf.vertex_count);
        glBindVertexArray(0);
    }

    if (shading_mode_ == ShadingMode::XRay) glDepthMask(GL_TRUE);

    // Draw UV Irradiance Heatmap mesh & 3D UV Light Source Gizmo
    if (uv_overlay_enabled_ && uv_sim_.valid) {
        if (const SceneObject* uv_obj = scene_->find(uv_sim_.object_id)) {
            if (uv_obj->visible && !uv_obj->mesh.empty() &&
                uv_sim_.tri_heatmap_rgb.size() == uv_obj->mesh.triangle_count() && uv_mesh_prog_) {
                ensure_uv_heatmap_uploaded(*uv_obj);
                if (uv_heat_vert_count_ > 0) {
                    Mat4 model = uv_obj->world_matrix();
                    Mat4 mvp = vp * model;
                    Mat4 norm4 = model.inverted().transposed();
                    float nmat[9] = {
                        norm4.m[0], norm4.m[1], norm4.m[2],
                        norm4.m[4], norm4.m[5], norm4.m[6],
                        norm4.m[8], norm4.m[9], norm4.m[10]
                    };
                    glUseProgram(uv_mesh_prog_);
                    glUniformMatrix4fv(glGetUniformLocation(uv_mesh_prog_, "uMVP"), 1, GL_FALSE, mvp.m);
                    glUniformMatrix4fv(glGetUniformLocation(uv_mesh_prog_, "uModel"), 1, GL_FALSE, model.m);
                    glUniformMatrix3fv(glGetUniformLocation(uv_mesh_prog_, "uNormalMat"), 1, GL_FALSE, nmat);
                    glUniform3f(glGetUniformLocation(uv_mesh_prog_, "uCamPos"), cam.x, cam.y, cam.z);
                    glBindVertexArray(uv_heat_vao_);
                    glDrawArrays(GL_TRIANGLES, 0, uv_heat_vert_count_);
                    glBindVertexArray(0);
                }
            }
        }
        draw_uv_light_gizmo(vp);
    }
}

void Gles3Viewport::orbit(float dx_px, float dy_px) {
    yaw_deg_   -= dx_px * 0.35f;
    pitch_deg_ = std::clamp(pitch_deg_ + dy_px * 0.35f, -89.0f, 89.0f);
}

void Gles3Viewport::pan(float dx_px, float dy_px) {
    Vec3 eye = camera_eye();
    Vec3 forward = (target_ - eye).normalized();
    Vec3 right = forward.cross({0.0f, 0.0f, 1.0f}).normalized();
    Vec3 up = right.cross(forward).normalized();
    float s = distance_ * 0.0012f;
    target_ -= right * (dx_px * s);
    target_ += up * (dy_px * s);
}

void Gles3Viewport::zoom(float scale_factor) {
    if (scale_factor > 0.05f) {
        distance_ = std::clamp(distance_ / scale_factor, 10.0f, 4000.0f);
    }
}

void Gles3Viewport::frame_all() {
    if (!scene_) return;
    AABB b = scene_->scene_bounds();
    if (b.valid()) {
        target_ = b.center();
        distance_ = std::clamp(b.size().length() * 1.4f, 30.0f, 3000.0f);
    } else {
        target_ = {0.0f, 0.0f, 15.0f};
        distance_ = 130.0f;
    }
}

Ray Gles3Viewport::screen_to_ray(float x_px, float y_px) const {
    const float w = static_cast<float>(std::max(1, width_));
    const float h = static_cast<float>(std::max(1, height_));
    const float aspect = w / h;
    const float nx = (2.0f * x_px / w) - 1.0f;
    const float ny = 1.0f - (2.0f * y_px / h);

    const Vec3 eye = camera_eye();
    const Vec3 forward = (target_ - eye).normalized();
    const Vec3 right = forward.cross({0.0f, 0.0f, 1.0f}).normalized();
    const Vec3 up = right.cross(forward).normalized();
    const float tan_half_fov = std::tan(21.0f * kDegToRad);
    const Vec3 dir = (forward + right * (nx * aspect * tan_half_fov) + up * (ny * tan_half_fov)).normalized();
    return {eye, dir};
}

uint64_t Gles3Viewport::tap_select(float x_px, float y_px, bool set_secondary) {
    if (!scene_) return 0;
    ScenePickResult p = scene_->pick(screen_to_ray(x_px, y_px), false);
    if (!p.hit) {
        if (!set_secondary) scene_->clear_selection();
        return 0;
    }
    if (set_secondary) {
        scene_->toggle_selected(p.object_id);
    } else {
        scene_->set_selected(p.object_id);
    }
    return p.object_id;
}

bool Gles3Viewport::tap_add_support(float x_px, float y_px, const SupportSettings& cfg) {
    if (!scene_) return false;
    ScenePickResult p = scene_->pick(screen_to_ray(x_px, y_px), true);
    if (!p.hit) return false;
    SceneObject* target = scene_->resolve_support_target(p.object_id);
    if (!target) return false;
    SupportPin pin;
    uint64_t pid = scene_->next_pin_id();
    if (!build_support_pin(target->mesh, target->world_matrix(), p.hit_info.point, p.hit_info.normal,
                           cfg, true, pid, pin)) {
        return false;
    }
    scene_->push_undo_state("Add Manual Support");
    ++scene_->next_pin_id();
    uint64_t tid = target->id;
    target->support_pins.push_back(pin);
    scene_->sync_support_mesh_for(tid, cfg);
    return true;
}

bool Gles3Viewport::tap_delete_support(float x_px, float y_px, const SupportSettings& cfg) {
    if (!scene_) return false;
    Ray r = screen_to_ray(x_px, y_px);
    SceneObject* target = scene_->resolve_support_target(scene_->selected_id());
    if (!target) return false;
    int idx = find_closest_support_pin(target->support_pins, r, 3.5f);
    if (idx < 0) return false;
    scene_->push_undo_state("Delete Support Pin");
    uint64_t tid = target->id;
    target->support_pins.erase(target->support_pins.begin() + idx);
    scene_->sync_support_mesh_for(tid, cfg);
    return true;
}

} // namespace sandyr6::android_gfx
