#pragma once
#include <mutex>
#include "Core/Rendering/Instancing/PreparedInstanceDraw.h"
#include "Core/Rendering/Atmosphere/PhysicalSky.h"
#include "Core/Rendering/VegetationInteraction.h"
#include "Core/Rendering/Visibility/OcclusionBuffer.h"
#include "Core/Rendering/Visibility/RenderBoundsCache.h"
#include "Core/Rendering/Instancing/DrawBatchPreparation.h"
#include "Core/Rendering/ShaderSourceCache.h"
#include "Core/Rendering/Textures/TextureFootprintCache.h"
#include "Core/Rendering/Instancing/UploadRecordCache.h"
#include "Core/Rendering/Instancing/PersistentInstanceBatches.h"
#include "Core/Rendering/Instancing/InstanceTilePreparation.h"
#include "Core/Graphics/IPipelineState.h"
#include "Core/Graphics/IGraphicsBuffer.h"
#include "Core/Graphics/GraphicsCommandPacket.h"
#include "Core/Rendering/Lighting/Pipelines/Realtime/RealtimeLightingPipeline.h"
#include "Core/Rendering/Lighting/Pipelines/Baked/BakedLightingPipeline.h"
#include "Core/Rendering/Diagnostics/RenderPerformance.h"
#include "Core/Rendering/Visibility/RenderSpatialIndex.h"
#include "Core/Rendering/Instancing/AutomaticInstancing.h"
#include "Core/Rendering/Diagnostics/PerformanceHeat.h"
#include "Core/Rendering/SceneViewOverlays.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Scene/Scene.h"
#include "Core/Scene/SceneObserver.h"
#include "Core/Threading/JobScheduler.h"
#include "Core/Components/Lighting/LightProbe.h"

#include <array>
#include "Core/Rendering/SceneRenderer/Passes/SceneTerrainVirtualTexture.h"
#include "Core/Rendering/SceneRenderer/Frame/MeshDrawConfig.h"
#include "Core/Rendering/Lod/CellHandover.h"
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Engine::Renderers { class UIRenderer; }
namespace Engine::UI { struct UIDrawList; }
namespace Engine::Components { class RoadKit; struct MeshRenderState; }

namespace Engine::Rendering
{
struct ParticleFrame;
struct TerrainFrame;
struct MaterialRenderRecord;
struct TerrainDrawRecord;
struct OccluderGeometry;
class SceneInstanceBatching;
class ScenePortalRendering;
class ScenePortalViewScheduling;
class SceneRendererDebugPipelines;
class SceneRendererDirectionalShadowSubmission;
class SceneRendererDrawPreparation;
class SceneRendererFramePreparation;
class SceneRendererGeometrySubmission;
class SceneRendererLighting;
class SceneRendererLodSelection;
class SceneRendererMaterialShaders;
class SceneRendererObjectPipelines;
class SceneRendererObjectRecordUpload;
class SceneRendererParticles;
class SceneRendererPipelines;
class SceneRendererResources;
class SceneRendererShadows;
class SceneRendererViewPreparation;
class SceneRendererVisibility;
class RenderSystem;
class BakedLightingData;
class EnvironmentMap;
struct RetainedDrawCache;

// ---------------------------------------------------------------------------
// SceneRenderer
//
// Draws one Scene. Owns every GPU resource, cache and statistic needed to turn
// the scene's objects into frames: pipelines, upload buffers, frame items,
// shadow/occlusion/cluster caches, material shaders, LOD and instancing
// state, the scene UI renderer and the lighting pipelines.
//
// The Scene owns object memory only and does not know this class exists.
// Renderers are owned by Engine::Rendering::RenderSystem, one per Scene,
// created on first use and destroyed when the Scene is destroyed:
//
//   auto& renderer = Engine::Rendering::RenderSystem::For(scene);
//   renderer.PrepareRenderFrame();
//   renderer.Render(context, aspect, camera);
//
// The renderer reads the scene (objects, settings, transforms) and keeps its
// caches coherent through ISceneObserver notifications.
// ---------------------------------------------------------------------------
class SceneRenderer final : public Engine::Scene::ISceneObserver
{
public:
    using Scene = Engine::Scene::Scene;
    using Object = Engine::Core::Object;
    using Camera = Engine::Components::Camera;
    using IGraphicsProvider = Engine::Graphics::IGraphicsProvider;
    using IGraphicsContext = Engine::Graphics::IGraphicsContext;
    using IPipelineState = Engine::Graphics::IPipelineState;
    using IGraphicsBuffer = Engine::Graphics::IGraphicsBuffer;
    using SpatialWarpSnapshot = Scene::SpatialWarpSnapshot;
    using RetiredGraphicsResources = Scene::RetiredGraphicsResources;

    // Use RenderSystem::For(scene); a renderer is bound to one scene for life.
    SceneRenderer(Scene& scene, IGraphicsProvider* graphicsProvider);
    ~SceneRenderer() override;
    SceneRenderer(const SceneRenderer&) = delete;
    SceneRenderer& operator=(const SceneRenderer&) = delete;

    Scene& GetScene() { return m_scene; }
    const Scene& GetScene() const { return m_scene; }
    IGraphicsProvider* GetGraphicsProvider() const { return m_graphicsProvider; }

    // Adds the renderer's retired pipelines and shadow textures to resources
    // the scene retired (RenderSystem::TakeRetiredGraphicsResources).
    void TakeRetiredGraphicsResources(RetiredGraphicsResources& retired);

    // ---- ISceneObserver -------------------------------------------------------
    void OnObjectsClearing() override;
    void OnStructureChanged(Object* owner) override;
    void OnBackgroundWorkFence() override;
    void OnSceneDestroying() override;

    struct NativeRenderPacket;
    struct NativePacketRecycler;

    // Values recording reads that the scene owns (plan A1, todo.md "frame as
    // a pipeline"): copied at the end of PrepareRenderFrame and carried by the
    // packet, so the next frame's update and preparation may change the scene
    // while this frame records. Render publishes the packet's copy as the
    // job context (JobScheduler::ContextScope), so worker jobs of a pass see
    // it too; the Frame*() accessors read it there and the live scene
    // everywhere else (preparation, the editor's immediate paths).
    // What recording reads from a camera, taken when the packet is taken:
    // Camera::GetViewMatrix and the Transform world getters refresh the
    // transform's lazy cache (a write), and the camera moves during the next
    // update. Render looks its camera up here (FrameCamera) and reads the
    // live camera only when it was not captured (immediate editor paths).
    struct CameraSnapshot
    {
        const Camera* camera = nullptr;    // the key; never dereferenced while recording
        bool hasOwner = false;
        glm::mat4 authoredWorld{1.f};      // owner world (matrix layer applied)
        bool insideInteriorOnlyWarp = false;
        glm::mat4 view{1.f};               // Camera::GetViewMatrix()
        // Render's view when it maps the authored world through the camera
        // domain itself (editor view without warp look-through, or a camera
        // inside an interior-only warp); valid when hasOwner and not 2D.
        bool hasEmbeddedView = false;
        glm::mat4 embeddedView{1.f};
        glm::mat4 view2D{1.f};             // the 2D editor view; valid when hasOwner and 2D
        glm::dvec3 poseEye{0.0};           // GetWorldPose().eye
        Engine::Components::Camera::Projection projection;
        bool overrideSceneEffects = false;  // Camera::overrideSceneEffects
        Engine::Model::CameraEffectsSettings effects;   // Camera::effects
    };
    struct FrameConstants
    {
        static constexpr uint32_t kTag = 0x464D4331u;   // tells it from other job contexts
        uint32_t tag = kTag;
        Engine::Model::SceneSettings settings;
        Engine::Model::GraphicsQualityValues quality;   // settings.graphicsQuality.Resolve(), once
        double elapsedTime = 0.0;
        bool mode2D = false;
        std::vector<CameraSnapshot> cameras;            // the game camera and the editor camera
        // Lists collected from the scene for the frame (A2).
        std::vector<Engine::Rendering::RealtimeLightingPipeline::LightSource> lights;
        std::shared_ptr<ParticleFrame> particles;       // SceneRendererParticles.h
        Engine::Components::LightProbeSnapshot probes;
        std::shared_ptr<TerrainFrame> terrain;          // Frame/SceneTerrainFrame.h
        // The graphics frame the packet was prepared for (A7): recording keys
        // per-frame-slot buffers and caches by these, not by the factory's
        // current values, which advance when the next frame is prepared.
        uint64_t frameSerial = 0;
        uint32_t frameSlot = 0;
        // The prepared slot's bone palette (PrepareFrameItems wrote it);
        // recording binds it, not m_boneDataBuffer (the next preparation's).
        IGraphicsBuffer* boneBuffer = nullptr;
        uint64_t materialPreparationSerial = 0;
        // m_frameSpatialManipulatorScratch as prepared (the components are
        // still read live; A2 "warp volumes").
        std::vector<Engine::Components::SpatialManipulator*> manipulators;
        // Materials still in the scene after a structure change, or null:
        // the camera pass prunes m_renderMaterialCache to them (A7: the cache
        // belongs to recording; preparation only says what is live).
        std::shared_ptr<const std::unordered_set<const Engine::Components::Material*>> liveMaterials;
        // The near/far cell handover grid the terrain manager published in its
        // update (B1: the next update publishes again while this frame records).
        CellHandover handover;
        // The sky and its environment lighting (A5): resolved in preparation
        // (ResolveSkyboxTexture, UpdateEnvironmentLighting), not while recording.
        struct Sky
        {
            // The skybox Texture (identity only, never dereferenced while
            // recording); null for no skybox (2D, disabled).
            const void* texture = nullptr;
            std::shared_ptr<Engine::Graphics::IGraphicsTexture> graphics;
            bool physical = false;   // the physical sky's panorama
            std::shared_ptr<EnvironmentMap> environment;   // m_environmentMap
            std::array<glm::vec4, 9> environmentSH{};        // m_environmentSH
            const Engine::Graphics::IGraphicsTexture* environmentSpecular = nullptr;
        } sky;
        // Light cookie and IES textures of the snapshot's lights by path (A5),
        // with the white stand-in for one still loading.
        std::vector<std::pair<std::string, std::shared_ptr<Engine::Graphics::IGraphicsTexture>>> photometry;
    };
    static const FrameConstants* RecordingConstants()
    {
        const auto* constants = static_cast<const FrameConstants*>(Engine::Threading::JobScheduler::Context());
        return constants && constants->tag == FrameConstants::kTag ? constants : nullptr;
    }
    // The packet's copy of `camera` while recording; nullptr elsewhere or
    // when the camera was not captured (read the live camera then).
    static const CameraSnapshot* FrameCamera(const Camera* camera)
    {
        const auto* constants = RecordingConstants();
        if (!constants || !camera) return nullptr;
        for (const auto& snapshot : constants->cameras)
            if (snapshot.camera == camera) return &snapshot;
        return nullptr;
    }
    static Engine::Components::Camera::Projection FrameCameraProjection(const Camera& camera)
    {
        const auto* snapshot = FrameCamera(&camera);
        return snapshot ? snapshot->projection : camera.GetProjection();
    }
    bool FrameMode2D() const
    {
        const auto* constants = RecordingConstants();
        return constants ? constants->mode2D : m_scene.IsMode2D();
    }
    const Engine::Model::SceneSettings& FrameSettings() const
    {
        const auto* constants = RecordingConstants();
        return constants ? constants->settings : m_scene.settings;
    }
    Engine::Model::GraphicsQualityValues FrameQuality() const
    {
        const auto* constants = RecordingConstants();
        return constants ? constants->quality : m_scene.settings.graphicsQuality.Resolve();
    }
    uint64_t FrameSerial() const;
    uint32_t FrameSlot() const;
    uint64_t FrameMaterialSerial() const
    {
        const auto* constants = RecordingConstants();
        return constants ? constants->materialPreparationSerial : m_materialPreparationSerial;
    }
    double FrameElapsedTime() const
    {
        const auto* constants = RecordingConstants();
        return constants ? constants->elapsedTime : m_scene.GetElapsedTime();
    }
    // The packet's sky while recording; elsewhere (preparation, the editor's
    // immediate paths) resolved live now (owner thread).
    const FrameConstants::Sky& FrameSky();

    // Opt-in alpha-prepass experiment. Never serialized or enabled by policy.
    void SetDiagnosticOpaqueDepthEqual(bool enabled) { m_diagnosticOpaqueDepthEqual = enabled; }
    bool DiagnosticOpaqueDepthEqualReady() const { return m_diagnosticOpaqueDepthEqualReady; }
    struct PrepareTimings
    {
        double assetPublicationMs=0,texturePublicationMs=0,shaderSourcePollMs=0,shaderPipelinePublicationMs=0;
        double objectCommitMs=0,prefabInstancesMs=0,prefabSignatureMs=0,prefabSourceProbeMs=0;
        // objectCommitMs' parts: the content components' PrepareGeometry (splines, decals, curbs,
        // bridges, tunnels, water, building kits), building interiors and ground stamps, the far
        // buildings (BuildingFarMeshes::Update), road kits, and the two scene commits.
        double contentGeometryMs=0,buildingInteriorsMs=0,farBuildingsMs=0,roadKitsMs=0,sceneCommitMs=0;
        double prefabPlacementAssetsMs=0,prefabLodProfilesMs=0,prefabSourceSetMs=0;
        double prefabRegistryMs=0,prefabValidationMs=0,prefabSourceLookupMs=0;
        double prefabBuildMs=0,prefabMainBufferCreateMs=0;
        double prefabBudgetOverrunMs=0,prefabMaxLayerMs=0;
        double prefabLayers=0,prefabLayersVisited=0;
        double graphicsPreparationMs=0,nativeBuffersMs=0;
        double lookupMs = 0.0;
        double itemsMs = 0.0;
        double itemValidationMs=0, itemTexturesMs=0, itemShadersMs=0;
        double itemMeshStateMs=0, itemBoundsMs=0, itemLodMs=0, itemBuildMs=0;
        // PrepareFrameItems' parts: the item loop, the reused items' refresh, slot cleanup and assignment.
        double itemLoopMs=0, itemRefreshMs=0, itemSlotCleanupMs=0, itemSlotAssignMs=0;
        uint64_t itemSerialTests=0;   // cached items tested in the serial loop (not on the workers)
        uint64_t itemShaderRequests=0, itemShaderResolutions=0;
        double boneUploadMs = 0.0;
        double capacityMs = 0.0;
        double spatialMs = 0.0;
        uint64_t boundsReused=0,boundsUpdated=0;
        uint64_t staticRenderItemsReused=0,staticRenderItemsUpdated=0;
        uint64_t disabledRenderItemsSkipped=0;
        uint64_t instancedRenderItemsReused=0,instancedRenderItemsUpdated=0;
        double workerMs=0,mainJobMs=0,workerWaitMs=0,workerQueueMs=0;
        double transformsMs=0,transformSnapshotMs=0,transformComputeMs=0,transformCommitMs=0;
        uint64_t transformLocalUpdated=0,transformWorldUpdated=0,transformWorldReused=0,transformLevels=0;
        uint64_t transformStructureFallback=0;
        double spatialIndexMs=0,spatialCompareMs=0,spatialRefitMs=0,spatialBuildMs=0;
        uint64_t spatialActiveSlots=0,spatialRetainedSlots=0;
        uint64_t spatialChangedBounds=0,spatialReusedBounds=0,spatialDirtyLeaves=0,spatialRefitNodes=0;
        uint64_t spatialRebuilds=0,spatialQualityRebuilds=0;
    };
    struct FrameUploadStats
    {
        uint64_t bytes=0, bufferAllocations=0, allocatorGrowths=0;
    };
    FrameUploadStats GetCurrentFrameUploadStats() const
    {
        if (!m_activeFrameUploadContext) return {};
        return {m_activeFrameUploadContext->uploadedBytes,
            m_activeFrameUploadContext->bufferAllocations,
            m_activeFrameUploadContext->allocatorGrowths};
    }
    const PrepareTimings& GetLastPrepareTimings() const { return m_lastPrepareTimings; }
    using RenderCpuTimings = Engine::Rendering::RenderCpuTimings;
    const RenderCpuTimings& GetLastRenderCpuTimings() const { return m_lastRenderCpuTimings; }
    // Most expensive draws from the last Performance render mode frame.
    PerformanceHeatSnapshot GetPerformanceHeatSnapshot() const
    {
        return m_performanceHeat.GetSnapshot();
    }
    const std::array<uint64_t,3>& GetScreenLodCounts() const { return m_screenLodCounts; }
    void ResetRenderCpuTimings() { m_lastRenderCpuTimings={}; }
    bool automaticInstancing = true;
    bool gpuInstanceCulling = true;
    // Draw all objects and scene helpers (grid).
    // context: Graphics rendering context (API-agnostic command recorder)
    // aspect: Viewport aspect ratio
    // cameraOverride: if non-null, use this camera instead of the editor camera.
    // includeEditorVisuals: draws editor-only overlays such as the grid and
    // selected-object outline. Game cameras must pass false.
    // PrepareRenderFrame() performs the camera-independent scene walk once;
    // multiple views can then reuse the resulting object, light, material,
    // and skin data.
    // Editor replay packets can defer publication to the following simulation
    // commit. Object mutations still commit before rendering in either mode.
    void PrepareRenderFrame(bool publishSnapshot = true);
    std::shared_ptr<const NativeRenderPacket> TakeNativeRenderPacket();
    // After the last pass that reads a native packet's items: an occlusion job
    // frame preparation started and no camera pass adopted still reads them.
    void EndNativePacketRecording(const NativeRenderPacket& packet);
    // Pipelined frame, late latch (todo.md B4): just before `packet` records
    // (owner thread, before the next update runs), points the packet's
    // snapshot of `camera` along the look its object's CameraLateLatch
    // component gives for the newest input; the early occlusion build
    // preparation started restarts with that view. Only for a view that is
    // the camera's own (no spatial manipulators, not 2D, target-based look).
    // True when the view changed.
    bool LateLatchCamera(const NativeRenderPacket& packet, const Engine::Components::Camera& camera);
    // Pipelined frame (todo.md B2b): whether the update may run beside the
    // whole recording of `packet`, not only beside its back half. False when
    // recording still reads live scene state: portals and warp volumes
    // (manipulators, warped buffers) or ENGINE_VISIBILITY_OCCLUSION_MESHES=1
    // (live instance sources). ENGINE_FRONT_HALF_WAIT=1 keeps the wait (A/B).
    bool RecordsWithoutFrontHalfWait(const NativeRenderPacket& packet) const;
    // Whether the next frame may be prepared while `packet` still records
    // (todo.md B2a): the same conditions without the A/B wait switch.
    bool RecordsBesidePreparation(const NativeRenderPacket& packet) const;
    void RetainNativePacketMeshBuffers(const NativeRenderPacket& packet,
        Engine::Graphics::GraphicsCommandPacket& commands) const;
    // ENGINE_MESH_STATE_VERIFY=1, after a pipelined frame recorded beside the
    // next update (todo.md B1): the packet's mesh states whose instance data
    // was edited in place (revision moved) since the state was built. The
    // phase 6 checks see edits before the overlap; this one also those during it.
    void VerifyPacketInstanceData(const NativeRenderPacket& packet) const;
    bool IsRecordingNativeCommands() const { return t_recordingNativeCommands; }
    // Record queued GPU particle steps before a Vulkan render pass begins.
    void RecordGpuParticleSimulation(IGraphicsContext* context);
    void Render(IGraphicsContext* context, float aspect,
        Camera* cameraOverride = nullptr, bool includeEditorVisuals = true,
          uint32_t viewportWidth = 0u, uint32_t viewportHeight = 0u,
          bool shadowOnly = false,
          const NativeRenderPacket* nativePacket = nullptr,
          int terrainObjectDisplayLod = -1,
          int sceneViewRenderMode = -1);
    // Bytes of object records made visible to the GPU by the most recent
    // Render call. This excludes vertex, light, and bone buffers.
    uint64_t GetLastObjectDataUploadBytes() const
    {
        return m_lastObjectDataUploadBytes;
    }
    uint32_t GetLastOcclusionCulledCount() const
    {
        return m_lastOcclusionCulledCount;
    }
    void SetLastNativeOcclusionCulledCount(uint32_t count)
    { m_scene.AssertOwnerThread(); m_lastOcclusionCulledCount = count; }
    uint32_t GetLastTerrainOcclusionCulledCount() const
    {
        return m_lastTerrainOcclusionCulledCount;
    }
    uint32_t GetLastOrdinaryDrawCount() const
    {
        return m_lastOrdinaryDrawCount;
    }
    uint64_t GetLastOrdinaryTriangleCount() const
    {
        return m_lastOrdinaryTriangleCount;
    }
    uint32_t GetLastParticlePortalDrawCount() const
    {
        return m_lastParticlePortalDrawCount;
    }
    uint32_t GetLastSkinnedObjectCount() const
    {
        return m_lastSkinnedObjectCount;
    }
    uint32_t GetLastRealtimeLightCount() const { return m_frameLightCount; }
    struct ShadowDebugSnapshot
    {
        bool enabled = false;
        bool hasSelectedLight = false;
        std::string selectedLight;
        glm::vec3 directionToLight { 0.f, 1.f, 0.f };
        uint32_t atlasResolution = 0;
        uint64_t atlasAllocationGeneration = 0;
        uint32_t cascadeCount = 0;
        uint32_t refreshedCascadeMask = 0; // Tiles rendered in the latest shadow pass.
        glm::vec4 cascadeSplits { 0.f };
        std::array<glm::vec3, 4> cascadeCenters{};
        std::array<float, 4> cascadeRadii{};
        uint32_t casterCount = 0;
        uint32_t submittedCasterDrawCount = 0;
        uint32_t bakedReceiverCount = 0;
        uint32_t dynamicReceiverCount = 0;
        uint32_t portalAtlasCount = 0;
        uint32_t renderedPortalAtlasCount = 0;
        uint32_t portalAtlasResolution = 0;
    };
    const ShadowDebugSnapshot& GetShadowDebugSnapshot() const
    {
        return m_shadowDebugSnapshot;
    }
    struct ShadowCpuTiming
    {
        Engine::Rendering::InstanceStorageTimings instances;
        uint64_t explicitInstanceDraws=0, automaticDraws=0, ordinaryDraws=0, gpuGrassBatches=0;
        // Drawn into the redrawn cascades: instanced placements as their
        // batches' latest cull readback kept them (a few frames old), and
        // ordinary draws' triangles as submitted.
        uint64_t drawnPlacements=0, drawnTriangles=0;
        double scenePreparationMs = 0;
        double cascadeCullingMs = 0;
        double recordUploadMs = 0;
        double drawSubmissionMs = 0;
        double constantBindingMs = 0;
        double textureBindingMs = 0;
        double geometryDrawMs = 0;
        double submissionWallMs = 0, maxBatchMs = 0;
        uint64_t submissionThreadCycles = 0;
        double passRestoreMs = 0;
        double portalMs = 0;
        double totalMs = 0;
        // Directional cascades (atlas tiles) re-rendered this frame, as a bit
        // mask; the others were kept from earlier frames.
        uint32_t refreshedCascadeMask = 0;
        // Grid cells of the far cascade redrawn by a region refresh this
        // frame (0: none, or the whole tile when its bit is in the mask).
        uint32_t farRegionCells = 0;
    };
    const ShadowCpuTiming& GetLastShadowCpuTiming() const
    {
        return m_lastShadowCpuTiming;
    }
    // ---- View overlays (render input) ---------------------------------------
    // A host (the editor) binds overlays it owns; the pointer must outlive the
    // binding. Unbound scenes render with defaults.
    void SetViewOverlays(const Engine::Rendering::SceneViewOverlays* overlays)
    { m_viewOverlays = overlays; m_renderFramePrepared = false; }
    const Engine::Rendering::SceneViewOverlays& GetViewOverlays() const
    {
        static const Engine::Rendering::SceneViewOverlays none;
        return m_viewOverlays ? *m_viewOverlays : none;
    }
    // Call after changing bound overlays that affect prepared frame data
    // (mesh edit pose, weight paint).
    void InvalidatePreparedFrame() { m_renderFramePrepared = false; }
    void SetDistanceLightingSettings(
        const Engine::Model::DistanceLightingSettings& distanceSettings)
    {
        m_distanceLightingSettings = distanceSettings;
    }
    // Output pixels per rendered pixel (>= 1) when views render below their
    // output size and are upscaled. Detail choices (LOD coverage, the detail
    // budget, texture footprints) use output pixels so a lower render scale
    // does not also coarsen meshes and textures; rasterisation, jitter,
    // occlusion and screen-space passes keep the render size. Set before
    // Render, on the thread that calls it.
    void SetDetailResolutionScale(float scale)
    {
        m_detailResolutionScale = std::isfinite(scale) ? std::max(1.f, scale) : 1.f;
    }
    void SetRealtimeShadowSettings(
        const Engine::Model::RealtimeShadowSettings& shadowSettings)
    {
        m_realtimeShadowSettings = shadowSettings;
    }
    // Discard retained directional tiles after external caster changes, or
    // to request a complete reference refresh in rendering diagnostics.
    void InvalidateDirectionalShadowCache()
    { m_scene.AssertOwnerThread(); m_directionalShadowCacheValid=false; }
    // Pointer coordinates relative to the surface displaying the game render
    // target, used to keep embedded-view UI hit bounds aligned.
    void SetUiPointerInput(float x, float y, float viewportWidth,
        float viewportHeight, bool hovered, bool mouseDown);
    // Game: screen-space UI is drawn on the presented image after
    // post-processing (RenderUiOverlay, IGameRenderer::SetOverlayCommands),
    // so camera passes (includeEditorVisuals false) leave it out. TAA, FXAA,
    // bloom, tone mapping and upscaling then never touch UI.
    void SetUiDrawnAsOverlay(bool overlay) { m_uiDrawnAsOverlay = overlay; }
    // Records the scene's UI for the presented image: full output viewport,
    // text rasterized for outputHeight pixels. False when the renderer has
    // no presentation-target UI pipelines (the caller should then not set
    // SetUiDrawnAsOverlay). Owner thread: PrepareUiOverlay + RecordUiOverlay.
    bool RenderUiOverlay(IGraphicsContext* context, uint32_t outputWidth, uint32_t outputHeight);
    // The two halves (todo.md A3): the owner thread builds the frame's UI draw
    // list in preparation (layout, button interaction, text runs; null when
    // there is no UI); recording replays it on any thread without reading the
    // scene. RecordUiOverlay with a null list records nothing but still
    // reports whether the overlay is supported.
    std::shared_ptr<const Engine::UI::UIDrawList> PrepareUiOverlay(uint32_t outputWidth, uint32_t outputHeight);
    bool RecordUiOverlay(IGraphicsContext* context, uint32_t outputWidth, uint32_t outputHeight,
        const Engine::UI::UIDrawList* list) const;
    bool SupportsUiOverlay() const;
    void CaptureEmbeddedUiInput(Engine::Core::NativeInputSnapshot& input) const;
    Engine::Model::BakeResult BakeLighting(
        const std::string& assetsDirectory = "Assets",
        const std::string& sceneName = "Scene",
        const Engine::Model::BakedLightingSettings& bakeSettings = {},
        const std::function<void(float)>& progress = {},
        const std::function<bool()>& cancelled = {});
    void ClearBakedLighting();
    void SetLightingBakeStatus(std::string status)
    { m_scene.AssertOwnerThread(); m_lightingBakeStatus = std::move(status); }
    const std::string& GetLightingBakeStatus() const { return m_lightingBakeStatus; }
    const Engine::Components::Texture* GetSkyboxPreviewTexture();

private:
    // Fills a CameraSnapshot for TakeNativeRenderPacket (owner thread).
    CameraSnapshot CaptureCameraSnapshot(const Camera& camera) const;
    friend class SceneInstanceBatching;
    friend class TerrainVirtualTexture;
    friend class ScenePortalRendering;
    friend class ScenePortalViewScheduling;
    friend class SceneRendererDebugPipelines;
    friend class SceneRendererDirectionalShadowSubmission;
    friend class SceneRendererDrawPreparation;
    friend class SceneRendererFramePreparation;
    friend class SceneRendererGeometrySubmission;
    friend class SceneRendererLighting;
    friend class SceneRendererLodSelection;
    friend class SceneRendererMaterialShaders;
    friend class SceneRendererObjectPipelines;
    friend class SceneRendererObjectRecordUpload;
    friend class SceneRendererParticles;
    friend class SceneRendererPipelines;
    friend class SceneRendererResources;
    friend class SceneRendererShadows;
    friend class SceneRendererViewPreparation;
    friend class SceneRendererVisibility;
    friend class RenderSystem;

    // Builds GPU resources (constant buffers, pipelines, UI renderer).
    void Initialize();

    // Scene GPU-resource lifetime the passes share (Scene keeps these because
    // components retire their own buffers there too).
    bool DefersGraphicsRetirement() const { return m_scene.m_deferGraphicsRetirement; }
    const Engine::Components::TransformHierarchy& SceneTransforms() const { return m_scene.m_transformHierarchy; }

    Scene& m_scene;
    IGraphicsProvider* m_graphicsProvider = nullptr;
    std::unique_ptr<IPipelineState> m_gridPipeline;
    std::unique_ptr<IGraphicsBuffer> m_gridConstantBuffer;
    void* m_gridCBMapped = nullptr;

    struct ParticleDrawSlot
    {
        struct Batch
        {
            uint32_t first = 0;
            uint32_t count = 0;
            std::shared_ptr<Engine::Graphics::IGraphicsTexture> texture;   // ParticleFrame::Batch
            bool alphaBlend = false;
            const Object* owner = nullptr;
            float softness = 0.f;         // ParticleEmitter::softness
            float nearFadeDistance = 0.f; // ParticleEmitter::nearFadeDistance
            bool textured = false;
        };
        struct FluidSurfaceBatch
        {
            std::unique_ptr<IGraphicsBuffer> particles;
            const Object* owner = nullptr;
            float opacity = 1.f;
            uint32_t count = 0;
        };
        std::unique_ptr<IGraphicsBuffer> vertices;
        std::unique_ptr<IGraphicsBuffer> constants;
        void* mappedVertices = nullptr;
        void* mappedConstants = nullptr;
        uint32_t vertexCapacity = 0;
        uint32_t constantCapacity = 0;
        uint32_t particleCount = 0;
        uint32_t constantCursor = 0;
        uint64_t preparedSerial = 0;
        std::vector<Batch> batches;
        std::vector<FluidSurfaceBatch> fluidSurfaces;
        // One fog record (camera position + fog0..3) per particle pass this
        // frame (main view and each portal view); reused across frames.
        std::vector<std::unique_ptr<IGraphicsBuffer>> fogBuffers;
        uint32_t fogCursor = 0;
    };
    // Height fog of the current lit camera view, packed for
    // AtmosphereFog.hlsli; zero when the view has no fog. Particles read it.
    std::array<glm::vec4, 4> m_viewAtmosphereFog{};
    // SceneRenderMode::Levels this frame: terrain draws carry their chunk level.
    bool m_levelDebugDraws = false;
    // ENGINE_TERRAIN_LEVEL_DEBUG=3, every third frame: terrain draws output
    // their distance to the camera instead (boundary measurements).
    bool m_levelDistanceDraws = false;
    // Occlusion probe log (ENGINE_OCCLUSION_PROBE; SceneRendering, InstanceCull.hlsl).
    std::unique_ptr<Engine::Graphics::IGraphicsBuffer> m_occlusionHistory;
    // Per-pass state (.md/parallel_recording.md, stage 2). Render marks the
    // thread recording a shadow pass (t_shadowPass); these accessors give the
    // camera pass the members above and below (what the benchmark, overlay
    // and editor read) and a shadow pass its own copies, so the two passes
    // can record on different threads without writing the same state. A
    // shadow pass's copies are never read: every Render reset them before,
    // and the camera pass, recorded after it, overwrote them.
    static thread_local bool t_shadowPass;
    // A shadow cascade recording on a job (todo.md C1): the context the
    // automatic groups record into instead of the pass's, or null.
    static thread_local Engine::Graphics::IGraphicsContext* t_shadowCascadeContext;
    // Each cascade's packets (SceneRendererDirectionalShadowSubmission).
    std::array<Engine::Graphics::GraphicsCommandPacketPool, 4> m_shadowCascadePackets;
    // Persistent object slots the recorded frame addresses (its packet's
    // count, or m_renderObjectSlotCount on the immediate paths). Set by
    // Render for its duration; preparation may grow the live count meanwhile.
    static thread_local uint32_t t_passObjectSlotCount;
    // True on a thread inside Render: shared helpers count into PassTimings()
    // there, and into m_lastPrepareTimings only when preparation calls them.
    static thread_local bool t_recordingPass;
    struct ShadowPassState
    {
        RenderCpuTimings timings;
        std::array<uint64_t,3> screenLodCounts{};
        uint64_t objectDataUploadBytes = 0;
        uint32_t occlusionCulled = 0, terrainOcclusionCulled = 0;
        uint32_t ordinaryDraws = 0;
        uint64_t ordinaryTriangles = 0;
        uint32_t particlePortalDraws = 0;
        bool levelDebugDraws = false;
    } m_shadowPassState;
    // A job recording part of a pass into counters of its own, added to the
    // pass's after it (the shadow pass's parallel batch replay), or null.
    static thread_local RenderCpuTimings* t_passTimingsOverride;
    RenderCpuTimings& PassTimings()
    {
        if (t_passTimingsOverride) return *t_passTimingsOverride;
        return t_shadowPass ? m_shadowPassState.timings : m_lastRenderCpuTimings;
    }
    std::array<uint64_t,3>& PassScreenLodCounts() { return t_shadowPass ? m_shadowPassState.screenLodCounts : m_screenLodCounts; }
    uint64_t& PassObjectDataUploadBytes() { return t_shadowPass ? m_shadowPassState.objectDataUploadBytes : m_lastObjectDataUploadBytes; }
    uint32_t& PassOcclusionCulled() { return t_shadowPass ? m_shadowPassState.occlusionCulled : m_lastOcclusionCulledCount; }
    uint32_t& PassTerrainOcclusionCulled() { return t_shadowPass ? m_shadowPassState.terrainOcclusionCulled : m_lastTerrainOcclusionCulledCount; }
    uint32_t& PassOrdinaryDraws() { return t_shadowPass ? m_shadowPassState.ordinaryDraws : m_lastOrdinaryDrawCount; }
    uint64_t& PassOrdinaryTriangles() { return t_shadowPass ? m_shadowPassState.ordinaryTriangles : m_lastOrdinaryTriangleCount; }
    uint32_t& PassParticlePortalDraws() { return t_shadowPass ? m_shadowPassState.particlePortalDraws : m_lastParticlePortalDrawCount; }
    bool& PassLevelDebugDraws() { return t_shadowPass ? m_shadowPassState.levelDebugDraws : m_levelDebugDraws; }
    auto& PassScreenLodHistory() { return t_shadowPass ? m_shadowScreenLodHistory : m_screenLodHistory; }
    // State both passes share (.md/parallel_recording.md, stage 3): the
    // placement pool's registrations and uploads, persistent and automatic
    // instance batches, the placement LOD-range cache, lazily created
    // pipelines and the retired-buffer lists. Recursive: guarded sections
    // nest (a batch rebuild retires buffers). Uncontended while the passes
    // record one after the other.
    std::recursive_mutex m_recordingMutex;
    // State only camera passes touch (the placement LOD-range cache, material
    // records, probe sampling, terrain materials): its own lock, so a camera
    // pass never waits for the parallel shadow pass's batching and uploads,
    // which hold m_recordingMutex for milliseconds (1-2 ms a frame of camera
    // waits, 2026-12-05). Taken before m_recordingMutex, never after it.
    std::recursive_mutex m_cameraRecordingMutex;
public:
    // Parallel recording (.md/parallel_recording.md): set on the thread that
    // records a shadow pass; Render calls it once the pass has collected its
    // lights, prepared and committed its cascades (the split), or on exit.
    // The camera pass may start recording from then on.
    static thread_local std::function<void()>* t_shadowPreparedSignal;
    // Pipelined frame (todo.md B1): set on the thread that records a pass
    // (camera or shadow) of a frame whose next update waits for the front
    // halves. Render takes it (nested passes do not see it) and calls it once
    // the pass reaches phase 6 with every live-scene read of its front half
    // done (visibility, draw preparation, the CPU occlusion builds that read
    // occluder vertices), or on exit: always on exit when the frame has
    // spatial manipulators or portal views (their passes read the live scene
    // later on).
    static thread_local std::function<void()>* t_frontHalfSignal;
    // Set on the thread recording the camera pass alongside a parallel
    // shadow pass: the camera pass keeps the render pass buffers the shadow
    // pass selected instead of exchanging in its own set (an exchange swaps
    // the shadow buffers out from under the worker). The passes write
    // disjoint halves of a set: the shadow pass the shadow records and
    // constants, the camera pass the object ones.
    static thread_local bool t_shareRenderPassBuffers;
private:
    std::unique_lock<std::recursive_mutex> LockRecordingShared() { return std::unique_lock<std::recursive_mutex>(m_recordingMutex); }
    template<class Buffer> void RetireSceneBuffer(Buffer&& buffer)
    { m_scene.QueueRetiredRenderBuffer(std::unique_ptr<IGraphicsBuffer>(std::forward<Buffer>(buffer))); }
    std::unique_ptr<IPipelineState> m_particlePipeline;
    std::unique_ptr<IPipelineState> m_particleAlphaPipeline;
    std::unique_ptr<IPipelineState> m_particlePortalPipeline;
    std::unique_ptr<IPipelineState> m_particlePortalAlphaPipeline;
    std::unique_ptr<IPipelineState> m_particleGpuPipeline;
    std::unique_ptr<IPipelineState> m_particleGpuAlphaPipeline;
    std::unique_ptr<IPipelineState> m_particleGpuPortalPipeline;
    std::unique_ptr<IPipelineState> m_particleGpuPortalAlphaPipeline;
    std::unique_ptr<IPipelineState> m_fluidSurfacePipeline;
    std::unique_ptr<IPipelineState> m_fluidSurfacePortalPipeline;
    std::vector<ParticleDrawSlot> m_particleDrawSlots;

    std::unique_ptr<IPipelineState> m_skyboxPipeline;
    std::unique_ptr<IPipelineState> m_portalSkyboxStencilReadPipeline;
    // Volumetric clouds (Shaders/Clouds/Clouds.hlsl): a compute march at half
    // resolution into m_cloudSamples, composited over the sky by m_cloudPipeline.
    std::unique_ptr<IPipelineState> m_cloudPipeline;
    std::unique_ptr<IPipelineState> m_cloudMarchPipeline;
    std::unique_ptr<IGraphicsBuffer> m_cloudSamples;
    uint64_t m_cloudSampleCapacity = 0;
    bool m_cloudsMarched = false; // this view's march is ready to composite
    // Screen-space ambient occlusion (SceneSettings::ambientOcclusion,
    // Shaders/AmbientOcclusion): after the main view's draws, the scene depth
    // is copied into m_ambientOcclusionDepth and GTAO writes one of two
    // buffers (the other is its history). Draws bind the latest at
    // structured slot 47; m_ambientOcclusionOff (an invalid header) when
    // there is none.
    std::unique_ptr<IPipelineState> m_ambientOcclusionPipeline;
    std::unique_ptr<IGraphicsBuffer> m_ambientOcclusionDepth;
    // Screen-space reflections (SceneSettings::screenSpaceReflections,
    // Shaders/ReflectionColor): in the same pass the scene colour is copied
    // into m_sceneColorCopy and packed at half resolution into the AO buffer,
    // whose depth Object.hlsl traces reflection rays through next frame.
    std::unique_ptr<IPipelineState> m_reflectionColorPipeline;
    std::unique_ptr<IGraphicsBuffer> m_sceneColorCopy;
    uint64_t m_sceneColorCopyBytes = 0;
    // GPU occlusion pyramid built from the main view's depth copy after the
    // AO pass (Shaders/InstanceCull/DepthPyramid.hlsl); the next frame's
    // camera culling tests against it when the camera has barely moved
    // (SceneRendererLighting::DepthPyramidForCulling).
    std::unique_ptr<IPipelineState> m_depthPyramidPipeline;
    std::unique_ptr<IGraphicsBuffer> m_depthPyramid;
    uint64_t m_depthPyramidBytes = 0;
    bool m_depthPyramidValid = false;
    const void* m_depthPyramidCamera = nullptr;
    glm::vec3 m_depthPyramidPosition{0.f}, m_depthPyramidForward{0.f, 0.f, -1.f};
    uint32_t m_depthPyramidViewportWidth = 0, m_depthPyramidViewportHeight = 0;
    uint64_t m_depthPyramidFrameSerial = 0;
    std::array<std::unique_ptr<IGraphicsBuffer>, 2> m_ambientOcclusionBuffers;
    std::unique_ptr<IGraphicsBuffer> m_ambientOcclusionOff;
    uint64_t m_ambientOcclusionDepthBytes = 0, m_ambientOcclusionBufferBytes = 0;
    uint32_t m_ambientOcclusionLatest = 0;  // buffer written last
    bool m_ambientOcclusionReady = false;   // latest holds this view's AO
    // m_ambientOcclusionDepth holds the current main view's depth (copied
    // by the AO pass, or by soft particles when AO is off). Reset per view.
    bool m_sceneDepthCopied = false;
    // Main view extent and reverse-Z reconstruction (view depth =
    // y / (depth - x)), recorded by ComputeAmbientOcclusion; zero when the
    // view is not a perspective one.
    uint32_t m_sceneDepthWidth = 0, m_sceneDepthHeight = 0;
    glm::vec2 m_sceneDepthReconstruct{ 0.f };
    uint32_t m_ambientOcclusionFrame = 0;
    // Physical sky (SceneSettings::physicalSky): model + panorama, rebuilt on
    // a worker, and this view's atmosphere terms at the camera
    // (SceneRendererLighting::ApplyPhysicalAtmosphere). Ready is false while
    // the sky is off or still building; the HDRI sky and height fog apply then.
    Engine::Rendering::PhysicalSky m_physicalSky;
    bool m_physicalAtmosphereReady = false;
    glm::vec3 m_physicalToSun{ 0.f, 1.f, 0.f };
    glm::vec3 m_physicalSunIlluminance{ 0.f };    // after the atmosphere
    glm::vec3 m_physicalMultipleScattering{ 0.f }; // Psi_ms x sun illuminance
    std::unique_ptr<IGraphicsBuffer> m_skyboxConstantBuffer;
    void* m_skyboxCBMapped = nullptr;
    // Sun disc constants of the current view (see SceneRendererLighting::ResolveSkySun).
    glm::vec4 m_skySunDirection{ 0.f };
    glm::vec4 m_skySunRadiance{ 0.f };
    std::shared_ptr<Engine::Components::Texture> m_defaultSkyboxTexture;
    std::shared_ptr<Engine::Components::Texture> m_sceneSkyboxTexture;
    std::string m_loadedSkyboxPath;
    std::string m_environmentLightingPath;
    std::array<glm::vec4, 9> m_environmentSH{};
    std::shared_ptr<Engine::Rendering::EnvironmentMap> m_environmentMap;

    std::unique_ptr<IPipelineState> m_objectPipeline;
    std::unique_ptr<IPipelineState> m_objectDoubleSidedPipeline;
    // [doubleSided]: opaque materials with parallaxDepthOffset.
    std::array<std::unique_ptr<IPipelineState>, 2> m_objectParallaxDepthPipelines;
    // Terrain virtual texture fill (Object.hlsl VS/PSTerrainVirtualTexture);
    // null where the backend cannot build it (one colour target only).
    std::unique_ptr<IPipelineState> m_terrainVirtualTexturePipeline;
    std::unique_ptr<Engine::Rendering::TerrainVirtualTexture> m_terrainVirtualTexture;
    uint64_t m_terrainVirtualTextureSerial = UINT64_MAX;
    std::array<std::unique_ptr<IPipelineState>, 2> m_foliageDepthPipelines;
    std::array<std::unique_ptr<IPipelineState>, 2> m_foliageEqualPipelines;
    // Prepass visibility culling (SceneSettings::prepassVisibilityCulling):
    // the foliage depth prepass with a placement ID target
    // (Object.hlsl PSFoliageIdMain), PrepassVisibility.hlsl's mark and
    // compaction, the copied IDs and the per-placement flags.
    std::array<std::unique_ptr<IPipelineState>, 2> m_foliageIdPipelines;
    std::unique_ptr<IPipelineState> m_prepassMarkPipeline, m_prepassCompactPipeline;
    bool m_prepassVisibilityAttempted = false;
    std::unique_ptr<IGraphicsBuffer> m_prepassIds, m_prepassFlags;
    bool PreparePrepassVisibility(uint32_t width, uint32_t height, const IGraphicsBuffer* placementPool);
    bool RunPrepassVisibility(Engine::Graphics::IGraphicsContext* context, uint32_t width, uint32_t height,
        const std::vector<std::vector<Engine::Rendering::PreparedInstanceDraw>>& prepassDraws);
    uint64_t m_prepassIdsBytes = 0, m_prepassFlagCount = 0;
    std::unique_ptr<IPipelineState> m_objectBlendPipeline;
    std::unique_ptr<IPipelineState> m_objectBlendDoubleSidedPipeline;
    // Blended glass that writes depth (Material::glassFresnel).
    std::unique_ptr<IPipelineState> m_objectGlassPipeline;
    std::unique_ptr<IPipelineState> m_objectGlassDoubleSidedPipeline;
    std::unique_ptr<IPipelineState> m_objectWirePipeline;
    std::unique_ptr<IPipelineState> m_objectWireDoubleSidedPipeline;
    std::unique_ptr<IPipelineState> m_objectBlendWirePipeline;
    std::unique_ptr<IPipelineState> m_objectBlendWireDoubleSidedPipeline;
    std::unique_ptr<IPipelineState> m_objectPreviewPipeline;
    std::unique_ptr<IPipelineState> m_objectPreviewDoubleSidedPipeline;
    std::unique_ptr<IPipelineState> m_objectPreviewWirePipeline;
    std::unique_ptr<IPipelineState> m_objectPreviewWireDoubleSidedPipeline;
    std::unique_ptr<IPipelineState> m_objectPortalStencilWritePipeline;
    std::unique_ptr<IPipelineState> m_objectPortalStencilIncrementPipeline;
    std::unique_ptr<IPipelineState> m_objectPortalDepthResetPipeline;
    std::unique_ptr<IPipelineState> m_objectPortalStencilReadPipeline;
    std::unique_ptr<IPipelineState> m_objectPortalStencilReadDoubleSidedPipeline;
    std::unique_ptr<IPipelineState> m_objectPortalStencilReadBlendPipeline;
    std::unique_ptr<IPipelineState> m_objectPortalStencilReadBlendDoubleSidedPipeline;
    std::unique_ptr<IPipelineState> m_objectPortalStencilReadWirePipeline;
    std::unique_ptr<IPipelineState> m_objectPortalStencilReadWireDoubleSidedPipeline;
    std::unique_ptr<IPipelineState> m_objectPortalStencilReadBlendWirePipeline;
    std::unique_ptr<IPipelineState> m_objectPortalStencilReadBlendWireDoubleSidedPipeline;
    std::unique_ptr<IPipelineState> m_objectPortalStencilReadPreviewPipeline;
    std::unique_ptr<IPipelineState> m_objectPortalStencilReadPreviewDoubleSidedPipeline;
    std::unique_ptr<IPipelineState> m_objectPortalStencilReadPreviewWirePipeline;
    std::unique_ptr<IPipelineState> m_objectPortalStencilReadPreviewWireDoubleSidedPipeline;
    std::unique_ptr<IPipelineState> m_objectSpatialDebugPipeline;
    std::unique_ptr<IPipelineState> m_objectSpatialDebugWirePipeline;
    std::unique_ptr<IPipelineState> m_objectOutlinePipeline;
    std::unique_ptr<IPipelineState> m_pmxOutlinePipeline;
    std::unique_ptr<IPipelineState> m_directionalShadowPipeline;
    std::unique_ptr<IPipelineState> m_directionalShadowDoubleSidedPipeline;
    std::unordered_map<const IPipelineState*, std::unique_ptr<IPipelineState>>
        m_terrainPipelineByBase;
    // Lean static vertex twins (Mesh::UsesSurfaceVertexFormat): each full
    // pipeline's surface-format variant, and back.
    std::unordered_map<const IPipelineState*, std::unique_ptr<IPipelineState>>
        m_surfacePipelineByBase;
    std::unordered_map<const IPipelineState*, IPipelineState*> m_fullPipelineBySurface;
    void AddSurfacePipeline(const IPipelineState* base, std::unique_ptr<IPipelineState> surface)
    {
        if (!base || !surface) return;
        m_fullPipelineBySurface[surface.get()] = const_cast<IPipelineState*>(base);
        m_surfacePipelineByBase[base] = std::move(surface);
    }
public:
    // The variant of `pipeline` for vertex buffers in the surface (lean
    // static) format or the full one; itself when it has none (terrain
    // pipelines, material shader pipelines built for one format).
    IPipelineState* VertexFormatPipeline(IPipelineState* pipeline, bool surface) const
    {
        if (!pipeline) return pipeline;
        if (surface)
        {
            const auto found = m_surfacePipelineByBase.find(pipeline);
            return found != m_surfacePipelineByBase.end() ? found->second.get() : pipeline;
        }
        const auto found = m_fullPipelineBySurface.find(pipeline);
        return found != m_fullPipelineBySurface.end() ? found->second : pipeline;
    }
private:
    using MaterialShaderBuilder = std::function<std::unique_ptr<IPipelineState>(
        const Engine::Graphics::IShader*, const Engine::Graphics::IShader*,
        bool, const std::string&)>;
    std::unordered_map<const IPipelineState*, MaterialShaderBuilder> m_materialShaderBuilders;
    struct MaterialShaderBytecode
    {
        std::shared_ptr<Engine::Graphics::IShader> vertex, pixel;
        std::string error;
    };
    using MaterialShaderFuture = std::shared_future<MaterialShaderBytecode>;
    std::unordered_map<std::string, MaterialShaderFuture> m_materialShaderBytecode;
    // Bumped whenever m_materialShaderBytecode is cleared (pipeline rebuild).
    uint64_t m_materialShaderBytecodeEpoch = 0;
    // vertexFormat: Model::GpuVertexFormat (0 full, 1 terrain, 2 surface).
    MaterialShaderFuture QueueMaterialShaderBytecode(const std::string& path,
        int vertexFormat, int64_t stamp);
    Engine::Rendering::ShaderSourceCache m_materialShaderSources;
    // Guards m_materialShaderSources lookups from both recording passes (a
    // short lookup: not m_recordingMutex, which the shadow pass holds through
    // its batching). Taken after m_recordingMutex where both are held.
    std::mutex m_materialShaderSourcesMutex;
    // Guards the material shader pipeline cache (pipelines, bytecode jobs,
    // retired pipelines) while both passes record and while preparation
    // queues (prewarm) and publishes them. Taken before
    // m_materialShaderSourcesMutex.
    std::mutex m_materialShaderPipelinesMutex;
    const Engine::Rendering::ShaderSourceCache::Source& ResolveMaterialShaderSource(
        const Engine::Components::Material& material, const std::string& path);
    // Deduplicate prewarm requests per frame; source resolution survives frames.
    // Ordered by (terrain, shader, material file); the transparent comparator
    // lets each per-item lookup use string views, so only a new combination
    // allocates.
    struct PreparedMaterialShaderKey
    {
        int terrain = 0;   // the vertex format (Model::GpuVertexFormat)
        std::string_view shader, file;
    };
    struct PreparedMaterialShaderSource
    {
        int terrain = 0;
        std::string shader, file;
        PreparedMaterialShaderKey View() const { return { terrain, shader, file }; }
    };
    struct PreparedMaterialShaderLess
    {
        using is_transparent = void;
        static PreparedMaterialShaderKey View(const PreparedMaterialShaderKey& key) { return key; }
        static PreparedMaterialShaderKey View(const PreparedMaterialShaderSource& key) { return key.View(); }
        template<class A, class B> bool operator()(const A& left, const B& right) const
        {
            const auto a = View(left), b = View(right);
            if (a.terrain != b.terrain) return a.terrain < b.terrain;
            if (const int order = a.shader.compare(b.shader)) return order < 0;
            return a.file < b.file;
        }
    };
    std::set<PreparedMaterialShaderSource, PreparedMaterialShaderLess> m_preparedMaterialShaderSources;
    void PrewarmMaterialShaders(const Engine::Components::Material& material,
        int vertexFormat);
    struct MaterialShaderPipeline
    {
        std::unique_ptr<IPipelineState> pipeline;
        // The pipeline from before a source change, still drawn with while
        // the new one compiles (draws would otherwise vanish meanwhile);
        // retired once `pipeline` is built.
        std::unique_ptr<IPipelineState> previous;
        int64_t sourceStamp = 0;
        std::string error;
        MaterialShaderFuture bytecode;
        const IPipelineState* base = nullptr;
        bool overlay = false;
        std::string blendMode;
    };
    std::unordered_map<std::string, MaterialShaderPipeline> m_materialShaderPipelines;
    // Preserve pipelines referenced by earlier queued frames after source edits.
    std::vector<std::unique_ptr<IPipelineState>> m_retiredMaterialShaderPipelines;
    // Guards m_retiredMaterialShaderPipelines and m_retiredShadowTextures:
    // recording retires into them beside the update that takes them
    // (TakeRetiredGraphicsResources; todo.md "frame as a pipeline", B2a).
    std::mutex m_retiredRenderResourcesMutex;
    template<class Resource, class List> void RetireRenderResource(List& list, Resource&& resource)
    { std::lock_guard<std::mutex> lock(m_retiredRenderResourcesMutex); list.push_back(std::forward<Resource>(resource)); }
    IPipelineState* ResolveMaterialShaderPipeline(const Engine::Rendering::ShaderSourceCache::Source& source,
        IPipelineState* base, int vertexFormat, bool overlay,
        const std::string& blendMode, std::string& error);
    void PublishMaterialShaderPipelines(size_t maxPipelines = 2);
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> m_directionalShadowMap;
    uint32_t m_directionalShadowResolution = 0;
    // Rows of cascade tiles in the atlas: 2 (2x2), or 3 with the refresh
    // blend, whose two spare tiles take a refreshed cascade's new image while
    // its previous one fades out (SceneRendererShadows).
    uint32_t m_directionalShadowAtlasRows = 2;
    std::array<uint32_t, 4> m_directionalShadowCascadeTile{ 0u, 1u, 2u, 3u };
    struct DirectionalShadowRefreshBlend
    {
        bool active = false;
        uint32_t cascade = 0, previousTile = 0;
        uint64_t startFrame = 0;
        glm::vec3 clipOffset{ 0.f };
        float weight = 1.f;
    };
    std::array<DirectionalShadowRefreshBlend, 2> m_directionalShadowBlends{};
    uint64_t m_directionalShadowBlendFrame = 0;
    Engine::Rendering::TextureFootprintCache m_textureFootprintCache;
    uint64_t m_directionalShadowAllocationGeneration = 0;
    bool m_directionalShadowCacheValid = false;
    Engine::Model::GraphicsQualityValues m_directionalShadowCachedQuality;
    uint64_t m_directionalShadowFrameCounter = 0;
    uint64_t m_directionalShadowLastRenderedFrame = 0;
    uint32_t m_directionalShadowCachedResolution = 0;
    uint32_t m_directionalShadowCachedCascadeCount = 1;
    std::string m_directionalShadowCachedLightKey;
    glm::vec3 m_directionalShadowCachedCameraPosition { 0.f };
    glm::vec3 m_directionalShadowCachedDirection { 0.f, 1.f, 0.f };
    std::array<glm::mat4, 4> m_directionalShadowCachedViewProjections{
        glm::mat4(1.f), glm::mat4(1.f), glm::mat4(1.f), glm::mat4(1.f) };
    std::array<glm::vec3, 4> m_directionalShadowCachedCascadeCenters{
        glm::vec3(0.f), glm::vec3(0.f), glm::vec3(0.f), glm::vec3(0.f) };
    std::array<float, 4> m_directionalShadowCachedCascadeRadii{
        0.f, 0.f, 0.f, 0.f };
    glm::vec4 m_directionalShadowCachedCascadeSplits { 0.f };
    glm::vec4 m_directionalShadowCachedCascadeData { 0.f };
    glm::vec4 m_directionalShadowCachedCameraData { 0.f };
    std::array<uint64_t, 4> m_directionalShadowCascadeLastRenderedFrame{
        0u, 0u, 0u, 0u };
    uint32_t m_directionalShadowRefreshCursor = 0;
    // Structure revision the far shadow tile was last rendered with
    // (SceneRendererShadows): it refreshes when objects stream in or out.
    uint64_t m_directionalShadowFarStructureRevision = 0;
    // Shadow content each cached cascade was last rendered with: a signature
    // of the casters (and their instance blocks) inside its light-space
    // square (SceneRendererShadows). A stepped cascade whose casters changed
    // since (trees streamed in or out, a near/far block hand-off) refreshes,
    // instead of keeping their old shadows until the camera crosses a step.
    std::array<uint64_t, 4> m_directionalShadowCascadeContent{ 0u, 0u, 0u, 0u };
    uint32_t m_directionalShadowContentCursor = 0;
public:
    // The far cascade's caster signatures per region of a grid over its tile
    // (SceneRendererShadows): the regions whose casters changed since they
    // were drawn are redrawn alone, within a few frames.
    static constexpr uint32_t kFarShadowRegionGrid = 8u;
    using FarShadowRegionContent = std::array<uint64_t, kFarShadowRegionGrid * kFarShadowRegionGrid>;
private:
    FarShadowRegionContent m_directionalShadowFarRegionContent{};
    bool m_directionalShadowFarRegionContentValid = false;
    uint64_t m_directionalShadowFarRegionCheckFrame = 0;
    struct PortalShadowCacheEntry
    {
        uint64_t key = 0;
        const Engine::Components::Camera* ownerCamera = nullptr;
        const Engine::Components::SpatialManipulator* targetChart = nullptr;
        const Object* contentScopeRoot = nullptr;
        glm::mat4 view { 1.f };
        glm::vec3 cameraPosition { 0.f };
        uint32_t depth = 0;
        float screenArea = 0.f;
        uint64_t touchedGeneration = 0;
        std::shared_ptr<Engine::Graphics::IGraphicsTexture> atlas;
        uint32_t atlasResolution = 0;
        std::unique_ptr<IGraphicsBuffer> constantBuffer;
        void* constantMapped = nullptr;
        std::unique_ptr<IGraphicsBuffer> objectBuffer;
        void* objectMapped = nullptr;
        uint32_t bufferCapacity = 0;
        std::array<glm::mat4, 4> viewProjections{
            glm::mat4(1.f), glm::mat4(1.f), glm::mat4(1.f), glm::mat4(1.f) };
        glm::vec4 cascadeSplits { 0.f };
        glm::vec4 cascadeData { 0.f };
        glm::vec4 cameraData { 0.f };
        bool rendered = false;
        bool selected = false;
    };
    std::vector<PortalShadowCacheEntry> m_portalShadowCache;
    uint64_t m_portalShadowGeneration = 0;
    std::vector<std::shared_ptr<Engine::Graphics::IGraphicsTexture>>
        m_retiredShadowTextures;
    std::unique_ptr<IGraphicsBuffer> m_objectConstantBuffer;
    void* m_objectCBMapped = nullptr;
    std::unique_ptr<IGraphicsBuffer> m_objectDataBuffer;
    void* m_objectDataMapped = nullptr;
    Engine::Rendering::UploadRecordCache m_objectUploadCache,m_shadowUploadCache;
    std::unique_ptr<IGraphicsBuffer> m_shadowConstantBuffer;
    void* m_shadowCBMapped = nullptr;
    std::unique_ptr<IGraphicsBuffer> m_shadowObjectDataBuffer;
    void* m_shadowObjectDataMapped = nullptr;
    std::unique_ptr<IGraphicsBuffer> m_portalObjectDataBuffer;
    void* m_portalObjectDataMapped = nullptr;
    std::unique_ptr<IGraphicsBuffer> m_lightDataBuffer;
    void* m_lightDataMapped = nullptr;
    std::unique_ptr<IGraphicsBuffer> m_boneDataBuffer;
    void* m_boneDataMapped = nullptr;
    // Capacity growth can occur while prior command buffers are still in
    // flight. Game rendering moves these into fence-tagged retirement batches.
    std::unique_ptr<IGraphicsBuffer> m_emptyMorphDeltaBuffer;
    // GPU copies of camera occlusion buffers for the instance cull, one ring
    // per prepared frame slot (several views may upload in one frame), and
    // an empty one (level count 0) bound when a dispatch has none.
    struct OcclusionPyramidRing
    {
        uint64_t serial = UINT64_MAX;
        size_t used = 0;
        std::vector<std::unique_ptr<IGraphicsBuffer>> buffers;
    };
    std::vector<OcclusionPyramidRing> m_occlusionPyramidRings;
    std::unique_ptr<IGraphicsBuffer> m_occlusionPyramidEmpty;
    // Last camera occlusion buffer, reused while camera and terrain are still.
    Engine::Rendering::OcclusionBufferCache m_occlusionBufferCache;
    std::unique_ptr<IGraphicsBuffer> m_emptyMorphWeightBuffer;
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> m_brdfIntegrationLut;
    std::unique_ptr<IGraphicsBuffer> m_clusterHeaderBuffer;
    std::unique_ptr<IGraphicsBuffer> m_clusterLightIndexBuffer;
    void* m_clusterHeaderMapped = nullptr;
    void* m_clusterLightIndexMapped = nullptr;
    uint32_t m_clusterHeaderCapacity = 0;
    uint32_t m_clusterLightIndexCapacity = 0;
    std::vector<glm::uvec2> m_clusterHeaderScratch;
    std::vector<uint32_t> m_clusterLightIndexScratch;
    std::unique_ptr<IGraphicsBuffer> m_portalApertureBuffer;
    void* m_portalApertureMapped = nullptr;
    struct NativeFrameBuffers
    {
        std::unique_ptr<IGraphicsBuffer> grid, skybox, lights, bones;
        std::unique_ptr<IGraphicsBuffer> clusterHeaders, clusterIndices;
        std::unique_ptr<IGraphicsBuffer> portalAperture;
        void* gridMapped = nullptr;
        void* skyboxMapped = nullptr;
        void* lightsMapped = nullptr;
        void* bonesMapped = nullptr;
        void* clusterHeadersMapped = nullptr;
        void* clusterIndicesMapped = nullptr;
        void* portalApertureMapped = nullptr;
        uint32_t boneCapacity = 0;
        uint32_t clusterHeaderCapacity = 0;
        uint32_t clusterIndexCapacity = 0;
    };
    std::unique_ptr<Engine::Renderers::UIRenderer> m_uiRenderer;
    bool m_uiDrawnAsOverlay = false;
    Engine::Rendering::RealtimeLightingPipeline m_realtimeLightingPipeline;
    Engine::Rendering::BakedLightingPipeline m_bakedLightingPipeline;
    std::string m_lightingBakeStatus = "Lighting has not been baked.";

    void BuildGridPipeline();
    void BuildParticlePipeline();
    void RenderParticles(IGraphicsContext* context,
        const glm::mat4& viewProjection, const glm::mat4& view,
        const Object* contentScopeRoot = nullptr,
        const glm::vec4& clipPlane = glm::vec4(0.f),
        bool portalView = false);
    void BuildSkyboxPipeline();
    void BuildObjectPipeline();
    void EnsureObjectRenderCapacity(uint32_t requiredObjects);
    void EnsureSkinPaletteCapacity(uint32_t requiredMatrices);
    const Engine::Components::Texture* ResolveSkyboxTexture();
    void UpdateEnvironmentLighting(const Engine::Components::Texture* texture);
    std::shared_ptr<Engine::Rendering::EnvironmentMap> ResolveReflectionEnvironment(
        const Engine::Components::Material& material);

    struct FrameRenderItem
    {
        uint32_t objectSlot=0;
        bool previousLod=false;
        int gpuLod = -1, gpuMaximumLod = 0;
        glm::vec2 gpuLodDistances{0};
        Object* object = nullptr;
        // The object's project layer (its LOD scale and detail cost weight).
        int objectLayer = 0;
        Engine::Components::Mesh* mesh = nullptr;
        Engine::Components::Sprite* sprite = nullptr;
        Engine::Components::Material* material = nullptr;
        Engine::Components::SpatialManipulator* spatialManipulator = nullptr;
        Engine::Components::SkinnedMesh* skinnedMesh = nullptr;
        // Identity only (static item cache key): recording reads `baked`.
        const Engine::Rendering::BakedLightingData* bakedLighting = nullptr;
        // The object's BakedLightingData values, copied every frame
        // (RefreshFrameItemValues) so recording never reads the component.
        struct BakedValues
        {
            glm::vec3 irradiance{0.f}, directionalIrradiance{0.f}, lightDirection{0.f, 1.f, 0.f};
            int version = 3;
            bool valid = false;
        } baked;
        IGraphicsBuffer* spriteVertexBuffer = nullptr;
        // The sprite's tint and alpha (RefreshFrameItemValues).
        glm::vec4 spriteColor{1.f};
        const Engine::Components::Texture* spriteTexture = nullptr;
        // spriteTexture's GPU texture when the item was prepared (A5; the
        // packet holds it: m_frameTextureOwners).
        const Engine::Graphics::IGraphicsTexture* spriteGraphicsTexture = nullptr;
        // When a mesh crosses a nonlinear warp boundary, this buffer holds
        // the per-vertex mapped positions, normals and tangents.  It is a
        // renderer-owned view of the authored mesh, never the mesh itself.
        IGraphicsBuffer* warpedVertexBuffer = nullptr;
        glm::mat4 world{1.f};
        glm::mat4 authoredWorld{1.f};
        glm::vec3 boundsMinimum{0.f}, boundsMaximum{0.f};
        bool hasBounds = false;
        bool hasMorphTargets = false;
        bool hasSurfaceOffsets = false;
        bool castsShadows = true;
        // A blended material that casts shadows (Material::castsShadows on a
        // Blend material: clear glass); other blended draws (fades, sprites,
        // previews) never cast.
        bool blendedCaster = false;
        bool terrainSurface = false;
        bool terrainCell = false;
        bool completeTerrainFootprint = false;
        // Non-zero only for a portal-split chart instance. Object.hlsl clips
        // against this world-space plane without modifying the mesh buffer.
        glm::vec4 traversalClipPlane{0.f};
        glm::vec4 geometryFade{0.f, 1.f, 0.f, 0.f};
        glm::vec2 shadowCasterFade{0.f,1.f};
        // The portal endpoint whose coordinate chart owns world and the clip
        // plane. Portal views remap only instances in their near-side chart.
        const Engine::Components::SpatialManipulator* traversalChartPortal = nullptr;
        glm::vec2 spriteWorldSize{1.f};
        glm::vec4 spriteUvRect{0.f, 0.f, 1.f, 1.f};
        uint32_t skinPaletteOffset = 0;
        uint32_t skinJointCount = 0;
        int sortingLayer = 0;
        bool belongsToPreview = false;
        bool blended = false;
        // The mesh's scalar render configuration this frame (FillMeshDrawConfig,
        // refilled every frame on the cached path too); recording reads it, not
        // the live mesh.
        MeshDrawConfig meshConfig;
        // mesh->RenderState() when the item was prepared (buffers, ranges,
        // instance data and blocks, runtime LOD levels); recording reads it,
        // not the live mesh. The native packet holds it (meshStates);
        // without a packet the mesh does until its next RenderState().
        const Engine::Components::MeshRenderState* meshState = nullptr;
        // material's MaterialRenderRecord this frame (A5; HoldFrameMaterialRecord);
        // recording reads it, not the live material. Null without a material.
        const MaterialRenderRecord* materialRecord = nullptr;
        // A terrain surface's TerrainDrawRecord this frame (A6;
        // HoldFrameTerrainRecords); recording reads it, not the Terrain,
        // TerrainBatchAppearance or layer materials. Null for other items.
        const TerrainDrawRecord* terrainRecord = nullptr;
        // A camera occluder's geometry this frame (B2b; HoldFrameOccluders):
        // the occlusion build reads it, not the mesh's CPU vectors. Null for
        // items that do not occlude.
        const OccluderGeometry* occluder = nullptr;
    };

    std::vector<FrameRenderItem> m_frameRenderItems;
    // The MaterialRenderRecords this frame's items point to, each once (the
    // mesh states' stamp), and the GPU textures of sprites: held like
    // m_frameMeshStates, then by the packet (todo.md A5).
    std::vector<std::shared_ptr<const MaterialRenderRecord>> m_frameMaterialRecords;
    std::vector<std::shared_ptr<Engine::Graphics::IGraphicsTexture>> m_frameTextureOwners;
    uint64_t m_materialRecordBuilds = 0;
    // material's current record, rebuilt here when its key changed; held for
    // this frame (owner thread, frame preparation).
    // precomputedKey: the material's record key from MaterialRecordKey this frame (0: computed here).
    const MaterialRenderRecord* HoldFrameMaterialRecord(Engine::Components::Material& material,
        uint64_t precomputedKey = 0);
    // Every frame item's materialRecord and sprite texture (end of PrepareRenderFrame).
    void HoldFrameMaterialRecords();
    // Every terrain item's terrainRecord (A6): built from the object's
    // components each frame, the previous record kept when nothing changed
    // (one per mesh: an object's LOD meshes may differ in vertex format;
    // entries of meshes no longer drawn are pruned). Held like the material
    // records, then by the packet (terrainRecords).
    struct TerrainRecordSlot
    {
        std::shared_ptr<const TerrainDrawRecord> record;
        uint64_t stamp = 0;
        // The item's components as last looked up (GetComponent is a
        // dynamic_cast per component: ~1.8 us an item a frame in Midtown).
        // Reused while the object, its parent and their component lists are
        // unchanged (same counts, cached components still listed).
        struct Components
        {
            const Engine::Core::Object* object = nullptr;
            const Engine::Core::Object* parent = nullptr;
            size_t objectCount = 0, parentCount = 0;
            Engine::Core::Component* terrain = nullptr;        // Terrain on the object
            Engine::Core::Component* batch = nullptr;          // TerrainBatchAppearance on the object
            Engine::Core::Component* parentTerrain = nullptr;  // Terrain on the parent (volume chunk's cell)
            Engine::Core::Component* parentVolume = nullptr;   // VolumeTerrain on the parent
            // Their dynamic types when looked up (a listed pointer is live,
            // but could be another component reusing the address).
            const std::type_info* types[4] = {};
        } components;
    };
    std::unordered_map<const void*, TerrainRecordSlot> m_terrainRecordCache;
    std::vector<std::shared_ptr<const TerrainDrawRecord>> m_frameTerrainRecords;
    // Every camera occluder item's OccluderGeometry (B2b, end of
    // PrepareRenderFrame): one per mesh, copied again only when its geometry
    // changed; entries of meshes no longer drawn are pruned. Held like the
    // terrain records, then by the packet (occluders).
    void HoldFrameOccluders();
    struct OccluderSlot { std::shared_ptr<const OccluderGeometry> geometry; uint64_t stamp = 0; };
    std::unordered_map<const void*, OccluderSlot> m_occluderCache;
    std::vector<std::shared_ptr<const OccluderGeometry>> m_frameOccluders;
    uint64_t m_occluderStamp = 0, m_occluderBuilds = 0;
    uint64_t m_terrainRecordStamp = 0, m_terrainRecordBuilds = 0;
    void HoldFrameTerrainRecords();
    // Fills `record` from the item's components; false: not a terrain draw.
    static bool BuildTerrainDrawRecord(const FrameRenderItem& item, IGraphicsProvider* provider,
        TerrainRecordSlot::Components& components, TerrainDrawRecord& record);
    // Material::shaderError found while recording (A5): recording reports it
    // here (any thread), the next preparation sets it on the held materials
    // (and clears it on those without one). Keys are never dereferenced.
    std::mutex m_recordedShaderErrorsMutex;
    std::unordered_map<const Engine::Components::Material*, std::string> m_recordedShaderErrors;
    std::unordered_map<const Engine::Components::Material*, std::string> m_appliedShaderErrors;
    void ReportMaterialShaderError(const Engine::Components::Material* material, const std::string& error);
    // The sky resolved live (FrameSky outside a recorded pass).
    FrameConstants::Sky m_liveSky;
    FrameConstants::Sky CaptureSky();
    // The MeshRenderStates this frame's items point to, each once (a stamp on
    // the state per prepared frame): they live until the packet that takes
    // them is released (or the next preparation, without a packet), even when
    // a mesh rebuilds its state later in the same preparation.
    std::vector<std::shared_ptr<const Engine::Components::MeshRenderState>> m_frameMeshStates;
    uint64_t m_frameMeshStateStamp = 0;
    // mesh.RenderState(), held for this frame; the item's meshState.
    const Engine::Components::MeshRenderState* HoldFrameMeshState(const Engine::Components::Mesh& mesh);
    // Compact reverse map from stable render-object slots to the frame items
    // that use them. Several LOD or portal items may share a slot.
    std::vector<uint32_t> m_frameItemsByRenderSlotOffsets;
    std::vector<uint32_t> m_frameItemsByRenderSlot;
    struct StaticRenderItemCache
    {
        FrameRenderItem item;
        uint64_t worldRevision = 0;
        uint64_t meshRevision = 0;
        uint64_t geometryRevision = 0;
        bool matrixLayerEnabled = false;
        glm::mat4 matrixLayer{1.f};
        const void* instanceData = nullptr;
        uint64_t instanceRevision = 0;
        const Engine::Components::Mesh* instanceSource = nullptr;
        uint64_t sourceGeometryRevision = 0;
        // The item's render slot (m_renderObjectSlots of its key), once
        // assigned: a reused item takes it without the map lookup (C2). The
        // slot cleanup erases the entry whenever it frees one of the object's
        // slots, so a kept slot is always the map's.
        mutable uint32_t slot = UINT32_MAX;
    };
    std::unordered_map<Object*, StaticRenderItemCache> m_staticRenderItemCache;
    using RenderObjectKey=std::tuple<uintptr_t,int,uintptr_t,bool>;
    std::map<RenderObjectKey,uint32_t> m_renderObjectSlots;
    std::vector<uint32_t> m_freeRenderObjectSlots;
    uint32_t m_renderObjectSlotCount=0;
    uint64_t m_renderObjectSlotsRevision=UINT64_MAX;
    uint64_t m_renderObjectSlotsRemovalCursor=0;   // Scene::RemovalCursor at the last slot cleanup

    struct FrameComponentLookup
    {
        Object* object = nullptr;
        Engine::Components::Mesh* mesh = nullptr;
        Engine::Components::Sprite* sprite = nullptr;
        Engine::Components::Material* material = nullptr;
        Engine::Components::SpatialManipulator* spatialManipulator = nullptr;
        Engine::Components::SkinnedMesh* skinnedMesh = nullptr;
        const Engine::Rendering::BakedLightingData* bakedLighting = nullptr;
        // Resolved with the rest so per-frame item preparation avoids two
        // dynamic_cast scans per object.
        Engine::Components::Terrain* terrain = nullptr;
        const Engine::Components::TerrainBatchAppearance* terrainBatch = nullptr;
    };
    std::vector<FrameComponentLookup> m_frameComponentLookupScratch;
    struct OcclusionBufferResult
    {
        std::shared_ptr<const Engine::Rendering::OcclusionBuffer> buffer;
        bool reused = false;
        double jobMilliseconds = 0.0;
        uint64_t meshOccluders = 0;
    };
    // Rasterizes the frame's terrain (and optional mesh occluders) into a
    // software occlusion buffer for one camera view. Runs on a job.
    // items: the frame's items (their storage moves from frame preparation to
    // the native packet without reallocating, so a pointer stays valid).
    OcclusionBufferResult BuildCameraOcclusionBuffer(
        const FrameRenderItem* items, size_t itemCount, const glm::mat4& viewProjection,
        glm::vec2 projectionScale, float aspect);
    // Started at the end of frame preparation (StartPreparedCameraOcclusion)
    // or by a camera's shadow pass, adopted by its color pass when the view
    // matches exactly. Reads the frame items: joined by every color pass, by
    // frame preparation and by FenceBackgroundWork.
    struct EarlyCameraOcclusion
    {
        std::future<OcclusionBufferResult> job;
        const void* camera = nullptr;
        const FrameRenderItem* items = nullptr;
        size_t itemCount = 0;
        uint64_t serial = 0;
        uint32_t width = 0, height = 0;
        glm::mat4 viewProjection{ 1.f };
        // What restarting it with another view needs (LateLatchCamera).
        glm::mat4 projection{ 1.f };
        glm::vec2 projectionScale{ 1.f };
        float aspect = 1.f;
        // A build the late latch replaced: still reads the items, joined with
        // the slot (its result is dropped).
        std::future<OcclusionBufferResult> superseded;
    };
    // One per frame serial parity: preparation of frame N+1 starts its build
    // while the recording of frame N may still adopt or join its own
    // (todo.md "frame as a pipeline", B2a).
    EarlyCameraOcclusion m_earlyCameraOcclusionSlots[2];
    EarlyCameraOcclusion& EarlyOcclusion(uint64_t serial) { return m_earlyCameraOcclusionSlots[serial & 1u]; }
    // Held while a slot is started, adopted, restarted or joined (the camera
    // pass of frame N and the preparation of N+1 may touch the slots at once).
    std::recursive_mutex m_earlyCameraOcclusionMutex;
    void JoinEarlyCameraOcclusion(uint64_t serial);
    // Every slot (teardown, background work fence).
    void JoinAllEarlyCameraOcclusion();
    // The build, if any, that reads `items` (the immediate path's live items).
    void JoinEarlyCameraOcclusionReading(const void* items);
    // The last game camera pass that built an occlusion buffer, with a view
    // that is plainly the camera's own (no spatial charts, not 2D): frame
    // preparation starts the next frame's buffer for it as soon as the items
    // are final, ~1 ms before the shadow pass could (2026-12-06).
    struct PreparedCameraOcclusionView
    {
        const void* camera = nullptr;
        float aspect = 0.f;
        uint32_t width = 0, height = 0;
    } m_preparedCameraOcclusionView;
    // Written by the camera pass, read by the next preparation (which may run
    // beside it once the update no longer waits for the front half).
    std::mutex m_preparedCameraOcclusionViewMutex;
    void StartPreparedCameraOcclusion();
    // One per frame serial parity: preparation updates frame N+1's while the
    // recording of frame N queries its own (todo.md "frame as a pipeline",
    // B2a). Each diffs the slot bounds against its own last update.
    Engine::Rendering::RenderSpatialIndex m_renderSpatialIndexSlots[2];
    Engine::Rendering::RenderSpatialIndex& SpatialIndex(uint64_t serial) { return m_renderSpatialIndexSlots[serial & 1u]; }
    Engine::Rendering::RenderBoundsCache m_worldBoundsCache;
    // Spatial index positions follow persistent draw slots, not the compact
    // frame draw order, which changes during LOD fades and visibility changes.
    std::vector<Engine::Rendering::RenderBounds> m_spatialSlotBounds;
    std::vector<uint8_t> m_spatialSlotSeen;
    RenderCpuTimings m_lastRenderCpuTimings;
    Engine::Rendering::AutomaticInstanceCache m_automaticInstanceCache;
    std::array<Engine::Rendering::DrawBatchPreparation,2> m_drawBatchPreparation;
    Engine::Rendering::PersistentInstancePool m_persistentInstances;
    // Instance batches of camera views (recorded on the simulation thread; its
    // parallel gather looks batches up on workers) and of shadow views (the
    // shadow pass records beside it): separate, so the lookups never meet the
    // shadow pass's inserts.
    Engine::Rendering::PersistentInstanceBatches m_persistentBatches;
    Engine::Rendering::PersistentInstanceBatches m_shadowPersistentBatches;
    Engine::Rendering::InstanceTilePreparation m_instanceTilePreparation;
    // Camera/view, geometry identity, placement, domain. Never shared with shadows.
    std::map<std::array<uint64_t,4>,std::pair<int,uint64_t>> m_screenLodHistory;
    std::map<std::array<uint64_t,4>,std::pair<int,uint64_t>> m_shadowScreenLodHistory;
    std::array<uint64_t,3> m_screenLodCounts{};
    // Per instanced tile (InstanceData::lodIdentity): the range of its
    // placements' LOD scales (ScreenCoverage.h), so band skipping stays
    // conservative when scaled placements keep a band further out. Rebuilt
    // when the tile's revision changes; entries unused for a while expire.
    struct PlacementLodScaleRange
    {
        uint64_t revision = 0, serial = 0;
        float minimum = 1.f, maximum = 1.f;
    };
    std::unordered_map<uint64_t, PlacementLodScaleRange> m_placementLodScaleRanges;
    // Camera draw records kept between frames (Frame/RetainedDraws.h);
    // created by the first camera pass.
    std::shared_ptr<RetainedDrawCache> m_retainedDraws;
    // Directional light indices cover every cluster and do not depend on
    // camera pose or light color. Buffer identities separate GPU frame slots.
    std::map<std::pair<const void*,const void*>,std::array<uint32_t,5>> m_directionalClusterLayouts;
    uint64_t m_instanceViewSerial=UINT64_MAX;
    std::map<std::pair<const void*,bool>,uint32_t> m_instanceViewUses;
    struct RenderPassBuffers
    {
        std::unique_ptr<IGraphicsBuffer> constants, objects, shadowConstants, shadowObjects;
        Engine::Rendering::UploadRecordCache objectCache,shadowCache;
        void* constantsMapped=nullptr; void* objectsMapped=nullptr;
        void* shadowConstantsMapped=nullptr; void* shadowObjectsMapped=nullptr;
        uint32_t capacity=0, portalViews=0;
    };
    struct RenderPassBufferSlot
    {
        uint64_t serial=UINT64_MAX;
        size_t cursor=0;
        std::vector<std::unique_ptr<RenderPassBuffers>> passes;
    };
    // All dynamic scene uploads for one renderer frame slot share this owner.
    // The renderer only returns the slot after its completion fence retires.
    struct FrameUploadContext
    {
        uint64_t serial=UINT64_MAX;
        NativeFrameBuffers native;
        RenderPassBufferSlot renderPasses;
        uint64_t uploadedBytes=0;
        uint64_t bufferAllocations=0;
        uint64_t allocatorGrowths=0;
    };
    std::vector<std::unique_ptr<FrameUploadContext>> m_frameUploadContexts;
    FrameUploadContext* m_activeFrameUploadContext=nullptr;
    // Recording's slot (lights, clusters, grid, skybox, portal aperture in
    // the members; ActivateNativeFrameBuffers) and preparation's (bones in
    // the members; SelectNativeFrameBuffers): two frames in flight at once.
    NativeFrameBuffers* m_activeNativeFrameBuffers = nullptr;
    NativeFrameBuffers* m_preparedBoneBuffers = nullptr;
    FrameUploadContext* m_preparedFrameUploadContext = nullptr;
    RenderPassBuffers* m_activeRenderPassBuffers=nullptr;
    void SelectNativeFrameBuffers();
    void ActivateNativeFrameBuffers(FrameUploadContext& frame);
    // The bone palette a draw binds: the packet's while recording one.
    IGraphicsBuffer* RecordingBoneBuffer() const
    {
        if (const auto* constants = RecordingConstants()) return constants->boneBuffer;
        return m_boneDataBuffer.get();
    }
    void RecordFrameUploadBytes(uint64_t bytes)
    { if (m_activeFrameUploadContext) m_activeFrameUploadContext->uploadedBytes += bytes; }
    void SelectRenderPassBuffers(uint32_t requiredObjectSlots);
    struct CachedRenderMaterial
    {
        std::vector<uint8_t> data;
        std::array<const Engine::Graphics::IGraphicsTexture*,30> textures{};
        uint64_t revision=0;
        uint64_t frame=0;
        uint32_t alphaMode=0;
        bool doubleSided=false;
        // Kept across frames (SceneRendererDrawPreparation::MaterialRecordValid)
        // while these inputs, which change without a material revision, hold:
        // each texture field used (index into the material's texture fields)
        // with the Texture it held and the GPU texture that resolved to, the
        // scene ambient colour and the draw's environment seeds. A record
        // that read a reflection environment stays valid for its frame only.
        struct TextureSource { uint8_t field=0; const void* texture=nullptr; const void* graphics=nullptr; };
        std::array<TextureSource,9> sources{};
        uint8_t sourceCount=0;
        bool frameScoped=true;
        // The slots the draw filled before the material (terrain and macro
        // maps, shadow and environment textures): the record copies them, so
        // it is reused across frames only while they are the same textures.
        // (A rebuilt macro map freed the old one under a kept record: a
        // dangling texture in SetTexture, 2026-11-26.)
        std::array<const Engine::Graphics::IGraphicsTexture*,30> initial{};
        glm::vec3 ambient{0.f};
        glm::vec4 environmentSeed{0.f}, reflectionSeed{0.f};
    };
    std::unordered_map<const Engine::Components::Material*,std::unordered_map<uint32_t,CachedRenderMaterial>> m_renderMaterialCache;
    // The live-material set of the last structure change, until a packet
    // takes it (or the next immediate camera pass prunes with it).
    std::shared_ptr<const std::unordered_set<const Engine::Components::Material*>> m_pendingLiveMaterials;
    // Set by OnObjectsClearing (any time, e.g. during update); the camera
    // pass clears m_screenLodHistory and the LOD counts when it starts.
    std::atomic<bool> m_screenLodHistoryClearRequested{false};
    void PruneRenderMaterialCache(const std::unordered_set<const Engine::Components::Material*>& live)
    {
        for (auto it = m_renderMaterialCache.begin(); it != m_renderMaterialCache.end();)
            if (!live.count(it->first)) it = m_renderMaterialCache.erase(it); else ++it;
    }
    uint64_t m_materialPreparationSerial=0, m_materialCacheStructureRevision=0;
    std::unique_ptr<Engine::Graphics::IPipelineState> m_instanceCullPipeline;
    // One dispatch for many batches' culls (InstanceCullJobs.hlsl), where the
    // buffer factory SupportsComputeArenaBinding (DX12).
    std::unique_ptr<Engine::Graphics::IPipelineState> m_instanceCullJobsPipeline;
    bool m_instanceCullAttempted = false;
    // GPU grass blade generation (Shaders/GrassBlades/GrassBlades.hlsl).
    std::unique_ptr<Engine::Graphics::IPipelineState> m_grassBladePipeline;
    bool m_grassBladeAttempted = false;
    // Hardware simulation's synthetic GPU load (Shaders/GpuLoad).
    std::unique_ptr<Engine::Graphics::IPipelineState> m_gpuLoadPipeline;
    std::unique_ptr<IGraphicsBuffer> m_gpuLoadSeeds, m_gpuLoadSink;
    bool m_gpuLoadAttempted = false;
    bool m_frameLookupFull=true;
    std::unordered_set<Object*> m_frameLookupDirty;
    std::unordered_map<Object*,size_t> m_frameLookupIndices;
    std::vector<size_t> m_frameLookupFree;
    uint64_t m_frameLookupRevision = 0;
    bool m_frameLookupEditPose = false;
    std::vector<Engine::Components::SpatialManipulator*>
        m_frameSpatialManipulatorScratch;

    struct ViewRenderItem
    {
        const FrameRenderItem* source = nullptr;
        float cameraDistanceSquared = 0.f;
        float lightingDistanceSquared = 0.f;
        float worldDepth = 0.f;
        int sortingLayer = 0;
        bool blended = false;
    };
    std::vector<ViewRenderItem> m_viewRenderItemScratch;
    std::vector<ViewRenderItem> m_shadowViewRenderItemScratch;   // the shadow pass's (parallel recording)

    struct WarpedRenderMesh
    {
        std::unique_ptr<IGraphicsBuffer> vertexBuffer;
        std::vector<Engine::Model::AnimationVertex> vertices;
        glm::mat4 authoredWorld { 1.f };
        glm::vec3 mappedOrigin { 0.f };
        uint64_t meshRevision = 0;
        uint64_t warpRevision = 0;
        bool evaluated = false;
        bool affectedByWarp = false;
    };
    // Object ownership remains in m_objects; this cache only owns transient
    // GPU upload buffers. Entries are replaced when topology changes and are
    // pruned as objects leave the scene.
    std::unordered_map<const Object*, WarpedRenderMesh> m_warpedRenderMeshes;
    uint32_t m_frameLightCount = 0;
    Engine::Model::RealtimeShadowSettings m_realtimeShadowSettings;
    // Temporal anti-aliasing per camera: the previous frame's unjittered
    // view-projection (for reprojection), the jitter sequence position and
    // the viewport the history belongs to.
    struct TemporalViewState
    {
        glm::dmat4 previousViewProjection{ 1.0 };
        uint32_t frame = 0;
        uint32_t width = 0, height = 0;
        bool valid = false;
    };
    std::unordered_map<const void*, TemporalViewState> m_temporalViews;
    // Per camera: last frame's unjittered view-projection and time, for
    // motion blur (with or without TAA) and the auto focus easing step.
    struct CameraEffectsViewState
    {
        glm::dmat4 previousViewProjection{ 1.0 };
        std::chrono::steady_clock::time_point time{};
        uint32_t width = 0, height = 0;
        bool valid = false;
    };
    std::unordered_map<const void*, CameraEffectsViewState> m_cameraEffectsViews;
    // Per camera: its smoothed speed, for the speed-scaled instanced LOD
    // fade band (SceneSettings::lodTransitionSeconds).
    struct LodFadeViewState
    {
        glm::dvec3 position{0.0};
        std::chrono::steady_clock::time_point time{};
        double speed = 0.0;
        bool valid = false;
    };
    std::unordered_map<const void*, LodFadeViewState> m_lodFadeViews;
    Engine::Model::DistanceLightingSettings m_distanceLightingSettings;
    // SetDetailResolutionScale.
    float m_detailResolutionScale = 1.f;
    uint64_t m_lastObjectDataUploadBytes = 0;
    uint32_t m_lastOcclusionCulledCount = 0;
    uint32_t m_lastTerrainOcclusionCulledCount = 0;
    uint32_t m_lastOrdinaryDrawCount = 0;
    uint64_t m_lastOrdinaryTriangleCount = 0;
    uint32_t m_lastParticlePortalDrawCount = 0;
    uint32_t m_lastSkinnedObjectCount = 0;
    ShadowDebugSnapshot m_shadowDebugSnapshot;
    ShadowCpuTiming m_lastShadowCpuTiming{};
    bool m_renderFramePrepared = false;
    std::vector<Engine::Rendering::VegetationBendCapsule> m_frameGrassCapsules;
    bool m_nativeRenderPacketTaken = false;
    std::shared_ptr<NativePacketRecycler> m_nativePacketRecycler;
    // Whether this thread is recording a native command packet (Render sets
    // it for the pass). Per thread: the shadow and camera passes may record
    // on different threads (.md/parallel_recording.md).
    static thread_local bool t_recordingNativeCommands;
    bool m_diagnosticOpaqueDepthEqual = false;
    bool m_diagnosticOpaqueDepthEqualReady = true;
    PrepareTimings m_lastPrepareTimings{};
    size_t m_prefabPreparationCursor = 0;
    // No object layer had prefab work left after the last frame's pass: the
    // next pass only needs to cycle the layers' periodic re-checks, on a
    // quarter of the budget.
    bool m_prefabPreparationSettled = false;
    // Road kits (PrepareRenderFrame): the shared inputs their quick checks
    // were last run at, and whether some kit still waits (settling network,
    // rebuild budget), so an unchanged frame skips all of them.
    uint64_t m_roadKitInputs = 0;
    bool m_roadKitsWaiting = true;
    // Out-of-date road kits still to build, farthest first (the nearest at the
    // back); valid while the kits' inputs stay the same (a change rescans).
    std::vector<Engine::Components::RoadKit*> m_roadKitQueue;
    bool m_roadKitsSettling = false;   // some kit's network has not settled yet
    const Engine::Rendering::SceneViewOverlays* m_viewOverlays = nullptr;
    PerformanceHeatMap m_performanceHeat;

    // Long-range terrain alone can contribute 289 patch meshes. Truncating
    // ordinary views at 64 draws left square background holes even though the
    // chunks and their GPU buffers had been generated successfully.
    static constexpr uint32_t kInitialObjectCapacity = 512;
    static constexpr uint32_t kInitialSkinnedObjectCapacity = 64;
    static constexpr uint32_t kMaxSpatialObjects = 64;
    // The editor diagnostic expands a linked 8-point portal pair into point
    // markers, boundary bars, correspondence bars, and plane normals. Keep
    // enough transient space for every logical spatial object; it is never
    // used by runtime portal rendering.
    static constexpr uint32_t kMaxSpatialVerticesPerObject = 1024;
    // Recorded DX12/Vulkan draws consume upload-buffer contents later, when
    // the command list executes. Every portal view therefore owns immutable
    // aperture, depth-reset, and connected-scene slots for the whole frame.
    static constexpr uint32_t kMaxPortalRenderViews = 64;
    // Sky constant ring: slot 0 main sky, 1..kMaxPortalRenderViews portal
    // skies, then the volumetric cloud pass.
    static constexpr uint32_t kCloudConstantSlot = kMaxPortalRenderViews + 1u;
    static constexpr uint32_t kMaxSpatialDebugDraws =
        kMaxSpatialObjects * kMaxSpatialVerticesPerObject / 24;
    static constexpr uint32_t kInitialBoneMatrixCapacity = kInitialSkinnedObjectCapacity * 256;
    static constexpr uint32_t kMaxLights =
        Engine::Model::MaxRealtimeLights;
    static constexpr uint32_t kCBStride = 256;
    uint32_t m_objectCapacity = kInitialObjectCapacity;
    // Portal views the object constant buffers hold room for (each one a full
    // copy of the object slots) and how many the scene needs: all of
    // kMaxPortalRenderViews with portals, none without. Reserving 64 views
    // always made each buffer set ~68 MB at 4096 slots, and every growth
    // while walking the landscape cost 10-146 ms of upload-heap allocation.
    uint32_t m_objectPortalViews = kMaxPortalRenderViews;
    uint32_t m_wantedPortalViews = kMaxPortalRenderViews;
    uint32_t m_boneMatrixCapacity = kInitialBoneMatrixCapacity;
};
}
