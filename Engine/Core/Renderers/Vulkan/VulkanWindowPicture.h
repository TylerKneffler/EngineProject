#pragma once
#if defined(ENGINE_VULKAN_ENABLED)
#include "Core/Renderers/Vulkan/VulkanCommon.h"
#include <cstdint>
#include <vector>

namespace Engine::Renderers
{
// A copy of the next image one window presents. Windows itself (PrintWindow) has nothing to give for a Vulkan window that
// others cover. Used on the thread that records the frames.
class VulkanWindowPicture
{
public:
    void Request(void* window) { m_window = window; m_recorded = false; }
    // After the pass that finished `image`, which is in PRESENT_SRC_KHR before and after. Does nothing for other windows.
    void Record(VkPhysicalDevice physicalDevice, VkDevice device, VkCommandBuffer commands, void* window, VkImage image,
        VkExtent2D extent, VkFormat format);
    // False until it was recorded. The device has to be idle since then. Gives the memory back.
    bool Take(VkDevice device, std::vector<uint8_t>& rgba, uint32_t& width, uint32_t& height);
    bool IsRecorded() const { return m_recorded; }
    void Destroy(VkDevice device);

private:
    void* m_window = nullptr;       // null: none is wanted
    bool m_recorded = false, m_swapRedBlue = false;
    VkBuffer m_buffer = VK_NULL_HANDLE;
    VkDeviceMemory m_memory = VK_NULL_HANDLE;
    VkExtent2D m_extent{};
};
}
#endif
