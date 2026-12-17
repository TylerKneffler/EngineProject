#include "Core/Rendering/SceneRenderer.h"
#include "Core/Rendering/SceneRenderer/Frame/SceneRendererLodSelection.h"

#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Mesh/MeshRenderState.h"
#include "Core/Rendering/Visibility/RenderSpatialIndex.h"
#include "Core/Rendering/Lod/ScreenCoverage.h"
#include "Core/Rendering/Lod/DetailBudget.h"
#include "Core/Rendering/RenderJobs.h"
#include "Core/Rendering/SceneRenderer/Frame/SceneInstanceBatching.h"
#include "Core/Rendering/SceneRenderer/Frame/SceneRendererDrawPreparation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace Engine::Rendering
{
using Scene = Engine::Scene::Scene;
void SceneRendererLodSelection::Prepare(
    SceneRenderer& renderer,
    const std::vector<PreparedDraw>& draws,
    const Engine::Components::Camera* camera,
    const glm::vec3& cameraPosition,
    const glm::mat4& viewProjection,
    uint32_t viewportWidth,
    uint32_t viewportHeight,
    uint64_t instanceViewOrdinal,
    bool shadowOnly,
    bool includeEditorVisuals,
    int instanceLodDisplayOverride)
{
    Scene& scene = renderer.GetScene();
    m_renderer = &renderer;
    m_draws = &draws;
    m_camera = camera;
    m_instanceViewOrdinal = instanceViewOrdinal;
    m_selectedLods.assign(draws.size(), 1);
    m_beyondFinalLod.assign(draws.size(), 0);
    const auto isBeyondFinalLod = [&](const PreparedDraw& draw)
    {
        // A sprite has no mesh, so no state and no LOD.
        if (!draw.meshState || draw.meshState->geometry.instanced) return false;
        // The LOD policy is objectMesh (the same mesh as draw.mesh): its
        // MeshDrawConfig.
        const auto& policy = draw.meshConfig;
        if (!policy.cullAfterLastLod ||
            policy.finalLodCullDistance <= 0.f || !std::isfinite(policy.finalLodCullDistance))
            return false;
        if (!policy.hasLodBounds)
            return false;
        const glm::vec3 minimum = policy.lodBoundsMinimum, maximum = policy.lodBoundsMaximum;
        const glm::vec3 localCenter = (minimum + maximum) * .5f;
        const glm::vec3 localExtent = (maximum - minimum) * .5f;
        const glm::vec3 center(draw.objectData.world * glm::vec4(localCenter, 1.f));
        const glm::vec3 axisLengths(
            glm::length(glm::vec3(draw.objectData.world[0])),
            glm::length(glm::vec3(draw.objectData.world[1])),
            glm::length(glm::vec3(draw.objectData.world[2])));
        const float radius = glm::length(localExtent * axisLengths);
        // Scaled like every other LOD distance of the draw (quality, detail
        // budget, screen coverage), matching the GPU cull's final range.
        return std::max(0.f, glm::length(center - cameraPosition) - radius) >=
            policy.finalLodCullDistance * draw.lodScale;
    };
    Engine::Rendering::RenderJobs::Get().For(draws.size(), 512,
        [&](size_t index)
        {
            const auto& draw = draws[index];
            const bool forceDisplayLod = !shadowOnly && includeEditorVisuals &&
                instanceLodDisplayOverride >= 0;
            if (!forceDisplayLod && isBeyondFinalLod(draw))
            {
                m_selectedLods[index] = 0;
                m_beyondFinalLod[index] = 1;
                return;
            }
            if (forceDisplayLod)
            {
                int maximum = 0;
                if (draw.meshConfig.instanceLodBand >= 0)
                {
                    if (const auto& data = draw.meshState->geometry.instanceData)
                        maximum = std::max(0, data->maximumLod);
                }
                else
                    maximum = std::max(0, draw.gpuMaximumLod);
                const int selected = std::min(instanceLodDisplayOverride, maximum);
                m_selectedLods[index] = draw.meshConfig.instanceLodBand >= 0
                    ? draw.meshConfig.instanceLodBand == selected
                    : (draw.gpuLod < 0 || draw.gpuLod == selected);
                return;
            }
            if (draw.gpuLod < 0 || draw.meshConfig.instanceLodBand >= 0)
                return;
            const glm::vec2 distances = SceneInstanceBatching::
                ScaleShadowLodDistances(draw.gpuLodDistances, shadowOnly);
            const float distance = glm::length(
                glm::vec3(draw.objectData.world[3]) - cameraPosition);
            const int lod = distance < distances.x ? 0
                : distance < distances.y ? 1 : 2;
            if (draw.meshState->geometry.instanced)
            {
                const float width = std::clamp(draw.meshConfig.lodTransitionWidth,
                    0.f, .5f) * std::max(0.f, distances.y - distances.x);
                m_selectedLods[index] = draw.gpuLod == 0
                    ? distance <= distances.x + width
                    : draw.gpuLod == 1
                        ? distance >= distances.x - width &&
                            distance <= distances.y + width
                        : distance >= distances.y - width;
            }
            else
                m_selectedLods[index] =
                    std::min(lod, draw.gpuMaximumLod) == draw.gpuLod;
        });
    m_distanceSelectedLods = m_selectedLods;

    m_screenSerial = renderer.FrameSerial();
    for (auto it = renderer.PassScreenLodHistory().begin();
        it != renderer.PassScreenLodHistory().end();)
    {
        if (m_screenSerial > it->second.second &&
            m_screenSerial - it->second.second > 240)
            it = renderer.PassScreenLodHistory().erase(it);
        else
            ++it;
    }
    m_screenView = { viewProjection,
        { static_cast<float>(viewportWidth), static_cast<float>(viewportHeight) },
        true };

    if (shadowOnly || (includeEditorVisuals &&
        instanceLodDisplayOverride >= 0))
        return;
    const auto quality = renderer.FrameQuality();
    for (size_t index = 0; index < draws.size(); ++index)
    {
        const auto& draw = draws[index];
        if (isBeyondFinalLod(draw)) continue;
        auto* policy = SceneRendererDrawPreparation::ScreenLodPolicy(renderer, draw, includeEditorVisuals);
        if (!policy || draw.meshState->geometry.instanced)
            continue;
        if (!draw.meshConfig.hasLodBounds)
            continue;
        const int selected = ChooseScreen(draw.meshConfig,
            draw.meshConfig.lodBoundsMinimum, draw.meshConfig.lodBoundsMaximum,
            // The object's own copy of its id (the scene's id map changes in
            // the next update, which may run beside this pass).
            draw.objectData.world, draw.object ? draw.object->SceneObjectId : 0, 0, 0,
            draw.gpuMaximumLod, Engine::Rendering::DetailBudget::Get().LayerLodScale(
                draw.object ? draw.object->layer : 0));
        m_selectedLods[index] = draw.gpuLod == selected;
        if (draw.gpuLod == 0)
        {
            ++renderer.PassScreenLodCounts()[selected];
            ++renderer.PassTimings().cameraVisibility
                .screenSelectedInstancesByLod[selected];
            // The policy is draw.mesh (objectMesh): its levels as prepared.
            const auto* geometry = draw.meshState->Lod(selected);
            if (geometry)
                renderer.PassTimings().cameraVisibility
                    .screenSelectedTrianglesByLod[selected] +=
                    (geometry->IndexBuffer() ? geometry->indexCount
                        : geometry->vertexCount) / 3u;
        }
    }
}

bool SceneRendererLodSelection::IsSelected(
    const PreparedDraw& draw, bool shadow) const
{
    const auto& selected = shadow ? m_distanceSelectedLods : m_selectedLods;
    return selected[size_t(&draw - m_draws->data())] != 0;
}

bool SceneRendererLodSelection::IsBeyondFinalLod(const PreparedDraw& draw) const
{
    return m_beyondFinalLod[size_t(&draw - m_draws->data())] != 0;
}

std::array<uint64_t, 3> SceneRendererLodSelection::SelectedGpuLodDraws(
    bool shadow) const
{
    std::array<uint64_t, 3> counts{};
    if (!m_draws) return counts;
    const auto& selected = shadow ? m_distanceSelectedLods : m_selectedLods;
    const size_t count = std::min(m_draws->size(), selected.size());
    for (size_t index = 0; index < count; ++index)
    {
        const int lod = (*m_draws)[index].gpuLod;
        if (selected[index] && lod >= 0 && lod < static_cast<int>(counts.size()))
            ++counts[static_cast<size_t>(lod)];
    }
    return counts;
}

int SceneRendererLodSelection::ChooseScreen(
    const MeshDrawConfig& policy,
    glm::vec3 minimum,
    glm::vec3 maximum,
    const glm::mat4& world,
    uint64_t identity,
    uint64_t placement,
    uint64_t domain,
    int maximumLod,
    float detailScale)
{
    const std::array<uint64_t, 4> key{
        uint64_t(reinterpret_cast<uintptr_t>(m_camera)), identity, placement,
        (m_instanceViewOrdinal << 32) | domain };
    auto [entry, inserted] = m_renderer->PassScreenLodHistory().try_emplace(
        key, std::make_pair(-1, m_screenSerial));
    std::vector<float> thresholds{ policy.screenLod1Pixels };
    if (maximumLod > 1)
        thresholds.push_back(policy.screenLod2Pixels);
    const auto quality = m_renderer->FrameQuality();
    float pixels = 0.f;
    if (Engine::Rendering::FairVisibilityLod() && m_camera)
    {
        // Fair visibility: the size the reference camera would see at this
        // world distance, the same for any zoom, resolution, view angle,
        // quality setting or detail budget (ScreenCoverage.h).
        const auto bounds = Engine::Rendering::TransformBounds(minimum, maximum, world);
        const glm::vec3 centre = (bounds.minimum + bounds.maximum) * .5f;
        const float diameter = glm::length(bounds.maximum - bounds.minimum);
        const auto* snapshot = SceneRenderer::FrameCamera(m_camera);
        const glm::vec3 eye(snapshot ? snapshot->poseEye : m_camera->GetWorldPose().eye);
        pixels = Engine::Rendering::ReferenceLodPixels(diameter, glm::length(centre - eye));
    }
    else
        pixels = Engine::Rendering::ProjectedLodPixels(
            minimum, maximum, world, m_screenView) * quality.geometry *
            (std::isfinite(detailScale) && detailScale > 0.f ? detailScale : 1.f);
    const int selected = Engine::Rendering::SelectScreenMeshLod(pixels,
        thresholds, entry->second.first, policy.screenLodHysteresis);
    entry->second = { std::min(selected, maximumLod), m_screenSerial };
    return entry->second.first;
}

std::map<uint64_t, std::vector<int>>&
SceneRendererLodSelection::PlacementLevels()
{
    return m_screenPlacementLevels;
}
}
