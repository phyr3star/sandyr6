#include "core/gpu/gpu_compute.hpp"
#include "core/gpu/vk_context.hpp"
#include "core/memory_budget.hpp"

#include <array>
#include <cstring>

namespace sandyr6 {

using namespace gpu_vk;

namespace {

bool dispatch_6buf(VkContext& ctx, const VkPipelineObj& pipe,
                   const std::array<VkBufferObj, 6>& bufs,
                   const void* push_data, uint32_t push_size, uint32_t count)
{
    std::array<VkDescriptorBufferInfo, 6> infos{};
    std::array<VkWriteDescriptorSet, 6> writes{};
    for (uint32_t i = 0; i < 6; ++i) {
        infos[i] = {bufs[i].buffer, 0, bufs[i].size};
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = pipe.dset;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[i].pBufferInfo = &infos[i];
    }
    ctx.fn.updateDescriptorSets(ctx.device, 6, writes.data(), 0, nullptr);

    if (ctx.fn.resetCommandBuffer(ctx.cmd_buf, 0) != VK_SUCCESS) return false;
    VkCommandBufferBeginInfo bi{}; bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (ctx.fn.beginCommandBuffer(ctx.cmd_buf, &bi) != VK_SUCCESS) return false;

    ctx.fn.cmdBindPipeline(ctx.cmd_buf, VK_PIPELINE_BIND_POINT_COMPUTE, pipe.pipeline);
    ctx.fn.cmdBindDescriptorSets(ctx.cmd_buf, VK_PIPELINE_BIND_POINT_COMPUTE,
                                 pipe.layout, 0, 1, &pipe.dset, 0, nullptr);
    ctx.fn.cmdPushConstants(ctx.cmd_buf, pipe.layout, VK_SHADER_STAGE_COMPUTE_BIT,
                            0, push_size, push_data);
    const uint32_t groups = (count + 255u) / 256u;
    ctx.fn.cmdDispatch(ctx.cmd_buf, groups, 1, 1);

    if (ctx.fn.endCommandBuffer(ctx.cmd_buf) != VK_SUCCESS) return false;
    if (ctx.fn.resetFences(ctx.device, 1, &ctx.fence) != VK_SUCCESS) return false;

    VkSubmitInfo si{}; si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &ctx.cmd_buf;
    if (ctx.fn.queueSubmit(ctx.queue, 1, &si, ctx.fence) != VK_SUCCESS) return false;
    return ctx.fn.waitForFences(ctx.device, 1, &ctx.fence, VK_TRUE, 5000000000ULL) == VK_SUCCESS;
}

bool upload_buf(const VkContext& ctx, const VkBufferObj& b, const float* src, std::size_t bytes) {
    void* ptr = nullptr;
    if (ctx.fn.mapMemory(ctx.device, b.memory, 0, bytes, 0, &ptr) != VK_SUCCESS) return false;
    std::memcpy(ptr, src, bytes);
    ctx.fn.unmapMemory(ctx.device, b.memory);
    return true;
}

bool download_buf(const VkContext& ctx, const VkBufferObj& b, float* dst, std::size_t bytes) {
    void* ptr = nullptr;
    if (ctx.fn.mapMemory(ctx.device, b.memory, 0, bytes, 0, &ptr) != VK_SUCCESS) return false;
    std::memcpy(dst, ptr, bytes);
    ctx.fn.unmapMemory(ctx.device, b.memory);
    return true;
}

} // namespace

GpuComputeEngine& GpuComputeEngine::instance() {
    (void)vk_ctx(); // Ensure VkContext is constructed first and destroyed after GpuComputeEngine
    static GpuComputeEngine eng;
    return eng;
}

GpuComputeEngine::~GpuComputeEngine() = default; // Explicit shutdown() must run before exit() ICD teardown

bool GpuComputeEngine::init() {
    VkContext& ctx = vk_ctx();
    std::lock_guard<std::mutex> lock(ctx.mtx);
    return ctx.init_locked();
}

void GpuComputeEngine::shutdown() {
    VkContext& ctx = vk_ctx();
    std::lock_guard<std::mutex> lock(ctx.mtx);
    ctx.destroy_locked();
    ctx.attempted = false;
}

bool GpuComputeEngine::is_available() const noexcept {
    VkContext& ctx = vk_ctx();
    std::lock_guard<std::mutex> lock(ctx.mtx);
    return ctx.initialized;
}

bool GpuComputeEngine::is_enabled() const noexcept {
    VkContext& ctx = vk_ctx();
    std::lock_guard<std::mutex> lock(ctx.mtx);
    return ctx.enabled;
}

void GpuComputeEngine::set_enabled(bool enabled) noexcept {
    VkContext& ctx = vk_ctx();
    std::lock_guard<std::mutex> lock(ctx.mtx);
    ctx.enabled = enabled;
}

std::size_t GpuComputeEngine::min_offload_count() const noexcept {
    VkContext& ctx = vk_ctx();
    std::lock_guard<std::mutex> lock(ctx.mtx);
    return ctx.min_offload;
}

void GpuComputeEngine::set_min_offload_count(std::size_t count) noexcept {
    VkContext& ctx = vk_ctx();
    std::lock_guard<std::mutex> lock(ctx.mtx);
    ctx.min_offload = count;
}

GpuDeviceInfo GpuComputeEngine::device_info() const {
    VkContext& ctx = vk_ctx();
    std::lock_guard<std::mutex> lock(ctx.mtx);
    return ctx.info;
}

bool GpuComputeEngine::transform_points_copy(
    const float* sx, const float* sy, const float* sz,
    float* dx, float* dy, float* dz,
    std::size_t count, const Mat4& mat)
{
    VkContext& ctx = vk_ctx();
    std::lock_guard<std::mutex> lock(ctx.mtx);
    if (!ctx.enabled || count == 0 || count > 0x7FFFFFFFu) return false;
    if (!ctx.attempted) ctx.init_locked();
    if (!ctx.initialized || count < ctx.min_offload) return false;

    const std::size_t bytes = count * sizeof(float);
    if (!MemoryBudget::instance().can_allocate_vram(bytes * 6ULL)) return false;

    std::array<VkBufferObj, 6> bufs{};
    bool ok = true;
    for (int i = 0; i < 6 && ok; ++i) ok = ctx.create_buffer(bytes, bufs[i]);
    if (ok) {
        MemoryBudget::instance().set_vram_used_bytes(bytes * 6ULL);
        ok = upload_buf(ctx, bufs[0], sx, bytes) &&
             upload_buf(ctx, bufs[1], sy, bytes) &&
             upload_buf(ctx, bufs[2], sz, bytes);
    }
    if (ok) {
        struct Push {
            float r0[4], r1[4], r2[4];
            uint32_t cnt;
        } pc = {
            {mat.m[0], mat.m[4], mat.m[8],  mat.m[12]},
            {mat.m[1], mat.m[5], mat.m[9],  mat.m[13]},
            {mat.m[2], mat.m[6], mat.m[10], mat.m[14]},
            static_cast<uint32_t>(count)
        };
        ok = dispatch_6buf(ctx, ctx.pipe_xform, bufs, &pc, sizeof(pc), static_cast<uint32_t>(count));
    }
    if (ok) {
        ok = download_buf(ctx, bufs[3], dx, bytes) &&
             download_buf(ctx, bufs[4], dy, bytes) &&
             download_buf(ctx, bufs[5], dz, bytes);
    }
    for (auto& b : bufs) ctx.destroy_buffer(b);
    MemoryBudget::instance().set_vram_used_bytes(0);
    return ok;
}

bool GpuComputeEngine::offset_along_normals(
    float* x, float* y, float* z,
    const float* nx, const float* ny, const float* nz,
    std::size_t count, float distance)
{
    VkContext& ctx = vk_ctx();
    std::lock_guard<std::mutex> lock(ctx.mtx);
    if (!ctx.enabled || count == 0 || count > 0x7FFFFFFFu) return false;
    if (!ctx.attempted) ctx.init_locked();
    if (!ctx.initialized || count < ctx.min_offload) return false;

    const std::size_t bytes = count * sizeof(float);
    if (!MemoryBudget::instance().can_allocate_vram(bytes * 6ULL)) return false;

    std::array<VkBufferObj, 6> bufs{};
    bool ok = true;
    for (int i = 0; i < 6 && ok; ++i) ok = ctx.create_buffer(bytes, bufs[i]);
    if (ok) {
        MemoryBudget::instance().set_vram_used_bytes(bytes * 6ULL);
        ok = upload_buf(ctx, bufs[0], x,  bytes) &&
             upload_buf(ctx, bufs[1], y,  bytes) &&
             upload_buf(ctx, bufs[2], z,  bytes) &&
             upload_buf(ctx, bufs[3], nx, bytes) &&
             upload_buf(ctx, bufs[4], ny, bytes) &&
             upload_buf(ctx, bufs[5], nz, bytes);
    }
    if (ok) {
        struct Push { float dist; uint32_t cnt; } pc{distance, static_cast<uint32_t>(count)};
        ok = dispatch_6buf(ctx, ctx.pipe_offset, bufs, &pc, sizeof(pc), static_cast<uint32_t>(count));
    }
    if (ok) {
        ok = download_buf(ctx, bufs[0], x, bytes) &&
             download_buf(ctx, bufs[1], y, bytes) &&
             download_buf(ctx, bufs[2], z, bytes);
    }
    for (auto& b : bufs) ctx.destroy_buffer(b);
    MemoryBudget::instance().set_vram_used_bytes(0);
    return ok;
}

} // namespace sandyr6
