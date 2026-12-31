#include "pch.h"
#if defined(ENGINE_VULKAN_ENABLED)
#include "Core/Renderers/Vulkan/VulkanView.h"
#include <iterator>

namespace Engine::Renderers
{
VulkanView::~VulkanView()
{
    if (m_context.device) vkDeviceWaitIdle(m_context.device);
    DestroyResources();
    DestroyReadback();
    if (m_sampler) vkDestroySampler(m_context.device, m_sampler, nullptr);
}

void VulkanView::Init(void* deviceContext, uint32_t width, uint32_t height,
                      void*, void*, uint32_t slot)
{
    m_context = *static_cast<VulkanViewDeviceContext*>(deviceContext);
    m_slot = slot;
    VkSamplerCreateInfo samplerInfo{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    samplerInfo.magFilter = VK_FILTER_LINEAR; samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    samplerInfo.addressModeU = samplerInfo.addressModeV = samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.maxLod = 1.0f;
    VkCheck(vkCreateSampler(m_context.device, &samplerInfo, nullptr, &m_sampler), "vkCreateSampler");
    CreateResources(width, height);
}

void VulkanView::Resize(void*, uint32_t width, uint32_t height)
{
    if (!width || !height || (width == m_width && height == m_height)) return;
    vkDeviceWaitIdle(m_context.device);
    DestroyResources();
    CreateResources(width, height);
}

void VulkanView::CreateResources(uint32_t width, uint32_t height)
{
    m_width = width; m_height = height; m_aspect = static_cast<float>(width) / height;
    m_color = VulkanCreateImage(m_context.physicalDevice, m_context.device, width, height,
        VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
            VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        VK_IMAGE_ASPECT_COLOR_BIT);
    m_depth = VulkanCreateImage(m_context.physicalDevice, m_context.device, width, height,
        VK_FORMAT_D32_SFLOAT_S8_UINT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
        VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT);
    VkImageView attachments[] = { m_color.view, m_depth.view };
    VkFramebufferCreateInfo framebufferInfo{ VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
    framebufferInfo.renderPass = m_context.compositionRenderPass;
    framebufferInfo.attachmentCount = static_cast<uint32_t>(std::size(attachments));
    framebufferInfo.pAttachments = attachments;
    framebufferInfo.width = width; framebufferInfo.height = height; framebufferInfo.layers = 1;
    VkCheck(vkCreateFramebuffer(m_context.device, &framebufferInfo, nullptr, &m_framebuffer), "vkCreateFramebuffer(view)");
    if (!m_postInitialized)
    {
        m_postProcess.Init(m_context.physicalDevice, m_context.device,
            m_context.renderPass, m_context.compositionRenderPass, width, height);
        m_postInitialized = true;
    }
    else
        m_postProcess.Resize(width, height);
    if (m_context.registerUiTexture)
        m_uiTexture = m_context.registerUiTexture(
            m_sampler, m_color.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void VulkanView::DestroyResources()
{
    if (m_uiTexture && m_context.unregisterUiTexture)
        m_context.unregisterUiTexture(m_uiTexture);
    if (m_framebuffer) vkDestroyFramebuffer(m_context.device, m_framebuffer, nullptr);
    VulkanDestroyImage(m_context.device, m_depth);
    VulkanDestroyImage(m_context.device, m_color);
    m_uiTexture = nullptr; m_framebuffer = VK_NULL_HANDLE;
}

void VulkanView::Render(void* commandBuffer, void*,
    std::function<void(void*)> drawFn,
    std::function<void(void*)> preDrawFn,
    std::function<void(void*)> overlayFn)
{
    VkCommandBuffer command = reinterpret_cast<VkCommandBuffer>(commandBuffer);
    if (preDrawFn) preDrawFn(commandBuffer);
    m_postProcess.BeginScene(command, m_clearColor);
    if (drawFn) drawFn(commandBuffer);
    m_postProcess.EndScene(command);
    m_postProcess.BeginComposition(command, m_framebuffer,
        m_width, m_height, m_clearColor);
    // Screen-space UI on the composed view, in the composition pass, as the
    // game draws it.
    if (overlayFn) overlayFn(commandBuffer);
    m_postProcess.EndComposition(command);
    if (m_pixelsRequested) RecordPixelCopy(command);
}

void VulkanView::RecordPixelCopy(VkCommandBuffer command)
{
    m_pixelsRequested = false;
    // A copy nobody took may still be in use by a frame in flight.
    if (m_readback) vkDeviceWaitIdle(m_context.device);
    DestroyReadback();
    m_readbackWidth = m_width; m_readbackHeight = m_height;

    VkBufferCreateInfo bufferInfo{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    bufferInfo.size = VkDeviceSize(m_width) * m_height * 4u;
    bufferInfo.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkCheck(vkCreateBuffer(m_context.device, &bufferInfo, nullptr, &m_readback), "vkCreateBuffer(view readback)");
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(m_context.device, m_readback, &requirements);
    VkMemoryAllocateInfo allocation{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    allocation.allocationSize = requirements.size;
    allocation.memoryTypeIndex = VulkanFindMemoryType(m_context.physicalDevice, requirements.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkCheck(vkAllocateMemory(m_context.device, &allocation, nullptr, &m_readbackMemory), "vkAllocateMemory(view readback)");
    VkCheck(vkBindBufferMemory(m_context.device, m_readback, m_readbackMemory, 0), "vkBindBufferMemory(view readback)");

    VkImageMemoryBarrier barrier{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = m_color.image;
    barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    VkBufferImageCopy region{};
    region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.imageExtent = { m_width, m_height, 1 };
    vkCmdCopyImageToBuffer(command, m_color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, m_readback, 1, &region);
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkMemoryBarrier toHost{ VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    toHost.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toHost.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &toHost, 0, nullptr, 1, &barrier);
    m_pixelsRecorded = true;
}

bool VulkanView::TakePixels(std::vector<uint8_t>& rgba, uint32_t& width, uint32_t& height)
{
    if (!m_pixelsRecorded || !m_readback) return false;
    m_pixelsRecorded = false;
    width = m_readbackWidth;
    height = m_readbackHeight;
    void* mapped = nullptr;
    const bool ok = vkMapMemory(m_context.device, m_readbackMemory, 0, VK_WHOLE_SIZE, 0, &mapped) == VK_SUCCESS;
    if (ok)
    {
        const auto* bytes = static_cast<const uint8_t*>(mapped);
        rgba.assign(bytes, bytes + size_t(width) * height * 4u);
        vkUnmapMemory(m_context.device, m_readbackMemory);
    }
    DestroyReadback();
    return ok;
}

void VulkanView::DestroyReadback()
{
    if (m_readback) vkDestroyBuffer(m_context.device, m_readback, nullptr);
    if (m_readbackMemory) vkFreeMemory(m_context.device, m_readbackMemory, nullptr);
    m_readback = VK_NULL_HANDLE;
    m_readbackMemory = VK_NULL_HANDLE;
}
}
#endif
