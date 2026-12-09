#include "Core/Rendering/SceneRenderer/Frame/MaterialRenderRecord.h"
#include "Core/Rendering/SceneRenderer/Passes/SceneRendererLighting.h"
#include "Core/Rendering/SceneRenderer/Pipelines/SceneRendererMaterialShaders.h"
#include "Core/Rendering/Lighting/EnvironmentMap.h"
#include "Core/Rendering/SceneRenderer/Passes/SceneRendererParticles.h"
#include "pch.h"
#include <climits>
#include <cstring>
#include "Core/Components/Animation/SkinnedMesh.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Mesh/MeshRenderState.h"
#include "Core/Rendering/SceneRenderer/Frame/OccluderGeometry.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Components/Path/SplineGeometry.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Camera/CameraLateLatch.h"
#include "Core/Components/Path/SplineInstancePlacementProvider.h"
#include "Core/Components/Physics/SpatialManipulator.h"
#include "Core/Graphics/GraphicsCommandPacket.h"
#include "Core/Graphics/IGraphicsBuffer.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Rendering/Lighting/BakedLightingData.h"
#include "Core/Rendering/RenderJobs.h"
#include "Core/Rendering/SceneRenderer/Passes/SceneNativeRenderPacket.h"
#include "Core/Rendering/SceneRenderer/Frame/SceneRendererFramePreparation.h"
#include "Core/Rendering/RenderUtilities.h"
#include "Core/Rendering/SceneRenderer.h"
#include "Core/Rendering/SceneRenderer/Frame/SceneRendererVisibility.h"
#include "Core/Rendering/SceneRenderer/Passes/SceneRendererLighting.h"
#include "Core/Serialization/PrefabLoadProfile.h"

#include <chrono>

namespace Engine::Rendering
{
using Scene = Engine::Scene::Scene;

std::shared_ptr<const SceneRenderer::NativeRenderPacket> SceneRenderer::TakeNativeRenderPacket()
{
    // Packet recycling swaps stale item lists back without running destructors.
    static_assert(std::is_trivially_destructible_v<FrameRenderItem>);
    m_scene.AssertOwnerThread();
    if (!m_renderFramePrepared || m_nativeRenderPacketTaken)
        throw std::logic_error("Native render packet requires a prepared scene frame");
    m_nativeRenderPacketTaken = true;
    if (!m_nativePacketRecycler) m_nativePacketRecycler = std::make_shared<NativePacketRecycler>();
    std::unique_ptr<NativeRenderPacket> storage;
    {
        std::lock_guard lock(m_nativePacketRecycler->mutex);
        if (!m_nativePacketRecycler->free.empty())
        {
            storage = std::move(m_nativePacketRecycler->free.back());
            m_nativePacketRecycler->free.pop_back();
        }
    }
    if (!storage) storage = std::make_unique<NativeRenderPacket>();
    std::shared_ptr<NativeRenderPacket> packet(storage.release(),
        [recycler = m_nativePacketRecycler](NativeRenderPacket* released)
        {
            std::unique_ptr<NativeRenderPacket> owned(released);
            // Drop the buffer references now; keep the vectors' storage.
            owned->meshStates.clear();
            owned->materialRecords.clear();
            owned->textureOwners.clear();
            owned->occluders.clear();
            owned->constants.sky = {};
            owned->constants.photometry.clear();
            std::lock_guard lock(recycler->mutex);
            if (recycler->free.size() < 4) recycler->free.push_back(std::move(owned));
        });
    packet->grassCapsules = m_frameGrassCapsules;
    // The frame's items move to the packet; the recycled list (stale items,
    // trivially destructible) becomes the storage the next frame fills.
    packet->items.swap(m_frameRenderItems);
    m_frameRenderItems.clear();
    packet->renderSlotItemOffsets = m_frameItemsByRenderSlotOffsets;
    packet->renderSlotItems = m_frameItemsByRenderSlot;
    packet->renderObjectSlotCount = m_renderObjectSlotCount;
    packet->constants.settings = m_scene.settings;
    packet->constants.quality = m_scene.settings.graphicsQuality.Resolve();
    packet->constants.elapsedTime = m_scene.GetElapsedTime();
    packet->constants.mode2D = m_scene.IsMode2D();
    Engine::Rendering::RealtimeLightingPipeline::Snapshot(m_scene, packet->constants.lights);
    packet->constants.probes.Capture(m_scene);
    packet->constants.materialPreparationSerial = m_materialPreparationSerial;
    packet->constants.manipulators = m_frameSpatialManipulatorScratch;
    packet->constants.liveMaterials = std::move(m_pendingLiveMaterials);
    packet->constants.handover = CellHandover::Get();
    m_pendingLiveMaterials.reset();
    if (const auto* factory = m_graphicsProvider ? m_graphicsProvider->GetContextFactory() : nullptr)
    {
        packet->constants.frameSerial = factory->GetPreparedFrameSerial();
        packet->constants.frameSlot = factory->GetPreparedFrameSlot();
    }
    packet->constants.boneBuffer = m_boneDataBuffer.get();
    if (!packet->constants.particles)
        packet->constants.particles = std::make_shared<ParticleFrame>();
    Engine::Rendering::SceneRendererParticles::Snapshot(*this, *packet->constants.particles);
    // The cameras the applications render with: the game camera (Game,
    // Game View) and the editor's navigation camera (Scene View).
    packet->constants.cameras.clear();
    const auto captureCamera = [&](const Camera* camera)
    {
        if (!camera || !camera->Owner) return;
        for (const auto& snapshot : packet->constants.cameras)
            if (snapshot.camera == camera) return;
        packet->constants.cameras.push_back(CaptureCameraSnapshot(*camera));
    };
    captureCamera(m_scene.FindGameCamera());
    captureCamera(m_scene.editorCamera.GetComponent<Engine::Components::Camera>());
    // The items' mesh states (and through them their buffers), each once;
    // the recycled list becomes the next frame's storage.
    packet->meshStates.swap(m_frameMeshStates);
    m_frameMeshStates.clear();
    // The items' material records and sprite textures (A5), likewise.
    packet->materialRecords.swap(m_frameMaterialRecords);
    m_frameMaterialRecords.clear();
    packet->textureOwners.swap(m_frameTextureOwners);
    m_frameTextureOwners.clear();
    // The occluders' CPU geometry (B2b), likewise.
    packet->occluders.swap(m_frameOccluders);
    m_frameOccluders.clear();
    // The sky and its environment lighting, and the lights' cookie and IES
    // textures (A5): resolved here, not while recording.
    packet->constants.sky = CaptureSky();
    packet->constants.photometry.clear();
    for (const auto& light : packet->constants.lights)
        for (const std::string* path : { &light.cookieTexture, &light.iesProfileTexture })
            if (!path->empty() && std::none_of(packet->constants.photometry.begin(),
                    packet->constants.photometry.end(), [&](const auto& entry) { return entry.first == *path; }))
                packet->constants.photometry.emplace_back(*path,
                    SceneRendererLighting::ResolvePhotometryTexture(*this, *path));
    return packet;
}

bool SceneRenderer::RecordsWithoutFrontHalfWait(const NativeRenderPacket& packet) const
{
    // With the next frame prepared beside the recording (GameApplication,
    // ENGINE_PREPARE_BESIDE_RECORDING) the Midtown loop gains ~0.6 ms without
    // this wait (2026-12-06, DX12 medians 15.5/15.7 vs 16.2 ms).
    // ENGINE_FRONT_HALF_WAIT=1 keeps it (A/B).
    static const bool keepWait = [] { const char* v = std::getenv("ENGINE_FRONT_HALF_WAIT"); return v && v[0] == '1'; }();
    return !keepWait && RecordsBesidePreparation(packet);
}

bool SceneRenderer::RecordsBesidePreparation(const NativeRenderPacket& packet) const
{
    static const bool liveMeshOccluders = [] { const char* v = std::getenv("ENGINE_VISIBILITY_OCCLUSION_MESHES"); return v && v[0] == '1'; }();
    return !liveMeshOccluders && packet.constants.manipulators.empty();
}

bool SceneRenderer::LateLatchCamera(const NativeRenderPacket& packet, const Camera& camera)
{
    // ENGINE_CAMERA_LATE_LATCH=0 draws every frame with its prepared view (A/B).
    static const bool enabled = ReadEnvFlag("ENGINE_CAMERA_LATE_LATCH", true);
    static const bool log = ReadEnvFlag("ENGINE_CAMERA_LATE_LATCH_LOG", false);
    static uint64_t skipped[3] = {};
    const auto skip = [&](int reason)
    {
        if (log && ++skipped[reason] % 120 == 1)
            std::fprintf(stderr, "[CameraLateLatch] skipped: %s (%llu)\n",
                reason == 0 ? "view not the camera's own (2D, warp volumes, transform rotation)"
                : reason == 1 ? "no CameraLateLatch component" : "no look change",
                static_cast<unsigned long long>(skipped[reason]));
        return false;
    };
    if (!enabled) return false;
    if (!camera.Owner || camera.useTransformRotation ||
        packet.constants.mode2D || !packet.constants.manipulators.empty())
        return skip(0);
    const auto* latch = camera.Owner->GetComponent<Engine::Components::CameraLateLatch>();
    glm::vec3 forward(0.f), up(0.f);
    if (!latch) return skip(1);
    if (!latch->LateLatchLook(forward, up)) return skip(2);
    // The packet is not yet shared: its recording starts after this call.
    auto& constants = const_cast<FrameConstants&>(packet.constants);
    CameraSnapshot* snapshot = nullptr;
    for (auto& candidate : constants.cameras)
        if (candidate.camera == &camera) snapshot = &candidate;
    if (!snapshot || !snapshot->hasOwner) return false;
    // The eye the frame was prepared with; the look as the controller sets
    // Camera::target (a distant point along it).
    const glm::mat4 preparedView = snapshot->view;
    const glm::vec3 eye(glm::inverse(preparedView)[3]);
    const glm::mat4 view = glm::lookAtLH(eye, eye + forward * 1000.f, up);
    snapshot->view = view;
    if (snapshot->hasEmbeddedView) snapshot->embeddedView = view;
    // ENGINE_CAMERA_LATE_LATCH_LOG=1: the turn the latch added, every 60
    // latches, and why frames were not latched.
    if (log)
    {
        static uint64_t latches = 0;
        static double degrees = 0.0;
        const glm::vec3 before = glm::transpose(glm::mat3(preparedView))[2];
        degrees += glm::degrees(std::acos(std::clamp(glm::dot(glm::normalize(before), forward), -1.f, 1.f)));
        if (++latches % 60 == 0)
        {
            std::fprintf(stderr, "[CameraLateLatch] %llu latches, mean turn %.3f deg\n",
                static_cast<unsigned long long>(latches), degrees / 60.0);
            degrees = 0.0;
        }
    }
    // The early occlusion build of the prepared view would not be adopted
    // (its view differs): start it again for the latched one.
    std::lock_guard<std::recursive_mutex> earlyLock(m_earlyCameraOcclusionMutex);
    auto& early = EarlyOcclusion(packet.constants.frameSerial);
    const glm::mat4 preparedViewProjection = early.projection * preparedView;
    if (early.job.valid() && early.camera == &camera &&
        std::memcmp(&early.viewProjection, &preparedViewProjection, sizeof(glm::mat4)) == 0)
    {
        if (early.superseded.valid()) early.superseded.wait();
        early.superseded = std::move(early.job);
        early.viewProjection = early.projection * view;
        Engine::Rendering::RenderJobs::UrgentScope urgent;
        early.job = Engine::Rendering::RenderJobs::Get().Submit(
            [this, items = early.items, count = early.itemCount, viewProjection = early.viewProjection,
                projectionScale = early.projectionScale, aspect = early.aspect]()
            { return BuildCameraOcclusionBuffer(items, count, viewProjection, projectionScale, aspect); });
    }
    return true;
}

SceneRenderer::CameraSnapshot SceneRenderer::CaptureCameraSnapshot(const Camera& camera) const
{
    // Render's camera reads (SceneRendering.cpp, "establish the camera
    // chart"), done here once on the owner thread; Render uses the results.
    CameraSnapshot snapshot;
    snapshot.camera = &camera;
    snapshot.projection = camera.GetProjection();
    if (!camera.Owner) return snapshot;
    snapshot.hasOwner = true;
    const auto& transform = camera.Owner->transform;
    snapshot.authoredWorld = transform.GetWorldMatrix();
    if (transform.matrixLayer.enabled)
        snapshot.authoredWorld = transform.matrixLayer.localToLayer * snapshot.authoredWorld;
    const glm::vec3 authoredCameraPosition(snapshot.authoredWorld[3]);
    for (const auto* volume : m_frameSpatialManipulatorScratch)
        if (volume && volume->Owner && volume->Owner->IsEnabledInHierarchy() &&
            volume->enabled && volume->definesWarpVolume && volume->renderWarpInteriorOnly &&
            volume->ContainsWorldPoint(authoredCameraPosition))
        { snapshot.insideInteriorOnlyWarp = true; break; }
    snapshot.view = camera.GetViewMatrix();
    if (!m_scene.IsMode2D())
    {
        const glm::mat4 embeddedWorld = m_scene.MapSpatialMatrix(snapshot.authoredWorld,
            { Scene::SpatialQueryDomain::Camera, camera.Owner });
        const glm::vec3 eye = glm::vec3(embeddedWorld[3]);
        if (!camera.useTransformRotation)
        {
            const glm::vec3 target = m_scene.MapSpatialPoint(camera.target,
                { Scene::SpatialQueryDomain::Camera });
            snapshot.embeddedView = glm::lookAtLH(eye, target, camera.up);
        }
        else
        {
            const glm::vec3 forward = glm::normalize(glm::vec3(embeddedWorld[2]));
            const glm::vec3 up = glm::normalize(glm::vec3(embeddedWorld[1]));
            snapshot.embeddedView = glm::lookAtLH(eye, eye + forward, up);
        }
        snapshot.hasEmbeddedView = true;
    }
    else
    {
        const glm::vec3 cameraWorld = transform.GetWorldPosition();
        const glm::vec3 eye(cameraWorld.x, cameraWorld.y, -10.f);
        snapshot.view2D = glm::lookAtLH(eye, eye + glm::vec3(0.f, 0.f, 1.f),
            glm::vec3(0.f, 1.f, 0.f));
    }
    snapshot.poseEye = camera.GetWorldPose().eye;
    return snapshot;
}

void SceneRenderer::RetainNativePacketMeshBuffers(const NativeRenderPacket& packet,
    Engine::Graphics::GraphicsCommandPacket& commands) const
{
    m_scene.AssertOwnerThread();
    const auto retain = [&](const Engine::Components::MeshRenderState::Geometry& geometry)
    {
        if (!geometry.resident) return;
        if (geometry.vertexBuffer) commands.RetainBuffer(geometry.vertexBuffer);
        if (geometry.indexBuffer) commands.RetainBuffer(geometry.indexBuffer);
    };
    for (const auto& state : packet.meshStates)
    {
        retain(state->geometry);
        // A level that is the mesh itself repeats its buffers (retained twice, harmless).
        for (const auto& level : state->lods) retain(level);
    }
}

void SceneRenderer::VerifyPacketInstanceData(const NativeRenderPacket& packet) const
{
    static const bool enabled = std::getenv("ENGINE_MESH_STATE_VERIFY") != nullptr;
    if (!enabled) return;
    static std::atomic<uint64_t> packets{0}, states{0}, edited{0};
    uint64_t changed = 0;
    const auto check = [&](const Engine::Components::MeshRenderState::Geometry& geometry)
    {
        return geometry.instanceData && geometry.instanceData->revision != geometry.instanceRevision;
    };
    for (const auto& state : packet.meshStates)
    {
        bool moved = check(state->geometry);
        for (const auto& level : state->lods) moved = moved || (level.resident && check(level));
        if (moved) ++changed;
    }
    states += packet.meshStates.size();
    edited += changed;
    if (++packets % 256 == 0 || changed)
    {
        static std::atomic<int> detailed{0};
        if (!changed || detailed.fetch_add(1) < 20 || packets % 256 == 0)
            std::fprintf(stderr, "[MeshStateVerify] after recording: %llu packets, %llu states, %llu with instance data edited in place\n",
                static_cast<unsigned long long>(packets.load()), static_cast<unsigned long long>(states.load()),
                static_cast<unsigned long long>(edited.load()));
    }
}

const Engine::Components::MeshRenderState* SceneRenderer::HoldFrameMeshState(const Engine::Components::Mesh& mesh)
{
    bool fresh = false;
    const auto& state = mesh.RenderState(m_frameMeshStateStamp, fresh);
    if (fresh) m_frameMeshStates.push_back(state);
    return state.get();
}

void SceneRenderer::SelectNativeFrameBuffers()
{
    if (!m_scene.m_deferGraphicsRetirement || !m_graphicsProvider ||
        !m_graphicsProvider->GetContextFactory()) return;
    const uint32_t slotIndex = m_graphicsProvider->GetContextFactory()
        ->GetPreparedFrameSlot();
    if (m_frameUploadContexts.size() <= slotIndex)
        m_frameUploadContexts.resize(static_cast<size_t>(slotIndex) + 1u);
    if (!m_frameUploadContexts[slotIndex])
        m_frameUploadContexts[slotIndex] = std::make_unique<FrameUploadContext>();
    auto& frame = *m_frameUploadContexts[slotIndex];
    if (frame.serial != m_graphicsProvider->GetContextFactory()->GetPreparedFrameSerial())
    {
        frame.serial = m_graphicsProvider->GetContextFactory()->GetPreparedFrameSerial();
        frame.uploadedBytes = 0;
        frame.bufferAllocations = 0;
        frame.allocatorGrowths = 0;
        frame.renderPasses.cursor = 0;
        frame.renderPasses.serial = frame.serial;
    }
    // Preparation writes only the bone palette (PrepareFrameItems), into
    // its own frame slot's: the m_bone* members are the prepared slot's. The
    // other buffers are recording's (ActivateNativeFrameBuffers), so a
    // recording of the previous frame running beside this preparation keeps
    // its slot's (todo.md "frame as a pipeline", B2a).
    m_preparedFrameUploadContext = &frame;
    auto* selected = &frame.native;
    if (selected == m_preparedBoneBuffers) return;
    if (!m_preparedBoneBuffers)
    {
        m_preparedBoneBuffers = selected;
        return;
    }
    const auto exchangeBones = [&](NativeFrameBuffers& slot)
    {
        using std::swap;
        swap(m_boneDataBuffer, slot.bones);
        swap(m_boneDataMapped, slot.bonesMapped);
        swap(m_boneMatrixCapacity, slot.boneCapacity);
    };
    auto* previous = m_preparedBoneBuffers;
    exchangeBones(*previous);
    exchangeBones(*selected);
    if (previous->bones && !m_boneDataBuffer)
    {
        m_boneDataBuffer = m_graphicsProvider->GetBufferFactory()->CreateBuffer(previous->bones->GetUsage(),
            previous->bones->GetAccessMode(), previous->bones->GetSize(), nullptr,
            previous->bones->GetElementStride());
        m_boneDataMapped = m_boneDataBuffer ? m_boneDataBuffer->Map() : nullptr;
        if (!m_boneDataMapped)
            throw std::runtime_error("Failed to allocate native frame bone buffer");
        m_boneMatrixCapacity = previous->boneCapacity;
        ++frame.bufferAllocations;
    }
    m_preparedBoneBuffers = selected;
}

void SceneRenderer::ActivateNativeFrameBuffers(FrameUploadContext& frame)
{
    auto* selected = &frame.native;
    if (selected == m_activeNativeFrameBuffers) return;
    if (!m_activeNativeFrameBuffers)
    {
        m_activeNativeFrameBuffers = selected;
        return;
    }
    const auto exchange = [&](NativeFrameBuffers& slot)
    {
        using std::swap;
        swap(m_gridConstantBuffer, slot.grid);
        swap(m_gridCBMapped, slot.gridMapped);
        swap(m_skyboxConstantBuffer, slot.skybox);
        swap(m_skyboxCBMapped, slot.skyboxMapped);
        swap(m_lightDataBuffer, slot.lights);
        swap(m_lightDataMapped, slot.lightsMapped);
        swap(m_clusterHeaderBuffer, slot.clusterHeaders);
        swap(m_clusterHeaderMapped, slot.clusterHeadersMapped);
        swap(m_clusterHeaderCapacity, slot.clusterHeaderCapacity);
        swap(m_clusterLightIndexBuffer, slot.clusterIndices);
        swap(m_clusterLightIndexMapped, slot.clusterIndicesMapped);
        swap(m_clusterLightIndexCapacity, slot.clusterIndexCapacity);
        swap(m_portalApertureBuffer, slot.portalAperture);
        swap(m_portalApertureMapped, slot.portalApertureMapped);
    };
    auto* previous = m_activeNativeFrameBuffers;
    exchange(*previous);
    exchange(*selected);
    auto* factory = m_graphicsProvider->GetBufferFactory();
    const auto createLike = [&](const std::unique_ptr<IGraphicsBuffer>& source,
        std::unique_ptr<IGraphicsBuffer>& destination, void*& mapped)
    {
        if (!source || destination) return;
        destination = factory->CreateBuffer(source->GetUsage(),
            source->GetAccessMode(), source->GetSize(), nullptr,
            source->GetElementStride());
        mapped = destination ? destination->Map() : nullptr;
        if (!mapped)
            throw std::runtime_error("Failed to allocate native frame upload buffer");
        ++frame.bufferAllocations;
    };
    createLike(previous->grid, m_gridConstantBuffer, m_gridCBMapped);
    createLike(previous->skybox, m_skyboxConstantBuffer, m_skyboxCBMapped);
    createLike(previous->lights, m_lightDataBuffer, m_lightDataMapped);
    createLike(previous->portalAperture, m_portalApertureBuffer,
        m_portalApertureMapped);
    m_activeNativeFrameBuffers = selected;
}

void SceneRenderer::PrepareRenderFrame(bool publishSnapshot)
{
    // Frame items are about to change; no job may still read them (a packet's
    // items are joined with its recording: EndNativePacketRecording).
    JoinEarlyCameraOcclusionReading(m_frameRenderItems.data());
    m_scene.AssertOwnerThread();
    using PrepareClock = std::chrono::steady_clock;
    const auto prepareBegin=PrepareClock::now();
    m_lastPrepareTimings={};
    auto stageBegin=PrepareClock::now();
    Engine::Components::Texture::PublishQueued(m_graphicsProvider);
    auto stageEnd=PrepareClock::now();
    m_lastPrepareTimings.texturePublicationMs=std::chrono::duration<double,std::milli>(stageEnd-stageBegin).count();
    stageBegin=stageEnd;
    {
        std::lock_guard<std::mutex> sourcesLock(m_materialShaderSourcesMutex);
        m_materialShaderSources.Poll();
    }
    stageEnd=PrepareClock::now();
    m_lastPrepareTimings.shaderSourcePollMs=std::chrono::duration<double,std::milli>(stageEnd-stageBegin).count();
    stageBegin=stageEnd;
    PublishMaterialShaderPipelines();
    stageEnd=PrepareClock::now();
    m_lastPrepareTimings.shaderPipelinePublicationMs=std::chrono::duration<double,std::milli>(stageEnd-stageBegin).count();
    const auto afterAssetPublication=PrepareClock::now();
    const bool priorPublicationSuppressed = m_scene.m_suppressSceneSnapshotPublication;
    struct RestorePublication
    {
        bool& flag;
        bool previous;
        ~RestorePublication() { flag = previous; }
    } restorePublication{m_scene.m_suppressSceneSnapshotPublication, priorPublicationSuppressed};
    m_scene.m_suppressSceneSnapshotPublication = priorPublicationSuppressed || !publishSnapshot;
    // Commit editor edits before preparing owned draw data. Replay-only editor
    // frames publish on their simulation commit instead of scanning twice.
    m_scene.CommitPendingObjectChanges();
    const auto afterInitialCommit=PrepareClock::now();
    m_scene.m_restorePrefabPrototypes.clear();
    const auto afterPrefabInstances=PrepareClock::now();
    const auto splineGeometry=m_scene.GetComponents<SplineGeometry>();
    for (auto* geometry:splineGeometry) geometry->PrepareGeometry(m_graphicsProvider);
    const auto splineInstanceProviders=m_scene.GetComponents<SplineInstancePlacementProvider>();
    for (auto* provider:splineInstanceProviders) provider->PreparePlacements();
    m_scene.CommitPendingObjectChanges();
    const auto afterPrefabCommit=PrepareClock::now();
    m_scene.ProcessGraphicsPreparation(m_graphicsProvider);
    const auto afterGraphicsPreparation=PrepareClock::now();
    SelectNativeFrameBuffers();
    const auto afterNativeBuffers=PrepareClock::now();
    const auto elapsed=[](auto begin,auto end) { return std::chrono::duration<double,std::milli>(end-begin).count(); };
    m_lastPrepareTimings.assetPublicationMs=elapsed(prepareBegin,afterAssetPublication);
    m_lastPrepareTimings.objectCommitMs=elapsed(afterAssetPublication,afterInitialCommit)+elapsed(afterPrefabInstances,afterPrefabCommit);
    m_lastPrepareTimings.prefabInstancesMs=elapsed(afterInitialCommit,afterPrefabInstances);
    m_lastPrepareTimings.graphicsPreparationMs=elapsed(afterPrefabCommit,afterGraphicsPreparation);
    m_lastPrepareTimings.nativeBuffersMs=elapsed(afterGraphicsPreparation,afterNativeBuffers);
    const auto preparationJobs=Engine::Rendering::RenderJobs::Get().ReadStatistics();
    m_renderFramePrepared = false;
    m_nativeRenderPacketTaken = false;
    m_frameRenderItems.clear();
    // A stamp no earlier frame of any renderer used (states dedupe by it).
    {
        static std::atomic<uint64_t> stamps{0};
        m_frameMeshStates.clear();
        m_frameMeshStateStamp = stamps.fetch_add(1, std::memory_order_relaxed) + 1;
    }
    m_frameMaterialRecords.clear();
    m_frameTextureOwners.clear();
    m_frameOccluders.clear();
    // Shader errors the last recording found: set on the materials this
    // preparation holds (HoldFrameMaterialRecord).
    {
        std::lock_guard lock(m_recordedShaderErrorsMutex);
        m_appliedShaderErrors.clear();
        m_appliedShaderErrors.swap(m_recordedShaderErrors);
    }
    ++m_materialPreparationSerial;
    m_preparedMaterialShaderSources.clear();
    m_lastSkinnedObjectCount = 0;

    if (!m_graphicsProvider || !m_boneDataMapped)
        return;

    const auto transformBegin=PrepareClock::now();
    const auto structureRevision=m_scene.GetStructureRevision();
    const bool preparedTransforms=structureRevision==m_scene.m_transformPreparationRevision;
    m_scene.m_transformPreparationRevision=structureRevision;
    Engine::Components::TransformHierarchy::Statistics transforms;
    double transformGatherMs=0;
    if(preparedTransforms)
    {
        // Static leaves without components (spline points), and static
        // objects while playing, stay out of the per-frame snapshot
        // (Scene::GatherPreparedTransforms); their world matrices are read
        // lazily from their own caches.
        const auto& prepared=m_scene.GatherPreparedTransforms();
        const auto transformCaptured=PrepareClock::now();
        transformGatherMs=std::chrono::duration<double,std::milli>(transformCaptured-transformBegin).count();
        transforms=m_scene.m_transformHierarchy.Prepare(prepared);
        if(!transforms.valid) throw std::runtime_error("Cannot prepare a cyclic or duplicate transform hierarchy");
    }
    // Streaming/object commit frames retain lazy owner validation. This avoids
    // rebuilding a whole hierarchy index to evaluate a handful of new leaves.
    const auto afterTransforms=PrepareClock::now();

    if(m_frameLookupRevision!=m_scene.GetStructureRevision() || m_frameLookupEditPose!=GetViewOverlays().meshEditPose || m_frameLookupFull)
    {
        const auto describe=[&](Engine::Core::Object* object) {
            FrameComponentLookup lookup{}; lookup.object=object;
            lookup.mesh=object->GetComponent<Engine::Components::Mesh>();
            lookup.sprite=object->GetComponent<Engine::Components::Sprite>();
            lookup.material=object->GetComponent<Engine::Components::Material>();
            lookup.spatialManipulator=object->GetComponent<Engine::Components::SpatialManipulator>();
            lookup.skinnedMesh=GetViewOverlays().meshEditPose ? nullptr:object->GetComponent<Engine::Components::SkinnedMesh>();
            lookup.bakedLighting=object->GetComponent<Engine::Rendering::BakedLightingData>(); return lookup;
        };
        // Only objects that can draw (mesh, sprite) or change how others
        // draw (spatial manipulators) get an entry: the 4.4k component-less
        // spline points of the landscape's trails each cost a cache erase and
        // checks every frame for nothing (todo.md Step 0).
        static const bool skipIrrelevant=[]{ const char* v=std::getenv("ENGINE_SKIP_STATIC_LEAVES"); return !(v && v[0]=='0'); }();
        const auto relevant=[](const FrameComponentLookup& lookup) {
            return !skipIrrelevant || lookup.mesh || lookup.sprite || lookup.spatialManipulator;
        };
        if(m_frameLookupFull || m_frameLookupEditPose!=GetViewOverlays().meshEditPose)
        {
            m_staticRenderItemCache.clear();
            m_frameComponentLookupScratch.clear(); m_frameLookupIndices.clear(); m_frameLookupFree.clear();
            m_frameComponentLookupScratch.reserve(m_scene.m_objects.size());
            for(const auto& object:m_scene.m_objects)
            {
                auto lookup=describe(object.get());
                if(!relevant(lookup)) continue;
                m_frameLookupIndices[object.get()]=m_frameComponentLookupScratch.size(); m_frameComponentLookupScratch.push_back(lookup);
            }
        }
        else for(auto* owner:m_frameLookupDirty)
        {
            m_staticRenderItemCache.erase(owner);
            auto found=m_frameLookupIndices.find(owner);
            if(!m_scene.m_componentRegistry.Contains(owner))
            {
                if(found!=m_frameLookupIndices.end())
                { m_frameComponentLookupScratch[found->second]={}; m_frameLookupFree.push_back(found->second); m_frameLookupIndices.erase(found); }
                continue;
            }
            auto lookup=describe(owner);
            if(!relevant(lookup))
            {
                if(found!=m_frameLookupIndices.end())
                { m_frameComponentLookupScratch[found->second]={}; m_frameLookupFree.push_back(found->second); m_frameLookupIndices.erase(found); }
                continue;
            }
            if(found!=m_frameLookupIndices.end()) m_frameComponentLookupScratch[found->second]=lookup;
            else
            {
                size_t index=m_frameComponentLookupScratch.size();
                if(m_frameLookupFree.empty()) m_frameComponentLookupScratch.push_back(lookup);
                else { index=m_frameLookupFree.back(); m_frameLookupFree.pop_back(); m_frameComponentLookupScratch[index]=lookup; }
                m_frameLookupIndices[owner]=index;
            }
        }
        m_frameSpatialManipulatorScratch.clear();
        for(const auto& lookup:m_frameComponentLookupScratch) if(lookup.spatialManipulator) m_frameSpatialManipulatorScratch.push_back(lookup.spatialManipulator);
        m_frameLookupDirty.clear(); m_frameLookupFull=false;
        m_frameLookupRevision=m_scene.GetStructureRevision(); m_frameLookupEditPose=GetViewOverlays().meshEditPose;
    }
    if(m_materialCacheStructureRevision!=m_scene.GetStructureRevision())
    {
        auto live = std::make_shared<std::unordered_set<const Engine::Components::Material*>>();
        for(const auto& lookup:m_frameComponentLookupScratch) if(lookup.material) live->insert(lookup.material);
        m_pendingLiveMaterials = std::move(live);
        m_materialCacheStructureRevision=m_scene.GetStructureRevision();
    }
    size_t requiredBoneMatrices = 0;
    for (const auto& lookup : m_frameComponentLookupScratch)
        if (lookup.skinnedMesh)
            if (const auto* skeleton = lookup.skinnedMesh->ResolveSkeleton())
                requiredBoneMatrices += skeleton->jointNodes.size();
    if (requiredBoneMatrices > std::numeric_limits<uint32_t>::max())
        throw std::runtime_error("Bone matrix count exceeds renderer index range");
    EnsureSkinPaletteCapacity(static_cast<uint32_t>(requiredBoneMatrices));

    // Nonlinear mesh results depend on authored geometry and active warp
    // volumes, not on camera motion. A compact signature lets both editor and
    // runtime frames reuse static CPU deformation and its upload buffer.
    uint64_t warpRevision = 1469598103934665603ull;
    bool hasActiveWarpVolume = false;
    for (const FrameComponentLookup& lookup : m_frameComponentLookupScratch)
    {
        if (!lookup.object || !lookup.spatialManipulator)
            continue;
        const auto* manipulator = lookup.spatialManipulator;
        hasActiveWarpVolume = hasActiveWarpVolume ||
            (manipulator->enabled && manipulator->definesWarpVolume &&
                lookup.object->IsEnabledInHierarchy());
        HashRevision(warpRevision,
            static_cast<uint64_t>(reinterpret_cast<uintptr_t>(manipulator)));
        HashRevision(warpRevision, manipulator->GetConfigurationRevision());
        HashRevision(warpRevision,
            lookup.object->transform.GetWorldRevision());
        HashRevision(warpRevision, manipulator->enabled ? 1u : 0u);
        HashRevision(warpRevision, manipulator->definesWarpVolume ? 1u : 0u);
        HashRevision(warpRevision,
            lookup.object->IsEnabledInHierarchy() ? 1u : 0u);
    }

    std::optional<Scene::SpatialWarpSnapshot> warpSnapshot;
    m_frameRenderItems.reserve(m_scene.m_objects.size());
    if (!hasActiveWarpVolume)
    {
        if (m_scene.m_deferGraphicsRetirement)
            for (auto& [object, cached] : m_warpedRenderMeshes)
                m_scene.RetireGraphicsBuffer(std::move(cached.vertexBuffer));
        m_warpedRenderMeshes.clear();
    }
    // The authored Mesh buffer cannot be changed for rendering a nonlinear
    // volume: it may also back a collider, an editor asset, or another draw.
    // Keep a private upload buffer for each affected object instead.
    for (auto cache = m_warpedRenderMeshes.begin();
         cache != m_warpedRenderMeshes.end();)
    {
        const bool stillInScene = std::any_of(m_scene.m_objects.begin(), m_scene.m_objects.end(),
            [&](const std::unique_ptr<Engine::Core::Object>& object)
            {
                return object.get() == cache->first;
            });
        if (!stillInScene)
        {
            m_scene.RetireGraphicsBuffer(std::move(cache->second.vertexBuffer));
            cache = m_warpedRenderMeshes.erase(cache);
        }
        else
            ++cache;
    }
    Engine::Rendering::SceneRendererFramePreparation::PrepareFrameItems(*this, warpRevision, hasActiveWarpVolume, preparedTransforms, warpSnapshot);
    // Material records and sprite textures for recording (A5).
    HoldFrameMaterialRecords();
    // Camera occluders' CPU geometry (B2b), before the occlusion build starts.
    HoldFrameOccluders();
    m_lastPrepareTimings.transformsMs = transforms.totalMs + transformGatherMs;
    m_lastPrepareTimings.transformSnapshotMs = transforms.snapshotMs + transformGatherMs;
    m_lastPrepareTimings.transformComputeMs = transforms.computeMs;
    m_lastPrepareTimings.transformCommitMs = transforms.commitMs;
    m_lastPrepareTimings.transformLocalUpdated = transforms.localUpdated;
    m_lastPrepareTimings.transformWorldUpdated = transforms.worldUpdated;
    m_lastPrepareTimings.transformWorldReused = transforms.worldReused;
    m_lastPrepareTimings.transformLevels = transforms.levels;
    m_lastPrepareTimings.transformStructureFallback = preparedTransforms ? 0 : 1;
    Engine::Rendering::SceneRendererFramePreparation::PrepareSpatialBounds(*this);
    const auto completedJobs=Engine::Rendering::RenderJobs::Get().ReadStatistics();
    m_lastPrepareTimings.workerMs=double(completedJobs.workerNs-preparationJobs.workerNs)/1.e6;
    m_lastPrepareTimings.mainJobMs=double(completedJobs.callerNs-preparationJobs.callerNs)/1.e6;
    m_lastPrepareTimings.workerWaitMs=double(completedJobs.waitNs-preparationJobs.waitNs)/1.e6;
    m_lastPrepareTimings.workerQueueMs=double(completedJobs.queueNs-preparationJobs.queueNs)/1.e6;
    m_frameGrassCapsules = Engine::Rendering::CaptureVegetationBendCapsules(m_scene);
    m_renderFramePrepared = true;
    // The items are final: the game camera's occlusion buffer can start now.
    StartPreparedCameraOcclusion();
}


}
