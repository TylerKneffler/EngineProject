#pragma once
#include "pch.h"
#include "Core/Renderers/IEditorRenderer.h"
#include "Core/Renderers/DX12/DX12GraphicsProvider.h"
#include <vector>
#include <memory>

// ---------------------------------------------------------------------------
// DX12EditorRenderer
//
// Concrete implementation of IEditorRenderer using DirectX 12.
//
// An on-demand renderer for the editor. Unlike DX12GameRenderer, which redraws
// every tick unconditionally, this renderer only submits GPU work when something
// has actually changed (a dirty flag). This keeps the editor idle on the CPU
// and GPU when the user is not interacting.
//
// ---- Key differences from DX12GameRenderer ----
//
//   Present mode
//     Game:   Present(0, DXGI_PRESENT_ALLOW_TEARING) — uncapped, no vsync.
//     Editor: Present(0, optional tearing), only when dirty.
//
//   Dirty flag
//     Call MarkDirty() whenever the display needs updating — on resize, input,
//     property changes, scene edits, etc. RenderIfNeeded() is a no-op until
//     then, so the GPU sits completely idle between interactions.
//
//   Public API
//     BeginFrame / Clear / EndFrame are private; only RenderIfNeeded() is
//     exposed. This prevents callers from forgetting to balance Begin/End and
//     makes the dirty-gate the single point of control.
//
// ---- Typical usage in the editor main loop ----
//
//   window->OnResize = [&](uint32_t w, uint32_t h) {
//       renderer->Resize(w, h);
//       renderer->MarkDirty();
//   };
//
//   window->OnUpdate = [&]() {
//       renderer->RenderIfNeeded([&]() {
//           renderer->Clear(0.18f, 0.18f, 0.18f);   // draw editor panels here
//       });
//   };
// ---------------------------------------------------------------------------

namespace Engine::Renderers
{
class DX12EditorRenderer : public IEditorRenderer
{
public:
    explicit DX12EditorRenderer(std::string graphicsDevice = "Auto")
        : m_graphicsDevice(std::move(graphicsDevice)) {}
    ~DX12EditorRenderer();

    // IRenderer interface
    bool Init(void* hwnd, uint32_t width, uint32_t height) override;
    void Resize(uint32_t width, uint32_t height) override;
    uint32_t GetWidth() const override { return m_width; }
    const char* GetBackendName() const override { return "dx12"; }
    std::string GetGraphicsDeviceName() const override { return m_actualGraphicsDeviceName; }
    uint32_t GetHeight() const override { return m_height; }
    void Clear(float r, float g, float b, float a = 1.0f) override;
    Engine::Graphics::IGraphicsProvider* GetGraphicsProvider() override;
    void WaitIdle() override { FlushGPU(); }
    bool SupportsFrameCompletion() const override { return true; }
    uint64_t GetSubmittedFrameToken() const override { return m_fenceValue; }
    std::optional<uint64_t> GetSubmittedFrameCount() const override { return m_submittedFrameCount; }
    bool IsFrameComplete(uint64_t token) override
    { return !token || (m_fence && m_fence->GetCompletedValue() >= token); }
    void WaitForFrame(uint64_t token) override;

    // IEditorRenderer interface
    void MarkDirty() override { m_dirty = true; }
    bool IsDirty() const override { return m_dirty; }
    void SetUiRenderHooks(EditorUiRenderHooks hooks) override { m_uiHooks = std::move(hooks); }
    void RenderIfNeeded(std::function<void()> drawFn = nullptr) override;
    double GetLastPresentationMilliseconds() const override { return m_lastPresentMilliseconds; }
    double GetLastQueueSubmissionMilliseconds() const override { return m_lastQueueSubmissionMilliseconds; }
    std::pair<std::pair<void*, void*>, uint32_t> AllocateSrvSlot() override;
    void FreeSrvSlot(uint32_t slotIndex) override;
    bool CanAllocateSrvSlot() const override;
    uint32_t GetAvailableSrvSlots() const override;
    void* GetNativeDeviceHandle() const override { return m_device.Get(); }
    std::unique_ptr<IView> CreateViewBackend() override;
    void* GetCurrentCommandBuffer() const override { return m_commandList.Get(); }
    void* GetCurrentRenderTargetHandle() const override;  // returns &m_currentRTVHandle

    // ---------- D3D12-specific accessors (for internal use) ----------
    ID3D12Device*              GetDevice()      const { return m_device.Get(); }
    ID3D12GraphicsCommandList* GetCommandList() const { return m_commandList.Get(); }
    ID3D12CommandQueue*        GetCommandQueue() const { return m_commandQueue.Get(); }
    ID3D12DescriptorHeap*      GetUiDescriptorHeap() const { return m_srvHeap.Get(); }
    D3D12_CPU_DESCRIPTOR_HANDLE GetCurrentRTV() const;

    // Returns CPU and GPU descriptor handles for the given slot in the
    // shader-visible SRV heap. Slot 0 is reserved for the UI package;
    // additional slots (1, 2, …) are available for scene textures etc.
    std::pair<D3D12_CPU_DESCRIPTOR_HANDLE, D3D12_GPU_DESCRIPTOR_HANDLE>
        GetSrvSlot(uint32_t slot) const;

    // Number of back-buffer slots (double-buffering). Declared before member
    // arrays that use it as a size.
    static constexpr uint32_t FRAME_COUNT = 2;
    static constexpr uint32_t UI_TEXTURE_SRV_SLOTS = 16384;

private:
    // These are kept private so all rendering is gated through RenderIfNeeded.
    void BeginFrame();
    void EndFrame();

    void CreateDevice();
    void CreateCommandObjects();
    void CreateSwapChain(HWND hwnd, uint32_t width, uint32_t height);
    void CreateRTVHeap();
    void CreateRenderTargets();
    void FlushGPU();

    // -- Core device objects --
    ComPtr<ID3D12Device>              m_device;
    ComPtr<IDXGIFactory6>             m_factory;
    ComPtr<IDXGISwapChain3>           m_swapChain;

    // -- Command objects --
    ComPtr<ID3D12CommandQueue>        m_commandQueue;
    ComPtr<ID3D12CommandAllocator>    m_commandAllocators[FRAME_COUNT];
    ComPtr<ID3D12GraphicsCommandList> m_commandList;

    // -- Render targets --
    ComPtr<ID3D12DescriptorHeap>      m_rtvHeap;
    ComPtr<ID3D12Resource>            m_renderTargets[FRAME_COUNT];
    uint32_t                          m_rtvDescriptorSize = 0;

    // -- Synchronisation --
    ComPtr<ID3D12Fence>               m_fence;
    HANDLE                            m_fenceEvent  = nullptr;
    uint64_t                          m_fenceValue  = 0;

    // -- Root signature --
    ComPtr<ID3D12RootSignature>       m_rootSignature;
    uint64_t                          m_fenceValues[FRAME_COUNT]{};

    // Shared shader-visible descriptors used by UI and editor view textures.
    ComPtr<ID3D12DescriptorHeap> m_srvHeap;

    // Cached current-frame RTV handle (stable address for GetCurrentRenderTargetHandle)
    D3D12_CPU_DESCRIPTOR_HANDLE m_currentRTVHandle{};

    // Cached current-frame RTV pointer (used by GetCurrentRenderTargetHandle)
    SIZE_T m_currentRTVPtr = 0;

    // -- SRV slot management --
    std::vector<uint32_t> m_freeSrvSlots;  // available slots for views
    uint32_t m_srvDescriptorSize = 0;

    // -- Viewport / scissor --
    D3D12_VIEWPORT                    m_viewport{};
    D3D12_RECT                        m_scissorRect{};

    uint32_t m_frameIndex = 0;
    uint32_t m_width      = 0;
    uint32_t m_height     = 0;

    // Initialized true so the very first call to RenderIfNeeded always draws.
    uint64_t m_submittedFrameCount = 0;
    double m_lastPresentMilliseconds = 0.0;
    double m_lastQueueSubmissionMilliseconds = 0.0;
    bool m_dirty = true;
    std::string m_graphicsDevice = "Auto";
    std::string m_actualGraphicsDeviceName = "unknown";
    bool m_tearingSupported = false;

    // Graphics provider for shader compilation, buffer creation, pipeline building
    std::unique_ptr<D3D12GraphicsProvider> m_graphicsProvider;
    EditorUiRenderHooks m_uiHooks;
};
}
