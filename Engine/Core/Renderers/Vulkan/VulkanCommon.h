#pragma once
#if defined(ENGINE_VULKAN_ENABLED)
#include "Core/Platform/WinApi.h"     // before volk, which includes Windows.h on Windows
#include <volk.h>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <functional>


namespace Engine::Renderers
{

inline void VkCheck(VkResult result, const char* operation)
{
    if (result != VK_SUCCESS)
        throw std::runtime_error(std::string(operation) + " failed with VkResult " + std::to_string(result));
}

uint32_t VulkanFindMemoryType(VkPhysicalDevice physicalDevice, uint32_t typeBits,
                              VkMemoryPropertyFlags required);

// Whether the device enabled VK_KHR_push_descriptor (VulkanRenderCore::CreateDevice): compute
// pipelines then push their four storage buffers per dispatch instead of allocating and
// writing a descriptor set (D1 stage 4). Set before any pipeline is created.
bool VulkanPushDescriptorsEnabled();
void VulkanSetPushDescriptorsEnabled(bool enabled);
// Whether the device draws lines instead of filled triangles (many phones do not).
bool VulkanWireframeEnabled();
void VulkanSetWireframeEnabled(bool enabled);

// Debug (ENGINE_VULKAN_MEMORY_LOG=1): every device memory allocation tallied by what it was made
// for (the VulkanMemoryTag around it on that thread), the totals by tag and memory type and the
// largest allocations printed each time the total passes another 256 MB and when one fails.
// Installed over volk's vkAllocateMemory / vkFreeMemory after the device loads.
void VulkanInstallMemoryTally(VkPhysicalDevice physicalDevice);
void VulkanReportMemory(const char* reason);
bool VulkanMemoryTallyOn();
struct VulkanMemoryTag
{
    explicit VulkanMemoryTag(const char* tag);
    ~VulkanMemoryTag();
    VulkanMemoryTag(const VulkanMemoryTag&) = delete;
    VulkanMemoryTag& operator=(const VulkanMemoryTag&) = delete;
    const char* previous;
};

// Shadow maps (VulkanTextureSystem::CreateDepthTexture): one depth attachment, no stencil, no
// colour. Was the scene pass's D32S8 plus an RGBA16F colour image the size of the atlas, there only
// so shadow passes could share the scene pass's pipelines (384 MB for a 4096x6144 sun atlas on a 4 GB
// GPU, 2026-12-08); pipelines bound in one now use their depth-only twin
// (VulkanPipelineState::GetDepthOnlyPipeline).
constexpr VkFormat VulkanShadowDepthFormat = VK_FORMAT_D32_SFLOAT;
// The render pass of a depth-only target: cleared (`load` false) or kept (`load`: a refresh or a
// resume after a compute pause), left SHADER_READ_ONLY for sampling.
VkRenderPass VulkanCreateDepthOnlyRenderPass(VkDevice device, bool load);

struct VulkanImageResource
{
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
};

VulkanImageResource VulkanCreateImage(VkPhysicalDevice physicalDevice, VkDevice device,
                                      uint32_t width, uint32_t height, VkFormat format,
                                      VkImageUsageFlags usage, VkImageAspectFlags aspect,
                                      uint32_t mipLevels = 1, uint32_t arrayLayers = 1,
                                      bool arrayView = false);
void VulkanDestroyImage(VkDevice device, VulkanImageResource& image);

struct VulkanViewDeviceContext
{
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkRenderPass renderPass = VK_NULL_HANDLE;
    VkRenderPass compositionRenderPass = VK_NULL_HANDLE;
    std::function<void*(VkSampler, VkImageView, VkImageLayout)> registerUiTexture;
    std::function<void(void*)> unregisterUiTexture;
};
}
#endif
