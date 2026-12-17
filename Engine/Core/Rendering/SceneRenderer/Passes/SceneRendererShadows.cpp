#include "Core/Rendering/SceneRenderer.h"
#include "Core/Rendering/SceneRenderer/Passes/SceneRendererShadows.h"

#include "Core/Rendering/Visibility/MovingShadowCasters.h"
#include "Core/Rendering/Visibility/StableShadowCascade.h"
#include "Core/Rendering/Visibility/RenderSpatialIndex.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Mesh/MeshRenderState.h"
#include "Core/Rendering/SceneRenderer/Frame/SceneRendererDrawPreparation.h"
#include "Core/Rendering/SceneRenderer/SceneRendererCaches.h"
#include "Core/Rendering/RenderJobs.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <utility>
#include <vector>

namespace Engine::Rendering
{
namespace
{
uint64_t MixShadowContent(uint64_t value)
{
    value ^= value >> 33; value *= 0xff51afd7ed558ccdull;
    value ^= value >> 33; value *= 0xc4ceb9fe1a85ec53ull;
    return value ^ (value >> 33);
}

// Signature of the shadow casters inside a cascade's light-space square: an
// order-independent sum over casting items (shared prefab parts: over their
// instance blocks, which carry world bounds) whose world box overlaps it, of
// their identity and instance/geometry revision. It changes when casters
// there stream in or out, are swapped (near/far blocks) or change placements.
// Visits every shadow-casting item (instance blocks of shared prefab parts
// separately) with its world box projected into light clip space:
// visit(minX, maxX, minY, maxY, hash). Orthographic: w = 1; a box's projected
// half extent is |M| * extent.
template<class Items, class Visit>
void ForEachShadowCaster(const Items& items, size_t begin, size_t end, const glm::mat4& m, Visit&& visit)
{
    const auto project = [&](const glm::vec3& minimum, const glm::vec3& maximum, uint64_t hash)
    {
        const glm::vec3 centre = (minimum + maximum) * .5f, extent = (maximum - minimum) * .5f;
        const glm::vec4 p = m * glm::vec4(centre, 1.f);
        const float ex = std::abs(m[0][0]) * extent.x + std::abs(m[1][0]) * extent.y + std::abs(m[2][0]) * extent.z;
        const float ey = std::abs(m[0][1]) * extent.x + std::abs(m[1][1]) * extent.y + std::abs(m[2][1]) * extent.z;
        visit(p.x - ex, p.x + ex, p.y - ey, p.y + ey, hash);
    };
    for (size_t index = begin; index < end; ++index)
    {
        const auto& item = items[index];
        // The mesh's identity, and its blocks and revisions as prepared
        // (MeshRenderState): no read of the live mesh.
        const auto* mesh = item.mesh;
        if (!item.castsShadows || !mesh) continue;
        const auto& meshState = *item.meshState;
        if (meshState.usesInstanceBlocks)
        {
            for (const auto& block : meshState.InstanceBlocks())
                if (block.data)
                    project(block.minimum, block.maximum,
                        MixShadowContent(uint64_t(reinterpret_cast<uintptr_t>(block.data.get())) ^
                        (block.data->revision * 0x9e3779b97f4a7c15ull) ^
                        uint64_t(reinterpret_cast<uintptr_t>(mesh)) * 31u));
            continue;
        }
        if (!item.hasBounds) continue;
        const auto bounds = TransformBounds(item.boundsMinimum, item.boundsMaximum, item.world);
        const auto& geometry = meshState.geometry;
        const uint64_t revision = geometry.instanceData ? geometry.instanceRevision : geometry.authoredGeometryRevision;
        project(bounds.minimum, bounds.maximum,
            MixShadowContent(uint64_t(reinterpret_cast<uintptr_t>(mesh)) ^
            (revision * 0x9e3779b97f4a7c15ull)));
    }
}

// The items in chunks on the render jobs, each chunk with its own accumulator
// (visit(accumulator, x0, x1, y0, y1, hash)); the callers sum them, and sums
// do not depend on order, so the result equals one walk's (todo.md C1: up to
// three walks over every caster a frame were ~15 % of the shadow recording).
// ENGINE_PARALLEL_SHADOW_CONTENT=0: one walk on the calling thread (A/B).
template<class Accumulator, class Items, class Visit>
std::vector<Accumulator> ShadowCasterChunks(const Items& items, const glm::mat4& m, Visit&& visit)
{
    static const bool parallel = [] {
        const char* value = std::getenv("ENGINE_PARALLEL_SHADOW_CONTENT");
        return !(value && value[0] == '0');
    }();
    constexpr size_t chunk = 128;
    const size_t count = items.size();
    const size_t chunks = parallel && count > chunk ? (count + chunk - 1) / chunk : 1;
    std::vector<Accumulator> partial(chunks, Accumulator{});
    const auto run = [&](size_t index)
    {
        const size_t begin = chunks == 1 ? 0 : index * chunk;
        const size_t end = chunks == 1 ? count : std::min(count, begin + chunk);
        auto& accumulator = partial[index];
        ForEachShadowCaster(items, begin, end, m,
            [&](float x0, float x1, float y0, float y1, uint64_t hash)
            { visit(accumulator, x0, x1, y0, y1, hash); });
    };
    if (chunks == 1) run(0);
    else RenderJobs::Get().For(chunks, 1, run);
    return partial;
}

template<class Items>
uint64_t ShadowCascadeContent(const Items& items, const glm::mat4& viewProjection)
{
    uint64_t signature = 0;
    for (const uint64_t part : ShadowCasterChunks<uint64_t>(items, viewProjection,
        [](uint64_t& sum, float x0, float x1, float y0, float y1, uint64_t hash)
        {
            if (x1 >= -1.f && x0 <= 1.f && y1 >= -1.f && y0 <= 1.f)
                sum += hash;
        }))
        signature += part;
    return signature ? signature : 1u;
}

// The same signature per region of a kFarShadowRegionGrid x kFarShadowRegionGrid
// grid over the cascade's tile (row 0 at the top, as the atlas is addressed).
// A caster adds to every region its light-space box touches.
template<class Items>
SceneRenderer::FarShadowRegionContent ShadowCascadeRegionContent(
    const Items& items, const glm::mat4& viewProjection)
{
    constexpr int grid = int(SceneRenderer::kFarShadowRegionGrid);
    SceneRenderer::FarShadowRegionContent regions{};
    const auto parts = ShadowCasterChunks<SceneRenderer::FarShadowRegionContent>(items, viewProjection,
        [grid](SceneRenderer::FarShadowRegionContent& sums, float x0, float x1, float y0, float y1, uint64_t hash)
        {
            if (x1 < -1.f || x0 > 1.f || y1 < -1.f || y0 > 1.f) return;
            const auto cell = [&](float uv)
            { return std::clamp(int(std::floor(uv * grid)), 0, grid - 1); };
            const int c0 = cell(x0 * .5f + .5f), c1 = cell(x1 * .5f + .5f);
            const int r0 = cell(.5f - y1 * .5f), r1 = cell(.5f - y0 * .5f);
            for (int r = r0; r <= r1; ++r)
                for (int c = c0; c <= c1; ++c)
                    sums[size_t(r * grid + c)] += hash;
        });
    for (const auto& part : parts)
        for (size_t index = 0; index < regions.size(); ++index) regions[index] += part[index];
    return regions;
}

// Far cascade regions to redraw, as an inclusive rectangle of grid cells
// {c0, r0, c1, r1}: the changed region nearest the camera, grown over the
// other changed regions while the rectangle stays within maxCells cells. The
// regions left out stay changed and are picked up on a later frame.
bool ChooseFarShadowRegions(const SceneRenderer::FarShadowRegionContent& current,
    const SceneRenderer::FarShadowRegionContent& cached, glm::vec2 cameraCell,
    uint32_t maxCells, glm::ivec4& rectangle)
{
    constexpr int grid = int(SceneRenderer::kFarShadowRegionGrid);
    std::vector<std::pair<float, int>> changed;
    for (int index = 0; index < grid * grid; ++index)
        if (current[size_t(index)] != cached[size_t(index)])
        {
            const glm::vec2 centre(float(index % grid) + .5f, float(index / grid) + .5f);
            changed.emplace_back(glm::length(centre - cameraCell), index);
        }
    if (changed.empty()) return false;
    std::sort(changed.begin(), changed.end());
    const int first = changed.front().second;
    rectangle = { first % grid, first / grid, first % grid, first / grid };
    for (size_t i = 1; i < changed.size(); ++i)
    {
        const int c = changed[i].second % grid, r = changed[i].second / grid;
        const glm::ivec4 grown{ std::min(rectangle.x, c), std::min(rectangle.y, r),
            std::max(rectangle.z, c), std::max(rectangle.w, r) };
        if (uint32_t((grown.z - grown.x + 1) * (grown.w - grown.y + 1)) <= maxCells)
            rectangle = grown;
    }
    return true;
}

// ENGINE_SHADOW_FAR_REGIONS=0 turns region refresh of the far cascade off
// (A/B runs): it then refreshes whole when casters changed, at most every 240
// shadow frames, as before 2026-11-24.
bool FarShadowRegionRefresh()
{
    static const bool enabled = [] {
        const char* value = std::getenv("ENGINE_SHADOW_FAR_REGIONS");
        return !(value && value[0] == '0');
    }();
    return enabled;
}

// ENGINE_SHADOW_MOVING_FRAMES overrides the project's movingRefreshFrames
// (A/B runs; 0: moving shadows wait for their cascade's next redraw).
uint32_t MovingShadowRefreshFrames(uint32_t configured)
{
    static const int override = [] {
        const char* value = std::getenv("ENGINE_SHADOW_MOVING_FRAMES");
        return value && *value ? std::max(0, std::atoi(value)) : -1;
    }();
    return override >= 0 ? uint32_t(override) : configured;
}

// This frame's casters against the last update's (item chunks on the jobs:
// the items are large and mostly cache misses).
template<class Items>
void UpdateMovingShadowCasters(MovingShadowCasters& casters, const Items& items, uint32_t slotCount)
{
    constexpr size_t chunk = 128;
    const size_t chunks = (items.size() + chunk - 1) / chunk;
    std::vector<std::vector<MovingShadowCasters::Caster>> changed(chunks);
    casters.BeginUpdate(slotCount);
    RenderJobs::Get().For(chunks, 1, [&](size_t index)
    {
        const size_t end = std::min(items.size(), (index + 1) * chunk);
        for (size_t i = index * chunk; i < end; ++i)
        {
            const auto& item = items[i];
            // Instance blocks are world-space placements with a revision of
            // their own (ShadowCascadeContent).
            if (!item.castsShadows || !item.mesh || !item.hasBounds ||
                item.meshState->usesInstanceBlocks) continue;
            MovingShadowCasters::Caster caster;
            caster.slot = item.objectSlot;
            caster.object = item.object;
            caster.mode = ShadowUpdateMode(std::clamp(item.meshConfig.front.shadowUpdates, 0, 2));
            caster.world = item.world;
            caster.pose = item.skinPose;
            caster.worldBounds = item.skinJointCount != 0u;
            caster.boundsMinimum = caster.worldBounds ? item.skinBoundsMinimum : item.boundsMinimum;
            caster.boundsMaximum = caster.worldBounds ? item.skinBoundsMaximum : item.boundsMaximum;
            casters.Observe(caster, changed[index]);
        }
    });
    for (const auto& list : changed) casters.Apply(list);
    casters.EndUpdate();
}

// The cached projection followed by a clip-space crop onto a rectangle of the
// tile, which the viewport then maps back onto the same atlas texels (row 0 at
// the top: v = 0.5 - 0.5 y on every backend).
glm::mat4 CropToTileRegion(const glm::mat4& viewProjection, const glm::uvec4& pixels, uint32_t tileResolution)
{
    const float size = float(tileResolution);
    const float x0 = pixels.x / size * 2.f - 1.f;
    const float x1 = pixels.z / size * 2.f - 1.f;
    const float yTop = 1.f - pixels.y / size * 2.f;
    const float yBottom = 1.f - pixels.w / size * 2.f;
    glm::mat4 crop(1.f);
    crop[0][0] = 2.f / (x1 - x0);
    crop[1][1] = 2.f / (yTop - yBottom);
    crop[3][0] = -(x0 + x1) / (x1 - x0);
    crop[3][1] = -(yTop + yBottom) / (yTop - yBottom);
    return crop * viewProjection;
}
}
using Scene = Engine::Scene::Scene;
SceneRendererShadows::ShadowCascadeSet SceneRendererShadows::BuildCascades(
    SceneRenderer& renderer, const Engine::Model::RealtimeShadowSelection& shadowSelection,
    const Engine::Model::GraphicsQualityValues& quality,
    const Engine::Components::Camera* cam, const glm::mat4& cascadeView,
    uint32_t atlasResolution, uint32_t requestedCascadeCount)
{
        ShadowCascadeSet out{};
        const float authoredDistance = std::clamp(
            renderer.m_realtimeShadowSettings.directionalDistance * quality.shadows,
            1.f, 100000.f);
        // ENGINE_SHADOW_NEAR_DISTANCE=<m>: a longer near range for A/B runs,
        // with the split blend chosen so the first cascade keeps its authored
        // extent (and texel density); the later near cascades stretch.
        static const float nearOverride = []
        { const char* v = std::getenv("ENGINE_SHADOW_NEAR_DISTANCE"); return v ? float(std::atof(v)) : 0.f; }();
        const float shadowDistance = nearOverride > 1.f
            ? std::clamp(nearOverride * quality.shadows, 1.f, 100000.f) : authoredDistance;
        out.count = std::clamp(requestedCascadeCount, 1u, 4u);
        const auto cameraProjection = SceneRenderer::FrameCameraProjection(*cam);
        const float cameraNear = std::max(0.001f, cameraProjection.nearPlane);
        const float cameraFar = std::max(cameraNear + 0.001f, cameraProjection.farPlane);
        const float cascadeFar = std::min(cameraFar,
            std::max(cameraNear + 0.001f, shadowDistance));
        // Far range: the last cascade alone covers shadowDistance .. far, so
        // distant hills and forests keep their shadows (see
        // RealtimeShadowSettings::directionalFarDistance).
        const float farDistance = std::min(cameraFar,
            renderer.m_realtimeShadowSettings.directionalFarDistance * quality.shadows);
        out.hasFarCascade = out.count >= 2u && farDistance > cascadeFar * 1.5f;
        const uint32_t nearCount = out.hasFarCascade ? out.count - 1u : out.count;
        float splitLambda = std::clamp(
            renderer.m_realtimeShadowSettings.cascadeSplitLambda, 0.f, 1.f);
        if (shadowDistance != authoredDistance && nearCount > 1u)
        {
            const float fraction = 1.f / static_cast<float>(nearCount);
            const auto split = [&](float rangeEnd, float lambda) {
                return glm::mix(cameraNear + (rangeEnd - cameraNear) * fraction,
                    cameraNear * std::pow(rangeEnd / cameraNear, fraction), lambda); };
            const float authoredFar = std::min(cameraFar, std::max(cameraNear + 0.001f, authoredDistance));
            const float first = split(authoredFar, splitLambda);
            const float uniform = split(cascadeFar, 0.f), logarithmic = split(cascadeFar, 1.f);
            if (std::abs(uniform - logarithmic) > 1.e-3f)
                splitLambda = std::clamp((uniform - first) / (uniform - logarithmic), 0.f, 1.f);
        }
        for (uint32_t cascade = 0; cascade < nearCount; ++cascade)
        {
            const float fraction = static_cast<float>(cascade + 1u) /
                static_cast<float>(nearCount);
            const float logarithmic = cameraNear * std::pow(
                cascadeFar / cameraNear, fraction);
            const float uniform = cameraNear +
                (cascadeFar - cameraNear) * fraction;
            out.splits[cascade] = glm::mix(uniform, logarithmic, splitLambda);
        }
        if (out.hasFarCascade) out.splits[nearCount] = farDistance;
        const float lastSplit = out.splits[out.count - 1u];
        for (uint32_t cascade = out.count; cascade < 4u; ++cascade)
            out.splits[cascade] = lastSplit;

        const auto cascadePosition = glm::vec3(glm::inverse(cascadeView)[3]);
        const uint32_t tileResolution = out.count > 1u
            ? std::max(1u, atlasResolution / 2u)
            : atlasResolution;
        for (uint32_t cascade = 0; cascade < out.count; ++cascade)
        {
            const bool farCascade = out.hasFarCascade && cascade == out.count - 1u;
            // The far tile keeps its own depth range (its constant depth bias
            // scales with it, matching its texels) and moves in steps of
            // 1/8 of its range, so it is re-rendered only every ~250 m.
            const auto stable = Engine::Rendering::BuildStableShadowCascade(
                cascadePosition,
                shadowSelection.directionToLight,
                out.splits[cascade],
                farCascade ? out.splits[cascade] : shadowDistance,
                tileResolution,
                farCascade || (cascade > 0u && Engine::Rendering::SteppedShadowCascades())
                    ? out.splits[cascade] / 8.f : 0.f);
            out.centers[cascade] = stable.center;
            out.radii[cascade] = stable.radius;
            out.viewProjections[cascade] = stable.viewProjection;
        }
        out.data = {
            static_cast<float>(out.count),
            // y: the scene's canopy sky shade (Object.hlsl CanopySkyVisibility;
            // ObjectData::shadowCascadeData, its old atlas tile scale was unread).
            std::clamp(renderer.FrameSettings().canopySkyShade, 0.f, 1.f),
            std::clamp(renderer.m_realtimeShadowSettings.cascadeTransitionFraction,
                0.f, 0.3f),
            out.splits[out.count - 1u] };
        out.cameraData = glm::vec4(glm::normalize(glm::vec3(
            glm::inverse(cascadeView)[2])), cameraNear);
        return out;
}

SceneRendererShadows::PrepareResult SceneRendererShadows::PrepareDirectionalShadowCascades(
    SceneRenderer& renderer,
    Engine::Graphics::IGraphicsContext* context,
    const Engine::Model::RealtimeShadowSelection& shadowSelection,
    const glm::mat4& view,
    const glm::vec3& cameraPosition,
    const Engine::Model::GraphicsQualityValues& quality,
    const Engine::Components::Camera* cam,
    bool shadowOnly,
    const std::vector<SceneRenderer::FrameRenderItem>& frameRenderItems)
{
    Scene& scene = renderer.GetScene();
    ShadowCascadeSet mainShadowCascades{};
    bool renderMainDirectionalShadow = shadowSelection.valid;
    std::array<uint8_t, 4> directionalShadowDirtyMask{};
    bool preserveDirectionalShadowAtlas = false;
    uint32_t regionMask = 0u;
    std::array<glm::uvec4, 4> regionPixels{};
    std::array<glm::mat4, 4> regionViewProjections{
        glm::mat4(1.f), glm::mat4(1.f), glm::mat4(1.f), glm::mat4(1.f) };
    if (shadowSelection.valid)
    {
        // Counted once a frame: this runs for the shadow pass and again for the camera pass,
        // and the cache policy below (shadow pass only) counted its ages in half frames, so
        // its "every 4 frames" checks ran every 2 (2026-12-08).
        if (shadowOnly) ++renderer.m_directionalShadowFrameCounter;
        const ShadowCascadeSet requestedShadowCascades = BuildCascades(
            renderer, shadowSelection, quality, cam, view, renderer.m_directionalShadowResolution,
            renderer.m_realtimeShadowSettings.directionalCascadeCount);
        mainShadowCascades = requestedShadowCascades;
        const bool cacheReusable = renderer.m_directionalShadowCacheValid &&
            renderer.m_directionalShadowCachedQuality.geometry == quality.geometry &&
            renderer.m_directionalShadowCachedQuality.shadows == quality.shadows &&
            renderer.m_directionalShadowCachedQuality.texture == quality.texture &&
            renderer.m_directionalShadowCachedQuality.material == quality.material &&
            renderer.m_directionalShadowCachedResolution ==
                renderer.m_directionalShadowResolution &&
            renderer.m_directionalShadowCachedLightKey ==
                shadowSelection.stableLightKey &&
            renderer.m_directionalShadowCachedCascadeCount ==
                requestedShadowCascades.count &&
            // A shared light direction cannot describe tiles rendered with
            // different orientations. Only tolerate normalization roundoff;
            // sun motion must invalidate every cascade together.
            glm::length(glm::normalize(shadowSelection.directionToLight) -
                renderer.m_directionalShadowCachedDirection) <= 1.e-6f;
        if (shadowOnly)
        {
            bool staggerMovingCascades = false;
            bool farRegionRefresh = false;
            glm::ivec4 farRegionCells{};
            SceneRenderer::FarShadowRegionContent pendingFarRegionContent{};
            auto copyCachedCascades = [&]()
            {
                mainShadowCascades.viewProjections =
                    renderer.m_directionalShadowCachedViewProjections;
                mainShadowCascades.splits =
                    renderer.m_directionalShadowCachedCascadeSplits;
                mainShadowCascades.data =
                    renderer.m_directionalShadowCachedCascadeData;
                mainShadowCascades.cameraData =
                    renderer.m_directionalShadowCachedCameraData;
                mainShadowCascades.centers =
                    renderer.m_directionalShadowCachedCascadeCenters;
                mainShadowCascades.radii =
                    renderer.m_directionalShadowCachedCascadeRadii;
                mainShadowCascades.count =
                    renderer.m_directionalShadowCachedCascadeCount;
            };
            if (!cacheReusable)
            {
                for (uint32_t cascade = 0; cascade < requestedShadowCascades.count; ++cascade)
                    directionalShadowDirtyMask[cascade] = 1u;
            }
            else
            {
                const bool globalCascadeDataChanged =
                    glm::length(requestedShadowCascades.splits -
                        renderer.m_directionalShadowCachedCascadeSplits) > 1e-4f ||
                    glm::length(requestedShadowCascades.data -
                        renderer.m_directionalShadowCachedCascadeData) > 1e-4f ||
                    std::abs(requestedShadowCascades.cameraData.w -
                        renderer.m_directionalShadowCachedCameraData.w) > 1e-4f;
                // Rotation and lens changes do not alter radial coverage.
                // Stagger walking updates only while every retained tile can
                // still cover its entire current receiver sphere.
                staggerMovingCascades = !globalCascadeDataChanged &&
                    glm::length(cameraPosition-renderer.m_directionalShadowCachedCameraPosition)<=1.f;
                for(uint32_t cascade=0;cascade<requestedShadowCascades.count;++cascade)
                    if(glm::length(cameraPosition-renderer.m_directionalShadowCachedCascadeCenters[cascade])+
                        requestedShadowCascades.splits[cascade]>
                        renderer.m_directionalShadowCachedCascadeRadii[cascade]-.01f)
                        staggerMovingCascades=false;
                if (globalCascadeDataChanged)
                {
                    for (uint32_t cascade = 0; cascade < requestedShadowCascades.count; ++cascade)
                        directionalShadowDirtyMask[cascade] = 1u;
                }
                else
                {
                    const auto matrixDelta = [](const glm::mat4& first,
                        const glm::mat4& second)
                    {
                        float maxDelta = 0.f;
                        for (uint32_t row = 0; row < 4u; ++row)
                            for (uint32_t col = 0; col < 4u; ++col)
                                maxDelta = std::max(maxDelta,
                                    std::abs(first[row][col] - second[row][col]));
                        return maxDelta;
                    };
                    for (uint32_t cascade = 0; cascade < requestedShadowCascades.count; ++cascade)
                    {
                        const float centerDelta = glm::length(
                            requestedShadowCascades.centers[cascade] -
                            renderer.m_directionalShadowCachedCascadeCenters[cascade]);
                        const float radiusDelta = std::abs(
                            requestedShadowCascades.radii[cascade] -
                            renderer.m_directionalShadowCachedCascadeRadii[cascade]);
                        // Range/split changes alter radial coverage; refresh
                        // the layout together rather than staggering it.
                        if(radiusDelta>0.05f) staggerMovingCascades=false;
                        const float projectionDelta = matrixDelta(
                            requestedShadowCascades.viewProjections[cascade],
                            renderer.m_directionalShadowCachedViewProjections[cascade]);
                        directionalShadowDirtyMask[cascade] =
                            (centerDelta > 0.05f || radiusDelta > 0.05f ||
                                projectionDelta > 1e-4f) ? 1u : 0u;
                    }
                    // The far tile is not in the fast rotation: it holds
                    // terrain and distant trees, and costs several ms of
                    // CPU to draw. Besides its stepped center or the sun
                    // moving, it refreshes when objects have streamed in or
                    // out (at most every 240 shadow frames: streaming changes
                    // the scene almost every frame while flying), or every 600.
                    // Stepped cascades hold plants in their rest pose: only
                    // the nearest is refreshed for wind.
                    const uint32_t refreshCount = Engine::Rendering::SteppedShadowCascades()
                        ? 1u
                        : requestedShadowCascades.hasFarCascade
                        ? requestedShadowCascades.count - 1u
                        : requestedShadowCascades.count;
                    const uint32_t refreshCascade =
                        renderer.m_directionalShadowRefreshCursor % refreshCount;
                    const bool temporalRefreshDue =
                        (renderer.m_directionalShadowFrameCounter -
                            renderer.m_directionalShadowCascadeLastRenderedFrame[refreshCascade]) >= 2u;
                    if (temporalRefreshDue)
                    {
                        directionalShadowDirtyMask[refreshCascade] = 1u;
                        renderer.m_directionalShadowRefreshCursor =
                            (refreshCascade + 1u) % refreshCount;
                    }
                    // A/B overrides of the project's intervals: ENGINE_SHADOW_CONTENT_FRAMES,
                    // ENGINE_SHADOW_REGION_FRAMES.
                    static const int contentOverride = [] { const char* v = std::getenv("ENGINE_SHADOW_CONTENT_FRAMES"); return v && *v ? std::atoi(v) : 0; }();
                    static const int regionOverride = [] { const char* v = std::getenv("ENGINE_SHADOW_REGION_FRAMES"); return v && *v ? std::atoi(v) : 0; }();
                    const uint64_t contentFrames = uint64_t(std::max(1, contentOverride > 0 ? contentOverride
                        : int(renderer.m_realtimeShadowSettings.contentRefreshFrames)));
                    const uint64_t regionFrames = uint64_t(std::max(1, regionOverride > 0 ? regionOverride
                        : int(renderer.m_realtimeShadowSettings.farRegionRefreshFrames)));
                    if (requestedShadowCascades.hasFarCascade)
                    {
                        const uint32_t farCascade = requestedShadowCascades.count - 1u;
                        const uint64_t age = renderer.m_directionalShadowFrameCounter -
                            renderer.m_directionalShadowCascadeLastRenderedFrame[farCascade];
                        const bool contentChanged = scene.GetStructureRevision() !=
                            renderer.m_directionalShadowFarStructureRevision;
                        if (directionalShadowDirtyMask[farCascade]) {}
                        else if (age >= 600u ||
                            (contentChanged && age >= 240u && !FarShadowRegionRefresh()))
                            directionalShadowDirtyMask[farCascade] = 1u;
                        // Casters that streamed in or out (a far tree block, a
                        // near/far hand-off) are drawn within a few frames by
                        // redrawing only the regions of the tile whose casters
                        // changed, instead of the whole tile 4-10 s later (far
                        // trees showed up without shadows, which then appeared
                        // at once). Checked every 4 shadow frames; at most a
                        // quarter of the tile per refresh, nearest first.
                        else if (FarShadowRegionRefresh() &&
                            renderer.m_directionalShadowFarRegionContentValid &&
                            context->SupportsDepthRectangleClear() &&
                            renderer.m_directionalShadowFrameCounter -
                                renderer.m_directionalShadowFarRegionCheckFrame >= regionFrames)
                        {
                            renderer.m_directionalShadowFarRegionCheckFrame =
                                renderer.m_directionalShadowFrameCounter;
                            const glm::mat4& farViewProjection =
                                renderer.m_directionalShadowCachedViewProjections[farCascade];
                            pendingFarRegionContent = ShadowCascadeRegionContent(
                                frameRenderItems, farViewProjection);
                            const glm::vec4 cameraClip = farViewProjection *
                                glm::vec4(cameraPosition, 1.f);
                            constexpr float grid = float(SceneRenderer::kFarShadowRegionGrid);
                            const glm::vec2 cameraCell((cameraClip.x * .5f + .5f) * grid,
                                (.5f - cameraClip.y * .5f) * grid);
                            constexpr uint32_t maxCells = SceneRenderer::kFarShadowRegionGrid *
                                SceneRenderer::kFarShadowRegionGrid / 4u;
                            if (ChooseFarShadowRegions(pendingFarRegionContent,
                                    renderer.m_directionalShadowFarRegionContent,
                                    cameraCell, maxCells, farRegionCells))
                            {
                                farRegionRefresh = true;
                                directionalShadowDirtyMask[farCascade] = 1u;
                            }
                        }
                    }
                    // Stepped middle cascades refresh only when the camera
                    // crosses a step, so casters that streamed in or out (or a
                    // near/far block hand-off) since kept their old shadows,
                    // and the shadows then changed at once at the next step
                    // (a lit bush and rock went dark in one frame). One
                    // cascade's content is checked per frame, in turn, and a
                    // changed one refreshes (at most every 8 frames each, at
                    // least every 120).
                    // ENGINE_SHADOW_CONTENT_REFRESH=0 turns the check off (A/B runs).
                    static const bool contentRefresh = [] {
                        const char* value = std::getenv("ENGINE_SHADOW_CONTENT_REFRESH");
                        return !(value && value[0] == '0');
                    }();
                    if (Engine::Rendering::SteppedShadowCascades() && contentRefresh)
                    {
                        const uint32_t middle = requestedShadowCascades.count -
                            (requestedShadowCascades.hasFarCascade ? 1u : 0u);
                        if (middle > 1u)
                        {
                            const uint32_t cascade = 1u + renderer.m_directionalShadowContentCursor++ % (middle - 1u);
                            const uint64_t age = renderer.m_directionalShadowFrameCounter -
                                renderer.m_directionalShadowCascadeLastRenderedFrame[cascade];
                            // Also every 120 frames: a cached image can go stale
                            // without its casters changing (drawn while tree
                            // levels and leaf textures were still streaming in,
                            // which nothing announces; a still camera never
                            // crosses a step), and stayed so until the next step.
                            if (!directionalShadowDirtyMask[cascade] && age >= contentFrames &&
                                (age >= 120u || ShadowCascadeContent(frameRenderItems,
                                    renderer.m_directionalShadowCachedViewProjections[cascade]) !=
                                    renderer.m_directionalShadowCascadeContent[cascade]))
                                directionalShadowDirtyMask[cascade] = 1u;
                        }
                    }
                }
            }
            if (staggerMovingCascades && requestedShadowCascades.count>2u)
            {
                // At most two tiles per frame: prioritize a dirty near tile,
                // then visit far tiles in a rotating order without starvation.
                uint32_t remaining=2u-(directionalShadowDirtyMask[0] ? 1u:0u);
                const uint32_t farCount=requestedShadowCascades.count-1u;
                const uint32_t first=uint32_t(renderer.m_directionalShadowFrameCounter%farCount);
                for(uint32_t offset=0;offset<farCount;++offset)
                {
                    const uint32_t cascade=1u+(first+offset)%farCount;
                    if(!directionalShadowDirtyMask[cascade]) continue;
                    if(remaining) --remaining;
                    else directionalShadowDirtyMask[cascade]=0u;
                }
            }
            const uint32_t tileResolution = requestedShadowCascades.count > 1u
                ? std::max(1u, renderer.m_directionalShadowResolution / 2u)
                : renderer.m_directionalShadowResolution;
            // Moving casters: a cached cascade redraws only the part of its
            // tile their shadows cover, in the frames the nearest cascade is
            // redrawn anyway (movingRefreshFrames), or every frame for the
            // objects that ask for it (Mesh::shadowUpdates). Waiting for the
            // cascade's own redraw left a rotating object's shadow still for
            // two seconds, then faded it to the new position.
            std::array<bool, 4> contentUnchanged{};
            auto& movingCasters = renderer.m_caches->movingShadowCasters;
            if (const uint32_t movingFrames = MovingShadowRefreshFrames(
                    renderer.m_realtimeShadowSettings.movingRefreshFrames);
                movingFrames > 0u && Engine::Rendering::SteppedShadowCascades() &&
                context->SupportsDepthRectangleClear())
            {
                bool anyDirty = false;
                for (uint32_t cascade = 0; cascade < requestedShadowCascades.count; ++cascade)
                    anyDirty = anyDirty || directionalShadowDirtyMask[cascade];
                const uint64_t since = renderer.m_directionalShadowFrameCounter -
                    renderer.m_directionalShadowMovingCheckFrame;
                const bool due = since >= movingFrames ||
                    (directionalShadowDirtyMask[0] && since + 1u >= movingFrames);
                // Also before any redraw: it draws the casters where they are now.
                if (due || anyDirty || movingCasters.HasEveryFrame())
                    UpdateMovingShadowCasters(movingCasters, frameRenderItems,
                        renderer.m_renderObjectSlotCount);
                if (due) renderer.m_directionalShadowMovingCheckFrame =
                    renderer.m_directionalShadowFrameCounter;
                for (uint32_t cascade = 0; cascade < requestedShadowCascades.count; ++cascade)
                {
                    const bool farTile = requestedShadowCascades.hasFarCascade &&
                        cascade + 1u == requestedShadowCascades.count;
                    if (directionalShadowDirtyMask[cascade])
                    {
                        if (!farTile || !farRegionRefresh) movingCasters.CascadeDrawn(cascade);
                        continue;
                    }
                    // The far tile's coarse texels follow only the objects
                    // that ask for every frame, out where it is sampled.
                    if (!cacheReusable || (!(due && !farTile) && !movingCasters.HasEveryFrame())) continue;
                    const glm::mat4& cached = renderer.m_directionalShadowCachedViewProjections[cascade];
                    if (!movingCasters.TakeRegion(cascade, cached, tileResolution, cameraPosition,
                            due && !farTile, regionPixels[cascade],
                            farTile ? requestedShadowCascades.splits[cascade - 1u] : 0.f)) continue;
                    regionMask |= 1u << cascade;
                    regionViewProjections[cascade] = CropToTileRegion(cached, regionPixels[cascade], tileResolution);
                    directionalShadowDirtyMask[cascade] = 1u;
                }
                renderer.m_lastShadowCpuTiming.movingRegionMask = regionMask;
            }
            else movingCasters.Reset();
            uint32_t dirtyCascadeCount = 0;
            for (uint32_t cascade = 0; cascade < requestedShadowCascades.count; ++cascade)
                dirtyCascadeCount += directionalShadowDirtyMask[cascade] ? 1u : 0u;
            if(dirtyCascadeCount && !context->SupportsDepthRectangleClear())
            {
                // Older DX11 drivers cannot clear depth rectangles. Preserve
                // correctness by refreshing the whole atlas on those devices.
                directionalShadowDirtyMask.fill(1u);
                dirtyCascadeCount=requestedShadowCascades.count;
            }
            renderMainDirectionalShadow = dirtyCascadeCount > 0u;
            // The content each re-rendered middle cascade is drawn with
            // (in its new light-space square), for the check above.
            if (Engine::Rendering::SteppedShadowCascades())
                for (uint32_t cascade = 1u; cascade < requestedShadowCascades.count -
                        (requestedShadowCascades.hasFarCascade ? 1u : 0u); ++cascade)
                    if (directionalShadowDirtyMask[cascade] && !(regionMask & (1u << cascade)))
                    {
                        const uint64_t content = ShadowCascadeContent(
                            frameRenderItems, requestedShadowCascades.viewProjections[cascade]);
                        contentUnchanged[cascade] = cacheReusable &&
                            content == renderer.m_directionalShadowCascadeContent[cascade] &&
                            requestedShadowCascades.viewProjections[cascade] ==
                                renderer.m_directionalShadowCachedViewProjections[cascade];
                        renderer.m_directionalShadowCascadeContent[cascade] = content;
                    }
            // The far cascade's region signatures: all of them after a whole
            // refresh (in its new light-space square), those inside the
            // rectangle after a region refresh (the others wait their turn).
            if (requestedShadowCascades.hasFarCascade)
            {
                const uint32_t farCascade = requestedShadowCascades.count - 1u;
                if (!directionalShadowDirtyMask[farCascade] || (regionMask & (1u << farCascade)))
                    farRegionRefresh = false;
                else if (farRegionRefresh)
                {
                    constexpr int grid = int(SceneRenderer::kFarShadowRegionGrid);
                    for (int r = farRegionCells.y; r <= farRegionCells.w; ++r)
                        for (int c = farRegionCells.x; c <= farRegionCells.z; ++c)
                            renderer.m_directionalShadowFarRegionContent[size_t(r * grid + c)] =
                                pendingFarRegionContent[size_t(r * grid + c)];
                    const auto pixel = [&](int cell)
                    { return uint32_t(uint64_t(cell) * tileResolution / uint32_t(grid)); };
                    regionPixels[farCascade] = { pixel(farRegionCells.x), pixel(farRegionCells.y),
                        pixel(farRegionCells.z + 1), pixel(farRegionCells.w + 1) };
                    regionMask |= 1u << farCascade;
                    regionViewProjections[farCascade] = CropToTileRegion(
                        renderer.m_directionalShadowCachedViewProjections[farCascade],
                        regionPixels[farCascade], tileResolution);
                    renderer.m_lastShadowCpuTiming.farRegionCells = uint32_t(
                        (farRegionCells.z - farRegionCells.x + 1) * (farRegionCells.w - farRegionCells.y + 1));
                }
                else
                {
                    renderer.m_directionalShadowFarRegionContent = ShadowCascadeRegionContent(
                        frameRenderItems, requestedShadowCascades.viewProjections[farCascade]);
                    renderer.m_directionalShadowFarRegionContentValid = true;
                }
            }
            // Refresh blend: advance the fades in progress, then send each
            // redrawn cached cascade (past the nearest) to a spare tile and
            // fade its receivers over from the image it replaces.
            const bool blendAtlas = Engine::Rendering::ShadowRefreshBlend() &&
                renderer.m_directionalShadowAtlasRows == 3u &&
                requestedShadowCascades.count > 1u &&
                context->SupportsDepthRectangleClear();
            auto& tiles = renderer.m_directionalShadowCascadeTile;
            auto& blends = renderer.m_directionalShadowBlends;
            ++renderer.m_directionalShadowBlendFrame;
            if (!blendAtlas || !cacheReusable)
            {
                tiles = { 0u, 1u, 2u, 3u };
                for (auto& blend : blends) blend = {};
            }
            else
            {
                const float blendFrames = float(Engine::Rendering::ShadowRefreshBlendFrames());
                for (auto& blend : blends)
                    if (blend.active)
                    {
                        blend.weight = float(renderer.m_directionalShadowBlendFrame -
                            blend.startFrame + 1u) / blendFrames;
                        if (blend.weight >= 1.f) blend = {};
                    }
                for (uint32_t cascade = 1u; cascade < requestedShadowCascades.count; ++cascade)
                {
                    if (!directionalShadowDirtyMask[cascade]) continue;
                    const bool farTile = requestedShadowCascades.hasFarCascade &&
                        cascade + 1u == requestedShadowCascades.count;
                    // A region refresh draws into the tile it keeps.
                    if (regionMask & (1u << cascade)) continue;
                    // Unstepped middle cascades follow the camera texel by
                    // texel; there is no step to hide.
                    if (!farTile && !Engine::Rendering::SteppedShadowCascades()) continue;
                    // A fade of this cascade still in progress ends now: its
                    // current image becomes the one faded from.
                    for (auto& blend : blends)
                        if (blend.active && blend.cascade == cascade) blend = {};
                    const glm::mat4& previous =
                        renderer.m_directionalShadowCachedViewProjections[cascade];
                    const glm::mat4& next = requestedShadowCascades.viewProjections[cascade];
                    // The periodic redraw of the same casters in the same
                    // square, with one of them moving: the previous image
                    // would fade out as a second, still shadow of it.
                    if (contentUnchanged[cascade] && movingCasters.MovesIn(next)) continue;
                    // The previous image is reached through the new
                    // projection plus a clip-space offset: only while the
                    // square moved without turning or scaling (stepped).
                    bool translated = true;
                    for (int column = 0; column < 3; ++column)
                        for (int row = 0; row < 4; ++row)
                            if (std::abs(previous[column][row] - next[column][row]) >
                                1.e-5f * std::max(1.f, std::abs(next[column][row])))
                                translated = false;
                    if (!translated) continue;
                    auto* slot = &blends[0];
                    for (auto& blend : blends)
                        if (!blend.active) { slot = &blend; break; }
                    if (slot->active)
                    {
                        // Both slots busy: end the fade nearest its end.
                        slot = blends[0].weight >= blends[1].weight ? &blends[0] : &blends[1];
                        *slot = {};
                    }
                    std::array<bool, 6> used{};
                    for (uint32_t other = 0; other < requestedShadowCascades.count; ++other)
                        used[tiles[other]] = true;
                    for (const auto& blend : blends)
                        if (blend.active) used[blend.previousTile] = true;
                    uint32_t spare = 0;
                    while (spare < 6u && used[spare]) ++spare;
                    if (spare >= 6u) continue;
                    slot->active = true;
                    slot->cascade = cascade;
                    slot->previousTile = tiles[cascade];
                    slot->startFrame = renderer.m_directionalShadowBlendFrame;
                    slot->clipOffset = glm::vec3(previous[3] - next[3]);
                    slot->weight = 1.f / blendFrames;
                    tiles[cascade] = spare;
                }
            }
            if (!renderMainDirectionalShadow && cacheReusable)
                copyCachedCascades();
            // With the blend, the tiles not redrawn (and the images being
            // faded from) must survive: clear only the tiles drawn.
            preserveDirectionalShadowAtlas = cacheReusable &&
                renderMainDirectionalShadow &&
                (dirtyCascadeCount < requestedShadowCascades.count || regionMask != 0u ||
                    blendAtlas);
            if (preserveDirectionalShadowAtlas)
                for (uint32_t cascade = 0; cascade < requestedShadowCascades.count; ++cascade)
                    // A region refresh keeps the tile's cached square; only
                    // the drawing uses the cropped projection (PrepareResult).
                    if (!directionalShadowDirtyMask[cascade] || (regionMask & (1u << cascade)))
                    {
                        mainShadowCascades.viewProjections[cascade] =
                            renderer.m_directionalShadowCachedViewProjections[cascade];
                        mainShadowCascades.centers[cascade] =
                            renderer.m_directionalShadowCachedCascadeCenters[cascade];
                        mainShadowCascades.radii[cascade] =
                            renderer.m_directionalShadowCachedCascadeRadii[cascade];
                    }
            for (auto& blend : blends)
                blend.exclusion = blend.active
                    ? movingCasters.FadeExclusion(blend.cascade,
                        mainShadowCascades.viewProjections[blend.cascade], tileResolution, cameraPosition)
                    : glm::vec4(0.f);
        }
        else if (renderer.m_directionalShadowCacheValid)
        {
            mainShadowCascades.viewProjections =
                renderer.m_directionalShadowCachedViewProjections;
            mainShadowCascades.splits =
                renderer.m_directionalShadowCachedCascadeSplits;
            mainShadowCascades.data =
                renderer.m_directionalShadowCachedCascadeData;
            mainShadowCascades.cameraData =
                renderer.m_directionalShadowCachedCameraData;
            mainShadowCascades.centers =
                renderer.m_directionalShadowCachedCascadeCenters;
            mainShadowCascades.radii =
                renderer.m_directionalShadowCachedCascadeRadii;
            mainShadowCascades.count =
                renderer.m_directionalShadowCachedCascadeCount;
        }
    }
    {
        const auto& tiles = renderer.m_directionalShadowCascadeTile;
        mainShadowCascades.atlasTiles = glm::vec4(
            float(tiles[0] | tiles[1] << 3u | tiles[2] << 6u | tiles[3] << 9u), -1.f, -1.f,
            float(renderer.m_directionalShadowAtlasRows));
        for (uint32_t slot = 0; slot < 2u; ++slot)
        {
            const auto& blend = renderer.m_directionalShadowBlends[slot];
            if (!blend.active) continue;
            mainShadowCascades.atlasTiles[int(slot) + 1] =
                float(blend.cascade + 8u * blend.previousTile +
                    64u * uint32_t(std::lround(std::clamp(blend.weight, 0.f, 1.f) * 1023.f)));
            mainShadowCascades.refreshBlends[slot] = glm::vec4(blend.clipOffset,
                float(Engine::Rendering::MovingShadowCasters::PackExclusion(blend.exclusion)));
        }
    }
    PrepareResult result{};
    result.cascades = mainShadowCascades;
    result.dirtyMask = directionalShadowDirtyMask;
    result.renderMainDirectionalShadow = renderMainDirectionalShadow;
    result.preserveDirectionalShadowAtlas = preserveDirectionalShadowAtlas;
    result.regionMask = regionMask;
    result.regionPixels = regionPixels;
    result.regionViewProjections = regionViewProjections;
    return result;
}

bool SceneRendererShadows::IsOutsideCascade(
    const PreparedDraw& draw,
    const ShadowCascadeSet& cascades,
    uint32_t cascade)
{
    if (!draw.mesh || !draw.meshConfig.hasBounds ||
        (!draw.terrainCell && !draw.meshConfig.useBoundsForShadowCulling))
        return false;
    const glm::vec3 minimum = draw.meshConfig.boundsMinimum;
    const glm::vec3 maximum = draw.meshConfig.boundsMaximum;
    if (cascades.receivers[cascade].Outside(
        minimum, maximum, draw.objectData.world))
        return true;
    const glm::vec3 center = (minimum + maximum) * 0.5f;
    const glm::vec3 extent = (maximum - minimum) * 0.5f;
    const glm::mat4 localToClip = cascades.viewProjections[cascade] *
        draw.objectData.world;
    const glm::vec4 xRow(localToClip[0][0], localToClip[1][0],
        localToClip[2][0], localToClip[3][0]);
    const glm::vec4 yRow(localToClip[0][1], localToClip[1][1],
        localToClip[2][1], localToClip[3][1]);
    const glm::vec4 zRow(localToClip[0][2], localToClip[1][2],
        localToClip[2][2], localToClip[3][2]);
    const glm::vec4 wRow(localToClip[0][3], localToClip[1][3],
        localToClip[2][3], localToClip[3][3]);
    const glm::vec4 homogeneousCenter(center, 1.f);
    const auto allOutside = [&](const glm::vec4& plane)
    {
        const float centerValue = glm::dot(plane, homogeneousCenter);
        const float radius = glm::dot(glm::abs(glm::vec3(plane)), extent);
        return centerValue + radius < -1e-4f;
    };
    // Not the near plane (reverse-Z z = w, toward the light): sun shadow
    // casters past it are clamped onto it (depth clamp), towers' tops
    // included, so they still cast.
    return allOutside(wRow + xRow) || allOutside(wRow - xRow) ||
        allOutside(wRow + yRow) || allOutside(wRow - yRow) ||
        allOutside(zRow);
}
}
