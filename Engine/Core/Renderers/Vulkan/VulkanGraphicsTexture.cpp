#include "pch.h"
#if defined(ENGINE_VULKAN_ENABLED)
#include "Core/Renderers/Vulkan/VulkanGraphicsTexture.h"
#include "Core/Model/Settings/GraphicsQualitySettings.h"
#include "Core/Renderers/Vulkan/VulkanGraphicsBuffer.h"
#include "Core/Renderers/Vulkan/VulkanQueueMutex.h"
#include "Core/Rendering/Textures/MaterialCachePolicy.h"


namespace Engine::Renderers
{
namespace
{
VkFormat VulkanTextureFormat(Engine::Graphics::GraphicsTextureFormat format, bool srgb)
{
    using Engine::Graphics::GraphicsTextureFormat;
    switch (format)
    {
    case GraphicsTextureFormat::Rgba32Float: return VK_FORMAT_R32G32B32A32_SFLOAT;
    case GraphicsTextureFormat::Bc1: return srgb ? VK_FORMAT_BC1_RGBA_SRGB_BLOCK : VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
    case GraphicsTextureFormat::Bc4: return VK_FORMAT_BC4_UNORM_BLOCK;
    case GraphicsTextureFormat::Bc5: return VK_FORMAT_BC5_UNORM_BLOCK;
    case GraphicsTextureFormat::Bc7: return srgb ? VK_FORMAT_BC7_SRGB_BLOCK : VK_FORMAT_BC7_UNORM_BLOCK;
    default: return srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
    }
}
}

bool VulkanTextureSystem::SupportsBlockCompression() const
{
    VkPhysicalDeviceFeatures features{};
    vkGetPhysicalDeviceFeatures(m_physicalDevice, &features);
    return features.textureCompressionBC != VK_FALSE;
}

size_t VulkanTextureSystem::TextureKeyHash::operator()(const TextureKey& key) const
{
    size_t hash = 0;
    for (auto value : key.identities)
        hash ^= std::hash<uint64_t>{}(value) + 0x9e3779b9 + (hash << 6) + (hash >> 2);
    for (VkImageView value : key.views)
        hash ^= std::hash<VkImageView>{}(value) +
            0x9e3779b9 + (hash << 6) + (hash >> 2);
    for (VkBuffer value : key.buffers)
        hash ^= std::hash<VkBuffer>{}(value) +
            0x9e3779b9 + (hash << 6) + (hash >> 2);
    for (auto value:key.bufferIdentities)
        hash ^= std::hash<uint64_t>{}(value)+0x9e3779b9+(hash<<6)+(hash>>2);
    return hash;
}

VkDescriptorPool VulkanTextureSystem::CreateDescriptorPool(uint32_t setsPerPool)
{
    VkDescriptorPoolSize sizes[3]{
        { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 38 * setsPerPool },
        { VK_DESCRIPTOR_TYPE_SAMPLER, setsPerPool },
        { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 10 * setsPerPool }
    };
    VkDescriptorPoolCreateInfo poolInfo{
        VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    poolInfo.maxSets = setsPerPool;
    poolInfo.poolSizeCount = ARRAYSIZE(sizes);
    poolInfo.pPoolSizes = sizes;
    VkDescriptorPool pool=VK_NULL_HANDLE;
    VkCheck(vkCreateDescriptorPool(m_device,&poolInfo,nullptr,&pool),"vkCreateDescriptorPool");
    return pool;

}
thread_local VulkanTextureSystem::BoundSet VulkanTextureSystem::s_boundSet{};

bool VulkanTextureSystem::IsBound(VkCommandBuffer commands, VkDescriptorSetLayout compatibility,
    VkDescriptorSet set) const
{
    return set && compatibility && s_boundSet.set == set && s_boundSet.commands == commands &&
        s_boundSet.compatibility == compatibility &&
        s_boundSet.frameSerial == m_frameSerial.load(std::memory_order_relaxed);
}

void VulkanTextureSystem::ForgetBoundSet() { s_boundSet = {}; }

void VulkanTextureSystem::PrepareFrame(uint32_t frameSlot)
{
    m_frameSerial.fetch_add(1, std::memory_order_relaxed);
    PollUploads();
    if(m_descriptorFrames.size()<=frameSlot) m_descriptorFrames.resize(size_t(frameSlot)+1);
    m_descriptorFrame=frameSlot;
    auto& frame=m_descriptorFrames[frameSlot];
    const auto policy=Engine::Rendering::MaterialCachePolicy::Get().Effective();
    // The renderer has waited for this slot's fence, so its pools are idle.
    // A changed pool size rebuilds this slot's pools; other slots follow when
    // their turn comes.
    if(frame.setsPerPool!=policy.descriptorSetsPerPool && !frame.pools.empty())
    {
        for(auto pool:frame.pools) vkDestroyDescriptorPool(m_device,pool,nullptr);
        frame.pools.clear(); frame.sets.clear(); frame.activePool=0;
    }
    frame.setsPerPool=policy.descriptorSetsPerPool;
    if(frame.pools.empty()) frame.pools.push_back(CreateDescriptorPool(frame.setsPerPool));
    // Reset only when stale resources have filled its cache; descriptors in
    // other slots remain live.
    if(frame.sets.size()>policy.descriptorCacheLimit)
    {
        for(auto pool:frame.pools) VkCheck(vkResetDescriptorPool(m_device,pool,0),"vkResetDescriptorPool(material)");
        frame.sets.clear(); frame.activePool=0;
    }
}

VulkanTextureSystem::VulkanTextureSystem(
    VkPhysicalDevice physicalDevice,
    VkDevice device,
    VkQueue queue,
    uint32_t queueFamily)
    : m_physicalDevice(physicalDevice),
      m_device(device),
      m_queue(queue),
      m_queueFamily(queueFamily)
{
    VkDescriptorSetLayoutBinding bindings[49]{};
    for (uint32_t binding = 0; binding < 6; ++binding)
    {
        bindings[binding].binding = binding;
        bindings[binding].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        bindings[binding].descriptorCount = 1;
        bindings[binding].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    bindings[6].binding = 6;
    bindings[6].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
    bindings[6].descriptorCount = 1;
    bindings[6].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    for (uint32_t binding = 7; binding < 10; ++binding)
    {
        bindings[binding].binding = binding;
        bindings[binding].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[binding].descriptorCount = 1;
        bindings[binding].stageFlags =
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    bindings[10].binding = 10;
    bindings[10].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    bindings[10].descriptorCount = 1;
    bindings[10].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    for (uint32_t binding = 11; binding < 13; ++binding)
    {
        bindings[binding].binding = binding;
        bindings[binding].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[binding].descriptorCount = 1;
        bindings[binding].stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    }
    bindings[13].binding = 13;
    bindings[13].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    bindings[13].descriptorCount = 1;
    bindings[13].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[14].binding = 14;
    bindings[14].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    bindings[14].descriptorCount = 1;
    bindings[14].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    for (uint32_t binding = 15; binding < 17; ++binding)
    {
        bindings[binding].binding = binding;
        bindings[binding].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[binding].descriptorCount = 1;
        bindings[binding].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    bindings[17].binding = 25;
    bindings[17].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    bindings[17].descriptorCount = 1;
    bindings[17].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    for (uint32_t index = 0; index < 8; ++index)
    {
        bindings[18 + index].binding = 17 + index;
        bindings[18 + index].descriptorType =
            VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        bindings[18 + index].descriptorCount = 1;
        bindings[18 + index].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    for (uint32_t index = 0; index < 2; ++index)
    {
        bindings[26 + index].binding = 26 + index;
        bindings[26 + index].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        bindings[26 + index].descriptorCount = 1;
        bindings[26 + index].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    for (uint32_t index = 0; index < 18; ++index)
    {
        bindings[28 + index].binding = 28 + index;
        bindings[28 + index].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        bindings[28 + index].descriptorCount = 1;
        bindings[28 + index].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    bindings[46].binding = 46;
    bindings[46].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[46].descriptorCount = 1;
    bindings[46].stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    bindings[47]=bindings[46]; bindings[47].binding=47;
    // Screen-space ambient occlusion (structured slot 47, Object.hlsl).
    bindings[48]=bindings[46]; bindings[48].binding=48;
    bindings[48].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo layoutInfo{
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    layoutInfo.bindingCount = ARRAYSIZE(bindings);
    layoutInfo.pBindings = bindings;
    VkCheck(vkCreateDescriptorSetLayout(
        m_device, &layoutInfo, nullptr, &m_layout), "vkCreateDescriptorSetLayout");
    // Set 1: the per-draw buffers (morph deltas and weights, visible list, placements; structured
    // slots 10, 11, 45, 46 at bindings 11, 12, 46, 47), pushed with each draw when the device has
    // push descriptors (D1 stage 4). Set 0 keeps its bindings 11, 12, 46, 47 unused.
    VkDescriptorSetLayoutBinding drawBindings[DrawBufferCount]{};
    for (uint32_t index = 0; index < DrawBufferCount; ++index)
    {
        drawBindings[index].binding = DrawBufferBindings[index];
        drawBindings[index].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        drawBindings[index].descriptorCount = 1;
        drawBindings[index].stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    }
    VkDescriptorSetLayoutCreateInfo drawLayoutInfo{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    drawLayoutInfo.bindingCount = DrawBufferCount;
    drawLayoutInfo.pBindings = drawBindings;
    if (VulkanPushDescriptorsEnabled())
        drawLayoutInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    VkCheck(vkCreateDescriptorSetLayout(m_device, &drawLayoutInfo, nullptr, &m_drawLayout),
        "vkCreateDescriptorSetLayout(draw)");

    PrepareFrame(0);

    VkSamplerCreateInfo samplerInfo{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    {
        // Ground and wall materials are mostly viewed at grazing angles;
        // trilinear filtering alone blurs them toward the coarsest mip.
        VkPhysicalDeviceFeatures features{};
        vkGetPhysicalDeviceFeatures(m_physicalDevice, &features);
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(m_physicalDevice, &properties);
        // Level from the graphics profile (1 = trilinear only).
        const int anisotropy = std::clamp(Engine::Model::SharedGraphicsProfile().anisotropy.load(), 1, 16);
        if (features.samplerAnisotropy && anisotropy > 1)
        {
            samplerInfo.anisotropyEnable = VK_TRUE;
            samplerInfo.maxAnisotropy = std::min(static_cast<float>(anisotropy),
                properties.limits.maxSamplerAnisotropy);
        }
    }
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerInfo.maxLod = VK_LOD_CLAMP_NONE;
    VkCheck(vkCreateSampler(m_device, &samplerInfo, nullptr, &m_sampler),
        "vkCreateSampler");

    VkBufferCreateInfo dummyInfo{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    dummyInfo.size = 16;
    dummyInfo.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    dummyInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkCheck(vkCreateBuffer(m_device, &dummyInfo, nullptr, &m_dummyBuffer),
        "vkCreateBuffer(dummy storage)");
    VkMemoryRequirements dummyRequirements{};
    vkGetBufferMemoryRequirements(m_device, m_dummyBuffer, &dummyRequirements);
    VkMemoryAllocateInfo dummyAllocation{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    dummyAllocation.allocationSize = dummyRequirements.size;
    dummyAllocation.memoryTypeIndex = VulkanFindMemoryType(
        m_physicalDevice, dummyRequirements.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkCheck(vkAllocateMemory(
        m_device, &dummyAllocation, nullptr, &m_dummyBufferMemory),
        "vkAllocateMemory(dummy storage)");
    VkCheck(vkBindBufferMemory(
        m_device, m_dummyBuffer, m_dummyBufferMemory, 0),
        "vkBindBufferMemory(dummy storage)");

    const uint8_t white[] = { 255, 255, 255, 255 };
    m_white = Upload(1, 1, white, 1, Engine::Graphics::GraphicsTextureFormat::Rgba8);
    m_whiteArray = Upload(1, 1, white, 1, Engine::Graphics::GraphicsTextureFormat::Rgba8,
        true, 1, true);
}

VulkanTextureSystem::~VulkanTextureSystem()
{
    Shutdown();
}

void VulkanTextureSystem::RegisterTexture(VulkanGraphicsTexture* texture)
{
    std::lock_guard lock(m_uploadMutex);
    if (texture) m_liveTextures.insert(texture);
}

void VulkanTextureSystem::UnregisterTexture(VulkanGraphicsTexture* texture)
{
    std::lock_guard lock(m_uploadMutex);
    m_liveTextures.erase(texture);
}

void VulkanTextureSystem::Shutdown()
{
    if (!m_device) return;
    vkDeviceWaitIdle(m_device);
    PollUploads();
    std::lock_guard lock(m_uploadMutex);
    for (VulkanGraphicsTexture* texture : m_liveTextures)
        if (texture) texture->ReleaseImage(m_device);
    m_liveTextures.clear();
    VulkanDestroyImage(m_device, m_white);
    VulkanDestroyImage(m_device, m_whiteArray);
    if (m_dummyBuffer) vkDestroyBuffer(m_device, m_dummyBuffer, nullptr);
    if (m_dummyBufferMemory) vkFreeMemory(m_device, m_dummyBufferMemory, nullptr);
    if (m_sampler) vkDestroySampler(m_device, m_sampler, nullptr);
    for(auto& frame:m_descriptorFrames) for(auto pool:frame.pools) vkDestroyDescriptorPool(m_device,pool,nullptr);
    m_descriptorFrames.clear();
    if (m_layout) vkDestroyDescriptorSetLayout(m_device, m_layout, nullptr);
    if (m_drawLayout) vkDestroyDescriptorSetLayout(m_device, m_drawLayout, nullptr);
    m_drawLayout = VK_NULL_HANDLE;
    m_dummyBuffer = VK_NULL_HANDLE;
    m_dummyBufferMemory = VK_NULL_HANDLE;
    m_sampler = VK_NULL_HANDLE;
    m_layout = VK_NULL_HANDLE;
    m_device = VK_NULL_HANDLE;
}

VulkanImageResource VulkanTextureSystem::Upload(
    uint32_t width,
    uint32_t height,
    const uint8_t* pixels,
    uint32_t mipLevels,
    Engine::Graphics::GraphicsTextureFormat textureFormat,
    bool srgb,
    uint32_t layers,
    bool arrayView)
{
    PollUploads();
    if (GraphicsTextureIsBlockCompressed(textureFormat) && !SupportsBlockCompression())
        throw std::runtime_error("Device does not support BC texture compression");
    const VkDeviceSize layerSize = GraphicsTextureChainBytes(textureFormat, width, height, mipLevels);
    const VkDeviceSize size = layerSize * layers;
    uint32_t mipWidth = width, mipHeight = height;
    if (PendingUploadBytes() + size > 256ull * 1024 * 1024)
        throw std::runtime_error("Texture staging budget exhausted; retry later");
    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory stagingMemory = VK_NULL_HANDLE;
    VulkanImageResource image{};
    VkCommandPool pool = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    struct Cleanup
    {
        std::function<void()> action;
        ~Cleanup(){if(action)action();}
    } cleanup{[&] {
        if(fence) vkDestroyFence(m_device,fence,nullptr);
        if(pool) vkDestroyCommandPool(m_device,pool,nullptr);
        VulkanDestroyImage(m_device,image);
        if(staging) vkDestroyBuffer(m_device,staging,nullptr);
        if(stagingMemory) vkFreeMemory(m_device,stagingMemory,nullptr);
    }};
    VkBufferCreateInfo bufferInfo{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    bufferInfo.size = size;
    bufferInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkCheck(vkCreateBuffer(m_device, &bufferInfo, nullptr, &staging),
        "vkCreateBuffer(texture staging)");
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(m_device, staging, &requirements);
    VkMemoryAllocateInfo allocation{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    allocation.allocationSize = requirements.size;
    allocation.memoryTypeIndex = VulkanFindMemoryType(
        m_physicalDevice, requirements.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkCheck(vkAllocateMemory(m_device, &allocation, nullptr, &stagingMemory),
        "vkAllocateMemory(texture staging)");
    VkCheck(vkBindBufferMemory(m_device, staging, stagingMemory, 0),
        "vkBindBufferMemory(texture staging)");
    void* mapped = nullptr;
    VkCheck(vkMapMemory(m_device, stagingMemory, 0, size, 0, &mapped),
        "vkMapMemory(texture staging)");
    std::memcpy(mapped, pixels, static_cast<size_t>(size));
    vkUnmapMemory(m_device, stagingMemory);

    image = VulkanCreateImage(
        m_physicalDevice, m_device, width, height,
        VulkanTextureFormat(textureFormat, srgb),
        VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        VK_IMAGE_ASPECT_COLOR_BIT, mipLevels, layers, arrayView);

    VkCommandPoolCreateInfo poolInfo{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
    poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    poolInfo.queueFamilyIndex = m_queueFamily;
    VkCheck(vkCreateCommandPool(m_device, &poolInfo, nullptr, &pool),
        "vkCreateCommandPool(texture)");
    VkCommandBuffer commands = VK_NULL_HANDLE;
    VkCommandBufferAllocateInfo commandInfo{
        VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    commandInfo.commandPool = pool;
    commandInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    commandInfo.commandBufferCount = 1;
    VkCheck(vkAllocateCommandBuffers(m_device, &commandInfo, &commands),
        "vkAllocateCommandBuffers(texture)");
    VkCommandBufferBeginInfo begin{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VkCheck(vkBeginCommandBuffer(commands, &begin), "vkBeginCommandBuffer(texture)");

    VkImageMemoryBarrier toCopy{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    toCopy.srcAccessMask = 0;
    toCopy.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toCopy.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    toCopy.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toCopy.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toCopy.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toCopy.image = image.image;
    toCopy.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, mipLevels, 0, layers };
    vkCmdPipelineBarrier(
        commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &toCopy);

    // Source order is each layer's full mip chain, layer after layer.
    std::vector<VkBufferImageCopy> copies(size_t(mipLevels) * layers);
    VkDeviceSize copyOffset = 0;
    for (uint32_t layer = 0; layer < layers; ++layer)
    {
        mipWidth = width;
        mipHeight = height;
        for (uint32_t mip = 0; mip < mipLevels; ++mip)
        {
            auto& copy = copies[size_t(layer) * mipLevels + mip];
            copy.bufferOffset = copyOffset;
            copy.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, mip, layer, 1 };
            copy.imageExtent = { mipWidth, mipHeight, 1 };
            copyOffset += GraphicsTextureMipBytes(textureFormat, mipWidth, mipHeight);
            mipWidth = std::max(1u, mipWidth / 2);
            mipHeight = std::max(1u, mipHeight / 2);
        }
    }
    vkCmdCopyBufferToImage(
        commands, staging, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        static_cast<uint32_t>(copies.size()), copies.data());

    VkImageMemoryBarrier toShader = toCopy;
    toShader.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toShader.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    toShader.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toShader.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier(
        commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &toShader);
    VkCheck(vkEndCommandBuffer(commands), "vkEndCommandBuffer(texture)");
    VkSubmitInfo submit{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &commands;
    VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkCheck(vkCreateFence(m_device, &fenceInfo, nullptr, &fence), "vkCreateFence(texture)");
    {
        std::lock_guard queueLock(VulkanQueueMutex());
        VkCheck(vkQueueSubmit(m_queue, 1, &submit, fence), "vkQueueSubmit(texture)");
    }

    {
        std::lock_guard lock(m_uploadMutex);
        m_uploads.push_back({fence, pool, staging, stagingMemory, image.image, {}, size});
    }
    cleanup.action={};
    return image;
}

bool VulkanTextureSystem::UploadComplete(VkImage image) const
{
    std::lock_guard lock(m_uploadMutex);
    for (const auto& upload : m_uploads) if (upload.image == image)
        return vkGetFenceStatus(m_device, upload.fence) == VK_SUCCESS;
    return true;
}
uint64_t VulkanTextureSystem::PendingUploadBytes() const
{
    std::lock_guard lock(m_uploadMutex);
    uint64_t bytes = 0; for (const auto& upload : m_uploads) bytes += upload.bytes; return bytes;
}
void VulkanTextureSystem::PollUploads()
{
    std::lock_guard lock(m_uploadMutex);
    for (auto it = m_uploads.begin(); it != m_uploads.end();)
    {
        if (vkGetFenceStatus(m_device, it->fence) != VK_SUCCESS) { ++it; continue; }
        VulkanDestroyImage(m_device, it->retiredImage);
        vkDestroyCommandPool(m_device, it->pool, nullptr);
        vkDestroyBuffer(m_device, it->staging, nullptr);
        vkFreeMemory(m_device, it->memory, nullptr);
        vkDestroyFence(m_device, it->fence, nullptr);
        auto owner=std::move(it->owner);
        it = m_uploads.erase(it);
        owner.reset();
    }
}
void VulkanTextureSystem::ReleaseUploadedImage(VulkanImageResource& image)
{
    std::lock_guard lock(m_uploadMutex);
    for (auto& upload : m_uploads) if (upload.image == image.image)
    {
        upload.retiredImage = image; image = {}; return;
    }
    if (m_device) VulkanDestroyImage(m_device, image);
    image = {};
}
uint64_t VulkanTextureSystem::EstimateAllocationBytes(uint32_t width, uint32_t height,
    uint32_t levels, Engine::Graphics::GraphicsTextureFormat format, bool srgb) const
{
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = VK_IMAGE_TYPE_2D;
    info.extent = {width,height,1}; info.mipLevels = levels; info.arrayLayers = 1;
    info.format = VulkanTextureFormat(format, srgb);
    info.tiling = VK_IMAGE_TILING_OPTIMAL; info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    info.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    info.samples = VK_SAMPLE_COUNT_1_BIT; info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkImage image = VK_NULL_HANDLE;
    VkCheck(vkCreateImage(m_device,&info,nullptr,&image),"vkCreateImage(texture estimate)");
    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(m_device,image,&requirements);
    vkDestroyImage(m_device,image,nullptr);
    return requirements.size;
}

std::shared_ptr<VulkanGraphicsTexture> VulkanTextureSystem::CreateTexture(
    uint32_t width,
    uint32_t height,
    const uint8_t* rgbaPixels,
    uint32_t mipLevels,
    Engine::Graphics::GraphicsTextureFormat format,
    bool srgb,
    uint32_t layers,
    bool arrayView)
{
    if (!width || !height || !rgbaPixels || !mipLevels || !layers)
        return nullptr;
    auto result = std::make_shared<VulkanGraphicsTexture>(
        shared_from_this(), Upload(width, height, rgbaPixels, mipLevels, format, srgb,
            layers, arrayView));
    result->m_arrayView = arrayView;
    // Its upload record keeps the texture alive until the copy completes.
    std::lock_guard lock(m_uploadMutex);
    for (auto it = m_uploads.rbegin(); it != m_uploads.rend(); ++it)
        if (it->image == result->m_image.image) { it->owner = result; break; }
    return result;
}

std::shared_ptr<VulkanGraphicsTexture> VulkanTextureSystem::CreateDepthTexture(
    uint32_t width, uint32_t height)
{
    if (!width || !height) return nullptr;
    // Depth only (VulkanShadowDepthFormat, no colour attachment): pipelines bound in its pass
    // use their depth-only twins (VulkanGraphicsContext::SetPipeline).
    VulkanImageResource depth = VulkanCreateImage(m_physicalDevice, m_device,
        width, height, VulkanShadowDepthFormat,
        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        VK_IMAGE_ASPECT_DEPTH_BIT);
    const VkRenderPass renderPass = VulkanCreateDepthOnlyRenderPass(m_device, false);
    // The compatible resume pass keeps the depth across compute dispatches and refreshes.
    const VkRenderPass loadRenderPass = VulkanCreateDepthOnlyRenderPass(m_device, true);
    VkFramebufferCreateInfo framebufferInfo{ VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
    framebufferInfo.renderPass = renderPass;
    framebufferInfo.attachmentCount = 1;
    framebufferInfo.pAttachments = &depth.view;
    framebufferInfo.width = width;
    framebufferInfo.height = height;
    framebufferInfo.layers = 1;
    VkFramebuffer framebuffer = VK_NULL_HANDLE;
    VkCheck(vkCreateFramebuffer(m_device, &framebufferInfo, nullptr, &framebuffer),
        "vkCreateFramebuffer(shadow)");
    auto texture = std::make_shared<VulkanGraphicsTexture>(shared_from_this(), depth);
    texture->SetDepthTargetResources(VulkanImageResource{}, renderPass, loadRenderPass, framebuffer, width, height);
    return texture;
}

VkDescriptorSet VulkanTextureSystem::Bind(
    VkCommandBuffer commands,
    VkPipelineLayout pipelineLayout,
    const std::array<const VulkanGraphicsTexture*, 30>& textures,
    const std::array<const VulkanGraphicsBuffer*, 10>& buffers,
    VkDescriptorSetLayout compatibility)
{
    auto& frame=m_descriptorFrames[m_descriptorFrame];
    TextureKey key{};
    for(size_t index=0;index<textures.size();++index)
        key.identities[index]=textures[index] ? textures[index]->GetIdentity():0;
    for (size_t index = 0; index < textures.size(); ++index)
        key.views[index] =
            textures[index] ? textures[index]->GetView() : m_white.view;
    for (size_t index = 0; index < buffers.size(); ++index)
    {
        key.buffers[index] =
            buffers[index] ? buffers[index]->GetBuffer() : m_dummyBuffer;
        key.bufferIdentities[index] = buffers[index] ? buffers[index]->GetIdentity() : 0;
    }

    VkDescriptorSet set = VK_NULL_HANDLE;
    if (auto found = frame.sets.find(key); found != frame.sets.end())
        set = found->second;
    else
    {
        VkDescriptorSetAllocateInfo allocate{
            VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        allocate.descriptorPool = frame.pools[frame.activePool];
        allocate.descriptorSetCount = 1;
        allocate.pSetLayouts = &m_layout;
        VkResult allocation=vkAllocateDescriptorSets(m_device,&allocate,&set);
        if(allocation==VK_ERROR_OUT_OF_POOL_MEMORY || allocation==VK_ERROR_FRAGMENTED_POOL)
        {
            if(++frame.activePool>=frame.pools.size()) frame.pools.push_back(CreateDescriptorPool(frame.setsPerPool));
            allocate.descriptorPool=frame.pools[frame.activePool];
            allocation=vkAllocateDescriptorSets(m_device,&allocate,&set);
        }
        VkCheck(allocation,"vkAllocateDescriptorSets(material)");

        VkDescriptorImageInfo images[38]{};
        VkWriteDescriptorSet writes[49]{};
        for (uint32_t index = 0; index < 6; ++index)
        {
            images[index].imageView =
                textures[index] ? textures[index]->GetView() : m_white.view;
            images[index].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            writes[index] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
            writes[index].dstSet = set;
            writes[index].dstBinding = index;
            writes[index].descriptorCount = 1;
            writes[index].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            writes[index].pImageInfo = &images[index];
        }
        images[6].imageView = textures[6] ? textures[6]->GetView() : m_white.view;
        images[6].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        writes[10] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        writes[10].dstSet = set;
        writes[10].dstBinding = 10;
        writes[10].descriptorCount = 1;
        writes[10].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        writes[10].pImageInfo = &images[6];
        images[7].imageView = textures[7] ? textures[7]->GetView() : m_white.view;
        images[7].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        writes[13] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        writes[13].dstSet = set;
        writes[13].dstBinding = 13;
        writes[13].descriptorCount = 1;
        writes[13].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        writes[13].pImageInfo = &images[7];
        images[8].imageView = textures[8] ? textures[8]->GetView() : m_white.view;
        images[8].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        writes[14] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        writes[14].dstSet = set;
        writes[14].dstBinding = 14;
        writes[14].descriptorCount = 1;
        writes[14].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        writes[14].pImageInfo = &images[8];
        images[9].imageView = textures[9] ? textures[9]->GetView() : m_white.view;
        images[9].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        writes[17] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        writes[17].dstSet = set;
        writes[17].dstBinding = 25;
        writes[17].descriptorCount = 1;
        writes[17].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        writes[17].pImageInfo = &images[9];
        for (uint32_t index = 0; index < 8; ++index)
        {
            const uint32_t slot = 16 + index;
            const uint32_t writeIndex = 18 + index;
            images[10 + index].imageView = textures[slot]
                ? textures[slot]->GetView() : m_white.view;
            images[10 + index].imageLayout =
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            writes[writeIndex] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
            writes[writeIndex].dstSet = set;
            writes[writeIndex].dstBinding = 17 + index;
            writes[writeIndex].descriptorCount = 1;
            writes[writeIndex].descriptorType =
                VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            writes[writeIndex].pImageInfo = &images[10 + index];
        }
        for (uint32_t index = 0; index < 2; ++index)
        {
            images[18 + index].imageView = textures[10 + index]
                ? textures[10 + index]->GetView() : m_white.view;
            images[18 + index].imageLayout =
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            writes[26 + index] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
            writes[26 + index].dstSet = set;
            writes[26 + index].dstBinding = 26 + index;
            writes[26 + index].descriptorCount = 1;
            writes[26 + index].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            writes[26 + index].pImageInfo = &images[18 + index];
        }
        for (uint32_t index = 0; index < 18; ++index)
        {
            images[20 + index].imageView = textures[12 + index]
                ? textures[12 + index]->GetView()
                : (index < 4 ? m_whiteArray.view : m_white.view);
            images[20 + index].imageLayout =
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            writes[28 + index] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
            writes[28 + index].dstSet = set;
            writes[28 + index].dstBinding = 28 + index;
            writes[28 + index].descriptorCount = 1;
            writes[28 + index].descriptorType =
                VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            writes[28 + index].pImageInfo = &images[20 + index];
        }
        VkDescriptorImageInfo samplerInfo{};
        samplerInfo.sampler = m_sampler;
        writes[6] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        writes[6].dstSet = set;
        writes[6].dstBinding = 6;
        writes[6].descriptorCount = 1;
        writes[6].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
        writes[6].pImageInfo = &samplerInfo;
        VkDescriptorBufferInfo bufferInfos[10]{};
        for (uint32_t index = 0; index < 10; ++index)
        {
            const uint32_t binding = index < 3 ? index + 7 :
                (index < 5 ? index + 8 : index < 7 ? index + 10 : index+39);
            bufferInfos[index].buffer =
                buffers[index] ? buffers[index]->GetBuffer() : m_dummyBuffer;
            bufferInfos[index].range =
                buffers[index] ? buffers[index]->GetSize() : 16;
            writes[binding] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
            writes[binding].dstSet = set;
            writes[binding].dstBinding = binding;
            writes[binding].descriptorCount = 1;
            writes[binding].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[binding].pBufferInfo = &bufferInfos[index];
        }
        vkUpdateDescriptorSets(m_device, ARRAYSIZE(writes), writes, 0, nullptr);
        frame.sets.emplace(key, set);
    }
    vkCmdBindDescriptorSets(
        commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout,
        0, 1, &set, 0, nullptr);
    s_boundSet = { commands, compatibility, set, m_frameSerial.load(std::memory_order_relaxed) };
    return set;
}

VulkanGraphicsTexture::VulkanGraphicsTexture(
    std::shared_ptr<VulkanTextureSystem> system, VulkanImageResource image)
    : m_system(std::move(system)), m_image(image)
{
    if (m_system) m_system->RegisterTexture(this);
}

void VulkanGraphicsTexture::ReleaseImage(VkDevice device)
{
    if (device && m_framebuffer) vkDestroyFramebuffer(device, m_framebuffer, nullptr);
    if (device && m_renderPass) vkDestroyRenderPass(device, m_renderPass, nullptr);
    if (device && m_loadRenderPass) vkDestroyRenderPass(device, m_loadRenderPass, nullptr);
    if (device) VulkanDestroyImage(device, m_depthColor);
    if (device && m_system) m_system->ReleaseUploadedImage(m_image);
    m_framebuffer = VK_NULL_HANDLE;
    m_renderPass = VK_NULL_HANDLE;
    m_loadRenderPass = VK_NULL_HANDLE;
    m_depthColor = {};
    m_image = {};
}

void VulkanGraphicsTexture::SetDepthTargetResources(VulkanImageResource color,
    VkRenderPass renderPass, VkRenderPass loadRenderPass, VkFramebuffer framebuffer,
    uint32_t width, uint32_t height)
{
    m_depthColor = color;
    m_renderPass = renderPass;
    m_loadRenderPass = loadRenderPass;
    m_framebuffer = framebuffer;
    m_width = width;
    m_height = height;
}

namespace
{
struct UiTextureState
{
    std::mutex mutex;
    VulkanUiTextures::RegisterHook registerTexture;
    VulkanUiTextures::UnregisterHook unregisterTexture;
    uint64_t generation = 1;
    std::unordered_set<const Engine::Graphics::IGraphicsTexture*> drawnNow;
    std::vector<std::shared_ptr<const Engine::Graphics::IGraphicsTexture>> drawn;
    std::vector<std::pair<uint64_t, std::vector<std::shared_ptr<const Engine::Graphics::IGraphicsTexture>>>> inFlight;
    std::vector<void*> released;
};
UiTextureState& UiTextures()
{
    static UiTextureState state;
    return state;
}
}

void VulkanUiTextures::SetHooks(RegisterHook registerTexture, UnregisterHook unregisterTexture)
{
    auto& state = UiTextures();
    std::vector<std::shared_ptr<const Engine::Graphics::IGraphicsTexture>> drawn;
    decltype(state.inFlight) inFlight;
    {
        std::lock_guard lock(state.mutex);
        state.registerTexture = std::move(registerTexture);
        state.unregisterTexture = std::move(unregisterTexture);
        ++state.generation;
        drawn.swap(state.drawn); state.drawnNow.clear();
        inFlight.swap(state.inFlight);
        // Registrations belonged to the outgoing UI's pool, which its shutdown freed.
        state.released.clear();
    }
}

void* VulkanUiTextures::Acquire(const VulkanGraphicsTexture& texture, VkSampler sampler,
    void*& handle, uint64_t& generation)
{
    auto& state = UiTextures();
    std::lock_guard lock(state.mutex);
    if (!state.registerTexture) return nullptr;
    if (!handle || generation != state.generation)
    {
        handle = state.registerTexture(sampler, texture.GetView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        generation = state.generation;
    }
    if (handle && state.drawnNow.insert(&texture).second)
        if (auto owner = texture.weak_from_this().lock())
            state.drawn.push_back(std::move(owner));
    return handle;
}

void VulkanUiTextures::Release(void* handle, uint64_t generation)
{
    auto& state = UiTextures();
    std::lock_guard lock(state.mutex);
    if (handle && generation == state.generation && state.unregisterTexture)
        state.released.push_back(handle);
}

void VulkanUiTextures::FrameSubmitted(uint64_t token)
{
    auto& state = UiTextures();
    std::lock_guard lock(state.mutex);
    if (state.drawn.empty()) return;
    state.inFlight.emplace_back(token, std::move(state.drawn));
    state.drawn.clear(); state.drawnNow.clear();
}

void VulkanUiTextures::Collect(const std::function<bool(uint64_t)>& complete)
{
    auto& state = UiTextures();
    std::vector<std::shared_ptr<const Engine::Graphics::IGraphicsTexture>> finished;
    {
        std::lock_guard lock(state.mutex);
        auto it = state.inFlight.begin();
        for (; it != state.inFlight.end() && complete(it->first); ++it)
            for (auto& owner : it->second) finished.push_back(std::move(owner));
        state.inFlight.erase(state.inFlight.begin(), it);
    }
    // Last owners destroy their textures here, which queue their descriptors (Release).
    finished.clear();
    std::vector<void*> released;
    UnregisterHook unregisterTexture;
    {
        std::lock_guard lock(state.mutex);
        released.swap(state.released);
        unregisterTexture = state.unregisterTexture;
    }
    if (unregisterTexture)
        for (void* handle : released) unregisterTexture(handle);
}

void* VulkanGraphicsTexture::GetUiHandle() const
{
    // The UI samples a 2D colour view in shader-read layout: not depth targets, arrays, or
    // images still uploading.
    if (!m_system || !m_image.view || IsDepthTarget() || m_arrayView || !IsUploadComplete())
        return nullptr;
    return VulkanUiTextures::Acquire(*this, m_system->GetSampler(), m_uiHandle, m_uiGeneration);
}

VulkanGraphicsTexture::~VulkanGraphicsTexture()
{
    if (m_uiHandle) VulkanUiTextures::Release(m_uiHandle, m_uiGeneration);
    if (m_system)
    {
        const VkDevice device = m_system->GetDevice();
        m_system->UnregisterTexture(this);
        ReleaseImage(device);
    }
}

std::shared_ptr<Engine::Graphics::IGraphicsTexture> VulkanTextureFactory::CreateTexture2D(
    uint32_t width,
    uint32_t height,
    const uint8_t* rgbaPixels,
    uint32_t mipLevels,
    Engine::Graphics::GraphicsTextureFormat format,
    bool srgb)
{
    return m_system
        ? m_system->CreateTexture(width, height, rgbaPixels, mipLevels, format, srgb)
        : nullptr;
}

std::shared_ptr<Engine::Graphics::IGraphicsTexture> VulkanTextureFactory::CreateTexture2DArray(
    uint32_t width, uint32_t height, uint32_t layers, const uint8_t* pixels,
    uint32_t mipLevels, Engine::Graphics::GraphicsTextureFormat format, bool srgb)
{
    return m_system
        ? m_system->CreateTexture(width, height, pixels, mipLevels, format, srgb, layers, true)
        : nullptr;
}

std::shared_ptr<Engine::Graphics::IGraphicsTexture>
VulkanTextureFactory::CreateDepthTexture2D(uint32_t width, uint32_t height)
{
    return m_system ? m_system->CreateDepthTexture(width, height) : nullptr;
}
}
#endif
