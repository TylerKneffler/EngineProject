#include "pch.h"
#if defined(ENGINE_VULKAN_ENABLED)
#include "Core/Renderers/Vulkan/VulkanCommon.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>


namespace Engine::Renderers
{
namespace { std::atomic<bool> g_pushDescriptors{false}; }
bool VulkanPushDescriptorsEnabled() { return g_pushDescriptors.load(std::memory_order_relaxed); }
void VulkanSetPushDescriptorsEnabled(bool enabled) { g_pushDescriptors.store(enabled, std::memory_order_relaxed); }

static std::atomic<bool> g_wireframe{ false };
bool VulkanWireframeEnabled() { return g_wireframe.load(std::memory_order_relaxed); }
void VulkanSetWireframeEnabled(bool enabled) { g_wireframe.store(enabled, std::memory_order_relaxed); }

namespace
{
thread_local const char* t_memoryTag = nullptr;
struct TalliedMemory { const char* tag; VkDeviceSize size; uint32_t type; };
std::mutex g_tallyMutex;
std::unordered_map<VkDeviceMemory, TalliedMemory> g_tallied;
VkDeviceSize g_tallyTotal = 0, g_tallyNextReport = VkDeviceSize(256) << 20;
VkPhysicalDeviceMemoryProperties g_tallyProperties{};
PFN_vkAllocateMemory g_realAllocate = nullptr;
PFN_vkFreeMemory g_realFree = nullptr;

void ReportLocked(const char* reason)
{
    std::map<std::string, std::pair<VkDeviceSize, size_t>> byTag;
    std::map<uint32_t, VkDeviceSize> byType;
    std::vector<const TalliedMemory*> largest;
    for (const auto& [memory, entry] : g_tallied)
    {
        auto& tag = byTag[entry.tag ? entry.tag : "untagged"];
        tag.first += entry.size;
        ++tag.second;
        byType[entry.type] += entry.size;
        largest.push_back(&entry);
    }
    std::fprintf(stderr, "[VulkanMemory] %s: %llu MB in %zu allocations\n", reason,
        static_cast<unsigned long long>(g_tallyTotal >> 20), g_tallied.size());
    std::vector<std::pair<std::string, std::pair<VkDeviceSize, size_t>>> tags(byTag.begin(), byTag.end());
    std::sort(tags.begin(), tags.end(), [](const auto& a, const auto& b) { return a.second.first > b.second.first; });
    for (const auto& [tag, total] : tags)
        std::fprintf(stderr, "[VulkanMemory]   %-28s %7.1f MB  %6zu allocations\n", tag.c_str(),
            double(total.first) / 1048576.0, total.second);
    for (const auto& [type, size] : byType)
    {
        const auto flags = g_tallyProperties.memoryTypes[type].propertyFlags;
        const uint32_t heap = g_tallyProperties.memoryTypes[type].heapIndex;
        std::fprintf(stderr, "[VulkanMemory]   type %u (heap %u of %llu MB%s%s): %.1f MB\n", type, heap,
            static_cast<unsigned long long>(g_tallyProperties.memoryHeaps[heap].size >> 20),
            (flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) ? ", device local" : "",
            (flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) ? ", host visible" : "", double(size) / 1048576.0);
    }
    std::sort(largest.begin(), largest.end(), [](const auto* a, const auto* b) { return a->size > b->size; });
    for (size_t i = 0; i < largest.size() && i < 8; ++i)
        std::fprintf(stderr, "[VulkanMemory]   largest %zu: %.1f MB %s (type %u)\n", i + 1,
            double(largest[i]->size) / 1048576.0, largest[i]->tag ? largest[i]->tag : "untagged", largest[i]->type);
}

VKAPI_ATTR VkResult VKAPI_CALL TallyAllocate(VkDevice device, const VkMemoryAllocateInfo* info,
    const VkAllocationCallbacks* callbacks, VkDeviceMemory* memory)
{
    const VkResult result = g_realAllocate(device, info, callbacks, memory);
    std::lock_guard<std::mutex> lock(g_tallyMutex);
    if (result != VK_SUCCESS)
    {
        char reason[160];
        std::snprintf(reason, sizeof(reason), "allocation of %.1f MB for %s (type %u) failed with %d",
            double(info->allocationSize) / 1048576.0, t_memoryTag ? t_memoryTag : "untagged",
            info->memoryTypeIndex, int(result));
        ReportLocked(reason);
        return result;
    }
    g_tallied[*memory] = {t_memoryTag, info->allocationSize, info->memoryTypeIndex};
    g_tallyTotal += info->allocationSize;
    if (g_tallyTotal >= g_tallyNextReport)
    {
        g_tallyNextReport += VkDeviceSize(256) << 20;
        ReportLocked("total passed another 256 MB");
    }
    return result;
}

VKAPI_ATTR void VKAPI_CALL TallyFree(VkDevice device, VkDeviceMemory memory, const VkAllocationCallbacks* callbacks)
{
    {
        std::lock_guard<std::mutex> lock(g_tallyMutex);
        if (const auto found = g_tallied.find(memory); found != g_tallied.end())
        {
            g_tallyTotal -= found->second.size;
            g_tallied.erase(found);
        }
    }
    g_realFree(device, memory, callbacks);
}
}

VulkanMemoryTag::VulkanMemoryTag(const char* tag) : previous(t_memoryTag) { t_memoryTag = tag; }
VulkanMemoryTag::~VulkanMemoryTag() { t_memoryTag = previous; }

void VulkanInstallMemoryTally(VkPhysicalDevice physicalDevice)
{
    const char* v = std::getenv("ENGINE_VULKAN_MEMORY_LOG");
    if (!v || v[0] != '1' || g_realAllocate) return;
    vkGetPhysicalDeviceMemoryProperties(physicalDevice, &g_tallyProperties);
    g_realAllocate = vkAllocateMemory;
    g_realFree = vkFreeMemory;
    vkAllocateMemory = TallyAllocate;
    vkFreeMemory = TallyFree;
}

bool VulkanMemoryTallyOn() { return g_realAllocate != nullptr; }

void VulkanReportMemory(const char* reason)
{
    if (!g_realAllocate) return;
    std::lock_guard<std::mutex> lock(g_tallyMutex);
    ReportLocked(reason);
}

uint32_t VulkanFindMemoryType(VkPhysicalDevice physicalDevice, uint32_t typeBits,
                              VkMemoryPropertyFlags required)
{
    VkPhysicalDeviceMemoryProperties properties{};
    vkGetPhysicalDeviceMemoryProperties(physicalDevice, &properties);
    for (uint32_t i = 0; i < properties.memoryTypeCount; ++i)
        if ((typeBits & (1u << i)) && (properties.memoryTypes[i].propertyFlags & required) == required)
            return i;
    throw std::runtime_error("No compatible Vulkan memory type was found");
}

VulkanImageResource VulkanCreateImage(VkPhysicalDevice physicalDevice, VkDevice device,
                                      uint32_t width, uint32_t height, VkFormat format,
                                      VkImageUsageFlags usage, VkImageAspectFlags aspect,
                                      uint32_t mipLevels, uint32_t arrayLayers, bool arrayView)
{
    VulkanImageResource result;
    VkImageCreateInfo imageInfo{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.extent = { width, height, 1 };
    imageInfo.mipLevels = mipLevels;
    imageInfo.arrayLayers = arrayLayers;
    imageInfo.format = format;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imageInfo.usage = usage;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkCheck(vkCreateImage(device, &imageInfo, nullptr, &result.image), "vkCreateImage");

    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(device, result.image, &requirements);
    VkMemoryAllocateInfo allocation{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    allocation.allocationSize = requirements.size;
    allocation.memoryTypeIndex = VulkanFindMemoryType(
        physicalDevice, requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    {
        VulkanMemoryTag tag((usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT))
            ? "images: render targets" : (usage & VK_IMAGE_USAGE_STORAGE_BIT) ? "images: storage" : "images: textures");
        VkResult allocated = vkAllocateMemory(device, &allocation, nullptr, &result.memory);
        // Video memory full: system memory where the image may live there (slower to sample,
        // but the frame goes on; Vulkan does not page video memory out as WDDM does for DX12).
        if (allocated == VK_ERROR_OUT_OF_DEVICE_MEMORY)
        {
            VkPhysicalDeviceMemoryProperties properties{};
            vkGetPhysicalDeviceMemoryProperties(physicalDevice, &properties);
            for (uint32_t i = 0; i < properties.memoryTypeCount; ++i)
            {
                const VkMemoryPropertyFlags flags = properties.memoryTypes[i].propertyFlags;
                if (!(requirements.memoryTypeBits & (1u << i)) || (flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
                    continue;
                allocation.memoryTypeIndex = i;
                allocated = vkAllocateMemory(device, &allocation, nullptr, &result.memory);
                static std::atomic<bool> reported{false};
                if (allocated == VK_SUCCESS && !reported.exchange(true))
                    std::fprintf(stderr, "[Vulkan] video memory full: images in system memory (memory type %u)\n", i);
                break;
            }
        }
        if (allocated != VK_SUCCESS) vkDestroyImage(device, result.image, nullptr);
        VkCheck(allocated, "vkAllocateMemory(image)");
    }
    if (g_realAllocate && requirements.size >= (VkDeviceSize(32) << 20))
        std::fprintf(stderr, "[VulkanMemory] image %ux%u, %u layers, %u mips, format %d, usage 0x%x: %.1f MB\n",
            width, height, arrayLayers, mipLevels, int(format), unsigned(usage), double(requirements.size) / 1048576.0);
    VkCheck(vkBindImageMemory(device, result.image, result.memory, 0), "vkBindImageMemory");

    VkImageViewCreateInfo viewInfo{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    viewInfo.image = result.image;
    viewInfo.viewType = arrayView ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = format;
    viewInfo.subresourceRange.aspectMask = aspect;
    viewInfo.subresourceRange.levelCount = mipLevels;
    viewInfo.subresourceRange.layerCount = arrayLayers;
    VkCheck(vkCreateImageView(device, &viewInfo, nullptr, &result.view), "vkCreateImageView");
    return result;
}

VkRenderPass VulkanCreateDepthOnlyRenderPass(VkDevice device, bool load)
{
    VkAttachmentDescription attachment{};
    attachment.format = VulkanShadowDepthFormat;
    attachment.samples = VK_SAMPLE_COUNT_1_BIT;
    attachment.loadOp = load ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attachment.initialLayout = load ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
    attachment.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkAttachmentReference depthRef{ 0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.pDepthStencilAttachment = &depthRef;
    VkSubpassDependency dependencies[2]{};
    dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    dependencies[0].dstSubpass = 0;
    dependencies[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    dependencies[0].dstStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    dependencies[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dependencies[0].dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
    dependencies[1].srcSubpass = 0;
    dependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    dependencies[1].srcStageMask = VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    dependencies[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    dependencies[1].srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dependencies[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    VkRenderPassCreateInfo passInfo{ VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
    passInfo.attachmentCount = 1;
    passInfo.pAttachments = &attachment;
    passInfo.subpassCount = 1;
    passInfo.pSubpasses = &subpass;
    passInfo.dependencyCount = 2;
    passInfo.pDependencies = dependencies;
    VkRenderPass renderPass = VK_NULL_HANDLE;
    VkCheck(vkCreateRenderPass(device, &passInfo, nullptr, &renderPass),
        load ? "vkCreateRenderPass(depth only, load)" : "vkCreateRenderPass(depth only)");
    return renderPass;
}

void VulkanDestroyImage(VkDevice device, VulkanImageResource& image)
{
    if (image.view) vkDestroyImageView(device, image.view, nullptr);
    if (image.image) vkDestroyImage(device, image.image, nullptr);
    if (image.memory) vkFreeMemory(device, image.memory, nullptr);
    image = {};
}
}
#endif
