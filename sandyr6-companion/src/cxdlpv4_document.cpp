#include "cxdlpv4_document.hpp"
#include "core/memory_budget.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace halot {

namespace {
uint16_t rd_u16_le(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
}
uint16_t rd_u16_be(const uint8_t* p) {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}
uint32_t rd_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}
uint32_t rd_u32_be(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}
float rd_f32_le(const uint8_t* p) {
    uint32_t u = rd_u32_le(p);
    float f = 0.0f;
    std::memcpy(&f, &u, sizeof(float));
    return f;
}
void wr_u32_le(std::vector<uint8_t>& b, std::size_t off, uint32_t v) {
    b[off + 0] = static_cast<uint8_t>(v & 0xFFu);
    b[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    b[off + 2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    b[off + 3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}
void wr_u32_be(std::vector<uint8_t>& b, std::size_t off, uint32_t v) {
    b[off + 0] = static_cast<uint8_t>((v >> 24) & 0xFFu);
    b[off + 1] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    b[off + 2] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    b[off + 3] = static_cast<uint8_t>(v & 0xFFu);
}
void wr_f32_le(std::vector<uint8_t>& b, std::size_t off, float f) {
    uint32_t u = 0;
    std::memcpy(&u, &f, sizeof(float));
    wr_u32_le(b, off, u);
}
} // namespace

void Cxdlpv4Document::clear() {
    loaded_ = false;
    file_path_.clear();
    file_name_.clear();
    raw_.clear();
    raw_.shrink_to_fit();
    info_ = {};
    params_ = {};
    main_hdr_off_ = print_params_off_ = slicer_cfg_off_ = layer_table_off_ = 0;
    layers_.clear();
    preview_large_.clear();
    preview_small_.clear();
}

bool Cxdlpv4Document::load_from_file(const std::string& path, std::string* out_error) {
    clear();

    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        if (out_error) *out_error = "Cannot open file: " + path;
        return false;
    }
    const std::streamsize sz = in.tellg();
    if (sz < 128) {
        if (out_error) *out_error = "File is too small to be a valid .cxdlpv4 container.";
        return false;
    }
    if (!sandyr6::MemoryBudget::instance().can_allocate(static_cast<std::size_t>(sz) + 16 * 1024 * 1024)) {
        if (out_error) *out_error = "File exceeds available 10 GB DDR3 RAM budget.";
        return false;
    }

    raw_.resize(static_cast<std::size_t>(sz));
    in.seekg(0, std::ios::beg);
    in.read(reinterpret_cast<char*>(raw_.data()), sz);
    if (!in.good()) {
        clear();
        if (out_error) *out_error = "Read error while loading .cxdlpv4 file.";
        return false;
    }

    // Footer CRC-32/IEEE0 check
    info_.stored_crc32   = rd_u32_be(raw_.data() + raw_.size() - 4);
    info_.computed_crc32 = sandyr6::cxdlpv4_crc32_ieee0(raw_.data(), raw_.size() - 4);
    info_.checksum_valid = (info_.stored_crc32 == info_.computed_crc32);

    // Prefix: magic, version, machine name
    std::size_t pos = 0;
    const uint32_t magic_len = rd_u32_be(raw_.data() + pos); pos += 4;
    if (magic_len == 0 || pos + magic_len + 6 > raw_.size()) {
        clear();
        if (out_error) *out_error = "Invalid .cxdlpv4 magic header length.";
        return false;
    }
    info_.magic.assign(reinterpret_cast<const char*>(raw_.data() + pos), magic_len - 1);
    pos += magic_len;

    info_.version = rd_u16_be(raw_.data() + pos); pos += 2;
    const uint32_t mach_len = rd_u32_be(raw_.data() + pos); pos += 4;
    if (mach_len == 0 || pos + mach_len + 80 > raw_.size()) {
        clear();
        if (out_error) *out_error = "Invalid .cxdlpv4 machine header length.";
        return false;
    }
    info_.machine_name.assign(reinterpret_cast<const char*>(raw_.data() + pos), mach_len - 1);
    pos += mach_len;

    main_hdr_off_ = static_cast<uint32_t>(pos);
    info_.res_x               = rd_u16_le(raw_.data() + pos + 0);
    info_.res_y               = rd_u16_le(raw_.data() + pos + 2);
    info_.display_width_mm    = rd_f32_le(raw_.data() + pos + 4);
    info_.display_height_mm   = rd_f32_le(raw_.data() + pos + 8);
    info_.machine_z_mm        = rd_f32_le(raw_.data() + pos + 12);
    info_.total_height_mm     = rd_f32_le(raw_.data() + pos + 16);
    info_.layer_height_mm     = rd_f32_le(raw_.data() + pos + 20);
    info_.bottom_layer_count  = rd_u32_le(raw_.data() + pos + 24);
    const uint32_t prev_large_off = rd_u32_le(raw_.data() + pos + 28);
    layer_table_off_          = rd_u32_le(raw_.data() + pos + 32);
    info_.layer_count         = rd_u32_le(raw_.data() + pos + 36);
    const uint32_t prev_small_off = rd_u32_le(raw_.data() + pos + 40);
    info_.print_time_s        = rd_u32_le(raw_.data() + pos + 44);
    print_params_off_         = rd_u32_le(raw_.data() + pos + 52);
    slicer_cfg_off_           = rd_u32_le(raw_.data() + pos + 72);

    // Decode embedded RGB565 previews
    if (prev_large_off > 0 && static_cast<std::size_t>(prev_large_off) + 16 <= raw_.size()) {
        info_.preview_large_w = rd_u32_le(raw_.data() + prev_large_off + 0);
        info_.preview_large_h = rd_u32_le(raw_.data() + prev_large_off + 4);
        const uint32_t doff   = rd_u32_le(raw_.data() + prev_large_off + 8);
        const uint32_t dlen   = rd_u32_le(raw_.data() + prev_large_off + 12);
        const std::size_t px  = static_cast<std::size_t>(info_.preview_large_w) * info_.preview_large_h;
        if (px > 0 && px <= 1024 * 1024 && static_cast<std::size_t>(doff) + dlen <= raw_.size()) {
            sandyr6::decode_cxdlp_preview_rle(raw_.data() + doff, dlen, preview_large_, px);
        }
    }
    if (prev_small_off > 0 && static_cast<std::size_t>(prev_small_off) + 16 <= raw_.size()) {
        info_.preview_small_w = rd_u32_le(raw_.data() + prev_small_off + 0);
        info_.preview_small_h = rd_u32_le(raw_.data() + prev_small_off + 4);
        const uint32_t doff   = rd_u32_le(raw_.data() + prev_small_off + 8);
        const uint32_t dlen   = rd_u32_le(raw_.data() + prev_small_off + 12);
        const std::size_t px  = static_cast<std::size_t>(info_.preview_small_w) * info_.preview_small_h;
        if (px > 0 && px <= 512 * 512 && static_cast<std::size_t>(doff) + dlen <= raw_.size()) {
            sandyr6::decode_cxdlp_preview_rle(raw_.data() + doff, dlen, preview_small_, px);
        }
    }

    // Print Parameters block
    if (print_params_off_ > 0 && static_cast<std::size_t>(print_params_off_) + 52 <= raw_.size()) {
        const uint8_t* pp = raw_.data() + print_params_off_;
        params_.bottom_lift_height_mm  = rd_f32_le(pp + 0);
        params_.bottom_lift_speed_mm_m = rd_f32_le(pp + 4);
        params_.lift_height_mm         = rd_f32_le(pp + 8);
        params_.lift_speed_mm_m        = rd_f32_le(pp + 12);
        params_.retract_speed_mm_m     = rd_f32_le(pp + 16);
        info_.volume_ml                = rd_f32_le(pp + 20);
        info_.weight_g                 = rd_f32_le(pp + 24);
        params_.bottom_light_off_s     = rd_f32_le(pp + 32);
        params_.light_off_s            = rd_f32_le(pp + 36);
        info_.exposure_s               = rd_f32_le(pp + 44);
        info_.bottom_exposure_s        = rd_f32_le(pp + 48);
        params_.normal_exposure_s      = info_.exposure_s;
        params_.bottom_exposure_s      = info_.bottom_exposure_s;
    }

    // Layer Definition Table (40 bytes per layer)
    if (static_cast<std::size_t>(layer_table_off_) + static_cast<std::size_t>(info_.layer_count) * 40 > raw_.size()) {
        clear();
        if (out_error) *out_error = "Layer definition table is truncated.";
        return false;
    }

    layers_.resize(info_.layer_count);
    for (uint32_t i = 0; i < info_.layer_count; ++i) {
        const std::size_t lo = static_cast<std::size_t>(layer_table_off_) + static_cast<std::size_t>(i) * 40;
        auto& le = layers_[i];
        le.index       = i;
        le.z_mm        = rd_f32_le(raw_.data() + lo + 0);
        le.exposure_s  = rd_f32_le(raw_.data() + lo + 4);
        le.light_off_s = rd_f32_le(raw_.data() + lo + 8);
        le.data_offset = rd_u32_le(raw_.data() + lo + 12);
        le.data_length = rd_u32_le(raw_.data() + lo + 16);
        if (le.data_length < 44 || static_cast<std::size_t>(le.data_offset) + le.data_length > raw_.size() - 4) {
            clear();
            if (out_error) *out_error = "Layer " + std::to_string(i) + " block is out of bounds.";
            return false;
        }
        le.rle_length = le.data_length - 44u;
        const uint8_t* lh = raw_.data() + le.data_offset;
        le.lift_height_mm     = rd_f32_le(lh + 0);
        le.lift_speed_mm_m    = rd_f32_le(lh + 4);
        le.retract_speed_mm_m = rd_f32_le(lh + 16);
        le.light_pwm          = rd_f32_le(lh + 40);
    }

    info_.ok = true;
    loaded_ = true;
    file_path_ = path;
    file_name_ = std::filesystem::path(path).filename().string();
    return true;
}

bool Cxdlpv4Document::decode_layer(uint32_t layer_index,
                                   std::vector<uint8_t>& out_gray7,
                                   uint64_t* out_cured_pixels,
                                   double* out_area_mm2) const
{
    if (!loaded_ || layer_index >= layers_.size()) return false;
    const auto& le = layers_[layer_index];
    const std::size_t expected_px = static_cast<std::size_t>(info_.res_x) * info_.res_y;
    if (expected_px == 0) return false;

    if (!sandyr6::decode_cxdlp_layer_rle(raw_.data() + le.data_offset + 44u,
                                        le.rle_length, out_gray7, expected_px)) {
        return false;
    }

    if (out_cured_pixels || out_area_mm2) {
        uint64_t weighted = 0;
        for (uint8_t v : out_gray7) {
            if (v > 0) weighted += v;
        }
        const uint64_t eq_px = weighted / 127u;
        if (out_cured_pixels) *out_cured_pixels = eq_px;
        if (out_area_mm2) {
            const double px_w = (info_.res_x > 0 && info_.display_width_mm > 0.0f)
                ? (static_cast<double>(info_.display_width_mm) / info_.res_x)
                : static_cast<double>(sandyr6::HalotR6Profile::kPixelPitchMm);
            const double px_h = (info_.res_y > 0 && info_.display_height_mm > 0.0f)
                ? (static_cast<double>(info_.display_height_mm) / info_.res_y)
                : static_cast<double>(sandyr6::HalotR6Profile::kPixelPitchMm);
            *out_area_mm2 = (static_cast<double>(weighted) / 127.0) * px_w * px_h;
        }
    }
    return true;
}

PeakPeelScanResult Cxdlpv4Document::scan_peak_peel_area() const {
    PeakPeelScanResult res;
    if (!loaded_ || layers_.empty()) return res;

    const double px_w = (info_.res_x > 0 && info_.display_width_mm > 0.0f)
        ? (static_cast<double>(info_.display_width_mm) / info_.res_x)
        : static_cast<double>(sandyr6::HalotR6Profile::kPixelPitchMm);
    const double px_h = (info_.res_y > 0 && info_.display_height_mm > 0.0f)
        ? (static_cast<double>(info_.display_height_mm) / info_.res_y)
        : static_cast<double>(sandyr6::HalotR6Profile::kPixelPitchMm);
    const double px_area = px_w * px_h;
    const double lcd_area = std::max(1.0, static_cast<double>(info_.res_x) * info_.res_y * px_area);

    // Fast RLE-stream pixel-sum scan (no full 4 MB framebuffer needed per layer!)
    double total_vol_mm3 = 0.0;
    for (const auto& le : layers_) {
        const uint8_t* p = raw_.data() + le.data_offset + 44u;
        const std::size_t n = le.rle_length;
        uint64_t weighted = 0;
        std::size_t i = 0;
        while (i < n) {
            const uint8_t b = p[i++];
            const uint8_t color = b & 0x7Fu;
            uint32_t run = 1;
            if (b & 0x80u) {
                if (i >= n) break;
                const uint8_t l0 = p[i++];
                if ((l0 & 0x80u) == 0) {
                    run = l0;
                } else if ((l0 & 0xC0u) == 0x80u && i < n) {
                    run = (static_cast<uint32_t>(l0 & 0x3Fu) << 8) | p[i++];
                } else if ((l0 & 0xE0u) == 0xC0u && i + 1 < n) {
                    run = (static_cast<uint32_t>(l0 & 0x1Fu) << 16) |
                          (static_cast<uint32_t>(p[i]) << 8) | p[i + 1];
                    i += 2;
                } else if (i + 2 < n) {
                    run = (static_cast<uint32_t>(l0 & 0x0Fu) << 24) |
                          (static_cast<uint32_t>(p[i]) << 16) |
                          (static_cast<uint32_t>(p[i + 1]) << 8) | p[i + 2];
                    i += 3;
                }
            }
            if (color > 0) weighted += static_cast<uint64_t>(color) * run;
        }
        const double area_mm2 = (static_cast<double>(weighted) / 127.0) * px_area;
        total_vol_mm3 += area_mm2 * static_cast<double>(std::max(0.01f, info_.layer_height_mm));
        if (area_mm2 > res.peak_area_mm2) {
            res.peak_area_mm2 = area_mm2;
            res.peak_layer_index = le.index;
            res.peak_z_mm = le.z_mm;
            res.peak_lcd_percent = (area_mm2 / lcd_area) * 100.0;
        }
    }
    res.total_voxel_volume_ml = total_vol_mm3 / 1000.0;
    res.ok = true;
    return res;
}

bool Cxdlpv4Document::save_patched(const std::string& out_path,
                                   const CxdlpPatchParams& np,
                                   std::string* out_error) const
{
    if (!loaded_ || raw_.size() < 128) {
        if (out_error) *out_error = "No .cxdlpv4 file loaded.";
        return false;
    }

    std::vector<uint8_t> out = raw_;

    // 1. Patch Print Parameters block
    if (print_params_off_ > 0 && static_cast<std::size_t>(print_params_off_) + 52 <= out.size() - 4) {
        wr_f32_le(out, print_params_off_ + 0,  np.bottom_lift_height_mm);
        wr_f32_le(out, print_params_off_ + 4,  np.bottom_lift_speed_mm_m);
        wr_f32_le(out, print_params_off_ + 8,  np.lift_height_mm);
        wr_f32_le(out, print_params_off_ + 12, np.lift_speed_mm_m);
        wr_f32_le(out, print_params_off_ + 16, np.retract_speed_mm_m);
        wr_f32_le(out, print_params_off_ + 32, np.bottom_light_off_s);
        wr_f32_le(out, print_params_off_ + 36, np.light_off_s);
        wr_f32_le(out, print_params_off_ + 44, np.normal_exposure_s);
        wr_f32_le(out, print_params_off_ + 48, np.bottom_exposure_s);
    }

    // 2. Patch Slicer Extra Config block (bottom + normal exposure mirrors)
    if (slicer_cfg_off_ > 0 && static_cast<std::size_t>(slicer_cfg_off_) + 64 <= out.size() - 4) {
        wr_f32_le(out, slicer_cfg_off_ + 56, np.bottom_exposure_s);
        wr_f32_le(out, slicer_cfg_off_ + 60, np.normal_exposure_s);
    }

    // 3. Patch every Layer Definition entry + 44-byte per-layer motion header, and update total print time
    double total_time_s = 0.0;
    for (uint32_t i = 0; i < layers_.size(); ++i) {
        const bool is_bot = (i < info_.bottom_layer_count);
        const float exp_s  = is_bot ? np.bottom_exposure_s : np.normal_exposure_s;
        const float loff_s = is_bot ? np.bottom_light_off_s : np.light_off_s;
        const float lh_mm  = is_bot ? np.bottom_lift_height_mm : np.lift_height_mm;
        const float lspd   = is_bot ? np.bottom_lift_speed_mm_m : np.lift_speed_mm_m;

        const std::size_t lo = static_cast<std::size_t>(layer_table_off_) + static_cast<std::size_t>(i) * 40;
        wr_f32_le(out, lo + 4, exp_s);
        wr_f32_le(out, lo + 8, loff_s);

        const std::size_t doff = layers_[i].data_offset;
        wr_f32_le(out, doff + 0,  lh_mm);
        wr_f32_le(out, doff + 4,  lspd);
        wr_f32_le(out, doff + 16, np.retract_speed_mm_m);

        const double lift_s = (lspd > 1.0f) ? (lh_mm / (lspd / 60.0)) : 4.0;
        const double ret_s  = (np.retract_speed_mm_m > 1.0f) ? (lh_mm / (np.retract_speed_mm_m / 60.0)) : 4.0;
        total_time_s += exp_s + loff_s + lift_s + ret_s + 0.65;
    }

    if (main_hdr_off_ + 48 <= out.size() - 4) {
        wr_u32_le(out, main_hdr_off_ + 44, static_cast<uint32_t>(std::round(total_time_s)));
    }

    // 4. Recompute exact Big-Endian CRC-32/IEEE0 footer over payload
    const uint32_t new_crc = sandyr6::cxdlpv4_crc32_ieee0(out.data(), out.size() - 4);
    wr_u32_be(out, out.size() - 4, new_crc);

    std::ofstream f(out_path, std::ios::binary | std::ios::trunc);
    if (!f.is_open()) {
        if (out_error) *out_error = "Unable to open output file for writing: " + out_path;
        return false;
    }
    f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    if (!f.good()) {
        if (out_error) *out_error = "Disk write error while saving patched .cxdlpv4.";
        return false;
    }
    return true;
}

} // namespace halot
