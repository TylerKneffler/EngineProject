#if defined(ENGINE_VULKAN_ENABLED)
#include "Core/Renderers/Vulkan/VulkanWindowPicture.h"
#include <utility>

namespace Engine::Renderers
{
void VulkanWindowPicture::Record(VkPhysicalDevice physicalDevice, VkDevice device, VkCommandBuffer commands, void* window,
    VkImage image, VkExtent2D extent, VkFormat format)
{
    if (!m_window || window != m_window || m_buffer) return;
    const bool blueFirst = format == VK_FORMAT_B8G8R8A8_UNORM || format == VK_FORMAT_B8G8R8A8_SRGB;
    if (!blueFirst && format != VK_FORMAT_R8G8B8A8_UNORM && format != VK_FORMAT_R8G8B8A8_SRGB) return;
    VkBufferCreateInfo info{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    info.size = static_cast<VkDeviceSize>(extent.width) * extent.height * 4;
    info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkCheck(vkCreateBuffer(device, &info, nullptr, &m_buffer), "window picture buffer");
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(device, m_buffer, &requirements);
    VkMemoryAllocateInfo allocation{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    allocation.allocationSize = requirements.size;
    allocation.memoryTypeIndex = VulkanFindMemoryType(physicalDevice, requirements.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkCheck(vkAllocateMemory(device, &allocation, nullptr, &m_memory), "window picture memory");
    VkCheck(vkBindBufferMemory(device, m_buffer, m_memory, 0), "window picture binding");

    VkImageMemoryBarrier barrier{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
        0, nullptr, 0, nullptr, 1, &barrier);
    VkBufferImageCopy region{};
    region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.imageExtent = { extent.width, extent.height, 1 };
    vkCmdCopyImageToBuffer(commands, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, m_buffer, 1, &region);
    std::swap(barrier.oldLayout, barrier.newLayout);
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.dstAccessMask = 0;
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0,
        0, nullptr, 0, nullptr, 1, &barrier);
    VkBufferMemoryBarrier host{ VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER };
    host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    host.srcQueueFamilyIndex = host.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    host.buffer = m_buffer;
    host.size = VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0,
        0, nullptr, 1, &host, 0, nullptr);
    m_extent = extent;
    m_swapRedBlue = blueFirst;
    m_recorded = true;
    m_window = nullptr;
}

bool VulkanWindowPicture::Take(VkDevice device, std::vector<uint8_t>& rgba, uint32_t& width, uint32_t& height)
{
    if (!m_recorded) return false;
    void* mapped = nullptr;
    const bool read = vkMapMemory(device, m_memory, 0, VK_WHOLE_SIZE, 0, &mapped) == VK_SUCCESS && mapped;
    if (read)
    {
        const auto* source = static_cast<const uint8_t*>(mapped);
        rgba.assign(source, source + static_cast<size_t>(m_extent.width) * m_extent.height * 4);
        vkUnmapMemory(device, m_memory);
        for (size_t index = 0; index < rgba.size(); index += 4)
        {
            if (m_swapRedBlue) std::swap(rgba[index], rgba[index + 2]);
            rgba[index + 3] = 255;
        }
        width = m_extent.width;
        height = m_extent.height;
    }
    Destroy(device);
    return read;
}

void VulkanWindowPicture::Destroy(VkDevice device)
{
    if (m_buffer) vkDestroyBuffer(device, m_buffer, nullptr);
    if (m_memory) vkFreeMemory(device, m_memory, nullptr);
    *this = {};
}
}
#endif
