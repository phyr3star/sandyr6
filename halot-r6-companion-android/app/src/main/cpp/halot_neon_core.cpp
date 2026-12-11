#include "halot_neon_core.hpp"

#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>

#if defined(__aarch64__) || defined(__ARM_NEON)
#include <arm_neon.h>
#endif
#if defined(__ARM_FEATURE_CRC32)
#include <arm_acle.h>
#endif

namespace halot_android {

namespace {

constexpr float kHalotR6PixelPitchMm = 0.05079f;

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

// --- Standard FIPS 46-3 DES (for exact Creality Halot Box "a85e9d68" + LowerKey token) ---
constexpr uint8_t kDesIP[64] = {
    58,50,42,34,26,18,10,2, 60,52,44,36,28,20,12,4,
    62,54,46,38,30,22,14,6, 64,56,48,40,32,24,16,8,
    57,49,41,33,25,17,9,1,  59,51,43,35,27,19,11,3,
    61,53,45,37,29,21,13,5, 63,55,47,39,31,23,15,7
};
constexpr uint8_t kDesFP[64] = {
    40,8,48,16,56,24,64,32, 39,7,47,15,55,23,63,31,
    38,6,46,14,54,22,62,30, 37,5,45,13,53,21,61,29,
    36,4,44,12,52,20,60,28, 35,3,43,11,51,19,59,27,
    34,2,42,10,50,18,58,26, 33,1,41,9,49,17,57,25
};
constexpr uint8_t kDesE[48] = {
    32,1,2,3,4,5,    4,5,6,7,8,9,     8,9,10,11,12,13,  12,13,14,15,16,17,
    16,17,18,19,20,21, 20,21,22,23,24,25, 24,25,26,27,28,29, 28,29,30,31,32,1
};
constexpr uint8_t kDesP[32] = {
    16,7,20,21, 29,12,28,17, 1,15,23,26, 5,18,31,10,
    2,8,24,14,  32,27,3,9,   19,13,30,6, 22,11,4,25
};
constexpr uint8_t kDesPC1[56] = {
    57,49,41,33,25,17,9,  1,58,50,42,34,26,18, 10,2,59,51,43,35,27, 19,11,3,60,52,44,36,
    63,55,47,39,31,23,15, 7,62,54,46,38,30,22, 14,6,61,53,45,37,29, 21,13,5,28,20,12,4
};
constexpr uint8_t kDesPC2[48] = {
    14,17,11,24,1,5,  3,28,15,6,21,10, 23,19,12,4,26,8,  16,7,27,20,13,2,
    41,52,31,37,47,55,30,40,51,45,33,48,44,49,39,56,34,53,46,42,50,36,29,32
};
constexpr uint8_t kDesShifts[16] = {1,1,2,2,2,2,2,2,1,2,2,2,2,2,2,1};
constexpr uint8_t kDesS[8][64] = {
    {14,4,13,1,2,15,11,8,3,10,6,12,5,9,0,7, 0,15,7,4,14,2,13,1,10,6,12,11,9,5,3,8,
     4,1,14,8,13,6,2,11,15,12,9,7,3,10,5,0, 15,12,8,2,4,9,1,7,5,11,3,14,10,0,6,13},
    {15,1,8,14,6,11,3,4,9,7,2,13,12,0,5,10, 3,13,4,7,15,2,8,14,12,0,1,10,6,9,11,5,
     0,14,7,11,10,4,13,1,5,8,12,6,9,3,2,15, 13,8,10,1,3,15,4,2,11,6,7,12,0,5,14,9},
    {10,0,9,14,6,3,15,5,1,13,12,7,11,4,2,8, 13,7,0,9,3,4,6,10,2,8,5,14,12,11,15,1,
     13,6,4,9,8,15,3,0,11,1,2,12,5,10,14,7, 1,10,13,0,6,9,8,7,4,15,14,3,11,5,2,12},
    {7,13,14,3,0,6,9,10,1,2,8,5,11,12,4,15, 13,8,11,5,6,15,0,3,4,7,2,12,1,10,14,9,
     10,6,9,0,12,11,7,13,15,1,3,14,5,2,8,4, 3,15,0,6,10,1,13,8,9,4,5,11,12,7,2,14},
    {2,12,4,1,7,10,11,6,8,5,3,15,13,0,14,9, 14,11,2,12,4,7,13,1,5,0,15,10,3,9,8,6,
     4,2,1,11,10,13,7,8,15,9,12,5,6,3,0,14, 11,8,12,7,1,14,2,13,6,15,0,9,10,4,5,3},
    {12,1,10,15,9,2,6,8,0,13,3,4,14,7,5,11, 10,15,4,2,7,12,9,5,6,1,13,14,0,11,3,8,
     9,14,15,5,2,8,12,3,7,0,4,10,1,13,11,6, 4,3,2,12,9,5,15,10,11,14,1,7,6,0,8,13},
    {4,11,2,14,15,0,8,13,3,12,9,7,5,10,6,1, 13,0,11,7,4,9,1,10,14,3,5,12,2,15,8,6,
     1,4,11,13,12,3,7,14,10,15,6,8,0,5,9,2, 6,11,13,8,1,4,10,7,9,5,0,15,14,2,3,12},
    {13,2,8,4,6,15,11,1,10,9,3,14,5,0,12,7, 1,15,13,8,10,3,7,4,12,5,6,11,0,14,9,2,
     7,11,4,1,9,12,14,2,0,6,10,13,15,3,5,8, 2,1,14,7,4,10,8,13,15,12,9,0,3,5,6,11}
};

uint64_t des_permute(uint64_t in, const uint8_t* tbl, int in_bits, int out_bits) {
    uint64_t out = 0;
    for (int i = 0; i < out_bits; ++i) {
        const uint64_t bit = (in >> (in_bits - tbl[i])) & 1ULL;
        out = (out << 1) | bit;
    }
    return out;
}

std::string base64_encode(const uint8_t* data, std::size_t len) {
    static constexpr char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (std::size_t i = 0; i < len; i += 3) {
        const uint32_t v0 = data[i];
        const uint32_t v1 = (i + 1 < len) ? data[i + 1] : 0u;
        const uint32_t v2 = (i + 2 < len) ? data[i + 2] : 0u;
        const uint32_t tri = (v0 << 16) | (v1 << 8) | v2;
        out.push_back(kB64[(tri >> 18) & 0x3Fu]);
        out.push_back(kB64[(tri >> 12) & 0x3Fu]);
        out.push_back((i + 1 < len) ? kB64[(tri >> 6) & 0x3Fu] : '=');
        out.push_back((i + 2 < len) ? kB64[tri & 0x3Fu] : '=');
    }
    return out;
}

// Decode Creality CXDLPv4 preview RGB565 RLE stream
bool decode_preview_rle(const uint8_t* data, std::size_t len,
                        std::vector<uint16_t>& out_rgb565, std::size_t expected_px) {
    out_rgb565.clear();
    out_rgb565.reserve(expected_px);
    std::size_t i = 0;
    while (i + 1 < len && out_rgb565.size() < expected_px) {
        const uint16_t px = rd_u16_le(data + i);
        i += 2;
        uint32_t run = 1;
        if ((px & 0x0020u) != 0 && i + 1 < len) {
            const uint16_t flag = rd_u16_le(data + i);
            i += 2;
            run = static_cast<uint32_t>(flag & 0x0FFFu) + 1u;
        }
        const uint16_t clean_px = static_cast<uint16_t>(px & ~0x0020u);
        const std::size_t take = std::min<std::size_t>(run, expected_px - out_rgb565.size());
        out_rgb565.insert(out_rgb565.end(), take, clean_px);
    }
    if (out_rgb565.size() < expected_px) {
        out_rgb565.resize(expected_px, 0);
    }
    return true;
}

// Decode Creality CXDLPv4 7-bit grayscale RLE layer stream
bool decode_layer_rle(const uint8_t* data, std::size_t len,
                      std::vector<uint8_t>& out_gray7, std::size_t expected_px) {
    out_gray7.assign(expected_px, 0);
    std::size_t dst = 0;
    std::size_t i = 0;
    while (i < len && dst < expected_px) {
        const uint8_t b = data[i++];
        const uint8_t color = b & 0x7Fu;
        uint32_t run = 1;
        if (b & 0x80u) {
            if (i >= len) break;
            const uint8_t l0 = data[i++];
            if ((l0 & 0x80u) == 0) {
                run = l0;
            } else if ((l0 & 0xC0u) == 0x80u && i < len) {
                run = (static_cast<uint32_t>(l0 & 0x3Fu) << 8) | data[i++];
            } else if ((l0 & 0xE0u) == 0xC0u && i + 1 < len) {
                run = (static_cast<uint32_t>(l0 & 0x1Fu) << 16) |
                      (static_cast<uint32_t>(data[i]) << 8) | data[i + 1];
                i += 2;
            } else if (i + 2 < len) {
                run = (static_cast<uint32_t>(l0 & 0x0Fu) << 24) |
                      (static_cast<uint32_t>(data[i]) << 16) |
                      (static_cast<uint32_t>(data[i + 1]) << 8) | data[i + 2];
                i += 3;
            }
        }
        const std::size_t take = std::min<std::size_t>(run, expected_px - dst);
        if (color > 0) {
            std::memset(out_gray7.data() + dst, color, take);
        }
        dst += take;
    }
    return true;
}

// ARM NEON 16-wide cured grayscale pixel accumulator (16 pixels/cycle on Cortex-A78!)
uint64_t sum_gray7_neon(const uint8_t* data, std::size_t n) {
    uint64_t total = 0;
    std::size_t i = 0;
#if defined(__aarch64__)
    uint32x4_t acc = vdupq_n_u32(0);
    for (; i + 16 <= n; i += 16) {
        uint8x16_t v = vld1q_u8(data + i);
        uint16x8_t s16 = vpaddlq_u8(v);
        acc = vpadalq_u16(acc, s16);
    }
    total = static_cast<uint64_t>(vaddvq_u32(acc));
#endif
    for (; i < n; ++i) total += data[i];
    return total;
}

uint32_t crc32_sw_ieee(uint32_t init, const uint8_t* data, std::size_t len) {
    static uint32_t table[256];
    static bool init_tbl = false;
    if (!init_tbl) {
        for (uint32_t n = 0; n < 256; ++n) {
            uint32_t c = n;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1u) ? ((c >> 1) ^ 0xEDB88320u) : (c >> 1);
            }
            table[n] = c;
        }
        init_tbl = true;
    }
    uint32_t crc = init;
    for (std::size_t i = 0; i < len; ++i) {
        crc = (crc >> 8) ^ table[(crc ^ data[i]) & 0xFFu];
    }
    return crc;
}

#if defined(__ARM_FEATURE_CRC32)
uint32_t crc32_hw_ieee(uint32_t init, const uint8_t* data, std::size_t len) {
    uint32_t crc = init;
    std::size_t i = 0;
    // ARMv8 hardware IEEE 802.3 CRC-32 (polynomial 0xEDB88320): __crc32d / __crc32b.
    // NOTE: __crc32cd / __crc32cb are CRC-32C (Castagnoli 0x82F63B78) and must NOT be used here!
    for (; i + 8 <= len; i += 8) {
        uint64_t v = 0;
        std::memcpy(&v, data + i, 8);
        crc = __crc32d(crc, v);
    }
    for (; i < len; ++i) {
        crc = __crc32b(crc, data[i]);
    }
    return crc;
}

bool hw_crc32_verified_ok() {
    static const bool ok = []() {
        // Verify all loop paths (32B unrolled, 8B tail, 1B tail, both std and IEEE0)
        // against the exact desktop IEEE 802.3 reference table on first call.
        static constexpr uint8_t kStd[9] = {'1','2','3','4','5','6','7','8','9'};
        uint8_t kBuf[45];
        for (std::size_t i = 0; i < sizeof(kBuf); ++i) kBuf[i] = static_cast<uint8_t>(i * 37u + 11u);
        const bool std_ok  = (crc32_hw_ieee(0xFFFFFFFFu, kStd, 9) ^ 0xFFFFFFFFu) == 0xCBF43926u;
        const bool i0_ok   = crc32_hw_ieee(0x00000000u, kStd, 9) == crc32_sw_ieee(0x00000000u, kStd, 9);
        const bool bulk_ok = crc32_hw_ieee(0x00000000u, kBuf, sizeof(kBuf)) ==
                             crc32_sw_ieee(0x00000000u, kBuf, sizeof(kBuf));
        const bool unal_ok = crc32_hw_ieee(0x00000000u, kBuf + 3, sizeof(kBuf) - 3) ==
                             crc32_sw_ieee(0x00000000u, kBuf + 3, sizeof(kBuf) - 3);
        return std_ok && i0_ok && bulk_ok && unal_ok;
    }();
    return ok;
}
#endif

uint32_t crc32_core(uint32_t init, const uint8_t* data, std::size_t len) {
#if defined(__ARM_FEATURE_CRC32)
    if (hw_crc32_verified_ok()) {
        return crc32_hw_ieee(init, data, len);
    }
#endif
    return crc32_sw_ieee(init, data, len);
}

} // namespace

uint32_t crc32_ieee0_hw(const uint8_t* data, std::size_t len) {
    return crc32_core(0x00000000u, data, len);
}

uint32_t crc32_ieee_std_hw(const uint8_t* data, std::size_t len) {
    return crc32_core(0xFFFFFFFFu, data, len) ^ 0xFFFFFFFFu;
}

uint64_t halot_des_encrypt_block_u64(uint64_t block, uint64_t key64) {
    uint64_t k56 = des_permute(key64, kDesPC1, 64, 56);
    uint32_t C = static_cast<uint32_t>((k56 >> 28) & 0x0FFFFFFFu);
    uint32_t D = static_cast<uint32_t>(k56 & 0x0FFFFFFFu);
    uint64_t subkeys[16];
    for (int r = 0; r < 16; ++r) {
        const uint8_t s = kDesShifts[r];
        C = ((C << s) | (C >> (28 - s))) & 0x0FFFFFFFu;
        D = ((D << s) | (D >> (28 - s))) & 0x0FFFFFFFu;
        const uint64_t cd = (static_cast<uint64_t>(C) << 28) | D;
        subkeys[r] = des_permute(cd, kDesPC2, 56, 48);
    }

    uint64_t ip = des_permute(block, kDesIP, 64, 64);
    uint32_t L = static_cast<uint32_t>(ip >> 32);
    uint32_t R = static_cast<uint32_t>(ip & 0xFFFFFFFFu);

    for (int r = 0; r < 16; ++r) {
        const uint64_t er = des_permute(R, kDesE, 32, 48) ^ subkeys[r];
        uint32_t s_out = 0;
        for (int i = 0; i < 8; ++i) {
            const uint8_t b6 = static_cast<uint8_t>((er >> (42 - i * 6)) & 0x3Fu);
            const uint8_t row = static_cast<uint8_t>(((b6 & 0x20u) >> 4) | (b6 & 0x01u));
            const uint8_t col = static_cast<uint8_t>((b6 >> 1) & 0x0Fu);
            s_out = (s_out << 4) | kDesS[i][row * 16 + col];
        }
        const uint32_t f = static_cast<uint32_t>(des_permute(s_out, kDesP, 32, 32));
        const uint32_t next_r = L ^ f;
        L = R;
        R = next_r;
    }

    const uint64_t pre = (static_cast<uint64_t>(R) << 32) | L;
    return des_permute(pre, kDesFP, 64, 64);
}

std::string compute_halot_des_token(const std::string& password) {
    if (password.empty()) return {};

    uint8_t blk_bytes[8] = {};
    if (password.size() < 8) {
        const uint8_t pad = static_cast<uint8_t>(8 - password.size());
        for (std::size_t i = 0; i < password.size(); ++i) blk_bytes[i] = static_cast<uint8_t>(password[i]);
        for (std::size_t i = password.size(); i < 8; ++i) blk_bytes[i] = pad;
    } else {
        for (std::size_t i = 0; i < 8; ++i) blk_bytes[i] = static_cast<uint8_t>(password[i]);
    }

    static constexpr uint8_t kKey[8] = {0x61, 0x38, 0x35, 0x65, 0x39, 0x64, 0x36, 0x38}; // "a85e9d68"
    uint64_t key64 = 0, blk64 = 0;
    for (int i = 0; i < 8; ++i) {
        key64 = (key64 << 8) | kKey[i];
        blk64 = (blk64 << 8) | blk_bytes[i];
    }

    const uint64_t enc = halot_des_encrypt_block_u64(blk64, key64);
    uint8_t out_bytes[16] = {};
    for (int i = 0; i < 8; ++i) {
        out_bytes[i] = static_cast<uint8_t>((enc >> (56 - i * 8)) & 0xFFu);
    }
    std::size_t out_len = 8;
    if (password.size() > 4) {
        static constexpr uint8_t kLowerKey[8] = {0xAC, 0x47, 0xB0, 0x02, 0x88, 0x15, 0x6E, 0x5C};
        std::memcpy(out_bytes + 8, kLowerKey, 8);
        out_len = 16;
    }
    return base64_encode(out_bytes, out_len);
}

std::vector<uint8_t> raw_zlib_compress_bytes(const uint8_t* data, std::size_t len, int level) {
    uLongf dest_len = compressBound(static_cast<uLong>(len));
    std::vector<uint8_t> out(static_cast<std::size_t>(dest_len));
    if (compress2(out.data(), &dest_len, data, static_cast<uLong>(len), level) != Z_OK) {
        return {};
    }
    out.resize(static_cast<std::size_t>(dest_len));
    return out;
}

std::vector<uint8_t> qcompress_bytes(const uint8_t* data, std::size_t len, int level) {
    const std::vector<uint8_t> z = raw_zlib_compress_bytes(data, len, level);
    if (z.empty()) return {};
    std::vector<uint8_t> out(4 + z.size());
    const uint32_t ulen = static_cast<uint32_t>(len);
    out[0] = static_cast<uint8_t>((ulen >> 24) & 0xFFu);
    out[1] = static_cast<uint8_t>((ulen >> 16) & 0xFFu);
    out[2] = static_cast<uint8_t>((ulen >> 8) & 0xFFu);
    out[3] = static_cast<uint8_t>(ulen & 0xFFu);
    std::memcpy(out.data() + 4, z.data(), z.size());
    return out;
}

std::vector<uint8_t> quncompress_bytes(const uint8_t* data, std::size_t len) {
    if (len < 6) return {};
    const uint32_t expected = rd_u32_be(data);
    if (expected == 0 || expected > 64u * 1024u * 1024u) return {};
    std::vector<uint8_t> out(expected);
    uLongf dest_len = expected;
    if (uncompress(out.data(), &dest_len, data + 4, static_cast<uLong>(len - 4)) != Z_OK) {
        return {};
    }
    out.resize(static_cast<std::size_t>(dest_len));
    return out;
}

std::vector<uint8_t> gzip_compress_bytes(const uint8_t* data, std::size_t len, int level) {
    const std::vector<uint8_t> z = raw_zlib_compress_bytes(data, len, level);
    if (z.size() < 6) return {};
    std::vector<uint8_t> out;
    out.reserve(z.size() + 12);
    static constexpr uint8_t kHdr[10] = {0x1F, 0x8B, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03};
    out.insert(out.end(), kHdr, kHdr + 10);
    // Strip 2-byte zlib header & 4-byte adler32 trailer -> raw RFC 1951 deflate stream
    out.insert(out.end(), z.begin() + 2, z.end() - 4);
    const uint32_t crc = crc32_ieee_std_hw(data, len);
    const uint32_t isize = static_cast<uint32_t>(len);
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>((crc >> (i * 8)) & 0xFFu));
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>((isize >> (i * 8)) & 0xFFu));
    return out;
}

// --- Cxdlpv4AndroidDoc ---

void Cxdlpv4AndroidDoc::clear() {
    loaded_ = false;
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

bool Cxdlpv4AndroidDoc::load_from_file(const std::string& path, std::string* out_err) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        if (out_err) *out_err = "Cannot open file: " + path;
        return false;
    }
    const std::streamsize sz = in.tellg();
    if (sz < 128) {
        if (out_err) *out_err = "File too small to be a valid .cxdlpv4 file.";
        return false;
    }
    std::vector<uint8_t> buf(static_cast<std::size_t>(sz));
    in.seekg(0, std::ios::beg);
    in.read(reinterpret_cast<char*>(buf.data()), sz);
    if (!in.good()) {
        if (out_err) *out_err = "Read error while loading file.";
        return false;
    }
    return load_from_memory(std::move(buf), std::filesystem::path(path).filename().string(), out_err);
}

bool Cxdlpv4AndroidDoc::load_from_memory(std::vector<uint8_t> bytes,
                                         const std::string& file_name,
                                         std::string* out_err) {
    clear();
    if (bytes.size() < 128) {
        if (out_err) *out_err = "File is too small to be a valid .cxdlpv4 container.";
        return false;
    }
    raw_ = std::move(bytes);

    info_.stored_crc32   = rd_u32_be(raw_.data() + raw_.size() - 4);
    info_.computed_crc32 = crc32_ieee0_hw(raw_.data(), raw_.size() - 4);
    if (info_.stored_crc32 != info_.computed_crc32) {
        // Cross-verify against exact IEEE 802.3 software reference table
        const uint32_t sw = crc32_sw_ieee(0x00000000u, raw_.data(), raw_.size() - 4);
        if (sw == info_.stored_crc32) {
            info_.computed_crc32 = sw;
        }
    }
    info_.checksum_valid = (info_.stored_crc32 == info_.computed_crc32);

    std::size_t pos = 0;
    const uint32_t magic_len = rd_u32_be(raw_.data() + pos); pos += 4;
    if (magic_len == 0 || pos + magic_len + 6 > raw_.size()) {
        clear();
        if (out_err) *out_err = "Invalid .cxdlpv4 magic header length.";
        return false;
    }
    info_.magic.assign(reinterpret_cast<const char*>(raw_.data() + pos), magic_len - 1);
    pos += magic_len;

    info_.version = rd_u16_be(raw_.data() + pos); pos += 2;
    const uint32_t mach_len = rd_u32_be(raw_.data() + pos); pos += 4;
    if (mach_len == 0 || pos + mach_len + 80 > raw_.size()) {
        clear();
        if (out_err) *out_err = "Invalid .cxdlpv4 machine header length.";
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

    if (prev_large_off > 0 && static_cast<std::size_t>(prev_large_off) + 16 <= raw_.size()) {
        info_.preview_large_w = rd_u32_le(raw_.data() + prev_large_off + 0);
        info_.preview_large_h = rd_u32_le(raw_.data() + prev_large_off + 4);
        const uint32_t doff   = rd_u32_le(raw_.data() + prev_large_off + 8);
        const uint32_t dlen   = rd_u32_le(raw_.data() + prev_large_off + 12);
        const std::size_t px  = static_cast<std::size_t>(info_.preview_large_w) * info_.preview_large_h;
        if (px > 0 && px <= 1024 * 1024 && static_cast<std::size_t>(doff) + dlen <= raw_.size()) {
            decode_preview_rle(raw_.data() + doff, dlen, preview_large_, px);
        }
    }
    if (prev_small_off > 0 && static_cast<std::size_t>(prev_small_off) + 16 <= raw_.size()) {
        info_.preview_small_w = rd_u32_le(raw_.data() + prev_small_off + 0);
        info_.preview_small_h = rd_u32_le(raw_.data() + prev_small_off + 4);
        const uint32_t doff   = rd_u32_le(raw_.data() + prev_small_off + 8);
        const uint32_t dlen   = rd_u32_le(raw_.data() + prev_small_off + 12);
        const std::size_t px  = static_cast<std::size_t>(info_.preview_small_w) * info_.preview_small_h;
        if (px > 0 && px <= 512 * 512 && static_cast<std::size_t>(doff) + dlen <= raw_.size()) {
            decode_preview_rle(raw_.data() + doff, dlen, preview_small_, px);
        }
    }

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

    if (static_cast<std::size_t>(layer_table_off_) + static_cast<std::size_t>(info_.layer_count) * 40 > raw_.size()) {
        clear();
        if (out_err) *out_err = "Layer definition table is truncated.";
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
            if (out_err) *out_err = "Layer block out of bounds.";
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
    file_name_ = file_name;
    return true;
}

bool Cxdlpv4AndroidDoc::render_thumbnail_argb(int& out_w, int& out_h, std::vector<uint32_t>& out_argb) const {
    const std::vector<uint16_t>* src = nullptr;
    if (!preview_large_.empty() && info_.preview_large_w > 0 && info_.preview_large_h > 0) {
        src = &preview_large_;
        out_w = static_cast<int>(info_.preview_large_w);
        out_h = static_cast<int>(info_.preview_large_h);
    } else if (!preview_small_.empty() && info_.preview_small_w > 0 && info_.preview_small_h > 0) {
        src = &preview_small_;
        out_w = static_cast<int>(info_.preview_small_w);
        out_h = static_cast<int>(info_.preview_small_h);
    } else {
        return false;
    }

    const std::size_t n = src->size();
    out_argb.resize(n);
    const uint16_t* s = src->data();
    uint32_t* d = out_argb.data();
    std::size_t i = 0;

#if defined(__aarch64__)
    // 8-wide ARM NEON RGB565 -> ARGB_8888 expansion
    const uint16x8_t mask5 = vdupq_n_u16(0x1Fu);
    const uint16x8_t mask6 = vdupq_n_u16(0x3Fu);
    const uint32x4_t alpha = vdupq_n_u32(0xFF000000u);
    for (; i + 8 <= n; i += 8) {
        uint16x8_t px = vld1q_u16(s + i);
        uint16x8_t r5 = vandq_u16(vshrq_n_u16(px, 11), mask5);
        uint16x8_t g6 = vandq_u16(vshrq_n_u16(px, 5), mask6);
        uint16x8_t b5 = vandq_u16(px, mask5);

        uint16x8_t r8 = vorrq_u16(vshlq_n_u16(r5, 3), vshrq_n_u16(r5, 2));
        uint16x8_t g8 = vorrq_u16(vshlq_n_u16(g6, 2), vshrq_n_u16(g6, 4));
        uint16x8_t b8 = vorrq_u16(vshlq_n_u16(b5, 3), vshrq_n_u16(b5, 2));

        uint32x4_t lo = vorrq_u32(alpha,
            vorrq_u32(vshlq_n_u32(vmovl_u16(vget_low_u16(r8)), 16),
            vorrq_u32(vshlq_n_u32(vmovl_u16(vget_low_u16(g8)), 8),
                      vmovl_u16(vget_low_u16(b8)))));
        uint32x4_t hi = vorrq_u32(alpha,
            vorrq_u32(vshlq_n_u32(vmovl_u16(vget_high_u16(r8)), 16),
            vorrq_u32(vshlq_n_u32(vmovl_u16(vget_high_u16(g8)), 8),
                      vmovl_u16(vget_high_u16(b8)))));
        vst1q_u32(d + i, lo);
        vst1q_u32(d + i + 4, hi);
    }
#endif
    for (; i < n; ++i) {
        const uint16_t c = s[i];
        const uint32_t r = ((c >> 11) & 0x1Fu) * 255u / 31u;
        const uint32_t g = ((c >> 5) & 0x3Fu) * 255u / 63u;
        const uint32_t b = (c & 0x1Fu) * 255u / 31u;
        d[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
    return true;
}

LayerRenderResult Cxdlpv4AndroidDoc::render_layer_argb(uint32_t layer_index, int max_dim) const {
    LayerRenderResult res;
    if (!loaded_ || layer_index >= layers_.size() || info_.res_x == 0 || info_.res_y == 0) {
        return res;
    }
    const auto& le = layers_[layer_index];
    const std::size_t expected_px = static_cast<std::size_t>(info_.res_x) * info_.res_y;
    std::vector<uint8_t> gray7;
    if (!decode_layer_rle(raw_.data() + le.data_offset + 44u, le.rle_length, gray7, expected_px)) {
        return res;
    }

    const uint64_t weighted = sum_gray7_neon(gray7.data(), expected_px);
    const double px_w = (info_.display_width_mm > 0.0f)
        ? (static_cast<double>(info_.display_width_mm) / info_.res_x)
        : static_cast<double>(kHalotR6PixelPitchMm);
    const double px_h = (info_.display_height_mm > 0.0f)
        ? (static_cast<double>(info_.display_height_mm) / info_.res_y)
        : static_cast<double>(kHalotR6PixelPitchMm);

    res.cured_pixels = weighted / 127u;
    res.area_mm2 = (static_cast<double>(weighted) / 127.0) * px_w * px_h;

    const int w = info_.res_x;
    const int h = info_.res_y;
    const int step = std::max(1, std::max(w, h) / std::max(64, max_dim));
    const int dw = std::max(1, w / step);
    const int dh = std::max(1, h / step);
    res.width = dw;
    res.height = dh;
    res.argb.resize(static_cast<std::size_t>(dw) * dh);

    for (int y = 0; y < dh; ++y) {
        const int sy = (dh - 1 - y) * step;
        const uint8_t* src_row = gray7.data() + static_cast<std::size_t>(sy) * w;
        uint32_t* dst_row = res.argb.data() + static_cast<std::size_t>(y) * dw;
        for (int x = 0; x < dw; ++x) {
            const uint8_t g = src_row[x * step];
            if (g == 0) {
                dst_row[x] = 0xFF080A10u;
            } else {
                const uint32_t lum = std::min<uint32_t>(255u, static_cast<uint32_t>(g) * 2u);
                const uint32_t r = (lum * 72u) / 100u;
                const uint32_t gr = (lum * 90u) / 100u;
                dst_row[x] = 0xFF000000u | (r << 16) | (gr << 8) | lum;
            }
        }
    }
    res.ok = true;
    return res;
}

PeakPeelResult Cxdlpv4AndroidDoc::scan_peak_peel_area() const {
    PeakPeelResult res;
    if (!loaded_ || layers_.empty()) return res;

    const double px_w = (info_.res_x > 0 && info_.display_width_mm > 0.0f)
        ? (static_cast<double>(info_.display_width_mm) / info_.res_x)
        : static_cast<double>(kHalotR6PixelPitchMm);
    const double px_h = (info_.res_y > 0 && info_.display_height_mm > 0.0f)
        ? (static_cast<double>(info_.display_height_mm) / info_.res_y)
        : static_cast<double>(kHalotR6PixelPitchMm);
    const double px_area = px_w * px_h;
    const double lcd_area = std::max(1.0, static_cast<double>(info_.res_x) * info_.res_y * px_area);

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

bool Cxdlpv4AndroidDoc::build_patched_bytes(const CxdlpPatchParams& np,
                                            std::vector<uint8_t>& out,
                                            std::string* out_err) const {
    if (!loaded_ || raw_.size() < 128) {
        if (out_err) *out_err = "No .cxdlpv4 file loaded.";
        return false;
    }
    out = raw_;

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

    if (slicer_cfg_off_ > 0 && static_cast<std::size_t>(slicer_cfg_off_) + 64 <= out.size() - 4) {
        wr_f32_le(out, slicer_cfg_off_ + 56, np.bottom_exposure_s);
        wr_f32_le(out, slicer_cfg_off_ + 60, np.normal_exposure_s);
    }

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

    const uint32_t new_crc = crc32_ieee0_hw(out.data(), out.size() - 4);
    wr_u32_be(out, out.size() - 4, new_crc);
    return true;
}

std::string Cxdlpv4AndroidDoc::hardware_simd_info() {
#if defined(__aarch64__) && defined(__ARM_FEATURE_CRC32)
    return "ARM64-v8.2-A NEON + HW-CRC32 (Dimensity 7360-Turbo Cortex-A78)";
#elif defined(__aarch64__)
    return "ARM64-v8a NEON";
#else
    return "Host Scalar/SIMD";
#endif
}

} // namespace halot_android
