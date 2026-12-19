#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

namespace sandyr6 {

// Tracks memory usage explicitly against the 10 GB DDR3 system RAM budget
// (leaving safe headroom for Manjaro Linux, Wayfire, and Intel HD 3000 unified VRAM).
struct SystemMemSnapshot {
    uint64_t total_ram_bytes = 10ULL * 1024 * 1024 * 1024;
    uint64_t available_ram_bytes = 0;
    uint64_t process_rss_bytes = 0;
};

class MemoryBudget {
public:
    // Default working ceiling: 6.5 GiB out of 10 GB DDR3 (reserves ~3.5 GiB for OS + Wayfire + HD 3000 shared VRAM)
    static constexpr uint64_t kDefaultSystemBudgetBytes = 10ULL * 1024 * 1024 * 1024;
    static constexpr uint64_t kDefaultAppCeilingBytes   = 6656ULL * 1024 * 1024; // 6.5 GiB
    static constexpr uint64_t kDefaultUndoCeilingBytes  = 1536ULL * 1024 * 1024; // 1.5 GiB

    static MemoryBudget& instance();

    void set_app_ceiling_bytes(uint64_t bytes) { app_ceiling_.store(bytes); }
    uint64_t app_ceiling_bytes() const { return app_ceiling_.load(); }

    void set_undo_ceiling_bytes(uint64_t bytes) { undo_ceiling_.store(bytes); }
    uint64_t undo_ceiling_bytes() const { return undo_ceiling_.load(); }

    void set_mesh_bytes(uint64_t bytes) { mesh_bytes_.store(bytes); }
    void set_gpu_bytes(uint64_t bytes)  { gpu_bytes_.store(bytes); }
    void set_undo_bytes(uint64_t bytes) { undo_bytes_.store(bytes); }

    uint64_t mesh_bytes() const { return mesh_bytes_.load(); }
    uint64_t gpu_bytes() const  { return gpu_bytes_.load(); }
    uint64_t undo_bytes() const { return undo_bytes_.load(); }
    uint64_t total_tracked_bytes() const {
        return mesh_bytes_.load() + gpu_bytes_.load() + undo_bytes_.load();
    }

    // Check if allocating `additional_bytes` stays within our DDR3 RAM budget
    bool can_allocate(uint64_t additional_bytes) const;

    // Reads real Linux /proc/meminfo & /proc/self/statm
    static SystemMemSnapshot query_system_memory();

    static std::string format_bytes(uint64_t bytes);

private:
    MemoryBudget() = default;

    std::atomic<uint64_t> app_ceiling_{kDefaultAppCeilingBytes};
    std::atomic<uint64_t> undo_ceiling_{kDefaultUndoCeilingBytes};
    std::atomic<uint64_t> mesh_bytes_{0};
    std::atomic<uint64_t> gpu_bytes_{0};
    std::atomic<uint64_t> undo_bytes_{0};
};

} // namespace sandyr6
