#include "Core/Components/Terrain/TerrainEvents.h"
#include "Core/Rendering/Lod/AutoQuality.h"
#include "Core/Rendering/RenderSystem.h"
#include "Core/Rendering/SceneRenderer.h"
#include "Core/Runtime/Game.h"
#include "Core/Physics/Adapters/BulletPhysicsAdapter.h"
#include "Core/Physics/Physics.h"
#include "Core/Rendering/Diagnostics/HardwareSimulation.h"
#include "Core/Threading/JobScheduler.h"
#include "Core/Rendering/Lod/DetailBudget.h"
#include "Core/Rendering/Visibility/OcclusionBuffer.h"
#include "Game/Benchmark/GameBenchmark.h"
#include "Core/Scene/Scene.h"
#include "Core/Scene/Object.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Components/Buildings/BuildingFarMeshes.h"
#include "Core/Components/Terrain/Terrain.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Objects/TerrainObjectLayer.h"
#include "Core/Renderers/IGameRenderer.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <map>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <stdexcept>
#include <unordered_set>

namespace Engine::Game
{
namespace
{
std::string Json(const std::string& text)
{
    std::ostringstream out;
    out << '"';
    for (unsigned char c : text)
    {
        if (c == '"' || c == '\\') out << '\\' << char(c);
        else if (c < 32) out << "\\u00" << std::hex << std::setw(2)
            << std::setfill('0') << unsigned(c) << std::dec;
        else out << char(c);
    }
    return out.str() + '"';
}

std::string Timestamp()
{
    const auto now = std::chrono::system_clock::now();
    const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch()).count() % 1000;
    const auto time = std::chrono::system_clock::to_time_t(now);
    std::tm local{};
    localtime_s(&local, &time);
    std::ostringstream out;
    out << std::put_time(&local, "%Y%m%d-%H%M%S") << '-'
        << std::setw(3) << std::setfill('0') << milliseconds;
    return out.str();
}
}

namespace
{
std::string Vector3Json(const std::optional<std::array<double, 3>>& value)
{
    if (!value) return "null";
    std::ostringstream out;
    out << '[' << (*value)[0] << ',' << (*value)[1] << ',' << (*value)[2] << ']';
    return out.str();
}

// A column-major 4x4 matrix, at full precision (a view's translation is kilometres in the city).
std::string MatrixJson(const double (&values)[16])
{
    std::ostringstream out;
    out << std::setprecision(12) << '[';
    for (int i = 0; i < 16; ++i) out << (i ? "," : "") << values[i];
    out << ']';
    return out.str();
}

// A projection recorded at aspect 1, at the frame's aspect (x scale divided by width / height).
std::string ProjectionJson(const double (&values)[16], uint32_t width, uint32_t height)
{
    double scaled[16];
    std::copy_n(values, 16, scaled);
    if (width && height) scaled[0] /= double(width) / double(height);
    return MatrixJson(scaled);
}
}

GameBenchmark::GameBenchmark(const GameBenchmarkOptions& options,
    Engine::Renderers::IGameRenderer& renderer, const std::string& scene,
    uint32_t maxFps, bool clusteredLighting, double startupMs) : m_options(options)
{
    m_directory = std::filesystem::absolute(options.output) /
        (options.scene.stem().string() + "-game-" + options.backend + "-" + Timestamp());
    if (!std::filesystem::create_directories(m_directory))
        throw std::runtime_error("could not create unique capture directory: " + m_directory.string());
    m_log.open(m_directory / "frames.jsonl");
    if (!m_log) throw std::runtime_error("could not create benchmark log");
    m_log.imbue(std::locale::classic());
    m_log << std::setprecision(10)
        << "{\"type\":\"session\",\"scope\":\"standalone_game\",\"scene\":" << Json(scene)
        << ",\"project\":" << Json(options.project.string())
        << ",\"backend\":" << Json(renderer.GetBackendName())
        << ",\"device\":" << Json(renderer.GetGraphicsDeviceName())
        << ",\"requested_device\":" << Json(options.device.empty() ? "project_default" : options.device)
        << ",\"width\":" << renderer.GetWidth() << ",\"height\":" << renderer.GetHeight()
        << ",\"warmup_frames\":" << options.warmup << ",\"sample_frames\":" << options.frames
        << ",\"residency_timeout_seconds\":" << options.residencyTimeoutSeconds
        << ",\"synthetic_forward_frames\":" << options.driveForwardFrames
        << ",\"synthetic_look_yaw_pixels\":" << options.lookYawPixels
        << ",\"camera_position_override\":" << Vector3Json(options.cameraPosition)
        << ",\"camera_target_override\":" << Vector3Json(options.cameraTarget)
        << ",\"viewpoint\":" << Json(options.viewpoint)
        << ",\"route\":" << Json(options.route)
        << ",\"route_speed\":" << options.routeSpeed
        << ",\"route_look_ahead\":" << options.routeLookAhead
        << ",\"game_max_fps\":" << maxFps << ",\"startup_to_scene_start_ms\":" << startupMs
        << ",\"clustered_lighting_setting\":" << (clusteredLighting ? "true" : "false")
        << ",\"render_scale\":" << renderer.GetRenderScale()
        << ",\"render_width\":" << renderer.GetRenderWidth()
        << ",\"render_height\":" << renderer.GetRenderHeight()
        << ",\"dynamic_render_scale\":" << (renderer.IsDynamicRenderScaleEnabled() ? "true" : "false")
        << ",\"temporal_upscaling\":" << (renderer.IsTemporalUpscalingEnabled() ? "true" : "false")
#ifdef ENGINE_BUILD_CONFIGURATION
        << ",\"build_configuration\":" << Json(ENGINE_BUILD_CONFIGURATION)
#endif
#ifdef NDEBUG
        << ",\"assertions_enabled\":false"
#else
        << ",\"assertions_enabled\":true"
#endif
#ifdef ENGINE_SHADER_UNOPTIMIZED_DEBUG
        << ",\"d3d_shader_optimization\":\"disabled\""
#else
        << ",\"d3d_shader_optimization\":\"level3\""
#endif
        << ",\"d3d_shader_debug_info\":true"
        << ",\"triangle_count_scope\":\"cpu_submitted_including_indirect_candidates\"}\n";
    m_log.flush();
    if (!m_log) throw std::runtime_error("failed to write benchmark session");
}

GameBenchmarkSceneSample GameBenchmark::CollectScene(Engine::Scene::Scene& scene)
{
    GameBenchmarkSceneSample result;
    {
        using Events = Engine::Components::TerrainEvents;
        result.terrainChunkLevelChanges = Events::chunkLevelChanges.exchange(0);
        result.terrainChunkSeamChanges = Events::chunkSeamChanges.exchange(0);
        result.terrainStepSwaps = Events::volumeStepSwaps.exchange(0);
        result.terrainChunkFadeReversals = Events::chunkFadeReversals.exchange(0);
        result.terrainFarSwaps = Events::farSwaps.exchange(0);
        result.terrainFarNodes = Events::farNodesShown.exchange(0);
        result.terrainCellHandovers = Events::cellHandovers.exchange(0);
        result.transitions = Events::TakeTransitions();
    }
    result.render = Engine::Rendering::RenderSystem::For(scene).GetLastRenderCpuTimings();
    result.shadow = Engine::Rendering::RenderSystem::For(scene).GetLastShadowCpuTiming();
    result.preparation = Engine::Rendering::RenderSystem::For(scene).GetLastPrepareTimings();
    result.sceneGeneration = scene.CaptureSceneGeneration();
    const auto* camera = scene.FindGameCamera();
    result.camera = camera && camera->Owner;
    if (result.camera)
    {
        const auto position = camera->Owner->transform.GetWorldPositionD();
        result.cameraPosition[0] = position.x;
        result.cameraPosition[1] = position.y;
        result.cameraPosition[2] = position.z;
        const glm::vec3 forward = glm::normalize(glm::vec3(glm::inverse(camera->GetViewMatrix())[2]));
        for (int axis = 0; axis < 3; ++axis) result.cameraForward[axis] = forward[axis];
        // At aspect 1: the frame's aspect is applied where the sample is written (it scales x only).
        const glm::dmat4 view = camera->GetViewMatrixD(), projection = camera->GetProjectionMatrixD(1.0);
        for (int i = 0; i < 16; ++i)
        {
            result.cameraView[i] = view[i / 4][i % 4];
            result.cameraProjection[i] = projection[i / 4][i % 4];
        }
    }
    if (!result.camera) result.render = {};
    result.objects = scene.GetObjects().size();
    const auto updateTimings = scene.GetGame()
        ? scene.GetGame()->GetLastUpdateTimings() : Engine::Runtime::Game::UpdateTimings{};
    result.updateObjectsMs = updateTimings.objectsMs;
    result.updatePhysicsMs = updateTimings.physicsMs;
    result.updatePostPhysicsMs = updateTimings.postPhysicsMs;
    // Bullet's own split of the physics stage (setup: body sync, simulation, post).
    if (auto* bullet = dynamic_cast<Engine::Physics::BulletPhysicsAdapter*>(&scene.GetPhysics().GetAdapter()))
    {
        bullet->SetProfilingEnabled(true);
        const auto steps = bullet->GetLastStepTimings();
        result.physicsSetupMs = steps.setupMs; result.physicsSimulationMs = steps.simulationMs; result.physicsPostMs = steps.postMs;
    }
    result.counters = scene.GetCounters().Get();
    result.meshes = scene.GetComponents<Engine::Components::Mesh>().size();
    result.terrains = scene.GetComponents<Engine::Components::Terrain>().size();
    // ENGINE_PLACEMENT_DUMP=<n>: on the n-th sample, print placements per
    // object layer name (diagnostic; which layer holds the resident placements).
    static const int placementDumpAt = [] {
        const char* value = std::getenv("ENGINE_PLACEMENT_DUMP");
        return value ? std::atoi(value) : 0;
    }();
    static int placementDumpCalls = 0;
    const bool dumpPlacements = placementDumpAt > 0 && ++placementDumpCalls == placementDumpAt;
    std::map<std::string, std::pair<size_t, size_t>> placementsByLayer;
    for (auto* layer : scene.GetComponents<Engine::Components::TerrainObjectLayer>())
    {
        result.placements += layer->placements.size();
        result.pendingPrefabLayers += layer->IsPrefabPreparationPending() ? 1 : 0;
        if (dumpPlacements)
        {
            auto& entry = placementsByLayer[layer->layerName];
            entry.first += layer->placements.size();
            ++entry.second;
        }
    }
    if (dumpPlacements)
        for (const auto& [name, entry] : placementsByLayer)
            std::printf("[PlacementDump] %-40s %10zu placements in %zu layers\n",
                name.c_str(), entry.first, entry.second);
    if (dumpPlacements)
    {
        // Scene objects by name with digits removed (which kinds there are).
        std::map<std::string, std::pair<size_t, size_t>> objectsByKind;
        for (const auto& object : scene.GetObjects())
        {
            if (!object) continue;
            std::string kind;
            for (char c : object->name) if (!std::isdigit(static_cast<unsigned char>(c))) kind += c;
            auto& entry = objectsByKind[kind];
            ++entry.first;
            entry.second += object->enabled ? 1 : 0;
        }
        for (const auto& [kind, entry] : objectsByKind)
            if (entry.first >= 10)
                std::printf("[ObjectDump] %-50s %7zu objects, %7zu enabled\n", kind.c_str(), entry.first, entry.second);
    }
    std::unordered_set<const Engine::Components::Mesh*> sources;
    for (auto* mesh : scene.GetComponents<Engine::Components::Mesh>())
        if (const auto* source = mesh->GetInstanceSource(); source && sources.insert(source).second)
        {
            result.sharedPrefabVertices += source->GetVertexCount();
            result.sharedPrefabIndices += source->GetIndexCount();
            result.sharedPrefabGeometryBytes += uint64_t(source->GetVertexCount()) * source->GetVertexStride()
                + uint64_t(source->GetIndexCount()) * sizeof(uint32_t);
        }
    for (auto* manager : scene.GetComponents<Engine::Components::TerrainManager>())
    {
        result.storedCells += manager->GetCellCount() + manager->GetStreamedPrefabCellCount();
        result.loadedCells += manager->GetLoadedCellCount() + manager->GetLoadedPrefabCellCount();
        result.loadedPrefabCells += manager->GetLoadedPrefabCellCount();
        result.pooledPrefabCells += manager->GetPooledPrefabCellCount();
        result.preparingCells += manager->GetPreparingCellCount();
        const auto farObjects = manager->GetFarObjectStatus();
        result.farObjectCells += farObjects.computedCells;
        result.farObjectQueuedCells += farObjects.queuedCells + farObjects.pendingCells;
        result.farObjectBlocks += farObjects.blocks;
        result.farObjectPreparingBlocks += farObjects.preparingBlocks;
        result.farObjectsSettled = result.farObjectsSettled && farObjects.settled;
        if (result.terrainReady && !manager->IsReadyForPlay())
            result.terrainReady = false, result.terrainNotReady = manager->NotReadyReason();
        if (manager == scene.GetComponents<Engine::Components::TerrainManager>().front())
        {
            const auto& t = manager->GetLastStreamingTiming();
            result.streamTotalMs = t.totalMs; result.streamUnloadMs = t.unloadMs;
            result.streamScheduleMs = t.loadOrScheduleMs; result.streamLodMs = t.lodMs;
            result.streamCommitMs = t.commitMs; result.streamCommitSceneMs = t.commitSceneMs;
            result.streamCommitGraphicsMs = t.commitGraphicsMs;
            result.streamCommitPhysicsMs = t.commitPhysicsMs;
            result.streamColliderMs = t.colliderActivationMs;
            result.streamBatchMs = t.batchRefreshMs; result.streamTrimMs = t.memoryTrimMs;
            result.streamFarObjectsMs = t.farObjectsMs;
            result.streamCommitTerrainMs = t.commitTerrainMs;
            result.streamCommitLayersMs = t.commitLayersMs;
            result.streamCommitRestoreMs = t.commitRestoreMs;
        }
    }
    // Buildings' far meshes still loading or baking count as unsettled far objects.
    for (auto* farMeshes : scene.GetComponents<Engine::Components::BuildingFarMeshes>())
        if (farMeshes && farMeshes->enabled)
        {
            result.farObjectQueuedCells += farMeshes->GetStatistics().pending;
            result.farObjectsSettled = result.farObjectsSettled && farMeshes->GetStatistics().pending == 0;
        }
    return result;
}

// A flicker the user flagged (flag button or F8) on this measured frame.
// Analysis scripts read frame records only ("type":"frame"); this marks
// where to look: the flicker came shortly before the press.
void GameBenchmark::Flag(uint64_t frame)
{
    m_log << "{\"type\":\"flag\",\"frame\":" << frame << "}\n";
    m_log.flush();
    std::cout << "[flag] flicker flagged at measured frame " << frame << std::endl;
}

// A benchmark tour stop begins on this measured frame (frame records carry
// its index as tour_stop; this names it).
void GameBenchmark::TourStop(uint64_t frame, int index, const std::string& name)
{
    std::string escaped;
    for (const char c : name) { if (c == '"' || c == '\\') escaped += '\\'; escaped += c; }
    m_log << "{\"type\":\"tour_stop\",\"frame\":" << frame << ",\"index\":" << index
          << ",\"name\":\"" << escaped << "\"}\n";
    m_log.flush();
}

void GameBenchmark::Record(uint64_t frame, const GameBenchmarkFrameSample& s)
{
    const auto& r = s.scene.render;
    const auto& p = s.scene.preparation;
    m_intervals.push_back(s.intervalMs);
    m_cameraSeen |= s.scene.camera;
    if (s.scene.camera)
    {
        if (!m_cameraOriginSet)
        {
            std::copy_n(s.scene.cameraPosition, 3, m_cameraOrigin);
            m_cameraOriginSet = true;
        }
        double squared = 0.0;
        for (size_t axis = 0; axis < 3; ++axis)
        {
            const double delta = s.scene.cameraPosition[axis] - m_cameraOrigin[axis];
            squared += delta * delta;
        }
        m_maxCameraDisplacement = std::max(m_maxCameraDisplacement, std::sqrt(squared));
    }
    m_peakDraws = std::max(m_peakDraws, r.physicalDraws);
    m_peakTriangles = std::max(m_peakTriangles, r.submittedTriangles);
    m_peakTerrains = std::max(m_peakTerrains, s.scene.terrains);
    m_peakLoadedCells = std::max(m_peakLoadedCells, s.scene.loadedCells);
    const bool validFrame = s.scene.camera && r.physicalDraws && r.submittedTriangles &&
        s.width == m_options.width && s.height == m_options.height &&
        (!m_options.requireTerrain || s.scene.terrains) &&
        (!m_options.requireStreamedCells || s.scene.loadedCells);
    m_validFrameSeen |= validFrame;
    m_validFrameCount += validFrame ? 1 : 0;
    m_log << "{\"type\":\"frame\",\"frame\":" << frame
        << ",\"valid_frame\":" << (validFrame ? "true" : "false")
        << ",\"width\":" << s.width << ",\"height\":" << s.height
        << ",\"render_scale\":" << s.renderScale
        << ",\"frame_interval_ms\":" << s.intervalMs
        << ",\"render_mode\":" << s.renderMode
        << ",\"tour_stop\":" << s.tourStop
        << ",\"simulation_update_ms\":" << s.updateMs
        << ",\"scene_prepare_ms\":" << s.prepareMs
        << ",\"prepare_assets_ms\":" << p.assetPublicationMs
        << ",\"prepare_commit_ms\":" << p.objectCommitMs
        << ",\"prepare_content_geometry_ms\":" << p.contentGeometryMs
        << ",\"prepare_building_interiors_ms\":" << p.buildingInteriorsMs
        << ",\"prepare_far_buildings_ms\":" << p.farBuildingsMs
        << ",\"prepare_road_kits_ms\":" << p.roadKitsMs
        << ",\"prepare_scene_commit_ms\":" << p.sceneCommitMs
        << ",\"prepare_prefabs_ms\":" << p.prefabInstancesMs
        << ",\"prepare_prefab_signature_ms\":" << p.prefabSignatureMs
        << ",\"prepare_prefab_source_probe_ms\":" << p.prefabSourceProbeMs
        << ",\"prepare_prefab_placement_assets_ms\":" << p.prefabPlacementAssetsMs
        << ",\"prepare_prefab_lod_profiles_ms\":" << p.prefabLodProfilesMs
        << ",\"prepare_prefab_source_set_ms\":" << p.prefabSourceSetMs
        << ",\"prepare_prefab_validation_ms\":" << p.prefabValidationMs
        << ",\"prepare_prefab_source_lookup_ms\":" << p.prefabSourceLookupMs
        << ",\"prepare_prefab_build_ms\":" << p.prefabBuildMs
        << ",\"prepare_prefab_max_layer_ms\":" << p.prefabMaxLayerMs
        << ",\"prepare_prefab_layers\":" << p.prefabLayers
        << ",\"prepare_prefab_layers_visited\":" << p.prefabLayersVisited
        << ",\"prepare_graphics_ms\":" << p.graphicsPreparationMs
        << ",\"prepare_transforms_ms\":" << p.transformsMs
        << ",\"prepare_items_ms\":" << p.itemsMs
        << ",\"prepare_item_validation_ms\":" << p.itemValidationMs
        << ",\"prepare_item_textures_ms\":" << p.itemTexturesMs
        << ",\"prepare_item_shaders_ms\":" << p.itemShadersMs
        << ",\"prepare_item_mesh_state_ms\":" << p.itemMeshStateMs
        << ",\"prepare_item_lod_ms\":" << p.itemLodMs
        << ",\"prepare_item_bounds_ms\":" << p.itemBoundsMs
        << ",\"prepare_item_loop_ms\":" << p.itemLoopMs
        << ",\"prepare_item_refresh_ms\":" << p.itemRefreshMs
        << ",\"prepare_item_slot_cleanup_ms\":" << p.itemSlotCleanupMs
        << ",\"prepare_item_slot_assign_ms\":" << p.itemSlotAssignMs
        << ",\"prepare_item_serial_tests\":" << p.itemSerialTests
        << ",\"prepare_transform_structure_fallback\":" << p.transformStructureFallback
        << ",\"prepare_material_validation_ms\":" << p.itemValidationMs
        << ",\"prepare_material_textures_ms\":" << p.itemTexturesMs
        << ",\"prepare_material_shaders_ms\":" << p.itemShadersMs
        << ",\"prepare_spatial_ms\":" << p.spatialMs
        << ",\"prepare_instances_reused\":" << p.instancedRenderItemsReused
        << ",\"prepare_instances_updated\":" << p.instancedRenderItemsUpdated
        << ",\"prepare_static_items_reused\":" << p.staticRenderItemsReused
        << ",\"prepare_static_items_updated\":" << p.staticRenderItemsUpdated
        << ",\"prepare_disabled_items_skipped\":" << p.disabledRenderItemsSkipped
        << ",\"prefab_layers_pending\":" << s.scene.pendingPrefabLayers
        << ",\"shared_instance_vertices\":" << s.scene.sharedPrefabVertices
        << ",\"shared_instance_indices\":" << s.scene.sharedPrefabIndices
        << ",\"shared_instance_geometry_bytes\":" << s.scene.sharedPrefabGeometryBytes
        << ",\"command_record_ms\":" << s.recordMs
        << ",\"packet_prepare_ms\":" << s.packetPrepareMs
        << ",\"shadow_record_ms\":" << s.shadowRecordMs
        << ",\"camera_record_ms\":" << s.cameraRecordMs
        << ",\"resource_retain_ms\":" << s.resourceRetainMs
        << ",\"update_handoff_wait_ms\":" << s.updateWaitMs
        << ",\"prepare_handoff_wait_ms\":" << s.prepareWaitMs
        << ",\"pipeline_front_wait_ms\":" << s.pipelineFrontWaitMs
        << ",\"pipeline_fence_wait_ms\":" << s.pipelineFenceWaitMs
        << ",\"pipeline_harvest_wait_ms\":" << s.pipelineHarvestWaitMs
        << ",\"recording_slot_wait_ms\":" << s.recordingSlotWaitMs
        << ",\"render_submit_wait_ms\":" << s.renderSubmitWaitMs
        << ",\"recording_wall_ms\":" << s.recordingWallMs
        << ",\"scene_replay_ms\":" << s.replayMs
        << ",\"end_frame_ms\":" << s.endFrameMs
        << ",\"render_thread_ms\":" << s.renderThreadMs
        << ",\"frame_latency_ms\":" << s.latencyMs
        << ",\"metrics_collection_ms\":" << s.metricsCollectionMs
        << ",\"residency_wait_ms\":" << s.residencyWaitMs
        << ",\"detail_scale\":" << Engine::Rendering::DetailBudget::Get().GlobalScale()
        << ",\"detail_applied_scale\":" << Engine::Rendering::DetailBudget::Get().AppliedScale()
        << ",\"detail_geometry_ms\":" << Engine::Rendering::DetailBudget::Get().LastGeometryMs()
        << ",\"detail_cpu_render_ms\":" << Engine::Rendering::DetailBudget::Get().LastCpuRenderMs()
        << ",\"detail_model_active\":" << (Engine::Rendering::DetailBudget::Get().GetModelStatus().active ? "true" : "false")
        << ",\"detail_cost_budget\":" << Engine::Rendering::DetailBudget::Get().GetModelStatus().costBudget
        << ",\"detail_predicted_cost\":" << Engine::Rendering::DetailBudget::Get().GetModelStatus().predictedCost
        << ",\"detail_target_scale\":" << Engine::Rendering::DetailBudget::Get().GetModelStatus().targetScale
        << ",\"detail_placements\":" << Engine::Rendering::DetailBudget::Get().GetModelStatus().placements
        << ",\"detail_occluded\":" << Engine::Rendering::DetailBudget::Get().GetModelStatus().occludedFraction
        << ",\"occlusion_occluders\":" << Engine::Rendering::OcclusionBuffer::LastFrameStatistics().occluders
        << ",\"occlusion_triangles\":" << Engine::Rendering::OcclusionBuffer::LastFrameStatistics().triangles
        << ",\"occlusion_rasterized\":" << Engine::Rendering::OcclusionBuffer::LastFrameStatistics().rasterizedTriangles
        << ",\"occlusion_build_ms\":" << Engine::Rendering::OcclusionBuffer::LastFrameStatistics().buildMilliseconds
        << ",\"occlusion_wait_ms\":" << Engine::Rendering::OcclusionBuffer::LastFrameStatistics().waitMilliseconds
        << ",\"occlusion_mesh_occluders\":" << Engine::Rendering::OcclusionBuffer::LastFrameStatistics().meshOccluders
        << ",\"occlusion_skipped\":" << Engine::Rendering::OcclusionBuffer::LastFrameStatistics().skippedOccluders
        << ",\"occlusion_reused\":" << (Engine::Rendering::OcclusionBuffer::LastFrameStatistics().reused ? "true" : "false")
        << ",\"video_profile\":" << Json(Engine::Rendering::HardwareSimulation::Get().ProfileName())
        << ",\"cpu_workers\":" << Engine::Threading::JobScheduler::Get().WorkerCount()
        << ",\"sim_cpu_load_ms\":" << Engine::Rendering::HardwareSimulation::Get().CpuLoadMs()
        << ",\"sim_gpu_load_ms\":" << Engine::Rendering::HardwareSimulation::Get().GpuLoadMs()
        << ",\"sim_gpu_load_measured_ms\":" << Engine::Rendering::HardwareSimulation::Get().LastGpuLoadMs()
        << ",\"sim_gpu_load_iterations\":" << Engine::Rendering::HardwareSimulation::Get().GpuIterations()
        << ",\"auto_quality_active\":" << (Engine::Rendering::AutoQuality::Get().GetStatus().active ? "true" : "false")
        << ",\"auto_quality_target_ms\":" << Engine::Rendering::AutoQuality::Get().GetStatus().targetMs
        << ",\"auto_quality_frame_ms\":" << Engine::Rendering::AutoQuality::Get().GetStatus().frameMs
        << ",\"auto_quality_vegetation\":" << Engine::Rendering::AutoQuality::Get().GetStatus().values.vegetation
        << ",\"auto_quality_view_distance\":" << Engine::Rendering::AutoQuality::Get().GetStatus().values.viewDistance
        << ",\"auto_quality_texture\":" << Engine::Rendering::AutoQuality::Get().GetStatus().values.texture
        << ",\"auto_quality_material\":" << Engine::Rendering::AutoQuality::Get().GetStatus().values.material
        << ",\"auto_quality_shadows\":" << Engine::Rendering::AutoQuality::Get().GetStatus().values.shadows
        << ",\"detail_geometry_budget_ms\":" << Engine::Rendering::DetailBudget::Get().GetSettings().geometryBudgetMs
        << ",\"occlusion_tested\":" << Engine::Rendering::OcclusionBuffer::LastFrameStatistics().tested
        << ",\"occlusion_hidden\":" << Engine::Rendering::OcclusionBuffer::LastFrameStatistics().hidden
        << ",\"texture_budget_mib\":" << Engine::Rendering::DetailBudget::Get().GetTextureBudgetStatus().budgetBytes / 1048576
        << ",\"texture_resident_mib\":" << Engine::Rendering::DetailBudget::Get().GetTextureBudgetStatus().textureBytes / 1048576
        << ",\"texture_evictions_total\":" << Engine::Components::Texture::GetStreamingSnapshot().evictions
        << ",\"texture_stream_upload_mib_total\":" << Engine::Components::Texture::GetStreamingSnapshot().uploadBytes / 1048576
        << ",\"vram_usage_mib\":" << Engine::Rendering::DetailBudget::Get().GetTextureBudgetStatus().vramUsageBytes / 1048576
        << ",\"gpu_timing_valid\":" << (s.gpu.gpuTimingsValid ? "true" : "false")
        << ",\"gpu_sample_id\":" << s.gpu.gpuSampleId
        << ",\"gpu_frame_ms\":";
    if (s.gpu.gpuTimingsValid && s.gpu.gpuFrameMilliseconds > 0.0) m_log << s.gpu.gpuFrameMilliseconds; else m_log << "null";
    m_log << ",\"gpu_opaque_ms\":";
    if (s.gpu.gpuTimingsValid) m_log << s.gpu.OpaqueMilliseconds(); else m_log << "null";
    {
        // Stage busy and idle time (todo.md B3): each stage's own work in this
        // frame and the rest of the frame interval; the limiting stage is the
        // busiest. Simulation: its work items without the waits for the
        // recording and for a recording slot. Recording: its wall time
        // (pipelined) or command_record_ms. GPU only with valid timings.
        const double simulation = std::max(0.0, s.updateWorkMs + s.prepareWorkMs - s.pipelineFrontWaitMs -
            s.pipelineFenceWaitMs - s.pipelineHarvestWaitMs - s.recordingSlotWaitMs);
        const double recording = s.recordingWallMs > 0.0 ? s.recordingWallMs : s.recordMs;
        const double gpu = s.gpu.gpuTimingsValid ? s.gpu.gpuFrameMilliseconds : 0.0;
        const std::pair<const char*, double> stages[] = {
            {"simulation", simulation}, {"recording", recording}, {"render", s.renderThreadMs}, {"gpu", gpu}};
        const auto* limiting = &stages[0];
        for (const auto& stage : stages)
        {
            m_log << ",\"stage_" << stage.first << "_busy_ms\":" << stage.second
                << ",\"stage_" << stage.first << "_idle_ms\":" << std::max(0.0, s.intervalMs - stage.second);
            if (stage.second > limiting->second) limiting = &stage;
        }
        m_log << ",\"limiting_stage\":\"" << limiting->first << "\"";
    }
    const auto gpuStage = [&](const char* name, Engine::Graphics::GpuTimingStage stage)
    {
        m_log << ",\"gpu_" << name << "_ms\":";
        if (s.gpu.gpuTimingsValid) m_log << s.gpu.gpuMilliseconds[static_cast<size_t>(stage)];
        else m_log << "null";
    };
    gpuStage("shadow", Engine::Graphics::GpuTimingStage::Shadow);
    gpuStage("terrain", Engine::Graphics::GpuTimingStage::Terrain);
    gpuStage("grass", Engine::Graphics::GpuTimingStage::Grass);
    gpuStage("transparent", Engine::Graphics::GpuTimingStage::Transparent);
    gpuStage("sky", Engine::Graphics::GpuTimingStage::Sky);
    gpuStage("clouds", Engine::Graphics::GpuTimingStage::Clouds);
    gpuStage("ambient_occlusion", Engine::Graphics::GpuTimingStage::AmbientOcclusion);
    gpuStage("instance_cull", Engine::Graphics::GpuTimingStage::InstanceCull);
    gpuStage("prepass_visibility", Engine::Graphics::GpuTimingStage::PrepassVisibility);
    s.gpu.WriteOpaqueJson(m_log);
    m_log << ",\"scene_objects_loaded\":" << s.scene.objects
        << ",\"scene_generation\":" << s.scene.sceneGeneration
        << ",\"mesh_components\":" << s.scene.meshes
        << ",\"terrain_components\":" << s.scene.terrains
        << ",\"authored_foliage_placements\":" << s.scene.placements
        << ",\"update_objects_ms\":" << s.scene.updateObjectsMs
        << ",\"update_physics_ms\":" << s.scene.updatePhysicsMs
        << ",\"update_post_physics_ms\":" << s.scene.updatePostPhysicsMs
        << ",\"physics_setup_ms\":" << s.scene.physicsSetupMs
        << ",\"physics_simulation_ms\":" << s.scene.physicsSimulationMs
        << ",\"physics_post_ms\":" << s.scene.physicsPostMs;
    Engine::Scene::WriteCountersJson(m_log, s.scene.counters);
    m_log << ",\"stream_total_ms\":" << s.scene.streamTotalMs
        << ",\"stream_unload_ms\":" << s.scene.streamUnloadMs
        << ",\"stream_schedule_ms\":" << s.scene.streamScheduleMs
        << ",\"stream_lod_ms\":" << s.scene.streamLodMs
        << ",\"stream_commit_ms\":" << s.scene.streamCommitMs
        << ",\"stream_commit_scene_ms\":" << s.scene.streamCommitSceneMs
        << ",\"stream_commit_graphics_ms\":" << s.scene.streamCommitGraphicsMs
        << ",\"stream_commit_physics_ms\":" << s.scene.streamCommitPhysicsMs
        << ",\"stream_collider_ms\":" << s.scene.streamColliderMs
        << ",\"stream_batch_ms\":" << s.scene.streamBatchMs
        << ",\"stream_trim_ms\":" << s.scene.streamTrimMs
        << ",\"stream_far_objects_ms\":" << s.scene.streamFarObjectsMs
        << ",\"stream_commit_terrain_ms\":" << s.scene.streamCommitTerrainMs
        << ",\"stream_commit_layers_ms\":" << s.scene.streamCommitLayersMs
        << ",\"stream_commit_restore_ms\":" << s.scene.streamCommitRestoreMs
        << ",\"terrain_cells_stored\":" << s.scene.storedCells
        << ",\"terrain_cells_loaded\":" << s.scene.loadedCells
        << ",\"terrain_prefab_cells_loaded\":" << s.scene.loadedPrefabCells
        << ",\"terrain_chunk_level_changes\":" << s.scene.terrainChunkLevelChanges
        << ",\"terrain_chunk_seam_changes\":" << s.scene.terrainChunkSeamChanges
        << ",\"terrain_step_swaps\":" << s.scene.terrainStepSwaps
        << ",\"terrain_chunk_fade_reversals\":" << s.scene.terrainChunkFadeReversals
        << ",\"terrain_far_swaps\":" << s.scene.terrainFarSwaps
        << ",\"terrain_far_nodes\":" << s.scene.terrainFarNodes
        << ",\"terrain_cell_handovers\":" << s.scene.terrainCellHandovers;
    for (const auto& [name, value] : s.scene.transitions)
        m_log << ",\"transition_" << name << "\":" << value;
    m_log
        << ",\"terrain_prefab_cells_pooled\":" << s.scene.pooledPrefabCells
        << ",\"terrain_cells_preparing\":" << s.scene.preparingCells
        << ",\"far_object_cells\":" << s.scene.farObjectCells
        << ",\"far_object_cells_queued\":" << s.scene.farObjectQueuedCells
        << ",\"far_object_blocks\":" << s.scene.farObjectBlocks
        << ",\"far_object_blocks_preparing\":" << s.scene.farObjectPreparingBlocks
        << ",\"far_objects_settled\":" << (s.scene.farObjectsSettled ? "true" : "false")
        << ",\"game_camera_present\":" << (s.scene.camera ? "true" : "false")
        << ",\"game_camera_position\":[" << s.scene.cameraPosition[0] << ','
        << s.scene.cameraPosition[1] << ',' << s.scene.cameraPosition[2] << ']'
        << ",\"game_camera_forward\":[" << s.scene.cameraForward[0] << ','
        << s.scene.cameraForward[1] << ',' << s.scene.cameraForward[2] << ']'
        << ",\"game_camera_view\":" << MatrixJson(s.scene.cameraView)
        << ",\"game_camera_projection\":" << ProjectionJson(s.scene.cameraProjection, s.width, s.height)
        << ",\"draws_candidate\":" << r.candidateDraws
        << ",\"draws_submitted\":" << r.physicalDraws
        << ",\"foliage_depth_draws\":" << r.foliageDepthDraws
        << ",\"triangles_candidate\":" << r.candidateTriangles
        << ",\"triangles_submitted\":" << r.submittedTriangles
        << ",\"instances_submitted\":" << r.submittedInstances
        << ",\"trace_items\":" << r.traceItems << ",\"trace_visible\":" << r.traceVisible
        << ",\"trace_draws\":" << r.traceDraws << ",\"trace_tiles\":" << r.traceTiles
        << ",\"trace_placements\":" << r.tracePlacements << ",\"trace_gpu_visible\":" << r.traceGpuVisible
        << ",\"trace_data_sum\":" << std::setprecision(17) << r.traceDataSum << std::setprecision(6)
        << ",\"trace_stale_records\":" << r.traceStaleRecords << ",\"trace_stale_inputs\":" << r.traceStaleInputs
        << ",\"render_serial\":" << r.traceSerial
        << ",\"trace_sources\":[" << r.traceSources[0] << "," << r.traceSources[1] << "," << r.traceSources[2] << ","
        << r.traceSources[3] << "," << r.traceSources[4] << "," << r.traceSources[5] << "," << r.traceSources[6] << ","
        << r.traceSources[7] << "," << r.traceSources[8] << "," << r.traceSources[9] << "," << r.traceSources[10] << ","
        << r.traceSources[11] << "]"
        << ",\"trace_gpu_sources\":[";
    for (size_t i = 0; i < r.traceGpuSources.size(); ++i) m_log << (i ? "," : "") << r.traceGpuSources[i];
    m_log << "]"
        << ",\"camera_visible_items\":" << r.cameraVisibility.acceptedItems
        << ",\"foliage_placement_candidates\":" << r.cameraVisibility.placementCandidates
        << ",\"foliage_screen_selected_lod0\":" << r.cameraVisibility.screenSelectedInstancesByLod[0]
        << ",\"foliage_screen_selected_lod1\":" << r.cameraVisibility.screenSelectedInstancesByLod[1]
        << ",\"foliage_screen_selected_lod2\":" << r.cameraVisibility.screenSelectedInstancesByLod[2]
        << ",\"foliage_gpu_readback_samples\":" << r.cameraVisibility.gpuReadbackSamples
        << ",\"foliage_gpu_selected_lod0\":" << r.cameraVisibility.gpuSelectedInstancesByLod[0]
        << ",\"foliage_gpu_selected_lod1\":" << r.cameraVisibility.gpuSelectedInstancesByLod[1]
        << ",\"foliage_gpu_selected_lod2\":" << r.cameraVisibility.gpuSelectedInstancesByLod[2]
        << ",\"foliage_gpu_transition_lod0\":" << r.cameraVisibility.gpuTransitionBandInstancesByLod[0]
        << ",\"foliage_gpu_transition_lod1\":" << r.cameraVisibility.gpuTransitionBandInstancesByLod[1]
        << ",\"foliage_gpu_transition_lod2\":" << r.cameraVisibility.gpuTransitionBandInstancesByLod[2]
        << ",\"render_cpu_ms\":" << r.totalMs
        << ",\"render_startup_ms\":" << r.startupMs
        << ",\"render_terrain_prepare_ms\":" << r.terrainPreparationMs
        << ",\"render_culling_ms\":" << r.cullingMs
        << ",\"render_sorting_ms\":" << r.sortingMs
        << ",\"render_occlusion_ms\":" << r.occlusionMs
        << ",\"render_upload_ms\":" << r.uploadMs
        << ",\"render_submission_ms\":" << r.submissionMs
        << ",\"render_other_ms\":" << r.otherMs << ",\"render_retained_ui_ms\":" << r.retainedUiMs
        << ",\"render_record_packing_ms\":" << r.recordPackingMs
        << ",\"render_record_wait_ms\":" << r.recordWaitMs
        << ",\"render_instance_tile_prepare_ms\":" << r.instanceTilePrepareMs
        << ",\"render_gpu_cull_batches\":" << r.gpuBatches
        << ",\"gpu_occlusion_used\":" << r.gpuOcclusionUsed << ",\"gpu_occlusion_margin\":" << r.gpuOcclusionMargin
        << ",\"terrain_hidden_blocks\":" << r.terrainHiddenBlocks << ",\"terrain_hidden_placements\":" << r.terrainHiddenPlacements
        << ",\"terrain_draws\":" << r.terrainDraws << ",\"terrain_triangles\":" << r.terrainTriangles
        ;
    // Visibility funnel (funnel_*): meshes and placements per culling step.
    r.visibilityFunnel.WriteJson(m_log);
    m_log
        << ",\"shadow_cpu_ms\":" << s.scene.shadow.totalMs
        << ",\"shadow_scene_prepare_ms\":" << s.scene.shadow.scenePreparationMs
        << ",\"shadow_culling_ms\":" << s.scene.shadow.cascadeCullingMs
        << ",\"shadow_drawn_placements\":" << s.scene.shadow.drawnPlacements
        << ",\"shadow_drawn_triangles\":" << s.scene.shadow.drawnTriangles
        << ",\"shadow_upload_ms\":" << s.scene.shadow.recordUploadMs
        << ",\"shadow_submission_ms\":" << s.scene.shadow.drawSubmissionMs
        << ",\"shadow_cascades_refreshed\":" << s.scene.shadow.refreshedCascadeMask
        << ",\"shadow_far_region_cells\":" << s.scene.shadow.farRegionCells
        << ",\"render_cluster_prepare_ms\":" << r.clusterPreparationMs
        << ",\"render_cluster_cache_hits\":" << r.clusterCacheHits
        << ",\"render_cluster_upload_bytes\":" << r.clusterUploadBytes
        << ",\"render_material_ms\":" << r.materialMs
        << ",\"render_material_pipeline_ms\":" << r.materialPipelineMs
        << ",\"render_material_geometry_binding_ms\":" << r.materialGeometryBindingMs
        << ",\"render_material_other_ms\":" << r.materialOtherMs
        << ",\"render_material_draw_loop_ms\":" << r.materialDrawLoopMs
        << ",\"render_material_footprint_ms\":" << r.materialFootprintMs
        << ",\"render_material_record_upload_ms\":" << r.materialRecordUploadMs
        << ",\"render_material_shader_pipeline_cache_hits\":" << r.materialShaderPipelineCacheHits
        << ",\"render_material_shader_pipeline_cache_misses\":" << r.materialShaderPipelineCacheMisses
        << ",\"render_batching_ms\":" << r.batchingMs
        << ",\"render_batch_snapshot_ms\":" << r.batchSnapshotMs
        << ",\"render_batch_build_ms\":" << r.batchBuildMs
        << ",\"render_batch_wait_ms\":" << r.batchWaitMs
        << ",\"render_batch_cache_hits\":" << r.batchCacheHits
        << ",\"render_batch_reused_keys\":" << r.batchReusedKeys << "}\n";
    if (!m_log) throw std::runtime_error("benchmark log write failed");
    // Preserve all samples before the separate image frame starts, without
    // adding a flush to the measured frames between samples.
    if (m_intervals.size() == m_options.frames)
    {
        m_log.flush();
        if (!m_log) throw std::runtime_error("benchmark log flush failed");
    }
}

void GameBenchmark::Capture(Engine::Renderers::IGameRenderer& renderer, const char* fileName)
{
    renderer.WaitIdle();
    std::vector<uint8_t> pixels;
    uint32_t width = 0, height = 0;
    if (!renderer.ReadSceneCaptureRGBA(pixels, width, height) || !width || !height ||
        pixels.size() != size_t(width) * height * 4)
        throw std::runtime_error("renderer did not return the requested scene capture");
    // Frames at another size are already invalid (see the sample check); say
    // why, since the image itself is still written at the size rendered.
    if (m_options.width && m_options.height &&
        (width != m_options.width || height != m_options.height))
        std::cerr << "Scene capture is " << width << 'x' << height << ", requested "
            << m_options.width << 'x' << m_options.height << '\n';
    std::ofstream image(m_directory / fileName, std::ios::binary);
    image << "P6\n" << width << ' ' << height << "\n255\n";
    for (size_t i = 0; i < pixels.size(); i += 4)
        image.write(reinterpret_cast<const char*>(pixels.data() + i), 3);
    if (!image) throw std::runtime_error("failed to write capture image");
    if (std::string(fileName) == "capture.ppm") m_captureWritten = true;
}

void GameBenchmark::QueueAsyncCapture(uint64_t tag, std::string fileName)
{
    m_asyncNames[tag] = std::move(fileName);
    if (!m_writer.joinable()) m_writer = std::thread([this] { WriterLoop(); });
}

void GameBenchmark::PollAsyncCaptures(Engine::Renderers::IGameRenderer& renderer, bool drain)
{
    if (m_asyncNames.empty() && !drain) return;
    if (drain) renderer.WaitIdle();
    std::vector<uint8_t> rgba;
    uint32_t width = 0, height = 0;
    uint64_t tag = 0;
    while (renderer.TakeAsyncSceneCapture(rgba, width, height, tag))
    {
        const auto name = m_asyncNames.find(tag);
        if (name == m_asyncNames.end()) continue;
        PendingImage image{m_directory / name->second, width, height, std::move(rgba)};
        m_asyncNames.erase(name);
        std::unique_lock lock(m_writeMutex);
        // Bounded: ~120 full frames queued at most; the writer keeps up at
        // half resolution, so this only waits if the disk stalls.
        m_writeRoom.wait(lock, [&] { return m_writeQueue.size() < 120; });
        m_writeQueue.push_back(std::move(image));
        m_writeWake.notify_one();
    }
    if (drain)
    {
        // Requests the renderer had no free ring entry for.
        m_asyncDropped += m_asyncNames.size();
        m_asyncNames.clear();
        std::unique_lock lock(m_writeMutex);
        m_writeRoom.wait(lock, [&] { return m_writeQueue.empty() && m_writing == 0; });
    }
}

void GameBenchmark::WriterLoop()
{
    for (;;)
    {
        PendingImage image;
        {
            std::unique_lock lock(m_writeMutex);
            m_writeWake.wait(lock, [&] { return m_writerStop || !m_writeQueue.empty(); });
            if (m_writeQueue.empty()) return;
            image = std::move(m_writeQueue.front());
            m_writeQueue.pop_front();
            ++m_writing;
        }
        // Half resolution (2x2 box), RGB: what the flicker analysis reads.
        const uint32_t w = image.width / 2, h = image.height / 2;
        std::vector<uint8_t> rgb(size_t(w) * h * 3);
        for (uint32_t y = 0; y < h; ++y)
            for (uint32_t x = 0; x < w; ++x)
                for (int c = 0; c < 3; ++c)
                {
                    const auto at = [&](uint32_t px, uint32_t py)
                    { return uint32_t(image.rgba[(size_t(py) * image.width + px) * 4 + c]); };
                    rgb[(size_t(y) * w + x) * 3 + c] = uint8_t((at(2 * x, 2 * y) + at(2 * x + 1, 2 * y) +
                        at(2 * x, 2 * y + 1) + at(2 * x + 1, 2 * y + 1) + 2) / 4);
                }
        std::ofstream file(image.path, std::ios::binary);
        file << "P6\n" << w << ' ' << h << "\n255\n";
        file.write(reinterpret_cast<const char*>(rgb.data()), std::streamsize(rgb.size()));
        {
            std::lock_guard lock(m_writeMutex);
            ++m_asyncWritten;
            --m_writing;
        }
        m_writeRoom.notify_all();
    }
}

GameBenchmark::~GameBenchmark()
{
    {
        std::lock_guard lock(m_writeMutex);
        m_writerStop = true;
    }
    m_writeWake.notify_all();
    if (m_writer.joinable()) m_writer.join();
}

bool GameBenchmark::Finish()
{
    std::sort(m_intervals.begin(), m_intervals.end());
    const double median = m_intervals.empty() ? 0.0 :
        (m_intervals[(m_intervals.size() - 1) / 2] + m_intervals[m_intervals.size() / 2]) / 2.0;
    const double p95 = m_intervals.empty() ? 0.0 :
        m_intervals[static_cast<size_t>(std::ceil(.95 * m_intervals.size())) - 1];
    const bool valid = m_intervals.size() == m_options.frames && m_captureWritten &&
        m_validFrameCount == m_options.frames &&
        (!m_options.requireMovement || m_maxCameraDisplacement >= 0.05);
    if (m_asyncWritten || m_asyncDropped)
        std::cout << "Async captures: " << m_asyncWritten << " written, " << m_asyncDropped
            << " dropped (renderer ring full)\n";
    m_log << "{\"type\":\"summary\",\"valid\":" << (valid ? "true" : "false")
        << ",\"measured_frames\":" << m_intervals.size()
        << ",\"frame_interval_median_ms\":" << median
        << ",\"frame_interval_p95_ms\":" << p95
        << ",\"peak_draws\":" << m_peakDraws << ",\"peak_submitted_triangles\":" << m_peakTriangles
        << ",\"peak_terrain_components\":" << m_peakTerrains
        << ",\"peak_loaded_cells\":" << m_peakLoadedCells
        << ",\"camera_seen\":" << (m_cameraSeen ? "true" : "false")
        << ",\"valid_frame_seen\":" << (m_validFrameSeen ? "true" : "false")
        << ",\"valid_frame_count\":" << m_validFrameCount
        << ",\"camera_max_displacement\":" << m_maxCameraDisplacement
        << ",\"require_movement\":" << (m_options.requireMovement ? "true" : "false")
        << ",\"capture_written\":" << (m_captureWritten ? "true" : "false")
        << ",\"require_terrain\":" << (m_options.requireTerrain ? "true" : "false")
        << ",\"require_streamed_cells\":" << (m_options.requireStreamedCells ? "true" : "false") << "}\n";
    m_log.close();
    if (!m_log) throw std::runtime_error("failed to finish benchmark log");
    std::cout << "Game benchmark " << (valid ? "valid" : "invalid") << ": "
        << m_intervals.size() << " frames, median " << median
        << " ms, p95 " << p95 << " ms\nOutput: " << m_directory.string() << '\n';
    return valid;
}
}
