#include "core/slicer_cxdlpv4.hpp"
#include "core/memory_budget.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>

#ifdef SANDYR6_HAS_OPENMP
#include <omp.h>
#endif

namespace sandyr6 {

namespace {

// Little-endian & Big-endian binary serialization helpers
inline void put_u16_le(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}
inline void put_u16_be(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(v & 0xFF));
}
inline void put_u32_le(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}
inline void put_u32_be(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(v & 0xFF));
}
inline void put_f32_le(std::vector<uint8_t>& out, float f) {
    uint32_t u = 0;
    std::memcpy(&u, &f, 4);
    put_u32_le(out, u);
}
inline void patch_u32_le(std::vector<uint8_t>& out, std::size_t pos, uint32_t v) {
    out[pos + 0] = static_cast<uint8_t>(v & 0xFF);
    out[pos + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    out[pos + 2] = static_cast<uint8_t>((v >> 16) & 0xFF);
    out[pos + 3] = static_cast<uint8_t>((v >> 24) & 0xFF);
}

inline uint16_t get_u16_le(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}
inline uint16_t get_u16_be(const uint8_t* p) {
    return (static_cast<uint16_t>(p[0]) << 8) | static_cast<uint16_t>(p[1]);
}
inline uint32_t get_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}
inline uint32_t get_u32_be(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}
inline float get_f32_le(const uint8_t* p) {
    uint32_t u = get_u32_le(p);
    float f = 0.0f;
    std::memcpy(&f, &u, 4);
    return f;
}

inline uint16_t pack_rgb565(uint8_t r, uint8_t g, uint8_t b) {
    uint16_t r5 = static_cast<uint16_t>(r >> 3) & 0x1F;
    uint16_t g6 = static_cast<uint16_t>(g >> 2) & 0x3F;
    uint16_t b5 = static_cast<uint16_t>(b >> 3) & 0x1F;
    // Clear bit 5 (0x0020) because Creality preview RLE uses bit 5 as repeat flag
    return static_cast<uint16_t>(((r5 << 11) | (g6 << 5) | b5) & ~0x0020u);
}

struct WorldTri {
    Vec3 v0, v1, v2;
    Vec3 normal;
    float min_z = 0.0f;
    float max_z = 0.0f;
};

struct Seg2D {
    float x0, y0, x1, y1;
};

// Renders a crisp software Z-buffered isometric 3D preview into RGB565
void render_isometric_preview(const std::vector<WorldTri>& tris, const AABB& bounds,
                              int w, int h, std::vector<uint16_t>& out_rgb565)
{
    const uint16_t bg = pack_rgb565(20, 26, 36);
    out_rgb565.assign(static_cast<std::size_t>(w * h), bg);
    if (tris.empty() || !bounds.valid()) return;

    std::vector<float> zbuf(static_cast<std::size_t>(w * h), std::numeric_limits<float>::max());

    Vec3 center = bounds.center();
    float radius = std::max(1.0f, bounds.size().length() * 0.5f);
    // Isometric camera direction
    Vec3 cam_dir = Vec3{0.62f, -0.62f, 0.48f}.normalized();
    Vec3 eye = center + cam_dir * (radius * 3.0f);
    Mat4 view = Mat4::look_at(eye, center, {0.0f, 0.0f, 1.0f});
    float ortho_half = radius * 1.25f;
    Mat4 proj = Mat4::ortho(-ortho_half, ortho_half, -ortho_half, ortho_half, 0.1f, radius * 10.0f);
    Mat4 vp = proj * view;

    Vec3 key_light = Vec3{0.55f, -0.45f, 0.72f}.normalized();

    auto to_screen = [&](const Vec3& p) -> Vec3 {
        Vec3 ndc = vp.transform_point(p);
        return {
            (ndc.x * 0.5f + 0.5f) * static_cast<float>(w - 1),
            (0.5f - ndc.y * 0.5f) * static_cast<float>(h - 1),
            ndc.z
        };
    };

    auto edge_fn = [](float ax, float ay, float bx, float by, float cx, float cy) {
        return (cx - ax) * (by - ay) - (cy - ay) * (bx - ax);
    };

    for (const auto& t : tris) {
        Vec3 s0 = to_screen(t.v0);
        Vec3 s1 = to_screen(t.v1);
        Vec3 s2 = to_screen(t.v2);

        float area = edge_fn(s0.x, s0.y, s1.x, s1.y, s2.x, s2.y);
        if (std::fabs(area) < 1e-4f) continue;

        int min_x = std::max(0, static_cast<int>(std::floor(std::min({s0.x, s1.x, s2.x}))));
        int max_x = std::min(w - 1, static_cast<int>(std::ceil(std::max({s0.x, s1.x, s2.x}))));
        int min_y = std::max(0, static_cast<int>(std::floor(std::min({s0.y, s1.y, s2.y}))));
        int max_y = std::min(h - 1, static_cast<int>(std::ceil(std::max({s0.y, s1.y, s2.y}))));

        float ndotl = std::fabs(t.normal.dot(key_light));
        float shade = std::clamp(0.28f + 0.72f * ndotl, 0.0f, 1.0f);
        uint16_t col = pack_rgb565(
            static_cast<uint8_t>(std::clamp(shade * 96.0f, 0.0f, 255.0f)),
            static_cast<uint8_t>(std::clamp(shade * 196.0f, 0.0f, 255.0f)),
            static_cast<uint8_t>(std::clamp(shade * 245.0f, 0.0f, 255.0f))
        );

        float inv_area = 1.0f / area;
        for (int py = min_y; py <= max_y; ++py) {
            float fy = static_cast<float>(py) + 0.5f;
            for (int px = min_x; px <= max_x; ++px) {
                float fx = static_cast<float>(px) + 0.5f;
                float w0 = edge_fn(s1.x, s1.y, s2.x, s2.y, fx, fy) * inv_area;
                float w1 = edge_fn(s2.x, s2.y, s0.x, s0.y, fx, fy) * inv_area;
                float w2 = 1.0f - w0 - w1;
                if (w0 >= 0.0f && w1 >= 0.0f && w2 >= 0.0f) {
                    float z = w0 * s0.z + w1 * s1.z + w2 * s2.z;
                    std::size_t idx = static_cast<std::size_t>(py * w + px);
                    if (z < zbuf[idx]) {
                        zbuf[idx] = z;
                        out_rgb565[idx] = col;
                    }
                }
            }
        }
    }
}

// Rasterize oriented 2D contour segments into a single scanline buffer using an Active Edge Table (AET)
// and Non-Zero Winding rule — overlapping solids (model + supports, joints, braces, multi-part assemblies)
// always union cleanly without carving hollow Even-Odd voids!
void rasterize_layer_gray7(const std::vector<Seg2D>& segs,
                           uint16_t res_x, uint16_t res_y,
                           float half_w_mm, float half_h_mm,
                           float inv_pitch, uint32_t aa_level,
                           std::vector<uint8_t>& out_gray7,
                           uint64_t& out_cured_pixels)
{
    const std::size_t total_px = static_cast<std::size_t>(res_x) * static_cast<std::size_t>(res_y);
    out_gray7.assign(total_px, 0);
    out_cured_pixels = 0;
    if (segs.empty()) return;

    struct PixSeg {
        float ymin, ymax;
        float x_at_ymin;
        float inv_slope; // dx / dy
        int8_t dir;      // +1 = downward contour edge (enters solid), -1 = upward contour edge (exits solid)
    };
    struct Crossing {
        float x;
        int8_t dir;
    };

    std::vector<PixSeg> psegs;
    psegs.reserve(segs.size());
    int global_y_min = res_y;
    int global_y_max = -1;

    for (const auto& s : segs) {
        float px0 = (s.x0 + half_w_mm) * inv_pitch;
        float py0 = (s.y0 + half_h_mm) * inv_pitch;
        float px1 = (s.x1 + half_w_mm) * inv_pitch;
        float py1 = (s.y1 + half_h_mm) * inv_pitch;
        float dy = py1 - py0;
        if (std::fabs(dy) < 1e-6f) continue; // Horizontal edges don't cross scanlines
        int8_t dir = -1; // py1 > py0 => upward edge (exits solid on +X)
        if (py0 > py1) {
            std::swap(px0, px1);
            std::swap(py0, py1);
            dy = -dy;
            dir = +1;    // originally downward => enters solid from -X
        }
        if (py1 < 0.0f || py0 >= static_cast<float>(res_y)) continue;
        psegs.push_back({py0, py1, px0, (px1 - px0) / dy, dir});
        global_y_min = std::min(global_y_min, std::max(0, static_cast<int>(std::floor(py0))));
        global_y_max = std::max(global_y_max, std::min(static_cast<int>(res_y) - 1, static_cast<int>(std::ceil(py1))));
    }
    if (psegs.empty() || global_y_min > global_y_max) return;

    // Sort edges once by ymin for O(active) sweep-line traversal
    std::sort(psegs.begin(), psegs.end(), [](const PixSeg& a, const PixSeg& b) {
        return a.ymin < b.ymin;
    });

    std::vector<PixSeg> active;
    active.reserve(128);
    std::vector<Crossing> crossings;
    crossings.reserve(128);
    std::size_t next_edge = 0;

    auto advance_active_and_crossings = [&](float ys) {
        // Insert edges starting at or below ys
        while (next_edge < psegs.size() && psegs[next_edge].ymin <= ys) {
            if (psegs[next_edge].ymax > ys) {
                active.push_back(psegs[next_edge]);
            }
            ++next_edge;
        }
        // Collect signed X crossings & prune finished edges in one compact pass
        crossings.clear();
        std::size_t write_idx = 0;
        for (std::size_t i = 0; i < active.size(); ++i) {
            const PixSeg& e = active[i];
            if (e.ymax > ys) {
                // Half-open [ymin, ymax): guaranteed ymin <= ys < ymax
                crossings.push_back({e.x_at_ymin + (ys - e.ymin) * e.inv_slope, e.dir});
                active[write_idx++] = e;
            }
        }
        active.resize(write_idx);
    };

    auto cmp_crossing = [](const Crossing& a, const Crossing& b) {
        return a.x < b.x;
    };

    if (aa_level <= 1) {
        uint64_t cured = 0;
        for (int y = global_y_min; y <= global_y_max; ++y) {
            float ys = static_cast<float>(y) + 0.5f;
            advance_active_and_crossings(ys);
            if (crossings.size() < 2) continue;
            std::sort(crossings.begin(), crossings.end(), cmp_crossing);
            uint8_t* row = out_gray7.data() + static_cast<std::size_t>(y) * res_x;
            int winding = 0;
            int prev_x_end = 0;
            for (std::size_t k = 0; k + 1 < crossings.size(); ++k) {
                winding += static_cast<int>(crossings[k].dir);
                if (winding != 0) {
                    int x_start = std::max(prev_x_end, static_cast<int>(std::ceil(crossings[k].x - 0.5f)));
                    int x_end   = std::min(static_cast<int>(res_x), static_cast<int>(std::ceil(crossings[k + 1].x - 0.5f)));
                    if (x_end > x_start) {
                        std::memset(row + x_start, 127, static_cast<std::size_t>(x_end - x_start));
                        cured += static_cast<uint64_t>(x_end - x_start);
                        prev_x_end = x_end;
                    }
                }
            }
        }
        out_cured_pixels = cured;
    } else {
        // Supersampled Anti-Aliasing (2x2 or 4x4) producing smooth 7-bit grayscale (0..127)
        const int aa = (aa_level >= 4) ? 4 : 2;
        const int max_hits = aa * aa;
        const float sub_step = 1.0f / static_cast<float>(aa);
        std::vector<uint8_t> row_acc(res_x);
        uint64_t total_sub_hits = 0;

        for (int y = global_y_min; y <= global_y_max; ++y) {
            std::fill(row_acc.begin(), row_acc.end(), 0);
            bool row_touched = false;
            int min_px = res_x, max_px = -1;
            for (int sy = 0; sy < aa; ++sy) {
                float ys = static_cast<float>(y) + (static_cast<float>(sy) + 0.5f) * sub_step;
                advance_active_and_crossings(ys);
                if (crossings.size() < 2) continue;
                std::sort(crossings.begin(), crossings.end(), cmp_crossing);
                row_touched = true;
                int winding = 0;
                int prev_sx1 = 0;
                for (std::size_t k = 0; k + 1 < crossings.size(); ++k) {
                    winding += static_cast<int>(crossings[k].dir);
                    if (winding != 0) {
                        int sx0 = std::max(prev_sx1, static_cast<int>(std::ceil(crossings[k].x * aa - 0.5f)));
                        int sx1 = std::min(static_cast<int>(res_x) * aa, static_cast<int>(std::ceil(crossings[k + 1].x * aa - 0.5f)));
                        if (sx1 <= sx0) continue;
                        prev_sx1 = sx1;
                        int px0 = sx0 / aa;
                        int px1 = (sx1 - 1) / aa;
                        min_px = std::min(min_px, px0);
                        max_px = std::max(max_px, px1);
                        for (int sx = sx0; sx < sx1; ++sx) {
                            ++row_acc[static_cast<std::size_t>(sx / aa)];
                        }
                    }
                }
            }
            if (row_touched && min_px <= max_px) {
                uint8_t* row = out_gray7.data() + static_cast<std::size_t>(y) * res_x;
                for (int x = min_px; x <= max_px; ++x) {
                    uint8_t h = row_acc[static_cast<std::size_t>(x)];
                    if (h > 0) {
                        row[x] = static_cast<uint8_t>((static_cast<uint32_t>(h) * 127u + max_hits / 2u) / max_hits);
                        total_sub_hits += h;
                    }
                }
            }
        }
        out_cured_pixels = total_sub_hits / static_cast<uint64_t>(max_hits);
    }
}

} // namespace

// --- CRC-32/IEEE0 (Verified exact match 0xef9f6ab9 against native Halot R6 file!) ---

uint32_t cxdlpv4_crc32_ieee0(const uint8_t* data, std::size_t len) {
    static std::array<uint32_t, 256> table = []() {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            t[i] = c;
        }
        return t;
    }();

    uint32_t crc = 0x00000000u; // Note: init=0, final xor=0 (CRC-32/IEEE0)
    for (std::size_t i = 0; i < len; ++i) {
        crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    }
    return crc;
}

// --- 7-Bit Grayscale CTB/CXDLP Layer RLE ---

void encode_cxdlp_layer_rle(const uint8_t* gray7_pixels, std::size_t pixel_count, std::vector<uint8_t>& out_rle) {
    out_rle.clear();
    out_rle.reserve(4096);
    std::size_t i = 0;
    while (i < pixel_count) {
        const uint8_t raw = gray7_pixels[i];
        const uint8_t c = raw & 0x7Fu;
        std::size_t run = 1;
        const std::size_t max_run = std::min<std::size_t>(pixel_count - i, 0x0FFFFFFFu);

        // Fast 8-byte word skip for long uniform background/interior spans
        const uint64_t pat64 = static_cast<uint64_t>(raw) * 0x0101010101010101ULL;
        while (run + 8 <= max_run) {
            uint64_t w = 0;
            std::memcpy(&w, gray7_pixels + i + run, 8);
            if (w != pat64) break;
            run += 8;
        }
        while (run < max_run && (gray7_pixels[i + run] & 0x7Fu) == c) {
            ++run;
        }
        if (run == 1) {
            out_rle.push_back(c);
        } else {
            out_rle.push_back(static_cast<uint8_t>(c | 0x80u));
            if (run <= 0x7Fu) {
                out_rle.push_back(static_cast<uint8_t>(run));
            } else if (run <= 0x3FFFu) {
                out_rle.push_back(static_cast<uint8_t>(0x80u | ((run >> 8) & 0x3Fu)));
                out_rle.push_back(static_cast<uint8_t>(run & 0xFFu));
            } else if (run <= 0x1FFFFFu) {
                out_rle.push_back(static_cast<uint8_t>(0xC0u | ((run >> 16) & 0x1Fu)));
                out_rle.push_back(static_cast<uint8_t>((run >> 8) & 0xFFu));
                out_rle.push_back(static_cast<uint8_t>(run & 0xFFu));
            } else {
                out_rle.push_back(static_cast<uint8_t>(0xE0u | ((run >> 24) & 0x0Fu)));
                out_rle.push_back(static_cast<uint8_t>((run >> 16) & 0xFFu));
                out_rle.push_back(static_cast<uint8_t>((run >> 8) & 0xFFu));
                out_rle.push_back(static_cast<uint8_t>(run & 0xFFu));
            }
        }
        i += run;
    }
}

bool decode_cxdlp_layer_rle(const uint8_t* rle_data, std::size_t rle_len,
                            std::vector<uint8_t>& out_gray7, std::size_t expected_pixels)
{
    out_gray7.assign(expected_pixels, 0);
    std::size_t pos = 0;
    std::size_t i = 0;
    while (i < rle_len) {
        uint8_t b = rle_data[i++];
        uint8_t color = b & 0x7Fu;
        std::size_t run = 1;
        if (b & 0x80u) {
            if (i >= rle_len) return false;
            uint8_t b2 = rle_data[i++];
            if ((b2 & 0x80u) == 0) {
                run = b2;
            } else if ((b2 & 0xC0u) == 0x80u) {
                if (i >= rle_len) return false;
                run = (static_cast<std::size_t>(b2 & 0x3Fu) << 8) | rle_data[i++];
            } else if ((b2 & 0xE0u) == 0xC0u) {
                if (i + 1 >= rle_len) return false;
                run = (static_cast<std::size_t>(b2 & 0x1Fu) << 16) |
                      (static_cast<std::size_t>(rle_data[i]) << 8) |
                      rle_data[i + 1];
                i += 2;
            } else if ((b2 & 0xF0u) == 0xE0u) {
                if (i + 2 >= rle_len) return false;
                run = (static_cast<std::size_t>(b2 & 0x0Fu) << 24) |
                      (static_cast<std::size_t>(rle_data[i]) << 16) |
                      (static_cast<std::size_t>(rle_data[i + 1]) << 8) |
                      rle_data[i + 2];
                i += 3;
            } else {
                return false;
            }
        }
        if (pos + run > expected_pixels) return false;
        if (color != 0) {
            std::memset(out_gray7.data() + pos, color, run);
        }
        pos += run;
    }
    return pos == expected_pixels;
}

// --- RGB565 Preview Thumbnail RLE ---

void encode_cxdlp_preview_rle(const uint16_t* rgb565, std::size_t pixel_count, std::vector<uint8_t>& out_rle) {
    out_rle.clear();
    out_rle.reserve(pixel_count / 4);
    std::size_t i = 0;
    while (i < pixel_count) {
        uint16_t px = rgb565[i] & ~0x0020u;
        std::size_t run = 1;
        // Max run 4095 (0x0FFE -> +1 = 4095, matching native Halot Box)
        while (i + run < pixel_count && (rgb565[i + run] & ~0x0020u) == px && run < 4095) {
            ++run;
        }
        if (run == 1) {
            put_u16_le(out_rle, px);
        } else {
            put_u16_le(out_rle, static_cast<uint16_t>(px | 0x0020u));
            put_u16_le(out_rle, static_cast<uint16_t>(0x3000u | (run - 1u)));
        }
        i += run;
    }
}

bool decode_cxdlp_preview_rle(const uint8_t* rle_data, std::size_t rle_len,
                              std::vector<uint16_t>& out_rgb565, std::size_t expected_pixels)
{
    out_rgb565.clear();
    out_rgb565.reserve(expected_pixels);
    std::size_t i = 0;
    while (i + 1 < rle_len) {
        uint16_t val = get_u16_le(rle_data + i);
        i += 2;
        if ((val & 0x0020u) && (i + 1 < rle_len)) {
            uint16_t cnt_raw = get_u16_le(rle_data + i);
            if ((cnt_raw & 0xF000u) == 0x3000u) {
                i += 2;
                std::size_t cnt = static_cast<std::size_t>(cnt_raw & 0x0FFFu) + 1u;
                if (out_rgb565.size() + cnt > expected_pixels) return false;
                out_rgb565.insert(out_rgb565.end(), cnt, static_cast<uint16_t>(val & ~0x0020u));
                continue;
            }
        }
        if (out_rgb565.size() + 1 > expected_pixels) return false;
        out_rgb565.push_back(static_cast<uint16_t>(val & ~0x0020u));
    }
    return out_rgb565.size() == expected_pixels;
}

// --- Main Halot R6 Slicer ---

SliceResult slice_meshes_for_halot_r6(
    const std::vector<const Mesh*>& meshes,
    const std::vector<Mat4>& transforms,
    const HalotR6SliceSettings& settings,
    SlicedJob& out_job,
    const SliceProgressFn& progress_cb)
{
    if (meshes.empty() || meshes.size() != transforms.size()) {
        return {false, "No visible meshes to slice."};
    }

    const float lh = std::clamp(settings.layer_height_mm, 0.01f, 0.25f);

    // 1. Transform all meshes into world space via AVX 1.0 and build triangle array
    std::size_t total_tris = 0;
    for (const Mesh* m : meshes) {
        if (m) total_tris += m->triangle_count();
    }
    if (total_tris == 0) {
        return {false, "Selected meshes contain zero triangles."};
    }

    std::vector<WorldTri> tris;
    tris.reserve(total_tris);
    AABB world_bounds;

    for (std::size_t idx = 0; idx < meshes.size(); ++idx) {
        const Mesh* m = meshes[idx];
        if (!m || m->empty()) continue;
        const std::size_t nv = m->vertex_count();
        AlignedVector<float> tx(nv), ty(nv), tz(nv);
        avx_transform_points_copy(m->vx.data(), m->vy.data(), m->vz.data(),
                                  tx.data(), ty.data(), tz.data(), nv, transforms[idx]);
        AABB b = avx_compute_aabb(tx.data(), ty.data(), tz.data(), nv);
        world_bounds.expand(b);

        bool flip = (transforms[idx].determinant_3x3() < 0.0f);
        for (std::size_t t = 0; t < m->triangle_count(); ++t) {
            uint32_t a = m->i0[t];
            uint32_t b_i = flip ? m->i2[t] : m->i1[t];
            uint32_t c = flip ? m->i1[t] : m->i2[t];
            Vec3 v0{tx[a], ty[a], tz[a]};
            Vec3 v1{tx[b_i], ty[b_i], tz[b_i]};
            Vec3 v2{tx[c], ty[c], tz[c]};
            Vec3 n = (v1 - v0).cross(v2 - v0);
            if (n.length_sq() < 1e-16f) continue;
            WorldTri wt;
            wt.v0 = v0; wt.v1 = v1; wt.v2 = v2;
            wt.normal = n.normalized();
            wt.min_z = std::min({v0.z, v1.z, v2.z});
            wt.max_z = std::max({v0.z, v1.z, v2.z});
            tris.push_back(wt);
        }
    }

    if (tris.empty() || !world_bounds.valid()) {
        return {false, "No valid triangles after transform."};
    }

    // Optional auto-center XY and auto-drop Z onto Halot R6 build plate
    Vec3 shift{0.0f, 0.0f, 0.0f};
    if (settings.auto_center_xy) {
        Vec3 c = world_bounds.center();
        shift.x = -c.x;
        shift.y = -c.y;
    }
    if (settings.auto_drop_z) {
        shift.z = -world_bounds.min_pt.z;
    }

    if (std::fabs(shift.x) > 1e-6f || std::fabs(shift.y) > 1e-6f || std::fabs(shift.z) > 1e-6f) {
        world_bounds = AABB{};
        for (auto& t : tris) {
            t.v0 += shift;
            t.v1 += shift;
            t.v2 += shift;
            t.min_z += shift.z;
            t.max_z += shift.z;
            world_bounds.expand(t.v0);
            world_bounds.expand(t.v1);
            world_bounds.expand(t.v2);
        }
    }

    const float half_w = HalotR6Profile::kDisplayWidthMm * 0.5f;
    const float half_h = HalotR6Profile::kDisplayHeightMm * 0.5f;
    bool clipped = (world_bounds.min_pt.x < -half_w || world_bounds.max_pt.x > half_w ||
                    world_bounds.min_pt.y < -half_h || world_bounds.max_pt.y > half_h ||
                    world_bounds.max_pt.z > HalotR6Profile::kMachineZMm);

    float max_z = std::min(world_bounds.max_pt.z, HalotR6Profile::kMachineZMm);
    if (max_z <= 1e-4f) {
        return {false, "Model lies entirely below Z=0 build plate."};
    }

    uint32_t layer_count = static_cast<uint32_t>(std::ceil(max_z / lh));
    if (layer_count == 0) layer_count = 1;

    // 2. Bucket triangles by intersecting layer indices for O(active_tris) slicing
    std::vector<std::vector<uint32_t>> layer_buckets(layer_count);
    for (uint32_t ti = 0; ti < static_cast<uint32_t>(tris.size()); ++ti) {
        const auto& t = tris[ti];
        if (t.max_z < 0.0f || t.min_z > max_z) continue;
        int l0 = std::max(0, static_cast<int>(std::floor(t.min_z / lh)));
        int l1 = std::min(static_cast<int>(layer_count) - 1, static_cast<int>(std::floor(t.max_z / lh)));
        for (int l = l0; l <= l1; ++l) {
            float z_sample = (static_cast<float>(l) + 0.5f) * lh;
            if (t.min_z <= z_sample && t.max_z >= z_sample) {
                layer_buckets[static_cast<std::size_t>(l)].push_back(ti);
            }
        }
    }

    out_job = SlicedJob{};
    out_job.settings = settings;
    out_job.settings.layer_height_mm = lh;
    out_job.total_height_mm = static_cast<float>(layer_count) * lh;
    out_job.layers.resize(layer_count);

    // 3. Render 300x300 and 120x120 isometric previews for the Halot R6 touchscreen
    render_isometric_preview(tris, world_bounds, 300, 300, out_job.preview_large_rgb565);
    render_isometric_preview(tris, world_bounds, 120, 120, out_job.preview_small_rgb565);

    // 4. Parallel layer slicing + scanline rasterization + immediate RLE compression
    const float inv_pitch = 1.0f / HalotR6Profile::kPixelPitchMm;
    std::atomic<std::size_t> done_layers{0};
    std::atomic<bool> cancelled{false};

    #ifdef SANDYR6_HAS_OPENMP
    #pragma omp parallel
    #endif
    {
        // Thread-local reusable buffers (keeps peak DDR3 RAM tiny: ~4 MB per core!)
        std::vector<Seg2D> segs;
        segs.reserve(2048);
        std::vector<uint8_t> gray_fb;

        #ifdef SANDYR6_HAS_OPENMP
        #pragma omp for schedule(dynamic, 4)
        #endif
        for (uint32_t l = 0; l < layer_count; ++l) {
            if (cancelled.load(std::memory_order_relaxed)) continue;

            float z_sample = (static_cast<float>(l) + 0.5f) * lh;
            segs.clear();

            for (uint32_t ti : layer_buckets[l]) {
                const auto& t = tris[ti];
                const Vec3 v[3] = {t.v0, t.v1, t.v2};
                const bool above[3] = {v[0].z >= z_sample, v[1].z >= z_sample, v[2].z >= z_sample};
                int n_above = static_cast<int>(above[0]) + static_cast<int>(above[1]) + static_cast<int>(above[2]);
                if (n_above == 0 || n_above == 3) continue;

                Vec3 pts[2];
                int npts = 0;
                for (int e = 0; e < 3; ++e) {
                    int e2 = (e + 1) % 3;
                    if (above[e] != above[e2]) {
                        float dz = v[e2].z - v[e].z;
                        float frac = (std::fabs(dz) > 1e-12f) ? ((z_sample - v[e].z) / dz) : 0.5f;
                        pts[npts++] = v[e] + (v[e2] - v[e]) * frac;
                    }
                }
                if (npts == 2) {
                    // Orient 2D slice contour CCW around solid interior (right-hand outward normal aligns with tri normal)
                    float dx = pts[1].x - pts[0].x;
                    float dy = pts[1].y - pts[0].y;
                    if (dy * t.normal.x - dx * t.normal.y < 0.0f) {
                        std::swap(pts[0], pts[1]);
                    }
                    segs.push_back({pts[0].x, pts[0].y, pts[1].x, pts[1].y});
                }
            }

            uint64_t cured_px = 0;
            rasterize_layer_gray7(segs, HalotR6Profile::kResX, HalotR6Profile::kResY,
                                  half_w, half_h, inv_pitch, settings.anti_aliasing,
                                  gray_fb, cured_px);

            bool is_bottom = (l < settings.bottom_layer_count);
            SlicedLayer& sl = out_job.layers[l];
            sl.z_mm = static_cast<float>(l + 1) * lh;
            sl.exposure_s = is_bottom ? settings.bottom_exposure_s : settings.normal_exposure_s;
            sl.light_off_s = is_bottom ? settings.bottom_light_off_s : settings.light_off_delay_s;
            sl.lift_height_mm = is_bottom ? settings.bottom_lift_height_mm : settings.lift_height_mm;
            sl.lift_speed_mm_m = is_bottom ? settings.bottom_lift_speed_mm_m : settings.lift_speed_mm_m;
            sl.retract_speed_mm_m = settings.retract_speed_mm_m;
            sl.light_pwm = static_cast<float>(is_bottom ? settings.bottom_light_pwm : settings.light_pwm);
            sl.cured_pixels = cured_px;
            encode_cxdlp_layer_rle(gray_fb.data(), gray_fb.size(), sl.rle_data);

            std::size_t done = done_layers.fetch_add(1, std::memory_order_relaxed) + 1;
            if (progress_cb && !cancelled.load(std::memory_order_relaxed)) {
                if (!progress_cb(done, layer_count)) {
                    cancelled.store(true, std::memory_order_relaxed);
                }
            }
        }
    }

    if (cancelled.load()) {
        out_job.layers.clear();
        return {false, "Slicing cancelled by user."};
    }

    // 5. Trim empty top layers (keep at least 1 layer)
    while (out_job.layers.size() > 1 && out_job.layers.back().cured_pixels == 0) {
        out_job.layers.pop_back();
    }
    out_job.total_height_mm = static_cast<float>(out_job.layers.size()) * lh;

    // 6. Compute resin volume (mL), weight (g), cost, and estimated print time (s)
    uint64_t total_cured_px = 0;
    double total_time_s = 0.0;
    for (const auto& sl : out_job.layers) {
        total_cured_px += sl.cured_pixels;
        double lift_s = (sl.lift_speed_mm_m > 1.0f) ? (sl.lift_height_mm / (sl.lift_speed_mm_m / 60.0)) : 5.0;
        double ret_s  = (sl.retract_speed_mm_m > 1.0f) ? (sl.lift_height_mm / (sl.retract_speed_mm_m / 60.0)) : 5.0;
        total_time_s += static_cast<double>(sl.exposure_s) + static_cast<double>(sl.light_off_s) + lift_s + ret_s;
    }

    double pixel_vol_mm3 = static_cast<double>(HalotR6Profile::kPixelPitchMm) *
                           static_cast<double>(HalotR6Profile::kPixelPitchMm) *
                           static_cast<double>(lh);
    out_job.volume_ml = static_cast<float>((static_cast<double>(total_cured_px) * pixel_vol_mm3) / 1000.0);
    out_job.weight_g  = out_job.volume_ml * settings.resin_density_g_ml;
    out_job.cost      = out_job.volume_ml * (settings.resin_cost_per_liter / 1000.0f);
    out_job.estimated_print_time_s = static_cast<uint32_t>(std::llround(total_time_s));

    SliceResult res;
    res.ok = true;
    res.clipped_to_build_volume = clipped;
    res.message = "Sliced " + std::to_string(out_job.layers.size()) + " layers (" +
                  std::to_string(static_cast<int>(std::round(out_job.total_height_mm * 100.0f)) / 100.0f) +
                  " mm) for Creality Halot R6.";
    return res;
}

// --- Exact Creality Halot R6 .cxdlpv4 Binary Writer ---

SliceResult write_cxdlpv4_file(const std::string& path, const SlicedJob& job) {
    if (job.layers.empty()) {
        return {false, "Cannot write .cxdlpv4: no sliced layers."};
    }

    // Encode previews
    std::vector<uint8_t> prev_large_rle, prev_small_rle;
    if (job.preview_large_rgb565.size() == 300 * 300) {
        encode_cxdlp_preview_rle(job.preview_large_rgb565.data(), 300 * 300, prev_large_rle);
    } else {
        std::vector<uint16_t> blank(300 * 300, pack_rgb565(20, 26, 36));
        encode_cxdlp_preview_rle(blank.data(), 300 * 300, prev_large_rle);
    }
    if (job.preview_small_rgb565.size() == 120 * 120) {
        encode_cxdlp_preview_rle(job.preview_small_rgb565.data(), 120 * 120, prev_small_rle);
    } else {
        std::vector<uint16_t> blank(120 * 120, pack_rgb565(20, 26, 36));
        encode_cxdlp_preview_rle(blank.data(), 120 * 120, prev_small_rle);
    }

    // Pre-estimate total file size and check against 10 GB DDR3 RAM budget
    std::size_t est_size = 1024 + prev_large_rle.size() + prev_small_rle.size() + job.layers.size() * 84;
    for (const auto& sl : job.layers) est_size += sl.rle_data.size();
    if (!MemoryBudget::instance().can_allocate(est_size)) {
        return {false, "Output .cxdlpv4 file size (" + MemoryBudget::format_bytes(est_size) +
                       ") exceeds 10 GB DDR3 RAM budget."};
    }

    std::vector<uint8_t> buf;
    buf.reserve(est_size + 64);

    // 1. Prefix: Big-Endian length-prefixed magic ("CXSW3DV2\0"), BE version u16 (4), BE machine ("HALOT-R6\0")
    const char* magic = HalotR6Profile::kMagic;
    const uint32_t magic_len = static_cast<uint32_t>(std::strlen(magic) + 1);
    put_u32_be(buf, magic_len);
    buf.insert(buf.end(), magic, magic + magic_len);
    put_u16_be(buf, HalotR6Profile::kFormatVersion);

    const char* mach = HalotR6Profile::kMachineName;
    const uint32_t mach_len = static_cast<uint32_t>(std::strlen(mach) + 1);
    put_u32_be(buf, mach_len);
    buf.insert(buf.end(), mach, mach + mach_len);

    // 2. Main Header (80 bytes, LE, starting at 0x001C)
    put_u16_le(buf, job.res_x);                                       // +0x00 (0x1C)
    put_u16_le(buf, job.res_y);                                       // +0x02 (0x1E)
    put_f32_le(buf, job.display_width_mm);                            // +0x04 (0x20)
    put_f32_le(buf, job.display_height_mm);                           // +0x08 (0x24)
    put_f32_le(buf, job.machine_z_mm);                                // +0x0C (0x28)
    put_f32_le(buf, job.total_height_mm);                             // +0x10 (0x2C)
    put_f32_le(buf, job.settings.layer_height_mm);                    // +0x14 (0x30)
    put_u32_le(buf, job.settings.bottom_layer_count);                 // +0x18 (0x34)
    const std::size_t off_prev_large_hdr   = buf.size(); put_u32_le(buf, 0); // 0x38
    const std::size_t off_layer_table      = buf.size(); put_u32_le(buf, 0); // 0x3C
    put_u32_le(buf, static_cast<uint32_t>(job.layers.size()));        // 0x40
    const std::size_t off_prev_small_hdr   = buf.size(); put_u32_le(buf, 0); // 0x44
    put_u32_le(buf, job.estimated_print_time_s);                      // 0x48
    put_u32_le(buf, 0);                                               // 0x4C projectionType
    const std::size_t off_print_params     = buf.size(); put_u32_le(buf, 0); // 0x50
    put_u32_le(buf, 68);                                              // 0x54 printParamsSize
    put_u32_le(buf, job.settings.anti_aliasing > 1 ? job.settings.anti_aliasing : 0); // 0x58
    put_u16_le(buf, job.settings.light_pwm);                          // 0x5C
    put_u16_le(buf, job.settings.bottom_light_pwm);                   // 0x5E
    put_u32_le(buf, 0);                                               // 0x60 encryptionKey = 0
    const std::size_t off_slicer_cfg       = buf.size(); put_u32_le(buf, 0); // 0x64
    put_u32_le(buf, 76);                                              // 0x68 slicerConfigSize

    // 3. Large Preview (300x300)
    const uint32_t prev_large_hdr_pos = static_cast<uint32_t>(buf.size());
    patch_u32_le(buf, off_prev_large_hdr, prev_large_hdr_pos);
    put_u32_le(buf, 300);
    put_u32_le(buf, 300);
    put_u32_le(buf, prev_large_hdr_pos + 32u);
    put_u32_le(buf, static_cast<uint32_t>(prev_large_rle.size()));
    buf.insert(buf.end(), 16, 0);
    buf.insert(buf.end(), prev_large_rle.begin(), prev_large_rle.end());

    // 4. Small Preview (120x120)
    const uint32_t prev_small_hdr_pos = static_cast<uint32_t>(buf.size());
    patch_u32_le(buf, off_prev_small_hdr, prev_small_hdr_pos);
    put_u32_le(buf, 120);
    put_u32_le(buf, 120);
    put_u32_le(buf, prev_small_hdr_pos + 32u);
    put_u32_le(buf, static_cast<uint32_t>(prev_small_rle.size()));
    buf.insert(buf.end(), 16, 0);
    buf.insert(buf.end(), prev_small_rle.begin(), prev_small_rle.end());

    // 5. Print Parameters Block (68 bytes + 12-byte extension)
    const uint32_t print_params_pos = static_cast<uint32_t>(buf.size());
    patch_u32_le(buf, off_print_params, print_params_pos);
    put_f32_le(buf, job.settings.bottom_lift_height_mm);  // +0
    put_f32_le(buf, job.settings.bottom_lift_speed_mm_m); // +4
    put_f32_le(buf, job.settings.lift_height_mm);         // +8
    put_f32_le(buf, job.settings.lift_speed_mm_m);        // +12
    put_f32_le(buf, job.settings.retract_speed_mm_m);     // +16
    put_f32_le(buf, job.volume_ml);                       // +20
    put_f32_le(buf, job.weight_g);                        // +24
    put_f32_le(buf, job.cost);                            // +28
    put_f32_le(buf, job.settings.bottom_light_off_s);     // +32
    put_f32_le(buf, job.settings.light_off_delay_s);      // +36
    put_u32_le(buf, job.settings.bottom_layer_count);     // +40
    put_f32_le(buf, job.settings.normal_exposure_s);      // +44
    put_f32_le(buf, job.settings.bottom_exposure_s);      // +48
    put_f32_le(buf, 0.0f);                                // +52 bottomLiftHeight2
    put_f32_le(buf, 0.0f);                                // +56 bottomLiftSpeed2
    put_f32_le(buf, 0.0f);                                // +60 liftHeight2
    put_u32_le(buf, 1);                                   // +64 waitMode
    // 12-byte extension matching reference Halot R6 layout
    put_u32_le(buf, 0);
    put_u32_le(buf, 53);
    put_u32_le(buf, 0);

    // 6. Slicer Extra Config Block (76 bytes)
    const uint32_t slicer_cfg_pos = static_cast<uint32_t>(buf.size());
    patch_u32_le(buf, off_slicer_cfg, slicer_cfg_pos);
    for (int i = 0; i < 14; ++i) put_u32_le(buf, 0);      // +0..+55
    put_f32_le(buf, job.settings.bottom_exposure_s);      // +56
    put_f32_le(buf, job.settings.normal_exposure_s);      // +60
    for (int i = 0; i < 3; ++i) put_u32_le(buf, 0);       // +64..+75

    // 7. Layer Definition Table (40 bytes * N)
    const uint32_t layer_table_pos = static_cast<uint32_t>(buf.size());
    patch_u32_le(buf, off_layer_table, layer_table_pos);
    std::vector<std::size_t> layer_off_patches(job.layers.size());
    for (std::size_t i = 0; i < job.layers.size(); ++i) {
        const auto& sl = job.layers[i];
        put_f32_le(buf, sl.z_mm);
        put_f32_le(buf, sl.exposure_s);
        put_f32_le(buf, sl.light_off_s);
        layer_off_patches[i] = buf.size();
        put_u32_le(buf, 0); // patched below
        put_u32_le(buf, static_cast<uint32_t>(44u + sl.rle_data.size()));
        buf.insert(buf.end(), 20, 0);
    }

    // 8. Layer Data Blocks (44-byte per-layer motion/light header + 7-bit RLE stream)
    for (std::size_t i = 0; i < job.layers.size(); ++i) {
        const auto& sl = job.layers[i];
        const uint32_t data_pos = static_cast<uint32_t>(buf.size());
        patch_u32_le(buf, layer_off_patches[i], data_pos);

        put_f32_le(buf, sl.lift_height_mm);     // [0]
        put_f32_le(buf, sl.lift_speed_mm_m);    // [1]
        put_f32_le(buf, 0.0f);                  // [2] liftHeight2
        put_f32_le(buf, 0.0f);                  // [3] liftSpeed2
        put_f32_le(buf, sl.retract_speed_mm_m); // [4]
        put_f32_le(buf, 0.0f);                  // [5] retractSpeed2
        put_f32_le(buf, 0.0f);                  // [6] waitBeforeCure
        put_f32_le(buf, 0.0f);                  // [7] waitAfterCure
        put_f32_le(buf, 0.0f);                  // [8] waitAfterLift
        put_f32_le(buf, 0.0f);                  // [9] reserved
        put_f32_le(buf, sl.light_pwm);          // [10] lightPWM (255.0)
        buf.insert(buf.end(), sl.rle_data.begin(), sl.rle_data.end());
    }

    // 9. Footer: 4-byte Big-Endian CRC-32/IEEE0 over entire payload
    const uint32_t crc = cxdlpv4_crc32_ieee0(buf.data(), buf.size());
    put_u32_be(buf, crc);

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return {false, "Unable to open output file for writing: " + path};
    }
    out.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    if (!out.good()) {
        return {false, "Disk write error while writing .cxdlpv4 file."};
    }

    return {true, "Wrote " + MemoryBudget::format_bytes(buf.size()) +
                  " (" + std::to_string(job.layers.size()) + " layers) to " + path};
}

// --- .cxdlpv4 Inspector / Validator ---

Cxdlpv4FileInfo inspect_cxdlpv4_file(const std::string& path, bool verify_all_layers) {
    Cxdlpv4FileInfo info;
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        info.error = "Unable to open file: " + path;
        return info;
    }
    std::streamsize sz = in.tellg();
    if (sz < 128) {
        info.error = "File too small to be a valid .cxdlpv4.";
        return info;
    }
    std::vector<uint8_t> data(static_cast<std::size_t>(sz));
    in.seekg(0, std::ios::beg);
    in.read(reinterpret_cast<char*>(data.data()), sz);

    // Check CRC-32/IEEE0 footer (last 4 bytes BE)
    info.stored_crc32 = get_u32_be(data.data() + data.size() - 4);
    info.computed_crc32 = cxdlpv4_crc32_ieee0(data.data(), data.size() - 4);
    info.checksum_valid = (info.stored_crc32 == info.computed_crc32);

    // Prefix
    std::size_t pos = 0;
    uint32_t magic_len = get_u32_be(data.data() + pos); pos += 4;
    if (magic_len == 0 || pos + magic_len + 6 > data.size()) {
        info.error = "Invalid magic string length.";
        return info;
    }
    info.magic.assign(reinterpret_cast<const char*>(data.data() + pos), magic_len - 1);
    pos += magic_len;

    info.version = get_u16_be(data.data() + pos); pos += 2;
    uint32_t mach_len = get_u32_be(data.data() + pos); pos += 4;
    if (mach_len == 0 || pos + mach_len + 80 > data.size()) {
        info.error = "Invalid machine name length.";
        return info;
    }
    info.machine_name.assign(reinterpret_cast<const char*>(data.data() + pos), mach_len - 1);
    pos += mach_len;

    // Main header (80 bytes)
    info.res_x               = get_u16_le(data.data() + pos + 0);
    info.res_y               = get_u16_le(data.data() + pos + 2);
    info.display_width_mm    = get_f32_le(data.data() + pos + 4);
    info.display_height_mm   = get_f32_le(data.data() + pos + 8);
    info.machine_z_mm        = get_f32_le(data.data() + pos + 12);
    info.total_height_mm     = get_f32_le(data.data() + pos + 16);
    info.layer_height_mm     = get_f32_le(data.data() + pos + 20);
    info.bottom_layer_count  = get_u32_le(data.data() + pos + 24);
    uint32_t prev_large_off  = get_u32_le(data.data() + pos + 28);
    uint32_t layer_table_off = get_u32_le(data.data() + pos + 32);
    info.layer_count         = get_u32_le(data.data() + pos + 36);
    uint32_t prev_small_off  = get_u32_le(data.data() + pos + 40);
    info.print_time_s        = get_u32_le(data.data() + pos + 44);
    uint32_t print_params_off = get_u32_le(data.data() + pos + 52);

    if (prev_large_off + 16 <= data.size()) {
        info.preview_large_w = get_u32_le(data.data() + prev_large_off + 0);
        info.preview_large_h = get_u32_le(data.data() + prev_large_off + 4);
        uint32_t doff = get_u32_le(data.data() + prev_large_off + 8);
        uint32_t dlen = get_u32_le(data.data() + prev_large_off + 12);
        if (verify_all_layers && doff + dlen <= data.size()) {
            std::vector<uint16_t> px;
            if (!decode_cxdlp_preview_rle(data.data() + doff, dlen, px,
                                          static_cast<std::size_t>(info.preview_large_w) * info.preview_large_h)) {
                info.error = "Large preview RLE decode failed.";
                return info;
            }
        }
    }
    if (prev_small_off + 16 <= data.size()) {
        info.preview_small_w = get_u32_le(data.data() + prev_small_off + 0);
        info.preview_small_h = get_u32_le(data.data() + prev_small_off + 4);
        uint32_t doff = get_u32_le(data.data() + prev_small_off + 8);
        uint32_t dlen = get_u32_le(data.data() + prev_small_off + 12);
        if (verify_all_layers && doff + dlen <= data.size()) {
            std::vector<uint16_t> px;
            if (!decode_cxdlp_preview_rle(data.data() + doff, dlen, px,
                                          static_cast<std::size_t>(info.preview_small_w) * info.preview_small_h)) {
                info.error = "Small preview RLE decode failed.";
                return info;
            }
        }
    }
    if (print_params_off + 52 <= data.size()) {
        info.volume_ml         = get_f32_le(data.data() + print_params_off + 20);
        info.weight_g          = get_f32_le(data.data() + print_params_off + 24);
        info.exposure_s        = get_f32_le(data.data() + print_params_off + 44);
        info.bottom_exposure_s = get_f32_le(data.data() + print_params_off + 48);
    }

    if (verify_all_layers) {
        if (layer_table_off + static_cast<std::size_t>(info.layer_count) * 40 > data.size()) {
            info.error = "Layer definition table truncated.";
            return info;
        }
        std::vector<uint8_t> fb;
        const std::size_t expected_px = static_cast<std::size_t>(info.res_x) * info.res_y;
        for (uint32_t i = 0; i < info.layer_count; ++i) {
            std::size_t lo = layer_table_off + static_cast<std::size_t>(i) * 40;
            uint32_t doff = get_u32_le(data.data() + lo + 12);
            uint32_t dlen = get_u32_le(data.data() + lo + 16);
            if (dlen < 44 || static_cast<std::size_t>(doff) + dlen > data.size() - 4) {
                info.error = "Layer " + std::to_string(i) + " data out of bounds.";
                return info;
            }
            if (!decode_cxdlp_layer_rle(data.data() + doff + 44, dlen - 44, fb, expected_px)) {
                info.error = "Layer " + std::to_string(i) + " RLE decode pixel count mismatch.";
                return info;
            }
        }
    }

    info.ok = true;
    return info;
}

PrintEstimate estimate_halot_r6_print(
    const std::vector<const Mesh*>& meshes,
    const std::vector<Mat4>& transforms,
    const std::vector<bool>& is_support_flags,
    const HalotR6SliceSettings& settings,
    float wash_loss_percent,
    float bottle_size_ml)
{
    PrintEstimate est;
    if (meshes.empty() || meshes.size() != transforms.size() || meshes.size() != is_support_flags.size()) {
        return est;
    }

    AABB combined;
    double model_vol_mm3 = 0.0;
    double support_vol_mm3 = 0.0;

    for (std::size_t i = 0; i < meshes.size(); ++i) {
        const Mesh* m = meshes[i];
        if (!m || m->empty()) continue;

        // World AABB from 8 local corners
        if (m->local_bounds.valid()) {
            const Vec3& mn = m->local_bounds.min_pt;
            const Vec3& mx = m->local_bounds.max_pt;
            for (int c = 0; c < 8; ++c) {
                Vec3 pt{
                    (c & 1) ? mx.x : mn.x,
                    (c & 2) ? mx.y : mn.y,
                    (c & 4) ? mx.z : mn.z
                };
                combined.expand(transforms[i].transform_point(pt));
            }
        }

        // Exact world volume = |det(upper 3x3)| * |local signed volume|
        double det3 = std::fabs(static_cast<double>(transforms[i].determinant_3x3()));
        double vol_mm3 = std::fabs(m->last_metrics.signed_volume_mm3) * det3;
        if (is_support_flags[i]) support_vol_mm3 += vol_mm3;
        else                     model_vol_mm3   += vol_mm3;
    }

    if (!combined.valid()) return est;
    est.has_geometry = true;
    est.size_mm = combined.size();

    float min_z = settings.auto_drop_z ? 0.0f : std::max(0.0f, combined.min_pt.z);
    float max_z = settings.auto_drop_z ? est.size_mm.z : combined.max_pt.z;
    est.print_height_mm = std::max(0.0f, max_z - min_z);

    if (settings.auto_center_xy) {
        est.fits_halot_r6 = (est.size_mm.x <= HalotR6Profile::kDisplayWidthMm + 0.05f &&
                             est.size_mm.y <= HalotR6Profile::kDisplayHeightMm + 0.05f &&
                             est.print_height_mm <= HalotR6Profile::kMachineZMm + 0.05f);
    } else {
        float hx = HalotR6Profile::kDisplayWidthMm * 0.5f;
        float hy = HalotR6Profile::kDisplayHeightMm * 0.5f;
        est.fits_halot_r6 = (combined.min_pt.x >= -hx - 0.05f && combined.max_pt.x <= hx + 0.05f &&
                             combined.min_pt.y >= -hy - 0.05f && combined.max_pt.y <= hy + 0.05f &&
                             max_z <= HalotR6Profile::kMachineZMm + 0.05f);
    }

    const float lh = std::clamp(settings.layer_height_mm, 0.01f, 0.25f);
    float clamped_h = std::min(est.print_height_mm, HalotR6Profile::kMachineZMm);
    est.total_layers = (clamped_h > 1e-4f) ? static_cast<uint32_t>(std::ceil(clamped_h / lh)) : 0u;
    est.bottom_layers = std::min(est.total_layers, settings.bottom_layer_count);
    est.normal_layers = est.total_layers - est.bottom_layers;

    // Detailed time model matching Creality Halot R6 motion profile
    est.bottom_exposure_total_s = static_cast<double>(est.bottom_layers) * static_cast<double>(settings.bottom_exposure_s);
    est.normal_exposure_total_s = static_cast<double>(est.normal_layers) * static_cast<double>(settings.normal_exposure_s);

    est.light_off_total_s =
        static_cast<double>(est.bottom_layers) * static_cast<double>(settings.bottom_light_off_s) +
        static_cast<double>(est.normal_layers) * static_cast<double>(settings.light_off_delay_s);

    const double bot_lift_s = (settings.bottom_lift_speed_mm_m > 1.0f)
        ? (static_cast<double>(settings.bottom_lift_height_mm) / (static_cast<double>(settings.bottom_lift_speed_mm_m) / 60.0))
        : 6.0;
    const double bot_ret_s = (settings.retract_speed_mm_m > 1.0f)
        ? (static_cast<double>(settings.bottom_lift_height_mm) / (static_cast<double>(settings.retract_speed_mm_m) / 60.0))
        : 6.0;
    const double norm_lift_s = (settings.lift_speed_mm_m > 1.0f)
        ? (static_cast<double>(settings.lift_height_mm) / (static_cast<double>(settings.lift_speed_mm_m) / 60.0))
        : 3.0;
    const double norm_ret_s = (settings.retract_speed_mm_m > 1.0f)
        ? (static_cast<double>(settings.lift_height_mm) / (static_cast<double>(settings.retract_speed_mm_m) / 60.0))
        : 5.0;

    // Leadscrew acceleration/deceleration & LCD switching overhead (~0.65 s/layer on Halot R6)
    constexpr double kPerLayerOverheadS = 0.65;
    est.z_motion_total_s =
        static_cast<double>(est.bottom_layers) * (bot_lift_s + bot_ret_s + kPerLayerOverheadS) +
        static_cast<double>(est.normal_layers) * (norm_lift_s + norm_ret_s + kPerLayerOverheadS);

    est.total_print_time_s = est.bottom_exposure_total_s + est.normal_exposure_total_s +
                             est.light_off_total_s + est.z_motion_total_s;

    // Resin volume (1 cm^3 = 1000 mm^3 = 1 mL)
    est.model_volume_ml = model_vol_mm3 / 1000.0;
    est.support_volume_ml = support_vol_mm3 / 1000.0;
    double raw_ml = est.model_volume_ml + est.support_volume_ml;
    est.wash_loss_ml = raw_ml * (std::clamp(static_cast<double>(wash_loss_percent), 0.0, 50.0) / 100.0);
    est.total_resin_ml = raw_ml + est.wash_loss_ml;
    est.total_weight_g = est.total_resin_ml * static_cast<double>(settings.resin_density_g_ml);
    est.estimated_cost = est.total_resin_ml * (static_cast<double>(settings.resin_cost_per_liter) / 1000.0);
    est.bottle_percent = (bottle_size_ml > 1.0f)
        ? ((est.total_resin_ml / static_cast<double>(bottle_size_ml)) * 100.0)
        : 0.0;

    return est;
}

// --- AVX-Accelerated Resin Exposure Estimator v2 (Creality Presets, Blends, Viscosity & Optical Factors) ---

ResinChemistryProfile get_resin_chemistry_profile(ResinType type) {
    // Fields: type, preset, name, ref_dens, ref_visc_mPa_s, beta, hygro, Ec, Dp, overcure, bot_cd, loff, lift_spd, bot_spd, lift_h, bot_layers
    switch (type) {
    case ResinType::FastHighSpeed:
        return {type, CrealityResinPreset::GenericFromResinType, "Fast / High-Speed (8K Rapid)",
                1.09f,  95.0f, 0.055f, 0.06f,  5.4f, 0.165f, 1.42f, 4.1f, 0.5f, 160.0f, 75.0f, 4.5f, 4};
    case ResinType::Standard:
        return {type, CrealityResinPreset::GenericFromResinType, "Standard Photopolymer",
                1.10f, 280.0f, 0.068f, 0.08f,  6.8f, 0.145f, 1.45f, 4.2f, 1.0f, 120.0f, 60.0f, 5.0f, 4};
    case ResinType::WaterWashable:
        return {type, CrealityResinPreset::GenericFromResinType, "Water-Washable",
                1.11f, 260.0f, 0.070f, 0.45f,  7.4f, 0.140f, 1.46f, 4.2f, 1.2f, 110.0f, 55.0f, 5.0f, 4};
    case ResinType::PlantBased:
        return {type, CrealityResinPreset::GenericFromResinType, "Plant-Based / Eco (Soybean)",
                1.08f, 320.0f, 0.076f, 0.38f,  7.8f, 0.138f, 1.48f, 4.3f, 1.5f, 100.0f, 50.0f, 5.5f, 5};
    case ResinType::AbsLike:
        return {type, CrealityResinPreset::GenericFromResinType, "ABS-Like (Tough Rigid)",
                1.12f, 420.0f, 0.072f, 0.06f,  8.4f, 0.135f, 1.48f, 4.3f, 1.5f, 100.0f, 50.0f, 5.5f, 5};
    case ResinType::ToughEngineering:
        return {type, CrealityResinPreset::GenericFromResinType, "Tough / Engineering (Nylon)",
                1.15f, 480.0f, 0.085f, 0.10f,  9.8f, 0.128f, 1.52f, 4.4f, 2.5f,  80.0f, 45.0f, 6.0f, 5};
    case ResinType::CeramicFilled:
        return {type, CrealityResinPreset::GenericFromResinType, "Ceramic-Filled / High-Density",
                1.45f, 620.0f, 0.090f, 0.05f, 10.2f, 0.118f, 1.52f, 4.4f, 3.0f,  75.0f, 40.0f, 6.5f, 6};
    case ResinType::FlexibleTpu:
        return {type, CrealityResinPreset::GenericFromResinType, "Flexible / Elastomeric (TPU)",
                1.14f, 550.0f, 0.092f, 0.08f, 11.2f, 0.122f, 1.55f, 4.5f, 3.0f,  65.0f, 35.0f, 7.0f, 6};
    case ResinType::CastableJewelry:
        return {type, CrealityResinPreset::GenericFromResinType, "Castable / Jewelry Wax-Resin",
                1.13f, 390.0f, 0.082f, 0.10f, 12.6f, 0.115f, 1.58f, 4.6f, 3.0f,  65.0f, 35.0f, 6.5f, 6};
    }
    return get_resin_chemistry_profile(ResinType::Standard);
}

ResinChemistryProfile get_creality_resin_chemistry_profile(CrealityResinPreset preset) {
    switch (preset) {
    case CrealityResinPreset::GenericFromResinType:
        return get_resin_chemistry_profile(ResinType::Standard);
    case CrealityResinPreset::CrealityStandard:
        return {ResinType::Standard, preset, "Creality Standard UV",
                1.12f, 280.0f, 0.068f, 0.08f,  6.8f, 0.145f, 1.45f, 4.2f, 1.0f, 120.0f, 55.0f, 5.5f, 4};
    case CrealityResinPreset::CrealityStandardPlus:
        return {ResinType::Standard, preset, "Creality Standard Plus (Rigid)",
                1.14f, 350.0f, 0.071f, 0.08f,  7.2f, 0.142f, 1.46f, 4.2f, 1.2f, 110.0f, 55.0f, 5.5f, 4};
    case CrealityResinPreset::CrealityPlantBasedPla:
        return {ResinType::PlantBased, preset, "Creality Plant-Based PLA",
                1.12f, 320.0f, 0.078f, 0.38f,  7.9f, 0.136f, 1.49f, 4.3f, 1.6f,  95.0f, 48.0f, 6.0f, 5};
    case CrealityResinPreset::CrealityWaterWashable:
        return {ResinType::WaterWashable, preset, "Creality Water-Washable",
                1.12f, 260.0f, 0.070f, 0.48f,  7.4f, 0.140f, 1.47f, 4.2f, 1.2f, 100.0f, 50.0f, 5.5f, 4};
    case CrealityResinPreset::CrealityWaterWashablePlus:
        return {ResinType::WaterWashable, preset, "Creality Water-Washable Plus",
                1.14f, 280.0f, 0.070f, 0.40f,  7.6f, 0.140f, 1.46f, 4.2f, 1.2f, 110.0f, 52.0f, 5.5f, 4};
    case CrealityResinPreset::CrealityAbsLike:
        return {ResinType::AbsLike, preset, "Creality ABS-Like",
                1.14f, 420.0f, 0.074f, 0.06f,  8.4f, 0.135f, 1.48f, 4.3f, 1.6f, 100.0f, 48.0f, 6.0f, 5};
    case CrealityResinPreset::CrealityAbsLike2:
        return {ResinType::AbsLike, preset, "Creality ABS-Like 2.0",
                1.15f, 500.0f, 0.079f, 0.06f,  8.9f, 0.132f, 1.50f, 4.4f, 2.0f,  90.0f, 45.0f, 6.0f, 5};
    case CrealityResinPreset::CrealityHighPrecision8K:
        return {ResinType::Standard, preset, "Creality 8K High-Precision",
                1.15f, 250.0f, 0.065f, 0.07f,  7.1f, 0.134f, 1.43f, 4.2f, 1.0f, 120.0f, 55.0f, 5.0f, 4};
    case CrealityResinPreset::CrealityFast:
        return {ResinType::FastHighSpeed, preset, "Creality Fast / High-Speed",
                1.13f,  85.0f, 0.054f, 0.06f,  5.2f, 0.168f, 1.42f, 4.1f, 0.5f, 155.0f, 65.0f, 5.0f, 4};
    case CrealityResinPreset::CrealityToughRigid:
        return {ResinType::ToughEngineering, preset, "Creality Tough / Engineering",
                1.16f, 480.0f, 0.084f, 0.10f,  9.6f, 0.128f, 1.52f, 4.4f, 2.2f,  85.0f, 45.0f, 6.5f, 5};
    case CrealityResinPreset::CrealityFlexible:
        return {ResinType::FlexibleTpu, preset, "Creality Flexible / Elastomeric",
                1.12f, 550.0f, 0.092f, 0.08f, 11.0f, 0.122f, 1.55f, 4.5f, 2.8f,  70.0f, 35.0f, 7.5f, 6};
    }
    return get_creality_resin_chemistry_profile(CrealityResinPreset::CrealityStandard);
}

ResinChemistryProfile blend_resin_chemistry_profiles(const std::vector<ResinBlendComponent>& components,
                                                     std::string* out_summary) {
    struct Entry {
        ResinChemistryProfile prof;
        float weight = 0.0f;
    };
    std::vector<Entry> valid;
    float sum_pct = 0.0f;
    for (const auto& c : components) {
        if (c.percent <= 0.001f) continue;
        bool merged = false;
        for (auto& e : valid) {
            if (e.prof.preset == c.preset) {
                e.weight += c.percent;
                merged = true;
                break;
            }
        }
        if (!merged) valid.push_back({get_creality_resin_chemistry_profile(c.preset), c.percent});
        sum_pct += c.percent;
    }

    if (valid.empty() || sum_pct <= 0.001f) {
        auto p = get_creality_resin_chemistry_profile(CrealityResinPreset::CrealityStandard);
        if (out_summary) *out_summary = p.name;
        return p;
    }
    for (auto& e : valid) e.weight /= sum_pct;
    if (valid.size() == 1) {
        if (out_summary) *out_summary = std::string("100% ") + valid[0].prof.name;
        return valid[0].prof;
    }

    ResinChemistryProfile out{};
    out.type = valid[0].prof.type;
    out.preset = valid[0].prof.preset;
    out.name = "Custom Resin Blend";
    out.ref_density_g_ml = 0.0f;
    out.viscosity_beta_per_c = 0.0f;
    out.hygroscopic_sensitivity = 0.0f;
    out.ec_mj_cm2 = 0.0f;
    out.overcure_factor = 0.0f;
    out.bottom_cd_factor = 0.0f;
    out.base_light_off_s = 0.0f;
    out.lift_speed_mm_m = 0.0f;
    out.bot_lift_spd_m = 0.0f;
    out.lift_height_mm = 0.0f;

    float log_visc = 0.0f;
    float inv_dp   = 0.0f; // Beer-Lambert attenuation coefficient alpha = 1/Dp mixes linearly!
    float bot_l_f  = 0.0f;
    float max_w    = -1.0f;
    std::string summary;
    for (const auto& e : valid) {
        const auto& p = e.prof;
        const float w = e.weight;
        if (w > max_w) { max_w = w; out.type = p.type; }
        log_visc                    += w * std::log(std::max(30.0f, p.ref_viscosity_mpa_s));
        inv_dp                      += w / std::max(0.04f, p.dp_mm);
        out.ref_density_g_ml        += w * p.ref_density_g_ml;
        out.viscosity_beta_per_c    += w * p.viscosity_beta_per_c;
        out.hygroscopic_sensitivity += w * p.hygroscopic_sensitivity;
        out.ec_mj_cm2               += w * p.ec_mj_cm2;
        out.overcure_factor         += w * p.overcure_factor;
        out.bottom_cd_factor        += w * p.bottom_cd_factor;
        out.base_light_off_s        += w * p.base_light_off_s;
        out.lift_speed_mm_m         += w * p.lift_speed_mm_m;
        out.bot_lift_spd_m          += w * p.bot_lift_spd_m;
        out.lift_height_mm          += w * p.lift_height_mm;
        bot_l_f                     += w * static_cast<float>(p.bot_layers);

        if (!summary.empty()) summary += " + ";
        summary += std::to_string(static_cast<int>(std::round(w * 100.0f))) + "% " + p.name;
    }
    out.ref_viscosity_mpa_s = std::exp(log_visc);
    out.dp_mm = (inv_dp > 1e-6f) ? (1.0f / inv_dp) : 0.145f;
    out.bot_layers = static_cast<uint32_t>(std::max(3.0f, std::round(bot_l_f)));
    if (out_summary) *out_summary = summary;
    return out;
}

ResinExposureEstimate estimate_resin_exposure(const ResinExposureInput& input) {
    // Resolve resin chemistry: Custom Blend > Creality Preset > Generic ResinType
    std::string blend_summary;
    ResinChemistryProfile prof{};
    bool has_blend = false;
    for (const auto& c : input.resin_blend) {
        if (c.percent > 0.001f) { has_blend = true; break; }
    }
    if (has_blend) {
        prof = blend_resin_chemistry_profiles(input.resin_blend, &blend_summary);
    } else if (input.creality_preset != CrealityResinPreset::GenericFromResinType) {
        prof = get_creality_resin_chemistry_profile(input.creality_preset);
        blend_summary = prof.name;
    } else {
        prof = get_resin_chemistry_profile(input.resin_type);
        blend_summary = prof.name;
    }

    const float density = (input.resin_density_g_ml > 0.5f)
        ? std::clamp(input.resin_density_g_ml, 0.80f, 2.50f)
        : prof.ref_density_g_ml;
    const float lh       = std::clamp(input.layer_height_mm, 0.01f, 0.25f);
    const float temp_c   = std::clamp(input.ambient_temp_c, 10.0f, 40.0f);
    const float hum_pct  = std::clamp(input.room_humidity_pct, 20.0f, 90.0f);
    const float uv_nom   = std::clamp(input.uv_intensity_mw_cm2, 1.0f, 20.0f);
    const int   fep_age  = std::clamp(input.fep_age_prints, 0, 250);
    const int   lcd_hrs  = std::clamp(input.lcd_age_hours, 0, 3000);

    // 1. Arrhenius liquid viscosity at vat temperature (drives radical diffusion & squeeze-film settle time!)
    const float temp_delta = std::clamp(25.0f - temp_c, -10.0f, 16.0f);
    const float visc_temp_mult = std::exp(prof.viscosity_beta_per_c * temp_delta);
    const float eff_visc_mpa_s = prof.ref_viscosity_mpa_s * visc_temp_mult;
    // Higher viscosity slightly slows monomer radical mobility -> minor Ec boost vs 280 mPa.s reference
    const float visc_ec_mul = std::clamp(std::pow(eff_visc_mpa_s / 280.0f, 0.075f), 0.90f, 1.24f);

    // 2. Density coupling: denser resin (higher oligomer/mineral load) raises Ec & shortens optical depth Dp
    const float density_ratio = density / prof.ref_density_g_ml;
    const float ec_density_mul = std::pow(density_ratio, 0.85f);
    const float dp_density_mul = std::pow(1.0f / density_ratio, 0.55f);

    // 3. Pigment optical absorption modifier
    float dp_pigment = 1.0f;
    float ec_pigment = 1.0f;
    switch (input.pigment) {
    case ResinPigment::ClearTranslucent: dp_pigment = 1.18f; ec_pigment = 0.92f; break;
    case ResinPigment::LightWhite:       dp_pigment = 1.05f; ec_pigment = 0.98f; break;
    case ResinPigment::StandardGray:     dp_pigment = 1.00f; ec_pigment = 1.00f; break;
    case ResinPigment::DarkBlack:        dp_pigment = 0.80f; ec_pigment = 1.10f; break;
    }

    // 4. Vat film UV transmittance, FEP micro-haze age & mono LCD / 405 nm LED aging
    float film_uv_trans = 1.00f;
    float film_peel_mul = 1.00f;
    switch (input.vat_film) {
    case VatFilmType::StandardFep: film_uv_trans = 1.00f; film_peel_mul = 1.00f; break;
    case VatFilmType::WornFep:     film_uv_trans = 0.92f; film_peel_mul = 1.24f; break;
    case VatFilmType::NfepPfa:     film_uv_trans = 1.01f; film_peel_mul = 0.82f; break;
    case VatFilmType::AcfFilm:     film_uv_trans = 0.95f; film_peel_mul = 0.72f; break;
    }
    const float fep_haze_trans = 1.0f - std::clamp(static_cast<float>(std::max(0, fep_age - 10)) / 200.0f, 0.0f, 1.0f) * 0.07f;
    const float lcd_age_trans  = std::clamp(1.0f - (static_cast<float>(lcd_hrs) / 1000.0f) * 0.10f, 0.65f, 1.0f);
    const float eff_uv_mw      = std::max(0.8f, uv_nom * film_uv_trans * fep_haze_trans * lcd_age_trans);

    // 5. Ambient temperature polymerization rate + humidity inhibition (for hygroscopic PLA / Water-Washable)
    const float temp_ec_mul = std::max(0.82f, 1.0f + temp_delta * 0.020f);
    const float hum_excess  = std::max(0.0f, hum_pct - 55.0f) / 35.0f;
    const float hum_ec_mul  = 1.0f + hum_excess * prof.hygroscopic_sensitivity * 0.12f;

    ResinExposureEstimate out;
    out.effective_blend_summary   = blend_summary;
    out.effective_viscosity_mpa_s = eff_visc_mpa_s;
    out.effective_density_g_ml    = density;
    out.effective_uv_mw_cm2       = eff_uv_mw;
    out.effective_ec_mj_cm2       = prof.ec_mj_cm2 * ec_density_mul * ec_pigment * temp_ec_mul * visc_ec_mul * hum_ec_mul;
    out.effective_dp_mm           = std::max(0.04f, prof.dp_mm * dp_density_mul * dp_pigment);
    out.target_cure_depth_mm      = lh * prof.overcure_factor;

    // 6. Pack 8 calibration layer heights + [target normal Cd, target bottom Cd] into a 16-float
    //    32-byte-aligned batch and evaluate all at once using Sandy Bridge AVX 1.0 / ARM NEON!
    alignas(32) float batch_cd[16] = {};
    alignas(32) float batch_exp[16] = {};
    for (std::size_t i = 0; i < 8; ++i) {
        batch_cd[i] = ResinExposureEstimate::kCurveLayerHeightsMm[i] * prof.overcure_factor;
    }
    batch_cd[8] = out.target_cure_depth_mm;
    const float bot_ref_lh = std::max(0.05f, lh);
    batch_cd[9] = bot_ref_lh * prof.bottom_cd_factor + 0.14f;

    avx_eval_jacobs_exposure_curve(batch_cd, batch_exp, 16,
                                   out.effective_ec_mj_cm2, out.effective_dp_mm, eff_uv_mw);

    auto round_01 = [](float v) { return std::round(v * 10.0f) / 10.0f; };
    auto round_05 = [](float v) { return std::round(v * 2.0f) / 2.0f; };

    for (std::size_t i = 0; i < 8; ++i) {
        out.curve_exposures_s[i] = std::clamp(round_01(batch_exp[i]), 0.5f, 30.0f);
    }

    out.recommended_normal_exposure_s = std::clamp(round_01(batch_exp[8]), 0.6f, 25.0f);

    // Bottom exposure: combine Jacobs burn-in curve with practical adhesion multiplier (10x..13x normal)
    float bot_from_curve = batch_exp[9];
    float bot_from_norm  = out.recommended_normal_exposure_s * 11.5f;
    float bot_blend      = 0.45f * bot_from_curve + 0.55f * bot_from_norm;
    out.recommended_bottom_exposure_s = std::clamp(round_05(bot_blend), 12.0f, 80.0f);

    // 7. Viscosity-driven squeeze-film light-off settle delay & lift motion tuning
    //    Thick / cold resins require longer rest time so resin finishes flowing out before UV fires!
    const float visc_settle_extra_s = std::max(0.0f, (eff_visc_mpa_s - 250.0f) / 260.0f) * 0.85f;
    const float dens_extra_s        = std::max(0.0f, (density - 1.12f) * 2.5f);
    out.recommended_light_off_s     = std::clamp(round_05(prof.base_light_off_s + visc_settle_extra_s + dens_extra_s), 0.5f, 8.0f);

    const float visc_speed_div = std::clamp(std::pow((eff_visc_mpa_s / std::max(80.0f, prof.ref_viscosity_mpa_s)) * film_peel_mul, 0.42f),
                                            0.75f, 2.25f);
    const float dens_speed_mul = std::clamp(prof.ref_density_g_ml / density, 0.70f, 1.15f);
    const float speed_scale    = std::clamp(dens_speed_mul / visc_speed_div, 0.45f, 1.25f);
    out.recommended_lift_speed_mm_m    = std::clamp(std::round((prof.lift_speed_mm_m * speed_scale) / 5.0f) * 5.0f, 35.0f, 200.0f);
    out.recommended_bot_lift_speed_m   = std::clamp(std::round((prof.bot_lift_spd_m * std::sqrt(speed_scale)) / 5.0f) * 5.0f, 25.0f, 100.0f);
    out.recommended_retract_speed_mm_m = std::clamp(out.recommended_lift_speed_mm_m, 55.0f, 180.0f);

    const float peel_lift_extra = (input.model_footprint_mm2 > 2500.0f ? 1.5f : (input.model_footprint_mm2 > 1000.0f ? 0.5f : 0.0f)) +
                                  (eff_visc_mpa_s > 650.0f ? 1.0f : (eff_visc_mpa_s > 450.0f ? 0.5f : 0.0f)) +
                                  (input.vat_film == VatFilmType::WornFep ? 1.5f : 0.0f) +
                                  (fep_age >= 80 ? 1.0f : (fep_age >= 40 ? 0.5f : 0.0f));
    out.recommended_lift_height_mm     = std::clamp(round_05(prof.lift_height_mm + peel_lift_extra), 4.0f, 12.0f);
    out.recommended_bot_lift_height_mm = std::clamp(out.recommended_lift_height_mm + 1.0f, 5.0f, 14.0f);
    out.recommended_bottom_layers      = prof.bot_layers + ((input.model_footprint_mm2 > 2500.0f) ? 1u : 0u);

    // 8. Actionable calibration notes
    std::string notes;
    if (temp_c < 20.0f) {
        notes += "Cold vat (<20 C, ~" + std::to_string(static_cast<int>(std::round(eff_visc_mpa_s))) +
                 " mPa.s): warm resin bottle to 25-28 C for sharper cures and shorter light-off. ";
    } else if (eff_visc_mpa_s >= 500.0f) {
        notes += "High viscosity (~" + std::to_string(static_cast<int>(std::round(eff_visc_mpa_s))) +
                 " mPa.s): extra light-off delay prevents blooming & Z-squish. ";
    }
    if (lcd_hrs >= 500) {
        notes += "LCD aging (" + std::to_string(lcd_hrs) + " hrs, eff UV " +
                 std::to_string(static_cast<int>(std::round(eff_uv_mw * 10.0f)) / 10) + "." +
                 std::to_string(static_cast<int>(std::round(eff_uv_mw * 10.0f)) % 10) +
                 " mW/cm^2): exposure boosted to compensate. ";
    }
    if (input.vat_film == VatFilmType::WornFep || fep_age >= 80) {
        notes += "Cloudy/aged FEP attenuates UV (-8%) and adds slack: exposure & lift height bumped. ";
    } else if (input.vat_film == VatFilmType::AcfFilm) {
        notes += "ACF matte film: +5% exposure compensation with faster low-peel lift. ";
    }
    if (density >= 1.25f) {
        notes += "High-density resin (>1.25 g/mL): stir/shake well & keep extra light-off delay. ";
    }
    if (input.pigment == ResinPigment::ClearTranslucent) {
        notes += "Clear resin: watch for Z light-bleed on overhangs. ";
    } else if (input.pigment == ResinPigment::DarkBlack) {
        notes += "Dark/Black pigment: boosted exposure to compensate for UV absorption. ";
    }
    if (has_blend) {
        notes += "Custom blend (" + blend_summary + "): run a quick XP2/Cones exposure test (+/-0.2 s) after mixing. ";
    }
    if (notes.empty()) {
        notes = "Balanced baseline for Halot R6 405 nm mono LCD (~" +
                std::to_string(static_cast<int>(std::round(eff_visc_mpa_s))) +
                " mPa.s); fine-tune +/-0.2 s with a calibration matrix.";
    }
    out.advice = notes;
    return out;
}

} // namespace sandyr6
