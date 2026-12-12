#include "core/stl_io.hpp"
#include "core/memory_budget.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace sandyr6 {

namespace {

bool parse_float_c_stl(const char*& p, const char* end, float& out) {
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

std::string format_stl_vec3_c(const char* prefix, float x, float y, float z, const char* suffix) {
    char buf[192];
    std::size_t plen = std::strlen(prefix);
    std::memcpy(buf, prefix, plen);
    char* cur = buf + plen;
    char* end = buf + sizeof(buf) - 32;
    auto put_f = [&](float v) {
        auto r = std::to_chars(cur, end, v, std::chars_format::general, 6);
        cur = r.ptr;
    };
    put_f(x); *cur++ = ' ';
    put_f(y); *cur++ = ' ';
    put_f(z);
    std::size_t slen = std::strlen(suffix);
    std::memcpy(cur, suffix, slen);
    cur += slen;
    return std::string(buf, static_cast<std::size_t>(cur - buf));
}

struct QuantizedVertexKey {
    int64_t x, y, z;
    bool operator==(const QuantizedVertexKey& o) const {
        return x == o.x && y == o.y && z == o.z;
    }
};

struct QuantizedVertexHash {
    std::size_t operator()(const QuantizedVertexKey& k) const noexcept {
        uint64_t h = static_cast<uint64_t>(k.x) * 73856093ULL ^
                     static_cast<uint64_t>(k.y) * 19349663ULL ^
                     static_cast<uint64_t>(k.z) * 83492791ULL;
        h ^= (h >> 33);
        h *= 0xff51afd7ed558ccdULL;
        h ^= (h >> 33);
        return static_cast<std::size_t>(h);
    }
};

bool is_binary_stl(std::ifstream& in, uint64_t file_size, uint32_t& out_tri_count) {
    out_tri_count = 0;
    if (file_size < 84) return false;

    char header[80] = {};
    in.seekg(0, std::ios::beg);
    in.read(header, 80);
    uint32_t tri_count = 0;
    in.read(reinterpret_cast<char*>(&tri_count), 4);

    uint64_t expected_binary_size = 84ULL + static_cast<uint64_t>(tri_count) * 50ULL;
    if (expected_binary_size == file_size) {
        out_tri_count = tri_count;
        return true;
    }

    // Check if header starts with "solid" and contains ASCII tokens
    std::string h(header, header + 80);
    auto first = h.find_first_not_of(" \t\r\n");
    if (first != std::string::npos && h.compare(first, 5, "solid") == 0) {
        // Scan first 512 bytes for "facet"
        in.seekg(0, std::ios::beg);
        std::string sample(std::min<uint64_t>(file_size, 512), '\0');
        in.read(sample.data(), static_cast<std::streamsize>(sample.size()));
        if (sample.find("facet") != std::string::npos || sample.find("endsolid") != std::string::npos) {
            return false;
        }
    }

    // Fallback: if binary count fits within file size, treat as binary
    if (expected_binary_size <= file_size && tri_count > 0) {
        out_tri_count = tri_count;
        return true;
    }
    return false;
}

} // namespace

StlIoResult load_stl_file(const std::string& path, Mesh& out_mesh, bool weld_vertices, float weld_epsilon) {
    StlIoResult res;
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        res.error = "Unable to open STL file: " + path;
        return res;
    }

    uint64_t file_size = static_cast<uint64_t>(in.tellg());
    if (file_size < 15) {
        res.error = "File is too small to be a valid STL.";
        return res;
    }

    uint32_t bin_tris = 0;
    bool binary = is_binary_stl(in, file_size, bin_tris);
    res.detected_format = binary ? StlFormat::Binary : StlFormat::Ascii;

    out_mesh.clear();

    const float inv_eps = (weld_epsilon > 0.0f) ? (1.0f / weld_epsilon) : 1e5f;
    std::unordered_map<QuantizedVertexKey, uint32_t, QuantizedVertexHash> weld_map;

    auto get_or_add_vertex = [&](float x, float y, float z) -> uint32_t {
        if (!weld_vertices) {
            return out_mesh.add_vertex(x, y, z);
        }
        QuantizedVertexKey key{
            static_cast<int64_t>(std::llround(static_cast<double>(x) * inv_eps)),
            static_cast<int64_t>(std::llround(static_cast<double>(y) * inv_eps)),
            static_cast<int64_t>(std::llround(static_cast<double>(z) * inv_eps))
        };
        auto it = weld_map.find(key);
        if (it != weld_map.end()) {
            return it->second;
        }
        uint32_t idx = out_mesh.add_vertex(x, y, z);
        weld_map.emplace(key, idx);
        return idx;
    };

    if (binary) {
        // Estimate memory footprint before allocating (respect 10 GB DDR3 RAM budget)
        // Roughly 36 bytes/tri mesh + ~72 bytes/tri GPU VBO + ~24 bytes/tri weld table
        uint64_t est_bytes = static_cast<uint64_t>(bin_tris) * 140ULL;
        if (!MemoryBudget::instance().can_allocate(est_bytes)) {
            res.error = "STL requires ~" + MemoryBudget::format_bytes(est_bytes) +
                        " which exceeds the configured 10 GB DDR3 memory budget.";
            return res;
        }

        out_mesh.reserve(weld_vertices ? (bin_tris / 2 + 16) : (bin_tris * 3), bin_tris);
        if (weld_vertices) {
            weld_map.reserve(bin_tris / 2 + 16);
        }

        in.seekg(84, std::ios::beg);

        // Stream in 4096-triangle chunks (~200 KB buffer) for cache-friendly DDR3 streaming
        constexpr std::size_t kChunkTris = 4096;
        std::vector<char> chunk(kChunkTris * 50);

        uint32_t remaining = bin_tris;
        while (remaining > 0) {
            std::size_t batch = std::min<std::size_t>(remaining, kChunkTris);
            in.read(chunk.data(), static_cast<std::streamsize>(batch * 50));
            std::size_t got = static_cast<std::size_t>(in.gcount()) / 50;
            if (got == 0) break;

            for (std::size_t i = 0; i < got; ++i) {
                const char* rec = chunk.data() + i * 50;
                float v[9];
                // Bytes 0..11 are normal (we recompute via AVX); bytes 12..47 are 3 vertices
                std::memcpy(v, rec + 12, 36);
                uint32_t a = get_or_add_vertex(v[0], v[1], v[2]);
                uint32_t b = get_or_add_vertex(v[3], v[4], v[5]);
                uint32_t c = get_or_add_vertex(v[6], v[7], v[8]);
                if (a != b && b != c && c != a) {
                    out_mesh.add_triangle(a, b, c);
                }
            }
            remaining -= static_cast<uint32_t>(got);
            if (got < batch) break;
        }
        res.raw_triangles = bin_tris;
    } else {
        // ASCII STL streaming parser
        in.seekg(0, std::ios::beg);
        std::string line;
        std::array<Vec3, 3> tri_verts{};
        int v_idx = 0;
        std::size_t raw_count = 0;

        while (std::getline(in, line)) {
            const char* p = line.c_str();
            const char* line_end = p + line.size();
            while (p < line_end && std::isspace(static_cast<unsigned char>(*p))) ++p;
            if ((line_end - p) > 7 && std::strncmp(p, "vertex", 6) == 0 && std::isspace(static_cast<unsigned char>(p[6]))) {
                const char* cur = p + 6;
                float x = 0.0f, y = 0.0f, z = 0.0f;
                if (parse_float_c_stl(cur, line_end, x) &&
                    parse_float_c_stl(cur, line_end, y) &&
                    parse_float_c_stl(cur, line_end, z))
                {
                    tri_verts[v_idx++] = {x, y, z};
                    if (v_idx == 3) {
                        uint32_t a = get_or_add_vertex(tri_verts[0].x, tri_verts[0].y, tri_verts[0].z);
                        uint32_t b = get_or_add_vertex(tri_verts[1].x, tri_verts[1].y, tri_verts[1].z);
                        uint32_t c = get_or_add_vertex(tri_verts[2].x, tri_verts[2].y, tri_verts[2].z);
                        if (a != b && b != c && c != a) {
                            out_mesh.add_triangle(a, b, c);
                        }
                        ++raw_count;
                        v_idx = 0;

                        if ((raw_count & 0xFFFF) == 0) {
                            if (!MemoryBudget::instance().can_allocate(out_mesh.memory_bytes() / 4)) {
                                res.error = "ASCII STL import exceeded 10 GB DDR3 memory budget.";
                                out_mesh.clear();
                                return res;
                            }
                        }
                    }
                }
            }
        }
        res.raw_triangles = raw_count;
    }

    if (out_mesh.triangle_count() == 0) {
        res.error = "No valid triangles found in STL file.";
        return res;
    }

    out_mesh.recompute_normals_and_bounds();
    res.welded_vertices = out_mesh.vertex_count();
    res.ok = true;
    return res;
}

StlIoResult save_stl_file(const std::string& path, const Mesh& mesh, StlFormat format,
                          const Mat4* transform, const std::string& solid_name)
{
    StlIoResult res;
    res.detected_format = format;

    if (mesh.empty()) {
        res.error = "Cannot export empty mesh.";
        return res;
    }

    // Prepare world-space vertices using AVX if a transform is supplied
    const std::size_t nv = mesh.vertex_count();
    const std::size_t nt = mesh.triangle_count();

    AlignedVector<float> tx, ty, tz;
    const float* px = mesh.vx.data();
    const float* py = mesh.vy.data();
    const float* pz = mesh.vz.data();

    bool flip_winding = false;
    if (transform) {
        tx.resize(nv); ty.resize(nv); tz.resize(nv);
        avx_transform_points_copy(mesh.vx.data(), mesh.vy.data(), mesh.vz.data(),
                                  tx.data(), ty.data(), tz.data(), nv, *transform);
        px = tx.data(); py = ty.data(); pz = tz.data();
        flip_winding = (transform->determinant_3x3() < 0.0f);
    }

    // Recompute exact unit face normals via AVX
    AlignedVector<float> fnx(nt), fny(nt), fnz(nt);
    avx_compute_face_normals_and_metrics(
        px, py, pz,
        mesh.i0.data(), mesh.i1.data(), mesh.i2.data(),
        nt, fnx.data(), fny.data(), fnz.data());

    if (format == StlFormat::Binary) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            res.error = "Unable to open file for writing: " + path;
            return res;
        }

        char header[80] = {};
        std::string title = "SandyR6 Binary STL (mm) - AVX SandyBridge Export";
        std::memcpy(header, title.data(), std::min<std::size_t>(title.size(), 79));
        out.write(header, 80);

        uint32_t tri_u32 = static_cast<uint32_t>(nt);
        out.write(reinterpret_cast<const char*>(&tri_u32), 4);

        constexpr std::size_t kChunk = 4096;
        std::vector<char> buf(kChunk * 50);

        std::size_t written = 0;
        while (written < nt) {
            std::size_t batch = std::min(kChunk, nt - written);
            for (std::size_t k = 0; k < batch; ++k) {
                std::size_t t = written + k;
                uint32_t a = mesh.i0[t];
                uint32_t b = flip_winding ? mesh.i2[t] : mesh.i1[t];
                uint32_t c = flip_winding ? mesh.i1[t] : mesh.i2[t];
                float nx = flip_winding ? -fnx[t] : fnx[t];
                float ny = flip_winding ? -fny[t] : fny[t];
                float nz = flip_winding ? -fnz[t] : fnz[t];

                float rec[12] = {
                    nx, ny, nz,
                    px[a], py[a], pz[a],
                    px[b], py[b], pz[b],
                    px[c], py[c], pz[c]
                };
                uint16_t attr = 0;
                char* dst = buf.data() + k * 50;
                std::memcpy(dst, rec, 48);
                std::memcpy(dst + 48, &attr, 2);
            }
            out.write(buf.data(), static_cast<std::streamsize>(batch * 50));
            written += batch;
        }
        if (!out.good()) {
            res.error = "Disk write error while exporting binary STL.";
            return res;
        }
    } else {
        std::ofstream out(path, std::ios::trunc);
        if (!out.is_open()) {
            res.error = "Unable to open file for writing: " + path;
            return res;
        }
        std::string safe_name = solid_name.empty() ? "sandyr6_model" : solid_name;
        for (char& ch : safe_name) {
            if (std::isspace(static_cast<unsigned char>(ch))) ch = '_';
        }
        out << "solid " << safe_name << "\n";
        for (std::size_t t = 0; t < nt; ++t) {
            uint32_t a = mesh.i0[t];
            uint32_t b = flip_winding ? mesh.i2[t] : mesh.i1[t];
            uint32_t c = flip_winding ? mesh.i1[t] : mesh.i2[t];
            float nx = flip_winding ? -fnx[t] : fnx[t];
            float ny = flip_winding ? -fny[t] : fny[t];
            float nz = flip_winding ? -fnz[t] : fnz[t];

            out << format_stl_vec3_c("  facet normal ", nx, ny, nz, "\n    outer loop\n");
            out << format_stl_vec3_c("      vertex ", px[a], py[a], pz[a], "\n");
            out << format_stl_vec3_c("      vertex ", px[b], py[b], pz[b], "\n");
            out << format_stl_vec3_c("      vertex ", px[c], py[c], pz[c], "\n");
            out << "    endloop\n  endfacet\n";
        }
        out << "endsolid " << safe_name << "\n";
        if (!out.good()) {
            res.error = "Disk write error while exporting ASCII STL.";
            return res;
        }
    }

    res.raw_triangles = nt;
    res.welded_vertices = nv;
    res.ok = true;
    return res;
}

} // namespace sandyr6
