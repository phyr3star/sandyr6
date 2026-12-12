#pragma once

#include "core/avx_math.hpp"
#include "core/mesh.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace sandyr6 {

// Creality Halot R6 hardware specifications (verified against native Halot Box .cxdlpv4 output)
struct HalotR6Profile {
    static constexpr const char* kMagic       = "CXSW3DV2";
    static constexpr uint16_t kFormatVersion  = 4;
    static constexpr const char* kMachineName = "HALOT-R6";
    static constexpr uint16_t kResX           = 1620;
    static constexpr uint16_t kResY           = 2560;
    static constexpr float kDisplayWidthMm    = 82.62f;   // 1620 * 0.051 mm
    static constexpr float kDisplayHeightMm   = 130.56f;  // 2560 * 0.051 mm
    static constexpr float kMachineZMm        = 160.0f;
    static constexpr float kPixelPitchMm      = 0.051f;
};

struct HalotR6SliceSettings {
    float layer_height_mm        = 0.05f;   // 0.01 .. 0.20 mm
    uint32_t bottom_layer_count  = 4;       // Burn-in bottom layers
    float bottom_exposure_s      = 25.0f;   // Seconds
    float normal_exposure_s      = 1.8f;    // Seconds
    float bottom_light_off_s     = 0.0f;    // Seconds
    float light_off_delay_s      = 4.0f;    // Seconds
    float bottom_lift_height_mm  = 6.0f;    // mm
    float bottom_lift_speed_mm_m = 60.0f;   // mm/min
    float lift_height_mm         = 5.0f;    // mm
    float lift_speed_mm_m        = 120.0f;  // mm/min
    float retract_speed_mm_m     = 60.0f;   // mm/min
    uint16_t light_pwm           = 255;     // 0..255
    uint16_t bottom_light_pwm    = 255;     // 0..255
    uint32_t anti_aliasing       = 1;       // 1=Off, 2=2x2 SSAA, 4=4x4 SSAA
    float resin_density_g_ml     = 1.10f;   // g/mL
    float resin_cost_per_liter   = 30.0f;   // Currency per liter
    bool auto_center_xy          = true;    // Center XY onto 82.62 x 130.56 mm Halot R6 plate
    bool auto_drop_z             = true;    // Drop model min Z to 0.0 mm
};

// In-memory compact representation of a sliced Halot R6 print job (RLE-compressed layers)
struct SlicedLayer {
    float z_mm = 0.0f;
    float exposure_s = 1.8f;
    float light_off_s = 4.0f;
    float lift_height_mm = 5.0f;
    float lift_speed_mm_m = 120.0f;
    float retract_speed_mm_m = 60.0f;
    float light_pwm = 255.0f;
    uint64_t cured_pixels = 0;       // Sum of normalized pixel coverage (in full-pixel equivalents)
    std::vector<uint8_t> rle_data;   // CTB/CXDLP 7-bit grayscale RLE stream
};

struct SlicedJob {
    HalotR6SliceSettings settings;
    uint16_t res_x = HalotR6Profile::kResX;
    uint16_t res_y = HalotR6Profile::kResY;
    float display_width_mm = HalotR6Profile::kDisplayWidthMm;
    float display_height_mm = HalotR6Profile::kDisplayHeightMm;
    float machine_z_mm = HalotR6Profile::kMachineZMm;
    float total_height_mm = 0.0f;
    float volume_ml = 0.0f;
    float weight_g = 0.0f;
    float cost = 0.0f;
    uint32_t estimated_print_time_s = 0;
    std::vector<SlicedLayer> layers;

    // Rendered RGB565 thumbnails (300x300 and 120x120)
    std::vector<uint16_t> preview_large_rgb565; // 300*300
    std::vector<uint16_t> preview_small_rgb565; // 120*120
};

struct SliceResult {
    bool ok = false;
    std::string message;
    bool clipped_to_build_volume = false;
};

// Progress callback: (current_layer, total_layers) -> return false to cancel
using SliceProgressFn = std::function<bool(std::size_t, std::size_t)>;

// Slices one or more meshes (with world transforms) into a compact Halot R6 SlicedJob
SliceResult slice_meshes_for_halot_r6(
    const std::vector<const Mesh*>& meshes,
    const std::vector<Mat4>& transforms,
    const HalotR6SliceSettings& settings,
    SlicedJob& out_job,
    const SliceProgressFn& progress_cb = nullptr);

// Writes a SlicedJob to a Creality Halot R6 compatible .cxdlpv4 binary file
SliceResult write_cxdlpv4_file(const std::string& path, const SlicedJob& job);

// --- .cxdlpv4 Decoder & Validator (used for slice preview & verification tests) ---

struct Cxdlpv4FileInfo {
    bool ok = false;
    std::string error;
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
    float exposure_s = 0.0f;
    float bottom_exposure_s = 0.0f;
    float volume_ml = 0.0f;
    float weight_g = 0.0f;
    uint32_t preview_large_w = 0, preview_large_h = 0;
    uint32_t preview_small_w = 0, preview_small_h = 0;
    bool checksum_valid = false;
    uint32_t stored_crc32 = 0;
    uint32_t computed_crc32 = 0;
};

// CRC-32/IEEE0 used by Creality Halot .cxdlpv4 footer (poly 0xEDB88320, init=0, xorout=0)
uint32_t cxdlpv4_crc32_ieee0(const uint8_t* data, std::size_t len);

// Encodes/decodes a single 7-bit grayscale layer (values 0..127, length res_x*res_y)
void encode_cxdlp_layer_rle(const uint8_t* gray7_pixels, std::size_t pixel_count, std::vector<uint8_t>& out_rle);
bool decode_cxdlp_layer_rle(const uint8_t* rle_data, std::size_t rle_len,
                            std::vector<uint8_t>& out_gray7, std::size_t expected_pixels);

// Encodes/decodes RGB565 preview thumbnails
void encode_cxdlp_preview_rle(const uint16_t* rgb565, std::size_t pixel_count, std::vector<uint8_t>& out_rle);
bool decode_cxdlp_preview_rle(const uint8_t* rle_data, std::size_t rle_len,
                              std::vector<uint16_t>& out_rgb565, std::size_t expected_pixels);

// Validates and parses metadata from any .cxdlpv4 file on disk
Cxdlpv4FileInfo inspect_cxdlpv4_file(const std::string& path, bool verify_all_layers = false);

// Fast pre-slice Print Time & Resin Estimator (takes into account all Halot R6 printer settings)
struct PrintEstimate {
    bool has_geometry = false;
    bool fits_halot_r6 = true;
    Vec3 size_mm{};
    float print_height_mm = 0.0f;

    uint32_t total_layers = 0;
    uint32_t bottom_layers = 0;
    uint32_t normal_layers = 0;

    // Time breakdown (seconds)
    double bottom_exposure_total_s = 0.0;
    double normal_exposure_total_s = 0.0;
    double light_off_total_s = 0.0;
    double z_motion_total_s = 0.0; // Lift + retract + Z-axis turnaround/settle
    double total_print_time_s = 0.0;

    // Resin breakdown (mL / grams / cost)
    double model_volume_ml = 0.0;
    double support_volume_ml = 0.0;
    double wash_loss_ml = 0.0;
    double total_resin_ml = 0.0;
    double total_weight_g = 0.0;
    double estimated_cost = 0.0;
    double bottle_percent = 0.0;
};

PrintEstimate estimate_halot_r6_print(
    const std::vector<const Mesh*>& meshes,
    const std::vector<Mat4>& transforms,
    const std::vector<bool>& is_support_flags,
    const HalotR6SliceSettings& settings,
    float wash_loss_percent = 5.0f,
    float bottle_size_ml = 1000.0f);

// --- AVX-Accelerated Resin Exposure Estimator (Jacobs' Working Curve for 405 nm Mono MSLA) ---

enum class ResinType : int {
    Standard = 0,
    PlantBased = 1,
    AbsLike = 2,
    WaterWashable = 3,
    FastHighSpeed = 4,
    ToughEngineering = 5,
    FlexibleTpu = 6,
    CeramicFilled = 7,
    CastableJewelry = 8
};

enum class ResinPigment : int {
    ClearTranslucent = 0,
    LightWhite = 1,
    StandardGray = 2,
    DarkBlack = 3
};

enum class VatFilmType : int {
    StandardFep = 0, // Standard FEP film (baseline peel suction & UV transmittance)
    WornFep     = 1, // Cloudy / aged FEP film (+24% peel suction, -8% UV transmittance)
    NfepPfa     = 2, // nFEP / PFA release film (-18% peel force, crisp UV transmittance)
    AcfFilm     = 3  // ACF fast-release matte film (-28% peel force, -5% UV transmittance)
};

enum class CrealityResinPreset : int {
    GenericFromResinType      = 0,  // Uses generic ResinType enum
    CrealityStandard          = 1,  // Creality Standard UV Resin (~280 mPa.s)
    CrealityStandardPlus      = 2,  // Creality Standard Resin Plus Rigid (~350 mPa.s, high tensile)
    CrealityPlantBasedPla     = 3,  // Creality Plant-Based / PLA-Like Eco (~320 mPa.s)
    CrealityWaterWashable     = 4,  // Creality Water-Washable (~260 mPa.s, brittle green state)
    CrealityWaterWashablePlus = 5,  // Creality Water-Washable Plus (~280 mPa.s, +20% tougher)
    CrealityAbsLike           = 6,  // Creality ABS-Like (~420 mPa.s, ductile)
    CrealityAbsLike2          = 7,  // Creality ABS-Like 2.0 Tough (~500 mPa.s, strong & viscous)
    CrealityHighPrecision8K   = 8,  // Creality 8K High-Precision (~250 mPa.s, crisp detail)
    CrealityFast              = 9,  // Creality Fast / High-Speed (~85 mPa.s, low peel drag)
    CrealityToughRigid        = 10, // Creality Tough / Engineering (~480 mPa.s, high adhesion)
    CrealityFlexible          = 11  // Creality Flexible / Elastomeric (~550 mPa.s, soft green tips)
};

constexpr int kCrealityResinPresetCount = 12;

struct ResinBlendComponent {
    CrealityResinPreset preset = CrealityResinPreset::CrealityStandard;
    float percent              = 100.0f; // Arbitrary positive weight; normalized to 100%
};

struct ResinChemistryProfile {
    ResinType type                = ResinType::Standard;
    CrealityResinPreset preset    = CrealityResinPreset::GenericFromResinType;
    const char* name              = "Standard Photopolymer";
    float ref_density_g_ml        = 1.12f;  // Typical liquid density at 25 C (g/mL)
    float ref_viscosity_mpa_s     = 280.0f; // Liquid viscosity at 25 C (mPa.s / cP)
    float viscosity_beta_per_c    = 0.068f; // Arrhenius viscosity temperature slope (1/C)
    float hygroscopic_sensitivity = 0.08f;  // Moisture/humidity cure inhibition factor
    float ec_mj_cm2               = 6.8f;   // Critical exposure energy Ec (mJ/cm^2)
    float dp_mm                   = 0.145f; // Optical penetration depth Dp (mm)
    float overcure_factor         = 1.45f;  // Inter-layer bonding multiplier (Cd = layer_h * overcure)
    float bottom_cd_factor        = 4.2f;   // Bottom burn-in cure-depth multiplier vs normal layer
    float base_light_off_s        = 1.0f;   // Base resin settle / rest time (s)
    float lift_speed_mm_m         = 120.0f; // Recommended normal lift speed (mm/min)
    float bot_lift_spd_m          = 60.0f;  // Recommended bottom lift speed (mm/min)
    float lift_height_mm          = 5.0f;   // Recommended normal lift height (mm)
    uint32_t bot_layers           = 4;      // Recommended bottom burn-in layers
};

ResinChemistryProfile get_resin_chemistry_profile(ResinType type);
ResinChemistryProfile get_creality_resin_chemistry_profile(CrealityResinPreset preset);
ResinChemistryProfile blend_resin_chemistry_profiles(const std::vector<ResinBlendComponent>& components,
                                                     std::string* out_summary = nullptr);

struct ResinExposureInput {
    ResinType resin_type                = ResinType::Standard;
    CrealityResinPreset creality_preset = CrealityResinPreset::GenericFromResinType;
    std::vector<ResinBlendComponent> resin_blend; // If non-empty (sum > 0), overrides single preset!

    ResinPigment pigment       = ResinPigment::StandardGray;
    float resin_density_g_ml   = 0.0f;   // <= 0 uses preset/blend reference density (0.80 .. 2.50 g/mL)
    float layer_height_mm      = 0.05f;  // Target slice layer thickness (0.01 .. 0.20 mm)
    float ambient_temp_c       = 24.0f;  // Resin vat temperature (10 .. 38 C)
    float room_humidity_pct    = 45.0f;  // Ambient relative humidity (20 .. 90 %)
    float uv_intensity_mw_cm2  = 5.0f;   // Nominal 405 nm UV irradiance (Halot R6 ~5.0 mW/cm^2)
    VatFilmType vat_film       = VatFilmType::StandardFep;
    int fep_age_prints         = 10;     // Prints on current FEP sheet (UV micro-haze + slack)
    int lcd_age_hours          = 0;      // Printing hours on mono LCD / UV LED (0 .. 3000 hrs)
    float model_footprint_mm2  = 0.0f;   // Optional XY cross-section area for peel safety tuning
};

struct ResinExposureEstimate {
    float recommended_normal_exposure_s  = 2.2f;
    float recommended_bottom_exposure_s  = 26.0f;
    uint32_t recommended_bottom_layers   = 4;
    float recommended_light_off_s        = 1.0f;
    float recommended_lift_height_mm     = 5.0f;
    float recommended_bot_lift_height_mm = 6.0f;
    float recommended_lift_speed_mm_m    = 120.0f;
    float recommended_bot_lift_speed_m   = 60.0f;
    float recommended_retract_speed_mm_m = 120.0f;

    // Effective photopolymerization & fluid parameters used by the AVX Jacobs' Working Curve kernel
    std::string effective_blend_summary;
    float effective_ec_mj_cm2       = 6.8f;
    float effective_dp_mm           = 0.145f;
    float effective_uv_mw_cm2       = 5.0f;   // After FEP haze & LCD aging attenuation
    float effective_viscosity_mpa_s = 280.0f; // Temp-adjusted viscosity at ambient_temp_c (mPa.s)
    float effective_density_g_ml    = 1.12f;  // Blended/active density (g/mL)
    float target_cure_depth_mm      = 0.0725f;

    // 8-point AVX calibration curve at [0.02, 0.03, 0.04, 0.05, 0.06, 0.075, 0.08, 0.10] mm
    static constexpr std::array<float, 8> kCurveLayerHeightsMm = {
        0.020f, 0.030f, 0.040f, 0.050f, 0.060f, 0.075f, 0.080f, 0.100f
    };
    std::array<float, 8> curve_exposures_s{};
    std::string advice;
};

ResinExposureEstimate estimate_resin_exposure(const ResinExposureInput& input);

} // namespace sandyr6
