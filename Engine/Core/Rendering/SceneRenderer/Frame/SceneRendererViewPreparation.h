#pragma once

#include "Core/Rendering/SceneRenderer.h"

#include <cstddef>
#include <functional>
#include <vector>

#include <glm/glm.hpp>

namespace Engine::Rendering
{
class SceneRendererViewPreparation
{
public:
    struct PreparedVisibility
    {
        std::vector<SceneRenderer::ViewRenderItem> renderObjects;
        std::vector<uint8_t> terrainRejected;
        std::vector<uint8_t> solidRejected;
        // Outside the view frustum (only tested without spatial candidates).
        std::vector<uint8_t> outsideRejected;
        uint32_t terrainOcclusionCulled = 0u;
        uint32_t solidOcclusionCulled = 0u;
    };

    static void PrepareVisibleItems(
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
        std::vector<uint8_t>* terrainRejected = nullptr,
        std::vector<uint8_t>* solidRejected = nullptr,
        std::vector<uint8_t>* outsideRejected = nullptr);

    static PreparedVisibility PrepareVisibleSet(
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
        const std::function<float(const SceneRenderer::FrameRenderItem&, const glm::mat4&)>& nearestLightingDistanceSquared);

    static float ComputeNearestLightingDistanceSquared(
        const SceneRenderer::FrameRenderItem& item,
        const glm::mat4& itemWorld,
        const glm::vec3& cameraPosition);

    static bool IsOutsideViewFrustum(
        const SceneRenderer::FrameRenderItem& item,
        const glm::mat4& itemWorld,
        const glm::mat4& viewProjection);

    static void SortViewItems(
        std::vector<SceneRenderer::ViewRenderItem>& renderObjects,
        bool editorMode2D);

    static uint64_t BuildOcclusionSignature(
        const std::vector<SceneRenderer::ViewRenderItem>& renderObjects,
        const glm::mat4& viewProjection);
};
}
