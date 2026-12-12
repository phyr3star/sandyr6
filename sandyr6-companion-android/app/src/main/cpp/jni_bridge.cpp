#include "halot_neon_core.hpp"

#include <jni.h>
#include <algorithm>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>

namespace {
std::mutex g_doc_mtx;
halot_android::Cxdlpv4AndroidDoc g_doc;

std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else out.push_back(c);
    }
    return out;
}

std::string jstring_to_std(JNIEnv* env, jstring js) {
    if (!js) return {};
    const char* p = env->GetStringUTFChars(js, nullptr);
    if (!p) return {};
    std::string out(p);
    env->ReleaseStringUTFChars(js, p);
    return out;
}

jbyteArray vec_to_jbytes(JNIEnv* env, const std::vector<uint8_t>& v) {
    jbyteArray arr = env->NewByteArray(static_cast<jsize>(v.size()));
    if (!arr) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return nullptr;
    }
    if (!v.empty()) {
        env->SetByteArrayRegion(arr, 0, static_cast<jsize>(v.size()),
                                reinterpret_cast<const jbyte*>(v.data()));
    }
    return arr;
}

std::string build_loaded_doc_json() {
    const auto& inf = g_doc.info();
    const auto& prm = g_doc.params();
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(3);
    ss << "{"
       << "\"ok\":true,"
       << "\"fileName\":\"" << json_escape(g_doc.file_name()) << "\","
       << "\"fileSize\":" << g_doc.raw_bytes().size() << ","
       << "\"checksumValid\":" << (inf.checksum_valid ? "true" : "false") << ","
       << "\"crc32\":" << inf.stored_crc32 << ","
       << "\"computedCrc32\":" << inf.computed_crc32 << ","
       << "\"magic\":\"" << json_escape(inf.magic) << "\","
       << "\"version\":" << inf.version << ","
       << "\"machineName\":\"" << json_escape(inf.machine_name) << "\","
       << "\"resX\":" << inf.res_x << ","
       << "\"resY\":" << inf.res_y << ","
       << "\"displayW\":" << inf.display_width_mm << ","
       << "\"displayH\":" << inf.display_height_mm << ","
       << "\"machineZ\":" << inf.machine_z_mm << ","
       << "\"totalHeight\":" << inf.total_height_mm << ","
       << "\"layerHeight\":" << inf.layer_height_mm << ","
       << "\"layerCount\":" << inf.layer_count << ","
       << "\"bottomLayers\":" << inf.bottom_layer_count << ","
       << "\"printTimeS\":" << inf.print_time_s << ","
       << "\"exposureS\":" << prm.normal_exposure_s << ","
       << "\"bottomExposureS\":" << prm.bottom_exposure_s << ","
       << "\"lightOffS\":" << prm.light_off_s << ","
       << "\"liftHeightMm\":" << prm.lift_height_mm << ","
       << "\"liftSpeedMmM\":" << prm.lift_speed_mm_m << ","
       << "\"retractSpeedMmM\":" << prm.retract_speed_mm_m << ","
       << "\"volumeMl\":" << inf.volume_ml << ","
       << "\"weightG\":" << inf.weight_g
       << "}";
    return ss.str();
}
} // namespace

extern "C" {

JNIEXPORT jstring JNICALL
Java_com_sandyr6_halotcompanion_HalotNative_hardwareSimdInfo(JNIEnv* env, jclass) {
    return env->NewStringUTF(halot_android::Cxdlpv4AndroidDoc::hardware_simd_info().c_str());
}

JNIEXPORT jboolean JNICALL
Java_com_sandyr6_halotcompanion_HalotNative_verifyDesKat(JNIEnv*, jclass) {
    const uint64_t ct = halot_android::halot_des_encrypt_block_u64(0x0123456789ABCDEFULL, 0x133457799BBCDFF1ULL);
    return (ct == 0x85E813540F0AB405ULL) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jstring JNICALL
Java_com_sandyr6_halotcompanion_HalotNative_computeHalotDesToken(JNIEnv* env, jclass, jstring jpw) {
    const std::string tok = halot_android::compute_halot_des_token(jstring_to_std(env, jpw));
    return env->NewStringUTF(tok.c_str());
}

JNIEXPORT jbyteArray JNICALL
Java_com_sandyr6_halotcompanion_HalotNative_qCompress(JNIEnv* env, jclass, jbyteArray jdata, jint level) {
    if (!jdata) return env->NewByteArray(0);
    const jsize n = env->GetArrayLength(jdata);
    std::vector<uint8_t> in(static_cast<std::size_t>(n));
    env->GetByteArrayRegion(jdata, 0, n, reinterpret_cast<jbyte*>(in.data()));
    const auto out = halot_android::qcompress_bytes(in.data(), in.size(), static_cast<int>(level));
    return vec_to_jbytes(env, out);
}

JNIEXPORT jbyteArray JNICALL
Java_com_sandyr6_halotcompanion_HalotNative_qUncompress(JNIEnv* env, jclass, jbyteArray jdata) {
    if (!jdata) return env->NewByteArray(0);
    const jsize n = env->GetArrayLength(jdata);
    std::vector<uint8_t> in(static_cast<std::size_t>(n));
    env->GetByteArrayRegion(jdata, 0, n, reinterpret_cast<jbyte*>(in.data()));
    const auto out = halot_android::quncompress_bytes(in.data(), in.size());
    return vec_to_jbytes(env, out);
}

JNIEXPORT jbyteArray JNICALL
Java_com_sandyr6_halotcompanion_HalotNative_rawZlibCompress(JNIEnv* env, jclass, jbyteArray jdata, jint level) {
    if (!jdata) return env->NewByteArray(0);
    const jsize n = env->GetArrayLength(jdata);
    std::vector<uint8_t> in(static_cast<std::size_t>(n));
    env->GetByteArrayRegion(jdata, 0, n, reinterpret_cast<jbyte*>(in.data()));
    const auto out = halot_android::raw_zlib_compress_bytes(in.data(), in.size(), static_cast<int>(level));
    return vec_to_jbytes(env, out);
}

JNIEXPORT jbyteArray JNICALL
Java_com_sandyr6_halotcompanion_HalotNative_gzipCompress(JNIEnv* env, jclass, jbyteArray jdata, jint level) {
    if (!jdata) return env->NewByteArray(0);
    const jsize n = env->GetArrayLength(jdata);
    std::vector<uint8_t> in(static_cast<std::size_t>(n));
    env->GetByteArrayRegion(jdata, 0, n, reinterpret_cast<jbyte*>(in.data()));
    const auto out = halot_android::gzip_compress_bytes(in.data(), in.size(), static_cast<int>(level));
    return vec_to_jbytes(env, out);
}

JNIEXPORT jstring JNICALL
Java_com_sandyr6_halotcompanion_HalotNative_loadCxdlpv4(JNIEnv* env, jclass, jbyteArray jbytes, jstring jname) {
    std::lock_guard<std::mutex> lk(g_doc_mtx);
    if (!jbytes) return env->NewStringUTF(R"({"ok":false,"error":"Empty buffer"})");
    const jsize n = env->GetArrayLength(jbytes);
    std::vector<uint8_t> raw(static_cast<std::size_t>(n));
    env->GetByteArrayRegion(jbytes, 0, n, reinterpret_cast<jbyte*>(raw.data()));

    std::string err;
    if (!g_doc.load_from_memory(std::move(raw), jstring_to_std(env, jname), &err)) {
        std::string r = std::string(R"({"ok":false,"error":")") + json_escape(err) + "\"}";
        return env->NewStringUTF(r.c_str());
    }
    return env->NewStringUTF(build_loaded_doc_json().c_str());
}

JNIEXPORT jstring JNICALL
Java_com_sandyr6_halotcompanion_HalotNative_loadCxdlpv4FromFile(JNIEnv* env, jclass, jstring jpath, jstring jdisplayName) {
    std::lock_guard<std::mutex> lk(g_doc_mtx);
    const std::string path = jstring_to_std(env, jpath);
    const std::string dname = jstring_to_std(env, jdisplayName);
    if (path.empty()) return env->NewStringUTF(R"({"ok":false,"error":"Empty file path"})");

    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        return env->NewStringUTF(R"({"ok":false,"error":"Cannot open staged .cxdlpv4 file"})");
    }
    const std::streamsize sz = in.tellg();
    if (sz < 128) {
        return env->NewStringUTF(R"({"ok":false,"error":"File too small to be a valid .cxdlpv4 container"})");
    }
    std::vector<uint8_t> raw;
    try {
        raw.resize(static_cast<std::size_t>(sz));
    } catch (...) {
        return env->NewStringUTF(R"({"ok":false,"error":"Insufficient native memory for .cxdlpv4 file"})");
    }
    in.seekg(0, std::ios::beg);
    in.read(reinterpret_cast<char*>(raw.data()), sz);
    if (!in.good()) {
        return env->NewStringUTF(R"({"ok":false,"error":"I/O read error while loading .cxdlpv4"})");
    }
    std::string err;
    if (!g_doc.load_from_memory(std::move(raw), dname.empty() ? "model.cxdlpv4" : dname, &err)) {
        std::string r = std::string(R"({"ok":false,"error":")") + json_escape(err) + "\"}";
        return env->NewStringUTF(r.c_str());
    }
    return env->NewStringUTF(build_loaded_doc_json().c_str());
}

JNIEXPORT jlong JNICALL
Java_com_sandyr6_halotcompanion_HalotNative_getLoadedFileSize(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lk(g_doc_mtx);
    if (!g_doc.is_loaded()) return 0L;
    return static_cast<jlong>(g_doc.raw_bytes().size());
}

JNIEXPORT jbyteArray JNICALL
Java_com_sandyr6_halotcompanion_HalotNative_readLoadedChunk(JNIEnv* env, jclass, jlong offset, jint length) {
    std::lock_guard<std::mutex> lk(g_doc_mtx);
    if (!g_doc.is_loaded() || offset < 0 || length <= 0) return nullptr;
    const auto& raw = g_doc.raw_bytes();
    const std::size_t off = static_cast<std::size_t>(offset);
    if (off >= raw.size()) return env->NewByteArray(0);
    const std::size_t take = std::min<std::size_t>(static_cast<std::size_t>(length), raw.size() - off);
    jbyteArray arr = env->NewByteArray(static_cast<jsize>(take));
    if (!arr) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return nullptr;
    }
    env->SetByteArrayRegion(arr, 0, static_cast<jsize>(take),
                            reinterpret_cast<const jbyte*>(raw.data() + off));
    return arr;
}

JNIEXPORT jintArray JNICALL
Java_com_sandyr6_halotcompanion_HalotNative_renderThumbnailArgb(JNIEnv* env, jclass) {
    std::lock_guard<std::mutex> lk(g_doc_mtx);
    int w = 0, h = 0;
    std::vector<uint32_t> argb;
    if (!g_doc.render_thumbnail_argb(w, h, argb)) return nullptr;
    jintArray arr = env->NewIntArray(static_cast<jsize>(2 + argb.size()));
    if (!arr) return nullptr;
    jint dims[2] = {w, h};
    env->SetIntArrayRegion(arr, 0, 2, dims);
    env->SetIntArrayRegion(arr, 2, static_cast<jsize>(argb.size()),
                           reinterpret_cast<const jint*>(argb.data()));
    return arr;
}

JNIEXPORT jintArray JNICALL
Java_com_sandyr6_halotcompanion_HalotNative_renderLayerArgb(JNIEnv* env, jclass, jint layer_idx, jint max_dim) {
    std::lock_guard<std::mutex> lk(g_doc_mtx);
    const auto r = g_doc.render_layer_argb(static_cast<uint32_t>(std::max(0, layer_idx)), static_cast<int>(max_dim));
    if (!r.ok) return nullptr;
    // Header layout: [width, height, cured_px_lo, cured_px_hi, area_mm2_x100, ...argb pixels...]
    jintArray arr = env->NewIntArray(static_cast<jsize>(5 + r.argb.size()));
    if (!arr) return nullptr;
    jint hdr[5] = {
        r.width,
        r.height,
        static_cast<jint>(r.cured_pixels & 0xFFFFFFFFu),
        static_cast<jint>((r.cured_pixels >> 32) & 0xFFFFFFFFu),
        static_cast<jint>(std::llround(r.area_mm2 * 100.0))
    };
    env->SetIntArrayRegion(arr, 0, 5, hdr);
    env->SetIntArrayRegion(arr, 5, static_cast<jsize>(r.argb.size()),
                           reinterpret_cast<const jint*>(r.argb.data()));
    return arr;
}

JNIEXPORT jstring JNICALL
Java_com_sandyr6_halotcompanion_HalotNative_getLayerMetaJson(JNIEnv* env, jclass, jint layer_idx) {
    std::lock_guard<std::mutex> lk(g_doc_mtx);
    if (!g_doc.is_loaded() || layer_idx < 0 || static_cast<std::size_t>(layer_idx) >= g_doc.layers().size()) {
        return env->NewStringUTF(R"({"ok":false})");
    }
    const auto& le = g_doc.layers()[static_cast<std::size_t>(layer_idx)];
    const bool is_bot = static_cast<uint32_t>(layer_idx) < g_doc.info().bottom_layer_count;
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(3);
    ss << "{"
       << "\"ok\":true,"
       << "\"index\":" << le.index << ","
       << "\"zMm\":" << le.z_mm << ","
       << "\"isBottom\":" << (is_bot ? "true" : "false") << ","
       << "\"exposureS\":" << le.exposure_s << ","
       << "\"lightOffS\":" << le.light_off_s << ","
       << "\"liftHeightMm\":" << le.lift_height_mm << ","
       << "\"liftSpeedMmM\":" << le.lift_speed_mm_m << ","
       << "\"rleBytes\":" << le.rle_length
       << "}";
    return env->NewStringUTF(ss.str().c_str());
}

JNIEXPORT jstring JNICALL
Java_com_sandyr6_halotcompanion_HalotNative_scanPeakPeelJson(JNIEnv* env, jclass) {
    std::lock_guard<std::mutex> lk(g_doc_mtx);
    const auto r = g_doc.scan_peak_peel_area();
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(3);
    ss << "{"
       << "\"ok\":" << (r.ok ? "true" : "false") << ","
       << "\"peakLayer\":" << r.peak_layer_index << ","
       << "\"peakZ\":" << r.peak_z_mm << ","
       << "\"peakAreaMm2\":" << r.peak_area_mm2 << ","
       << "\"peakLcdPercent\":" << r.peak_lcd_percent << ","
       << "\"totalVolumeMl\":" << r.total_voxel_volume_ml
       << "}";
    return env->NewStringUTF(ss.str().c_str());
}

JNIEXPORT jbyteArray JNICALL
Java_com_sandyr6_halotcompanion_HalotNative_buildPatchedCxdlpv4(JNIEnv* env, jclass,
    jfloat normal_exp, jfloat bottom_exp, jfloat light_off,
    jfloat lift_h, jfloat lift_spd, jfloat ret_spd) {
    std::lock_guard<std::mutex> lk(g_doc_mtx);
    if (!g_doc.is_loaded()) return nullptr;
    halot_android::CxdlpPatchParams np = g_doc.params();
    np.normal_exposure_s = normal_exp;
    np.bottom_exposure_s = bottom_exp;
    np.light_off_s = light_off;
    np.bottom_light_off_s = std::max(light_off, np.bottom_light_off_s);
    np.lift_height_mm = lift_h;
    np.bottom_lift_height_mm = std::max(lift_h + 1.0f, np.bottom_lift_height_mm);
    np.lift_speed_mm_m = lift_spd;
    np.bottom_lift_speed_mm_m = std::min(lift_spd, std::max(30.0f, np.bottom_lift_speed_mm_m));
    np.retract_speed_mm_m = ret_spd;

    std::vector<uint8_t> out;
    if (!g_doc.build_patched_bytes(np, out, nullptr)) return nullptr;
    return vec_to_jbytes(env, out);
}

JNIEXPORT jboolean JNICALL
Java_com_sandyr6_halotcompanion_HalotNative_savePatchedCxdlpv4ToFile(JNIEnv* env, jclass,
    jstring joutPath, jfloat normal_exp, jfloat bottom_exp, jfloat light_off,
    jfloat lift_h, jfloat lift_spd, jfloat ret_spd) {
    std::lock_guard<std::mutex> lk(g_doc_mtx);
    if (!g_doc.is_loaded()) return JNI_FALSE;
    const std::string out_path = jstring_to_std(env, joutPath);
    if (out_path.empty()) return JNI_FALSE;

    halot_android::CxdlpPatchParams np = g_doc.params();
    np.normal_exposure_s = normal_exp;
    np.bottom_exposure_s = bottom_exp;
    np.light_off_s = light_off;
    np.bottom_light_off_s = std::max(light_off, np.bottom_light_off_s);
    np.lift_height_mm = lift_h;
    np.bottom_lift_height_mm = std::max(lift_h + 1.0f, np.bottom_lift_height_mm);
    np.lift_speed_mm_m = lift_spd;
    np.bottom_lift_speed_mm_m = std::min(lift_spd, std::max(30.0f, np.bottom_lift_speed_mm_m));
    np.retract_speed_mm_m = ret_spd;

    std::vector<uint8_t> out;
    try {
        if (!g_doc.build_patched_bytes(np, out, nullptr)) return JNI_FALSE;
    } catch (...) {
        return JNI_FALSE;
    }
    std::ofstream f(out_path, std::ios::binary | std::ios::trunc);
    if (!f.is_open()) return JNI_FALSE;
    f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    return f.good() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jbyteArray JNICALL
Java_com_sandyr6_halotcompanion_HalotNative_getLoadedRawBytes(JNIEnv* env, jclass) {
    std::lock_guard<std::mutex> lk(g_doc_mtx);
    if (!g_doc.is_loaded()) return nullptr;
    return vec_to_jbytes(env, g_doc.raw_bytes());
}

} // extern "C"
