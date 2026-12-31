#include "Core/Rendering/SceneRenderer.h"

#include "Core/Rendering/RenderSystem.h"
#include "Core/Rendering/SceneRenderer/Passes/SceneNativeRenderPacket.h"
#include "Core/Rendering/SceneRenderer/Passes/SceneTerrainVirtualTexture.h"
#include "Core/Rendering/SceneRenderer/SceneRendererCaches.h"
#include "Core/Renderers/UIRenderer.h"

namespace Engine::Rendering
{
thread_local bool SceneRenderer::t_shadowPass = false;
thread_local Engine::Graphics::IGraphicsContext* SceneRenderer::t_shadowCascadeContext = nullptr;
thread_local uint32_t SceneRenderer::t_passObjectSlotCount = 0;
thread_local bool SceneRenderer::t_recordingPass = false;
thread_local RenderCpuTimings* SceneRenderer::t_passTimingsOverride = nullptr;
thread_local bool SceneRenderer::t_recordingNativeCommands = false;
thread_local std::function<void()>* SceneRenderer::t_shadowPreparedSignal = nullptr;
thread_local std::function<void()>* SceneRenderer::t_frontHalfSignal = nullptr;
thread_local bool SceneRenderer::t_shareRenderPassBuffers = false;
uint64_t SceneRenderer::FrameSerial() const
{
    if (const auto* constants = RecordingConstants()) return constants->frameSerial;
    const auto* factory = m_graphicsProvider ? m_graphicsProvider->GetContextFactory() : nullptr;
    return factory ? factory->GetPreparedFrameSerial() : 0;
}

uint32_t SceneRenderer::FrameSlot() const
{
    if (const auto* constants = RecordingConstants()) return constants->frameSlot;
    const auto* factory = m_graphicsProvider ? m_graphicsProvider->GetContextFactory() : nullptr;
    return factory ? factory->GetPreparedFrameSlot() : 0;
}

SceneRenderer::SceneRenderer(Scene& scene, IGraphicsProvider* graphicsProvider)
    : m_scene(scene), m_graphicsProvider(graphicsProvider), m_caches(std::make_unique<Caches>())
{
    m_scene.AddObserver(this);
    if (!m_graphicsProvider) return;
    try { Initialize(); }
    catch (...)
    {
        // No destructor runs for an object that was not finished: the scene
        // would call it, and the crash would hide why.
        m_scene.RemoveObserver(this);
        throw;
    }
}

SceneRenderer::~SceneRenderer()
{
    // The camera occlusion job reads frame items owned by this renderer.
    JoinAllEarlyCameraOcclusion();
    m_scene.RemoveObserver(this);
}

RenderSpatialIndex& SceneRenderer::SpatialIndex(uint64_t serial)
{
    return m_caches->renderSpatialIndexSlots[serial & 1u];
}

void SceneRenderer::OnObjectsClearing()
{
    // Recording owns the history (A7); the next camera pass clears it.
    m_screenLodHistoryClearRequested.store(true, std::memory_order_release);
}

void SceneRenderer::OnStructureChanged(Object* owner)
{
    if (owner)
        m_frameLookupDirty.insert(owner);
    else
        m_frameLookupFull = true;
}

void SceneRenderer::OnBackgroundWorkFence()
{
    JoinAllEarlyCameraOcclusion();
}

void SceneRenderer::OnSceneDestroying()
{
    // Destroys this renderer; nothing may touch members afterwards.
    RenderSystem::Release(m_scene);
}
}
