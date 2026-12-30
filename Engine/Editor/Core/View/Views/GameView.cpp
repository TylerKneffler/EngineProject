#include "Editor/Core/View/Views/GameView.h"
#include "Core/Rendering/RenderSystem.h"
#include "Core/Rendering/SceneRenderer.h"
#include "Core/Graphics/GraphicsCommandPacket.h"
#include "Editor/UI/IEditorUi.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Scene/Scene.h"
#include "Core/Graphics/IGraphicsContext.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Editor/Core/View/Focus/WindowFocusHandler.h"
#include <chrono>

namespace Engine::Editor
{
// ---------------------------------------------------------------------------
// Constructor
// ---------------------------------------------------------------------------
GameView::GameView()
{
    // Game view captures the cursor when focused (for gameplay)
    SetCursorBehaviorOnFocus(CursorBehaviorOnFocus::Captured);
}
// ---------------------------------------------------------------------------
// Init
// ---------------------------------------------------------------------------
void GameView::Init(void* device,
                    uint32_t width, uint32_t height,
                    void* srvCpu,
                    void* srvGpu,
                    uint32_t srvSlotIndex,
                    Engine::Scene::Scene* scene,
                    const Engine::Model::ProjectSettings& settings)
{
    View::Init(device, width, height, srvCpu, srvGpu, srvSlotIndex);
    m_scene = scene;
    m_aspectRatioMode  = settings.aspectRatioMode;
    m_gameAspectRatio  = settings.gameAspectRatio;
    m_gameWindowWidth  = settings.gameWindowWidth;
    m_gameWindowHeight = settings.gameWindowHeight;
    m_letterboxColor   = settings.letterboxColor;
}

// ---------------------------------------------------------------------------
// DrawPanel
// ---------------------------------------------------------------------------
void GameView::DrawPanel(IEditorUi& ui)
{
    if (m_focusOnNextDraw)
    {
        ui.FocusWindow(m_title.c_str());
        m_focusOnNextDraw = false;
    }
    const bool windowVisible = ui.BeginViewportWindow(m_title.c_str(), &m_open);
    SetPanelVisible(windowVisible);
    const bool focused = ui.IsWindowFocused();
    if (m_scene && (!windowVisible || !m_open || !focused))
        m_scene->SetGameplayInputEnabled(false);
    if (windowVisible && focused && OnFocused) OnFocused();
    if (!windowVisible && OnHidden) OnHidden();
    if (windowVisible)
    {
        const float targetAspect = m_aspectRatioMode == Engine::Model::ProjectSettings::AspectRatioMode::Free ? 0.f :
            (m_aspectRatioMode == Engine::Model::ProjectSettings::AspectRatioMode::Locked ? m_gameAspectRatio :
             static_cast<float>(m_gameWindowWidth) / static_cast<float>(m_gameWindowHeight));
        const auto input = ui.Viewport(GetUiTextureHandle(), targetAspect,
            {m_letterboxColor.r,m_letterboxColor.g,m_letterboxColor.b,m_letterboxColor.a});
        RequestRenderSize(input.available.x, input.available.y);
        SetScreenRect(input.screenMin, input.screenMax);
        if (m_scene && focused)
        {
            m_scene->SetGameplayInputAnchor({
                (input.screenMin.x + input.screenMax.x) * 0.5f,
                (input.screenMin.y + input.screenMax.y) * 0.5f });
            if (input.hovered && input.leftClicked)
                m_scene->SetGameplayInputEnabled(true);
        }
        if (m_scene)
            Engine::Rendering::RenderSystem::For(*m_scene).SetUiPointerInput(input.mousePosInViewport.x,
                input.mousePosInViewport.y, input.available.x, input.available.y,
                input.hovered, input.leftHeld);
        EditorUiVec2 available = input.available;
        if (available.x > 1.f && available.y > 1.f)
        {
            EditorUiVec2 viewportSize = available, viewportPos{};

            // Update the aspect ratio used for the projection matrix.
            m_aspect = viewportSize.x / viewportSize.y;

            // Draw letterbox/pillarbox background if the viewport doesn't fill the panel.
            if (viewportSize.x < available.x || viewportSize.y < available.y)
            {
            }

        }
    }
    else if (m_scene)
    {
        // Suppress native editor-window coordinates while the embedded game
        // surface is hidden or collapsed.
        Engine::Rendering::RenderSystem::For(*m_scene).SetUiPointerInput(0.f, 0.f, 1.f, 1.f, false, false);
    }
    ui.EndWindow();
}

// ---------------------------------------------------------------------------
// Render3D
// ---------------------------------------------------------------------------
// The drawn image's own shape: a capture of a given size differs from the panel.
float GameView::RenderAspect() const
{
    return GetWidth() && GetHeight() ? float(GetWidth()) / float(GetHeight()) : m_aspect;
}

void GameView::Render3D(void* cmd)
{
    if (!m_scene)
        return;
    ApplyInternalRenderScale();

    Engine::Components::Camera* gameCamera = m_scene->FindGameCamera();
    if (!gameCamera)
        gameCamera = m_scene->editorCamera.GetComponent<Engine::Components::Camera>();
    if (!gameCamera)
        return;

    auto* graphicsProvider = m_scene->GetGraphicsProvider();
    if (!graphicsProvider)
        return;

    auto* factory = graphicsProvider->GetContextFactory();
    if (!factory)
        return;

    factory->SetCommandBuffer(cmd);
    auto ctx = factory->CreateContext();
    if (ctx)
    {
        auto& renderSystem = Engine::Rendering::RenderSystem::For(*m_scene);
        renderSystem.SetUiDrawnAsOverlay(DrawsUiAsOverlay());
        renderSystem.Render(ctx.get(), RenderAspect(), gameCamera, false,
            GetRenderWidth(), GetRenderHeight());
        renderSystem.SetUiDrawnAsOverlay(false);
    }
}

bool GameView::DrawsUiAsOverlay() const
{
    return m_scene && m_scene->GetGraphicsProvider() &&
        Engine::Rendering::RenderSystem::For(*m_scene).SupportsUiOverlay();
}

void GameView::RenderOverlay3D(void* cmd)
{
    if (!m_scene || !DrawsUiAsOverlay()) return;
    auto* factory = m_scene->GetGraphicsProvider()->GetContextFactory();
    if (!factory) return;
    factory->SetCommandBuffer(cmd);
    if (auto ctx = factory->CreateContext())
        Engine::Rendering::RenderSystem::For(*m_scene).RenderUiOverlay(ctx.get(), GetWidth(), GetHeight());
}

void GameView::RecordRenderCommands(Engine::Graphics::GraphicsCommandPacket& shadow,
    Engine::Graphics::GraphicsCommandPacket& color,
    const Engine::Rendering::SceneRenderer::NativeRenderPacket* packet, RecordingTimings* timings,
    Engine::Graphics::GraphicsCommandPacket* overlay)
{
    using Clock=std::chrono::steady_clock;
    const auto started=Clock::now();
    if (!m_scene) return;
    auto* camera = m_scene->FindGameCamera();
    if (!camera) camera = m_scene->editorCamera.GetComponent<Engine::Components::Camera>();
    if (!camera) return;
    ApplyInternalRenderScale();
    auto& renderSystem = Engine::Rendering::RenderSystem::For(*m_scene);
    // As the standalone game: UI goes on the composed view, not into color;
    // its draw list is built here (owner thread), the overlay replays it.
    const bool uiOverlay = overlay && DrawsUiAsOverlay();
    const auto uiDrawList = uiOverlay ? renderSystem.PrepareUiOverlay(GetWidth(), GetHeight()) : nullptr;
    const auto setupEnd=Clock::now();
    renderSystem.Render(&shadow, RenderAspect(), camera, false, GetRenderWidth(), GetRenderHeight(), true, packet);
    const auto shadowEnd=Clock::now();
    renderSystem.SetUiDrawnAsOverlay(uiOverlay);
    renderSystem.Render(&color, RenderAspect(), camera, false, GetRenderWidth(), GetRenderHeight(), false, packet);
    renderSystem.SetUiDrawnAsOverlay(false);
    if (uiOverlay)
        renderSystem.RecordUiOverlay(overlay, GetWidth(), GetHeight(), uiDrawList.get());
    if(timings) {
        timings->setupMs=std::chrono::duration<double,std::milli>(setupEnd-started).count();
        timings->shadowMs=std::chrono::duration<double,std::milli>(shadowEnd-setupEnd).count();
        timings->colorMs=std::chrono::duration<double,std::milli>(Clock::now()-shadowEnd).count();
    }
}

void GameView::RenderShadow3D(void* cmd)
{
    if (!m_scene || !m_scene->GetGraphicsProvider()) return;
    Engine::Components::Camera* camera = m_scene->FindGameCamera();
    if (!camera)
        camera = m_scene->editorCamera.GetComponent<Engine::Components::Camera>();
    if (!camera) return;
    auto* factory = m_scene->GetGraphicsProvider()->GetContextFactory();
    factory->SetCommandBuffer(cmd);
    auto ctx = factory->CreateContext();
    if (ctx)
        Engine::Rendering::RenderSystem::For(*m_scene).Render(ctx.get(), RenderAspect(), camera, false,
            GetRenderWidth(), GetRenderHeight(), true);
}

// ---------------------------------------------------------------------------
// CalculateGameViewport
// ---------------------------------------------------------------------------
static void CalculateGameViewport(EditorUiVec2 availableSize, EditorUiVec2& outViewportSize, EditorUiVec2& outViewportPos,
    Engine::Model::ProjectSettings::AspectRatioMode mode, float lockedAspect, uint32_t windowWidth, uint32_t windowHeight)
{
    outViewportPos = {0.f, 0.f};

    switch (mode)
    {
        case Engine::Model::ProjectSettings::AspectRatioMode::Free:
        {
            outViewportSize = availableSize;
            break;
        }

        case Engine::Model::ProjectSettings::AspectRatioMode::Locked:
        {
            float availableAspect = availableSize.x / availableSize.y;
            if (availableAspect > lockedAspect)
            {
                outViewportSize.y = availableSize.y;
                outViewportSize.x = availableSize.y * lockedAspect;
                outViewportPos.x = (availableSize.x - outViewportSize.x) * 0.5f;
            }
            else
            {
                outViewportSize.x = availableSize.x;
                outViewportSize.y = availableSize.x / lockedAspect;
                outViewportPos.y = (availableSize.y - outViewportSize.y) * 0.5f;
            }
            break;
        }

        case Engine::Model::ProjectSettings::AspectRatioMode::Hardcoded:
        {
            float gameAspect = static_cast<float>(windowWidth) / static_cast<float>(windowHeight);
            float availableAspect = availableSize.x / availableSize.y;
            if (availableAspect > gameAspect)
            {
                outViewportSize.y = availableSize.y;
                outViewportSize.x = availableSize.y * gameAspect;
                outViewportPos.x = (availableSize.x - outViewportSize.x) * 0.5f;
            }
            else
            {
                outViewportSize.x = availableSize.x;
                outViewportSize.y = availableSize.x / gameAspect;
                outViewportPos.y = (availableSize.y - outViewportSize.y) * 0.5f;
            }
            break;
        }
    }
}
}

float Engine::Editor::GameView::EffectiveRenderScale() const
{
    return m_scene ? std::clamp(m_scene->settings.renderScale * m_scene->settings.graphicsQuality.Resolve().renderScale, .5f, 1.f) : 1.f;
}
