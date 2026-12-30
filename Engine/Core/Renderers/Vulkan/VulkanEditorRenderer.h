#pragma once
#if defined(ENGINE_VULKAN_ENABLED)
#include "Core/Renderers/IEditorRenderer.h"
#include "Core/Renderers/Vulkan/VulkanRenderCore.h"
#include "Core/Renderers/Vulkan/VulkanGraphicsProvider.h"
#include <vector>


namespace Engine::Renderers
{
class VulkanEditorRenderer : public IEditorRenderer
{
public:
    explicit VulkanEditorRenderer(std::string graphicsDevice = "Auto")
        : m_graphicsDevice(std::move(graphicsDevice)) {}
    ~VulkanEditorRenderer() override;
    bool Init(void* hwnd, uint32_t width, uint32_t height) override;
    void Resize(uint32_t width, uint32_t height) override;
    uint32_t GetWidth() const override { return m_width; }
    const char* GetBackendName() const override { return "vulkan"; }
    std::string GetGraphicsDeviceName() const override { return m_core.GetPhysicalDeviceName(); }
    uint32_t GetHeight() const override { return m_height; }
    void Clear(float r, float g, float b, float a = 1.0f) override;
    Engine::Graphics::IGraphicsProvider* GetGraphicsProvider() override { return m_provider.get(); }
    void WaitIdle() override { m_core.WaitIdle(); }
    bool SupportsFrameCompletion() const override { return true; }
    uint64_t GetSubmittedFrameToken() const override { return m_core.GetSubmittedFrameToken(); }
    std::optional<uint64_t> GetSubmittedFrameCount() const override { return m_core.GetSubmittedFrameToken(); }
    bool IsFrameComplete(uint64_t token) override { return m_core.IsFrameComplete(token); }
    void MarkDirty() override { m_dirty = true; }
    bool IsDirty() const override { return m_dirty; }
    void SetUiRenderHooks(EditorUiRenderHooks hooks) override { m_uiHooks = std::move(hooks); }
    void SetUiTextureHooks(EditorUiTextureHooks hooks) override;
    bool RequestWindowPicture(void* window) override { m_core.Picture().Request(window); m_dirty = true; return true; }
    bool TakeWindowPicture(std::vector<uint8_t>& rgba, uint32_t& width, uint32_t& height) override;
    void RenderIfNeeded(std::function<void()> drawFn = nullptr) override;
    double GetLastPresentationMilliseconds() const override
    { return m_lastPresentationMilliseconds; }
    double GetLastQueueSubmissionMilliseconds() const override
    { return m_lastQueueSubmissionMilliseconds; }
    std::pair<std::pair<void*, void*>, uint32_t> AllocateSrvSlot() override;
    void FreeSrvSlot(uint32_t slot) override;
    bool CanAllocateSrvSlot() const override { return !m_freeSlots.empty(); }
    uint32_t GetAvailableSrvSlots() const override { return static_cast<uint32_t>(m_freeSlots.size()); }
    void* GetNativeDeviceHandle() const override { return const_cast<VulkanViewDeviceContext*>(&m_viewContext); }
    std::unique_ptr<IView> CreateViewBackend() override;
    void* GetCurrentCommandBuffer() const override { return reinterpret_cast<void*>(m_commandBuffer); }
    void* GetCurrentRenderTargetHandle() const override { return nullptr; }
    VulkanRenderCore& GetRenderCore() { return m_core; }
private:
    std::string m_graphicsDevice = "Auto";
    VulkanRenderCore m_core;
    VulkanViewDeviceContext m_viewContext{};
    std::unique_ptr<VulkanGraphicsProvider> m_provider;
    std::vector<uint32_t> m_freeSlots;
    VkCommandBuffer m_commandBuffer = VK_NULL_HANDLE;
    float m_clearColor[4] = { 0.18f, 0.18f, 0.18f, 1.0f };
    uint32_t m_width = 0, m_height = 0;
    bool m_dirty = true;
    double m_lastPresentationMilliseconds = 0.0;
    double m_lastQueueSubmissionMilliseconds = 0.0;
    EditorUiRenderHooks m_uiHooks;
};
}
#endif
