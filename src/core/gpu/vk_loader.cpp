#include "core/gpu/vk_context.hpp"
#include "core/memory_budget.hpp"
#include "spv_offset_normals.hpp"
#include "spv_transform_points.hpp"

#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <vector>

namespace sandyr6::gpu_vk {

VkContext& vk_ctx() {
    static VkContext ctx;
    return ctx;
}

namespace {

#define L(s, f) if (!(fn.f = reinterpret_cast<decltype(fn.f)>(fn.getInstanceProcAddr(inst, "vk" s)))) return false

bool load_all_fns(VkFuncs& fn, VkInstance inst) {
    L("DestroyInstance", destroyInstance);
    L("EnumeratePhysicalDevices", enumeratePhysicalDevices);
    L("GetPhysicalDeviceProperties", getPhysicalDeviceProperties);
    L("GetPhysicalDeviceMemoryProperties", getPhysicalDeviceMemoryProperties);
    L("GetPhysicalDeviceQueueFamilyProperties", getPhysicalDeviceQueueFamilyProperties);
    L("CreateDevice", createDevice);
    L("DestroyDevice", destroyDevice);
    L("GetDeviceQueue", getDeviceQueue);
    L("CreateShaderModule", createShaderModule);
    L("DestroyShaderModule", destroyShaderModule);
    L("CreateDescriptorSetLayout", createDescriptorSetLayout);
    L("DestroyDescriptorSetLayout", destroyDescriptorSetLayout);
    L("CreatePipelineLayout", createPipelineLayout);
    L("DestroyPipelineLayout", destroyPipelineLayout);
    L("CreateComputePipelines", createComputePipelines);
    L("DestroyPipeline", destroyPipeline);
    L("CreateDescriptorPool", createDescriptorPool);
    L("DestroyDescriptorPool", destroyDescriptorPool);
    L("AllocateDescriptorSets", allocateDescriptorSets);
    L("UpdateDescriptorSets", updateDescriptorSets);
    L("CreateCommandPool", createCommandPool);
    L("DestroyCommandPool", destroyCommandPool);
    L("AllocateCommandBuffers", allocateCommandBuffers);
    L("ResetCommandBuffer", resetCommandBuffer);
    L("BeginCommandBuffer", beginCommandBuffer);
    L("EndCommandBuffer", endCommandBuffer);
    L("CmdBindPipeline", cmdBindPipeline);
    L("CmdBindDescriptorSets", cmdBindDescriptorSets);
    L("CmdPushConstants", cmdPushConstants);
    L("CmdDispatch", cmdDispatch);
    L("CreateBuffer", createBuffer);
    L("DestroyBuffer", destroyBuffer);
    L("GetBufferMemoryRequirements", getBufferMemoryRequirements);
    L("AllocateMemory", allocateMemory);
    L("FreeMemory", freeMemory);
    L("BindBufferMemory", bindBufferMemory);
    L("MapMemory", mapMemory);
    L("UnmapMemory", unmapMemory);
    L("CreateFence", createFence);
    L("DestroyFence", destroyFence);
    L("ResetFences", resetFences);
    L("WaitForFences", waitForFences);
    L("QueueSubmit", queueSubmit);
    return true;
}
#undef L

int score_device(VkPhysicalDeviceType type) {
    if (type == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) return 100;
    if (type == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) return 50;
    return 10;
}

} // namespace

bool VkContext::init_locked() {
    if (attempted) return initialized;
    attempted = true;

    if (const char* dis = std::getenv("SANDYR6_DISABLE_GPU"))
        if (std::strcmp(dis, "1") == 0) { enabled = false; return false; }
    if (const char* ms = std::getenv("SANDYR6_GPU_MIN_ITEMS"))
        if (long v = std::atol(ms); v > 0) min_offload = static_cast<std::size_t>(v);

    lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return false;
    fn.getInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(lib, "vkGetInstanceProcAddr"));
    if (!fn.getInstanceProcAddr) { destroy_locked(); return false; }
    fn.createInstance = reinterpret_cast<PFN_vkCreateInstance>(fn.getInstanceProcAddr(VK_NULL_HANDLE, "vkCreateInstance"));
    if (!fn.createInstance) { destroy_locked(); return false; }

    VkApplicationInfo app{}; app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "SandyR6"; app.apiVersion = VK_API_VERSION_1_0;
    VkInstanceCreateInfo ici{}; ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pApplicationInfo = &app;
    if (fn.createInstance(&ici, nullptr, &instance) != VK_SUCCESS || !load_all_fns(fn, instance)) {
        destroy_locked(); return false;
    }

    uint32_t dev_count = 0;
    if (fn.enumeratePhysicalDevices(instance, &dev_count, nullptr) != VK_SUCCESS || dev_count == 0) {
        destroy_locked(); return false;
    }
    std::vector<VkPhysicalDevice> devs(dev_count);
    fn.enumeratePhysicalDevices(instance, &dev_count, devs.data());

    int best_score = -1;
    VkPhysicalDeviceProperties best_props{};
    for (VkPhysicalDevice d : devs) {
        VkPhysicalDeviceProperties props{};
        fn.getPhysicalDeviceProperties(d, &props);
        uint32_t qc = 0;
        fn.getPhysicalDeviceQueueFamilyProperties(d, &qc, nullptr);
        std::vector<VkQueueFamilyProperties> qp(qc);
        fn.getPhysicalDeviceQueueFamilyProperties(d, &qc, qp.data());
        uint32_t found_q = UINT32_MAX;
        for (uint32_t qi = 0; qi < qc; ++qi)
            if (qp[qi].queueFlags & VK_QUEUE_COMPUTE_BIT) { found_q = qi; break; }
        if (found_q != UINT32_MAX && score_device(props.deviceType) > best_score) {
            best_score = score_device(props.deviceType);
            phys = d; queue_family = found_q; best_props = props;
        }
    }
    if (phys == VK_NULL_HANDLE) { destroy_locked(); return false; }

    fn.getPhysicalDeviceMemoryProperties(phys, &mem_props);
    uint64_t vram = 0;
    for (uint32_t i = 0; i < mem_props.memoryHeapCount; ++i)
        if (mem_props.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
            vram += mem_props.memoryHeaps[i].size;

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci{}; qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = queue_family; qci.queueCount = 1; qci.pQueuePriorities = &prio;
    VkDeviceCreateInfo dci{}; dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = 1; dci.pQueueCreateInfos = &qci;
    if (fn.createDevice(phys, &dci, nullptr, &device) != VK_SUCCESS) { destroy_locked(); return false; }
    fn.getDeviceQueue(device, queue_family, 0, &queue);

    VkCommandPoolCreateInfo cpci{}; cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; cpci.queueFamilyIndex = queue_family;
    if (fn.createCommandPool(device, &cpci, nullptr, &cmd_pool) != VK_SUCCESS) { destroy_locked(); return false; }

    VkCommandBufferAllocateInfo cbai{}; cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbai.commandPool = cmd_pool; cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; cbai.commandBufferCount = 1;
    if (fn.allocateCommandBuffers(device, &cbai, &cmd_buf) != VK_SUCCESS) { destroy_locked(); return false; }

    VkFenceCreateInfo fci{}; fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    if (fn.createFence(device, &fci, nullptr, &fence) != VK_SUCCESS) { destroy_locked(); return false; }

    if (!create_pipeline(gpu_spv::transform_points_spv, gpu_spv::transform_points_spv_size, 6, 52, pipe_xform) ||
        !create_pipeline(gpu_spv::offset_normals_spv, gpu_spv::offset_normals_spv_size, 6, 8, pipe_offset)) {
        destroy_locked(); return false;
    }

    info = {true, best_props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU,
            best_props.deviceName, vram, best_props.limits.maxComputeWorkGroupSize[0]};
    MemoryBudget::instance().set_vram_budget_bytes(vram);
    initialized = true;
    return true;
}

void VkContext::destroy_locked() {
    if (device) {
        destroy_pipeline(pipe_offset);
        destroy_pipeline(pipe_xform);
        if (fence) fn.destroyFence(device, fence, nullptr);
        if (cmd_pool) fn.destroyCommandPool(device, cmd_pool, nullptr);
        fn.destroyDevice(device, nullptr);
    }
    if (instance && fn.destroyInstance) fn.destroyInstance(instance, nullptr);
    // Keep libvulkan.so.1 mapped for process lifetime (NVIDIA ICD registers atexit/TLS hooks)
    instance = VK_NULL_HANDLE; phys = VK_NULL_HANDLE; device = VK_NULL_HANDLE;
    queue = VK_NULL_HANDLE; cmd_pool = VK_NULL_HANDLE; cmd_buf = VK_NULL_HANDLE;
    fence = VK_NULL_HANDLE; initialized = false; info = {};
}

} // namespace sandyr6::gpu_vk
