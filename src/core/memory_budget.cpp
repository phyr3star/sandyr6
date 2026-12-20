#include "core/memory_budget.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <unistd.h>

namespace sandyr6 {

MemoryBudget::MemoryBudget() {
    refresh_host_defaults();
}

MemoryBudget& MemoryBudget::instance() {
    static MemoryBudget inst;
    return inst;
}

void MemoryBudget::refresh_host_defaults() {
    SystemMemSnapshot sys = query_system_memory();
    const uint64_t total = (sys.total_ram_bytes > 0) ? sys.total_ram_bytes : kFallbackSystemRamBytes;
    // Reserve ~35% for OS, Wayland compositor, GPU driver staging, and local LLM headroom
    const uint64_t app_cap  = std::clamp<uint64_t>((total * 65ULL) / 100ULL, kMinAppCeilingBytes, kMaxAppCeilingBytes);
    const uint64_t undo_cap = std::clamp<uint64_t>((total * 18ULL) / 100ULL, kMinUndoCeilingBytes, kMaxUndoCeilingBytes);
    app_ceiling_.store(app_cap);
    undo_ceiling_.store(undo_cap);
}

void MemoryBudget::set_vram_budget_bytes(uint64_t total_vram_bytes) {
    // Keep 25% VRAM headroom for display/OpenGL viewport buffers on 2 GiB DDR3 GPUs (940MX)
    vram_budget_.store((total_vram_bytes * 75ULL) / 100ULL);
}

bool MemoryBudget::can_allocate_vram(uint64_t additional_bytes) const {
    const uint64_t cap = vram_budget_.load();
    if (cap == 0) return false;
    return (vram_used_.load() + additional_bytes) <= cap;
}

bool MemoryBudget::can_allocate(uint64_t additional_bytes) const {
    if (total_tracked_bytes() + additional_bytes > app_ceiling_.load()) {
        return false;
    }
    SystemMemSnapshot sys = query_system_memory();
    // Always keep at least 512 MiB free for OS + compositor surfaces
    constexpr uint64_t kSafetyReserve = 512ULL * 1024 * 1024;
    if (sys.available_ram_bytes > 0 && additional_bytes + kSafetyReserve > sys.available_ram_bytes) {
        return false;
    }
    return true;
}

SystemMemSnapshot MemoryBudget::query_system_memory() {
    SystemMemSnapshot snap;
    std::ifstream meminfo("/proc/meminfo");
    if (meminfo.is_open()) {
        std::string line;
        while (std::getline(meminfo, line)) {
            if (line.rfind("MemTotal:", 0) == 0) {
                unsigned long long kb = 0;
                std::sscanf(line.c_str(), "MemTotal: %llu kB", &kb);
                snap.total_ram_bytes = static_cast<uint64_t>(kb) * 1024ULL;
            } else if (line.rfind("MemAvailable:", 0) == 0) {
                unsigned long long kb = 0;
                std::sscanf(line.c_str(), "MemAvailable: %llu kB", &kb);
                snap.available_ram_bytes = static_cast<uint64_t>(kb) * 1024ULL;
            }
        }
    }
    std::ifstream statm("/proc/self/statm");
    if (statm.is_open()) {
        uint64_t size_pages = 0, rss_pages = 0;
        statm >> size_pages >> rss_pages;
        long page_size = sysconf(_SC_PAGESIZE);
        if (page_size > 0) {
            snap.process_rss_bytes = rss_pages * static_cast<uint64_t>(page_size);
        }
    }
    return snap;
}

std::string MemoryBudget::format_bytes(uint64_t bytes) {
    char buf[64];
    constexpr double kKiB = 1024.0;
    constexpr double kMiB = kKiB * 1024.0;
    constexpr double kGiB = kMiB * 1024.0;
    if (bytes >= static_cast<uint64_t>(kGiB)) {
        std::snprintf(buf, sizeof(buf), "%.2f GiB", static_cast<double>(bytes) / kGiB);
    } else if (bytes >= static_cast<uint64_t>(kMiB)) {
        std::snprintf(buf, sizeof(buf), "%.1f MiB", static_cast<double>(bytes) / kMiB);
    } else if (bytes >= static_cast<uint64_t>(kKiB)) {
        std::snprintf(buf, sizeof(buf), "%.1f KiB", static_cast<double>(bytes) / kKiB);
    } else {
        std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
    }
    return buf;
}

} // namespace sandyr6
