#include "core/memory_budget.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <unistd.h>

namespace sandyr6 {

MemoryBudget& MemoryBudget::instance() {
    static MemoryBudget inst;
    return inst;
}

void MemoryBudget::configure_for_android_ram() {
    SystemMemSnapshot sys = query_system_memory();
    if (sys.total_ram_bytes > 0) {
        // Use up to 35% of physical LPDDR4X RAM (e.g. ~2.8 GiB on 8 GB, ~4.2 GiB on 12 GB V60 Lite 5G)
        uint64_t dynamic_cap = std::clamp<uint64_t>(
            (sys.total_ram_bytes * 35ULL) / 100ULL,
            1024ULL * 1024 * 1024,
            4608ULL * 1024 * 1024);
        app_ceiling_.store(dynamic_cap);
        undo_ceiling_.store(dynamic_cap / 5ULL);
    }
}

bool MemoryBudget::can_allocate(uint64_t additional_bytes) const {
    if (total_tracked_bytes() + additional_bytes > app_ceiling_.load()) {
        return false;
    }
    SystemMemSnapshot sys = query_system_memory();
    constexpr uint64_t kAndroidSafetyReserve = 640ULL * 1024 * 1024;
    if (sys.available_ram_bytes > 0 && additional_bytes + kAndroidSafetyReserve > sys.available_ram_bytes) {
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
                uint64_t kb = 0;
                std::sscanf(line.c_str(), "MemTotal: %llu kB", reinterpret_cast<unsigned long long*>(&kb));
                snap.total_ram_bytes = kb * 1024ULL;
            } else if (line.rfind("MemAvailable:", 0) == 0) {
                uint64_t kb = 0;
                std::sscanf(line.c_str(), "MemAvailable: %llu kB", reinterpret_cast<unsigned long long*>(&kb));
                snap.available_ram_bytes = kb * 1024ULL;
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
