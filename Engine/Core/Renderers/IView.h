#pragma once
#include <functional>
#include <cstdint>
#include <vector>

namespace Engine::Graphics { class IGraphicsContextFactory; }

namespace Engine::Renderers
{
// Forward declaration - editor UI interface (no dependency from Core layer)
class IEditorPanel;

// ---------------------------------------------------------------------------
// IView — Graphics-agnostic interface for offscreen rendered editor panels
//
// Abstracts offscreen rendering for editor views (SceneView, GameView, etc).
// The view owns:
//   - An offscreen render target texture
//   - A depth buffer
//   - texture registration for display by the selected editor UI
//
// Graphics API specifics (D3D12, Vulkan, Metal) are hidden from public API.
// All handles are opaque void* pointers.
//
// Note: View class will implement both IView (graphics API) and IEditorPanel
// (editor UI) to provide complete panel functionality.
// ---------------------------------------------------------------------------
class IView
{
public:
    virtual ~IView() = default;

    // Initialize offscreen rendering resources
    // device: opaque graphics device handle
    // srvCpu/srvGpu: opaque descriptor handle values for shader resource view
    // srvSlotIndex: identifies the heap slot for cleanup
    virtual void Init(void* device,
                      uint32_t width, uint32_t height,
                      void* srvCpu, void* srvGpu,
                      uint32_t srvSlotIndex = 0) = 0;

    // Resize rendering targets
    // device: opaque graphics device handle
    virtual void Resize(void* device, uint32_t width, uint32_t height) = 0;

    // Render to offscreen target, then transition back to SRV
    // cmdList: opaque graphics command list handle
    // mainRtv: opaque main render target handle (restored after rendering)
    // drawFn: callback function invoked between clear and transition operations
    virtual void Render(void* cmdList, void* mainRtv,
                        std::function<void(void*)> drawFn = nullptr,
                        std::function<void(void*)> preDrawFn = nullptr,
                        std::function<void(void*)> overlayFn = nullptr) = 0;
    // overlayFn: draws on the composed 8-bit view image after post-
    // processing (screen-space UI, as the game's IGameRenderer overlay): no
    // depth, full view viewport; pipelines use SetPresentationTarget.

    // Inside drawFn, around drawing the scene: contexts the factory creates
    // meanwhile can copy this view's depth and colour (ambient occlusion,
    // reflections, reflection probe capture), as the game renderer's can.
    // Vulkan contexts find them by the command buffer.
    virtual void ShareSceneTargets(Engine::Graphics::IGraphicsContextFactory*, bool /*share*/) {}

    // Configure the colour used when clearing this offscreen view.
    virtual void SetClearColor(float r, float g, float b, float a = 1.0f) = 0;

    // Query dimensions and aspect ratio
    virtual float    GetAspect() const = 0;
    virtual uint32_t GetWidth()  const = 0;
    virtual uint32_t GetHeight() const = 0;
    // Internal render scale (0.5-1), as the game renderer applies it: the
    // view image keeps its size, the scene renders at GetRenderWidth/Height
    // and post-processing upscales it. Backends without upscaling ignore it
    // (their game renderers do too) and render at the full size.
    virtual void SetRenderScale(float) {}
    virtual uint32_t GetRenderWidth()  const { return GetWidth(); }
    virtual uint32_t GetRenderHeight() const { return GetHeight(); }

    // Opaque texture handle consumable by the selected editor UI backend.
    virtual void* GetUiTextureHandle() const = 0;

    // SRV slot index for resource cleanup
    virtual uint32_t GetSrvSlotIndex() const = 0;

    // Reading the view image back (captures). RequestPixels makes the next
    // Render copy the finished image; HasPixels says that a copy was recorded.
    // Call TakePixels after the GPU finished that frame
    // (IEditorRenderer::WaitIdle): tightly packed RGBA8, top row first.
    void RequestPixels() { m_pixelsRequested = true; m_pixelsRecorded = false; }
    bool HasPixels() const { return m_pixelsRecorded; }
    virtual bool TakePixels(std::vector<uint8_t>& rgba, uint32_t& width, uint32_t& height) = 0;

protected:
    bool m_pixelsRequested = false;
    bool m_pixelsRecorded = false;
};
}
