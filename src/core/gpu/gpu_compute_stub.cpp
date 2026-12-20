#include "core/gpu/gpu_compute.hpp"

namespace sandyr6 {

GpuComputeEngine& GpuComputeEngine::instance() {
    static GpuComputeEngine eng;
    return eng;
}

GpuComputeEngine::~GpuComputeEngine() = default;
bool GpuComputeEngine::init() { return false; }
void GpuComputeEngine::shutdown() {}
bool GpuComputeEngine::is_available() const noexcept { return false; }
bool GpuComputeEngine::is_enabled() const noexcept { return false; }
void GpuComputeEngine::set_enabled(bool) noexcept {}
std::size_t GpuComputeEngine::min_offload_count() const noexcept { return kDefaultMinOffloadCount; }
void GpuComputeEngine::set_min_offload_count(std::size_t) noexcept {}
GpuDeviceInfo GpuComputeEngine::device_info() const { return {}; }

bool GpuComputeEngine::transform_points_copy(
    const float*, const float*, const float*, float*, float*, float*, std::size_t, const Mat4&) {
    return false;
}

bool GpuComputeEngine::offset_along_normals(
    float*, float*, float*, const float*, const float*, const float*, std::size_t, float) {
    return false;
}

} // namespace sandyr6
