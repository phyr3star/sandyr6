#pragma once

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include "core/gpu/gpu_compute.hpp"

#include <cstdint>
#include <mutex>

namespace sandyr6::gpu_vk {

struct VkFuncs {
    PFN_vkGetInstanceProcAddr             getInstanceProcAddr = nullptr;
    PFN_vkCreateInstance                  createInstance = nullptr;
    PFN_vkDestroyInstance                 destroyInstance = nullptr;
    PFN_vkEnumeratePhysicalDevices        enumeratePhysicalDevices = nullptr;
    PFN_vkGetPhysicalDeviceProperties     getPhysicalDeviceProperties = nullptr;
    PFN_vkGetPhysicalDeviceMemoryProperties getPhysicalDeviceMemoryProperties = nullptr;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties getPhysicalDeviceQueueFamilyProperties = nullptr;
    PFN_vkCreateDevice                    createDevice = nullptr;
    PFN_vkDestroyDevice                   destroyDevice = nullptr;
    PFN_vkGetDeviceQueue                  getDeviceQueue = nullptr;
    PFN_vkCreateShaderModule              createShaderModule = nullptr;
    PFN_vkDestroyShaderModule             destroyShaderModule = nullptr;
    PFN_vkCreateDescriptorSetLayout       createDescriptorSetLayout = nullptr;
    PFN_vkDestroyDescriptorSetLayout      destroyDescriptorSetLayout = nullptr;
    PFN_vkCreatePipelineLayout            createPipelineLayout = nullptr;
    PFN_vkDestroyPipelineLayout           destroyPipelineLayout = nullptr;
    PFN_vkCreateComputePipelines          createComputePipelines = nullptr;
    PFN_vkDestroyPipeline                 destroyPipeline = nullptr;
    PFN_vkCreateDescriptorPool            createDescriptorPool = nullptr;
    PFN_vkDestroyDescriptorPool           destroyDescriptorPool = nullptr;
    PFN_vkAllocateDescriptorSets          allocateDescriptorSets = nullptr;
    PFN_vkUpdateDescriptorSets            updateDescriptorSets = nullptr;
    PFN_vkCreateCommandPool               createCommandPool = nullptr;
    PFN_vkDestroyCommandPool              destroyCommandPool = nullptr;
    PFN_vkAllocateCommandBuffers          allocateCommandBuffers = nullptr;
    PFN_vkResetCommandBuffer              resetCommandBuffer = nullptr;
    PFN_vkBeginCommandBuffer              beginCommandBuffer = nullptr;
    PFN_vkEndCommandBuffer                endCommandBuffer = nullptr;
    PFN_vkCmdBindPipeline                 cmdBindPipeline = nullptr;
    PFN_vkCmdBindDescriptorSets           cmdBindDescriptorSets = nullptr;
    PFN_vkCmdPushConstants                cmdPushConstants = nullptr;
    PFN_vkCmdDispatch                     cmdDispatch = nullptr;
    PFN_vkCreateBuffer                    createBuffer = nullptr;
    PFN_vkDestroyBuffer                   destroyBuffer = nullptr;
    PFN_vkGetBufferMemoryRequirements     getBufferMemoryRequirements = nullptr;
    PFN_vkAllocateMemory                  allocateMemory = nullptr;
    PFN_vkFreeMemory                      freeMemory = nullptr;
    PFN_vkBindBufferMemory                bindBufferMemory = nullptr;
    PFN_vkMapMemory                       mapMemory = nullptr;
    PFN_vkUnmapMemory                     unmapMemory = nullptr;
    PFN_vkCreateFence                     createFence = nullptr;
    PFN_vkDestroyFence                    destroyFence = nullptr;
    PFN_vkResetFences                     resetFences = nullptr;
    PFN_vkWaitForFences                   waitForFences = nullptr;
    PFN_vkQueueSubmit                     queueSubmit = nullptr;
};

struct VkBufferObj {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceSize size = 0;
};

struct VkPipelineObj {
    VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet dset = VK_NULL_HANDLE;
};

struct VkContext {
    std::mutex mtx;
    void* lib = nullptr;
    VkFuncs fn{};
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t queue_family = 0;
    VkPhysicalDeviceMemoryProperties mem_props{};
    VkCommandPool cmd_pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd_buf = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;

    VkPipelineObj pipe_xform{};
    VkPipelineObj pipe_offset{};

    GpuDeviceInfo info{};
    bool initialized = false;
    bool attempted = false;
    bool enabled = true;
    std::size_t min_offload = GpuComputeEngine::kDefaultMinOffloadCount;

    bool init_locked();
    void destroy_locked();
    uint32_t find_mem_type(uint32_t type_bits, VkMemoryPropertyFlags props) const;
    bool create_buffer(VkDeviceSize bytes, VkBufferObj& out) const;
    void destroy_buffer(VkBufferObj& b) const;
    bool create_pipeline(const uint32_t* spv, std::size_t spv_bytes,
                         uint32_t num_buffers, uint32_t push_bytes,
                         VkPipelineObj& out) const;
    void destroy_pipeline(VkPipelineObj& p) const;
};

VkContext& vk_ctx();

} // namespace sandyr6::gpu_vk
