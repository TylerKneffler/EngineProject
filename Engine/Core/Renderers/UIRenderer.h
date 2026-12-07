#pragma once
#include "Core/Graphics/IGraphicsContext.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/UI/UIDrawList.h"
#include <memory>

namespace Engine::Scene { class Scene; }
namespace Engine::Rendering { class SceneRenderer; }
namespace Engine::Core { struct NativeInputSnapshot; }

namespace Engine::Renderers
{
class UIRenderer
{
public:
    UIRenderer();
    ~UIRenderer();

    void Initialize(Engine::Graphics::IGraphicsProvider* graphicsProvider);
    // Owner thread (preparation): resolves the layout of the renderer's scene
    // and builds its UI as a draw list (null when the scene has no UI).
    // viewportPixelHeight: height of the target in pixels; text is rasterized
    // and placed for it (0: canvas units, as before). updateInteraction:
    // also feeds the pointer to the buttons (hover/press state).
    std::shared_ptr<const Engine::UI::UIDrawList> BuildDrawList(Engine::Rendering::SceneRenderer& renderer,
        float viewportAspect, float viewportPixelHeight, bool updateInteraction);
    // Any thread (recording): draws a list; reads nothing from the scene.
    // presentationTarget: draws on the presented 8-bit image after
    // post-processing (IGameRenderer::SetOverlayCommands) with the output
    // pipelines; false draws into the HDR scene target.
    void Replay(Engine::Graphics::IGraphicsContext* context, const Engine::UI::UIDrawList& list,
        bool presentationTarget);
    // Build and replay at once (owner thread; immediate paths).
    void Render(Engine::Rendering::SceneRenderer& renderer, Engine::Graphics::IGraphicsContext* context,
        float viewportAspect, float viewportPixelHeight = 0.f, bool presentationTarget = false,
        bool updateInteraction = true);
    bool SupportsPresentationTarget() const;
    // Native game button callbacks execute during the simulation tick.
    static void UpdateNativeInteraction(Engine::Scene::Scene& scene,
        const Engine::Core::NativeInputSnapshot& input);
    // Supplies pointer coordinates relative to an embedded render surface (for
    // example the editor Game panel). This overrides native-window polling.
    void SetPointerInput(float x, float y, float viewportWidth,
        float viewportHeight, bool hovered, bool mouseDown);
    bool IsReady() const;
    bool CaptureEmbeddedPointer(Engine::Core::NativeInputSnapshot& input) const;

private:
    struct Impl;
    Impl* m_impl = nullptr;
};
}
