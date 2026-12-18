#include "Core/Rendering/SceneRenderer.h"
#include "Core/Rendering/SceneRenderer/Frame/SceneRendererViewPreparation.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Mesh/Mesh.h"

#include "Core/Rendering/Visibility/RenderSpatialIndex.h"
#include "Core/Rendering/RenderJobs.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <functional>
#include <vector>

namespace Engine::Rendering
{
using Scene = Engine::Scene::Scene;
namespace
{
// Change detection only, so it mixes eight bytes per step: the byte-wise
// FNV loop (one serial multiply per byte, ~90 bytes per visible item) was
// ~5% of the simulation thread on the landscape.
void HashOcclusionBytes(uint64_t& signature, const void* source, size_t byteCount)
{
    const auto* bytes = static_cast<const uint8_t*>(source);
    size_t index = 0;
    for (; index + 8 <= byteCount; index += 8)
    {
        uint64_t word;
        std::memcpy(&word, bytes + index, 8);
        signature = (signature ^ word) * 0x9e3779b97f4a7c15ull;
        signature ^= signature >> 29;
    }
    for (; index < byteCount; ++index)
    {
        signature ^= bytes[index];
        signature *= 1099511628211ull;
    }
}
}

float SceneRendererViewPreparation::ComputeNearestLightingDistanceSquared(
    const SceneRenderer::FrameRenderItem& item,
    const glm::mat4& itemWorld,
    const glm::vec3& cameraPosition)
{
    const glm::vec3 centerDelta = glm::vec3(itemWorld[3]) - cameraPosition;
    if (!item.mesh || item.spriteLike || !item.hasBounds)
        return glm::dot(centerDelta, centerDelta);

    const glm::vec3 minimum = item.boundsMinimum;
    const glm::vec3 maximum = item.boundsMaximum;
    const auto bounds = Engine::Rendering::TransformBounds(minimum, maximum, itemWorld);
    const glm::vec3 nearest = glm::clamp(cameraPosition, bounds.minimum, bounds.maximum);
    const glm::vec3 delta = nearest - cameraPosition;
    return glm::dot(delta, delta);
}

bool SceneRendererViewPreparation::IsOutsideViewFrustum(
    const SceneRenderer::FrameRenderItem& item,
    const glm::mat4& itemWorld,
    const glm::mat4& viewProjection)
{
    if (item.spriteLike)
    {
        // The drawn quad (SceneRendering: pivot offset, then the world size), against the
        // sides of the view only: in 2D the layer moves the sprite in depth when it is drawn.
        const glm::mat4 localToClip = viewProjection * glm::scale(
            glm::translate(itemWorld, glm::vec3(item.spritePivotOffset, 0.f)), glm::vec3(item.spriteWorldSize, 1.f));
        std::array<glm::vec4, 4> quad{};
        for (int corner = 0; corner < 4; ++corner)
            quad[corner] = localToClip * glm::vec4((corner & 1) ? .5f : -.5f, (corner & 2) ? .5f : -.5f, 0.f, 1.f);
        // A corner behind a perspective camera (w <= 0) cannot be judged by its sides.
        if (std::any_of(quad.begin(), quad.end(), [](const glm::vec4& point) { return point.w <= 0.f; }))
            return false;
        const auto allOutside = [&](const auto& predicate) { return std::all_of(quad.begin(), quad.end(), predicate); };
        return allOutside([](const glm::vec4& point) { return point.x < -point.w; }) ||
            allOutside([](const glm::vec4& point) { return point.x > point.w; }) ||
            allOutside([](const glm::vec4& point) { return point.y < -point.w; }) ||
            allOutside([](const glm::vec4& point) { return point.y > point.w; });
    }
    if (!item.mesh || !item.hasBounds)
        return false;

    const glm::vec3 minimum = item.boundsMinimum;
    const glm::vec3 maximum = item.boundsMaximum;
    const glm::mat4 localToClip = viewProjection * itemWorld;
    std::array<glm::vec4, 8> corners{};
    size_t cornerIndex = 0;
    for (int z = 0; z < 2; ++z)
    {
        for (int y = 0; y < 2; ++y)
        {
            for (int x = 0; x < 2; ++x)
            {
                corners[cornerIndex++] = localToClip * glm::vec4(
                    x ? maximum.x : minimum.x,
                    y ? maximum.y : minimum.y,
                    z ? maximum.z : minimum.z, 1.f);
            }
        }
    }
    const auto allOutside = [&](const auto& predicate)
    {
        return std::all_of(corners.begin(), corners.end(), predicate);
    };
    return allOutside([](const glm::vec4& point)
        { return point.x < -point.w; }) ||
        allOutside([](const glm::vec4& point)
        { return point.x > point.w; }) ||
        allOutside([](const glm::vec4& point)
        { return point.y < -point.w; }) ||
        allOutside([](const glm::vec4& point)
        { return point.y > point.w; }) ||
        allOutside([](const glm::vec4& point)
        { return point.z < 0.f; }) ||
        allOutside([](const glm::vec4& point)
        { return point.z > point.w; });
}

void SceneRendererViewPreparation::PrepareVisibleItems(
    const SceneRenderer& renderer,
    const std::vector<SceneRenderer::FrameRenderItem>& frameRenderItems,
    const std::vector<uint32_t>& candidateFrameItems,
    bool useSpatialCandidates,
    const glm::vec3& cameraPosition,
    bool shadowOnly,
    bool includeEditorVisuals,
    const std::function<bool(const SceneRenderer::FrameRenderItem&)>& hiddenByTerrain,
    const std::function<bool(const SceneRenderer::FrameRenderItem&)>& hiddenBySolid,
    const std::function<bool(const SceneRenderer::FrameRenderItem&, const glm::mat4&)>& outsideViewFrustum,
    const std::function<float(const SceneRenderer::FrameRenderItem&, const glm::mat4&)>& nearestLightingDistanceSquared,
    std::vector<SceneRenderer::ViewRenderItem>& renderObjects,
    std::vector<uint8_t>* terrainRejected,
    std::vector<uint8_t>* solidRejected,
    std::vector<uint8_t>* outsideRejected)
{
    const size_t candidateCount = useSpatialCandidates
        ? candidateFrameItems.size() : frameRenderItems.size();
    renderObjects.clear();
    renderObjects.reserve(candidateCount);
    std::vector<SceneRenderer::ViewRenderItem> classified(candidateCount);
    std::vector<uint8_t> localAccepted(candidateCount, 0),
        localTerrainRejected(candidateCount, 0),
        localSolidRejected(candidateCount, 0),
        localOutsideRejected(candidateCount, 0);

    Engine::Rendering::RenderJobs::Get().For(candidateCount,
        128,
        [&](size_t candidateIndex)
        {
            const size_t index = useSpatialCandidates
                ? candidateFrameItems[candidateIndex] : candidateIndex;
            const auto& item = frameRenderItems[index];
            if (shadowOnly && (!item.mesh || !item.castsShadows)) return;
            if (item.belongsToPreview && !includeEditorVisuals) return;
            const auto& world = item.world;
            // Sprites have no bounds in the spatial index: always candidates, tested here.
            if (!shadowOnly && (!useSpatialCandidates || item.spriteLike) &&
                outsideViewFrustum(item, world)) { localOutsideRejected[candidateIndex] = 1; return; }
            if (hiddenByTerrain(item)) { localTerrainRejected[candidateIndex] = 1; return; }
            if (hiddenBySolid(item)) { localSolidRejected[candidateIndex] = 1; return; }
            const auto delta = glm::vec3(world[3]) - cameraPosition;
            classified[candidateIndex] = { &item, glm::dot(delta, delta),
                shadowOnly ? 0.f : nearestLightingDistanceSquared(item, world),
                world[3].z, item.sortingLayer,
                item.blended && !(includeEditorVisuals && item.mesh == renderer.GetViewOverlays().weightPaintMesh) };
            localAccepted[candidateIndex] = 1;
        });

    if (terrainRejected) terrainRejected->assign(candidateCount, 0);
    if (solidRejected) solidRejected->assign(candidateCount, 0);
    if (outsideRejected) outsideRejected->assign(candidateCount, 0);

    for (size_t index = 0; index < classified.size(); ++index)
    {
        if (localAccepted[index])
            renderObjects.push_back(classified[index]);
        if (terrainRejected) (*terrainRejected)[index] = localTerrainRejected[index];
        if (solidRejected) (*solidRejected)[index] = localSolidRejected[index];
        if (outsideRejected) (*outsideRejected)[index] = localOutsideRejected[index];
    }
}

SceneRendererViewPreparation::PreparedVisibility SceneRendererViewPreparation::PrepareVisibleSet(
    const SceneRenderer& renderer,
    const std::vector<SceneRenderer::FrameRenderItem>& frameRenderItems,
    const std::vector<uint32_t>& candidateFrameItems,
    bool useSpatialCandidates,
    const glm::vec3& cameraPosition,
    bool shadowOnly,
    bool includeEditorVisuals,
    bool editorMode2D,
    const std::function<bool(const SceneRenderer::FrameRenderItem&)>& hiddenByTerrain,
    const std::function<bool(const SceneRenderer::FrameRenderItem&)>& hiddenBySolid,
    const std::function<bool(const SceneRenderer::FrameRenderItem&, const glm::mat4&)>& outsideViewFrustum,
    const std::function<float(const SceneRenderer::FrameRenderItem&, const glm::mat4&)>& nearestLightingDistanceSquared)
{
    PreparedVisibility result{};
    const size_t candidateCount = useSpatialCandidates
        ? candidateFrameItems.size() : frameRenderItems.size();
    result.terrainRejected.reserve(candidateCount);
    result.solidRejected.reserve(candidateCount);

    PrepareVisibleItems(
        renderer,
        frameRenderItems,
        candidateFrameItems,
        useSpatialCandidates,
        cameraPosition,
        shadowOnly,
        includeEditorVisuals,
        hiddenByTerrain,
        hiddenBySolid,
        outsideViewFrustum,
        nearestLightingDistanceSquared,
        result.renderObjects,
        &result.terrainRejected,
        &result.solidRejected,
        &result.outsideRejected);

    for (size_t index = 0; index < result.terrainRejected.size(); ++index)
    {
        result.terrainOcclusionCulled += result.terrainRejected[index];
        result.solidOcclusionCulled += result.solidRejected[index];
    }

    SortViewItems(result.renderObjects, editorMode2D);
    return result;
}

void SceneRendererViewPreparation::SortViewItems(
    std::vector<SceneRenderer::ViewRenderItem>& renderObjects,
    bool editorMode2D)
{
    std::stable_sort(renderObjects.begin(), renderObjects.end(),
        [editorMode2D](const SceneRenderer::ViewRenderItem& first,
            const SceneRenderer::ViewRenderItem& second)
        {
            if (editorMode2D)
            {
                // Back to front: the layer, then the object farther from the camera
                // (which looks along +Z). Meshes are layer 0.
                if (first.sortingLayer != second.sortingLayer)
                    return first.sortingLayer < second.sortingLayer;
                return first.worldDepth > second.worldDepth;
            }
            if (first.blended != second.blended)
                return !first.blended;
            return first.blended
                ? first.cameraDistanceSquared > second.cameraDistanceSquared
                : first.cameraDistanceSquared < second.cameraDistanceSquared;
        });
}

uint64_t SceneRendererViewPreparation::BuildOcclusionSignature(
    const std::vector<SceneRenderer::ViewRenderItem>& renderObjects,
    const glm::mat4& viewProjection)
{
    uint64_t occlusionSignature = 1469598103934665603ull;
    HashOcclusionBytes(occlusionSignature, &viewProjection, sizeof(viewProjection));
    for (const SceneRenderer::ViewRenderItem& visible : renderObjects)
    {
        HashOcclusionBytes(occlusionSignature, &visible.source->object,
            sizeof(visible.source->object));
        HashOcclusionBytes(occlusionSignature, &visible.blended,
            sizeof(visible.blended));
        const glm::mat4& objectWorld = visible.source->world;
        HashOcclusionBytes(occlusionSignature, &objectWorld, sizeof(objectWorld));
        if (visible.source->mesh)
        {
            const uint64_t revision = visible.source->mesh->GetConfigurationRevision();
            HashOcclusionBytes(occlusionSignature, &revision, sizeof(revision));
            const auto fadeRevision = visible.source->mesh->GetRuntimeFadeRevision();
            HashOcclusionBytes(occlusionSignature, &fadeRevision, sizeof(fadeRevision));
        }
    }
    return occlusionSignature;
}
}
