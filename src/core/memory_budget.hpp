#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

namespace sandyr6 {

// Dynamic snapshot of host RAM (DDR3/DDR4/etc.) read from /proc/meminfo & /proc/self/statm.
struct SystemMemSnapshot {
    uint64_t total_ram_bytes = 0;
    uint64_t available_ram_bytes = 0;
    uint64_t process_rss_bytes = 0;
};

// Dynamic host RAM + discrete GPU VRAM memory budget tracker.
// Automatically scales ceilings to the host machine (e.g. 8 GiB DDR4 UX310UQ or 10 GiB DDR3 T420)
// and tracks discrete VRAM separately (e.g. NVIDIA GeForce 940MX 2 GiB DDR3).
class MemoryBudget {
public:
    static constexpr uint64_t kFallbackSystemRamBytes = 8ULL * 1024 * 1024 * 1024;
    static constexpr uint64_t kMinAppCeilingBytes     = 2ULL * 1024 * 1024 * 1024;
    static constexpr uint64_t kMaxAppCeilingBytes     = 32ULL * 1024 * 1024 * 1024;
    static constexpr uint64_t kMinUndoCeilingBytes    = 512ULL * 1024 * 1024;
    static constexpr uint64_t kMaxUndoCeilingBytes    = 4ULL * 1024 * 1024 * 1024;

    static MemoryBudget& instance();

    // Recompute default app/undo ceilings from live host RAM
    void refresh_host_defaults();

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

    // Discrete GPU VRAM budget (e.g. 940MX DDR3 VRAM, capped at 75% safe working set)
    void set_vram_budget_bytes(uint64_t total_vram_bytes);
    uint64_t vram_budget_bytes() const { return vram_budget_.load(); }
    void set_vram_used_bytes(uint64_t bytes) { vram_used_.store(bytes); }
    uint64_t vram_used_bytes() const { return vram_used_.load(); }
    bool can_allocate_vram(uint64_t additional_bytes) const;

    // Check if allocating `additional_bytes` stays within host RAM budget + OS safety reserve
    bool can_allocate(uint64_t additional_bytes) const;

    static SystemMemSnapshot query_system_memory();
    static std::string format_bytes(uint64_t bytes);

private:
    MemoryBudget();

    std::atomic<uint64_t> app_ceiling_{5ULL * 1024 * 1024 * 1024};
    std::atomic<uint64_t> undo_ceiling_{1024ULL * 1024 * 1024};
    std::atomic<uint64_t> mesh_bytes_{0};
    std::atomic<uint64_t> gpu_bytes_{0};
    std::atomic<uint64_t> undo_bytes_{0};
    std::atomic<uint64_t> vram_budget_{0};
    std::atomic<uint64_t> vram_used_{0};
};

} // namespace sandyr6
