#pragma once
#if defined(ENGINE_VULKAN_ENABLED)
#include "Core/Renderers/IGameRenderer.h"
#include "Core/Renderers/Vulkan/VulkanRenderCore.h"
#include "Core/Renderers/Vulkan/VulkanGraphicsProvider.h"
#include "Core/Renderers/Vulkan/VulkanPostProcess.h"
#include <atomic>
#include <deque>
#include <mutex>
#include <vector>

namespace Engine::Renderers
{
class VulkanGameRenderer : public IGameRenderer
{
public:
    explicit VulkanGameRenderer(std::string graphicsDevice = "Auto")
        : m_graphicsDevice(std::move(graphicsDevice)) {}
    ~VulkanGameRenderer() override;
    bool Init(void* hwnd, uint32_t width, uint32_t height) override;
    void Resize(uint32_t width, uint32_t height) override;
    uint32_t GetWidth() const override { return m_width; }
    uint32_t GetHeight() const override { return m_height; }
    // The scene's size under the internal render scale; composition upscales it to the output.
    uint32_t GetRenderWidth() const override { return m_renderWidth; }
    uint32_t GetRenderHeight() const override { return m_renderHeight; }
    void ApplyRenderScale(float scale) override;
    const char* GetBackendName() const override { return "vulkan"; }
    std::string GetGraphicsDeviceName() const override { return m_core.GetPhysicalDeviceName(); }
    void Clear(float r, float g, float b, float a = 1.0f) override;
    Engine::Graphics::IGraphicsProvider* GetGraphicsProvider() override { return m_provider.get(); }
    void WaitIdle() override { m_core.WaitIdle(); }
    void SetVsync(bool enabled) override { m_core.SetVsync(enabled); }
    void RequestSceneCapture() override { m_captureRequested = true; }
    bool ReadSceneCaptureRGBA(std::vector<uint8_t>& pixels, uint32_t& width,
        uint32_t& height) override;
    void BeginFrame() override;
    void EndFrame() override;
    bool SupportsPipelinedRecording() const override { return !m_workerRecordingEnabled; }
    void BeginRecording() override;
    void SetRecordingSlotCount(uint32_t count) override
    { m_recordSlotCount = count < 2u ? 2u : count > MaxRecordSlots ? MaxRecordSlots : count; m_recordSlot = m_recordSlotCount - 1u; }
    uint64_t GetSubmittedFrameToken() const override
    { return m_core.GetSubmittedFrameToken(); }
    bool IsFrameComplete(uint64_t token) override
    { return m_core.IsFrameComplete(token); }
    std::unique_ptr<Engine::Graphics::IGraphicsContext> CreateFrameGraphicsContext() override;
    bool RecordWorkerCommands(const Engine::Graphics::GraphicsCommandPacket&) override;
    bool SupportsWorkerCommands() const override { return true; }
    void SetWorkerRecordingEnabled(bool enabled) override
    { m_workerRecordingEnabled = enabled; }
    void SubmitWorkerCommands() override;
    Engine::Graphics::FrameTimingTelemetry GetFrameTimingTelemetry() const override
    { return m_frameTelemetry; }
    double GetLastQueueSubmissionMilliseconds() const override
    { return m_core.GetLastQueueSubmissionMilliseconds(); }
    double GetLastPresentationMilliseconds() const override
    { return m_core.GetLastPresentationMilliseconds(); }
private:
    std::string m_graphicsDevice = "Auto";
    void RecordSceneCapture();
    void DestroySceneCapture();
    void BeginMainRenderPass(const float color[4]);
    VulkanRenderCore m_core;
    std::unique_ptr<VulkanGraphicsProvider> m_provider;
    VkCommandBuffer m_commandBuffer = VK_NULL_HANDLE;
    VkCommandPool m_workerCommandPools[2]{};
    VkCommandBuffer m_workerCommandBuffers[2]{};
    bool m_workerCommandsReady = false;
    bool m_workerRecordingEnabled = false;
    uint32_t m_width = 0, m_height = 0;
    uint32_t m_renderWidth = 0, m_renderHeight = 0;   // m_width x m_height under m_renderScale
    void UpdateRenderExtent();
    bool m_renderPassActive = false;
    VulkanPostProcess m_postProcess;
    VkBuffer m_captureBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_captureMemory = VK_NULL_HANDLE;
    uint32_t m_captureWidth = 0, m_captureHeight = 0; // size of the last copy
    VkFormat m_captureFormat = VK_FORMAT_UNDEFINED; // swap-chain format copied
    bool m_captureRequested = false;
    float m_clearColor[4] = { 0.1f, 0.1f, 0.1f, 1.0f };
    Engine::Graphics::FrameTimingTelemetry m_frameTelemetry{};
    // Pipelined recording: the recording slot (0 to m_recordSlotCount - 1)
    // handed out last, the submission that last replayed each slot's
    // recording, and the slots recorded but not yet replayed (one at most in
    // practice, two with the game's pipelined frame), in order.
    std::atomic<bool> m_pipelined{false};
    static constexpr uint32_t MaxRecordSlots = 3;
    uint32_t m_recordSlotCount = 2;
    uint32_t m_recordSlot = 1;
    std::atomic<uint64_t> m_recordSlotToken[MaxRecordSlots]{};
    std::mutex m_recordQueueMutex;
    std::deque<uint32_t> m_recordQueue;
    uint32_t m_replayRecordSlot = UINT32_MAX;
};
}
#endif
