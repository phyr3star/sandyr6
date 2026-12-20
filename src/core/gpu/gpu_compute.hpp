#pragma once

#include "core/avx_math.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace sandyr6 {

struct GpuDeviceInfo {
    bool available = false;
    bool is_discrete = false;
    std::string name = "None (CPU Only)";
    uint64_t vram_bytes = 0;
    uint32_t max_workgroup_size = 0;
};

// Optional Vulkan Compute offload engine (targets discrete GPUs like NVIDIA 940MX DDR3).
// Dynamically loads libvulkan.so.1 so legacy CPUs/systems without Vulkan drivers still run.
// Automatically enforces a PCIe breakeven threshold so small batches stay on CPU AVX2 + DDR4.
class GpuComputeEngine {
public:
    // Default PCIe breakeven threshold: below 16,384 vertices, CPU AVX2 + DDR4 is faster
    // than PCIe upload + compute + readback on a discrete DDR3 mobile GPU (e.g. 940MX).
    static constexpr std::size_t kDefaultMinOffloadCount = 16384;

    static GpuComputeEngine& instance();

    // Probe Vulkan via dlopen and initialize compute pipelines (idempotent, thread-safe).
    bool init();
    void shutdown();

    bool is_available() const noexcept;
    bool is_enabled() const noexcept;
    void set_enabled(bool enabled) noexcept;

    std::size_t min_offload_count() const noexcept;
    void set_min_offload_count(std::size_t count) noexcept;

    GpuDeviceInfo device_info() const;

    // Offloaded kernels: return true if executed on GPU, false to fall back to CPU ISA.
    bool transform_points_copy(const float* sx, const float* sy, const float* sz,
                               float* dx, float* dy, float* dz,
                               std::size_t count, const Mat4& mat);

    bool offset_along_normals(float* x, float* y, float* z,
                              const float* nx, const float* ny, const float* nz,
                              std::size_t count, float distance);

private:
    GpuComputeEngine() = default;
    ~GpuComputeEngine();
    GpuComputeEngine(const GpuComputeEngine&) = delete;
    GpuComputeEngine& operator=(const GpuComputeEngine&) = delete;
};

} // namespace sandyr6
