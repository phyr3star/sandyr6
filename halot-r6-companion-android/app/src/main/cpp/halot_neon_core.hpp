#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace halot_android {

struct CxdlpInfo {
    bool ok = false;
    bool checksum_valid = false;
    uint32_t stored_crc32 = 0;
    uint32_t computed_crc32 = 0;
    std::string magic;
    uint16_t version = 0;
    std::string machine_name;
    uint16_t res_x = 0;
    uint16_t res_y = 0;
    float display_width_mm = 0.0f;
    float display_height_mm = 0.0f;
    float machine_z_mm = 0.0f;
    float total_height_mm = 0.0f;
    float layer_height_mm = 0.0f;
    uint32_t bottom_layer_count = 0;
    uint32_t layer_count = 0;
    uint32_t print_time_s = 0;
    uint32_t preview_large_w = 0;
    uint32_t preview_large_h = 0;
    uint32_t preview_small_w = 0;
    uint32_t preview_small_h = 0;
    float exposure_s = 0.0f;
    float bottom_exposure_s = 0.0f;
    float volume_ml = 0.0f;
    float weight_g = 0.0f;
};

struct CxdlpLayerEntry {
    uint32_t index = 0;
    float z_mm = 0.0f;
    float exposure_s = 0.0f;
    float light_off_s = 0.0f;
    float lift_height_mm = 0.0f;
    float lift_speed_mm_m = 0.0f;
    float retract_speed_mm_m = 0.0f;
    float light_pwm = 255.0f;
    uint32_t data_offset = 0;
    uint32_t data_length = 0;
    uint32_t rle_length = 0;
};

struct CxdlpPatchParams {
    float normal_exposure_s = 2.0f;
    float bottom_exposure_s = 25.0f;
    float light_off_s = 1.5f;
    float bottom_light_off_s = 2.0f;
    float lift_height_mm = 5.0f;
    float bottom_lift_height_mm = 6.0f;
    float lift_speed_mm_m = 120.0f;
    float bottom_lift_speed_mm_m = 60.0f;
    float retract_speed_mm_m = 120.0f;
};

struct PeakPeelResult {
    bool ok = false;
    uint32_t peak_layer_index = 0;
    float peak_z_mm = 0.0f;
    double peak_area_mm2 = 0.0;
    double peak_lcd_percent = 0.0;
    double total_voxel_volume_ml = 0.0;
};

struct LayerRenderResult {
    bool ok = false;
    int width = 0;
    int height = 0;
    uint64_t cured_pixels = 0;
    double area_mm2 = 0.0;
    std::vector<uint32_t> argb;
};

// Hardware-accelerated ARMv8.2-A CRC-32 (IEEE0 for .cxdlpv4, standard IEEE 802.3 for Gzip)
uint32_t crc32_ieee0_hw(const uint8_t* data, std::size_t len);
uint32_t crc32_ieee_std_hw(const uint8_t* data, std::size_t len);

// Exact Creality Halot Box DES-CBC ("a85e9d68") + LowerKey (len > 4) + Base64 token
uint64_t halot_des_encrypt_block_u64(uint64_t block, uint64_t key64);
std::string compute_halot_des_token(const std::string& password);

// Native zlib codecs matching Creality Halot R6 START_FILE compress=true protocol:
//   - qcompress_bytes: 4-byte BE uncompressed length + RFC 1950 zlib (confirmed working on Halot R6!)
//   - raw_zlib_compress_bytes: RFC 1950 zlib
//   - gzip_compress_bytes: RFC 1952 gzip
std::vector<uint8_t> qcompress_bytes(const uint8_t* data, std::size_t len, int level = 1);
std::vector<uint8_t> quncompress_bytes(const uint8_t* data, std::size_t len);
std::vector<uint8_t> raw_zlib_compress_bytes(const uint8_t* data, std::size_t len, int level = 1);
std::vector<uint8_t> gzip_compress_bytes(const uint8_t* data, std::size_t len, int level = 1);

// ARM NEON-accelerated .cxdlpv4 document engine (zero Qt, zero Wayland)
class Cxdlpv4AndroidDoc {
public:
    bool load_from_memory(std::vector<uint8_t> bytes, const std::string& file_name, std::string* out_err = nullptr);
    bool load_from_file(const std::string& path, std::string* out_err = nullptr);
    void clear();

    bool is_loaded() const { return loaded_; }
    const std::string& file_name() const { return file_name_; }
    const CxdlpInfo& info() const { return info_; }
    const CxdlpPatchParams& params() const { return params_; }
    const std::vector<CxdlpLayerEntry>& layers() const { return layers_; }
    const std::vector<uint8_t>& raw_bytes() const { return raw_; }

    // NEON RGB565 -> ARGB_8888 thumbnail renderer
    bool render_thumbnail_argb(int& out_w, int& out_h, std::vector<uint32_t>& out_argb) const;

    // NEON 7-bit RLE layer decoder + UV ARGB_8888 renderer (downsampled to <= max_dim for crisp mobile UI)
    LayerRenderResult render_layer_argb(uint32_t layer_index, int max_dim = 640) const;

    // Fast RLE-stream Peak FEP Peel Suction Area scanner
    PeakPeelResult scan_peak_peel_area() const;

    // In-place offline exposure/lift parameter patcher with fresh hardware CRC-32/IEEE0
    bool build_patched_bytes(const CxdlpPatchParams& np,
                             std::vector<uint8_t>& out_bytes,
                             std::string* out_err = nullptr) const;

    // CPU & SIMD runtime badge
    static std::string hardware_simd_info();

private:
    bool loaded_ = false;
    std::string file_name_;
    std::vector<uint8_t> raw_;
    CxdlpInfo info_{};
    CxdlpPatchParams params_{};

    uint32_t main_hdr_off_ = 0;
    uint32_t print_params_off_ = 0;
    uint32_t slicer_cfg_off_ = 0;
    uint32_t layer_table_off_ = 0;

    std::vector<CxdlpLayerEntry> layers_;
    std::vector<uint16_t> preview_large_;
    std::vector<uint16_t> preview_small_;
};

} // namespace halot_android
