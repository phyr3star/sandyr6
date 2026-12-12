#include "halot_neon_core.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>

using namespace halot_android;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::cerr << "CHECK FAILED at " << __FILE__ << ":" << __LINE__       \
                      << ": " << #cond << "\n";                                  \
            std::exit(1);                                                        \
        }                                                                        \
    } while (0)

int main() {
    // 1. NIST FIPS 46-3 DES Known-Answer Test
    CHECK(halot_des_encrypt_block_u64(0x0123456789ABCDEFULL, 0x133457799BBCDFF1ULL) == 0x85E813540F0AB405ULL);

    // 1b. Standard IEEE 802.3 CRC-32 ("123456789" == 0xCBF43926) & CRC-32/IEEE0 KAT
    const uint8_t kCrcCheck[9] = {'1','2','3','4','5','6','7','8','9'};
    CHECK(crc32_ieee_std_hw(kCrcCheck, 9) == 0xCBF43926u);
    CHECK(crc32_ieee0_hw(kCrcCheck, 9) == 0x2DFD2D88u);

    // 2. Exact Creality Halot Box DES token ("a85e9d68" + LowerKey when len > 4)
    const std::string t4 = compute_halot_des_token("1234");
    const std::string t6 = compute_halot_des_token("000000");
    CHECK(t4.size() == 12);
    CHECK(t6.size() == 24);
    CHECK(t6 != compute_halot_des_token("123456"));
    std::cout << "[PASS] Android NEON core DES KAT & Halot Box token (len4=" << t4 << ", len6=" << t6 << ")\n";

    // 3. Load real .cxdlpv4 file, verify CRC-32/IEEE0, thumbnail, layer render, peak peel & offline patch
    const std::string ref_path = SANDYR6_REF_CXDLP_PATH;
    Cxdlpv4AndroidDoc doc;
    std::string err;
    CHECK(doc.load_from_file(ref_path, &err));
    CHECK(doc.is_loaded());
    CHECK(doc.info().checksum_valid);
    CHECK(doc.info().machine_name == "HALOT-R6");
    CHECK(doc.info().res_x == 1620 && doc.info().res_y == 2560);
    CHECK(doc.layers().size() == 16);

    int tw = 0, th = 0;
    std::vector<uint32_t> targb;
    CHECK(doc.render_thumbnail_argb(tw, th, targb));
    CHECK(tw == 300 && th == 300 && targb.size() == 90000u);

    const auto lr = doc.render_layer_argb(0, 512);
    CHECK(lr.ok && lr.width > 0 && lr.height > 0 && lr.cured_pixels > 0 && lr.area_mm2 > 0.0);

    const auto peak = doc.scan_peak_peel_area();
    CHECK(peak.ok && peak.peak_area_mm2 >= lr.area_mm2 * 0.99 && peak.total_voxel_volume_ml > 0.0);

    // Offline exposure/lift patch + fresh CRC-32/IEEE0 verification
    CxdlpPatchParams np = doc.params();
    np.normal_exposure_s = 2.65f;
    np.bottom_exposure_s = 30.0f;
    np.lift_height_mm = 6.5f;
    std::vector<uint8_t> patched;
    CHECK(doc.build_patched_bytes(np, patched, &err));

    Cxdlpv4AndroidDoc doc2;
    CHECK(doc2.load_from_memory(patched, "patched.cxdlpv4", &err));
    CHECK(doc2.info().checksum_valid);
    CHECK(std::fabs(doc2.params().normal_exposure_s - 2.65f) < 1e-3f);
    CHECK(std::fabs(doc2.params().bottom_exposure_s - 30.0f) < 1e-3f);
    CHECK(std::fabs(doc2.layers().back().lift_height_mm - 6.5f) < 1e-3f);
    std::cout << "[PASS] Android NEON core .cxdlpv4 load/render/peak-peel/patch (CRC32 VALID)\n";

    // 4. Native zlib qCompress / qUncompress / raw zlib / gzip verification on real .cxdlpv4 chunk
    const std::size_t chunk_len = std::min<std::size_t>(65536u, doc.raw_bytes().size());
    const auto qc = qcompress_bytes(doc.raw_bytes().data(), chunk_len, 1);
    CHECK(!qc.empty() && qc.size() < chunk_len);
    const auto unqc = quncompress_bytes(qc.data(), qc.size());
    CHECK(unqc.size() == chunk_len);
    CHECK(std::equal(unqc.begin(), unqc.end(), doc.raw_bytes().begin()));

    const auto rz = raw_zlib_compress_bytes(doc.raw_bytes().data(), chunk_len, 1);
    CHECK(!rz.empty() && rz[0] == 0x78u);

    const auto gz = gzip_compress_bytes(doc.raw_bytes().data(), chunk_len, 1);
    CHECK(gz.size() > 18 && gz[0] == 0x1Fu && gz[1] == 0x8Bu);
    std::cout << "[PASS] Native libz qCompress (" << chunk_len << " -> " << qc.size()
              << " B), qUncompress, raw zlib & gzip codecs verified\n";

    std::cout << "ALL ANDROID HALOT COMPANION CORE TESTS PASSED!\n";
    return 0;
}
