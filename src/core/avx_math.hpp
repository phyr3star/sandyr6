#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <new>
#include <string>
#include <vector>

namespace sandyr6 {

// 32-byte aligned allocator for Sandy Bridge AVX 256-bit loads/stores
template <typename T, std::size_t Alignment = 32>
struct AlignedAllocator {
    using value_type = T;

    constexpr AlignedAllocator() noexcept = default;
    template <typename U>
    constexpr AlignedAllocator(const AlignedAllocator<U, Alignment>&) noexcept {}

    [[nodiscard]] T* allocate(std::size_t n) {
        if (n == 0) return nullptr;
        if (n > (std::numeric_limits<std::size_t>::max)() / sizeof(T)) {
            throw std::bad_alloc();
        }
        std::size_t bytes = n * sizeof(T);
        // Round up to multiple of Alignment as required by std::aligned_alloc
        std::size_t rem = bytes % Alignment;
        if (rem != 0) bytes += (Alignment - rem);
        void* ptr = nullptr;
        if (posix_memalign(&ptr, Alignment, bytes) != 0 || !ptr) {
            throw std::bad_alloc();
        }
        return static_cast<T*>(ptr);
    }

    void deallocate(T* p, std::size_t) noexcept {
        std::free(p);
    }

    template <typename U>
    struct rebind {
        using other = AlignedAllocator<U, Alignment>;
    };

    template <typename U>
    bool operator==(const AlignedAllocator<U, Alignment>&) const noexcept {
        return true;
    }
    template <typename U>
    bool operator!=(const AlignedAllocator<U, Alignment>&) const noexcept {
        return false;
    }
};

template <typename T>
using AlignedVector = std::vector<T, AlignedAllocator<T, 32>>;

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    constexpr Vec3() = default;
    constexpr Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}

    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator-() const { return {-x, -y, -z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    Vec3 operator/(float s) const { return {x / s, y / s, z / s}; }
    Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    Vec3& operator*=(float s) { x *= s; y *= s; z *= s; return *this; }

    float dot(const Vec3& o) const { return x * o.x + y * o.y + z * o.z; }
    Vec3 cross(const Vec3& o) const {
        return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x};
    }
    float length_sq() const { return x * x + y * y + z * z; }
    float length() const { return std::sqrt(length_sq()); }
    Vec3 normalized() const {
        float len = length();
        if (len > 1e-12f) return *this / len;
        return {0.0f, 0.0f, 1.0f};
    }
};

inline Vec3 operator*(float s, const Vec3& v) { return v * s; }

// Column-major 4x4 matrix (OpenGL convention: m[col*4 + row])
struct alignas(32) Mat4 {
    float m[16] = {
        1, 0, 0, 0,
        0, 1, 0, 0,
        0, 0, 1, 0,
        0, 0, 0, 1
    };

    static Mat4 identity();
    static Mat4 translation(const Vec3& t);
    static Mat4 scale(const Vec3& s);
    static Mat4 rotation_x(float radians);
    static Mat4 rotation_y(float radians);
    static Mat4 rotation_z(float radians);
    static Mat4 from_trs(const Vec3& pos, const Vec3& euler_deg, const Vec3& scl);
    static Mat4 perspective(float fov_y_rad, float aspect, float z_near, float z_far);
    static Mat4 ortho(float left, float right, float bottom, float top, float z_near, float z_far);
    static Mat4 look_at(const Vec3& eye, const Vec3& target, const Vec3& up);

    Mat4 operator*(const Mat4& rhs) const;
    Vec3 transform_point(const Vec3& p) const;
    Vec3 transform_dir(const Vec3& d) const;
    Mat4 inverted(bool* ok = nullptr) const;
    Mat4 transposed() const;
    float determinant_3x3() const;
};

struct AABB {
    Vec3 min_pt{std::numeric_limits<float>::max(),
                std::numeric_limits<float>::max(),
                std::numeric_limits<float>::max()};
    Vec3 max_pt{std::numeric_limits<float>::lowest(),
                std::numeric_limits<float>::lowest(),
                std::numeric_limits<float>::lowest()};

    bool valid() const {
        return min_pt.x <= max_pt.x && min_pt.y <= max_pt.y && min_pt.z <= max_pt.z;
    }
    Vec3 size() const { return valid() ? (max_pt - min_pt) : Vec3{0, 0, 0}; }
    Vec3 center() const { return valid() ? (min_pt + max_pt) * 0.5f : Vec3{0, 0, 0}; }
    void expand(const Vec3& p);
    void expand(const AABB& other);
    bool intersect_ray(const Vec3& orig, const Vec3& inv_dir, float t_max) const;
};

struct Ray {
    Vec3 origin;
    Vec3 dir; // unit length
};

struct RaycastHit {
    bool hit = false;
    float t = std::numeric_limits<float>::max();
    uint32_t triangle_index = 0;
    Vec3 point{};
    Vec3 normal{};
};

struct CpuInfo {
    std::string brand;
    bool has_avx = false;
    bool has_avx2 = false;
    bool has_fma = false;
    bool has_sse42 = false;
    int logical_cores = 1;
};

CpuInfo detect_cpu_info();

// --- Intel AVX 1.0 (Sandy Bridge) Kernels ---

// 8-wide AVX in-place 4x4 matrix transform on SoA float arrays
void avx_transform_points(float* x, float* y, float* z, std::size_t count, const Mat4& mat);

// 8-wide AVX out-of-place 4x4 matrix transform
void avx_transform_points_copy(const float* sx, const float* sy, const float* sz,
                               float* dx, float* dy, float* dz,
                               std::size_t count, const Mat4& mat);

// 8-wide AVX AABB computation
AABB avx_compute_aabb(const float* x, const float* y, const float* z, std::size_t count);

// 8-wide AVX face normals, surface area (mm^2), signed volume (mm^3), and degenerate count
struct AvxMeshMetrics {
    double surface_area_mm2 = 0.0;
    double signed_volume_mm3 = 0.0;
    std::size_t degenerate_triangles = 0;
};

AvxMeshMetrics avx_compute_face_normals_and_metrics(
    const float* vx, const float* vy, const float* vz,
    const uint32_t* i0, const uint32_t* i1, const uint32_t* i2,
    std::size_t tri_count,
    float* out_nx, float* out_ny, float* out_nz);

// 8-wide AVX Möller–Trumbore ray-triangle intersection over indexed SoA mesh
RaycastHit avx_raycast_mesh(
    const float* vx, const float* vy, const float* vz,
    const uint32_t* i0, const uint32_t* i1, const uint32_t* i2,
    std::size_t tri_count,
    const Ray& ray,
    float max_t = std::numeric_limits<float>::max());

// 8-wide AVX linear taper modifier along axis (0=X, 1=Y, 2=Z)
void avx_taper_vertices(float* x, float* y, float* z, std::size_t count,
                        int axis, float min_coord, float max_coord, float factor);

// 8-wide AVX offset vertices along normals: p += n * distance
void avx_offset_along_normals(float* x, float* y, float* z,
                              const float* nx, const float* ny, const float* nz,
                              std::size_t count, float distance);

// 8-wide AVX blend/lerp vertices: dst = dst * (1 - lambda) + target * lambda
void avx_lerp_vertices(float* x, float* y, float* z,
                       const float* tx, const float* ty, const float* tz,
                       std::size_t count, float lambda);

// 8-wide AVX 1.0 Jacobs' Working Curve photopolymerization exposure evaluator:
// Computes out_exposure_s[i] = (ec_mj_cm2 / uv_mw_cm2) * exp(cure_depths_mm[i] / dp_mm)
void avx_eval_jacobs_exposure_curve(const float* cure_depths_mm,
                                    float* out_exposure_s,
                                    std::size_t count,
                                    float ec_mj_cm2,
                                    float dp_mm,
                                    float uv_mw_cm2);

// 8-wide AVX 1.0 Arrhenius viscosity-peel & support tip thickness evaluator across temperatures:
// For each room temperature T = temps_c[i]:
//   visc_mult = exp(viscosity_beta * clamp(ref_temp_c - T, -6, 18))
//   green_fac = max(0.68, 1.0 - 0.015 * max(0, 22.0 - T))
//   load_mult = (visc_mult / green_fac) * film_and_model_factor
//   out_peel_mult[i] = load_mult
//   out_tip_diam_mm[i] = base_tip_mm * sqrt(load_mult)
void avx_eval_support_thickness_curve(const float* temps_c,
                                      float* out_tip_diam_mm,
                                      float* out_peel_mult,
                                      std::size_t count,
                                      float ref_temp_c,
                                      float viscosity_beta,
                                      float base_tip_mm,
                                      float film_and_model_factor);

// 8-wide AVX 1.0 Structural Strength-of-Materials Thickness Curve Evaluator:
// Evaluates safe working load in Newtons (N) and Kilograms (kg = N / 9.80665) across `count`
// candidate thicknesses/diameters `thicknesses_mm[i]` for a given geometric formula:
//   curve_kind == 0: Plate/Beam/Bracket/Box bending & tension: min(k_quad * t^2, k_lin * t)
//   curve_kind == 1: Hollow Tube (outer D = param_d): min(k_quad * (D^4 - (D-2t)^4), k_lin * (D^2 - (D-2t)^2))
//   curve_kind == 2: Solid Cylinder/Cone (diam = t): min(k_quad * t^3, k_lin * t^2, k_buck * t^4)
//   curve_kind == 3: Hollow Sphere shell (outer D = param_d): min(k_quad * t^2, k_lin * t) with t <= D/2
//   curve_kind == 4: Torus Ring loop (outer D = param_d): min(k_quad * t^3 / max(t, D - t), k_lin * t^2)
void avx_eval_structural_load_curve(const float* thicknesses_mm,
                                    float* out_safe_newtons,
                                    float* out_safe_kg,
                                    std::size_t count,
                                    int curve_kind,
                                    float param_d,
                                    float k_quad,
                                    float k_lin,
                                    float k_buck,
                                    float inv_safety_factor);

// 8-wide AVX 1.0 Post-Cure Time vs. Wall/Part Thickness Evaluator:
// Computes recommended cure time (seconds) and cumulative UV dose (J/cm^2) for each thickness w = thicknesses_mm[i]:
//   scale(w) = c0 + c1 * sqrt(w / 3.0) + c2 * (w / (w + w_sat))
//   out_cure_seconds[i] = max(15.0, base_cure_s * scale(w) / norm_at_3mm)
//   out_dose_j_cm2[i]   = out_cure_seconds[i] * uv_mw_cm2 * 0.001
void avx_eval_post_cure_curve(const float* thicknesses_mm,
                              float* out_cure_seconds,
                              float* out_dose_j_cm2,
                              std::size_t count,
                              float base_cure_s,
                              float c0,
                              float c1,
                              float c2,
                              float w_sat,
                              float uv_mw_cm2);

} // namespace sandyr6
