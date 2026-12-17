#pragma once
#include "Core/Renderers/IView.h"
#include "Editor/Core/View/IEditorPanel.h"
#include "Editor/UI/IEditorUi.h"
#include <memory>
#include <functional>

namespace Engine::Editor
{
// ---------------------------------------------------------------------------
// View — Graphics-agnostic base for editor panels
//
// Derives from IView for API-neutral interface and IEditorPanel for
// panel management. Composes an IView backend for offscreen rendering.
// Subclasses (SceneView, GameView) override DrawPanel() and Render3D().
// The backend implementation is provided by the active renderer.
// ---------------------------------------------------------------------------
class View : public IEditorPanel
{
public:
    struct RecordingTimings { double setupMs=0, shadowMs=0, colorMs=0; };
    View();
    virtual ~View();

    // Inject graphics backend implementation created by the renderer.
    void SetViewBackend(std::unique_ptr<::Engine::Renderers::IView> viewBackend);

    // A graphics-backed panel owns an offscreen target even while its docked
    // tab is hidden. Rendering can skip the hidden target separately.
    bool NeedsRender() const override { return true; }
    bool IsRenderVisible() const { return m_panelVisible; }
    bool ConsumeVisibilityChanged()
    {
        const bool changed = m_visibilityChanged;
        m_visibilityChanged = false;
        return changed;
    }
    bool ConsumeRenderSizeChanged()
    {
        const bool changed = m_renderSizeChanged;
        m_renderSizeChanged = false;
        return changed;
    }

    // Initialize offscreen rendering resources
    // device: opaque graphics device handle
    // srvCpu/srvGpu: opaque descriptor handles
    // srvSlotIndex: heap slot identifier
    void Init(void* device,
              uint32_t width, uint32_t height,
              void* srvCpu, void* srvGpu,
              uint32_t srvSlotIndex = 0);

    // Resize rendering targets
    // device: opaque graphics device handle
    void Resize(void* device, uint32_t width, uint32_t height);
    void ApplyRequestedRenderSize(void* device);
    // Keep benchmark targets independent of dock layout and window resizing.
    // Pass zero dimensions to resume normal viewport sizing.
    void SetFixedRenderSize(void* device, uint32_t width, uint32_t height);
    // Where the panel drew the image last, in desktop pixels.
    struct ScreenRect { float left = 0.f, top = 0.f, right = 0.f, bottom = 0.f; };
    const ScreenRect& GetScreenRect() const { return m_screenRect; }

    // Render to offscreen target with custom drawing function
    // cmdList: opaque graphics command list handle
    // mainRtv: opaque main render target handle
    // drawFn: callback for scene rendering
    // overlayFn: screen-space UI on the composed view (IView::Render).
    void Render(void* cmdList, void* mainRtv,
                std::function<void(void*)> drawFn = nullptr,
                std::function<void(void*)> preDrawFn = nullptr,
                std::function<void(void*)> overlayFn = nullptr);

    // IView::ShareSceneTargets.
    void ShareSceneTargets(Engine::Graphics::IGraphicsContextFactory* factory, bool share)
    { if (m_viewBackend) m_viewBackend->ShareSceneTargets(factory, share); }
    void SetClearColor(float r, float g, float b, float a = 1.0f);

    // Query rendering target properties
    float    GetAspect() const;
    uint32_t GetWidth()  const;
    uint32_t GetHeight() const;
    // Scene size: GetWidth/Height under the backend's internal render scale
    // (views that render like the game, RendersLikeGame).
    uint32_t GetRenderWidth()  const;
    uint32_t GetRenderHeight() const;
    void*    GetUiTextureHandle() const;

    // SRV slot index for resource cleanup
    uint32_t GetSrvSlotIndex() const;

    // The view image for captures: IView::RequestPixels and TakePixels.
    void RequestPixels() { if (m_viewBackend) m_viewBackend->RequestPixels(); }
    bool HasPixels() const { return m_viewBackend && m_viewBackend->HasPixels(); }
    bool TakePixels(std::vector<uint8_t>& rgba, uint32_t& width, uint32_t& height)
    { return m_viewBackend && m_viewBackend->TakePixels(rgba, width, height); }

    // DrawPanel is implemented against the package-neutral UI facade.
    virtual void DrawPanel(IEditorUi& ui) = 0;

    // Render3D — implemented by subclasses to record scene rendering commands
    // cmd: opaque graphics command list handle
    virtual void Render3D(void* cmd) = 0;
    virtual void RenderShadow3D(void* cmd) = 0;

protected:
    virtual float EffectiveRenderScale() const { return 1.f; }
    // True: the view renders as the standalone game does: the view image
    // keeps the panel size, render scale is the backend's internal one
    // (scene upscaled in post-processing, DX12 only, as in the game), and
    // screen-space UI is drawn after post-processing. False: the whole view
    // image shrinks with the render scale (editor views).
    virtual bool RendersLikeGame() const { return false; }
    // RendersLikeGame views: pass the current render scale to the backend
    // (it changes with auto quality between resizes).
    void ApplyInternalRenderScale()
    { if (RendersLikeGame() && m_viewBackend) m_viewBackend->SetRenderScale(EffectiveRenderScale()); }
    void RequestRenderSize(float width, float height);
    void SetScreenRect(const EditorUiVec2& minimum, const EditorUiVec2& maximum)
    { m_screenRect = { minimum.x, minimum.y, maximum.x, maximum.y }; }
    void SetPanelVisible(bool visible)
    {
        if (m_panelVisible != visible) m_visibilityChanged = true;
        m_panelVisible = visible;
    }
private:
    bool m_panelVisible = true;
    bool m_visibilityChanged = false;
    std::unique_ptr<::Engine::Renderers::IView> m_viewBackend;  // Graphics API implementation
    uint32_t m_requestedWidth = 0;
    uint32_t m_requestedHeight = 0;
    bool m_renderSizeChanged = false;
    ScreenRect m_screenRect;
    uint32_t m_freeWidth = 0, m_freeHeight = 0;     // the last size asked for without a fixed one
    uint32_t m_fixedWidth = 0;
    uint32_t m_fixedHeight = 0;
};
}
