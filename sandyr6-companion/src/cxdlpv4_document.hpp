#pragma once

#include "core/slicer_cxdlpv4.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace halot {

struct CxdlpLayerEntry {
    uint32_t index = 0;
    float z_mm = 0.0f;
    float exposure_s = 0.0f;
    float light_off_s = 0.0f;
    float lift_height_mm = 0.0f;
    float lift_speed_mm_m = 0.0f;
    float retract_speed_mm_m = 0.0f;
    float light_pwm = 255.0f;
    uint32_t data_offset = 0; // Offset to 44-byte layer block header
    uint32_t data_length = 0; // Total length (44 + RLE stream bytes)
    uint32_t rle_length  = 0;
};

struct CxdlpPatchParams {
    float normal_exposure_s      = 2.0f;
    float bottom_exposure_s      = 25.0f;
    float light_off_s            = 1.5f;
    float bottom_light_off_s     = 2.0f;
    float lift_height_mm         = 5.0f;
    float bottom_lift_height_mm  = 6.0f;
    float lift_speed_mm_m        = 120.0f;
    float bottom_lift_speed_mm_m = 60.0f;
    float retract_speed_mm_m     = 120.0f;
};

struct PeakPeelScanResult {
    bool ok = false;
    uint32_t peak_layer_index = 0;
    float peak_z_mm = 0.0f;
    double peak_area_mm2 = 0.0;
    double peak_lcd_percent = 0.0;
    double total_voxel_volume_ml = 0.0;
};

// Full offline .cxdlpv4 document reader, lazy layer RLE decoder, peak-peel scanner & CRC-preserving patcher
class Cxdlpv4Document {
public:
    bool load_from_file(const std::string& path, std::string* out_error = nullptr);
    void clear();

    bool is_loaded() const { return loaded_; }
    const std::string& file_path() const { return file_path_; }
    const std::string& file_name() const { return file_name_; }
    const sandyr6::Cxdlpv4FileInfo& info() const { return info_; }
    const CxdlpPatchParams& current_params() const { return params_; }
    const std::vector<CxdlpLayerEntry>& layers() const { return layers_; }
    const std::vector<uint8_t>& raw_bytes() const { return raw_; }
    std::size_t file_size_bytes() const { return raw_.size(); }

    // Decoded RGB565 touchscreen thumbnails
    const std::vector<uint16_t>& preview_large_rgb565() const { return preview_large_; }
    const std::vector<uint16_t>& preview_small_rgb565() const { return preview_small_; }

    // On-demand 7-bit grayscale RLE decode of a single layer (0..127 values, size res_x*res_y)
    bool decode_layer(uint32_t layer_index,
                      std::vector<uint8_t>& out_gray7,
                      uint64_t* out_cured_pixels = nullptr,
                      double* out_area_mm2 = nullptr) const;

    // Scans all layers to find the worst FEP peel cross-section layer & exact voxel volume
    PeakPeelScanResult scan_peak_peel_area() const;

    // Patches exposure / light-off / lift parameters in-place & writes a valid CRC-32/IEEE0 .cxdlpv4 file
    bool save_patched(const std::string& out_path,
                      const CxdlpPatchParams& new_params,
                      std::string* out_error = nullptr) const;

private:
    bool loaded_ = false;
    std::string file_path_;
    std::string file_name_;
    std::vector<uint8_t> raw_;
    sandyr6::Cxdlpv4FileInfo info_{};
    CxdlpPatchParams params_{};

    // Byte offsets inside raw_ for in-place parameter patching
    uint32_t main_hdr_off_ = 0;
    uint32_t print_params_off_ = 0;
    uint32_t slicer_cfg_off_ = 0;
    uint32_t layer_table_off_ = 0;

    std::vector<CxdlpLayerEntry> layers_;
    std::vector<uint16_t> preview_large_;
    std::vector<uint16_t> preview_small_;
};

} // namespace halot
