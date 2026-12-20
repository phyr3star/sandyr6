#include "core/gpu/vk_context.hpp"

#include <vector>

namespace sandyr6::gpu_vk {

uint32_t VkContext::find_mem_type(uint32_t type_bits, VkMemoryPropertyFlags props) const {
    for (uint32_t i = 0; i < mem_props.memoryTypeCount; ++i) {
        if ((type_bits & (1u << i)) && (mem_props.memoryTypes[i].propertyFlags & props) == props) {
            return i;
        }
    }
    return UINT32_MAX;
}

bool VkContext::create_buffer(VkDeviceSize bytes, VkBufferObj& out) const {
    VkBufferCreateInfo bci{}; bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = bytes;
    bci.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (fn.createBuffer(device, &bci, nullptr, &out.buffer) != VK_SUCCESS) return false;

    VkMemoryRequirements req{};
    fn.getBufferMemoryRequirements(device, out.buffer, &req);
    uint32_t mt = find_mem_type(req.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (mt == UINT32_MAX) { destroy_buffer(out); return false; }

    VkMemoryAllocateInfo mai{}; mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = mt;
    if (fn.allocateMemory(device, &mai, nullptr, &out.memory) != VK_SUCCESS ||
        fn.bindBufferMemory(device, out.buffer, out.memory, 0) != VK_SUCCESS) {
        destroy_buffer(out);
        return false;
    }
    out.size = bytes;
    return true;
}

void VkContext::destroy_buffer(VkBufferObj& b) const {
    if (b.buffer) fn.destroyBuffer(device, b.buffer, nullptr);
    if (b.memory) fn.freeMemory(device, b.memory, nullptr);
    b = {};
}

bool VkContext::create_pipeline(const uint32_t* spv, std::size_t spv_bytes,
                                uint32_t num_buffers, uint32_t push_bytes,
                                VkPipelineObj& out) const
{
    std::vector<VkDescriptorSetLayoutBinding> bindings(num_buffers);
    for (uint32_t i = 0; i < num_buffers; ++i) {
        bindings[i].binding = i;
        bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[i].descriptorCount = 1;
        bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    VkDescriptorSetLayoutCreateInfo dsl_ci{}; dsl_ci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dsl_ci.bindingCount = num_buffers;
    dsl_ci.pBindings = bindings.data();
    if (fn.createDescriptorSetLayout(device, &dsl_ci, nullptr, &out.dsl) != VK_SUCCESS) return false;

    VkPushConstantRange pcr{VK_SHADER_STAGE_COMPUTE_BIT, 0, push_bytes};
    VkPipelineLayoutCreateInfo pl_ci{}; pl_ci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pl_ci.setLayoutCount = 1;
    pl_ci.pSetLayouts = &out.dsl;
    pl_ci.pushConstantRangeCount = 1;
    pl_ci.pPushConstantRanges = &pcr;
    if (fn.createPipelineLayout(device, &pl_ci, nullptr, &out.layout) != VK_SUCCESS) return false;

    VkShaderModuleCreateInfo sm_ci{}; sm_ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    sm_ci.codeSize = spv_bytes;
    sm_ci.pCode = spv;
    VkShaderModule mod = VK_NULL_HANDLE;
    if (fn.createShaderModule(device, &sm_ci, nullptr, &mod) != VK_SUCCESS) return false;

    VkComputePipelineCreateInfo cp_ci{}; cp_ci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    cp_ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cp_ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cp_ci.stage.module = mod;
    cp_ci.stage.pName = "main";
    cp_ci.layout = out.layout;
    VkResult res = fn.createComputePipelines(device, VK_NULL_HANDLE, 1, &cp_ci, nullptr, &out.pipeline);
    fn.destroyShaderModule(device, mod, nullptr);
    if (res != VK_SUCCESS) return false;

    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, num_buffers};
    VkDescriptorPoolCreateInfo dp_ci{}; dp_ci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dp_ci.maxSets = 1;
    dp_ci.poolSizeCount = 1;
    dp_ci.pPoolSizes = &ps;
    if (fn.createDescriptorPool(device, &dp_ci, nullptr, &out.pool) != VK_SUCCESS) return false;

    VkDescriptorSetAllocateInfo ds_ai{}; ds_ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ds_ai.descriptorPool = out.pool;
    ds_ai.descriptorSetCount = 1;
    ds_ai.pSetLayouts = &out.dsl;
    return fn.allocateDescriptorSets(device, &ds_ai, &out.dset) == VK_SUCCESS;
}

void VkContext::destroy_pipeline(VkPipelineObj& p) const {
    if (p.pool) fn.destroyDescriptorPool(device, p.pool, nullptr);
    if (p.pipeline) fn.destroyPipeline(device, p.pipeline, nullptr);
    if (p.layout) fn.destroyPipelineLayout(device, p.layout, nullptr);
    if (p.dsl) fn.destroyDescriptorSetLayout(device, p.dsl, nullptr);
    p = {};
}

} // namespace sandyr6::gpu_vk
