#pragma once
#if defined(ENGINE_VULKAN_ENABLED)
#include "Core/Renderers/Vulkan/VulkanCommon.h"
#include "Core/Renderers/Vulkan/VulkanWindowPicture.h"
#include <atomic>
#include <vector>

namespace Engine::Renderers
{
class VulkanRenderCore
{
public:
    static VkRenderPass CreateRenderPassForDevice(VkDevice device, VkFormat colorFormat,
        bool depth, VkImageLayout finalLayout, bool load = false);
    ~VulkanRenderCore();
    // window: as in VulkanSurface.h.
    bool Init(void* window, uint32_t width, uint32_t height, bool mainDepth,
        const std::string& graphicsDevice = "Auto");
    void Resize(uint32_t width, uint32_t height);
    // FIFO present mode (waits for the refresh); read when the swapchain is
    // created, so set it before Init.
    void SetVsync(bool enabled) { m_vsync = enabled; }
    VkCommandBuffer BeginFrame();
    void EndFrame();
    void SetPreFrameCommandBuffer(VkCommandBuffer command) { m_preFrameCommandBuffer = command; }
    void WaitIdle() const;
    uint64_t GetSubmittedFrameToken() const { return m_submittedSerial.load(); }
    // Blocks until the frame submitted as `token` has finished on the GPU
    // (0: nothing to wait for). Safe on a thread other than the one that
    // begins and ends frames (pipelined recording waits here).
    void WaitForSerial(uint64_t token) const;
    double GetLastPresentationMilliseconds() const { return m_lastPresentationMilliseconds; }
    double GetLastQueueSubmissionMilliseconds() const { return m_lastQueueSubmissionMilliseconds; }
    bool IsFrameComplete(uint64_t token);

    VkInstance GetInstance() const { return m_instance; }
    VkPhysicalDevice GetPhysicalDevice() const { return m_physicalDevice; }
    std::string GetPhysicalDeviceName() const
    {
        if (!m_physicalDevice) return "unknown";
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(m_physicalDevice, &properties);
        return properties.deviceName;
    }
    bool PipelineStatisticsEnabled() const { return m_pipelineStatisticsEnabled; }
    VkDevice GetDevice() const { return m_device; }
    VkQueue GetQueue() const { return m_queue; }
    uint32_t GetQueueFamily() const { return m_queueFamily; }
    VkRenderPass GetMainRenderPass() const { return m_mainRenderPass; }
    VkRenderPass GetOffscreenRenderPass() const { return m_offscreenRenderPass; }
    VkRenderPass GetCompositionRenderPass() const { return m_compositionRenderPass; }
    VkFramebuffer GetCurrentFramebuffer() const { return m_framebuffers[m_imageIndex]; }
    VkImage GetCurrentImage() const { return m_images[m_imageIndex]; }
    VkCommandBuffer GetCurrentCommandBuffer() const { return m_currentCommandBuffer; }
    VkExtent2D GetExtent() const { return m_extent; }
    uint32_t GetImageCount() const { return static_cast<uint32_t>(m_images.size()); }
    uint32_t GetMinImageCount() const { return m_minImageCount; }
    VkFormat GetSwapchainFormat() const { return m_surfaceFormat.format; }
    uint32_t GetFrameIndex() const { return m_frameIndex; }
    void* GetWindow() const { return m_window; }
    VulkanWindowPicture& Picture() { return m_picture; }

private:
    void CreateInstance();
    void SelectDevice();
    void CreateDevice();
    void CreateCommandResources();
    void CreateSyncResources();
    // False when the window's surface is lost; any other failure throws.
    bool CreateSwapchain();
    void DestroySwapchain();
    VkRenderPass CreateRenderPass(VkFormat colorFormat, bool depth, VkImageLayout finalLayout);

    void* m_window = nullptr;
    VulkanWindowPicture m_picture;
    uint32_t m_requestedWidth = 0;
    uint32_t m_requestedHeight = 0;
    bool m_mainDepth = false;
    std::string m_graphicsDevice = "Auto";
    bool m_pipelineStatisticsEnabled = false;
    bool m_resizePending = false;
    VkInstance m_instance = VK_NULL_HANDLE;
    VkSurfaceKHR m_surface = VK_NULL_HANDLE;
    bool m_surfaceLost = false;     // a phone takes it away while the app is in the background
    VkPhysicalDevice m_physicalDevice = VK_NULL_HANDLE;
    VkDevice m_device = VK_NULL_HANDLE;
    VkQueue m_queue = VK_NULL_HANDLE;
    uint32_t m_queueFamily = UINT32_MAX;
    VkSwapchainKHR m_swapchain = VK_NULL_HANDLE;
    VkSurfaceFormatKHR m_surfaceFormat{};
    VkExtent2D m_extent{};
    uint32_t m_minImageCount = 2;
    bool m_vsync = false;
    std::vector<VkImage> m_images;
    std::vector<VkImageView> m_imageViews;
    std::vector<VulkanImageResource> m_depthImages;
    std::vector<VkFramebuffer> m_framebuffers;
    VkRenderPass m_mainRenderPass = VK_NULL_HANDLE;
    VkRenderPass m_offscreenRenderPass = VK_NULL_HANDLE;
    VkRenderPass m_compositionRenderPass = VK_NULL_HANDLE;
    VkCommandPool m_commandPool = VK_NULL_HANDLE;
    static constexpr uint32_t FRAME_COUNT = 2;
    VkCommandBuffer m_commandBuffers[FRAME_COUNT]{};
    VkSemaphore m_imageAvailable[FRAME_COUNT]{};
    std::vector<VkSemaphore> m_renderFinished;
    VkFence m_inFlight[FRAME_COUNT]{};
    // Atomic: WaitForSerial runs on the recording thread while the render
    // thread submits (pipelined recording).
    std::atomic<uint64_t> m_frameSerial[FRAME_COUNT]{};
    std::atomic<uint64_t> m_submittedSerial{0};
    double m_lastPresentationMilliseconds = 0.0;
    double m_lastQueueSubmissionMilliseconds = 0.0;
    mutable std::atomic<uint64_t> m_completedSerial{0};
    void NoteCompleted(uint64_t serial) const
    {
        uint64_t seen = m_completedSerial.load();
        while (seen < serial && !m_completedSerial.compare_exchange_weak(seen, serial)) {}
    }
    uint32_t m_frameIndex = 0;
    uint32_t m_imageIndex = 0;
    VkCommandBuffer m_currentCommandBuffer = VK_NULL_HANDLE;
    VkCommandBuffer m_preFrameCommandBuffer = VK_NULL_HANDLE;
};
}
#endif
