#include "core/obj_io.hpp"
#include "core/memory_budget.hpp"
#include "core/mesh_ops.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <unordered_map>

namespace sandyr6 {

namespace {

struct QuantKey {
    int64_t x, y, z;
    bool operator==(const QuantKey& o) const { return x == o.x && y == o.y && z == o.z; }
};

struct QuantKeyHash {
    std::size_t operator()(const QuantKey& k) const noexcept {
        uint64_t h = static_cast<uint64_t>(k.x) * 73856093ULL ^
                     static_cast<uint64_t>(k.y) * 19349663ULL ^
                     static_cast<uint64_t>(k.z) * 83492791ULL;
        h ^= (h >> 33);
        h *= 0xff51afd7ed558ccdULL;
        h ^= (h >> 33);
        return static_cast<std::size_t>(h);
    }
};

std::string trim_ws(const std::string& s) {
    std::size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    std::size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

// Locale-independent float parser (always uses '.' decimal even under comma locales like es_CL.UTF-8)
bool parse_float_c(const char*& p, const char* end, float& out) {
    while (p < end && std::isspace(static_cast<unsigned char>(*p))) ++p;
    if (p >= end) return false;
#if defined(__cpp_lib_to_chars) && !defined(_LIBCPP_VERSION)
    if (*p == '+') ++p;
    if (p >= end) return false;
    auto res = std::from_chars(p, end, out);
    if (res.ec != std::errc{}) return false;
    p = res.ptr;
    return true;
#else
    const char* cur = p;
    bool neg = false;
    if (*cur == '-') { neg = true; ++cur; }
    else if (*cur == '+') { ++cur; }

    double val = 0.0;
    bool has_digits = false;
    while (cur < end && *cur >= '0' && *cur <= '9') {
        val = val * 10.0 + static_cast<double>(*cur - '0');
        has_digits = true;
        ++cur;
    }
    if (cur < end && *cur == '.') {
        ++cur;
        double frac = 0.1;
        while (cur < end && *cur >= '0' && *cur <= '9') {
            val += static_cast<double>(*cur - '0') * frac;
            frac *= 0.1;
            has_digits = true;
            ++cur;
        }
    }
    if (!has_digits) return false;
    if (cur < end && (*cur == 'e' || *cur == 'E')) {
        const char* exp_start = cur;
        ++cur;
        bool exp_neg = false;
        if (cur < end && (*cur == '-' || *cur == '+')) { exp_neg = (*cur == '-'); ++cur; }
        int exp_val = 0;
        bool has_exp = false;
        while (cur < end && *cur >= '0' && *cur <= '9') {
            if (exp_val < 1000) exp_val = exp_val * 10 + (*cur - '0');
            has_exp = true;
            ++cur;
        }
        if (has_exp) val *= std::pow(10.0, exp_neg ? -exp_val : exp_val);
        else cur = exp_start;
    }
    out = static_cast<float>(neg ? -val : val);
    p = cur;
    return true;
#endif
}

// Locale-independent float formatter (always writes '.' decimal)
std::string format_vec3_c(const char* prefix, float x, float y, float z) {
    char buf[160];
    std::size_t plen = std::strlen(prefix);
    std::memcpy(buf, prefix, plen);
    char* cur = buf + plen;
    char* end = buf + sizeof(buf) - 2;
    auto put_f = [&](float v, char sep) {
        auto r = std::to_chars(cur, end, v, std::chars_format::fixed, 6);
        cur = r.ptr;
        *cur++ = sep;
    };
    put_f(x, ' ');
    put_f(y, ' ');
    put_f(z, '\n');
    return std::string(buf, static_cast<std::size_t>(cur - buf));
}

// Parse vertex position index from an OBJ face token ("12", "12/3/4", "12//4", "-1/2/3")
bool parse_face_vertex_index(const char* tok, const char* end, std::size_t num_verts, uint32_t& out_idx) {
    if (tok < end && *tok == '+') ++tok;
    long raw = 0;
    auto r = std::from_chars(tok, end, raw);
    if (r.ec != std::errc{} || raw == 0) return false;
    long idx = (raw > 0) ? (raw - 1) : (static_cast<long>(num_verts) + raw);
    if (idx < 0 || static_cast<std::size_t>(idx) >= num_verts) return false;
    out_idx = static_cast<uint32_t>(idx);
    return true;
}

// Robust ear-clipping triangulation for arbitrary planar 3D polygons (handles concave n-gons from Blender)
void triangulate_polygon(const std::vector<uint32_t>& poly,
                         const std::vector<Vec3>& verts,
                         std::vector<std::array<uint32_t, 3>>& out_tris)
{
    const std::size_t n = poly.size();
    if (n < 3) return;
    if (n == 3) {
        if (poly[0] != poly[1] && poly[1] != poly[2] && poly[2] != poly[0]) {
            out_tris.push_back({poly[0], poly[1], poly[2]});
        }
        return;
    }
    if (n == 4) {
        // Choose shorter diagonal for better quad triangle quality (matches Blender quad split)
        const Vec3& a = verts[poly[0]];
        const Vec3& b = verts[poly[1]];
        const Vec3& c = verts[poly[2]];
        const Vec3& d = verts[poly[3]];
        if ((a - c).length_sq() <= (b - d).length_sq()) {
            out_tris.push_back({poly[0], poly[1], poly[2]});
            out_tris.push_back({poly[0], poly[2], poly[3]});
        } else {
            out_tris.push_back({poly[0], poly[1], poly[3]});
            out_tris.push_back({poly[1], poly[2], poly[3]});
        }
        return;
    }

    // Newell normal for projection plane of n-gon
    Vec3 normal{0, 0, 0};
    for (std::size_t i = 0; i < n; ++i) {
        const Vec3& p0 = verts[poly[i]];
        const Vec3& p1 = verts[poly[(i + 1) % n]];
        normal.x += (p0.y - p1.y) * (p0.z + p1.z);
        normal.y += (p0.z - p1.z) * (p0.x + p1.x);
        normal.z += (p0.x - p1.x) * (p0.y + p1.y);
    }
    if (normal.length_sq() < 1e-16f) {
        for (std::size_t i = 2; i < n; ++i) {
            out_tris.push_back({poly[0], poly[i - 1], poly[i]});
        }
        return;
    }
    normal = normal.normalized();

    // Choose 2D projection axes by dropping largest normal component
    float ax = std::fabs(normal.x), ay = std::fabs(normal.y), az = std::fabs(normal.z);
    int drop = (ax >= ay && ax >= az) ? 0 : ((ay >= ax && ay >= az) ? 1 : 2);
    auto proj2 = [drop](const Vec3& p) -> std::pair<float, float> {
        if (drop == 0) return {p.y, p.z};
        if (drop == 1) return {p.z, p.x};
        return {p.x, p.y};
    };

    float area2 = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        auto [x0, y0] = proj2(verts[poly[i]]);
        auto [x1, y1] = proj2(verts[poly[(i + 1) % n]]);
        area2 += (x0 * y1 - x1 * y0);
    }
    float orient = (area2 >= 0.0f) ? 1.0f : -1.0f;

    auto cross2 = [](std::pair<float, float> a, std::pair<float, float> b, std::pair<float, float> c) {
        return (b.first - a.first) * (c.second - a.second) -
               (b.second - a.second) * (c.first - a.first);
    };

    std::vector<uint32_t> rem = poly;
    std::size_t guard = rem.size() * rem.size();
    while (rem.size() > 3 && guard-- > 0) {
        bool ear_found = false;
        const std::size_t m = rem.size();
        for (std::size_t i = 0; i < m; ++i) {
            uint32_t ip = rem[(i + m - 1) % m];
            uint32_t ic = rem[i];
            uint32_t in = rem[(i + 1) % m];
            auto pa = proj2(verts[ip]);
            auto pb = proj2(verts[ic]);
            auto pc = proj2(verts[in]);
            if (cross2(pa, pb, pc) * orient <= 1e-8f) continue;

            bool contains = false;
            for (std::size_t j = 0; j < m; ++j) {
                uint32_t ij = rem[j];
                if (ij == ip || ij == ic || ij == in) continue;
                auto pj = proj2(verts[ij]);
                float c1 = cross2(pa, pb, pj) * orient;
                float c2 = cross2(pb, pc, pj) * orient;
                float c3 = cross2(pc, pa, pj) * orient;
                if (c1 >= -1e-7f && c2 >= -1e-7f && c3 >= -1e-7f) {
                    contains = true;
                    break;
                }
            }
            if (!contains) {
                out_tris.push_back({ip, ic, in});
                rem.erase(rem.begin() + static_cast<std::ptrdiff_t>(i));
                ear_found = true;
                break;
            }
        }
        if (!ear_found) break;
    }
    for (std::size_t i = 2; i < rem.size(); ++i) {
        out_tris.push_back({rem[0], rem[i - 1], rem[i]});
    }
}

struct RawComponent {
    std::string name;
    std::vector<std::array<uint32_t, 3>> tris;
};

} // namespace

ObjIoResult load_obj_file(const std::string& path,
                          std::vector<ObjComponent>& out_components,
                          const ObjImportOptions& options)
{
    ObjIoResult res;
    out_components.clear();

    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        res.error = "Unable to open OBJ file: " + path;
        return res;
    }
    uint64_t file_size = static_cast<uint64_t>(in.tellg());
    if (file_size == 0) {
        res.error = "OBJ file is empty.";
        return res;
    }
    // Check 10 GB DDR3 memory budget before allocating parser buffers
    if (!MemoryBudget::instance().can_allocate(file_size * 4ULL)) {
        res.error = "OBJ file (" + MemoryBudget::format_bytes(file_size) +
                    ") exceeds configured 10 GB DDR3 RAM budget.";
        return res;
    }
    in.seekg(0, std::ios::beg);

    std::vector<Vec3> all_verts;
    all_verts.reserve(static_cast<std::size_t>(file_size / 36 + 64));

    std::vector<RawComponent> raw_comps;
    std::unordered_map<std::string, std::size_t> comp_index_by_name;

    auto select_component = [&](const std::string& raw_name) -> std::size_t {
        std::string name = trim_ws(raw_name);
        if (name.empty()) name = "Object";
        if (!options.split_objects) {
            if (raw_comps.empty()) {
                raw_comps.push_back({name, {}});
            }
            return 0;
        }
        auto it = comp_index_by_name.find(name);
        if (it != comp_index_by_name.end()) return it->second;
        std::size_t idx = raw_comps.size();
        raw_comps.push_back({name, {}});
        comp_index_by_name.emplace(name, idx);
        return idx;
    };

    std::size_t current_comp = 0;
    bool has_explicit_comp = false;
    std::vector<uint32_t> face_poly;
    face_poly.reserve(16);

    std::string line;
    std::string pending;
    while (std::getline(in, line)) {
        // Handle CRLF and trailing backslash line continuations
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() && line.back() == '\\') {
            line.pop_back();
            pending += line;
            pending.push_back(' ');
            continue;
        }
        if (!pending.empty()) {
            pending += line;
            line.swap(pending);
            pending.clear();
        }

        const char* p = line.c_str();
        const char* line_end = p + line.size();
        while (p < line_end && std::isspace(static_cast<unsigned char>(*p))) ++p;
        if (p >= line_end || *p == '#') continue;

        if (p[0] == 'v' && (p + 1 < line_end) && std::isspace(static_cast<unsigned char>(p[1]))) {
            // Vertex position: v x y z [w] (locale-independent via std::from_chars)
            const char* cur = p + 2;
            float x = 0.0f, y = 0.0f, z = 0.0f;
            if (parse_float_c(cur, line_end, x) &&
                parse_float_c(cur, line_end, y) &&
                parse_float_c(cur, line_end, z))
            {
                all_verts.push_back({x, y, z});
            }
        } else if (p[0] == 'o' && (p + 1 < line_end) && std::isspace(static_cast<unsigned char>(p[1]))) {
            current_comp = select_component(p + 2);
            has_explicit_comp = true;
        } else if (p[0] == 'g' && (p + 1 < line_end) && std::isspace(static_cast<unsigned char>(p[1]))) {
            std::string gname = trim_ws(p + 2);
            if (!gname.empty()) {
                // Only split on 'g' if it differs from current 'o' or no 'o' was seen yet
                if (!has_explicit_comp || (options.split_objects && raw_comps[current_comp].name != gname)) {
                    current_comp = select_component(gname);
                    has_explicit_comp = true;
                }
            }
        } else if (p[0] == 'f' && (p + 1 < line_end) && std::isspace(static_cast<unsigned char>(p[1]))) {
            if (raw_comps.empty()) {
                current_comp = select_component("OBJ_Model");
            }
            face_poly.clear();
            const char* q = p + 2;
            while (q < line_end) {
                while (q < line_end && std::isspace(static_cast<unsigned char>(*q))) ++q;
                if (q >= line_end || *q == '#') break;
                uint32_t vi = 0;
                if (parse_face_vertex_index(q, line_end, all_verts.size(), vi)) {
                    face_poly.push_back(vi);
                }
                while (q < line_end && !std::isspace(static_cast<unsigned char>(*q))) ++q;
            }
            if (face_poly.size() >= 3) {
                ++res.source_faces;
                triangulate_polygon(face_poly, all_verts, raw_comps[current_comp].tris);
            }
        }
    }

    res.source_vertices = all_verts.size();
    if (all_verts.empty()) {
        res.error = "No vertices found in OBJ file.";
        return res;
    }

    // Build optional scale + Y-up->Z-up transform applied via AVX 1.0
    const bool need_xform = options.convert_y_up_to_z_up ||
                            (std::fabs(options.scale_factor - 1.0f) > 1e-6f);
    Mat4 xform = Mat4::identity();
    if (options.convert_y_up_to_z_up) {
        // Standard Blender Y-up (-Z forward, Y up) -> Z-up (+Y forward, Z up): rotate +90 deg about X
        xform = Mat4::rotation_x(3.14159265358979323846f * 0.5f) * xform;
    }
    if (std::fabs(options.scale_factor - 1.0f) > 1e-6f) {
        float s = std::max(1e-5f, options.scale_factor);
        xform = Mat4::scale({s, s, s}) * xform;
    }

    const float inv_eps = (options.weld_epsilon > 0.0f) ? (1.0f / options.weld_epsilon) : 1e5f;

    for (auto& rc : raw_comps) {
        if (rc.tris.empty()) continue;

        ObjComponent comp;
        comp.name = rc.name;
        comp.mesh.reserve(rc.tris.size() / 2 + 16, rc.tris.size());

        std::unordered_map<uint32_t, uint32_t> idx_remap;
        std::unordered_map<QuantKey, uint32_t, QuantKeyHash> weld_map;
        if (options.weld_vertices) weld_map.reserve(rc.tris.size() / 2 + 16);
        else                       idx_remap.reserve(rc.tris.size() / 2 + 16);

        auto add_vert = [&](uint32_t global_idx) -> uint32_t {
            const Vec3& p = all_verts[global_idx];
            if (options.weld_vertices) {
                QuantKey k{
                    static_cast<int64_t>(std::llround(static_cast<double>(p.x) * inv_eps)),
                    static_cast<int64_t>(std::llround(static_cast<double>(p.y) * inv_eps)),
                    static_cast<int64_t>(std::llround(static_cast<double>(p.z) * inv_eps))
                };
                auto it = weld_map.find(k);
                if (it != weld_map.end()) return it->second;
                uint32_t local_idx = comp.mesh.add_vertex(p);
                weld_map.emplace(k, local_idx);
                return local_idx;
            } else {
                auto it = idx_remap.find(global_idx);
                if (it != idx_remap.end()) return it->second;
                uint32_t local_idx = comp.mesh.add_vertex(p);
                idx_remap.emplace(global_idx, local_idx);
                return local_idx;
            }
        };

        for (const auto& tri : rc.tris) {
            uint32_t a = add_vert(tri[0]);
            uint32_t b = add_vert(tri[1]);
            uint32_t c = add_vert(tri[2]);
            if (a != b && b != c && c != a) {
                comp.mesh.add_triangle(a, b, c);
            }
        }

        if (comp.mesh.triangle_count() == 0) continue;

        if (need_xform) {
            apply_transform_to_mesh(comp.mesh, xform);
        } else {
            comp.mesh.recompute_normals_and_bounds();
        }

        res.output_triangles += comp.mesh.triangle_count();
        out_components.push_back(std::move(comp));
    }

    if (out_components.empty()) {
        res.error = "No valid faces/triangles found in OBJ file.";
        return res;
    }

    res.component_count = out_components.size();
    res.ok = true;
    return res;
}

ObjIoResult save_obj_file(const std::string& path,
                          const std::vector<std::string>& names,
                          const std::vector<const Mesh*>& meshes,
                          const std::vector<Mat4>& transforms,
                          bool convert_z_up_to_y_up)
{
    ObjIoResult res;
    if (meshes.empty() || meshes.size() != transforms.size() || meshes.size() != names.size()) {
        res.error = "No meshes to export to OBJ.";
        return res;
    }

    std::ofstream out(path, std::ios::trunc);
    if (!out.is_open()) {
        res.error = "Unable to open OBJ file for writing: " + path;
        return res;
    }

    out << "# Exported by SandyR6 (Blender-compatible Wavefront OBJ)\n";
    out << "# Units: millimeters (" << (convert_z_up_to_y_up ? "Y-up" : "Z-up") << ")\n\n";

    Mat4 axis_xform = convert_z_up_to_y_up
                          ? Mat4::rotation_x(-3.14159265358979323846f * 0.5f)
                          : Mat4::identity();

    uint64_t vert_offset = 1; // Wavefront OBJ is 1-based
    uint64_t norm_offset = 1;
    char line[192];

    for (std::size_t idx = 0; idx < meshes.size(); ++idx) {
        const Mesh* m = meshes[idx];
        if (!m || m->empty()) continue;

        std::string safe_name = names[idx].empty() ? ("Object_" + std::to_string(idx + 1)) : names[idx];
        for (char& ch : safe_name) {
            if (std::isspace(static_cast<unsigned char>(ch))) ch = '_';
        }
        out << "o " << safe_name << "\n";
        out << "g " << safe_name << "\n";

        Mat4 total_m = axis_xform * transforms[idx];
        const std::size_t nv = m->vertex_count();
        const std::size_t nt = m->triangle_count();
        bool flip = (total_m.determinant_3x3() < 0.0f);

        AlignedVector<float> tx(nv), ty(nv), tz(nv);
        avx_transform_points_copy(m->vx.data(), m->vy.data(), m->vz.data(),
                                  tx.data(), ty.data(), tz.data(), nv, total_m);

        for (std::size_t i = 0; i < nv; ++i) {
            out << format_vec3_c("v ", tx[i], ty[i], tz[i]);
        }

        // Write face normals via AVX for clean shading in Blender
        AlignedVector<float> fnx(nt), fny(nt), fnz(nt);
        avx_compute_face_normals_and_metrics(
            tx.data(), ty.data(), tz.data(),
            m->i0.data(),
            flip ? m->i2.data() : m->i1.data(),
            flip ? m->i1.data() : m->i2.data(),
            nt, fnx.data(), fny.data(), fnz.data());

        for (std::size_t t = 0; t < nt; ++t) {
            out << format_vec3_c("vn ", fnx[t], fny[t], fnz[t]);
        }

        for (std::size_t t = 0; t < nt; ++t) {
            uint64_t a = vert_offset + m->i0[t];
            uint64_t b = vert_offset + (flip ? m->i2[t] : m->i1[t]);
            uint64_t c = vert_offset + (flip ? m->i1[t] : m->i2[t]);
            uint64_t ni = norm_offset + t;
            std::snprintf(line, sizeof(line), "f %llu//%llu %llu//%llu %llu//%llu\n",
                          static_cast<unsigned long long>(a), static_cast<unsigned long long>(ni),
                          static_cast<unsigned long long>(b), static_cast<unsigned long long>(ni),
                          static_cast<unsigned long long>(c), static_cast<unsigned long long>(ni));
            out << line;
        }
        out << "\n";

        vert_offset += nv;
        norm_offset += nt;
        res.source_vertices += nv;
        res.output_triangles += nt;
        ++res.component_count;
    }

    if (!out.good()) {
        res.error = "Disk write error while saving OBJ file.";
        return res;
    }
    res.ok = true;
    return res;
}

StlIoResult convert_obj_to_stl(const std::string& obj_path,
                               const std::string& stl_path,
                               StlFormat stl_format,
                               const ObjImportOptions& options)
{
    StlIoResult out_res;
    ObjImportOptions opts = options;
    opts.split_objects = false; // Merge all OBJ components into one printable STL

    std::vector<ObjComponent> comps;
    ObjIoResult load_res = load_obj_file(obj_path, comps, opts);
    if (!load_res.ok || comps.empty()) {
        out_res.error = load_res.error.empty() ? "Failed to read OBJ file." : load_res.error;
        return out_res;
    }

    return save_stl_file(stl_path, comps[0].mesh, stl_format, nullptr, comps[0].name);
}

} // namespace sandyr6
