#include "Core/Rendering/Textures/TextureResidency.h"
#include <cstdio>
#include "Core/Scene/Scene.h"
#include "Core/Components/Camera/Camera.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <glm/trigonometric.hpp>

namespace Engine::Scene
{
void Scene::Init(Engine::Graphics::IGraphicsProvider* graphicsProvider)
{
    // Components create their own GPU resources through this provider. The
    // scene's renderer (Engine::Rendering::RenderSystem) is created on first
    // use and reads it from here.
    if (!graphicsProvider)
        throw std::runtime_error("Scene::Init requires a non-null graphics provider");
    m_graphicsProvider = graphicsProvider;
    QueueGraphicsPreparation();

    // Set up the default editor camera
    Engine::Components::Camera* editorCameraComponent = editorCamera.AddComponent<Engine::Components::Camera>();
    editorCameraComponent->useTransformRotation = false;
    editorCameraComponent->farPlane = 1000.f;
    SetMode2D(
        settings.dimension == Engine::Model::SceneDimension::TwoD);
}

void Scene::SetMode2D(bool enabled)
{
    settings.dimension = enabled
        ? Engine::Model::SceneDimension::TwoD
        : Engine::Model::SceneDimension::ThreeD;
    if (m_fallbackCameraConfigured && m_mode2D == enabled)
        return;
    m_mode2D = enabled;
    Engine::Components::Camera* camera = editorCamera.GetComponent<Engine::Components::Camera>();
    if (!camera)
        return;
    m_fallbackCameraConfigured = true;
    camera->useTransformRotation = false;
    camera->orthographic = enabled;
    camera->target = { 0.f, 0.f, 0.f };
    camera->up = { 0.f, 1.f, 0.f };
    editorCamera.transform.position = enabled
        ? glm::vec3(0.f, 0.f, -10.f)
        : glm::vec3(0.f, 1.5f, 3.f);
}

void Scene::UpdateWorldReadyGate()
{
    if (!settings.waitForWorldBeforePlay || m_worldReadyLatched)
    {
        m_scriptsHeld = false;
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (m_worldWaitFrames++ == 0)
    {
        m_worldWaitStart = now;
        m_texturesQuietSince = now;
        m_textureUploadsSeen = Engine::Rendering::TextureResidency::Snapshot().uploads;
    }
    // Textures: none uploaded for half a second.
    const uint64_t uploads = Engine::Rendering::TextureResidency::Snapshot().uploads;
    if (uploads != m_textureUploadsSeen) { m_textureUploadsSeen = uploads; m_texturesQuietSince = now; }
    const float quiet = std::chrono::duration<float>(now - m_texturesQuietSince).count();
    bool ready = FindGameCamera() != nullptr && quiet >= .5f;
    const Engine::Core::Component* waitingOn = nullptr;
    for (const auto& object : m_objects)
    {
        if (!object || !object->IsEnabledInHierarchy()) continue;
        for (const auto* component : object->Components)
            if (component && !component->IsReadyForPlay()) { waitingOn = component; break; }
        if (waitingOn) break;
    }
    if (waitingOn) ready = false;
    // Once a second while held: what it waits for.
    if (!ready && m_worldWaitFrames % 60 == 1)
        std::printf("[Play] waiting %.0f s: %s%s%s (%s), textures quiet %.1f s\n",
            std::chrono::duration<float>(now - m_worldWaitStart).count(),
            waitingOn ? waitingOn->GetTypeName().c_str() : (FindGameCamera() ? "textures" : "no game camera"),
            waitingOn && waitingOn->Owner ? " on " : "", waitingOn && waitingOn->Owner ? waitingOn->Owner->name.c_str() : "",
            waitingOn ? waitingOn->NotReadyReason() : "", quiet);
    const float waited = std::chrono::duration<float>(now - m_worldWaitStart).count();
    if (ready || waited >= settings.waitForWorldSeconds)
    {
        m_worldReadyLatched = true;
        m_scriptsHeld = false;
        std::printf("[Play] world %s after %.1f s; scripts start\n", ready ? "ready" : "not ready (timed out)", waited);
        return;
    }
    m_scriptsHeld = true;
}

Scene::Camera* Scene::FindGameCamera()
{
    if (viewCameraOverride) return viewCameraOverride;
    // The first active camera in object order. Cached: reused while the
    // structure is unchanged, it is still active and enabled, and no other
    // camera component (a short registry list) is active too; else rescan.
    if (m_gameCameraCache && m_gameCameraCacheRevision == GetStructureRevision() &&
        m_gameCameraCache->active && m_gameCameraCache->Owner &&
        m_gameCameraCache->Owner->IsEnabledInHierarchy())
    {
        bool another = false;
        for (Camera* camera : GetComponents<Camera>())
            if (camera && camera != m_gameCameraCache && camera->active && camera->Owner &&
                camera->Owner->IsEnabledInHierarchy()) { another = true; break; }
        if (!another) return m_gameCameraCache;
    }
    m_gameCameraCache = nullptr;
    for (const auto& obj : m_objects)
        if (Camera* cam = obj->GetComponent<Camera>())
            if (obj->IsEnabledInHierarchy() && cam->active)
            { m_gameCameraCache = cam; break; }
    m_gameCameraCacheRevision = GetStructureRevision();
    return m_gameCameraCache;
}

}
