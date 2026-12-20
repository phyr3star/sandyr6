#include "core/isa/isa_types.hpp"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <thread>

#if defined(__x86_64__) || defined(_M_X64)
#include <cpuid.h>
#endif

namespace sandyr6 {

#ifndef SANDYR6_HAS_AVX1_KERNELS
#define SANDYR6_HAS_AVX1_KERNELS 1
#endif
#ifndef SANDYR6_HAS_AVX2_KERNELS
#define SANDYR6_HAS_AVX2_KERNELS 1
#endif

#if !SANDYR6_HAS_AVX1_KERNELS
const IsaKernelTable& get_avx1_kernels() noexcept { return get_scalar_kernels(); }
#endif
#if !SANDYR6_HAS_AVX2_KERNELS
const IsaKernelTable& get_avx2_kernels() noexcept { return get_avx1_kernels(); }
#endif

const char* isa_level_name(IsaLevel lvl) noexcept {
    switch (lvl) {
    case IsaLevel::Avx2:   return "AVX2 + FMA3";
    case IsaLevel::Avx1:   return "AVX 1.0 (Sandy Bridge)";
    case IsaLevel::Scalar: return "Scalar Fallback";
    }
    return "Scalar Fallback";
}

CpuInfo detect_cpu_info() {
    CpuInfo info;
    info.logical_cores = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
#if defined(__x86_64__) || defined(_M_X64)
    unsigned int eax = 0, ebx = 0, ecx = 0, edx = 0;
    bool os_ymm_ok = false;
    if (__get_cpuid(1, &eax, &ebx, &ecx, &edx)) {
        info.has_sse42 = (ecx & (1u << 20)) != 0;
        bool osxsave   = (ecx & (1u << 27)) != 0;
        bool avx_bit   = (ecx & (1u << 28)) != 0;
        bool fma_bit   = (ecx & (1u << 12)) != 0;
        bool f16c_bit  = (ecx & (1u << 29)) != 0;
        if (osxsave && avx_bit) {
            unsigned int xcr0_lo = 0, xcr0_hi = 0;
            __asm__ volatile("xgetbv" : "=a"(xcr0_lo), "=d"(xcr0_hi) : "c"(0));
            os_ymm_ok = ((xcr0_lo & 0x6u) == 0x6u);
        }
        info.has_avx  = os_ymm_ok;
        info.has_fma  = os_ymm_ok && fma_bit;
        info.has_f16c = os_ymm_ok && f16c_bit;
    }
    if (__get_cpuid_count(7, 0, &eax, &ebx, &ecx, &edx)) {
        info.has_avx2 = os_ymm_ok && ((ebx & (1u << 5)) != 0);
        info.has_bmi2 = (ebx & (1u << 8)) != 0;
    }
    char brand_buf[49] = {};
    unsigned int max_ext = __get_cpuid_max(0x80000000u, nullptr);
    if (max_ext >= 0x80000004u) {
        for (unsigned int i = 0; i < 3; ++i) {
            __get_cpuid(0x80000002u + i, &eax, &ebx, &ecx, &edx);
            std::memcpy(brand_buf + i * 16 + 0,  &eax, 4);
            std::memcpy(brand_buf + i * 16 + 4,  &ebx, 4);
            std::memcpy(brand_buf + i * 16 + 8,  &ecx, 4);
            std::memcpy(brand_buf + i * 16 + 12, &edx, 4);
        }
        std::string s(brand_buf);
        auto first = s.find_first_not_of(' ');
        if (first != std::string::npos) s = s.substr(first);
        info.brand = s;
    } else {
        info.brand = "x86_64 CPU";
    }
#else
    info.brand = "Generic CPU";
#endif
    return info;
}

namespace {

struct IsaState {
    CpuInfo cpu;
    IsaLevel max_level = IsaLevel::Scalar;
    std::atomic<uint8_t> active{0};

    IsaState() {
        cpu = detect_cpu_info();
        if (SANDYR6_HAS_AVX2_KERNELS && cpu.has_avx2 && cpu.has_fma) {
            max_level = IsaLevel::Avx2;
        } else if (SANDYR6_HAS_AVX1_KERNELS && cpu.has_avx) {
            max_level = IsaLevel::Avx1;
        } else {
            max_level = IsaLevel::Scalar;
        }
        IsaLevel chosen = max_level;
        if (const char* env = std::getenv("SANDYR6_FORCE_ISA")) {
            if (std::strcmp(env, "scalar") == 0) {
                chosen = IsaLevel::Scalar;
            } else if (std::strcmp(env, "avx1") == 0 && max_level >= IsaLevel::Avx1) {
                chosen = IsaLevel::Avx1;
            } else if (std::strcmp(env, "avx2") == 0 && max_level >= IsaLevel::Avx2) {
                chosen = IsaLevel::Avx2;
            }
        }
        active.store(static_cast<uint8_t>(chosen), std::memory_order_relaxed);
    }
};

IsaState& isa_state() noexcept {
    static IsaState st;
    return st;
}

} // namespace

IsaLevel detected_max_isa_level() noexcept {
    return isa_state().max_level;
}

IsaLevel active_isa_level() noexcept {
    return static_cast<IsaLevel>(isa_state().active.load(std::memory_order_relaxed));
}

bool is_isa_supported(IsaLevel lvl) noexcept {
    return static_cast<uint8_t>(lvl) <= static_cast<uint8_t>(isa_state().max_level);
}

bool set_active_isa_level(IsaLevel lvl) noexcept {
    if (!is_isa_supported(lvl)) return false;
    isa_state().active.store(static_cast<uint8_t>(lvl), std::memory_order_relaxed);
    return true;
}

const IsaKernelTable& active_isa_kernels() noexcept {
    switch (active_isa_level()) {
    case IsaLevel::Avx2:   return get_avx2_kernels();
    case IsaLevel::Avx1:   return get_avx1_kernels();
    case IsaLevel::Scalar: return get_scalar_kernels();
    }
    return get_scalar_kernels();
}

} // namespace sandyr6
