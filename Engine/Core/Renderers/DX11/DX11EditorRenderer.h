#pragma once
#include "Core/Renderers/IEditorRenderer.h"
#include "Core/Renderers/DX11/DX11GraphicsProvider.h"
#include <wrl/client.h>
#include <d3d11.h>
#include <dxgi.h>
#include <vector>
#include <deque>

namespace Engine::Renderers
{
class DX11EditorRenderer : public IEditorRenderer
{
public:
    explicit DX11EditorRenderer(std::string graphicsDevice = "Auto")
        : m_graphicsDevice(std::move(graphicsDevice)) {}
    ~DX11EditorRenderer() override;
    bool Init(void* hwnd, uint32_t width, uint32_t height) override;
    void Resize(uint32_t width, uint32_t height) override;
    uint32_t GetWidth() const override { return m_width; }
    const char* GetBackendName() const override { return "dx11"; }
    std::string GetGraphicsDeviceName() const override;
    uint32_t GetHeight() const override { return m_height; }
    void Clear(float r, float g, float b, float a = 1.0f) override;
    Engine::Graphics::IGraphicsProvider* GetGraphicsProvider() override { return m_graphicsProvider.get(); }
    void MarkDirty() override { m_dirty = true; }
    bool IsDirty() const override { return m_dirty; }
    void SetUiRenderHooks(EditorUiRenderHooks hooks) override { m_uiHooks = std::move(hooks); }
    void RenderIfNeeded(std::function<void()> drawFn = nullptr) override;
    void WaitIdle() override;
    bool SupportsFrameCompletion() const override { return true; }
    uint64_t GetSubmittedFrameToken() const override { return m_submittedFrameToken; }
    std::optional<uint64_t> GetSubmittedFrameCount() const override { return m_submittedFrameToken; }
    bool IsFrameComplete(uint64_t token) override;
    void WaitForFrame(uint64_t token) override;
    std::pair<std::pair<void*, void*>, uint32_t> AllocateSrvSlot() override;
    void FreeSrvSlot(uint32_t slotIndex) override;
    bool CanAllocateSrvSlot() const override { return !m_freeSrvSlots.empty(); }
    uint32_t GetAvailableSrvSlots() const override { return static_cast<uint32_t>(m_freeSrvSlots.size()); }
    void* GetNativeDeviceHandle() const override { return m_device.Get(); }
    std::unique_ptr<IView> CreateViewBackend() override;
    void* GetCurrentCommandBuffer() const override { return m_context.Get(); }
    void* GetCurrentRenderTargetHandle() const override { return m_rtv.Get(); }
    ID3D11Device* GetDevice() const { return m_device.Get(); }
    ID3D11DeviceContext* GetDeviceContext() const { return m_context.Get(); }
    double GetLastUiRenderMilliseconds() const { return m_lastUiRenderMilliseconds; }
    double GetLastPresentMilliseconds() const { return m_lastPresentMilliseconds; }
    double GetLastPresentationMilliseconds() const override { return m_lastPresentMilliseconds; }
    double GetLastQueueSubmissionMilliseconds() const override { return m_lastQueueSubmissionMilliseconds; }
    double GetLastPrepareFrameMilliseconds() const { return m_lastPrepareFrameMilliseconds; }
    double GetLastBeginUiMilliseconds() const { return m_lastBeginUiMilliseconds; }
    double GetLastRenderSetupMilliseconds() const { return m_lastRenderSetupMilliseconds; }
    void SetGpuTimingEnabled(bool enabled) { m_gpuTimingEnabled = enabled; }

private:
    std::string m_graphicsDevice = "Auto";
    void CreateRenderTarget();

    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> m_context;
    Microsoft::WRL::ComPtr<IDXGISwapChain> m_swapChain;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_rtv;
    std::unique_ptr<D3D11GraphicsProvider> m_graphicsProvider;
    std::vector<uint32_t> m_freeSrvSlots;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    bool m_dirty = true;
    bool m_allowTearing = false;
    UINT m_swapChainFlags = 0;
    EditorUiRenderHooks m_uiHooks;
    double m_lastUiRenderMilliseconds = 0.0;
    double m_lastPresentMilliseconds = 0.0;
    double m_lastQueueSubmissionMilliseconds = 0.0;
    double m_lastPrepareFrameMilliseconds = 0.0;
    double m_lastBeginUiMilliseconds = 0.0;
    double m_lastRenderSetupMilliseconds = 0.0;
    bool m_gpuTimingEnabled = false;
    uint64_t m_submittedFrameToken = 0, m_completedFrameToken = 0;
    std::deque<std::pair<uint64_t, Microsoft::WRL::ComPtr<ID3D11Query>>> m_frameCompletionQueries;
};
}
