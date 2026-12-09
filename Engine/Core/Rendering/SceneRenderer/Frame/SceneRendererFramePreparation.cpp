#include "Core/Rendering/SceneRenderer.h"
#include "Core/Rendering/SceneRenderer/Frame/SceneRendererFramePreparation.h"

#include "Core/Rendering/RenderJobs.h"
#include "Core/Rendering/RenderUtilities.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Mesh/MeshRenderState.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Terrain/Terrain.h"
#include "Core/Components/Terrain/Objects/TerrainBatchAppearance.h"
#include "Core/Components/Animation/SkinnedMesh.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Components/Particles/ParticleEmitter.h"
#include "Core/Components/SpatialUpdate.h"
#include "Core/Components/Physics/SpatialManipulator.h"
#include "Core/Model/MeshData.h"
#include "Core/Rendering/Lighting/BakedLightingData.h"
#include "Core/Rendering/Visibility/RenderBoundsCache.h"
#include "Core/Rendering/Visibility/RenderSpatialIndex.h"
#include "Core/Rendering/VegetationInteraction.h"
#include "Core/Rendering/Textures/TextureFootprint.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <numeric>
#include <optional>
#include <set>
#include <unordered_map>

namespace Engine::Rendering
{
using Scene = Engine::Scene::Scene;
namespace
{
using PrepareClock = std::chrono::steady_clock;
struct PrepareItemTimer
{
    double& milliseconds;
    bool enabled;
    PrepareClock::time_point started;
    PrepareItemTimer(double& value, bool active)
        : milliseconds(value), enabled(active),
          started(active ? PrepareClock::now() : PrepareClock::time_point{}) {}
    ~PrepareItemTimer()
    {
        if (enabled) milliseconds += std::chrono::duration<double, std::milli>(
            PrepareClock::now() - started).count();
    }
};

// Values recording reads from the item's object and components, copied every
// frame (cached items included: layer, baked values and sprite colour change
// without invalidating the static item cache), so the front half of
// recording never reads them live (todo.md "frame as a pipeline", B2b).
// Item: SceneRenderer::FrameRenderItem (private; deduced).
template<class Item> void RefreshFrameItemValues(Item& item)
{
    item.objectLayer = item.object ? item.object->layer : 0;
    if (const auto* baked = item.bakedLighting)
    {
        item.baked.irradiance = baked->irradiance;
        item.baked.directionalIrradiance = baked->directionalIrradiance;
        item.baked.lightDirection = baked->lightDirection;
        item.baked.version = baked->version;
        item.baked.valid = baked->valid;
    }
    else item.baked = {};
    if (item.sprite)
        item.spriteColor = glm::vec4(item.sprite->tint, std::clamp(item.sprite->alpha, 0.f, 1.f));
}
}

Engine::Components::Material::ShaderPrewarmEpoch SceneRendererFramePreparation::ShaderPrewarmEpoch(
    const SceneRenderer& renderer)
{
    const Scene& scene = renderer.GetScene();
    return { &scene, renderer.m_materialShaderSources.Generation(), renderer.m_materialShaderBytecodeEpoch };
}

void SceneRendererFramePreparation::PrepareItemMaterial(SceneRenderer& renderer, SceneRenderer::FrameRenderItem& item,
    bool validated, bool texturesNeeded, bool shadersNeeded)
{
    Scene& scene = renderer.GetScene();
    if (!item.material) return;
    if (!validated)
    { PrepareItemTimer timer(renderer.m_lastPrepareTimings.itemValidationMs, scene.IsUpdateProfilingEnabled());
      item.material->Validate(); }
    if (!validated || texturesNeeded)
    { PrepareItemTimer timer(renderer.m_lastPrepareTimings.itemTexturesMs, scene.IsUpdateProfilingEnabled());
      item.material->PrepareTextures(renderer.m_graphicsProvider); }
    if (!validated || shadersNeeded)
    { PrepareItemTimer timer(renderer.m_lastPrepareTimings.itemShadersMs, scene.IsUpdateProfilingEnabled());
      renderer.PrewarmMaterialShaders(*item.material, item.terrainSurface ? 1 : 0);
      // Lean static meshes draw a custom shader through its VSSurfaceMain.
      if (item.mesh && item.mesh->UsesSurfaceVertexFormat())
          renderer.PrewarmMaterialShaders(*item.material, 2);
      if (renderer.m_graphicsProvider && renderer.m_graphicsProvider->GetShaderCompiler())
          item.material->MarkShaderPrewarmed(ShaderPrewarmEpoch(renderer), item.terrainSurface); }
    item.castsShadows = item.material->castsShadows;
    item.blended = item.material->GetAlphaMode() == Engine::Components::MaterialAlphaMode::Blend;
    item.blendedCaster = item.blended && item.castsShadows && !item.belongsToPreview;
}

void SceneRendererFramePreparation::PrepareFrameItems(
    SceneRenderer& renderer,
    uint64_t warpRevision,
    bool hasActiveWarpVolume, bool preparedTransforms,
    std::optional<Scene::SpatialWarpSnapshot>& warpSnapshot)
{
    Scene& scene = renderer.GetScene();
    const auto& frameComponentLookupScratch = renderer.m_frameComponentLookupScratch;
    std::unordered_map<Engine::Core::Object*,
        std::vector<Engine::Components::SpatialManipulator::TraversalRenderInstance>>
        traversalRenderInstances;
    for (const SceneRenderer::FrameComponentLookup& lookup : frameComponentLookupScratch)
    {
        if (!lookup.object)
            continue;
        if (auto* manipulator = lookup.spatialManipulator)
        {
            std::vector<Engine::Components::SpatialManipulator::TraversalRenderInstance> instances;
            manipulator->AppendTraversalRenderInstances(instances);
            for (const auto& instance : instances)
            {
                if (instance.object)
                    traversalRenderInstances[instance.object].push_back(instance);
            }
        }
    }

    uint32_t skinPaletteSlot = 0;
    uint32_t boneMatrixOffset = 0;
    const auto afterLookup = scene.IsUpdateProfilingEnabled()
        ? PrepareClock::now() : PrepareClock::time_point{};
    // Validation compares ~40 public fields spread over each large Material
    // (cache misses dominate). Every lookup entry is a different object and
    // components belong to exactly one object, so each Material appears at
    // most once here and the work is independent per entry. The read-only
    // texture residency check rides along; the serial loop then queues
    // texture preparation only for materials that need it.
    // Shader prewarm also skips materials unchanged since their last prewarm
    // under the current shader sources and bytecode cache.
    enum : uint8_t { NeedsTextures = 1, NeedsShaders = 2 };
    std::vector<uint8_t> materialWork(frameComponentLookupScratch.size(), 0);
    // A static mesh whose inputs are unchanged reuses the item built for it
    // on an earlier frame. The test reads the object, mesh, instance data,
    // transform and cache entry: ~10 cache misses per object, 4 ms a frame
    // over the 9.5k meshes of the landscape when run serially. For members of
    // the prepared transform hierarchy the test is read-only
    // (TransformHierarchy::Prepare settled their world revisions), so it runs
    // on the workers below; everything else is tested in the serial loop.
    // ENGINE_STATIC_ITEM_CACHE=0 rebuilds every item every frame (A/B runs).
    static const bool staticItemCache = []
    {
        const char* setting = std::getenv("ENGINE_STATIC_ITEM_CACHE");
        return !(setting && setting[0] == '0');
    }();
    const auto isStaticCandidate = [&](const SceneRenderer::FrameComponentLookup& lookup)
    {
        const auto* mesh = lookup.mesh;
        return staticItemCache && mesh && !lookup.sprite && !lookup.skinnedMesh &&
            !hasActiveWarpVolume && !renderer.GetViewOverlays().previewObject &&
            (!(mesh->gpuLodSelection || mesh->screenLodSelection) || mesh->IsInstanced()) &&
            !mesh->HasMorphTargets() && !mesh->HasSurfaceOffsets() &&
            !mesh->GetPreviousRuntimeLodMesh() &&
            traversalRenderInstances.find(lookup.object) == traversalRenderInstances.end();
    };
    const auto staticItemUnchanged = [&](const SceneRenderer::FrameComponentLookup& lookup,
        const SceneRenderer::StaticRenderItemCache& entry, uint64_t worldRevision)
    {
        const auto* mesh = lookup.mesh;
        const auto& layer = lookup.object->transform.matrixLayer;
        const bool terrainCell = lookup.terrain != nullptr;
        const auto* terrainBatch = lookup.terrainBatch;
        return entry.item.mesh == mesh && entry.item.material == lookup.material &&
            entry.item.spatialManipulator == lookup.spatialManipulator &&
            entry.item.bakedLighting == lookup.bakedLighting &&
            entry.worldRevision == worldRevision &&
            entry.meshRevision == mesh->GetConfigurationRevision() &&
            entry.geometryRevision == mesh->GetAuthoredGeometryRevision() &&
            entry.instanceData == mesh->GetInstanceData().get() &&
            entry.instanceRevision == (mesh->GetInstanceData() ? mesh->GetInstanceData()->revision : 0) &&
            entry.instanceSource == mesh->GetInstanceSource() &&
            entry.sourceGeometryRevision == (mesh->GetInstanceSource() ? mesh->GetInstanceSource()->GetAuthoredGeometryRevision() : 0) &&
            entry.item.terrainCell == terrainCell &&
            entry.item.terrainSurface == (terrainCell || terrainBatch) &&
            (!terrainBatch || entry.item.completeTerrainFootprint == (terrainBatch->completeFootprint && !terrainBatch->distantVisual)) &&
            entry.matrixLayerEnabled == layer.enabled &&
            (!layer.enabled || std::memcmp(&entry.matrixLayer, &layer.localToLayer, sizeof(layer.localToLayer)) == 0);
    };
    std::vector<const SceneRenderer::StaticRenderItemCache*> reusableItems(frameComponentLookupScratch.size(), nullptr);
    // Disabled objects keep their lookup entry (enabling one sends no
    // notification) but are passed over first: no material validation, no
    // cache erase, no mesh checks. Their cached item stays for when they are
    // enabled again. Terrain prefab layers keep pooled and out-of-range
    // instances disabled: ~1,300 a frame on the Midtown loop (2026-12-06).
    // ENGINE_SKIP_DISABLED_ITEMS=0 walks them in full again (A/B runs).
    static const bool skipDisabledItems = []
    {
        const char* setting = std::getenv("ENGINE_SKIP_DISABLED_ITEMS");
        return !(setting && setting[0] == '0');
    }();
    std::vector<uint8_t> disabledItems(frameComponentLookupScratch.size(), 0);
    // Static objects (Object::isStatic, Core/Scene/StaticObjects.h) promise
    // not to move, so their cached item is tested without reading the
    // transform: on the workers even when the hierarchy was not prepared.
    // That is every frame in which streaming added or removed an object
    // (most frames while walking the landscape), where all ~9.7k items
    // otherwise fall to the serial test below. A static object that moves
    // anyway is reported by StaticObjects::MotionWatch and its item catches up
    // on the next prepared frame. ENGINE_STATIC_ITEM_TRUST=0 disables this.
    static const bool trustStaticObjects = []
    {
        const char* setting = std::getenv("ENGINE_STATIC_ITEM_TRUST");
        return !(setting && setting[0] == '0');
    }();
    {
        PrepareItemTimer timer(renderer.m_lastPrepareTimings.itemValidationMs, scene.IsUpdateProfilingEnabled());
        const auto* provider = renderer.m_graphicsProvider;
        const auto epoch = ShaderPrewarmEpoch(renderer);
        Engine::Rendering::RenderJobs::Get().For(frameComponentLookupScratch.size(), 256, [&](size_t index)
        {
            const auto& lookup = frameComponentLookupScratch[index];
            if (skipDisabledItems && lookup.object && !lookup.object->IsEnabledInHierarchy())
            {
                disabledItems[index] = 1;
                return;
            }
            if (auto* material = lookup.material)
            {
                material->Validate();
                const bool terrain = lookup.terrain || lookup.terrainBatch;
                materialWork[index] = uint8_t(
                    (material->NeedsTexturePreparation(provider) ? NeedsTextures : 0) |
                    (material->NeedsShaderPrewarm(epoch, terrain) ? NeedsShaders : 0));
            }
            auto* candidate = lookup.object;
            if (!candidate) return;
            const bool prepared = preparedTransforms &&
                renderer.SceneTransforms().IsPreparedMember(candidate->transform);
            if ((!prepared && !(trustStaticObjects && candidate->IsStaticInHierarchy())) ||
                !isStaticCandidate(lookup) || !candidate->IsEnabledInHierarchy() ||
                !lookup.mesh->IsReady() || !lookup.mesh->IsEditorVisible() || !lookup.mesh->IsAnimationVisible() ||
                lookup.mesh->IsDrawnByOther())
                return;
            const auto cached = renderer.m_staticRenderItemCache.find(candidate);
            if (cached != renderer.m_staticRenderItemCache.end() && staticItemUnchanged(lookup, cached->second,
                prepared ? renderer.SceneTransforms().ReadPreparedWorldRevision(candidate->transform)
                         : cached->second.worldRevision))
                reusableItems[index] = &cached->second;
        });
    }
    const auto lookupIndex = [&](const SceneRenderer::FrameComponentLookup& lookup)
    { return static_cast<size_t>(&lookup - frameComponentLookupScratch.data()); };
    std::unordered_map<const Engine::Components::Skeleton*,
        std::vector<glm::mat4>> jointSkinMatrices;
    bool boneDataChanged = false;
    // A reused item is copied from the cache, then refreshed every frame from
    // its object, mesh and material (values that change without invalidating
    // the cache). The refresh reads only its own object's components: each
    // lookup entry is a different object, the material is read, not written
    // (texture and shader work stays in the loop), and the UV scale its draw
    // config asks for is cached for the geometry revision the reuse test
    // matched. Its mesh state (Mesh::RenderState) is the item's own mesh's
    // too. So the loop only copies and the refresh runs in one parallel pass
    // after it: ~2,300 items on the Midtown loop, mostly cache misses
    // (2026-12-07). ENGINE_PARALLEL_ITEM_CONFIG=0 refreshes them in the loop.
    static const bool parallelReused = []
    {
        const char* setting = std::getenv("ENGINE_PARALLEL_ITEM_CONFIG");
        return !(setting && setting[0] == '0');
    }();
    static thread_local std::vector<uint32_t> reusedItems;
    reusedItems.clear();
    // Retained records (todo.md C2, the dirty list's first stage): the
    // parallel test above lists which cached items are unchanged; the loop
    // only notes their cache entries (no ~600 B copy per item out of the
    // hash map), the rebuilt items are appended as before, and one parallel
    // pass after the loop copies, refreshes and slots the retained ones,
    // which keep their render slot in the cache entry (no slot map lookup).
    // ENGINE_FRAME_ITEM_DIRTY_LIST=0: the copy in the loop and a slot lookup
    // per item (A/B). ENGINE_FRAME_ITEM_CHECK=1: look every slot up anyway
    // and count the retained slots that differ (expected: none).
    static const bool retainedRecords = []
    {
        const char* setting = std::getenv("ENGINE_FRAME_ITEM_DIRTY_LIST");
        return !(setting && setting[0] == '0');
    }();
    static const bool checkRetainedSlots = []
    {
        const char* setting = std::getenv("ENGINE_FRAME_ITEM_CHECK");
        return setting && setting[0] == '1';
    }();
    struct RetainedItem { const SceneRenderer::StaticRenderItemCache* entry; uint8_t work; };
    static thread_local std::vector<RetainedItem> retainedItems;
    retainedItems.clear();
    const auto refreshReused = [&](SceneRenderer::FrameRenderItem& item)
    {
        Engine::Components::Mesh* const mesh = item.mesh;   // the lookup's (staticItemUnchanged)
        RefreshFrameItemValues(item);
        PrepareItemMaterial(renderer, item, true, false, false);   // the item's material flags
        item.geometryFade = mesh->GetRuntimeGeometryFade();
        item.shadowCasterFade = { std::max(0.f, mesh->runtimeShadowDistance), std::max(0.f, mesh->runtimeShadowFadeWidth) };
        // Every frame: its fields change without a configuration revision.
        Engine::Rendering::FillMeshDrawConfig(item.meshConfig, item.mesh, mesh, false);
        if (mesh->IsInstanced())
        {
            item.gpuMaximumLod = 0;
            item.gpuLodDistances = { 0, 0 };
            if ((mesh->gpuLodSelection || mesh->screenLodSelection) && item.object != renderer.GetViewOverlays().selectedObject &&
                mesh != renderer.GetViewOverlays().selectedMesh && mesh != renderer.GetViewOverlays().weightPaintMesh &&
                mesh->IsRuntimeLodResident(0) && mesh->IsRuntimeLodResident(1) &&
                (!item.material || Engine::Rendering::IsFastFoliageSurface(item.material) ||
                    item.material->shader.empty()))
            {
                item.gpuMaximumLod = mesh->IsRuntimeLodResident(2) ? 2 : 1;
                item.gpuLodDistances = { std::max(0.f, mesh->gpuLod1Distance), std::max(mesh->gpuLod1Distance, mesh->gpuLod2Distance) };
                if (item.gpuMaximumLod == 1) item.gpuLodDistances.y = 1.e20f;
                item.geometryFade = { mesh->lodTransitionWidth, item.gpuLodDistances.x, item.gpuLodDistances.y, 2.f + mesh->GetRuntimeVisibility() };
            }
        }
    };
    const bool profiling = scene.IsUpdateProfilingEnabled();
    const auto sinceMs = [](PrepareClock::time_point started)
    { return std::chrono::duration<double, std::milli>(PrepareClock::now() - started).count(); };
    auto partStarted = profiling ? PrepareClock::now() : PrepareClock::time_point{};
    for (const SceneRenderer::FrameComponentLookup& lookup : frameComponentLookupScratch)
    {
        Engine::Core::Object* candidate = lookup.object;
        if (!candidate)
            continue;
        if (disabledItems[lookupIndex(lookup)])
        {
            ++renderer.m_lastPrepareTimings.disabledRenderItemsSkipped;
            continue;
        }
        Engine::Components::Mesh* mesh = lookup.mesh;
        Engine::Components::Sprite* sprite = lookup.sprite;
        const auto worldRevision = [&]
        {
            return preparedTransforms ? renderer.SceneTransforms().ReadPreparedWorldRevision(candidate->transform) : candidate->transform.GetWorldRevision();
        };
        const SceneRenderer::StaticRenderItemCache* entry = reusableItems[lookupIndex(lookup)];
        const bool staticCandidate = entry || isStaticCandidate(lookup);
        if (!entry && staticCandidate && candidate->IsEnabledInHierarchy() &&
            mesh->IsReady() && mesh->IsEditorVisible() &&
            mesh->IsAnimationVisible() && !mesh->IsDrawnByOther())
        {
            ++renderer.m_lastPrepareTimings.itemSerialTests;
            const auto cached = renderer.m_staticRenderItemCache.find(candidate);
            if (cached != renderer.m_staticRenderItemCache.end() &&
                staticItemUnchanged(lookup, cached->second, worldRevision()))
                entry = &cached->second;
        }
        if (entry)
        {
            // Built in place: the item is a large record and ~9,000 of
            // them take this path every frame on the landscape.
            const uint8_t work = materialWork[lookupIndex(lookup)];
            if (retainedRecords && parallelReused)
            {
                retainedItems.push_back({ entry, work });
                continue;
            }
            SceneRenderer::FrameRenderItem& item =
                renderer.m_frameRenderItems.emplace_back(entry->item);
            if (parallelReused)
            {
                // Queued texture or shader work here; the rest after the loop.
                if (work) PrepareItemMaterial(renderer, item, true, (work & NeedsTextures) != 0, (work & NeedsShaders) != 0);
                reusedItems.push_back(uint32_t(renderer.m_frameRenderItems.size() - 1));
                continue;
            }
            PrepareItemMaterial(renderer, item, true, (work & NeedsTextures) != 0, (work & NeedsShaders) != 0);
            refreshReused(item);
            // Rebuilt only when one of its keys changed (Mesh::RenderState).
            item.meshState = renderer.HoldFrameMeshState(*item.mesh);
            if (mesh->IsInstanced()) ++renderer.m_lastPrepareTimings.instancedRenderItemsReused;
            else ++renderer.m_lastPrepareTimings.staticRenderItemsReused;
            continue;
        }
        renderer.m_staticRenderItemCache.erase(candidate);
        Engine::Components::Sprite::RenderData spriteData;
        const auto meshStateStarted = scene.IsUpdateProfilingEnabled() ? PrepareClock::now() : PrepareClock::time_point{};
        const bool spriteReady = sprite && sprite->IsEditorVisible() && sprite->PrepareRenderData(renderer.m_graphicsProvider, spriteData);
        const bool renderable = spriteReady || (mesh && mesh->IsReady() && mesh->IsEditorVisible() && mesh->IsAnimationVisible() &&
            !mesh->IsDrawnByOther());
        if (scene.IsUpdateProfilingEnabled()) renderer.m_lastPrepareTimings.itemMeshStateMs +=
            std::chrono::duration<double, std::milli>(PrepareClock::now() - meshStateStarted).count();
        if (!candidate->IsEnabledInHierarchy() || !renderable)
            continue;

        SceneRenderer::FrameRenderItem item{};
        item.object = candidate;
        item.mesh = mesh;
        if (mesh) item.shadowCasterFade = { std::max(0.f, mesh->runtimeShadowDistance), std::max(0.f, mesh->runtimeShadowFadeWidth) };
        item.sprite = sprite;
        item.material = lookup.material;
        item.spatialManipulator = lookup.spatialManipulator;
        item.skinnedMesh = lookup.skinnedMesh;
        item.bakedLighting = lookup.bakedLighting;
        RefreshFrameItemValues(item);
        item.castsShadows = !lookup.material || lookup.material->castsShadows;
        item.terrainCell = lookup.terrain != nullptr;
        item.terrainSurface = item.terrainCell;
        if (const auto* batch = lookup.terrainBatch)
        {
            item.terrainSurface = true;
            item.completeTerrainFootprint = batch->completeFootprint && !batch->distantVisual;
        }
        item.belongsToPreview = renderer.GetViewOverlays().previewObject && Engine::Rendering::IsObjectOrDescendant(candidate, renderer.GetViewOverlays().previewObject);
        glm::mat4 authoredWorld = preparedTransforms ? renderer.SceneTransforms().ReadPreparedWorldMatrix(candidate->transform) : candidate->transform.GetWorldMatrix();
        if (candidate->transform.matrixLayer.enabled)
        {
            authoredWorld = candidate->transform.matrixLayer.localToLayer * authoredWorld;
        }
        item.authoredWorld = authoredWorld;
        item.world = hasActiveWarpVolume ? scene.MapSpatialMatrix(authoredWorld, { Scene::SpatialQueryDomain::Rendering, candidate }) : authoredWorld;
        const auto splitInstances = traversalRenderInstances.find(candidate);
        const bool hasSplitRenderInstances = !sprite && splitInstances != traversalRenderInstances.end() && !splitInstances->second.empty();
        if (hasSplitRenderInstances)
        {
            item.world = splitInstances->second.front().world;
            item.traversalClipPlane = splitInstances->second.front().clipPlane;
            item.traversalChartPortal = splitInstances->second.front().chartPortal;
        }

        const bool hasSkinnedMesh = lookup.skinnedMesh != nullptr;
        if (hasActiveWarpVolume && mesh && !sprite &&
            !hasSplitRenderInstances && !hasSkinnedMesh &&
            !mesh->GetVertices().empty())
        {
            SceneRenderer::WarpedRenderMesh& cached = renderer.m_warpedRenderMeshes[candidate];
            const uint64_t meshRevision = mesh->GetConfigurationRevision();
            const bool cacheValid = cached.evaluated &&
                cached.meshRevision == meshRevision &&
                cached.warpRevision == warpRevision &&
                std::memcmp(&cached.authoredWorld, &authoredWorld,
                    sizeof(authoredWorld)) == 0;
            if (cacheValid)
            {
                if (cached.affectedByWarp && cached.vertexBuffer)
                {
                    item.warpedVertexBuffer = cached.vertexBuffer.get();
                    item.world = glm::translate(glm::mat4(1.f),
                        cached.mappedOrigin);
                }
            }
            else
            {
            if (!warpSnapshot)
                warpSnapshot.emplace(scene.CaptureSpatialWarpSnapshot());
            const glm::mat3 authoredLinear(authoredWorld);
            const float authoredDeterminant = glm::determinant(authoredLinear);
            const glm::mat3 authoredNormal =
                std::isfinite(authoredDeterminant) &&
                std::abs(authoredDeterminant) > 1e-7f
                    ? glm::transpose(glm::inverse(authoredLinear))
                    : glm::mat3(1.f);
            const Scene::SpatialQuerySample originSample = warpSnapshot->Sample(
                glm::vec3(authoredWorld[3]), candidate);
            const auto& sourceVertices = mesh->GetVertices();
            std::vector<Engine::Model::AnimationVertex> warpedVertices(
                sourceVertices.size());
            std::vector<uint8_t> affectedVertices(sourceVertices.size());
            Engine::Rendering::RenderJobs::Get().For(sourceVertices.size(), 256,
                [&](size_t index)
            {
                const auto& sourceVertex = sourceVertices[index];
                Engine::Model::AnimationVertex warpedVertex = sourceVertex;
                const glm::vec3 localPosition(sourceVertex.pos[0],
                    sourceVertex.pos[1], sourceVertex.pos[2]);
                const glm::vec3 worldPosition = glm::vec3(authoredWorld *
                    glm::vec4(localPosition, 1.f));
                const Scene::SpatialQuerySample sample = warpSnapshot->Sample(
                    worldPosition, candidate);
                affectedVertices[index] = sample.affectedByWarpVolume ? 1 : 0;

                const glm::vec3 localNormal(sourceVertex.normal[0],
                    sourceVertex.normal[1], sourceVertex.normal[2]);
                const glm::vec3 rawWorldNormal = authoredNormal * localNormal;
                const float jacobianDeterminant = glm::determinant(sample.jacobian);
                const glm::mat3 warpedNormalMatrix =
                    std::isfinite(jacobianDeterminant) &&
                    std::abs(jacobianDeterminant) > 1e-7f
                        ? glm::transpose(glm::inverse(sample.jacobian))
                        : glm::mat3(1.f);
                glm::vec3 warpedNormal = warpedNormalMatrix * rawWorldNormal;
                const float normalLength = glm::length(warpedNormal);
                warpedNormal = normalLength > 1e-6f
                    ? warpedNormal / normalLength : glm::vec3(0.f, 1.f, 0.f);

                const glm::vec3 localTangent(sourceVertex.tangent[0],
                    sourceVertex.tangent[1], sourceVertex.tangent[2]);
                glm::vec3 warpedTangent = sample.jacobian *
                    (authoredLinear * localTangent);
                warpedTangent -= warpedNormal * glm::dot(warpedTangent,
                    warpedNormal);
                const float tangentLength = glm::length(warpedTangent);
                warpedTangent = tangentLength > 1e-6f
                    ? warpedTangent / tangentLength : glm::vec3(1.f, 0.f, 0.f);

                const glm::vec3 relativePosition = sample.point - originSample.point;
                warpedVertex.pos[0] = relativePosition.x;
                warpedVertex.pos[1] = relativePosition.y;
                warpedVertex.pos[2] = relativePosition.z;
                warpedVertex.normal[0] = warpedNormal.x;
                warpedVertex.normal[1] = warpedNormal.y;
                warpedVertex.normal[2] = warpedNormal.z;
                warpedVertex.tangent[0] = warpedTangent.x;
                warpedVertex.tangent[1] = warpedTangent.y;
                warpedVertex.tangent[2] = warpedTangent.z;
                warpedVertices[index] = warpedVertex;
            });
            const bool affectedByWarp = originSample.affectedByWarpVolume ||
                std::any_of(affectedVertices.begin(), affectedVertices.end(),
                    [](uint8_t affected) { return affected != 0; });
            if (affectedByWarp)
            {
                const size_t byteSize = warpedVertices.size() *
                    sizeof(Engine::Model::AnimationVertex);
                const bool topologyChanged = cached.vertices.size() !=
                    warpedVertices.size();
                const bool contentsChanged = topologyChanged || cached.vertices.empty() ||
                    std::memcmp(cached.vertices.data(), warpedVertices.data(),
                        byteSize) != 0;
                if (contentsChanged)
                {
                    if (topologyChanged || !cached.vertexBuffer ||
                        renderer.DefersGraphicsRetirement())
                    {
                        scene.RetireGraphicsBuffer(std::move(cached.vertexBuffer));
                        cached.vertexBuffer = renderer.m_graphicsProvider->GetBufferFactory()
                            ->CreateBuffer(Engine::Graphics::IGraphicsBuffer::Usage::VertexBuffer,
                                Engine::Graphics::IGraphicsBuffer::AccessMode::Upload,
                                byteSize, warpedVertices.data());
                    }
                    else if (void* mapped = cached.vertexBuffer->Map())
                    {
                        std::memcpy(mapped, warpedVertices.data(), byteSize);
                        cached.vertexBuffer->Unmap();
                    }
                    cached.vertices = std::move(warpedVertices);
                }
                if (cached.vertexBuffer)
                {
                    item.warpedVertexBuffer = cached.vertexBuffer.get();
                    item.world = glm::translate(glm::mat4(1.f),
                        originSample.point);
                }
            }
            else
            {
                cached.vertexBuffer.reset();
                cached.vertices.clear();
            }
            cached.authoredWorld = authoredWorld;
            cached.mappedOrigin = originSample.point;
            cached.meshRevision = meshRevision;
            cached.warpRevision = warpRevision;
            cached.affectedByWarp = affectedByWarp;
            cached.evaluated = true;
            }
        }

        if (sprite)
        {
            item.spriteVertexBuffer = spriteData.vertexBuffer;
            item.spriteTexture = spriteData.texture;
            item.spriteWorldSize = spriteData.worldSize;
            item.spriteUvRect = spriteData.uvRect;
            item.sortingLayer = sprite->sortingLayer;
            item.blended = true;
        }
        else if (item.material)
        {
            PrepareItemMaterial(renderer, item, true,
                        (materialWork[lookupIndex(lookup)] & NeedsTextures) != 0,
                        (materialWork[lookupIndex(lookup)] & NeedsShaders) != 0);
        }
        item.blended = item.belongsToPreview || item.blended;

        // Pack complete palettes by their actual size, including large rigs.
        {
            if (mesh && !mesh->IsPortalPoseSnapshot())
            if (Engine::Components::SkinnedMesh* skinned = lookup.skinnedMesh)
            {
                const auto* skeleton = skinned->ResolveSkeleton();
                const std::vector<glm::mat4>* sharedJoints = nullptr;
                if (skeleton)
                {
                    auto [found, inserted] = jointSkinMatrices.try_emplace(skeleton);
                    if (inserted)
                    {
                        const auto& joints = skeleton->ResolveJoints();
                        auto& matrices = found->second;
                        matrices.assign(skeleton->jointNodes.size(), glm::mat4(1.f));
                        for (size_t i = 0; i < std::min(joints.size(),
                                matrices.size()); ++i)
                            if (auto* joint = joints[i])
                                matrices[i] = (preparedTransforms ? renderer.SceneTransforms().ReadPreparedWorldMatrix(joint->transform):joint->transform.GetWorldMatrix()) *
                                    (i < skeleton->inverseBindMatrices.size()
                                        ? skeleton->inverseBindMatrices[i]
                                        : glm::mat4(1.f));
                    }
                    sharedJoints = &found->second;
                }
                const std::vector<glm::mat4>& palette =
                    sharedJoints ? skinned->BuildPalette(*sharedJoints) :
                        skinned->BuildPalette();
                if (!palette.empty())
                {
                    const size_t count = palette.size();
                    if (count > renderer.m_boneMatrixCapacity - boneMatrixOffset)
                        throw std::runtime_error("Bone palette capacity changed during frame preparation");
                    item.skinPaletteOffset = boneMatrixOffset;
                    item.skinJointCount = static_cast<uint32_t>(count);
                    std::memcpy(
                        static_cast<glm::mat4*>(renderer.m_boneDataMapped) +
                            item.skinPaletteOffset,
                        palette.data(), count * sizeof(glm::mat4));
                    ++skinPaletteSlot;
                    boneMatrixOffset += static_cast<uint32_t>(count);
                    boneDataChanged = true;
                }
            }
        }

        const auto appendGeometry = [&](SceneRenderer::FrameRenderItem draw) {
            PrepareItemTimer lodTimer(renderer.m_lastPrepareTimings.itemLodMs, scene.IsUpdateProfilingEnabled());
            Engine::Components::Mesh* source = draw.mesh;
            const auto publish = [&](SceneRenderer::FrameRenderItem& current) {
                PrepareItemTimer boundsTimer(renderer.m_lastPrepareTimings.itemBoundsMs, scene.IsUpdateProfilingEnabled());
                current.hasBounds = current.mesh && current.mesh->HasBounds();
                current.hasMorphTargets = current.mesh && current.mesh->HasMorphTargets();
                current.hasSurfaceOffsets = current.mesh && current.mesh->HasSurfaceOffsets();
                Engine::Rendering::FillMeshDrawConfig(current.meshConfig, current.mesh, source, current.previousLod);
                current.meshState = current.mesh ? renderer.HoldFrameMeshState(*current.mesh) : nullptr;
                if (current.hasBounds)
                {
                    current.boundsMinimum = current.mesh->GetBoundsMin();
                    current.boundsMaximum = current.mesh->GetBoundsMax();
                    // Every resident LOD of one ordinary object shares the
                    // root's conservative bounds so the BVH and shadow
                    // cascades cannot reject a representation that extends
                    // beyond the currently selected mesh.
                    if (source && !source->IsInstanced() && current.mesh != source)
                        source->GetRuntimeLodAggregateBounds(
                            current.boundsMinimum, current.boundsMaximum);
                }
                renderer.m_frameRenderItems.push_back(current);
            };
            if (source && !draw.warpedVertexBuffer)
                draw.geometryFade = source->GetRuntimeGeometryFade();
            if(source && source->IsInstanced() && (source->gpuLodSelection || source->screenLodSelection) &&
                draw.object!=renderer.GetViewOverlays().selectedObject && source!=renderer.GetViewOverlays().selectedMesh && source!=renderer.GetViewOverlays().weightPaintMesh &&
                !draw.warpedVertexBuffer && !draw.traversalChartPortal && source->IsRuntimeLodResident(0) && source->IsRuntimeLodResident(1) &&
                (!draw.material || IsFastFoliageSurface(draw.material) ||
                    draw.material->shader.empty()))
            {
                draw.gpuMaximumLod=source->IsRuntimeLodResident(2) ? 2:1;
                draw.gpuLodDistances={std::max(0.f,source->gpuLod1Distance),std::max(source->gpuLod1Distance,source->gpuLod2Distance)};
                if(draw.gpuMaximumLod==1) draw.gpuLodDistances.y=1.e20f;
                draw.geometryFade={source->lodTransitionWidth,draw.gpuLodDistances.x,draw.gpuLodDistances.y,2.f+source->GetRuntimeVisibility()};
                publish(draw);
                return;
            }
            if (source && (source->gpuLodSelection || source->screenLodSelection) && draw.object!=renderer.GetViewOverlays().selectedObject &&
                source!=renderer.GetViewOverlays().selectedMesh && source!=renderer.GetViewOverlays().weightPaintMesh && !source->IsInstanced() &&
                !source->HasMorphTargets() && !source->HasSurfaceOffsets() && !draw.skinJointCount &&
                !draw.warpedVertexBuffer && !draw.traversalChartPortal && source->IsRuntimeLodResident(0) &&
                source->IsRuntimeLodResident(1))
            {
                const int maximumLod = source->IsRuntimeLodResident(2) ? 2 : 1;
                // One object, one Material: each level draws with that
                // material's lodMaterials entry (or the material itself).
                Engine::Components::Material* const baseMaterial = draw.material;
                const bool baseCastsShadows = draw.castsShadows;
                const bool baseBlended = draw.blended;
                const bool baseBlendedCaster = draw.blendedCaster;
                for (int lod=0;lod<=maximumLod;++lod)
                {
                    draw.material = baseMaterial ? baseMaterial->GetLodMaterial(lod) : nullptr;
                    if (draw.material != baseMaterial) PrepareItemMaterial(renderer, draw);
                    else { draw.castsShadows = baseCastsShadows; draw.blended = baseBlended; draw.blendedCaster = baseBlendedCaster; }
                    draw.mesh=source->GetRuntimeLodMesh(lod);
                    // The shadow flags (grass budget, bounds culling) come
                    // from source through the item's MeshDrawConfig; only
                    // recording reads them. Light probes and bounds padding
                    // are still read from the level mesh itself.
                    draw.mesh->useLightProbes=source->useLightProbes;
                    draw.mesh->deformationBoundsPadding=source->deformationBoundsPadding;
                    draw.gpuLod=lod; draw.gpuMaximumLod=maximumLod;
                    draw.gpuLodDistances={std::max(0.f,source->gpuLod1Distance),
                        std::max(source->gpuLod1Distance,source->gpuLod2Distance)};
                    if(source->IsInstanced() && maximumLod==1) draw.gpuLodDistances.y=1.e20f;
                    if(source->IsInstanced()) draw.geometryFade={source->lodTransitionWidth,draw.gpuLodDistances.x,draw.gpuLodDistances.y,2.f+source->GetRuntimeVisibility()};
                    publish(draw);
                }
                return;
            }
            publish(draw);
            if (source && !draw.warpedVertexBuffer)
                if (auto* previous = source->GetPreviousRuntimeLodMesh())
                {
                    draw.mesh = previous;
                    draw.previousLod=true;
                    previous->deformationBoundsPadding=source->deformationBoundsPadding;
                    draw.geometryFade = source->GetRuntimeGeometryFade(true);
                    publish(draw);
                }
        };
        const size_t firstDraw = renderer.m_frameRenderItems.size();
        appendGeometry(item);
        if (hasSplitRenderInstances)
        {
            for (size_t index = 1u; index < traversalRenderInstances[candidate].size(); ++index)
            {
                SceneRenderer::FrameRenderItem remoteItem = item;
                remoteItem.world = traversalRenderInstances[candidate][index].world;
                remoteItem.traversalClipPlane = traversalRenderInstances[candidate][index].clipPlane;
                remoteItem.traversalChartPortal = traversalRenderInstances[candidate][index].chartPortal;
                appendGeometry(remoteItem);
            }
        }
        if (staticCandidate && renderer.m_frameRenderItems.size() == firstDraw + 1 && !item.warpedVertexBuffer && !hasSplitRenderInstances && !mesh->HasMorphTargets() && !mesh->HasSurfaceOffsets())
        {
            const auto& layer = candidate->transform.matrixLayer;
            renderer.m_staticRenderItemCache[candidate] = {
                renderer.m_frameRenderItems.back(), worldRevision(),
                mesh->GetConfigurationRevision(), mesh->GetAuthoredGeometryRevision(),
                layer.enabled, layer.localToLayer,
                mesh->GetInstanceData().get(), mesh->GetInstanceData() ? mesh->GetInstanceData()->revision : 0,
                mesh->GetInstanceSource(), mesh->GetInstanceSource() ? mesh->GetInstanceSource()->GetAuthoredGeometryRevision() : 0 };
            if (mesh->IsInstanced()) ++renderer.m_lastPrepareTimings.instancedRenderItemsUpdated;
            else ++renderer.m_lastPrepareTimings.staticRenderItemsUpdated;
        }
    }

    if (profiling) { renderer.m_lastPrepareTimings.itemLoopMs = sinceMs(partStarted); partStarted = PrepareClock::now(); }
    // A thread_local named inside the job would be each worker's own copy.
    if (const auto& reused = reusedItems; !reused.empty())
    {
        // States first taken this frame are held by the frame (HoldFrameMeshState), in order after.
        static thread_local std::vector<std::shared_ptr<const Engine::Components::MeshRenderState>> freshStates;
        freshStates.assign(reused.size(), nullptr);
        auto& fresh = freshStates;
        const uint64_t stamp = renderer.m_frameMeshStateStamp;
        Engine::Rendering::RenderJobs::Get().For(reused.size(), 64, [&](size_t index)
        {
            auto& item = renderer.m_frameRenderItems[reused[index]];
            refreshReused(item);
            bool first = false;
            const auto& state = item.mesh->RenderState(stamp, first);
            item.meshState = state.get();
            if (first) fresh[index] = state;
        });
        for (size_t index = 0; index < reused.size(); ++index)
        {
            if (fresh[index]) renderer.m_frameMeshStates.push_back(std::move(fresh[index]));
            if (renderer.m_frameRenderItems[reused[index]].meshConfig.front.instanced)
                ++renderer.m_lastPrepareTimings.instancedRenderItemsReused;
            else ++renderer.m_lastPrepareTimings.staticRenderItemsReused;
        }
    }
    // Retained records go after the rebuilt ones: copied, refreshed and given
    // their mesh state in one parallel pass.
    const size_t retainedBase = renderer.m_frameRenderItems.size();
    if (const auto& retained = retainedItems; !retained.empty())
    {
        renderer.m_frameRenderItems.resize(retainedBase + retained.size());
        static thread_local std::vector<std::shared_ptr<const Engine::Components::MeshRenderState>> retainedStates;
        retainedStates.assign(retained.size(), nullptr);
        auto& fresh = retainedStates;
        const uint64_t stamp = renderer.m_frameMeshStateStamp;
        Engine::Rendering::RenderJobs::Get().For(retained.size(), 64, [&](size_t index)
        {
            auto& item = renderer.m_frameRenderItems[retainedBase + index];
            item = retained[index].entry->item;
            refreshReused(item);
            bool first = false;
            const auto& state = item.mesh->RenderState(stamp, first);
            item.meshState = state.get();
            if (first) fresh[index] = state;
        });
        for (size_t index = 0; index < retained.size(); ++index)
        {
            auto& item = renderer.m_frameRenderItems[retainedBase + index];
            // Texture and shader work queued by the parallel test (rare): serial.
            if (const uint8_t work = retained[index].work)
                PrepareItemMaterial(renderer, item, true, (work & NeedsTextures) != 0, (work & NeedsShaders) != 0);
            if (fresh[index]) renderer.m_frameMeshStates.push_back(std::move(fresh[index]));
            if (item.meshConfig.front.instanced) ++renderer.m_lastPrepareTimings.instancedRenderItemsReused;
            else ++renderer.m_lastPrepareTimings.staticRenderItemsReused;
        }
    }
    if (profiling) { renderer.m_lastPrepareTimings.itemRefreshMs = sinceMs(partStarted); partStarted = PrepareClock::now(); }
    if (boneDataChanged)
    {
        renderer.m_boneDataBuffer->FlushMappedWrites();
        renderer.RecordFrameUploadBytes(uint64_t(boneMatrixOffset) * sizeof(glm::mat4));
    }
    const auto afterBoneUpload = scene.IsUpdateProfilingEnabled()
        ? PrepareClock::now() : PrepareClock::time_point{};
    renderer.m_lastSkinnedObjectCount = skinPaletteSlot;
    if (renderer.m_frameRenderItems.size() > std::numeric_limits<uint32_t>::max())
        throw std::runtime_error("Prepared draw count exceeds renderer index range");
    if(renderer.m_renderObjectSlotsRevision!=scene.GetStructureRevision())
    {
        // Streaming changes the structure almost every frame. Owners are
        // looked up in the scene's own object-id map: sorting every scene
        // object each time was ~2.7 % of the city's simulation thread
        // (2026-12-05; hash sets of them before that, 2026-11-28).
        static thread_local std::vector<uintptr_t> charts;
        charts.clear();
        for(auto* chart:renderer.m_frameSpatialManipulatorScratch) charts.push_back(uintptr_t(chart));
        std::sort(charts.begin(),charts.end());
        const auto hasChart=[](const std::vector<uintptr_t>& sorted,uintptr_t value)
        { return std::binary_search(sorted.begin(),sorted.end(),value); };
        const auto& owners=renderer.GetScene();
        const auto hasOwner=[&](uintptr_t value)
        { return owners.GetObjectId(reinterpret_cast<const Engine::Core::Object*>(value))!=0; };
        // Only the objects the scene removed since the last cleanup lose their
        // slots: asking the scene about every slot's owner was 2.7 % of the
        // simulation thread on the Midtown loop (2026-12-07). Without that
        // history (Scene::ForEachRemovedSince false) every owner is asked.
        // ENGINE_SLOT_REMOVAL_LOG=0 always asks every owner (A/B runs).
        static const bool removalLog = []
        {
            const char* setting = std::getenv("ENGINE_SLOT_REMOVAL_LOG");
            return !(setting && setting[0] == '0');
        }();
        static thread_local std::unordered_set<uintptr_t> removed;
        removed.clear();
        const bool known = removalLog && owners.ForEachRemovedSince(renderer.m_renderObjectSlotsRemovalCursor,
            [&](const Engine::Core::Object* object) { removed.insert(uintptr_t(object)); });
        renderer.m_renderObjectSlotsRemovalCursor = owners.RemovalCursor();
        const auto gone=[&](uintptr_t value) { return known ? removed.count(value) != 0 : !hasOwner(value); };
        for(auto it=renderer.m_renderObjectSlots.begin();it!=renderer.m_renderObjectSlots.end();)
            if(gone(std::get<0>(it->first)) || (std::get<2>(it->first) && !hasChart(charts,std::get<2>(it->first))))
            {
                // A cached item must not keep a slot that is free again.
                renderer.m_staticRenderItemCache.erase(reinterpret_cast<Engine::Core::Object*>(std::get<0>(it->first)));
                renderer.m_freeRenderObjectSlots.push_back(it->second); it=renderer.m_renderObjectSlots.erase(it);
            }
            else ++it;
        renderer.m_renderObjectSlotsRevision=scene.GetStructureRevision();
    }
    if (profiling) { renderer.m_lastPrepareTimings.itemSlotCleanupMs = sinceMs(partStarted); partStarted = PrepareClock::now(); }
    renderer.m_frameItemsByRenderSlotOffsets.assign(
        size_t(renderer.m_renderObjectSlotCount) + 1u, 0u);
    uint64_t retainedSlotMismatches = 0;
    for(size_t itemIndex=0;itemIndex<renderer.m_frameRenderItems.size();++itemIndex)
    {
        auto& item=renderer.m_frameRenderItems[itemIndex];
        const SceneRenderer::StaticRenderItemCache* retained =
            itemIndex >= retainedBase ? retainedItems[itemIndex - retainedBase].entry : nullptr;
        if (retained && retained->slot != UINT32_MAX && !checkRetainedSlots)
            item.objectSlot = retained->slot;
        else
        {
        SceneRenderer::RenderObjectKey key{uintptr_t(item.object),item.gpuLod,uintptr_t(item.traversalChartPortal),item.previousLod};
        auto found=renderer.m_renderObjectSlots.find(key);
        if(found==renderer.m_renderObjectSlots.end())
        {
            uint32_t index=renderer.m_renderObjectSlotCount;
            if(renderer.m_freeRenderObjectSlots.empty()) ++renderer.m_renderObjectSlotCount;
            else { index=renderer.m_freeRenderObjectSlots.back(); renderer.m_freeRenderObjectSlots.pop_back(); }
            found=renderer.m_renderObjectSlots.emplace(key,index).first;
        }
        item.objectSlot=found->second;
        if (retained)
        {
            if (retained->slot != UINT32_MAX && retained->slot != item.objectSlot) ++retainedSlotMismatches;
            retained->slot = item.objectSlot;
        }
        }
        // New render keys can grow the slot count while this frame is being
        // packed. Keep the offsets array large enough for every slot before
        // counting items into its [slot + 1] bucket.
        if (renderer.m_frameItemsByRenderSlotOffsets.size() <=
            size_t(item.objectSlot) + 1u)
            renderer.m_frameItemsByRenderSlotOffsets.resize(
                size_t(item.objectSlot) + 2u, 0u);
        ++renderer.m_frameItemsByRenderSlotOffsets[size_t(item.objectSlot) + 1u];
    }
    std::partial_sum(renderer.m_frameItemsByRenderSlotOffsets.begin(),
        renderer.m_frameItemsByRenderSlotOffsets.end(),
        renderer.m_frameItemsByRenderSlotOffsets.begin());
    renderer.m_frameItemsByRenderSlot.resize(renderer.m_frameRenderItems.size());
    auto nextFrameItem = renderer.m_frameItemsByRenderSlotOffsets;
    for (uint32_t index = 0; index < renderer.m_frameRenderItems.size(); ++index)
    {
        const uint32_t slot = renderer.m_frameRenderItems[index].objectSlot;
        renderer.m_frameItemsByRenderSlot[nextFrameItem[slot]++] = index;
    }
    if (profiling) renderer.m_lastPrepareTimings.itemSlotAssignMs = sinceMs(partStarted);
    if (checkRetainedSlots)
    {
        static uint64_t checkedFrames = 0, mismatchedSlots = 0;
        ++checkedFrames; mismatchedSlots += retainedSlotMismatches;
        size_t duplicates = 0, terrainItems = 0;
        {
            std::set<SceneRenderer::RenderObjectKey> keys;
            for (const auto& item : renderer.m_frameRenderItems)
            {
                if (!keys.insert({uintptr_t(item.object),item.gpuLod,uintptr_t(item.traversalChartPortal),item.previousLod}).second) ++duplicates;
                if (item.terrainSurface) ++terrainItems;
            }
        }
        if (checkedFrames % 100 == 0)
            std::fprintf(stderr, "[FrameItems] items %zu, duplicate keys %zu, terrain %zu, retained %zu, base %zu\n",
                renderer.m_frameRenderItems.size(), duplicates, terrainItems, retainedItems.size(), retainedBase);
        if (retainedSlotMismatches || checkedFrames % 300 == 0)
            std::fprintf(stderr, "[FrameItems] retained slot check: %llu frames, %llu mismatched slots (%llu this frame, %zu retained)\n",
                (unsigned long long)checkedFrames, (unsigned long long)mismatchedSlots,
                (unsigned long long)retainedSlotMismatches, retainedItems.size());
    }
    // The upload buffers belong to recording, which grows them to the
    // frame's slot count (SelectRenderPassBuffers); preparation must not
    // replace them while a recorded frame still writes into them.
    if (scene.IsUpdateProfilingEnabled())
    {
        const auto ms = [](auto first, auto last)
        {
            return std::chrono::duration<double, std::milli>(last - first).count();
        };
        renderer.m_lastPrepareTimings.itemsMs = ms(afterLookup, PrepareClock::now());
    }
}

void SceneRendererFramePreparation::PrepareSpatialBounds(SceneRenderer& renderer)
{
    const auto spatialStart = std::chrono::steady_clock::now();
    std::vector<Engine::Rendering::RenderBounds> spatialBounds;
    std::vector<Engine::Rendering::RenderBoundsCache::Input> boundsInput;
    boundsInput.resize(renderer.m_frameRenderItems.size());
    Engine::Rendering::RenderJobs::Get().For(renderer.m_frameRenderItems.size(), 128, [&](size_t index)
        {
            const auto& item = renderer.m_frameRenderItems[index];
            Engine::Rendering::RenderBoundsCache::Input input;
            input.slot = item.objectSlot; input.world = item.world;
            if (item.hasBounds && !item.skinJointCount && !item.hasMorphTargets && !item.hasSurfaceOffsets && !item.warpedVertexBuffer && !item.traversalChartPortal)
            {
                input.bounded = true; input.minimum = item.boundsMinimum; input.maximum = item.boundsMaximum;
            }
            boundsInput[index] = input;
        });
    const auto bounds = renderer.m_worldBoundsCache.Prepare(boundsInput, spatialBounds);
    renderer.m_lastPrepareTimings.boundsReused = bounds.reused; renderer.m_lastPrepareTimings.boundsUpdated = bounds.updated;
    renderer.m_spatialSlotBounds.resize(renderer.m_renderObjectSlotCount);
    renderer.m_spatialSlotSeen.assign(renderer.m_renderObjectSlotCount, 0);
    for (size_t index = 0; index < renderer.m_frameRenderItems.size(); ++index)
    {
        const auto slot = renderer.m_frameRenderItems[index].objectSlot;
        const auto& current = spatialBounds[index];
        if (!renderer.m_spatialSlotSeen[slot])
        {
            renderer.m_spatialSlotBounds[slot] = current; renderer.m_spatialSlotSeen[slot] = 1;
        }
        else
        {
            auto& aggregate = renderer.m_spatialSlotBounds[slot];
            if (!aggregate.bounded || !current.bounded) aggregate.bounded = false;
            else
            {
                aggregate.minimum = glm::min(aggregate.minimum, current.minimum);
                aggregate.maximum = glm::max(aggregate.maximum, current.maximum);
            }
        }
    }
    renderer.m_lastPrepareTimings.spatialActiveSlots = renderer.m_frameRenderItems.size();
    renderer.m_lastPrepareTimings.spatialRetainedSlots = renderer.m_spatialSlotBounds.size();
    const auto spatial = renderer.SpatialIndex(renderer.FrameSerial()).Update(renderer.m_spatialSlotBounds);
    renderer.m_lastPrepareTimings.spatialIndexMs = spatial.totalMs; renderer.m_lastPrepareTimings.spatialCompareMs = spatial.compareMs;
    renderer.m_lastPrepareTimings.spatialRefitMs = spatial.refitMs; renderer.m_lastPrepareTimings.spatialBuildMs = spatial.buildMs;
    renderer.m_lastPrepareTimings.spatialChangedBounds = spatial.changedBounds; renderer.m_lastPrepareTimings.spatialReusedBounds = spatial.reusedBounds;
    renderer.m_lastPrepareTimings.spatialDirtyLeaves = spatial.dirtyLeaves; renderer.m_lastPrepareTimings.spatialRefitNodes = spatial.refitNodes;
    renderer.m_lastPrepareTimings.spatialRebuilds = spatial.rebuilds; renderer.m_lastPrepareTimings.spatialQualityRebuilds = spatial.qualityRebuilds;
    renderer.m_lastPrepareTimings.spatialMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - spatialStart).count();
}

}
