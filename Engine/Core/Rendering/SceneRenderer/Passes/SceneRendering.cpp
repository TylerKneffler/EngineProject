#include "Core/Threading/FrameJob.h"
#include "Core/Rendering/Lod/LodPriority.h"
#include "Core/Rendering/SceneRenderer/Passes/SceneRendererLights2D.h"
#include "Core/Rendering/RenderingEffects.h"
#include "Core/Rendering/Lod/CellHandover.h"
#include "Core/Components/Terrain/TerrainEvents.h"
#include "Core/Rendering/Lod/DetailBudget.h"
#include "Core/Rendering/Lod/ScreenCoverage.h"
#include "Core/Rendering/Visibility/OcclusionBuffer.h"
#include "Core/Diagnostics/EngineLog.h"
#include "Core/Rendering/Diagnostics/HardwareSimulation.h"
#include "pch.h"
#include "Core/Rendering/Visibility/ShadowReceiverCulling.h"
#include "Core/Rendering/Visibility/StableShadowCascade.h"
#include "Core/Rendering/RenderJobs.h"
#include "Core/Rendering/Instancing/PreparedInstanceDraw.h"
#include "Core/Rendering/Instancing/GpuInstanceGenerator.h"
#include "Core/EngineExtensions.h"
#include "Core/Rendering/Diagnostics/DebugDrawTags.h"
#include "Core/Rendering/SceneRenderer.h"
#include "Core/Rendering/SceneRenderer/Frame/RetainedDraws.h"
#include "Core/Rendering/SceneRenderer/Frame/MaterialRenderRecord.h"
#include <cstddef>
#include "Core/Rendering/SceneRenderer/Frame/SceneRendererVisibility.h"
#include "Core/Rendering/SceneRenderer/Passes/SceneRendererLighting.h"
#include "Core/Rendering/Diagnostics/PerformanceHeat.h"
#include "Core/Rendering/Visibility/VisibilityMonitor.h"
#include <map>
#include <filesystem>
#include <cstdio>
#include <bitset>
#include "Core/Graphics/GraphicsCommandPacket.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Mesh/MeshRenderState.h"
#include "Core/Rendering/SceneRenderer/Frame/OccluderGeometry.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Components/Terrain/Terrain.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Rendering/SceneRenderer/Frame/SceneTerrainFrame.h"
#include "Core/Components/Terrain/Objects/TerrainObjectLayer.h"
#include "Core/Components/Terrain/Objects/TerrainBatchAppearance.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Components/Sprite/SpriteClip.h"
#include "Core/Components/Animation/SkinnedMesh.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Rendering/Textures/TextureFootprint.h"
#include "Core/Rendering/Lighting/BakedLightingData.h"
#include "Core/Rendering/Lighting/EnvironmentMap.h"
#include "Core/Components/Lighting/LightProbe.h"
#include "Core/Model/LightingData.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Graphics/IShader.h"
#include "Core/Graphics/IPipelineState.h"
#include "Core/Graphics/IGraphicsBuffer.h"
#include "Core/Graphics/IGraphicsContext.h"
#include "Core/Graphics/PostProcess.h"
#include "Core/Renderers/UIRenderer.h"
#include "Core/Rendering/SceneRenderer.h"
#include "Core/Rendering/SceneRenderer/Frame/SceneInstanceBatching.h"
#include "Core/Rendering/SceneRenderer/Frame/SceneTextureFootprints.h"
#include "Core/Rendering/SceneRenderer/Passes/SceneNativeRenderPacket.h"
#include "Core/Rendering/SceneRenderer/Passes/SceneRendererShadows.h"
#include "Core/Rendering/RenderUtilities.h"
#include "Core/Rendering/SceneRenderer/Frame/SceneRendererViewPreparation.h"
#include "Core/Rendering/SceneRenderer/Pipelines/SceneRendererMaterialShaders.h"
#include "Core/Rendering/SceneRenderer/Frame/SceneRendererObjectRecordUpload.h"
#include "Core/Rendering/SceneRenderer/Passes/SceneRendererGeometrySubmission.h"
#include "Core/Rendering/SceneRenderer/Frame/SceneRendererLodSelection.h"
#include "Core/Rendering/SceneRenderer/Passes/SceneRendererDirectionalShadowSubmission.h"
#include "Core/Rendering/SceneRenderer/SceneRendererCaches.h"
#include "Core/Rendering/SceneRenderer/Passes/SceneTerrainVirtualTexture.h"
#include <glm/glm.hpp>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <set>

#ifndef ENGINE_SHADERS_PATH
#define ENGINE_SHADERS_PATH "Engine/Core/Shaders/"
#endif

namespace
{
struct GridCBData
{
    glm::mat4 invVP;
    glm::vec3 cameraPos;
    float cellSize;
    glm::vec4 gridColor;
    glm::vec4 axisColor;
    float fadeDistance;
    float nearPlane;
    float farPlane;
    float mode2D;
};
static_assert(sizeof(GridCBData) == 128);
// ENGINE_TRACE_LAYER=<name part>: counts one layer through the camera pass
// (RenderCpuTimings::trace*), to find the stage that drops it.
bool TracedObject(const Engine::Core::Object* object)
{
    static const char* name = []() -> const char* {
        const char* value = std::getenv("ENGINE_TRACE_LAYER");
        return value && *value ? value : nullptr; }();
    if (!name) return false;
    for (int depth = 0; object && depth < 5; ++depth, object = object->Parent)
        if (object->name.find(name) != std::string::npos) return true;
    return false;
}
bool TraceEnabled() { return std::getenv("ENGINE_TRACE_LAYER") != nullptr; }

// ENGINE_MESH_STATE_VERIFY=1 (todo.md A4): each prepared draw's MeshDrawConfig,
// filled in frame preparation, against the live meshes it came from, at the
// start of phase 6 (camera and shadow-only passes) and of the shadow pass
// (phase 7). A mismatch is a mesh write between preparation and recording that
// the config misses. Counts go to stderr every 256 checks of a site; the
// first mismatches with the object and fields.
bool MeshStateVerifyEnabled()
{
    static const bool enabled = std::getenv("ENGINE_MESH_STATE_VERIFY") != nullptr;
    return enabled;
}
template<class Items>
void VerifyMeshDrawConfigs(const std::vector<Engine::Rendering::PreparedDraw>& draws, const Items& items, int site)
{
    static const char* const kSites[] = { "phase 6 camera", "phase 6 shadow-only", "phase 7 shadows" };
    struct Counters { std::atomic<uint64_t> checks{0}, draws{0}, mismatches{0}; std::array<std::atomic<uint64_t>, 32> fields{}; };
    static Counters counters[3];
    static std::atomic<int> detailed{0};
    auto& counter = counters[site];
    uint64_t checked = 0, mismatched = 0;
    for (const auto& draw : draws)
    {
        if (!draw.mesh) continue;
        ++checked;
        const auto* owner = draw.object ? draw.object->GetComponent<Engine::Components::Mesh>() : draw.mesh;
        const bool previousLod = draw.frameItemIndex < items.size() && items[draw.frameItemIndex].previousLod;
        Engine::Rendering::MeshDrawConfig live;
        Engine::Rendering::FillMeshDrawConfig(live, draw.mesh, owner, previousLod);
        const uint32_t bits = Engine::Rendering::CompareMeshDrawConfig(draw.meshConfig, live) |
            (draw.objectMesh != draw.mesh ? 1u << 31 : 0u);
        if (!bits) continue;
        ++mismatched;
        std::string names;
        for (uint32_t bit = 0; bit < 32; ++bit)
            if (bits & (1u << bit))
            {
                ++counter.fields[bit];
                names += std::string(names.empty() ? "" : ",") + (bit == 31 ? "objectMesh" : Engine::Rendering::MeshDrawConfigFieldName(bit));
            }
        if (detailed.fetch_add(1) < 20)
            std::fprintf(stderr, "[MeshStateVerify] %s: mismatch on %s: %s\n", kSites[site],
                draw.object ? draw.object->name.c_str() : "?", names.c_str());
    }
    counter.draws += checked;
    counter.mismatches += mismatched;
    if (++counter.checks % 256 == 0)
    {
        std::string fields;
        for (uint32_t bit = 0; bit < 32; ++bit)
            if (const uint64_t count = counter.fields[bit].load())
                fields += " " + std::string(bit == 31 ? "objectMesh" : Engine::Rendering::MeshDrawConfigFieldName(bit)) +
                    "=" + std::to_string(count);
        std::fprintf(stderr, "[MeshStateVerify] %s: %llu checks, %llu draws, %llu mismatches%s\n", kSites[site],
            static_cast<unsigned long long>(counter.checks.load()), static_cast<unsigned long long>(counter.draws.load()),
            static_cast<unsigned long long>(counter.mismatches.load()), fields.c_str());
        std::fflush(stderr);
    }
}

// ENGINE_MESH_STATE_VERIFY=1, the render states (MeshRenderState, A4 step 5):
// each draw's (and in the shadow pass each frame item's) state against one
// built now from the live mesh, at the same points as the configs. A mismatch
// is a mesh change the state's key misses. Extra bits: a mesh without a state,
// a shadow level (shadowMeshLod) whose buffer is not shadowMesh's, a draw whose
// state is not its frame item's.
void ReportMeshRenderStateMismatch(int site, uint64_t bits, const Engine::Core::Object* object, bool done,
    uint64_t checked, uint64_t mismatched)
{
    static const char* const kSites[] = { "phase 6 camera", "phase 6 shadow-only", "phase 7 shadows", "phase 7 shadow items" };
    struct Counters { std::atomic<uint64_t> checks{0}, draws{0}, mismatches{0}; std::array<std::atomic<uint64_t>, 35> fields{}; };
    static Counters counters[4];
    static std::atomic<int> detailed{0};
    auto& counter = counters[site];
    const auto name = [](uint32_t bit) -> std::string {
        return bit < 32 ? Engine::Components::MeshRenderStateFieldName(bit)
            : bit == 32 ? "noState" : bit == 33 ? "shadowLevel" : "itemState"; };
    if (!done)
    {
        std::string names;
        for (uint32_t bit = 0; bit < 35; ++bit)
            if (bits & (uint64_t(1) << bit)) { ++counter.fields[bit]; names += (names.empty() ? "" : ",") + name(bit); }
        if (detailed.fetch_add(1) < 20)
            std::fprintf(stderr, "[MeshStateVerify] %s render state: mismatch on %s: %s\n", kSites[site],
                object ? object->name.c_str() : "?", names.c_str());
        return;
    }
    counter.draws += checked;
    counter.mismatches += mismatched;
    if (++counter.checks % 256 == 0)
    {
        std::string fields;
        for (uint32_t bit = 0; bit < 35; ++bit)
            if (const uint64_t count = counter.fields[bit].load()) fields += " " + name(bit) + "=" + std::to_string(count);
        std::fprintf(stderr, "[MeshStateVerify] %s render state: %llu checks, %llu draws, %llu mismatches, %llu builds%s\n",
            kSites[site], static_cast<unsigned long long>(counter.checks.load()),
            static_cast<unsigned long long>(counter.draws.load()), static_cast<unsigned long long>(counter.mismatches.load()),
            static_cast<unsigned long long>(Engine::Components::Mesh::RenderStateBuilds()), fields.c_str());
        std::fflush(stderr);
    }
}
uint64_t CompareWithLiveMesh(const Engine::Components::Mesh& mesh, const Engine::Components::MeshRenderState* state)
{
    if (!state) return uint64_t(1) << 32;
    return Engine::Components::CompareMeshRenderState(*state, *mesh.BuildRenderState());
}
template<class Items>
void VerifyMeshRenderStates(const std::vector<Engine::Rendering::PreparedDraw>& draws, const Items& items, int site)
{
    uint64_t checked = 0, mismatched = 0;
    for (const auto& draw : draws)
    {
        if (!draw.mesh) continue;
        ++checked;
        uint64_t bits = CompareWithLiveMesh(*draw.mesh, draw.meshState);
        if (draw.meshState && draw.shadowMeshLod >= 0)
        {
            const auto* level = draw.meshState->Lod(draw.shadowMeshLod);
            const auto* live = draw.mesh->GetRuntimeLodMesh(draw.shadowMeshLod);
            if (!level || !live || level->VertexBuffer() != live->GetGraphicsBuffer() ||
                level->instanced != live->IsInstanced())
                bits |= uint64_t(1) << 33;
        }
        if (draw.frameItemIndex < items.size() && items[draw.frameItemIndex].mesh == draw.mesh &&
            items[draw.frameItemIndex].meshState != draw.meshState)
            bits |= uint64_t(1) << 34;
        if (!bits) continue;
        ++mismatched;
        ReportMeshRenderStateMismatch(site, bits, draw.object, false, 0, 0);
    }
    ReportMeshRenderStateMismatch(site, 0, nullptr, true, checked, mismatched);
}
template<class Items>
void VerifyItemMeshRenderStates(const Items& items)
{
    uint64_t checked = 0, mismatched = 0;
    for (const auto& item : items)
    {
        if (!item.mesh) continue;
        ++checked;
        const uint64_t bits = CompareWithLiveMesh(*item.mesh, item.meshState);
        if (!bits) continue;
        ++mismatched;
        ReportMeshRenderStateMismatch(3, bits, item.object, false, 0, 0);
    }
    ReportMeshRenderStateMismatch(3, 0, nullptr, true, checked, mismatched);
}

// ENGINE_OCCLUSION_PROBE=<x>,<z>,<radius>;<dir>;<first serial>;<last serial>
// (InstanceCull.hlsl ProbeRecord): logs the occlusion tests around a point.
struct OcclusionProbeSettings
{
    bool active = false;
    float x = 0.f, z = 0.f, radius = 0.f;
    std::string dir;
    uint64_t first = 0, last = 0;
};
const OcclusionProbeSettings& OcclusionProbe()
{
    static const OcclusionProbeSettings settings = [] {
        OcclusionProbeSettings probe;
        const char* value = std::getenv("ENGINE_OCCLUSION_PROBE");
        if (!value || !value[0]) return probe;
        std::string text = value;
        std::vector<std::string> parts;
        size_t at = 0;
        while (at <= text.size())
        {
            const size_t end = std::min(text.find(';', at), text.size());
            parts.push_back(text.substr(at, end - at));
            at = end + 1;
        }
        if (parts.size() < 4) return probe;
        if (std::sscanf(parts[0].c_str(), "%f,%f,%f", &probe.x, &probe.z, &probe.radius) != 3) return probe;
        probe.dir = parts[1];
        probe.first = std::strtoull(parts[2].c_str(), nullptr, 10);
        probe.last = std::strtoull(parts[3].c_str(), nullptr, 10);
        probe.active = probe.radius > 0.f && !probe.dir.empty();
        return probe;
    }();
    return settings;
}

// Detail budget cost model (DetailCostModel.h). The game view hands its
// LOD'd instances to a background job about ten times a second; the curve it
// returns tells the budget what every detail scale would cost in this view.
struct DetailCostCollector
{
    std::future<Engine::Rendering::DetailCostCurve> job;
    std::chrono::steady_clock::time_point lastLaunch{};
    // Placement snapshots handed to the job, keyed by InstanceData::lodIdentity.
    // Copying every visible tile's placements at each launch was ~5 % of the
    // scene thread on the landscape forest; a snapshot is now copied once per
    // tile revision and dropped after the tile has been out of view a while.
    struct Snapshot
    {
        uint64_t revision = 0;
        uint32_t launch = 0;
        std::shared_ptr<const std::vector<Engine::Rendering::DetailCostInput::Rows>> transforms;
    };
    std::unordered_map<uint64_t, Snapshot> snapshots;
    uint32_t launch = 0;
};
DetailCostCollector& GetDetailCostCollector()
{
    static DetailCostCollector collector;
    return collector;
}

// Storage for a view's draw records, reused across Render calls. A record is
// ~2 KB and a landscape view prepares a few thousand, so a fresh vector each
// call meant several megabytes of newly committed pages per view per frame
// (allocation, page faults and release were ~5 % of the scene thread).
// Leases nest for views rendered inside another view.
struct PreparedDrawLease
{
    std::vector<Engine::Rendering::PreparedDraw> draws;
    PreparedDrawLease()
    {
        auto& pool = Pool();
        if (!pool.empty())
        {
            draws = std::move(pool.back());
            pool.pop_back();
        }
        draws.clear();
    }
    ~PreparedDrawLease()
    {
        auto& pool = Pool();
        if (pool.size() < 4) pool.push_back(std::move(draws));
    }
    PreparedDrawLease(const PreparedDrawLease&) = delete;
    PreparedDrawLease& operator=(const PreparedDrawLease&) = delete;
private:
    static std::vector<std::vector<Engine::Rendering::PreparedDraw>>& Pool()
    {
        thread_local std::vector<std::vector<Engine::Rendering::PreparedDraw>> pool;
        return pool;
    }
};
}


namespace
{
// ENGINE_GPU_MESH_LOG=1: the camera's GPU-visible instances and triangles per
// source mesh, LOD and range (visibility readbacks), averaged and printed
// every 600 samples of the first entry. Diagnostics: where vertex work goes.
bool GpuMeshLogEnabled()
{
    static const bool enabled = [] { const char* v = std::getenv("ENGINE_GPU_MESH_LOG"); return v && v[0] == '1'; }();
    return enabled;
}
void GpuMeshLogAdd(const std::string& name, uint32_t visible, uint32_t triangles, uint64_t frame)
{
    struct Entry { uint64_t visible = 0, triangles = 0; uint32_t perInstance = 0; };
    static std::map<std::string, Entry> entries;
    static uint64_t lastFrame = 0, frames = 0;
    if (frame != lastFrame) { lastFrame = frame; ++frames; }
    auto& entry = entries[name];
    entry.visible += visible;
    entry.triangles += uint64_t(visible) * triangles;
    entry.perInstance = triangles;
    if (frames < 600) return;
    std::vector<std::pair<std::string, Entry>> sorted(entries.begin(), entries.end());
    std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
        return a.second.triangles > b.second.triangles; });
    uint64_t total = 0;
    for (const auto& [label, e] : sorted) total += e.triangles;
    std::printf("[GpuMesh] per frame over %llu frames: visible x triangles each = triangles; total %.0f\n",
        static_cast<unsigned long long>(frames), double(total) / double(frames));
    for (size_t i = 0; i < std::min<size_t>(sorted.size(), 30); ++i)
    {
        const auto& [label, e] = sorted[i];
        std::printf("[GpuMesh] %-70s %9.0f x %6u = %10.0f\n", label.c_str(),
            double(e.visible) / double(frames), e.perInstance, double(e.triangles) / double(frames));
    }
    std::fflush(stdout);
    entries.clear();
    frames = 0;
}
}

namespace Engine::Rendering
{

bool SceneRenderer::PreparePrepassVisibility(uint32_t width, uint32_t height,
    const IGraphicsBuffer* placementPool)
{
    if (!width || !height || !placementPool || !m_graphicsProvider) return false;
    auto* buffers = m_graphicsProvider->GetBufferFactory();
    if (!buffers) return false;
    if (!m_prepassVisibilityAttempted)
    {
        auto lock = LockRecordingShared();
        if (!m_prepassVisibilityAttempted)
        {
            m_prepassVisibilityAttempted = true;
            auto* compiler = m_graphicsProvider->GetShaderCompiler();
            auto* pipelines = m_graphicsProvider->GetPipelineStateFactory();
            const auto path = EngineShaderPath("PrepassVisibility.hlsl");
            auto mark = compiler->CompileFromFile(path, "CSMark", Engine::Graphics::IShaderCompiler::CompileProfile::CS_5_0);
            auto compact = compiler->CompileFromFile(path, "CSCompact", Engine::Graphics::IShaderCompiler::CompileProfile::CS_5_0);
            if (mark && compact)
            {
                m_prepassMarkPipeline = pipelines->CreateComputePipeline(mark.get());
                m_prepassCompactPipeline = pipelines->CreateComputePipeline(compact.get());
            }
            else
                std::fprintf(stderr, "Prepass visibility: %s\n", compiler->GetLastError().c_str());
        }
    }
    if (!m_prepassMarkPipeline || !m_prepassCompactPipeline) return false;
    const uint64_t idBytes = uint64_t(Engine::Graphics::SceneDepthRowPitch(width)) * height * 4u;
    if (!m_prepassIds || m_prepassIdsBytes < idBytes)
    {
        if (m_prepassIds) RetireSceneBuffer(std::move(m_prepassIds));
        m_prepassIds = buffers->CreateBuffer(IGraphicsBuffer::Usage::StorageBuffer,
            IGraphicsBuffer::AccessMode::Default, idBytes, nullptr, 4);
        m_prepassIdsBytes = m_prepassIds ? idBytes : 0;
    }
    // One flag per pool placement; zero never matches a frame's stamp.
    const uint64_t placements = placementPool->GetSize() / 64u;   // sizeof(PersistentInstance)
    if (!m_prepassFlags || m_prepassFlagCount < placements)
    {
        uint64_t capacity = 4096; while (capacity < placements) capacity *= 2;
        const std::vector<uint32_t> zeros(size_t(capacity), 0u);
        if (m_prepassFlags) RetireSceneBuffer(std::move(m_prepassFlags));
        m_prepassFlags = buffers->CreateBuffer(IGraphicsBuffer::Usage::StorageBuffer,
            IGraphicsBuffer::AccessMode::Default, capacity * 4u, zeros.data(), 4);
        m_prepassFlagCount = m_prepassFlags ? capacity : 0;
    }
    return m_prepassIds && m_prepassFlags;
}

bool SceneRenderer::RunPrepassVisibility(Engine::Graphics::IGraphicsContext* context,
    uint32_t width, uint32_t height,
    const std::vector<std::vector<Engine::Rendering::PreparedInstanceDraw>>& prepassDraws)
{
    if (!context || !context->BeginComputePass()) return false;
    struct Constants { glm::uvec4 extent, frame; };
    static_assert(sizeof(Constants) == 32, "PrepassVisibility.hlsl constants");
    const uint64_t serial = FrameSerial();
    const uint32_t stamp = uint32_t(serial % 0xFFFFFFFEull) + 1u;
    const uint32_t flagCount = uint32_t(std::min<uint64_t>(m_prepassFlagCount, UINT32_MAX));
    Constants constants{ { width, height, Engine::Graphics::SceneDepthRowPitch(width), flagCount },
        { stamp, 0u, 0u, 0u } };
    context->SetComputePipeline(m_prepassMarkPipeline.get());
    context->SetComputeReadBuffer(m_prepassIds.get());
    context->SetComputeWriteBuffer(m_prepassFlags.get());
    context->SetComputeConstants(&constants, sizeof(constants));
    context->DispatchCompute((width + 7u) / 8u, (height + 7u) / 8u);
    context->StorageBarrier(m_prepassFlags.get());
    struct Job { const IGraphicsBuffer* source; const IGraphicsBuffer* compact; uint32_t capacity; };
    std::vector<Job> jobs;
    for (const auto& draws : prepassDraws)
        for (const auto& draw : draws)
            if (draw.indirect && draw.compact && draw.visible)
            {
                const uint64_t records = std::min(draw.visible->GetSize(), draw.compact->GetSize()) / 48u;
                if (records > 1u)
                    jobs.push_back({ draw.visible, draw.compact,
                        uint32_t(std::min<uint64_t>(draw.instanceCount, records - 1u)) });
            }
    context->SetComputePipeline(m_prepassCompactPipeline.get());
    const auto dispatch = [&](const Job& job, bool reset)
    {
        context->SetComputeReadBuffer(job.source);
        context->SetComputeReadBuffer(m_prepassFlags.get(), 1);
        context->SetComputeWriteBuffer(job.compact);
        constants.frame = { stamp, reset ? 1u : 0u, job.capacity, 0u };
        context->SetComputeConstants(&constants, sizeof(constants));
        context->DispatchCompute(reset ? 1u : std::max(1u, (job.capacity + 63u) / 64u));
    };
    for (const auto& job : jobs) dispatch(job, true);
    for (const auto& job : jobs) context->StorageBarrier(job.compact);
    for (const auto& job : jobs) dispatch(job, false);
    for (const auto& job : jobs) context->StorageBarrier(job.compact);
    context->EndComputePass();
    return true;
}
namespace
{
bool TreeWindEnabled()
{
    static const bool enabled = ReadEnvFlag("ENGINE_TREE_WIND", true);
    return enabled;
}
// The visibility funnel's ordinary meshes: not terrain, not instanced
// placement carriers (the GPU cull counts those), and one entry per object
// (LOD 0, not the previous level kept for a cross-fade).
template<class FrameItem> bool IsFunnelMesh(const FrameItem& item)
{
    if (!item.mesh && !item.spriteLike) return false;
    if (item.terrainSurface || item.terrainCell || item.gpuLod > 0 || item.previousLod) return false;
    return !item.mesh || (!item.meshConfig.front.instanced && !item.meshConfig.front.terrainFormat);
}
template<class FrameItem> uint64_t FunnelMeshTriangles(const FrameItem& item)
{
    if (!item.mesh) return 2;
    const auto& front = item.meshConfig.front;
    return (front.indexCount ? front.indexCount : front.vertexCount) / 3u;
}
}

using Scene = Engine::Scene::Scene;
void SceneRenderer::CaptureEmbeddedUiInput(Engine::Core::NativeInputSnapshot& input) const
{
    m_scene.AssertOwnerThread();
    if (m_uiRenderer) m_uiRenderer->CaptureEmbeddedPointer(input);
}

bool SceneRenderer::SupportsUiOverlay() const
{
    return m_uiRenderer && m_uiRenderer->SupportsPresentationTarget();
}

bool SceneRenderer::RenderUiOverlay(IGraphicsContext* context, uint32_t outputWidth, uint32_t outputHeight)
{
    if (!context || !outputWidth || !outputHeight || !SupportsUiOverlay()) return false;
    const auto list = PrepareUiOverlay(outputWidth, outputHeight);
    return RecordUiOverlay(context, outputWidth, outputHeight, list.get());
}

std::shared_ptr<const Engine::UI::UIDrawList> SceneRenderer::PrepareUiOverlay(uint32_t outputWidth,
    uint32_t outputHeight)
{
    if (!outputWidth || !outputHeight || !SupportsUiOverlay()) return nullptr;
    return m_uiRenderer->BuildDrawList(*this, float(outputWidth) / float(outputHeight),
        float(outputHeight), true);
}

bool SceneRenderer::RecordUiOverlay(IGraphicsContext* context, uint32_t outputWidth, uint32_t outputHeight,
    const Engine::UI::UIDrawList* list) const
{
    if (!context || !outputWidth || !outputHeight || !SupportsUiOverlay()) return false;
    if (!list || list->Empty()) return true;
    context->SetViewport({ 0.f, 0.f, float(outputWidth), float(outputHeight), 0.f, 1.f });
    context->SetScissorRect({ 0, 0, int32_t(outputWidth), int32_t(outputHeight) });
    m_uiRenderer->Replay(context, *list, true);
    return true;
}

void SceneRenderer::SetUiPointerInput(float x, float y, float viewportWidth,
    float viewportHeight, bool hovered, bool mouseDown)
{
    if (m_uiRenderer)
        m_uiRenderer->SetPointerInput(x, y, viewportWidth, viewportHeight,
            hovered, mouseDown);
}


#ifndef ENGINE_ASSETS_PATH
#define ENGINE_ASSETS_PATH "Engine/Core/Assets/"
#endif

namespace
{

    std::vector<float> GenerateBrdfIntegrationLut(uint32_t resolution)
    {
        std::vector<float> pixels(static_cast<size_t>(resolution) *
            resolution * 4u, 0.f);
        for (uint32_t y = 0; y < resolution; ++y)
        for (uint32_t x = 0; x < resolution; ++x)
        {
            const float noV = (static_cast<float>(x) + 0.5f) /
                static_cast<float>(resolution);
            const float roughness = (static_cast<float>(y) + 0.5f) /
                static_cast<float>(resolution);
            const glm::vec2 integrated = IntegrateBrdf(noV, roughness);
            const size_t offset = (static_cast<size_t>(y) * resolution + x) * 4u;
            pixels[offset] = integrated.x;
            pixels[offset + 1u] = integrated.y;
            pixels[offset + 3u] = 1.f;
        }
        return pixels;
    }
}

// ---------------------------------------------------------------------------
// Constant buffer data structures
// ---------------------------------------------------------------------------

// Per-draw constants stay deliberately small. Vulkan sends these as push
// constants; DirectX binds them through its native constant-buffer path.

void ApplyResolvedMaterialRecord(const ResolvedMaterialRecord& material,
    const glm::vec3& cameraPosition, const glm::vec3& irradiance,
    ObjectGPUData& objectData)
{
    const auto& cachedData = material.data;
    objectData.ambientUnlit=cachedData.ambientUnlit;
    objectData.baseColor=cachedData.baseColor;
    objectData.blinnPhongSpecularShininess=cachedData.blinnPhongSpecularShininess;
    objectData.emissiveOcclusion=cachedData.emissiveOcclusion;
    objectData.environmentParams=cachedData.environmentParams;
    objectData.materialParams=cachedData.materialParams;
    objectData.parallaxParams=cachedData.parallaxParams;
    objectData.pmxEdgeColor=cachedData.pmxEdgeColor;
    objectData.pmxParams=cachedData.pmxParams;
    objectData.pmxSphereTint=cachedData.pmxSphereTint;
    objectData.pmxTextureTint=cachedData.pmxTextureTint;
    objectData.pmxToonTint=cachedData.pmxToonTint;
    objectData.textureFilter=cachedData.textureFilter;
    objectData.reflectionEnvironmentParams=cachedData.reflectionEnvironmentParams;
    std::copy(std::begin(cachedData.reflectionEnvironmentSH),std::end(cachedData.reflectionEnvironmentSH),objectData.reflectionEnvironmentSH);
    objectData.subsurfaceColorWeight=cachedData.subsurfaceColorWeight;
    objectData.subsurfaceRadiusThickness=cachedData.subsurfaceRadiusThickness;
    objectData.subsurfaceTransmission=cachedData.subsurfaceTransmission;
    objectData.textureUvSets0=cachedData.textureUvSets0;
    objectData.textureUvSets1=cachedData.textureUvSets1;
    objectData.viewPositionAlphaCutoff=cachedData.viewPositionAlphaCutoff;
    objectData.ambientUnlit += glm::vec4(irradiance, 0.f);
    objectData.viewPositionAlphaCutoff = glm::vec4(cameraPosition,
        cachedData.viewPositionAlphaCutoff.w);
}

static_assert(sizeof(DrawCBData) == 16, "Draw constants must remain small");
static_assert(offsetof(ObjectGPUData, grassCapsules) == 1552, "Vertex bend data must follow the existing object fields");
static_assert(offsetof(ObjectGPUData, atmosphereFog) == 1680, "Fog data must follow the grass capsules");
static_assert(offsetof(ObjectGPUData, terrainSunShadow) == 1744, "Terrain sun shadow data must follow the fog");
static_assert(offsetof(ObjectGPUData, terrainMacroMap) == 1760, "Terrain macro map data must follow the sun shadow");
static_assert(offsetof(ObjectGPUData, placementFade) == 1792, "Placement fade data must follow the terrain macro data");
static_assert(offsetof(ObjectGPUData, terrainTrailGrid) == 1856, "Ground overlay data must follow the placement thinning");
static_assert(sizeof(ObjectGPUData) == 2048, "Object buffer layout must match Object.hlsl");
static_assert(sizeof(Engine::Model::LightData) == 128,
    "Light buffer layout must match Object.hlsl");

// ---------------------------------------------------------------------------
// SceneRenderer::BuildCameraOcclusionBuffer
// ---------------------------------------------------------------------------

SceneRenderer::OcclusionBufferResult SceneRenderer::BuildCameraOcclusionBuffer(
    const FrameRenderItem* items, size_t itemCount, const glm::mat4& viewProjection,
    glm::vec2 projectionScale, float aspect)
{
    struct ItemSpan
    {
        const FrameRenderItem* first; size_t count;
        const FrameRenderItem* begin() const { return first; }
        const FrameRenderItem* end() const { return first + count; }
    } frameRenderItems{items, itemCount};
    const auto jobStart = std::chrono::steady_clock::now();
    const bool reusable = ReadEnvFlag("ENGINE_VISIBILITY_OCCLUSION_REUSE", true);

    // Large opaque placements (rocks, logs) also occlude: their lowest
    // LOD, shrunk toward its centre so a simplified surface never sticks
    // out past the drawn one. Foliage and cutout or blended materials
    // only partly hide what is behind them and stay out.
    // Off by default: in the landscape demo the rocks and logs are small
    // on screen, so walking ~2,000 placements a frame cost 0.4-0.7 ms
    // with no measurable gain in hidden items. Enable for scenes with
    // large solid meshes (buildings): ENGINE_VISIBILITY_OCCLUSION_MESHES=1.
    const bool meshOccluders = ReadEnvFlag("ENGINE_VISIBILITY_OCCLUSION_MESHES", false);
    constexpr float MeshOccluderShrink = .9f;
    constexpr float MeshOccluderPixels = 6.f;
    std::vector<Engine::Rendering::OcclusionBuffer::Occluder> occluders;
    uint64_t meshOccluderCount = 0;
    for (const auto& item : frameRenderItems)
    {
        if (!item.mesh || item.blended)
            continue;
        // Terrain surfaces and building occlusion boxes: their geometry as
        // prepared (OccluderGeometry, B2b), not the mesh's CPU vectors.
        if (const auto* geometry = item.occluder)
        {
            if (item.hasBounds && Engine::Rendering::SceneRendererViewPreparation::IsOutsideViewFrustum(
                item, item.world, viewProjection)) continue;
            Engine::Rendering::OcclusionBuffer::Occluder occluder;
            occluder.vertices = geometry->positions.data();
            occluder.vertexStride = sizeof(glm::vec3);
            occluder.vertexCount = geometry->positions.size();
            occluder.indices = geometry->indices.data();
            occluder.indexCount = geometry->indices.size();
            occluder.world = item.world;
            occluder.boundsMinimum = item.boundsMinimum;
            occluder.boundsMaximum = item.boundsMaximum;
            occluder.hasBounds = item.hasBounds;
            occluder.revision = geometry->revision;
            if (geometry->backFacesOnly)
            {
                occluder.minimumPixels = MeshOccluderPixels;
                occluder.backFacesOnly = true;
                ++meshOccluderCount;
            }
            occluders.push_back(occluder);
            continue;
        }
        if (!item.terrainSurface)
        {
            // Large opaque placements (ENGINE_VISIBILITY_OCCLUSION_MESHES=1, an
            // A/B mode): still read from the live instance source.
            const auto* mesh = item.mesh;
            const auto& data = mesh->GetInstanceData();
            const auto* source = mesh->GetInstanceSource();
            if (!meshOccluders || !mesh->IsInstanced() || !data || !source ||
                mesh->instanceLodBand < 0 || mesh->instanceLodBand != data->maximumLod ||
                mesh->foliageWindStrength > 0.f || item.skinnedMesh || item.hasMorphTargets ||
                !item.materialRecord || item.materialRecord->alphaMode !=
                    Engine::Components::MaterialAlphaMode::Opaque ||
                !source->HasBounds()) continue;
            const auto& vertices = source->GetVertices();
            const auto& indices = source->GetIndices();
            if (vertices.empty() || indices.size() < 3) continue;
            if (item.hasBounds && Engine::Rendering::SceneRendererViewPreparation::IsOutsideViewFrustum(
                item, item.world, viewProjection)) continue;
            const glm::vec3 center = (source->GetBoundsMin() + source->GetBoundsMax()) * .5f;
            const float localRadius = glm::length(source->GetBoundsMax() - source->GetBoundsMin()) * .5f;
            const glm::mat4 shrink = glm::translate(glm::mat4(1.f), center) *
                glm::scale(glm::mat4(1.f), glm::vec3(MeshOccluderShrink)) *
                glm::translate(glm::mat4(1.f), -center);
            const uint64_t revision = source->GetCpuGeometryRevision() * 0x9E3779B97F4A7C15ull +
                source->GetAuthoredGeometryRevision();
            for (const auto& range : mesh->GetInstanceRanges())
            {
                if (range.vertexCount < 3 ||
                    static_cast<size_t>(range.firstVertex) + range.vertexCount > indices.size()) continue;
                const size_t last = std::min<size_t>(data->transforms.size(),
                    static_cast<size_t>(range.firstInstance) + range.instanceCount);
                for (size_t placement = range.firstInstance; placement < last; ++placement)
                {
                    const auto& affine = data->transforms[placement];
                    glm::mat4 matrix(1.f);
                    for (int row = 0; row < 3; ++row)
                        for (int column = 0; column < 4; ++column)
                            matrix[column][row] = affine.rows[row][column];
                    // Most placements are far too small on screen: a
                    // bounding-sphere estimate rejects them before any
                    // record is made. The sphere never projects smaller
                    // than the box, so Build would skip these anyway.
                    const glm::mat4 placementWorld = item.world * matrix;
                    const float scale = std::max({ glm::length(glm::vec3(placementWorld[0])),
                        glm::length(glm::vec3(placementWorld[1])), glm::length(glm::vec3(placementWorld[2])) });
                    const float radius = localRadius * scale;
                    const float w = (viewProjection * placementWorld * glm::vec4(center, 1.f)).w;
                    // Wholly behind the camera, or in front and small.
                    if (w + radius < 0.f) continue;
                    if (w > radius && radius * std::min(projectionScale.x * Engine::Rendering::OcclusionBuffer::Width,
                        projectionScale.y * Engine::Rendering::OcclusionBuffer::Width / aspect) <
                        MeshOccluderPixels * (w - radius)) continue;
                    Engine::Rendering::OcclusionBuffer::Occluder occluder;
                    occluder.vertices = vertices.data();
                    occluder.vertexStride = sizeof(vertices.front());
                    occluder.vertexCount = vertices.size();
                    occluder.indices = indices.data() + range.firstVertex;
                    occluder.indexCount = range.vertexCount;
                    occluder.world = placementWorld * shrink;
                    occluder.boundsMinimum = source->GetBoundsMin();
                    occluder.boundsMaximum = source->GetBoundsMax();
                    occluder.hasBounds = true;
                    occluder.minimumPixels = MeshOccluderPixels;
                    occluder.revision = revision;
                    occluders.push_back(occluder);
                    ++meshOccluderCount;
                }
            }
            continue;
        }
    }
    OcclusionBufferResult result;
    result.meshOccluders = meshOccluderCount;
    if (!occluders.empty())
    {
        if (reusable)
            result.buffer = m_caches->occlusionBuffer.Acquire(viewProjection, aspect, occluders,
                result.reused);
        else
        {
            auto buffer = std::make_shared<Engine::Rendering::OcclusionBuffer>();
            buffer->Build(viewProjection, aspect, occluders);
            result.buffer = std::move(buffer);
        }
    }
    result.jobMilliseconds = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - jobStart).count();
    return result;
}

void SceneRenderer::EndNativePacketRecording(const NativeRenderPacket& packet)
{
    JoinEarlyCameraOcclusion(packet.constants.frameSerial);
}

void SceneRenderer::JoinAllEarlyCameraOcclusion()
{
    JoinEarlyCameraOcclusion(0);
    JoinEarlyCameraOcclusion(1);
}

void SceneRenderer::JoinEarlyCameraOcclusionReading(const void* items)
{
    std::lock_guard<std::recursive_mutex> lock(m_earlyCameraOcclusionMutex);
    for (uint64_t serial = 0; serial < 2; ++serial)
        if (items && EarlyOcclusion(serial).items == items) JoinEarlyCameraOcclusion(serial);
}

void SceneRenderer::JoinEarlyCameraOcclusion(uint64_t serial)
{
    std::lock_guard<std::recursive_mutex> lock(m_earlyCameraOcclusionMutex);
    auto& early = EarlyOcclusion(serial);
    if (early.job.valid()) early.job.wait();
    if (early.superseded.valid()) early.superseded.wait();
    early = {};
}

const Light2DFrame& SceneRenderer::FrameLights2D()
{
    if (const auto* constants = RecordingConstants(); constants && constants->lights2D)
        return *constants->lights2D;
    // Immediate paths (no packet): read once per frame serial.
    thread_local Light2DFrame live;
    thread_local uint64_t liveSerial = UINT64_MAX;
    thread_local const SceneRenderer* liveRenderer = nullptr;
    const uint64_t serial = FrameSerial();
    if (serial == 0 || serial != liveSerial || liveRenderer != this)
    {
        Light2DFrame::Snapshot(m_scene, live);
        liveSerial = serial;
        liveRenderer = this;
    }
    return live;
}

void SceneRenderer::StartPreparedCameraOcclusion()
{
    // ENGINE_PREPARED_CAMERA_OCCLUSION=0 leaves the start to the shadow pass (A/B).
    static const bool enabled = ReadEnvFlag("ENGINE_PREPARED_CAMERA_OCCLUSION", true);
    PreparedCameraOcclusionView last;
    {
        std::lock_guard<std::mutex> lock(m_preparedCameraOcclusionViewMutex);
        last = m_preparedCameraOcclusionView;
    }
    if (!enabled || !last.camera || !last.width || !last.height || m_scene.m_mode2D ||
        !m_graphicsProvider ||
        !ReadEnvFlag("ENGINE_VISIBILITY_OCCLUSION_BUFFER", m_scene.settings.cpuOcclusionCulling) ||
        !ReadEnvFlag("ENGINE_EARLY_CAMERA_OCCLUSION", true))
        return;
    // Compared as a pointer only: last frame's camera may be gone.
    auto* cam = m_scene.FindGameCamera();
    if (!cam || cam != last.camera || m_frameRenderItems.empty()) return;
    // Render's view for this case (a camera override, no charts, not 2D).
    const glm::mat4 view = cam->GetViewMatrix();
    const glm::mat4 proj = cam->GetRenderProjectionMatrix(last.aspect, false);
    const glm::mat4 viewProjection = proj * view;
    const glm::vec2 projectionScale(std::abs(proj[0][0]), std::abs(proj[1][1]));
    const float aspect = static_cast<float>(last.width) / static_cast<float>(last.height);
    const uint64_t serial = FrameSerial();
    std::lock_guard<std::recursive_mutex> earlyLock(m_earlyCameraOcclusionMutex);
    JoinEarlyCameraOcclusion(serial);
    auto& early = EarlyOcclusion(serial);
    early.camera = cam;
    early.items = m_frameRenderItems.data();
    early.itemCount = m_frameRenderItems.size();
    early.serial = serial;
    early.width = last.width;
    early.height = last.height;
    early.viewProjection = viewProjection;
    early.projection = proj;
    early.projectionScale = projectionScale;
    early.aspect = aspect;
    Engine::Rendering::RenderJobs::UrgentScope urgent;
    early.job = Engine::Rendering::RenderJobs::Get().Submit(
        [this, items = early.items, count = early.itemCount,
            viewProjection, projectionScale, aspect]()
        { return BuildCameraOcclusionBuffer(items, count, viewProjection, projectionScale, aspect); });
}

void SceneRenderer::Render(Engine::Graphics::IGraphicsContext* context, float aspect,
    Engine::Components::Camera* cameraOverride, bool includeEditorVisuals,
    uint32_t viewportWidth, uint32_t viewportHeight, bool shadowOnly,
    const NativeRenderPacket* nativePacket, int instanceLodDisplayOverride,
    int sceneViewRenderMode)
{
    // CPU time of every render pass (cameras and shadows) feeds the detail
    // budget alongside the GPU geometry time.
    struct DetailCpuTimer
    {
        std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
        ~DetailCpuTimer()
        {
            Engine::Rendering::DetailBudget::Get().AddCpuRenderTime(
                std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - start).count());
        }
    } detailCpuTimer;
    // ENGINE_RENDER_SLOW_LOG=<ms>: a render pass that takes longer prints the
    // time spent between its phase marks (phase n starts at mark n), so a rare
    // stall (frame spikes) shows which phase holds it.
    struct SlowRenderLog
    {
        using Clock = std::chrono::steady_clock;
        Clock::time_point start = Clock::now();
        std::array<Clock::time_point, 10> marks{};
        bool shadow = false;
        void Mark(size_t phase) { if (phase < marks.size()) marks[phase] = Clock::now(); }
        std::array<std::pair<const char*, Clock::time_point>, 16> subs{};
        size_t subCount = 0;
        void Sub(const char* name) { if (subCount < subs.size()) subs[subCount++] = {name, Clock::now()}; }
        ~SlowRenderLog()
        {
            static const double threshold = [] {
                const char* value = std::getenv("ENGINE_RENDER_SLOW_LOG");
                return value ? std::atof(value) : 0.0;
            }();
            if (threshold <= 0.0) return;
            const auto end = Clock::now();
            const double total = std::chrono::duration<double, std::milli>(end - start).count();
            if (total < threshold) return;
            static uint64_t serial = 0;
            std::fprintf(stderr, "[SlowRender] #%llu %s %.1f ms:", static_cast<unsigned long long>(++serial),
                shadow ? "shadow" : "camera", total);
            Clock::time_point previous = start;
            for (size_t phase = 1; phase < marks.size(); ++phase)
            {
                if (marks[phase] == Clock::time_point{}) continue;
                std::fprintf(stderr, " p%zu+%.1f", phase - 1,
                    std::chrono::duration<double, std::milli>(marks[phase] - previous).count());
                previous = marks[phase];
            }
            std::fprintf(stderr, " last+%.1f |", std::chrono::duration<double, std::milli>(end - previous).count());
            for (size_t k = 0; k < subCount; ++k)
                std::fprintf(stderr, " %s@%.1f", subs[k].first,
                    std::chrono::duration<double, std::milli>(subs[k].second - start).count());
            std::fprintf(stderr, "\n");
        }
    } slowRenderLog;
    slowRenderLog.shadow = shadowOnly;
    // Render phase 1: validate the prepared frame and resolve its active camera.
    slowRenderLog.Mark(1);
    // This thread records a shadow pass (or a camera pass) until Render
    // returns: the Pass*() accessors pick its state (SceneRenderer.h).
    struct ShadowPassMark
    {
        bool previous;
        explicit ShadowPassMark(bool shadow) : previous(t_shadowPass) { t_shadowPass = shadow; }
        ~ShadowPassMark() { t_shadowPass = previous; }
    } shadowPassMark{shadowOnly};
    // Parallel recording: tells the waiting camera pass this shadow pass has
    // reached the split (below), or ends early (any return or throw).
    struct ShadowPreparedSignal
    {
        std::function<void()>* signal;
        void Fire() { if (auto* fire = std::exchange(signal, nullptr)) (*fire)(); }
        ~ShadowPreparedSignal() { Fire(); }
    } shadowPrepared{shadowOnly ? t_shadowPreparedSignal : nullptr};
    const bool parallelShadowPass = shadowPrepared.signal != nullptr;
    // Pipelined frame: tells the waiting update this pass's front half is done
    // (phase 6 below), or that the pass ended (any return or throw). Taken, so
    // a nested pass never fires it.
    struct FrontHalfSignal
    {
        std::function<void()>* signal;
        void Fire() { if (auto* fire = std::exchange(signal, nullptr)) (*fire)(); }
        ~FrontHalfSignal() { Fire(); }
    } frontHalfDone{std::exchange(t_frontHalfSignal, nullptr)};
    bool cascadeCacheCommittedEarly = false;
    PassScreenLodCounts()={};
    // Recording reads the packet's frame constants (FrameSettings() and the
    // other Frame*() accessors), here and in the jobs this pass schedules.
    Engine::Threading::JobScheduler::ContextScope frameConstantsScope(
        nativePacket ? &nativePacket->constants : nullptr);
    const auto quality = FrameQuality();
    if (!shadowOnly && m_screenLodHistoryClearRequested.exchange(false, std::memory_order_acq_rel))
    {
        m_screenLodHistory.clear();
        m_screenLodCounts = {};
    }
    if (!shadowOnly)
    {
        // Recording owns the material record cache; drop the records of
        // materials that left the scene (A7).
        const auto* constants = RecordingConstants();
        auto live = constants ? constants->liveMaterials : std::exchange(m_pendingLiveMaterials, nullptr);
        if (live)
        {
            std::lock_guard<std::recursive_mutex> materialLock(m_cameraRecordingMutex);
            PruneRenderMaterialCache(*live);
        }
    }
    // Per-slot recording state outside the renderer (instance pools and
    // batches) follows this pass's frame, not the next prepared one.
    if (auto* contexts = m_graphicsProvider ? m_graphicsProvider->GetContextFactory() : nullptr)
        contexts->SetRecordingFrame(FrameSlot(), FrameSerial());
    const bool previousNativeRecording = t_recordingNativeCommands;
    t_recordingNativeCommands = nativePacket && m_scene.IsOwnerThread();
    struct NativeRecordingGuard
    {
        bool& current;
        bool previous;
        ~NativeRecordingGuard() { current = previous; }
    } nativeRecordingGuard{t_recordingNativeCommands, previousNativeRecording};
    struct NativePass
    {
        Engine::Graphics::IGraphicsContext* context;
        Engine::Graphics::NativePhase previous;
        ~NativePass() { if(context) context->SetNativeTimingPhase(previous); }
    } nativePass{context,context ? context->GetNativeTimingPhase():Engine::Graphics::NativePhase::Other};
    if(context) context->SetNativeTimingPhase(shadowOnly ? Engine::Graphics::NativePhase::Shadow:Engine::Graphics::NativePhase::Camera);
    using RenderClock = std::chrono::steady_clock;
    PassTimings()={};
    struct RenderMeasurement
    {
        RenderCpuTimings& metrics;
        const uint32_t& draws; const uint64_t& triangles;
        Engine::Rendering::RenderJobs::Statistics jobs=Engine::Rendering::RenderJobs::Get().ReadStatistics();
        RenderClock::time_point start=RenderClock::now();
        ~RenderMeasurement()
        {
            metrics.totalMs=std::chrono::duration<double,std::milli>(RenderClock::now()-start).count();
            const auto endJobs=Engine::Rendering::RenderJobs::Get().ReadStatistics();
            metrics.workerActiveMs=double(endJobs.workerNs-jobs.workerNs)/1.e6;
            metrics.mainJobMs=double(endJobs.callerNs-jobs.callerNs)/1.e6;
            metrics.workerWaitMs=double(endJobs.waitNs-jobs.waitNs)/1.e6;
            metrics.workerQueueMs=double(endJobs.queueNs-jobs.queueNs)/1.e6;
            metrics.workerDependencyMs=double(endJobs.dependencyNs-jobs.dependencyNs)/1.e6;
            metrics.configuredWorkers=endJobs.workers;
            metrics.workerJobs=endJobs.jobs-jobs.jobs; metrics.workerTasks=endJobs.workerTasks-jobs.workerTasks;
            metrics.otherMs=std::max(0.,metrics.totalMs-metrics.startupMs-metrics.terrainPreparationMs-
                metrics.cullingMs-metrics.sortingMs-metrics.occlusionMs-metrics.materialMs-
                metrics.batchingMs-metrics.uploadMs-metrics.submissionMs-metrics.retainedUiMs);
            metrics.physicalDraws=draws; metrics.candidateTriangles=triangles; metrics.views=1;
        }
    } measurement{PassTimings(),PassOrdinaryDraws(),PassOrdinaryTriangles()};
    const auto shadowCpuStart = std::chrono::steady_clock::now();
    if (shadowOnly)
        m_lastShadowCpuTiming = {};
    const auto shadowElapsedMs = [](auto start, auto end)
    {
        return std::chrono::duration<double, std::milli>(end - start).count();
    };
    PassObjectDataUploadBytes() = 0;
    PassOcclusionCulled() = 0;
    PassTerrainOcclusionCulled() = 0;
    if (shadowOnly) m_shadowDebugSnapshot = {};
    else
    {
        m_shadowDebugSnapshot.bakedReceiverCount = 0;
        m_shadowDebugSnapshot.dynamicReceiverCount = 0;
    }
    if (!context)
    {
        return;
    }

    if (!m_graphicsProvider || !m_objectPipeline)
    {
        return;
    }
    if(auto* packet=dynamic_cast<Engine::Graphics::GraphicsCommandPacket*>(context))
    {
        const auto* factory=m_graphicsProvider->GetContextFactory();
        packet->SetDepthRectangleClearSupported(factory && factory->SupportsDepthRectangleClear());
        packet->SetSceneDepthCopySupported(factory && factory->SupportsSceneDepthCopy());
        packet->SetSceneColorCopySupported(factory && factory->SupportsSceneColorCopy());
        packet->SetSceneIdPassSupported(factory && factory->SupportsSceneIdPass());
    }

    if (!shadowOnly)
    {
        // Project-wide effect switches and scales apply over the scene's look.
        const auto effects = Engine::Rendering::RenderingEffects::Get().Settings();
        const auto& projectPost = effects.postEffects;
        Engine::Graphics::PostProcessSettings postProcess{};
        postProcess.exposure = std::exp2(std::clamp(
            FrameSettings().outputExposure + projectPost.exposureBias, -16.f, 16.f));
        // Scene operators 0-2 are shader operators 0-2; 3-5 are export modes,
        // so AgX (scene 3) is shader operator 6.
        postProcess.toneMapping = FrameSettings().toneMapping == Engine::Model::ToneMappingOperator::AgX
            ? 6u : static_cast<uint32_t>(FrameSettings().toneMapping);
        // Debug views (unlit, wireframe, heat maps) show raw values.
        const bool lookEffects = FrameSettings().renderMode == Engine::Model::SceneRenderMode::Lit;
        postProcess.bloomIntensity = lookEffects && FrameSettings().bloomEnabled &&
            projectPost.bloom ? FrameSettings().bloomIntensity * projectPost.bloomScale : 0.f;
        postProcess.colorGrading = lookEffects && FrameSettings().colorGradingEnabled &&
            projectPost.colorGrading;
        // Grading strength scales every grading control away from neutral.
        const float grading = projectPost.gradingStrength;
        for (int channel = 0; channel < 3; ++channel)
        {
            postProcess.shadowTint[channel] =
                1.f + (FrameSettings().gradingShadowTint[channel] - 1.f) * grading;
            postProcess.highlightTint[channel] =
                1.f + (FrameSettings().gradingHighlightTint[channel] - 1.f) * grading;
        }
        postProcess.gradingBalance = FrameSettings().gradingBalance * grading;
        postProcess.gradingContrast = 1.f + (FrameSettings().gradingContrast - 1.f) * grading;
        postProcess.gradingSaturation = 1.f + (FrameSettings().gradingSaturation - 1.f) * grading;
        // FXAA would blur the hard edges a pixel-perfect camera is for.
        const CameraSnapshot* const postCamera = cameraOverride ? FrameCamera(cameraOverride) : nullptr;
        const auto postProjection = postCamera ? postCamera->projection
            : cameraOverride ? cameraOverride->GetProjection() : Engine::Components::Camera::Projection{};
        postProcess.fxaa = effects.antiAliasing.fxaa &&
            !(postProjection.pixelPerfect && (postProjection.orthographic || FrameMode2D()));
        postProcess.fxaaSubpixel = effects.antiAliasing.fxaaSubpixel;
        postProcess.fxaaEdgeThreshold = effects.antiAliasing.fxaaEdgeThreshold;
        // Debug views keep a fixed exposure, like the other look effects.
        const auto& exposure = FrameSettings().autoExposure;
        postProcess.autoExposure = lookEffects && exposure.enabled && projectPost.autoExposure;
        postProcess.autoExposureMinEv = exposure.minEv;
        postProcess.autoExposureMaxEv = exposure.maxEv;
        postProcess.autoExposureSpeedUp = exposure.speedUp;
        postProcess.autoExposureSpeedDown = exposure.speedDown;
        postProcess.autoExposureLowPercent = exposure.lowPercent;
        postProcess.autoExposureHighPercent = exposure.highPercent;
        postProcess.autoExposureGroundWeight = exposure.groundWeight;
        Engine::Graphics::SetPostProcessSettings(postProcess);
    }

    // A packet was prepared and taken before recording started; only the
    // immediate (packet-less) paths read or start the shared preparation state.
    if (!nativePacket && m_nativeRenderPacketTaken)
        throw std::logic_error("Native frame draw list was transferred to a render packet");
    const auto setupMark_a = std::chrono::steady_clock::now();
    if (!nativePacket && !m_renderFramePrepared)
        PrepareRenderFrame();
    const auto setupMark_b = std::chrono::steady_clock::now();
    const auto& frameRenderItems = nativePacket ? nativePacket->items : m_frameRenderItems;
    PassTimings().visibilityFrameItems += frameRenderItems.size();
    const auto& frameItemSlotOffsets = nativePacket
        ? nativePacket->renderSlotItemOffsets : m_frameItemsByRenderSlotOffsets;
    const auto& frameItemSlotIndices = nativePacket
        ? nativePacket->renderSlotItems : m_frameItemsByRenderSlot;
    const uint32_t passObjectSlotCount = nativePacket
        ? nativePacket->renderObjectSlotCount : m_renderObjectSlotCount;
    struct PassObjectSlotsMark
    {
        uint32_t previous;
        bool previousRecording;
        explicit PassObjectSlotsMark(uint32_t count)
            : previous(t_passObjectSlotCount), previousRecording(t_recordingPass)
        { t_passObjectSlotCount = count; t_recordingPass = true; }
        ~PassObjectSlotsMark() { t_passObjectSlotCount = previous; t_recordingPass = previousRecording; }
    } passObjectSlotsMark{passObjectSlotCount};
    uint32_t requiredObjectSlots=std::max(1u, passObjectSlotCount);
    for(const auto& item:frameRenderItems)
    {
        if(item.objectSlot==UINT32_MAX)
            throw std::runtime_error("Render object slot exceeds buffer index range");
        requiredObjectSlots=std::max(requiredObjectSlots,item.objectSlot+1u);
    }
    // Persistent slots can be sparse after LOD/visibility changes. Size the
    // selected frame/view buffers by their highest addressed slot, not draw count.
    if (!(t_shareRenderPassBuffers && !shadowOnly && m_activeRenderPassBuffers))
    {
        auto buffersLock = LockRecordingShared();
        SelectRenderPassBuffers(requiredObjectSlots);
    }
    const auto setupMark_c = std::chrono::steady_clock::now();
    // Validate on the owner before record-packing/cascade jobs can touch maps.
    const uint64_t shadowRecords=uint64_t(m_objectCapacity)*4u;
    if(requiredObjectSlots>m_objectCapacity || !m_objectDataMapped || !m_objectCBMapped ||
        !m_shadowObjectDataMapped || !m_shadowCBMapped ||
        m_objectDataBuffer->GetSize()<uint64_t(requiredObjectSlots)*sizeof(ObjectGPUData) ||
        m_objectConstantBuffer->GetSize()<uint64_t(requiredObjectSlots)*kCBStride ||
        m_shadowObjectDataBuffer->GetSize()<shadowRecords*sizeof(ObjectGPUData) ||
        m_shadowConstantBuffer->GetSize()<shadowRecords*kCBStride)
        throw std::runtime_error("Render pass upload buffers do not cover persistent object slots");
    PassOrdinaryDraws() = 0;
    PassOrdinaryTriangles() = 0;

    // Scene View always uses its navigation camera. Game View supplies its
    // active scene camera explicitly, so hierarchy selection cannot hijack
    // either viewport.
    Engine::Components::Camera* cam = cameraOverride
        ? cameraOverride
        : m_scene.editorCamera.GetComponent<Engine::Components::Camera>();
    if (!cam)
    {
        return;
    }

    // Render phase 2: establish the camera and per-view transforms.
    slowRenderLog.Mark(2);

    const auto instanceSerial=FrameSerial();
    // This frame's early camera occlusion build (preparation's or the shadow pass's).
    auto& earlyOcclusion = EarlyOcclusion(instanceSerial);
    const bool newInstanceFrame=m_instanceViewSerial!=instanceSerial;
    if(m_instanceViewSerial!=instanceSerial) { m_instanceViewSerial=instanceSerial; m_instanceViewUses.clear(); }
    const uint32_t instanceViewOrdinal=m_instanceViewUses[{cam,shadowOnly}]++;
    const uint64_t diagnosticViewIdentity =
        (static_cast<uint64_t>(reinterpret_cast<uintptr_t>(cam)) >> 4u) ^
        (static_cast<uint64_t>(instanceViewOrdinal) << 48u) ^
        (shadowOnly ? (uint64_t(1) << 63u) : 0u);
    {
        auto poolLock = LockRecordingShared();
        m_caches->persistentInstances.BeginFrame(m_graphicsProvider);
    }
    const auto setupMark_d = std::chrono::steady_clock::now();
    // Draw names for GPU hang reports (ENGINE_GPU_DRED=1; DebugDrawTags.h).
    const bool drawTags = Engine::Rendering::DebugDrawTags::Enabled();
    if (drawTags) Engine::Rendering::DebugDrawTags::Get().BeginFrame(instanceSerial);
    const auto tagDraw = [&](const char* kind, const Engine::Core::Object* object, const std::string& detail)
    {
        if (!drawTags) return;
        context->SetDebugMarker(Engine::Rendering::DebugDrawTags::Get().Add(
            std::string(shadowOnly ? "shadow " : "camera ") + kind + " '" +
            (object ? object->name : std::string("?")) + "' " + detail));
    };
    // Under the lock: a pass recording at the same time (parallelShadowRecording)
    // grows, replaces and retires the pool's buffers, which ResidentBytes walks.
    const auto poolBefore=[&]
    {
        auto poolLock = LockRecordingShared();
        PassTimings().instances.residentBytes=m_caches->persistentInstances.ResidentBytes();
        return m_caches->persistentInstances.stats;
    }();
    PassTimings().instances.retirements=newInstanceFrame ? poolBefore.retirements:0;
    glm::mat4 authoredCameraWorld(1.f);
    bool hasAuthoredCameraWorld = false;
    const bool mode2D = FrameMode2D();
    // The packet's copy of the camera (TakeNativeRenderPacket); the live
    // camera only on the immediate paths or for a camera not captured.
    const CameraSnapshot* const cameraSnapshot = FrameCamera(cam);
    Engine::Components::Camera::Projection cameraProjection =
        cameraSnapshot ? cameraSnapshot->projection : cam->GetProjection();
    glm::mat4 view(1.f);
    if (cameraSnapshot)
    {
        authoredCameraWorld = cameraSnapshot->authoredWorld;
        hasAuthoredCameraWorld = cameraSnapshot->hasOwner;
        view = cameraSnapshot->view;
        if (mode2D && cameraSnapshot->hasOwner)
            view = cameraSnapshot->view2D;
    }
    else if (cam->Owner)
    {
        authoredCameraWorld = cam->Owner->transform.GetWorldMatrix();
        hasAuthoredCameraWorld = true;
    }

    if (!cameraSnapshot) view = cam->GetViewMatrix();
    if (!cameraSnapshot && mode2D && cam->Owner)
        view = Engine::Components::Camera::View2D(cam->Owner->transform.GetWorldMatrix(), cam->useTransformRotation);
    if (cameraProjection.pixelPerfect && (mode2D || cameraProjection.orthographic))
        Engine::Components::Camera::SnapToPixels(cameraProjection, view, viewportWidth, viewportHeight);
    // Reverse-Z (Graphics/DepthConvention.h): every view-projection derived
    // from this one, CPU culling included, maps near to 1 and far to 0.
    const glm::mat4 proj = Engine::Components::Camera::RenderProjectionMatrix(
        cameraProjection, aspect, mode2D);
    const glm::mat4 inverseView = glm::inverse(view);
    const glm::vec3 cameraPosition = glm::vec3(inverseView[3]);
    const glm::vec3 cameraDirection = glm::normalize(glm::vec3(inverseView[2]));
    // Temporal anti-aliasing (RenderingEffects): jitter the projection by a
    // sub-pixel Halton(2,3) offset per frame, and hand the post-process the
    // matrix taking this frame's clip space to the previous frame's (both
    // unjittered) so it can find each pixel's history.
    glm::mat4 jitteredProjection = proj;
    // 1..8 while TAA jitters this view, else 0: Object.hlsl shifts its
    // dissolve dither by it each frame (skinParams.z) so the TAA history
    // averages LOD cross-fades into a smooth blend. Static without TAA.
    float temporalDitherFrame = 0.f;
    // Speed-scaled instanced LOD fades: the dissolve band either side of a
    // switch widens by half the distance the camera covers in
    // lodTransitionSeconds (Object.hlsl InstanceLodFadeWidth, InstanceCull.hlsl
    // keep the same width; capped there at a quarter of the switch distance),
    // so a crossing takes about that long at any speed. The camera pass
    // measures the speed; its shadow passes reuse it.
    // Packed for ObjectData skinParams.w and the cull constants: the integer
    // part is the half-width in metres the camera's speed asks for (half the
    // distance it covers in lodTransitionSeconds), the fraction the band as
    // a share of the switch distance (lodTransitionFraction); a band is the
    // larger of the two, capped at half the switch (InstanceLodFadeWidth).
    float lodFadeFraction = 0.f;
    const float reviewLod = Engine::Rendering::ReviewLodPosition().load(std::memory_order_relaxed);
    if (reviewLod >= 0.f && !shadowOnly)
    {
        static auto lastLog = std::chrono::steady_clock::time_point{};
        const auto now = std::chrono::steady_clock::now();
        if (now - lastLog > std::chrono::seconds(1))
        {
            lastLog = now;
            std::printf("[Review] renderer sees LOD position %.2f\n", reviewLod);
            std::fflush(stdout);
        }
    }
    // Plus the per-placement switch jitter (Object.hlsl InstanceLodJitter).
    constexpr float InstanceLodJitter = .08f;
    const auto lodFadeHalf = [&](float switchDistance) {
        if (lodFadeFraction < 0.f)   // review: Object.hlsl InstanceLodFadeWidth
            return std::clamp(switchDistance * .06f, .5f, switchDistance * .5f);
        return std::clamp(std::max(switchDistance * std::fmod(lodFadeFraction, 1.f) * .5f,
            std::floor(lodFadeFraction)), .5f, switchDistance * .5f) + switchDistance * InstanceLodJitter;
    };
    {
        auto& fade = m_lodFadeViews[cam];
        if (!shadowOnly)
        {
            const auto now = std::chrono::steady_clock::now();
            const glm::dvec3 position(cameraPosition);
            if (fade.valid)
            {
                const double seconds = std::chrono::duration<double>(now - fade.time).count();
                const double moved = glm::length(position - fade.position);
                // A cut or teleport (or a long stall) is not a speed.
                if (seconds > 1.0e-4 && seconds < .5 && moved < 300.0)
                    fade.speed += (std::min(moved / seconds, 1000.0) - fade.speed) *
                        (1.0 - std::exp(-seconds / .25));
            }
            fade.position = position;
            fade.time = now;
            fade.valid = true;
        }
        // The band width as a share of the switch distance
        // (SceneSettings::lodTransitionFraction); the speed is for the record.
        const float speedHalf = static_cast<float>(fade.speed *
            std::clamp(FrameSettings().lodTransitionSeconds, 0.f, 2.f) * .5);
        lodFadeFraction = std::floor(std::min(speedHalf, 999.f)) +
            std::clamp(FrameSettings().lodTransitionFraction, 0.f, .999f);
        // Review position (ScreenCoverage.h ReviewLodPosition): packed as
        // -(1 + position); Object.hlsl and InstanceCull.hlsl read it.
        if (reviewLod >= 0.f) lodFadeFraction = -(1.f + reviewLod);
        if (!shadowOnly)
        {
            Engine::Components::TerrainEvents::cameraSpeed = static_cast<float>(fade.speed);
            Engine::Components::TerrainEvents::lodFadeExtraWidth = lodFadeFraction;   // the share, for the record
        }
    }
    {
        const auto temporal = Engine::Rendering::RenderingEffects::Get().Settings().antiAliasing;
        const auto* contextFactory = m_graphicsProvider ? m_graphicsProvider->GetContextFactory() : nullptr;
        const bool temporalView = !shadowOnly && temporal.taa && temporal.msaaSamples <= 1u &&
            contextFactory && contextFactory->SupportsTemporalAntiAliasing() &&
            !cameraProjection.orthographic && !mode2D && viewportWidth > 0u && viewportHeight > 0u &&
            std::abs(proj[2][3]) > 1e-6f;
        if (temporalView)
        {
            auto& state = m_temporalViews[cam];
            const auto halton = [](uint32_t index, uint32_t base)
            {
                float fraction = 1.f, result = 0.f;
                for (; index > 0u; index /= base)
                {
                    fraction /= static_cast<float>(base);
                    result += fraction * static_cast<float>(index % base);
                }
                return result;
            };
            const uint32_t sample = state.frame % 8u + 1u;
            temporalDitherFrame = static_cast<float>(sample);
            const float jitterX = halton(sample, 2u) - .5f;
            const float jitterY = halton(sample, 3u) - .5f;
            jitteredProjection[2][0] += jitterX * 2.f / static_cast<float>(viewportWidth);
            jitteredProjection[2][1] += jitterY * 2.f / static_cast<float>(viewportHeight);
            const glm::dmat4 current = glm::dmat4(proj) * glm::dmat4(view);
            const glm::dmat4 reprojection = state.previousViewProjection * glm::inverse(current);
            auto post = Engine::Graphics::GetPostProcessSettings();
            post.taa = true;
            post.taaFeedback = temporal.taaFeedback;
            post.taaMotionFeedback = temporal.taaMotionFeedback;
            post.taaSharpen = temporal.taaSharpen;
            post.taaFastSettle = temporal.taaFastSettle;
            post.taaStillClip = temporal.taaStillClip;
            post.taaStillFeedback = temporal.taaStillFeedback;
            post.taaStillFloor = temporal.taaStillFloor;
            // Pixels run downward while NDC y runs up.
            post.taaJitter[0] = jitterX;
            post.taaJitter[1] = -jitterY;
            post.taaHistoryValid = state.valid &&
                state.width == viewportWidth && state.height == viewportHeight;
            for (int row = 0; row < 4; ++row)
                for (int column = 0; column < 4; ++column)
                    post.taaReprojection[row * 4 + column] = static_cast<float>(reprojection[column][row]);
            Engine::Graphics::SetPostProcessSettings(post);
            state.previousViewProjection = current;
            state.width = viewportWidth;
            state.height = viewportHeight;
            state.valid = true;
            ++state.frame;
        }
    }
    // Camera effects (SceneSettings::cameraEffects or the camera's override):
    // physical exposure, depth of field and lens imperfections, under the
    // project's switches. Lit views only, like the other look effects.
    if (!shadowOnly && !mode2D && FrameSettings().renderMode == Engine::Model::SceneRenderMode::Lit)
    {
        const auto effects = Engine::Components::Camera::ResolveEffects(
            cameraSnapshot ? cameraSnapshot->overrideSceneEffects : cam->overrideSceneEffects,
            cameraSnapshot ? cameraSnapshot->effects : cam->effects,
            FrameSettings().cameraEffects);
        const auto& projectPost = Engine::Rendering::RenderingEffects::Get().Settings().postEffects;
        auto post = Engine::Graphics::GetPostProcessSettings();
        if (projectPost.physicalExposure && effects.physicalExposure)
            post.exposure *= std::exp2(std::clamp(effects.ExposureOffsetEv(), -16.f, 16.f));
        if (projectPost.lensEffects)
        {
            post.vignetteIntensity = effects.vignetteIntensity;
            post.vignetteFalloff = effects.vignetteFalloff;
            post.grainIntensity = effects.grainIntensity;
            post.grainSize = effects.grainSize;
            post.chromaticAberration = effects.chromaticAberration;
            post.lensFlareIntensity = effects.lensFlareIntensity;
            post.lensFlareThreshold = effects.lensFlareThreshold;
            post.lensFlareGhosts = static_cast<uint32_t>(std::max(effects.lensFlareGhosts, 0));
            post.lensFlareGhostSpacing = effects.lensFlareGhostSpacing;
            post.lensFlareHalo = effects.lensFlareHalo;
            post.lensFlareHaloRadius = effects.lensFlareHaloRadius;
            post.lensFlareColorSpread = effects.lensFlareColorSpread;
            post.lensDirtIntensity = effects.lensDirtIntensity;
            // The packet's texture while recording; resolved here otherwise.
            if (!effects.lensDirtTexture.empty() && effects.lensDirtIntensity > 0.f)
            {
                if (const auto* constants = RecordingConstants())
                {
                    for (const auto& [path, texture] : constants->lensDirt)
                        if (path == effects.lensDirtTexture) post.lensDirtTexture = texture;
                }
                else
                    post.lensDirtTexture = SceneRendererLighting::ResolveLinearTexture(*this, effects.lensDirtTexture);
                if (post.lensDirtTexture)
                    Engine::Components::Texture::RequestGraphicsFootprint(post.lensDirtTexture.get(),
                        std::numeric_limits<float>::infinity());
            }
        }
        // Thin lens: focal length from the vertical field of view on the sensor.
        const bool perspective = !cameraProjection.orthographic && std::abs(proj[2][3]) > 1e-6f;
        post.depthOfField = projectPost.depthOfField && effects.depthOfField && perspective;
        if (post.depthOfField)
        {
            const float sensorHeight = effects.sensorHeight * 0.001f;
            const float halfFov = glm::radians(std::clamp(cameraProjection.fov, 1.f, 179.f)) * 0.5f;
            post.dofFocalLength = 0.5f * sensorHeight / std::tan(halfFov);
            post.dofSensorHeight = sensorHeight;
            post.dofFNumber = effects.aperture;
            post.dofFocusDistance = effects.autoFocus ? 0.f : effects.focusDistance;
            post.dofMaxRadius = effects.maxBlur * 0.01f;
            post.dofSamples = static_cast<uint32_t>(projectPost.depthOfFieldSamples);
            // ENGINE_DOF_HALF_RESOLUTION=0/1 overrides the project (A/B runs).
            static const char* const halfResolution = std::getenv("ENGINE_DOF_HALF_RESOLUTION");
            post.dofHalfResolution = halfResolution ? halfResolution[0] != '0'
                : projectPost.depthOfFieldHalfResolution;
            post.dofFocusSpeed = effects.focusSpeed;
            post.dofApertureBlades = static_cast<uint32_t>(std::max(effects.apertureBlades, 0));
            post.dofBladeRotation = glm::radians(effects.bladeRotation);
        }
        // Motion blur: the shutter is open 1/shutterSpeed s of a frame that
        // took `seconds`, so it sees that share of the frame's motion.
        auto& viewState = m_cameraEffectsViews[cam];
        const auto now = std::chrono::steady_clock::now();
        const bool sameView = viewState.valid && viewState.width == viewportWidth &&
            viewState.height == viewportHeight;
        const float seconds = sameView
            ? std::chrono::duration<float>(now - viewState.time).count() : 0.f;
        post.dofFocusDeltaSeconds = seconds;
        const glm::dmat4 currentViewProjection = glm::dmat4(proj) * glm::dmat4(view);
        post.motionBlur = projectPost.motionBlur && effects.motionBlur && perspective && sameView &&
            seconds > 1e-4f && seconds < 0.25f;
        if (post.motionBlur)
        {
            const glm::dmat4 reprojection = viewState.previousViewProjection *
                glm::inverse(currentViewProjection);
            for (int row = 0; row < 4; ++row)
                for (int column = 0; column < 4; ++column)
                    post.motionReprojection[row * 4 + column] =
                        static_cast<float>(reprojection[column][row]);
            post.motionBlurScale = effects.motionBlurStrength /
                (std::max(effects.shutterSpeed, 1e-3f) * seconds);
            post.motionBlurSamples = static_cast<uint32_t>(projectPost.motionBlurSamples);
        }
        viewState.previousViewProjection = currentViewProjection;
        viewState.time = now;
        viewState.width = viewportWidth;
        viewState.height = viewportHeight;
        viewState.valid = true;
        if (post.depthOfField || post.motionBlur)
        {
            // View depth from reverse-Z device depth: w = B / (d - A).
            post.depthReconstruct[0] = proj[2][2] / proj[2][3];
            post.depthReconstruct[1] = proj[3][2] / proj[2][3];
        }
        Engine::Graphics::SetPostProcessSettings(post);
    }
    const glm::mat4 viewProjection = jitteredProjection * view;
    // Detail choices measure the output, which is larger than the viewport
    // when the view is upscaled (SetDetailResolutionScale).
    const auto detailExtent = [&](uint32_t extent)
    {
        return std::max(1u, static_cast<uint32_t>(std::lround(
            static_cast<double>(extent) * m_detailResolutionScale)));
    };
    const uint32_t detailWidth = detailExtent(viewportWidth);
    const uint32_t detailHeight = detailExtent(viewportHeight);
    // Textures sample as if at the output resolution while TAA upscales
    // this view (it jitters only then); a bilinear stretch keeps the plain
    // bias, as a negative one would only add shimmer there.
    const float viewMipBias = temporalDitherFrame > 0.f && m_detailResolutionScale > 1.f
        ? -std::log2(m_detailResolutionScale) : 0.f;
    // Detail follows screen coverage: LOD distances are authored for a
    // reference camera, so they scale by this view's focal length in pixels
    // (Core/Rendering/Lod/ScreenCoverage.h). Shadow views render with the main
    // camera and viewport, so their bands match the color pass.
    const float viewCoverageScale = Engine::Rendering::ViewLodCoverageScale(
        proj[1][1], static_cast<float>(detailHeight),
        cameraProjection.orthographic || mode2D);
    // Instanced LOD bands also scale per placement by its size. Object.hlsl
    // reads geometryFade.w 5 (rather than 4) as "divide each placement's
    // distance by its scale"; InstanceCull.hlsl takes selection.w bit 32.
    const bool placementCoverageLod = Engine::Rendering::ScreenCoverageLodEnabled();
    const float instanceBandFadeMode = placementCoverageLod ? 5.f : 4.f;
    // The scene view culls as a game camera does when its Game performance option is on.
    const bool editorDrawsAll = includeEditorVisuals && !GetViewOverlays().gamePerformance;
    const bool useTerrainOcclusion = !shadowOnly && !editorDrawsAll && !mode2D;
    // Software occlusion buffer for this camera: the terrain drawn this
    // frame is rasterized at low resolution, and anything whose bounds lie
    // entirely behind it is skipped (OcclusionBuffer.h). Terrain meshes keep
    // their vertices on the CPU, so the occluders are exactly the drawn
    // surface. Shadow views keep everything: hidden objects still cast.
    // Frame items and their meshes stay unchanged for the whole Render call.
    // The job starts as soon as the camera matrix is known, so it runs
    // alongside the light, cluster, shadow-cascade and environment
    // preparation below. A camera and occluder set identical to the last
    // build reuses that buffer (OcclusionBufferCache).
    std::future<OcclusionBufferResult> occlusionBufferJob;
    struct OcclusionBufferFence
    {
        std::future<OcclusionBufferResult>& job;
        ~OcclusionBufferFence() { if (job.valid()) job.wait(); }
    } occlusionBufferFence{occlusionBufferJob};
    // Scene setting (Properties > Visibility); the env flag overrides it for runs.
    const bool occlusionBufferEnabled = ReadEnvFlag("ENGINE_VISIBILITY_OCCLUSION_BUFFER",
        FrameSettings().cpuOcclusionCulling);
    const glm::vec2 occlusionProjectionScale(std::abs(proj[0][0]), std::abs(proj[1][1]));
    const float occlusionAspect = static_cast<float>(std::max(1u, viewportWidth)) /
        static_cast<float>(std::max(1u, viewportHeight));
    // The shadow pass of the same camera runs first and knows this view, so
    // it starts the camera's buffer (see EarlyCameraOcclusion); the camera
    // pass adopts it when the view is bit-identical, else builds its own.
    const bool cameraOcclusionView = !editorDrawsAll && !mode2D;
    // The CPU occlusion buffer ignores the TAA jitter: a sub-pixel shift is
    // below its resolution, and the jittered matrix never matched the early
    // buffer the shadow pass started (unjittered), so every TAA frame
    // rasterised the buffer twice (2026-12-05: +2.5 ms recording, Vulkan).
    const glm::mat4 occlusionViewProjection = proj * view;
    // An early job (frame preparation's or the shadow pass's) for exactly this view.
    const auto earlyMatches = [&](const glm::mat4& matrix)
    {
        const auto& early = earlyOcclusion;
        return early.job.valid() && early.camera == cam && early.serial == instanceSerial &&
            early.items == frameRenderItems.data() && early.itemCount == frameRenderItems.size() &&
            early.width == viewportWidth && early.height == viewportHeight &&
            std::memcmp(&early.viewProjection, &matrix, sizeof(matrix)) == 0;
    };
    if (!shadowOnly)
    {
        // Another camera's early job stays for that camera's pass.
        std::unique_lock<std::recursive_mutex> earlyLock(m_earlyCameraOcclusionMutex);
        if (earlyOcclusion.job.valid() && earlyOcclusion.camera == cam)
        {
            const bool adopt = useTerrainOcclusion && occlusionBufferEnabled && earlyMatches(occlusionViewProjection);
            auto early = std::move(earlyOcclusion);
            earlyOcclusion = {};
            if (early.superseded.valid()) early.superseded.wait();
            if (adopt) occlusionBufferJob = std::move(early.job);
            else early.job.wait();
        }
        earlyLock.unlock();
        // Frame preparation starts the next frame's buffer for this view when
        // the view is plainly the camera's own (StartPreparedCameraOcclusion).
        {
            std::lock_guard<std::mutex> lock(m_preparedCameraOcclusionViewMutex);
            m_preparedCameraOcclusionView = {};
            if (useTerrainOcclusion && occlusionBufferEnabled && cameraOverride == cam &&
                !mode2D)
                m_preparedCameraOcclusionView = {cam, aspect, viewportWidth, viewportHeight};
        }
        // Urgent (JobScheduler::UrgentScope): this pass waits on it shortly.
        Engine::Rendering::RenderJobs::UrgentScope urgentOcclusion;
        if (!occlusionBufferJob.valid() && useTerrainOcclusion && occlusionBufferEnabled)
            occlusionBufferJob = Engine::Rendering::RenderJobs::Get().Submit(
                [this, &frameRenderItems, occlusionViewProjection, occlusionProjectionScale, occlusionAspect]()
                { return BuildCameraOcclusionBuffer(frameRenderItems.data(), frameRenderItems.size(),
                    occlusionViewProjection, occlusionProjectionScale, occlusionAspect); });
    }
    else if (cameraOcclusionView && occlusionBufferEnabled &&
        ReadEnvFlag("ENGINE_EARLY_CAMERA_OCCLUSION", true) && !earlyMatches(viewProjection))
    {
        std::lock_guard<std::recursive_mutex> earlyLock(m_earlyCameraOcclusionMutex);
        JoinEarlyCameraOcclusion(instanceSerial);
        earlyOcclusion.camera = cam;
        earlyOcclusion.serial = instanceSerial;
        earlyOcclusion.items = frameRenderItems.data();
        earlyOcclusion.itemCount = frameRenderItems.size();
        earlyOcclusion.width = viewportWidth;
        earlyOcclusion.height = viewportHeight;
        earlyOcclusion.viewProjection = viewProjection;
        Engine::Rendering::RenderJobs::UrgentScope urgentOcclusion;
        earlyOcclusion.job = Engine::Rendering::RenderJobs::Get().Submit(
            [this, items = frameRenderItems.data(), count = frameRenderItems.size(),
                viewProjection, occlusionProjectionScale, occlusionAspect]()
            { return BuildCameraOcclusionBuffer(items, count, viewProjection,
                occlusionProjectionScale, occlusionAspect); });
    }
    // Ground cover with a detail level per placement (Mesh::perPlacementLod):
    // geometryFade.w 6 (7 with screen coverage) tells Object.hlsl to fade each
    // placement by its own distance and take the level from the draw flags;
    // the same draws set the per-placement bit for InstanceCull.hlsl below.
    // A tile still fading in (w = 2 + visibility below 3) stays per placement
    // too, with its visibility in w = 6 + 0.4 * (1 - visibility) (6 fully
    // visible; Object.hlsl GroundCoverVisibility): the cull takes the
    // per-placement mode for a whole batch from its first tile, so a far tile
    // fading in at the range edge used to switch every tile of its batch to
    // tile-level bands for the fade (0.35 s), and plants whose own band
    // differed from their tile's vanished and popped back (2026-11-24).
    const auto perPlacementFade = [&](glm::vec4& fade, const Engine::Rendering::MeshDrawConfig::Front* mesh)
    {
        if (!shadowOnly && mesh && mesh->perPlacementLod && mesh->instanced &&
            fade.w >= 2.f && fade.w < 3.5f)
            // Plain distance (6), not screen coverage (7): ground cover
            // distances are authored for the plants as placed, and scaling
            // them by placement size tripled the full-detail plants.
            fade.w = 6.f + .4f * (1.f - std::clamp(fade.w - 2.f, 0.f, 1.f));
    };
    Engine::Rendering::VertexBendData vertexBend;
    if (const auto& captured = nativePacket ? nativePacket->vertexBend : m_frameVertexBend)
        vertexBend = Engine::EngineExtensions::VertexBendSource().select(captured.get(), cameraPosition);
    const auto phaseMark_p3 = std::chrono::steady_clock::now();
    {
        const auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
        static const bool setupLog = std::getenv("ENGINE_RENDER_PHASE_LOG") != nullptr;
        if (setupLog && ms(shadowCpuStart, phaseMark_p3) > 3.0)
            std::printf("[RenderSetup] %s: start %.2f, prepare frame %.2f, slots+buffers %.2f, pool begin %.2f, rest %.2f ms (slots %u)\n",
                shadowOnly ? "shadow" : "camera", ms(shadowCpuStart, setupMark_a), ms(setupMark_a, setupMark_b),
                ms(setupMark_b, setupMark_c), ms(setupMark_c, setupMark_d), ms(setupMark_d, phaseMark_p3), requiredObjectSlots);
    }
    // Render phase 3: prepare view lighting, clustered lights, and shadows.
    slowRenderLog.Mark(3);
    Engine::Model::RealtimeShadowSelection shadowSelection{};
    std::array<std::string, 4> cookiePaths{};
    std::array<std::string, 4> iesPaths{};
    if (const auto* constants = RecordingConstants())
        m_frameLightCount = Engine::Rendering::RealtimeLightingPipeline::Select(constants->lights,
            static_cast<Engine::Model::LightData*>(m_lightDataMapped),
            std::min(kMaxLights,
                m_distanceLightingSettings.maximumRealtimeLights),
            &m_realtimeShadowSettings,
            &shadowSelection, &cameraPosition, &cookiePaths, &iesPaths);
    else
        m_frameLightCount = m_realtimeLightingPipeline.CollectLights(m_scene,
            static_cast<Engine::Model::LightData*>(m_lightDataMapped),
            std::min(kMaxLights,
                m_distanceLightingSettings.maximumRealtimeLights),
            &m_realtimeShadowSettings,
            &shadowSelection, &cameraPosition, &cookiePaths, &iesPaths);
    // Physical sky: the sun light passes through the atmosphere before any
    // view lighting, shadow or fog reads it.
    Engine::Rendering::SceneRendererLighting::ApplyPhysicalAtmosphere(*this,
        static_cast<Engine::Model::LightData*>(m_lightDataMapped), m_frameLightCount,
        cameraPosition);
    if (shadowOnly && !shadowSelection.valid)
    {
        m_shadowDebugSnapshot.enabled = m_realtimeShadowSettings.enabled;
        m_lastShadowCpuTiming.scenePreparationMs = shadowElapsedMs(
            shadowCpuStart, std::chrono::steady_clock::now());
        m_lastShadowCpuTiming.totalMs =
            m_lastShadowCpuTiming.scenePreparationMs;
        return;
    }
    auto viewLighting = Engine::Rendering::SceneRendererLighting::ResolveViewLighting(
        *this,
        cameraPosition,
        shadowOnly,
        static_cast<const Engine::Model::LightData*>(m_lightDataMapped),
        m_frameLightCount,
        cookiePaths,
        iesPaths);
    const glm::vec3 terrainSunDirection = viewLighting.terrainSunDirection;
    const glm::vec3 terrainSunRadiance = viewLighting.terrainSunRadiance;
    const int terrainSunIndex = viewLighting.terrainSunIndex;
    const auto photometryTextures = viewLighting.photometryTextures;
    if (!shadowOnly)
        Engine::Rendering::ViewLighting::BindPhotometryTextures(
            context,
            photometryTextures);
    m_shadowDebugSnapshot.enabled = m_realtimeShadowSettings.enabled;

    // Buffers the cluster build replaces: handed to the scene after it.
    std::vector<std::unique_ptr<IGraphicsBuffer>> clusterRetiredBuffers;
    auto clusterLock = LockRecordingShared();   // cluster buffers and scratch
    const auto clusterConfig = Engine::Rendering::ViewLighting::PrepareClusteredLighting(
        m_graphicsProvider,
        view,
        proj,
        cameraProjection.nearPlane, cameraProjection.farPlane,
        viewportWidth,
        viewportHeight,
        static_cast<const Engine::Model::LightData*>(m_lightDataMapped),
        m_frameLightCount,
        m_distanceLightingSettings,
        shadowOnly,
        m_clusterHeaderBuffer,
        m_clusterHeaderMapped,
        m_clusterHeaderCapacity,
        m_clusterLightIndexBuffer,
        m_clusterLightIndexMapped,
        m_clusterLightIndexCapacity,
        m_clusterHeaderScratch,
        m_clusterLightIndexScratch,
        clusterRetiredBuffers,
        m_directionalClusterLayouts,
        &PassTimings().clusterPreparationMs,
        &PassTimings().clusterUploadBytes,
        &PassTimings().clusterCacheHits);
    clusterLock.unlock();
    for (auto& retired : clusterRetiredBuffers) m_scene.QueueRetiredRenderBuffer(std::move(retired));
    RecordFrameUploadBytes(PassTimings().clusterUploadBytes);
    const uint32_t clusterTileSize = std::clamp(m_distanceLightingSettings.clusterTileSize, 16u, 256u);
    const float clusterNear = std::max(0.001f, cameraProjection.nearPlane);
    const float clusterFar = std::max(clusterNear + 0.001f, cameraProjection.farPlane);
    const float clusterLogScale = static_cast<float>(std::clamp(m_distanceLightingSettings.clusterDepthSlices, 1u, 64u)) /
        std::max(std::log2(clusterFar / clusterNear), 0.0001f);
    const bool clusteredLightingEnabled = clusterConfig.enabled;
    const uint32_t clusterTilesX = clusterConfig.clusterTilesX;
    const uint32_t clusterTilesY = clusterConfig.clusterTilesY;
    const uint32_t clusterDepthSlices = clusterConfig.clusterDepthSlices;
    // Grass minimum width (RenderingEffects): one pixel spans
    // depth * grassPixelSize world units in a perspective view.
    const auto antiAliasing = Engine::Rendering::RenderingEffects::Get().Settings().antiAliasing;
    const bool perspectiveView = std::abs(proj[2][3]) > 1e-6f && std::abs(proj[1][1]) > 1e-6f;
    const float grassMinimumPixels = antiAliasing.grassMinimumWidth && perspectiveView
        ? antiAliasing.grassMinimumPixels : 0.f;
    const float grassPixelSize = perspectiveView
        ? 2.f / (std::abs(proj[1][1]) * static_cast<float>(std::max(1u, viewportHeight))) : 0.f;

    if (shadowSelection.valid)
    {
        const uint32_t resolution = std::clamp(static_cast<uint32_t>(
            static_cast<float>(m_realtimeShadowSettings.directionalResolution) *
            shadowSelection.resolutionScale), 256u, 8192u);
        // A third row of tiles holds the refresh blend's spare tiles.
        const uint32_t atlasRows = m_realtimeShadowSettings.directionalCascadeCount > 1u &&
            Engine::Rendering::ShadowRefreshBlend() ? 3u : 2u;
        if (!m_directionalShadowMap ||
            m_directionalShadowResolution != resolution ||
            m_directionalShadowAtlasRows != atlasRows)
        {
            auto* textureFactory = m_graphicsProvider->GetTextureFactory();
            m_directionalShadowAtlasRows = atlasRows;
            m_directionalShadowMap = textureFactory
                ? textureFactory->CreateDepthTexture2D(resolution,
                    atlasRows == 3u ? resolution / 2u * 3u : resolution)
                : nullptr;
            m_directionalShadowResolution = m_directionalShadowMap
                ? resolution : 0u;
            if (m_directionalShadowMap)
                ++m_directionalShadowAllocationGeneration;
            // A new atlas holds nothing: every cascade is drawn again.
            m_directionalShadowCacheValid = false;
        }
        if (!m_directionalShadowMap)
        {
            auto* lights = static_cast<Engine::Model::LightData*>(
                m_lightDataMapped);
            lights[shadowSelection.lightIndex].params.z = -1.f;
            lights[shadowSelection.lightIndex].params.w = 0.f;
            shadowSelection.valid = false;
        }
    }
    // 2D lights after the 3D ones (SceneRendererLights2D.h); a 2D view's lit sprites read them.
    const Light2DFrame& lights2D = FrameLights2D();
    if (mode2D) lights2D.Write(static_cast<Engine::Model::LightData*>(m_lightDataMapped));
    m_lightDataBuffer->FlushMappedWrites();
    RecordFrameUploadBytes(static_cast<uint64_t>(m_frameLightCount) *
        sizeof(Engine::Model::LightData));
    m_shadowDebugSnapshot.hasSelectedLight = shadowSelection.valid;
    m_shadowDebugSnapshot.selectedLight = shadowSelection.stableLightKey;
    m_shadowDebugSnapshot.directionToLight =
        shadowSelection.directionToLight;
    m_shadowDebugSnapshot.atlasResolution = shadowSelection.valid
        ? m_directionalShadowResolution : 0u;
    m_shadowDebugSnapshot.atlasAllocationGeneration =
        m_directionalShadowAllocationGeneration;
    // Display modes belong to the editor scene viewport; runtime/game views
    // pass -1 and use the authored lit path. Diagnostics (benchmark heat
    // captures) may request a mode explicitly for a game camera.
    // A review panel's mode (ScreenCoverage.h GameViewRenderMode) wins over both.
    const int reviewMode = Engine::Rendering::GameViewRenderMode().load(std::memory_order_relaxed);
    const auto renderMode = reviewMode >= 0
        ? static_cast<Engine::Model::SceneRenderMode>(reviewMode)
        : sceneViewRenderMode >= 0
        ? static_cast<Engine::Model::SceneRenderMode>(sceneViewRenderMode)
        : Engine::Model::SceneRenderMode::Lit;
    const bool wireframeMode = renderMode ==
        Engine::Model::SceneRenderMode::Wireframe;
    const bool forceUnlitMode = renderMode ==
        Engine::Model::SceneRenderMode::Unlit;
    // Height fog is a lit-view effect; editor debug views stay unfogged.
    const std::array<glm::vec4, 4> atmosphereFog =
        (!shadowOnly && !mode2D &&
            renderMode == Engine::Model::SceneRenderMode::Lit)
        ? (m_physicalAtmosphereReady && FrameSettings().physicalSky.aerialPerspective
            // Physical sky: its aerial perspective replaces the height fog.
            ? Engine::Rendering::ViewLighting::PackPhysicalAerialPerspective(
                FrameSettings().physicalSky, FrameSettings().atmosphereFog,
                m_physicalToSun, m_physicalSunIlluminance, m_physicalMultipleScattering)
            : Engine::Rendering::ViewLighting::PackAtmosphereFog(
                FrameSettings().atmosphereFog, terrainSunDirection, terrainSunRadiance,
                terrainSunIndex >= 0, FrameElapsedTime()))
        : std::array<glm::vec4, 4>{};
    if (!shadowOnly) m_viewAtmosphereFog = atmosphereFog;
    // Draws are prepared exactly as in Lit mode so the measured CPU cost and
    // the estimated GPU workload describe normal rendering; only the final
    // object records are recolored (see the Performance heat pass below).
    const bool performanceHeatMode = !shadowOnly && renderMode ==
        Engine::Model::SceneRenderMode::Performance;
    const bool detailHeatMode = !shadowOnly && renderMode ==
        Engine::Model::SceneRenderMode::Detail;
    const bool triangleMode = !shadowOnly && renderMode ==
        Engine::Model::SceneRenderMode::Triangles;
    const bool coverageMode = !shadowOnly && renderMode ==
        Engine::Model::SceneRenderMode::Coverage;
    const bool levelMode = !shadowOnly && renderMode ==
        Engine::Model::SceneRenderMode::Levels;
    const bool buildingsMode = !shadowOnly && renderMode ==
        Engine::Model::SceneRenderMode::Buildings;
    // ENGINE_TERRAIN_LEVEL_DEBUG=2: the terrain level colours on odd frames
    // only, so one run captures each view shaded and coloured one frame
    // apart (boundary colour measurements; runs drift ~25 m between them).
    // 3: shaded, level colours, distance (m_levelDistanceDraws) in turn.
    static const int levelCycle = [] {
        const char* value = std::getenv("ENGINE_TERRAIN_LEVEL_DEBUG");
        return value && value[0] == '2' ? 2 : value && value[0] == '3' ? 3 : 0; }();
    const uint64_t levelSerial = levelCycle ? FrameSerial() : 0;
    const bool levelPhase = levelCycle && !shadowOnly && levelSerial % uint64_t(levelCycle) != 0;
    if (!shadowOnly) m_levelDistanceDraws = levelCycle == 3 && levelSerial % 3u == 2u;
    PassLevelDebugDraws() = levelMode || levelPhase;   // terrain draws tag their chunk level
    const auto cascadePreparation = Engine::Rendering::SceneRendererShadows::PrepareDirectionalShadowCascades(
        *this,
        context,
        shadowSelection,
        view,
        cameraPosition,
        quality,
        cam,
        shadowOnly,
        frameRenderItems);
    const auto& mainShadowCascades = cascadePreparation.cascades;
    const auto& directionalShadowDirtyMask = cascadePreparation.dirtyMask;
    const bool renderMainDirectionalShadow = cascadePreparation.renderMainDirectionalShadow;
    const bool preserveDirectionalShadowAtlas = cascadePreparation.preserveDirectionalShadowAtlas;
    const auto& shadowViewProjections = mainShadowCascades.viewProjections;
    const glm::vec4 shadowCascadeSplits = mainShadowCascades.splits;
    const uint32_t shadowCascadeCount = mainShadowCascades.count;
    if (shadowSelection.valid)
    {
        m_shadowDebugSnapshot.atlasResolution =
            m_directionalShadowResolution;
        m_shadowDebugSnapshot.cascadeCount = shadowCascadeCount;
        m_shadowDebugSnapshot.cascadeSplits = shadowCascadeSplits;
        m_shadowDebugSnapshot.cascadeCenters = mainShadowCascades.centers;
        m_shadowDebugSnapshot.cascadeRadii = mainShadowCascades.radii;
    }
    // The split (parallel recording): this frame's lights, shadow map and
    // cascades are settled, so the camera pass may start. It reads the
    // cascade cache, so commit it here rather than after the draws.
    const uint32_t passFrameLightCount = m_frameLightCount;
    if (parallelShadowPass)
    {
        if (shadowSelection.valid && renderMainDirectionalShadow && m_directionalShadowPipeline)
        {
            SceneRendererDirectionalShadowSubmission::CommitCascadeCache(*this, quality,
                m_directionalShadowResolution, mainShadowCascades, shadowCascadeCount,
                directionalShadowDirtyMask, shadowSelection, cameraPosition,
                cascadePreparation.regionMask);
            cascadeCacheCommittedEarly = true;
        }
        shadowPrepared.Fire();
    }

    // The sky and its environment lighting, resolved in preparation (A5).
    const FrameConstants::Sky frameSky = shadowOnly ? FrameConstants::Sky{} : FrameSky();
    const void* const skybox = frameSky.texture;
    // Feed the detail budget the GPU time of the last resolved frame's
    // geometry passes. Stages are exclusive, so they sum without overlap.
    if (!shadowOnly && m_graphicsProvider)
        if (auto* factory = m_graphicsProvider->GetContextFactory())
        {
            auto& budget = Engine::Rendering::DetailBudget::Get();
            // Only ever switch timing on: profilers own switching it off.
            if (budget.Enabled()) factory->SetGpuTimingEnabled(true);
            const auto telemetry = factory->GetFrameTimingTelemetry();
            if (budget.Enabled() && telemetry.gpuTimingsValid)
            {
                using Stage = Engine::Graphics::GpuTimingStage;
                double geometryMs = 0.0;
                for (const Stage stage : { Stage::Shadow, Stage::Terrain, Stage::Grass,
                        Stage::Opaque, Stage::TreeBark, Stage::TreeLeaves,
                        Stage::FoliageDepth })
                    geometryMs += telemetry.gpuMilliseconds[static_cast<size_t>(stage)];
                // Terrain and grass do not change with instanced LOD distances.
                const double fixedMs =
                    telemetry.gpuMilliseconds[static_cast<size_t>(Stage::Terrain)] +
                    telemetry.gpuMilliseconds[static_cast<size_t>(Stage::Grass)];
                budget.ReportGeometryCost(telemetry.gpuSampleId, geometryMs, fixedMs);
            }
            // Hardware simulation (video profiles): a compute pass that adds
            // GPU time, calibrated from its own measured stage time.
            auto& simulation = Engine::Rendering::HardwareSimulation::Get();
            if (context && simulation.GpuLoadMs() > 0.f)
            {
                factory->SetGpuTimingEnabled(true);
                if (telemetry.gpuTimingsValid)
                    simulation.ReportGpuLoad(telemetry.gpuSampleId, telemetry.gpuMilliseconds[
                        static_cast<size_t>(Engine::Graphics::GpuTimingStage::SyntheticLoad)]);
                auto gpuLoadLock = LockRecordingShared();
                if (!m_gpuLoadAttempted)
                {
                    m_gpuLoadAttempted = true;
                    auto shader = m_graphicsProvider->GetShaderCompiler()->CompileFromFile(
                        EngineShaderPath("GpuLoad.hlsl"), "CSMain",
                        Engine::Graphics::IShaderCompiler::CompileProfile::CS_5_0);
                    if (shader)
                        m_gpuLoadPipeline = m_graphicsProvider->GetPipelineStateFactory()->CreateComputePipeline(shader.get());
                    if (auto* buffers = m_graphicsProvider->GetBufferFactory())
                    {
                        std::vector<glm::vec4> seeds(64);
                        for (size_t i = 0; i < seeds.size(); ++i)
                            seeds[i] = glm::vec4(.1f, .2f, .3f, .4f) + static_cast<float>(i) * .01f;
                        m_gpuLoadSeeds = buffers->CreateBuffer(Engine::Graphics::IGraphicsBuffer::Usage::ShaderResource,
                            Engine::Graphics::IGraphicsBuffer::AccessMode::Upload, seeds.size() * sizeof(glm::vec4),
                            seeds.data(), sizeof(glm::vec4));
                        m_gpuLoadSink = buffers->CreateBuffer(Engine::Graphics::IGraphicsBuffer::Usage::StorageBuffer,
                            Engine::Graphics::IGraphicsBuffer::AccessMode::Default, 1024 * sizeof(glm::vec4),
                            nullptr, sizeof(glm::vec4));
                    }
                }
                if (m_gpuLoadPipeline && m_gpuLoadSeeds && m_gpuLoadSink && context->BeginComputePass())
                {
                    struct { uint32_t iterations, padding[3]; } constants{ simulation.GpuIterations(), {} };
                    context->BeginGpuTiming(Engine::Graphics::GpuTimingStage::SyntheticLoad);
                    context->SetComputePipeline(m_gpuLoadPipeline.get());
                    context->SetComputeReadBuffer(m_gpuLoadSeeds.get());
                    context->SetComputeWriteBuffer(m_gpuLoadSink.get());
                    context->SetComputeConstants(&constants, sizeof(constants));
                    // 16k threads: enough to fill a GPU, so time follows the
                    // iteration count.
                    context->DispatchCompute(256);
                    context->StorageBarrier(m_gpuLoadSink.get());
                    context->EndGpuTiming(Engine::Graphics::GpuTimingStage::SyntheticLoad);
                    context->EndComputePass();
                }
            }
        }
    // Clouds march in a compute pass before the sky pass composites them.
    Engine::Rendering::SceneRendererLighting::MarchVolumetricClouds(
        *this, context, view, proj, viewportWidth, viewportHeight, shadowOnly,
        cameraPosition,
        terrainSunIndex >= 0 ? terrainSunDirection : glm::vec3(0.f),
        terrainSunIndex >= 0 ? terrainSunRadiance : glm::vec3(0.f));
    Engine::Rendering::SceneRendererLighting::PrepareSkyboxAndEnvironment(
        *this,
        context,
        view,
        proj,
        viewportWidth,
        viewportHeight,
        shadowOnly,
        cameraPosition,
        atmosphereFog,
        terrainSunIndex >= 0 ? terrainSunDirection : glm::vec3(0.f),
        terrainSunIndex >= 0 ? terrainSunRadiance : glm::vec3(0.f));

    const auto phaseMark_p4 = std::chrono::steady_clock::now();
    // Render phase 4: build the visible, sorted draw candidates.
    slowRenderLog.Mark(4);
    // Opaque and masked materials render first. Blended materials render
    // back-to-front with depth writes disabled. Build the complete view sort
    // key once so the comparator performs field comparisons only.
    // A terrain cell covers its rectangular footprint. Bound the entry and
    // exit of each sightline through that surface; a draw is hidden only when
    // every sightline crosses a nearer cell. Rebuild for each camera position.
    using TerrainFootprint = Engine::Rendering::TerrainFootprint;
    std::vector<TerrainFootprint> terrainBlockers;
    std::vector<TerrainFootprint> solidBlockers;
    const bool terrainOcclusionEnabled = useTerrainOcclusion &&
        ReadEnvFlag("ENGINE_VISIBILITY_TERRAIN_OCCLUSION", true);
    const bool solidOcclusionEnabled = useTerrainOcclusion &&
        ReadEnvFlag("ENGINE_VISIBILITY_SOLID_OCCLUSION", false);
    auto& viewVisibility = shadowOnly
        ? PassTimings().shadowVisibility
        : PassTimings().cameraVisibility;
    viewVisibility.viewIdentity=diagnosticViewIdentity;
    viewVisibility.viewIdentities.push_back({diagnosticViewIdentity,shadowOnly});
    ++viewVisibility.views;
    viewVisibility.frameItems += frameRenderItems.size();
    Engine::Rendering::SceneRendererVisibility::PrepareTerrainOcclusion(
        *this,
        frameRenderItems,
        cameraPosition,
        shadowOnly,
        editorDrawsAll,
        mode2D,
        terrainBlockers,
        solidBlockers);
    // The occlusion buffer job started after the camera matrix; it ran
    // alongside the lighting and shadow-cascade preparation above.
    const auto occlusionWaitStart = RenderClock::now();
    OcclusionBufferResult occlusionResult =
        occlusionBufferJob.valid() ? occlusionBufferJob.get() : OcclusionBufferResult{};
    const std::shared_ptr<const Engine::Rendering::OcclusionBuffer> occlusionBuffer =
        occlusionResult.buffer;
    const double occlusionWaitMs = std::chrono::duration<double, std::milli>(
        RenderClock::now() - occlusionWaitStart).count();
    // The instance cull tests each placement against a GPU copy of the
    // buffer (InstanceCull.hlsl, IsBoxOccluded). Uploaded once per view and
    // shared by every cull dispatch of this view.
    const Engine::Graphics::IGraphicsBuffer* occlusionPyramid = nullptr;
    if (occlusionBuffer && m_graphicsProvider && m_graphicsProvider->GetBufferFactory() &&
        m_graphicsProvider->GetContextFactory() &&
        ReadEnvFlag("ENGINE_VISIBILITY_OCCLUSION_GPU", true))
    {
        auto* contexts = m_graphicsProvider->GetContextFactory();
        const uint32_t frameSlot = FrameSlot();
        const uint64_t frameSerial = FrameSerial();
        if (m_occlusionPyramidRings.size() <= frameSlot)
            m_occlusionPyramidRings.resize(size_t(frameSlot) + 1);
        auto& ring = m_occlusionPyramidRings[frameSlot];
        if (ring.serial != frameSerial) { ring.serial = frameSerial; ring.used = 0; }
        std::vector<float> data;
        occlusionBuffer->SerializeForGpu(data);
        const uint64_t bytes = data.size() * sizeof(float);
        if (ring.used < 4)
        {
            if (ring.buffers.size() <= ring.used) ring.buffers.resize(ring.used + 1);
            auto& buffer = ring.buffers[ring.used];
            if (!buffer || buffer->GetSize() < bytes)
            {
                // Sized for the tallest buffer, so a viewport change rarely reallocates.
                const uint64_t capacity = std::max<uint64_t>(bytes,
                    Engine::Rendering::OcclusionBuffer::GpuFloatCount(512) * sizeof(float));
                buffer = m_graphicsProvider->GetBufferFactory()->CreateBuffer(
                    Engine::Graphics::IGraphicsBuffer::Usage::ShaderResource,
                    Engine::Graphics::IGraphicsBuffer::AccessMode::Upload,
                    capacity, nullptr, sizeof(float));
            }
            if (buffer)
                if (auto* mapped = buffer->Map())
                {
                    std::memcpy(mapped, data.data(), bytes);
                    buffer->FlushMappedWrites(0, bytes);
                    occlusionPyramid = buffer.get();
                    ++ring.used;
                }
        }
    }
    if (!m_occlusionPyramidEmpty && m_graphicsProvider && m_graphicsProvider->GetBufferFactory())
    {
        std::vector<float> empty(Engine::Rendering::OcclusionBuffer::GpuHeaderFloats, 0.f);
        m_occlusionPyramidEmpty = m_graphicsProvider->GetBufferFactory()->CreateBuffer(
            Engine::Graphics::IGraphicsBuffer::Usage::ShaderResource,
            Engine::Graphics::IGraphicsBuffer::AccessMode::Upload,
            empty.size() * sizeof(float), empty.data(), sizeof(float));
    }
    // Last frame's real depth (trees included) when the camera has barely
    // moved: hides placements behind nearer trees, which the CPU pyramid
    // (terrain and mesh occluders only) cannot. Else this frame's CPU one.
    float occlusionMargin = 0.f;
    // Two-phase occlusion (SceneSettings::gpuOcclusionTwoPhase): placement
    // pools test last frame's depth at any move or turn, and what it hides is
    // tested again against this frame's depth before the transparent draws
    // (retests below). Single objects (automatic batches) keep the limits:
    // past them they use this frame's CPU buffer.
    static const char* twoPhaseOverride = std::getenv("ENGINE_GPU_OCCLUSION_TWO_PHASE");
    const bool twoPhaseWanted = !shadowOnly && !editorDrawsAll &&
        (twoPhaseOverride ? twoPhaseOverride[0] != '0' : FrameSettings().gpuOcclusionTwoPhase);
    bool gpuPyramidWithinLimits = false;
    const Engine::Graphics::IGraphicsBuffer* cpuOcclusionPyramid = occlusionPyramid;
    const auto* gpuDepthPyramid = shadowOnly ? nullptr :
        Engine::Rendering::SceneRendererLighting::DepthPyramidForCulling(
            *this, cam, view, viewportWidth, viewportHeight, &occlusionMargin, twoPhaseWanted,
            &gpuPyramidWithinLimits);
    if (gpuDepthPyramid) occlusionPyramid = gpuDepthPyramid;
    const bool twoPhaseOcclusion = twoPhaseWanted && gpuDepthPyramid &&
        ReadEnvFlag("ENGINE_HOIST_CULLS", true) && !std::getenv("ENGINE_OCCLUSION_DEBUG");
    if (!shadowOnly)
    {
        PassTimings().gpuOcclusionUsed = gpuDepthPyramid ? 1u : 0u;
        PassTimings().gpuOcclusionMargin = occlusionMargin;
    }
    const Engine::Graphics::IGraphicsBuffer* cullOcclusion = !shadowOnly && occlusionPyramid
        ? occlusionPyramid : m_occlusionPyramidEmpty.get();
    const int cullOcclusionFlag = !shadowOnly && occlusionPyramid
        ? (!std::getenv("ENGINE_OCCLUSION_DEBUG") ? 4
            : std::atoi(std::getenv("ENGINE_OCCLUSION_DEBUG")) == 2 ? 28 : 12) : 0;
    // Single objects past the move/turn limits: this frame's CPU buffer (or none).
    const Engine::Graphics::IGraphicsBuffer* automaticOcclusion = gpuDepthPyramid && !gpuPyramidWithinLimits
        ? (cpuOcclusionPyramid ? cpuOcclusionPyramid : m_occlusionPyramidEmpty.get()) : cullOcclusion;
    std::atomic<uint32_t> occlusionTested{0}, occlusionHidden{0};
    // Debug: the Detail view paints what occlusion would hide instead of
    // hiding it (ENGINE_OCCLUSION_DEBUG=1).
    const bool occlusionDebug = occlusionBuffer && std::getenv("ENGINE_OCCLUSION_DEBUG") != nullptr;
    std::vector<uint8_t> occlusionMarked(occlusionDebug ? frameRenderItems.size() : 0, 0);
    const bool occlusionMarkAll = occlusionDebug && std::atoi(std::getenv("ENGINE_OCCLUSION_DEBUG")) == 2;
    using VisibleSlotsQuery = Engine::Rendering::RenderSpatialIndex::VisibleSlotsQuery;
    std::future<VisibleSlotsQuery> cameraVisibilityJob;
    struct CameraVisibilityFence
    {
        std::future<VisibleSlotsQuery>& job;
        ~CameraVisibilityFence() { if (job.valid()) job.wait(); }
    } cameraVisibilityFence{cameraVisibilityJob};
    if (terrainOcclusionEnabled || solidOcclusionEnabled)
        cameraVisibilityJob = Engine::Rendering::RenderJobs::Get().Submit(
            [this, viewProjection, instanceSerial] {
                return SpatialIndex(instanceSerial).QueryVisibleSlotsUncached(viewProjection);
            });
    const auto terrainPreparationStart=RenderClock::now();
    PassTimings().startupMs=std::chrono::duration<double,std::milli>(terrainPreparationStart-measurement.start).count();
    PassTimings().terrainPreparationMs=std::chrono::duration<double,std::milli>(RenderClock::now()-terrainPreparationStart).count();
    const auto cullingStart = RenderClock::now();
    const bool useSpatialCandidates = !shadowOnly &&
        !mode2D;
    std::vector<uint32_t> visibleRenderSlots;
    Engine::Rendering::RenderSpatialQueryStatistics spatialQueryStatistics;
    const bool hasPreparedCameraVisibility = cameraVisibilityJob.valid();
    if (hasPreparedCameraVisibility)
    {
        auto query = cameraVisibilityJob.get();
        visibleRenderSlots = std::move(query.slots);
        spatialQueryStatistics = query.statistics;
    }
    else if (useSpatialCandidates)
        visibleRenderSlots = SpatialIndex(instanceSerial).QueryVisibleSlots(viewProjection,
            &spatialQueryStatistics);
    std::vector<uint32_t> candidateFrameItems;
    if (useSpatialCandidates)
    {
        size_t candidateCount = 0;
        for (const uint32_t slot : visibleRenderSlots)
            if (size_t(slot) + 1u < frameItemSlotOffsets.size())
                candidateCount += frameItemSlotOffsets[size_t(slot) + 1u] -
                    frameItemSlotOffsets[slot];
        candidateFrameItems.reserve(candidateCount);
        for (const uint32_t slot : visibleRenderSlots)
        {
            if (size_t(slot) + 1u >= frameItemSlotOffsets.size()) continue;
            const auto first = frameItemSlotOffsets[slot];
            const auto last = frameItemSlotOffsets[size_t(slot) + 1u];
            candidateFrameItems.insert(candidateFrameItems.end(),
                frameItemSlotIndices.begin() + first,
                frameItemSlotIndices.begin() + last);
        }
    }
    PassTimings().visibilityCandidates += useSpatialCandidates
        ? candidateFrameItems.size() : frameRenderItems.size();
    viewVisibility.candidateItems += useSpatialCandidates
        ? candidateFrameItems.size() : frameRenderItems.size();
    viewVisibility.visibleSlots += spatialQueryStatistics.visibleSlots;
    viewVisibility.bvhNodesVisited += spatialQueryStatistics.nodesVisited;
    viewVisibility.bvhBoundsTested += spatialQueryStatistics.boundsTested;
    const auto hiddenByTerrain = [&](const FrameRenderItem& item)
    {
        if (!terrainOcclusionEnabled || !item.terrainSurface)
            return false;
        return Engine::Rendering::SceneRendererVisibility::HiddenByTerrain(
            item, cameraPosition, terrainBlockers);
    };
    const auto hiddenBySolid = [&](const FrameRenderItem& item)
    {
        if (!item.mesh || item.blended || item.spriteLike || !item.hasBounds)
            return false;
        if (solidOcclusionEnabled && Engine::Rendering::SceneRendererVisibility::HiddenBySolid(
            item, cameraPosition, solidBlockers))
            return true;
        // Skinned, morphing and offset surfaces may leave their bounds.
        if (!occlusionBuffer || item.skinJointCount || item.hasMorphTargets ||
            item.hasSurfaceOffsets || item.belongsToPreview)
            return false;
        const auto bounds = Engine::Rendering::TransformBounds(
            item.boundsMinimum, item.boundsMaximum, item.world);
        occlusionTested.fetch_add(1, std::memory_order_relaxed);
        // ENGINE_OCCLUSION_DEBUG=2 is the overlay's control: mark everything tested.
        if (!occlusionMarkAll && !occlusionBuffer->IsBoxHidden(bounds.minimum, bounds.maximum)) return false;
        occlusionHidden.fetch_add(1, std::memory_order_relaxed);
        if (occlusionDebug)
        {
            const size_t index = static_cast<size_t>(&item - frameRenderItems.data());
            if (index < occlusionMarked.size()) occlusionMarked[index] = 1;
            return false;
        }
        return true;
    };
    auto visibilityState = Engine::Rendering::SceneRendererViewPreparation::PrepareVisibleSet(
        *this,
        frameRenderItems,
        candidateFrameItems,
        useSpatialCandidates,
        cameraPosition,
        shadowOnly,
        includeEditorVisuals,
        mode2D,
        hiddenByTerrain,
        hiddenBySolid,
        [viewProjection](const FrameRenderItem& item, const glm::mat4& itemWorld)
        {
            return Engine::Rendering::SceneRendererViewPreparation::IsOutsideViewFrustum(
                item, itemWorld, viewProjection);
        },
        [cameraPosition](const FrameRenderItem& item, const glm::mat4& itemWorld)
        {
            return Engine::Rendering::SceneRendererViewPreparation::ComputeNearestLightingDistanceSquared(
                item, itemWorld, cameraPosition);
        });
    auto& renderObjects = shadowOnly ? m_shadowViewRenderItemScratch : m_viewRenderItemScratch;
    renderObjects = std::move(visibilityState.renderObjects);
    PassTimings().visibilityAccepted += renderObjects.size();
    viewVisibility.acceptedItems += renderObjects.size();
    // Visibility funnel (RenderVisibilityFunnel): ordinary meshes of the
    // camera view, one count per object (its LOD 0 entry) at full detail.
    if (!shadowOnly)
    {
        auto& funnel = PassTimings().visibilityFunnel;
        const auto candidateCount = useSpatialCandidates
            ? candidateFrameItems.size() : frameRenderItems.size();
        for (const auto& item : frameRenderItems)
            if (IsFunnelMesh(item)) funnel.meshTotal.Add(1, FunnelMeshTriangles(item));
        // Left out by the spatial index: everything not a candidate.
        RenderVisibilityFunnel::Count candidates;
        for (size_t candidate = 0; candidate < candidateCount; ++candidate)
        {
            const auto& item = frameRenderItems[useSpatialCandidates
                ? candidateFrameItems[candidate] : candidate];
            if (!IsFunnelMesh(item)) continue;
            const uint64_t triangles = FunnelMeshTriangles(item);
            candidates.Add(1, triangles);
            if (candidate < visibilityState.outsideRejected.size() && visibilityState.outsideRejected[candidate])
                funnel.meshOutsideView.Add(1, triangles);
            else if (candidate < visibilityState.solidRejected.size() && visibilityState.solidRejected[candidate])
                funnel.meshOccluded.Add(1, triangles);
        }
        if (funnel.meshTotal.objects >= candidates.objects && funnel.meshTotal.triangles >= candidates.triangles)
            funnel.meshOutsideView.Add(funnel.meshTotal.objects - candidates.objects,
                funnel.meshTotal.triangles - candidates.triangles);
    }
    static const bool traceLayer = TraceEnabled();
    if (traceLayer && !shadowOnly)
    {
        const uint64_t serial = FrameSerial();
        PassTimings().traceSerial = serial;
        // Readbacks land when their slot comes round (two frames later).
        if (serial > 3) Engine::Rendering::VisibilityMonitor::Get().Flush(serial - 3);
        for (const auto& item : frameRenderItems)
            PassTimings().traceItems += TracedObject(item.object);
        for (const auto& item : renderObjects)
            PassTimings().traceVisible += TracedObject(item.source->object);
    }
    PassTerrainOcclusionCulled() += visibilityState.terrainOcclusionCulled;
    PassTimings().terrainOcclusionRejected +=
        visibilityState.terrainOcclusionCulled;
    PassTimings().solidOcclusionRejected +=
        visibilityState.solidOcclusionCulled;
    if (occlusionBuffer)
    {
        Engine::Rendering::OcclusionBuffer::FrameStatistics frame;
        const auto& built = occlusionBuffer->GetStatistics();
        frame.occluders = built.occluders;
        frame.triangles = built.triangles;
        frame.rasterizedTriangles = built.rasterizedTriangles;
        frame.skippedOccluders = built.skippedOccluders;
        frame.meshOccluders = occlusionResult.meshOccluders;
        frame.reused = occlusionResult.reused;
        // A reused buffer cost only the job's key comparison this frame.
        frame.buildMilliseconds = occlusionResult.reused
            ? occlusionResult.jobMilliseconds : built.buildMilliseconds;
        frame.waitMilliseconds = occlusionWaitMs;
        frame.tested = occlusionTested.load(std::memory_order_relaxed);
        frame.hidden = occlusionHidden.load(std::memory_order_relaxed);
        Engine::Rendering::OcclusionBuffer::PublishFrameStatistics(frame);
    }
    const auto sortingStart = RenderClock::now();
    PassTimings().cullingMs = std::chrono::duration<double,std::milli>(sortingStart-cullingStart).count();
    std::future<void> sortJob;
    if (renderObjects.size() >= 128)
        sortJob = Engine::Rendering::RenderJobs::Get().Submit(
            [&renderObjects, editorMode2D = mode2D]()
            {
                Engine::Rendering::SceneRendererViewPreparation::SortViewItems(
                    renderObjects, editorMode2D);
            });
    else
        Engine::Rendering::SceneRendererViewPreparation::SortViewItems(
            renderObjects, mode2D);
    // Light probes as the frame was prepared (the packet's), or read now on
    // the immediate paths.
    Engine::Components::LightProbeSnapshot liveProbes;
    const Engine::Components::LightProbeSnapshot* probeSnapshot = &liveProbes;
    if (const auto* constants = RecordingConstants()) probeSnapshot = &constants->probes;
    else liveProbes.Capture(m_scene);
    const bool hasSceneLightProbeContributors = probeSnapshot->contributors;
    if (sortJob.valid()) sortJob.get();

    PassTimings().sortingMs = std::chrono::duration<double,std::milli>(RenderClock::now()-sortingStart).count();
    const auto occlusionStart=RenderClock::now();
    const auto phaseMark_p5 = std::chrono::steady_clock::now();
    // Render phase 5: prepare per-object draws and their material records.
    slowRenderLog.Mark(5);
    // Occlusion results are deliberately tied to the exact camera and scene
    // transforms that produced them. Any movement restores all objects to the
    // visible state; the backend consumes only completed GPU query results and
    // never stalls this frame waiting for an answer.
    const uint64_t occlusionSignature =
        Engine::Rendering::SceneRendererViewPreparation::BuildOcclusionSignature(
            renderObjects, viewProjection);
    const uint64_t occlusionViewId =
        static_cast<uint64_t>(reinterpret_cast<uintptr_t>(this)) ^
        (static_cast<uint64_t>(reinterpret_cast<uintptr_t>(cam)) << 1u);
    const bool occlusionQueriesEnabled = context->BeginOcclusionFrame(
        occlusionViewId, occlusionSignature);

    PassTimings().occlusionMs=std::chrono::duration<double,std::milli>(RenderClock::now()-occlusionStart).count();
    // Shadow maps need less geometry than the camera color pass. Keep the
    // per-placement culling bands and pixel dither bands on the same policy,
    // including independently authored instance LOD bands.
    // Distance-faded LOD records (w >= 2) carry their switch distances in
    // y and z; other modes pass through unchanged.
    const auto scaleGeometryFade = [](glm::vec4 fade, float scale)
    {
        if (fade.w >= 2.f) { fade.y *= scale; fade.z *= scale; }
        return fade;
    };
    const auto scaledShadowLodDistances = [&](const glm::vec2 distances)
    {
        return SceneInstanceBatching::ScaleShadowLodDistances(distances, shadowOnly);
    };
    // Draw preparation has been decomposed into the SceneRenderer subsystem.
    // Keep the alias here while the render loop is being gradually migrated.
    using PreparedDraw = Engine::Rendering::PreparedDraw;
    PreparedDrawLease preparedDrawLease;
    std::vector<PreparedDraw>& preparedDraws = preparedDrawLease.draws;
    m_diagnosticOpaqueDepthEqualReady = true;
    preparedDraws.reserve(renderObjects.size());
    // All streamed grass tiles share the same foliage asset and a small set
    // of base pipeline variants. Resolve each variant once per view.
    std::map<std::pair<IPipelineState*, std::string>,
        std::pair<IPipelineState*, std::string>> foliagePipelines;
    TerrainMaterialState terrainMaterialState;

    const auto materialStart = RenderClock::now();
    // Scene texture policy is identical for every draw in this view. Resolve
    // it once; only materials with an explicit override need per-draw work.
    const auto sceneTextureLod = Engine::Model::GraphicsQualitySettings::ResolveTexture(quality, FrameSettings().textureLod);
    const auto sceneAlphaLodParameters = sceneTextureLod.AlphaGpuParameters();
    const auto sceneTextureLodParameters = sceneTextureLod.GpuParameters();
    const auto applyTextureLod = [&](ObjectGPUData& data,
        const MaterialRenderRecord* record)
    {
        if (record && record->overrideTextureLod)
        {
            const auto textureLod = Engine::Model::GraphicsQualitySettings::ResolveTexture(quality, record->textureLod);
            data.alphaLodParams = textureLod.AlphaGpuParameters();
            data.textureLodParams = textureLod.GpuParameters();
        }
        else
        {
            data.alphaLodParams = sceneAlphaLodParameters;
            data.textureLodParams = sceneTextureLodParameters;
        }
        // An impostor's views are already as small as they may get: the
        // distance bias, meant for full-size textures, only blurs them.
        if (record && record->impostorBillboard)
            data.alphaLodParams = data.textureLodParams = glm::vec4(0.f);
        data.viewTextureParams = glm::vec4(viewMipBias, 0.f, 0.f, 0.f);
    };
    double materialPipelineMs = 0.0;
    double materialGeometryBindingMs = 0.0;
    std::vector<PerformanceHeatDrawInput> performanceHeatInputs;
    std::vector<size_t> performanceHeatDraws;
    // Gather the cost model's input at most every 100 ms, while no job runs.
    Engine::Rendering::DetailCostInput detailCostInput;
    std::unordered_map<const Engine::Components::Mesh::InstanceData*, size_t> detailCostGroups;
    std::vector<Engine::Model::ProjectLayer> detailCostLayers;
    bool collectDetailCost = false;
    if (!shadowOnly && !includeEditorVisuals &&
        Engine::Rendering::DetailBudget::Get().Enabled())
    {
        auto& collector = GetDetailCostCollector();
        if (collector.job.valid() &&
            collector.job.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
            Engine::Rendering::DetailBudget::Get().SubmitCostCurve(collector.job.get());
        const auto now = std::chrono::steady_clock::now();
        if (!collector.job.valid() && now - collector.lastLaunch >= std::chrono::milliseconds(100))
        {
            collectDetailCost = true;
            detailCostLayers = Engine::Rendering::DetailBudget::Get().GetLayers();
            detailCostInput.viewProjection = viewProjection;
            detailCostInput.cameraPosition = cameraPosition;
            detailCostInput.viewportWidth = static_cast<float>(detailWidth);
            detailCostInput.viewportHeight = static_cast<float>(detailHeight);
            detailCostInput.occlusion = occlusionBuffer;
            detailCostInput.placementScaleLod = placementCoverageLod;
        }
    }
    // Smallest and largest placement LOD scale of an instanced tile, cached
    // per tile revision (camera views only; shadows never skip bands).
    if (!shadowOnly)
    {
        std::unique_lock<std::recursive_mutex> rangesLock(m_cameraRecordingMutex);
        for (auto it = m_placementLodScaleRanges.begin(); it != m_placementLodScaleRanges.end();)
            if (instanceSerial > it->second.serial && instanceSerial - it->second.serial > 240)
                it = m_placementLodScaleRanges.erase(it);
            else
                ++it;
    }
    const auto placementLodScaleRange = [&](const Engine::Components::Mesh::InstanceData& data)
        -> glm::vec2
    {
        if (!placementCoverageLod) return glm::vec2(1.f);
        std::unique_lock<std::recursive_mutex> rangeLock(m_cameraRecordingMutex);
        auto& range = m_placementLodScaleRanges[data.lodIdentity];
        range.serial = instanceSerial;
        if (range.revision != data.revision)
        {
            range.revision = data.revision;
            range.minimum = range.maximum = 1.f;
            if (!data.transforms.empty())
            {
                range.minimum = Engine::Rendering::MaximumLodCoverageScale;
                range.maximum = Engine::Rendering::MinimumLodCoverageScale;
                for (const auto& transform : data.transforms)
                {
                    const float scale = Engine::Rendering::PlacementLodScale(transform.rows[0]);
                    range.minimum = std::min(range.minimum, scale);
                    range.maximum = std::max(range.maximum, scale);
                }
            }
        }
        return { range.minimum, range.maximum };
    };
    const auto materialDrawLoopStart = RenderClock::now();
    // Most shadow frames refresh only near tiles. Then casters wholly beyond
    // the near cascades (distant forests and terrain, which only the far
    // tile holds) need no draw records at all.
    const bool skipFarOnlyCasters = shadowOnly &&
        mainShadowCascades.hasFarCascade && shadowCascadeCount >= 2u &&
        !directionalShadowDirtyMask[shadowCascadeCount - 1u];
    const float nearCasterRange = skipFarOnlyCasters
        ? shadowCascadeSplits[shadowCascadeCount - 2u] + 64.f : 0.f;
    // ENGINE_RENDER_PHASE_LOG: where the per-draw loop spends its time
    // (filter, setup to material, material and lights, pipeline and rest).
    static const bool loopProfile = std::getenv("ENGINE_RENDER_PHASE_LOG") != nullptr;
    std::array<double, 8> loopSections{};
    std::array<size_t, 8> loopSectionCounts{};
    RenderClock::time_point loopMark{};
    const auto loopSection = [&](size_t section)
    {
        if (!loopProfile) return;
        const auto now = RenderClock::now();
        loopSections[section] += std::chrono::duration<double, std::milli>(now - loopMark).count();
        ++loopSectionCounts[section];
        loopMark = now;
    };
    // ENGINE_WIND_TIME=<seconds> freezes wind at that time, so look
    // captures of different builds or switches compare pixel for pixel.
    static const float fixedWindTime=[]{ const char* v=std::getenv("ENGINE_WIND_TIME"); return v ? float(std::atof(v)) : -1.f; }();
    // ENGINE_WIND_FRAME_STEP=<seconds> advances wind by that much per
    // frame instead of with the clock, so slow captures (saving every
    // frame) see the motion per frame of a real frame rate.
    static const float windFrameStep=[]{ const char* v=std::getenv("ENGINE_WIND_FRAME_STEP"); return v ? float(std::atof(v)) : 0.f; }();
    const float windTime = fixedWindTime>=0.f ? fixedWindTime : windFrameStep>0.f
        ? static_cast<float>(double(m_scene.GetFrameIndex()) * windFrameStep)
        : static_cast<float>(FrameElapsedTime());
    // Retained camera draw records (Frame/RetainedDraws.h): this view's
    // records from its previous pass, while their inputs are unchanged.
    static const bool retainedDrawsEnabled = [] {
        const char* v = std::getenv("ENGINE_RETAINED_DRAWS"); return !(v && v[0] == '0'); }();
    static const bool retainedDrawsVerify = [] {
        const char* v = std::getenv("ENGINE_RETAINED_DRAWS_VERIFY"); return v && v[0] == '1'; }();
    std::unique_lock<std::mutex> retainedLock;
    RetainedDrawView* retainedView = nullptr;
    std::unique_ptr<PreparedDraw> retainedCheck;
    if (retainedDrawsEnabled && !shadowOnly && !includeEditorVisuals &&
        !wireframeMode && !performanceHeatMode)
    {
        if (!m_retainedDraws) m_retainedDraws = std::make_shared<RetainedDrawCache>();
        retainedLock = std::unique_lock<std::mutex>(m_retainedDraws->mutex, std::try_to_lock);
        if (retainedLock.owns_lock())
        {
            RetainedViewSignature signature{};
            size_t field = 0;
            const auto put = [&](uint64_t value) { signature[field++] = value; };
            const auto putFloat = [&](float value) { uint32_t bits = 0; std::memcpy(&bits, &value, 4); put(bits); };
            const auto putPointer = [&](const void* pointer) { put(reinterpret_cast<uintptr_t>(pointer)); };
            putFloat(FrameSettings().ambientColor.x);
            putFloat(FrameSettings().ambientColor.y);
            putFloat(FrameSettings().ambientColor.z);
            putFloat(FrameSettings().hdriLightingEnabled && skybox ? 1.f : 0.f);
            putFloat(FrameSettings().hdriIntensity);
            putFloat(FrameSettings().hdriExposure);
            putFloat(FrameSettings().hdriRotation);
            putPointer(frameSky.environment.get());
            putPointer(frameSky.environmentSpecular);
            putPointer(m_brdfIntegrationLut.get());
            putPointer(m_emptyMorphDeltaBuffer.get());
            putPointer(m_emptyMorphWeightBuffer.get());
            put((forceUnlitMode ? 1u : 0u) | (shadowSelection.valid ? 2u : 0u) |
                (m_diagnosticOpaqueDepthEqual ? 4u : 0u));
            auto& view = m_retainedDraws->views[cam];
            if (view.signature != signature)
            {
                view.draws.clear();
                view.signature = signature;
            }
            ++view.pass;
            // Objects that left the view (or the scene) drop out after a few passes.
            if ((view.pass & 63u) == 0u)
                for (auto it = view.draws.begin(); it != view.draws.end();)
                    if (it->second.lastPass + 4u < view.pass) it = view.draws.erase(it); else ++it;
            if (retainedDrawsVerify) retainedCheck = std::make_unique<PreparedDraw>();
            retainedView = &view;
        }
    }
    // The per-item body. Serial (fastOut null): appends the item's draw to
    // preparedDraws, if any. Fast (on workers): rejects the item (0), writes
    // its retained record to *fastOut (1), or leaves it to the serial run
    // (2) when it needs a rebuild or touches state only that run may write.
    std::mutex fastPipelineMutex;
    // Receiver counts of the draws workers finish (added in order below).
    std::atomic<uint32_t> fastBakedReceivers{0}, fastDynamicReceivers{0};
    // Where a serial run appends its draw (preparedDraws, or a scratch list
    // when the fast path places the draws afterwards).
    std::vector<PreparedDraw>* drawTarget = &preparedDraws;
    const auto prepareItem = [&](const ViewRenderItem& sortedItem, PreparedDraw* fastOut) -> int
    {
        const bool fastOnly = fastOut != nullptr;
        const auto section = [&](size_t index) { if (!fastOnly) loopSection(index); };
        if (loopProfile && !fastOnly) loopMark = RenderClock::now();
        const auto drawPreparationStart = performanceHeatMode
            ? RenderClock::now() : RenderClock::time_point{};
        // Reject candidates that cannot contribute to this camera or shadow view.
        const FrameRenderItem* renderItem = sortedItem.source;
        uint32_t slot=renderItem->objectSlot;
        Engine::Core::Object* obj = renderItem->object;
        // Identity only (keys, dumps, the serial run's caches): what this body
        // reads of the mesh is the item's MeshDrawConfig and MeshRenderState
        // (plan B2: phases 1-5 read only the packet).
        Engine::Components::Mesh* mesh = renderItem->mesh;
        const auto& meshConfig = renderItem->meshConfig;
        const auto& mf = meshConfig.front;
        const Engine::Components::MeshRenderState* const meshState = renderItem->meshState;
        const bool fixedShadowBand = shadowOnly && mesh &&
            mf.fixedShadowLodBand>=0;
        if (mesh)
        {
            if (!shadowOnly && (mf.shadowProxyOnly ||
                (renderItem->materialRecord && renderItem->materialRecord->shadowCasterOnly))) return 0;
            if (shadowOnly && mf.dedicatedShadowProxy &&
                !mf.shadowProxyOnly) return 0;
            if(fixedShadowBand && meshConfig.instanceLodBand>=0 &&
                meshConfig.instanceLodBand!=mf.fixedShadowLodBand &&
                !mf.farShadowCaster) return 0;
            // Non-casters and casters out of their own range fail the
            // castsShadow test below anyway (budgets only shorten ranges);
            // reject them before any per-draw preparation.
            if (shadowOnly && (!renderItem->castsShadows || (sortedItem.blended && !renderItem->blendedCaster)))
                return 0;
            if (shadowOnly && renderItem->shadowCasterFade.x > 0.f && meshConfig.hasBounds)
            {
                const float range = renderItem->shadowCasterFade.x * quality.shadows;
                const auto bounds = Engine::Rendering::TransformBounds(
                    meshConfig.boundsMinimum, meshConfig.boundsMaximum, renderItem->world);
                const auto delta = glm::clamp(cameraPosition, bounds.minimum,
                    bounds.maximum) - cameraPosition;
                if (glm::dot(delta, delta) > range * range) return 0;
            }
            // Only explicitly instanced tiles and terrain: ordinary objects
            // join automatic batches, whose shared per-frame state must see
            // the same shadow membership every frame.
            if (skipFarOnlyCasters && meshConfig.hasBounds &&
                (mf.instanced || renderItem->terrainSurface))
            {
                if (mf.farShadowCaster && mf.farShadowMinDistance >= nearCasterRange)
                    return 0;
                const auto bounds = Engine::Rendering::TransformBounds(
                    meshConfig.boundsMinimum, meshConfig.boundsMaximum, renderItem->world);
                const auto delta = glm::clamp(cameraPosition, bounds.minimum,
                    bounds.maximum) - cameraPosition;
                if (glm::dot(delta, delta) > nearCasterRange * nearCasterRange)
                    return 0;
            }
        }
        if (!shadowOnly && mesh && meshConfig.hasBounds && (quality.viewDistance < 1.f || quality.vegetation < 1.f)) {
            const auto bounds = Engine::Rendering::TransformBounds(meshConfig.boundsMinimum, meshConfig.boundsMaximum, renderItem->world);
            const auto delta = glm::clamp(cameraPosition, bounds.minimum, bounds.maximum) - cameraPosition;
            const bool deforming = meshConfig.deformationBoundsPadding > 0.f;
            // Fair visibility: vegetation reaches as far on every quality setting.
            const float range = cameraProjection.farPlane * quality.viewDistance *
                (deforming && !Engine::Rendering::FairVisibilityLod() ? quality.vegetation : 1.f);
            if (glm::dot(delta, delta) > range * range) return 0;
        }
        // Every LOD distance of this draw (GPU cull, per-pixel bands, CPU
        // selection) scales by the quality setting, the object's project
        // layer (which the detail budget adjusts to hold its GPU budget) and
        // the view's screen coverage, so detail goes where it shows.
        // Fair visibility drops the quality setting too (ScreenCoverage.h).
        const float lodQuality = Engine::Rendering::FairVisibilityLod() ? 1.f : quality.geometry;
        // LOD priority (Rendering/LodPriority.h): distances an object or its
        // layer pinned are only ever pushed out by these.
        const float lodScale = Engine::Rendering::LodPriority::SceneScale(lodQuality * viewCoverageScale *
            Engine::Rendering::DetailBudget::Get().LayerLodScale(renderItem->objectLayer),
            mesh && (mf.ownLodDistances || mf.lodDetailPinned));
        // The item's prepared instance data (MeshRenderState), null when not instanced.
        Engine::Components::Mesh::InstanceData* const instanceData =
            meshState ? meshState->geometry.instanceData.get() : nullptr;
        // Every visible LOD band of an instanced tile feeds the cost model
        // with its unscaled distance range and triangle count. Bands of one
        // tile share placements, so they share one group.
        if (collectDetailCost && mesh && meshConfig.instanceLodBand >= 0 && mf.instanced &&
            instanceData && mf.hasInstanceSource && mf.sourceHasBounds)
        {
            const auto* data = instanceData;
            const auto [found, inserted] = detailCostGroups.try_emplace(data, detailCostInput.groups.size());
            if (inserted)
            {
                auto& group = detailCostInput.groups.emplace_back();
                group.world = renderItem->world;
                group.localCenter = (mf.sourceBoundsMinimum + mf.sourceBoundsMaximum) * .5f;
                group.localRadius = glm::length(mf.sourceBoundsMaximum - mf.sourceBoundsMinimum) * .5f;
                const int layer = renderItem->objectLayer;
                group.weight = layer >= 0 && static_cast<size_t>(layer) < detailCostLayers.size()
                    ? std::max(0.f, detailCostLayers[static_cast<size_t>(layer)].budgetWeight) : 1.f;
                // Foliage lets about half the view through.
                group.opacity = mf.foliageWindStrength > 0.f ? .5f : 1.f;
                static_assert(sizeof(Engine::Rendering::DetailCostInput::Rows) ==
                    sizeof(Engine::Components::Mesh::InstanceTransform));
                auto& collector = GetDetailCostCollector();
                auto& snapshot = collector.snapshots[data->lodIdentity];
                if (!snapshot.transforms || snapshot.revision != data->revision ||
                    snapshot.transforms->size() != data->transforms.size())
                {
                    auto copy = std::make_shared<std::vector<Engine::Rendering::DetailCostInput::Rows>>(
                        data->transforms.size());
                    if (!data->transforms.empty())
                        std::memcpy(copy->data(), data->transforms.data(),
                            data->transforms.size() * sizeof(Engine::Components::Mesh::InstanceTransform));
                    snapshot.transforms = std::move(copy);
                    snapshot.revision = data->revision;
                }
                snapshot.launch = collector.launch;
                group.transforms = snapshot.transforms;
            }
            const glm::vec2 distances = mf.instanceLodDistances * quality.geometry * viewCoverageScale;
            const int band = meshConfig.instanceLodBand;
            Engine::Rendering::DetailCostInput::Band costBand;
            costBand.start = band == 0 ? 0.f : band == 1 ? distances.x : distances.y;
            costBand.end = band == 0 ? distances.x : band == 1 ? distances.y : 1.e20f;
            if (mf.instanceLodDistances.y >= 1.e19f && band == 1) costBand.end = 1.e20f;
            const uint32_t elements = mf.indexCount ? mf.indexCount : mf.vertexCount;
            costBand.triangles = elements / 3.0;
            detailCostInput.groups[found->second].bands.push_back(costBand);
        }
        // Instanced LOD bands pick their pixels by world distance (Object.hlsl,
        // dither under 0.5 m), so a band whose distance range misses the
        // block's bounds draws nothing. Skipping it here saves recording the
        // near bands of every distant forest block.
        if (!shadowOnly && mesh && meshConfig.instanceLodBand >= 0 &&
            meshConfig.hasBounds)
        {
            const auto bounds = Engine::Rendering::TransformBounds(
                meshConfig.boundsMinimum, meshConfig.boundsMaximum, renderItem->world);
            const glm::vec3 nearest = glm::clamp(cameraPosition,
                bounds.minimum, bounds.maximum) - cameraPosition;
            const glm::vec3 farthest = glm::max(glm::abs(bounds.minimum - cameraPosition),
                glm::abs(bounds.maximum - cameraPosition));
            const float nearDistance = glm::length(nearest);
            const float farDistance = glm::length(farthest);
            // Covers the per-tree dissolve either side of a switch
            // (InstanceLodFadeWidth in Object.hlsl: 6 m, or wider while the
            // camera moves, lodFadeFraction), in placement-scaled distance.
            // A fixed 6.5 m skipped a block's incoming or outgoing band inside
            // the widened dissolve: its trees lost that band's pixels and
            // vanished mid-transition when moving fast (user, 2026-11-27).
            glm::vec2 scales(1.f);
            if (instanceData && fastOnly)
            {
                // Workers read the cache without the recording mutex (the
                // shadow pass holds it, and nothing writes the cache while
                // they run); a missing or stale entry is the serial run's.
                const auto* data = instanceData;
                if (placementCoverageLod)
                {
                    const auto found = m_placementLodScaleRanges.find(data->lodIdentity);
                    if (found == m_placementLodScaleRanges.end() || found->second.revision != data->revision)
                        return 2;
                    // Every worker using this entry stores the same serial.
                    found->second.serial = instanceSerial;
                    scales = { found->second.minimum, found->second.maximum };
                }
            }
            else if (instanceData)
                scales = placementLodScaleRange(*instanceData);
            const glm::vec2 band = mf.instanceLodDistances * lodScale;
            const float margin = (std::max(6.f, lodFadeHalf(std::max(band.x, band.y))) + .5f) * scales.y;
            const int lod = meshConfig.instanceLodBand;
            // A placement scaled by s keeps a band out to s times its distance.
            const float bandStart = (lod == 0 ? 0.f : lod == 1 ? band.x : band.y) * scales.x;
            const float bandEnd = lod == 0 ? band.x * scales.y : lod == 1 ? band.y * scales.y : 1.e30f;
            if (reviewLod >= 0.f)
            {
                if (!Engine::Rendering::ReviewBandVisible(lod, reviewLod,
                    mf.instanceLodDistances.y >= 1.e19f ? 1 : 2)) return 0;
            }
            else if (nearDistance > bandEnd + margin || farDistance < bandStart - margin)
                return 0;
        }
        // A sprite or a tilemap chunk: Sprite.hlsl.
        const bool sprite = renderItem->spriteLike;
        // The material is identity only (retained keys, caches); what recording
        // reads of it comes from its prepared record (A5).
        Engine::Components::Material* mat = renderItem->material;
        const MaterialRenderRecord* const record = renderItem->materialRecord;
        // Copied in preparation (RefreshFrameItemValues).
        const auto& baked = renderItem->baked;
        const bool belongsToPreview = renderItem->belongsToPreview;
        const bool isPreview = belongsToPreview;
        // Resolve one compact lighting policy for material, shadow, and size gates.
        const bool bakedStaticReceiver = baked.valid;
        const auto lightingPolicy =
            SceneRendererDrawPreparation::ResolveLightingPolicy(
                m_distanceLightingSettings,
                sortedItem.lightingDistanceSquared, bakedStaticReceiver);
        const auto* lightingBand = lightingPolicy.band;
        const bool beyondLightingDistance = lightingPolicy.beyondMaximumDistance;
        const bool allowNormalMapping = lightingPolicy.allowNormalMapping;
        const bool allowParallaxMapping = lightingPolicy.allowParallaxMapping;
        const bool allowSubsurfaceScattering =
            lightingPolicy.allowSubsurfaceScattering;
        const bool allowEnvironmentDiffuse = lightingPolicy.allowEnvironmentDiffuse;
        const bool allowReflections = lightingPolicy.allowReflections;
        const bool allowRealtimeShadows = lightingPolicy.allowRealtimeShadows;
        if (SceneRendererDrawPreparation::IsBelowProjectedSizeThreshold(
            sortedItem, mesh, sprite, belongsToPreview, shadowOnly,
            cam, viewportHeight, lightingPolicy.minimumProjectedPixels))
            return 0;

        // A valid bake owns receiver shading, but the object can still cast
        // real-time shadows onto dynamic receivers.
        // Fast mode counts its draws when they are merged in order.
        if (fastOnly) {}
        else if (bakedStaticReceiver)
            ++m_shadowDebugSnapshot.bakedReceiverCount;
        else
            ++m_shadowDebugSnapshot.dynamicReceiverCount;
        // Steps both a rebuilt and a retained record run (Frame/RetainedDraws.h).
        // Caster range, and whether the draw casts within it this frame.
        const auto shadowCasterRange = [&](bool& castsShadow)
        {
            glm::vec2 casterFade=renderItem->shadowCasterFade * quality.shadows;
            if(mesh && renderItem->meshConfig.usesGrassShadowBudget)
            {
                const float budget=std::max(0.f,m_realtimeShadowSettings.grassCasterDistance);
                if(budget<=0.f) castsShadow=false;
                else if(casterFade.x<=0.f || budget<casterFade.x) casterFade.x=budget;
            }
            // Not an impostor: a square is cheap to cast, and fading it out at the
            // leaves' distance dotted its shadow with holes.
            else if(mesh && mf.foliageWindStrength>0.f &&
                !(renderItem->materialRecord && renderItem->materialRecord->impostorBillboard))
            {
                // ENGINE_FOLIAGE_CASTER_DISTANCE=<m> overrides it for A/B runs.
                static const float foliageOverride=[]{ const char* v=std::getenv("ENGINE_FOLIAGE_CASTER_DISTANCE"); return v ? float(std::atof(v)) : -1.f; }();
                const float budget=std::max(0.f,foliageOverride>=0.f ? foliageOverride : m_realtimeShadowSettings.foliageCasterDistance);
                if(budget<=0.f) castsShadow=false;
                else if(casterFade.x<=0.f || budget<casterFade.x) casterFade.x=budget;
            }
            if(castsShadow && casterFade.x>0.f && meshConfig.hasBounds)
            {
                const auto bounds=Engine::Rendering::TransformBounds(meshConfig.boundsMinimum,meshConfig.boundsMaximum,renderItem->world);
                const auto delta=glm::clamp(cameraPosition,bounds.minimum,bounds.maximum)-cameraPosition;
                castsShadow=glm::dot(delta,delta)<=casterFade.x*casterFade.x;
            }
            return casterFade;
        };
        // The view's sun shadow receiver constants.
        const auto applyShadowReceiver = [&](PreparedDraw& draw)
        {
            ObjectGPUData& objectData = draw.objectData;
            std::copy(shadowViewProjections.begin(),
                shadowViewProjections.end(), objectData.shadowViewProjections);
            objectData.shadowParams = {
                shadowSelection.depthBias,
                shadowSelection.normalBias,
                allowRealtimeShadows ? 1.f : 0.f,
                static_cast<float>(std::min(
                    std::min(m_realtimeShadowSettings.pcfRadius,
                        lightingBand
                            ? lightingBand->maximumShadowPcfRadius : 4u),
                    static_cast<uint32_t>(std::round(4.f * quality.shadows *
                        shadowSelection.filterScale)))) };
            // Quality that takes the filter away takes the soft shadows too.
            objectData.softShadow = {
                objectData.shadowParams.w > 0.f && shadowSelection.softAngle > 0.f
                    ? std::tan(glm::radians(shadowSelection.softAngle * .5f)) : 0.f,
                static_cast<float>(m_realtimeShadowSettings.softBlockerTaps),
                static_cast<float>(m_realtimeShadowSettings.softFilterTaps),
                m_realtimeShadowSettings.softMaximumRadius };
            objectData.shadowCascadeSplits = shadowCascadeSplits;
            objectData.shadowCascadeData = mainShadowCascades.data;
            // Terrain patches are subdivisions of one continuous surface.
            // Applying an object-level lighting band to each patch creates
            // chunk-shaped shadow cutoffs even though the cascade already
            // performs a smooth per-pixel distance fade.
            // Distant tiles (terrain batches) count as terrain here too.
            objectData.shadowCascadeData.w *=
                draw.terrain || draw.terrainCell
                ? 1.f
                : (lightingBand
                    ? std::clamp(lightingBand->shadowDistanceScale, 0.f, 1.f)
                    : 1.f);
            objectData.shadowCameraData = mainShadowCascades.cameraData;
            objectData.shadowAtlasTiles = mainShadowCascades.atlasTiles;
            objectData.shadowRefreshBlend[0] = mainShadowCascades.refreshBlends[0];
            objectData.shadowRefreshBlend[1] = mainShadowCascades.refreshBlends[1];
            draw.textures[7] = m_directionalShadowMap.get();
        };
        // Draw constants, fades, wind and grass interaction.
        const auto applyDrawFrameState = [&](PreparedDraw& draw, const glm::vec2& casterFade,
            uint32_t qualityLightCount)
        {
            ObjectGPUData& objectData = draw.objectData;
            const DrawCBData drawData{ slot,
                forceUnlitMode ? 0u : qualityLightCount,
                (clusteredLightingEnabled ? kClusteredLightingFlag : 0u) |
                    (mesh && mf.instanced ? (0x20000000u | (renderItem->geometryFade.w>=2.f ? 0x00100000u:0u)):0u), 0u };
            draw.drawData = drawData;
            objectData.geometryFade = mesh && meshConfig.instanceLodBand>=0 ? glm::vec4(float(meshConfig.instanceLodBand),draw.gpuLodDistances.x,draw.gpuLodDistances.y,instanceBandFadeMode) : scaleGeometryFade(renderItem->geometryFade, lodScale);
            if (objectData.geometryFade.w >= 2.f && !Engine::Rendering::FairVisibilityLod()) {
                objectData.geometryFade.y *= quality.geometry;
                objectData.geometryFade.z *= quality.geometry;
            }
            perPlacementFade(objectData.geometryFade, mesh ? &mf : nullptr);
            objectData.shadowCasterFade={casterFade.x,std::min(casterFade.x,casterFade.y),0.f,0.f};
            // Terrain with ground cover shades the wind's gust fronts over the
            // grass past the blades (Object.hlsl GrassGroundWind).
            objectData.grassAnimation={(mesh && mf.foliageWindStrength>0.f) || (record && record->shaderUsesTime) ||
                    objectData.groundCoverColor.w>0.f
                    ? windTime:0.f,
                // y: 1 grass bend, 2 tree wind (Mesh::foliageWindTree; ENGINE_TREE_WIND=0
                // turns tree wind off for A/B captures).
                mesh && mf.foliageWindStrength>0.f && !(mf.foliageWindTree && !TreeWindEnabled())
                    ? (mf.foliageWindTree ? 2.f : 1.f) : 0.f,
                mesh && mf.foliageWindStrength>0.f ? std::clamp(mf.foliageWindStrength,0.f,1.f):1.f, 0.f};
            objectData.grassAnimation.w = static_cast<float>(vertexBend.count);
            // zw: grass minimum blade width in pixels, and the world size of one
            // pixel per unit of view depth (perspective only), for Object.hlsl.
            objectData.placementThin = mesh ? glm::vec4(mf.placementThinStart, mf.placementThinEnd,
                mf.placementThinMinimum, mf.placementThinKeepWidth ? 1.f : 0.f) : glm::vec4(0.f, 0.f, 1.f, 0.f);
            objectData.placementFade = mesh ? glm::vec4(mf.placementFadeStart, mf.placementFadeEnd,
                grassMinimumPixels, grassPixelSize) : glm::vec4(0.f);
            std::copy(vertexBend.data.begin(), vertexBend.data.end(), objectData.grassCapsules);
        };
        // Raster state from the material's alpha mode and sidedness.
        const auto resolveDrawPipeline = [&](PreparedDraw& draw,
            Engine::Components::MaterialAlphaMode alphaMode, bool doubleSided,
            bool useSoftSurface)
        {
            Engine::Graphics::IPipelineState* materialPipeline = nullptr;
            if (sprite && !wireframeMode)
                    materialPipeline = (renderItem->spriteClip ? m_clippedSpritePipelines : m_spritePipelines)[std::min<size_t>(renderItem->spriteBlend, SpritePipelineOverPicture)].get();
            else if (isPreview)
                    materialPipeline = wireframeMode
                        ? (doubleSided
                            ? m_objectPreviewWireDoubleSidedPipeline.get()
                            : m_objectPreviewWirePipeline.get())
                        : (doubleSided
                            ? m_objectPreviewDoubleSidedPipeline.get()
                            : m_objectPreviewPipeline.get());
            else if (alphaMode == Engine::Components::MaterialAlphaMode::Blend && !wireframeMode &&
                record && record->glassFresnel && m_objectGlassPipeline)
                    materialPipeline = doubleSided
                        ? m_objectGlassDoubleSidedPipeline.get()
                        : m_objectGlassPipeline.get();
            else if (alphaMode == Engine::Components::MaterialAlphaMode::Blend)
                    materialPipeline = wireframeMode
                        ? (doubleSided
                            ? m_objectBlendWireDoubleSidedPipeline.get()
                            : m_objectBlendWirePipeline.get())
                        : (doubleSided
                            ? m_objectBlendDoubleSidedPipeline.get()
                            : m_objectBlendPipeline.get());
            else
                    materialPipeline = wireframeMode
                        ? (doubleSided
                            ? m_objectWireDoubleSidedPipeline.get()
                            : m_objectWirePipeline.get())
                        : (doubleSided
                            ? m_objectDoubleSidedPipeline.get()
                            : m_objectPipeline.get());
            const auto pipelineResolveStart = fastOnly ? RenderClock::time_point{} : RenderClock::now();
            // The buffer BindObjectGeometry binds below (posed or the mesh's
            // own) decides the vertex format custom shaders are built for.
            draw.surfaceFormat = !sprite && mesh && mf.surfaceFormat && !useSoftSurface;
            draw.surfaceShaderResolved = false;
            // Workers share the view's foliage pipeline map.
            materialPipeline = SceneRendererMaterialShaders::ResolveObjectPipeline(
                *this, draw, mat, record, mesh, materialPipeline, isPreview,
                draw.blended, sprite, wireframeMode, shadowOnly,
                draw.terrain, draw.terrainCell,
                renderItem->skinJointCount, foliagePipelines,
                fastOnly ? &fastPipelineMutex : nullptr);
            // Opaque parallax with depth offset writes SV_DepthGreaterEqual.
            if (record && record->parallaxDepthOffset &&
                (static_cast<uint32_t>(draw.objectData.materialParams.w) & 64u) &&
                (materialPipeline == m_objectPipeline.get() ||
                 materialPipeline == m_objectDoubleSidedPipeline.get()))
                if (auto* depthPipeline = m_objectParallaxDepthPipelines[
                        materialPipeline == m_objectDoubleSidedPipeline.get() ? 1 : 0].get())
                    draw.pipeline = materialPipeline = depthPipeline;
            if (!fastOnly)
                materialPipelineMs += std::chrono::duration<double,std::milli>(
                    RenderClock::now()-pipelineResolveStart).count();
            draw.constantBufferOffset = static_cast<uint64_t>(slot) * kCBStride;
            const auto geometryBindStart = fastOnly ? RenderClock::time_point{} : RenderClock::now();
            SceneRendererDrawPreparation::BindObjectGeometry(
                draw, *renderItem, useSoftSurface);
            if (!fastOnly)
                materialGeometryBindingMs += std::chrono::duration<double,std::milli>(
                    RenderClock::now()-geometryBindStart).count();
        };
        // Retained record: last pass's record of this draw, kept while the
        // inputs it was built from are unchanged.
        RetainedDraw* retainedEntry = nullptr;
        RetainedDrawSignature retainedSignature;
        bool retainedHit = false;
        if (retainedView && mesh && mat && record && !sprite && !belongsToPreview &&
            !renderItem->terrainSurface && !mf.terrainFormat &&
            !bakedStaticReceiver && !hasSceneLightProbeContributors &&
            renderItem->skinJointCount == 0 && !mf.posedVertexBuffer &&
            !meshConfig.hasMorphTargets)
        {
            retainedSignature.materialRevision = record->revision;
            retainedSignature.lightingBand = lightingBand;
            SceneRendererDrawPreparation::MaterialTextureIdentity(*record, retainedSignature.textures);
            retainedSignature.flags = (beyondLightingDistance ? 1u : 0u) |
                (allowNormalMapping ? 2u : 0u) | (allowParallaxMapping ? 4u : 0u) |
                (allowSubsurfaceScattering ? 8u : 0u) | (allowEnvironmentDiffuse ? 16u : 0u) |
                (allowReflections ? 32u : 0u) | (allowRealtimeShadows ? 64u : 0u) |
                (sortedItem.blended ? 128u : 0u);
            if (fastOnly)
            {
                // Workers only look entries up; inserting is the serial run's.
                const auto found = retainedView->draws.find(RetainedDrawKey{ obj, mesh, mat });
                if (found == retainedView->draws.end()) return 2;
                retainedEntry = &found->second;
            }
            else retainedEntry = &retainedView->draws[RetainedDrawKey{ obj, mesh, mat }];
            retainedHit = retainedEntry->valid &&
                retainedEntry->lastPass + 1u == retainedView->pass &&
                retainedEntry->signature == retainedSignature;
            if (fastOnly && !retainedHit) return 2;
            retainedEntry->lastPass = retainedView->pass;
        }
        // The per-frame half of a record: everything a retained record does
        // not keep. Mirrors the rebuild below for the draws retained records
        // cover; ENGINE_RETAINED_DRAWS_VERIFY=1 compares the two.
        const auto applyRetainedFrameState = [&](PreparedDraw& draw,
            Engine::Components::MaterialAlphaMode alphaMode)
        {
            draw.frameItemIndex = static_cast<uint32_t>(renderItem - frameRenderItems.data());
            draw.objectMesh = renderItem->mesh;
            draw.meshConfig = renderItem->meshConfig;
            draw.meshState = renderItem->meshState;
            // This frame's record: the retained one's may have been released.
            draw.materialRecord = record;
            draw.gpuLod = renderItem->gpuLod;
            draw.gpuMaximumLod = renderItem->gpuMaximumLod;
            draw.gpuLodDistances = renderItem->gpuLodDistances;
            if (meshConfig.instanceLodBand >= 0)
            {
                draw.gpuLod = meshConfig.instanceLodBand;
                draw.gpuMaximumLod = 2;
                draw.gpuLodDistances = mf.instanceLodDistances;
            }
            draw.gpuLodDistances *= lodScale;
            draw.lodScale = lodScale;
            draw.castsShadow = shadowSelection.valid &&
                (!sortedItem.blended || renderItem->blendedCaster) && record->castsShadows;
            const glm::vec2 casterFade = shadowCasterRange(draw.castsShadow);
            draw.occlusionCandidate = occlusionQueriesEnabled && !wireframeMode &&
                !sortedItem.blended && renderItem->geometryFade.w < .5f;
            ObjectGPUData& objectData = draw.objectData;
            objectData.lightingClusterParams = glm::vec4(
                static_cast<float>(clusterTileSize),
                static_cast<float>(clusterTilesX),
                static_cast<float>(clusterTilesY),
                static_cast<float>(clusterDepthSlices));
            objectData.lightingCameraData = glm::vec4(cameraDirection, clusterLogScale);
            objectData.shadowCameraData.w = clusterNear;
            std::copy(atmosphereFog.begin(), atmosphereFog.end(), objectData.atmosphereFog);
            if (FrameSettings().hdriLightingEnabled && skybox &&
                (allowEnvironmentDiffuse || allowReflections))
                std::copy(frameSky.environmentSH.begin(), frameSky.environmentSH.end(), objectData.environmentSH);
            objectData.viewProjection = viewProjection;
            objectData.sphereView = view;
            objectData.world = renderItem->world;
            objectData.viewPositionAlphaCutoff = glm::vec4(cameraPosition,
                objectData.viewPositionAlphaCutoff.w);
            applyTextureLod(objectData, record);
            if (alphaMode == Engine::Components::MaterialAlphaMode::Mask)
            {
                objectData.alphaLodParams.z = std::clamp(record->alphaCoverageTransmission, 0.f, 1.f);
                objectData.alphaLodParams.w = std::clamp(record->alphaEdgeFade, 0.f, 2.f);
            }
            if (shadowSelection.valid) applyShadowReceiver(draw);
            const uint32_t qualityLightCount = beyondLightingDistance ? 0u :
                (lightingBand
                    ? std::min(passFrameLightCount, lightingBand->maxRealtimeLights)
                    : passFrameLightCount);
            applyDrawFrameState(draw, casterFade, qualityLightCount);
            draw.indexBuffer = draw.shadowIndexBuffer = nullptr;
            draw.indexCount = draw.shadowIndexCount = 0;
            resolveDrawPipeline(draw, alphaMode, draw.doubleSided, false);
        };
        // Built in place: a PreparedDraw is ~2 KB, and zero-filling a local
        // then copying it into the vector showed in frame profiles. The
        // vector is reserved for one draw per render object, so the
        // reference stays valid; every exit below either keeps or pops it.
        section(0);
        if (fastOnly)
        {
            if (retainedHit)
            {
                *fastOut = retainedEntry->draw;
                applyRetainedFrameState(*fastOut,
                    static_cast<Engine::Components::MaterialAlphaMode>(retainedEntry->alphaMode));
                ++(bakedStaticReceiver ? fastBakedReceivers : fastDynamicReceivers);
                return 1;
            }
            // Rebuilds (terrain draws, ~200 a frame in the city) stay on this
            // thread: workers rebuilding them queued on the camera mutex
            // (material records, terrain materials) and took longer
            // (2026-12-06: 2.15 vs 1.7 ms for the whole loop).
            return 2;
        }
        if (retainedHit && !retainedCheck)
        {
            PreparedDraw& preparedDraw = drawTarget->emplace_back(retainedEntry->draw);
            applyRetainedFrameState(preparedDraw,
                static_cast<Engine::Components::MaterialAlphaMode>(retainedEntry->alphaMode));
            ++retainedView->hits;
            section(3);
            ++slot;
            return 0;
        }
        if (retainedHit)
        {
            *retainedCheck = retainedEntry->draw;
            applyRetainedFrameState(*retainedCheck,
                static_cast<Engine::Components::MaterialAlphaMode>(retainedEntry->alphaMode));
        }
        PreparedDraw& preparedDraw = drawTarget->emplace_back();
        // Carry frame-item and shadow policy into a backend-ready draw record.
        preparedDraw.morphDeltaBuffer = m_emptyMorphDeltaBuffer.get();
        preparedDraw.morphWeightBuffer = m_emptyMorphWeightBuffer.get();
        preparedDraw.textures[8] = m_brdfIntegrationLut.get();
        preparedDraw.frameItemIndex=static_cast<uint32_t>(renderItem-frameRenderItems.data());
        preparedDraw.gpuLod=renderItem->gpuLod;
        preparedDraw.gpuMaximumLod=renderItem->gpuMaximumLod;
        preparedDraw.gpuLodDistances=renderItem->gpuLodDistances;
        if (mesh && meshConfig.instanceLodBand>=0)
        {
            preparedDraw.gpuLod=meshConfig.instanceLodBand;
            preparedDraw.gpuMaximumLod=2;
            preparedDraw.gpuLodDistances=mf.instanceLodDistances;
            if(fixedShadowBand) preparedDraw.gpuLod=-1;
        }
        preparedDraw.gpuLodDistances *= lodScale;
        preparedDraw.lodScale = lodScale;
        preparedDraw.object = obj;
        preparedDraw.objectMesh = renderItem->mesh;
        preparedDraw.meshConfig = renderItem->meshConfig;
        preparedDraw.meshState = renderItem->meshState;
        preparedDraw.mesh = mesh;
        // A sprite's material counts only for a shader of its own.
        const bool spriteShader = sprite && mat && record && !record->shader.empty() && !wireframeMode;
        // Only a sprite's quad batches: a tilemap chunk and a bent sprite have their own vertices.
        preparedDraw.sprite = renderItem->sprite != nullptr && renderItem->spriteVertexCount == 6;
        preparedDraw.spriteClip = wireframeMode ? nullptr : renderItem->spriteClip;
        preparedDraw.sortingLayer = sortedItem.sortingLayer;
        preparedDraw.sortDepth = sortedItem.worldDepth;
        preparedDraw.material = sprite && !spriteShader ? nullptr : mat;
        preparedDraw.materialRecord = sprite && !spriteShader ? nullptr : record;
        if (mesh)
        {
            // Explicit scope of the bundled forest audit; wind may be disabled.
            preparedDraw.treeGeometry = mf.treeTimingGeometry;
        }
        preparedDraw.preview = isPreview;
        preparedDraw.terrain = mesh && mf.terrainFormat;
        // terrainSurface: the object has a Terrain or TerrainBatchAppearance
        // (resolved once in frame preparation).
        preparedDraw.terrainCell = mesh && renderItem->terrainSurface;
        preparedDraw.blended = sortedItem.blended;
        preparedDraw.pmxOutline = record && record->edgeEnabled &&
            record->edgeWidth > 0.f && record->edgeColor.a > 0.f &&
            !preparedDraw.terrain && !isPreview;
        preparedDraw.castsShadow = shadowSelection.valid && mesh && !sprite &&
            (!sortedItem.blended || renderItem->blendedCaster) && !belongsToPreview &&
            (!record || record->castsShadows);
        const glm::vec2 casterFade = shadowCasterRange(preparedDraw.castsShadow);
        if (shadowOnly)
        {
            // Shadow views need alpha, geometry, and caster state only. Finish
            // their compact record here instead of resolving camera materials.
            if (!preparedDraw.castsShadow)
            {
                drawTarget->pop_back();
                return 0;
            }
            const glm::mat4& world = renderItem->world;
            const bool useSoftSurface = !GetViewOverlays().meshEditPose &&
                mf.posedVertexBuffer;
            preparedDraw.objectData.geometryFade=meshConfig.instanceLodBand>=0 ? glm::vec4(float(meshConfig.instanceLodBand),scaledShadowLodDistances(preparedDraw.gpuLodDistances),instanceBandFadeMode) : scaleGeometryFade(renderItem->geometryFade, lodScale);
            perPlacementFade(preparedDraw.objectData.geometryFade, mesh ? &mf : nullptr);
            // w: a far caster's minimum distance (Mesh::farShadowMinDistance);
            // Object.hlsl fades it in where the fixed band fades out.
            preparedDraw.objectData.shadowCasterFade={casterFade.x,std::min(casterFade.x,casterFade.y),1.f,
                mf.farShadowCaster ? mf.farShadowMinDistance * quality.shadows : 0.f};
            preparedDraw.objectData.grassAnimation={0.f,0.f,0.f,0.f};
            preparedDraw.objectData.placementFade=glm::vec4(mf.placementFadeStart,mf.placementFadeEnd,0.f,0.f);
            preparedDraw.objectData.placementThin=glm::vec4(mf.placementThinStart,mf.placementThinEnd,
                mf.placementThinMinimum,mf.placementThinKeepWidth ? 1.f : 0.f);
            preparedDraw.objectData.viewPositionAlphaCutoff=glm::vec4(cameraPosition,.001f);
            applyTextureLod(preparedDraw.objectData, record);
            if(fixedShadowBand)
            {
                // Camera distance must not reshape a fixed shadow proxy, via
                // either geometry dithering or distance-biased leaf cutouts.
                preparedDraw.objectData.geometryFade=glm::vec4(0.f);
                preparedDraw.objectData.textureLodParams=glm::vec4(0.f);
                preparedDraw.objectData.alphaLodParams=glm::vec4(0.f);
            }
            if (record && record->alphaMode ==
                Engine::Components::MaterialAlphaMode::Mask)
            {
                preparedDraw.objectData.alphaLodParams.z =
                    std::clamp(record->alphaCoverageTransmission, 0.f, 1.f);
                // Edge-on fading follows the camera; shadow casters keep full cards.
                preparedDraw.objectData.alphaLodParams.w = shadowOnly ? 0.f :
                    std::clamp(record->alphaEdgeFade, 0.f, 2.f);
            }
            preparedDraw.objectData.world = world;
            preparedDraw.objectData.viewProjection = viewProjection;
            preparedDraw.objectData.spriteUvRect = { 0.f, 0.f, 1.f, 1.f };
            if (renderItem->skinJointCount > 0 && !useSoftSurface)
                preparedDraw.objectData.skinParams = {
                    static_cast<float>(renderItem->skinPaletteOffset),
                    static_cast<float>(renderItem->skinJointCount), 0.f, 0.f };
            if (!useSoftSurface && !GetViewOverlays().meshEditPose &&
                meshConfig.hasMorphTargets &&
                mf.morphDeltaBuffer && mf.morphWeightBuffer)
            {
                preparedDraw.morphDeltaBuffer = mf.morphDeltaBuffer;
                preparedDraw.morphWeightBuffer = mf.morphWeightBuffer;
                preparedDraw.objectData.morphParams = {
                    static_cast<float>(mf.activeMorphTargetCount),
                    static_cast<float>(mf.vertexCount), 0.f,
                    static_cast<float>(mf.morphDeltaStrideFloat4) };
            }
            if (record && record->alphaMode ==
                Engine::Components::MaterialAlphaMode::Mask &&
                !preparedDraw.terrainCell)
            {
                uint32_t flags = 32u;
                if (!record->useVertexColors) flags |= 4096u;
                // Keep impostor views turned the same way as the camera pass.
                if (record->impostorBillboard) flags |= 1024u;
                preparedDraw.textures[0] =
                    record->Graphics(MaterialRenderRecord::BaseColor);
                if (preparedDraw.textures[0]) flags |= 1u;
                preparedDraw.objectData.materialParams.w =
                    static_cast<float>(flags);
                preparedDraw.objectData.baseColor.a = record->baseColorAlpha;
                preparedDraw.objectData.pmxTextureTint.a =
                    record->baseColorTextureTintAlpha;
                preparedDraw.objectData.textureUvSets0.x =
                    static_cast<float>(record->baseColorUvSet);
                preparedDraw.objectData.viewPositionAlphaCutoff.w =
                    record->alphaCutoff;
            }
            preparedDraw.doubleSided = !preparedDraw.terrainCell &&
                (record && record->doubleSided);
            // Independent prefab cards carry their authored caster sidedness.
            if (meshConfig.instanceLodBand>=0)
                preparedDraw.shadowDoubleSided=preparedDraw.doubleSided;
            preparedDraw.drawData = { slot, 0u, mf.instanced ? (0x20000000u | (renderItem->geometryFade.w>=2.f ? 0x00100000u:0u)):0u, 0u };
            SceneRendererDrawPreparation::BindObjectGeometry(
                preparedDraw, *renderItem, useSoftSurface);
            ++slot;
            return 0;
        }
        preparedDraw.occlusionCandidate = occlusionQueriesEnabled &&
            !wireframeMode &&
            !sortedItem.blended && !sprite &&
            renderItem->geometryFade.w < .5f;
        preparedDraw.occlusionId = static_cast<uint64_t>(
            reinterpret_cast<uintptr_t>(obj));
        // Version 3 and later bake lighting into generated material assets.
        // Keep the component values for inspection, but do not add them again
        // at runtime or the baked result would be double-lit.
        const bool usesLegacyProbeBake = baked.valid &&
            baked.version < 3 && !(mesh&&mf.useLightProbes);
        const bool usesInterpolatedProbes=mesh&&mf.useLightProbes;
        const bool evaluateProbeLighting = hasSceneLightProbeContributors &&
            (usesInterpolatedProbes||!baked.valid);
        const auto resolveProbeLighting = [&]()
        {
            return evaluateProbeLighting
                ? probeSnapshot->Sample(glm::vec3(renderItem->world[3]))
                : Engine::Components::ProbeLightingSample{};
        };
        // Probe sampling, material records and terrain materials fill caches
        // only camera passes use (material cache, terrain maps): one camera
        // pass at a time (SceneRenderer::m_cameraRecordingMutex), never
        // waiting on the shadow pass.
        std::unique_lock<std::recursive_mutex> materialLock(m_cameraRecordingMutex);
        const Engine::Components::ProbeLightingSample probeLighting = resolveProbeLighting();
        const glm::vec3 bakedIrradiance =
            usesLegacyProbeBake
                ? baked.irradiance
                : (probeLighting.valid
                    ? probeLighting.irradiance : glm::vec3(0.f));
        glm::mat4 world = renderItem->world;
        if (sprite)
        {
            // In 2D a sprite's own Z counts against meshes (layer 0) in its layer only:
            // other layers are drawn at the near or the far end of the view.
            if (mode2D)
            {
                const float depthRange = cameraProjection.farPlane - cameraProjection.nearPlane;
                const float nearest = cameraPosition.z + cameraProjection.nearPlane + depthRange * 1e-5f;
                const float farthest = cameraPosition.z + cameraProjection.farPlane - depthRange * 1e-5f;
                world[3].z = renderItem->sortingLayer > 0 ? nearest : renderItem->sortingLayer < 0 ? farthest
                    : std::clamp(world[3].z, nearest, farthest);
            }
            world = glm::scale(glm::translate(world, glm::vec3(renderItem->spritePivotOffset, 0.f)),
                glm::vec3(renderItem->spriteWorldSize, 1.f));
        }
        // Written straight into the draw record (zero-initialised by emplace_back).
        ObjectGPUData& objectData = preparedDraw.objectData;
        // Resolve probe/environment inputs before applying per-object materials.
        objectData.lightingChannels.x = record
            ? static_cast<uint32_t>(record->lightingChannels) : 0xffffffffu;
        objectData.lightingClusterParams = glm::vec4(
            static_cast<float>(clusterTileSize),
            static_cast<float>(clusterTilesX),
            static_cast<float>(clusterTilesY),
            static_cast<float>(clusterDepthSlices));
        objectData.lightingCameraData = glm::vec4(cameraDirection, clusterLogScale);
        objectData.shadowCameraData.w = clusterNear;
        std::copy(atmosphereFog.begin(), atmosphereFog.end(),
            objectData.atmosphereFog);
        // Reflection probes reflect with or without HDRI lighting (then the
        // sky's share is zero).
        const bool hdriLighting = FrameSettings().hdriLightingEnabled && skybox;
        const bool reflectionProbeAtlas = frameSky.environment && frameSky.environment->GetProbeCount();
        if ((hdriLighting || reflectionProbeAtlas) &&
            (allowEnvironmentDiffuse || allowReflections))
        {
            objectData.environmentParams = {
                !hdriLighting ? 0.f : std::max(0.f, FrameSettings().hdriIntensity) *
                    std::exp2(std::clamp(FrameSettings().hdriExposure, -16.f, 16.f)),
                glm::radians(FrameSettings().hdriRotation), 1.f, 1.f };
            std::copy(frameSky.environmentSH.begin(), frameSky.environmentSH.end(),
                objectData.environmentSH);
            preparedDraw.textures[6] = frameSky.environment
                ? frameSky.environmentSpecular : nullptr;
            if (preparedDraw.textures[6])
                objectData.reflectionEnvironmentParams.w = reflectionProbeAtlas ? 2.f : 1.f;
        }
        objectData.viewProjection = viewProjection;
        objectData.sphereView = view;
        objectData.world = world;
        objectData.spriteUvRect = { 0.f, 0.f, 1.f, 1.f };
        const bool useSoftSurface = !GetViewOverlays().meshEditPose && mesh &&
            mf.posedVertexBuffer;
        if (renderItem->skinJointCount > 0 && !useSoftSurface)
        {
            objectData.skinParams = {
                static_cast<float>(renderItem->skinPaletteOffset),
                static_cast<float>(renderItem->skinJointCount), 0.f, 0.f };
        }
        const bool useGpuMorphs = !useSoftSurface && !GetViewOverlays().meshEditPose && mesh && !sprite &&
            meshConfig.hasMorphTargets &&
            mf.morphDeltaBuffer && mf.morphWeightBuffer;
        if (useGpuMorphs)
        {
            preparedDraw.morphDeltaBuffer = mf.morphDeltaBuffer;
            preparedDraw.morphWeightBuffer = mf.morphWeightBuffer;
            objectData.morphParams = {
                static_cast<float>(mf.activeMorphTargetCount),
                static_cast<float>(mf.vertexCount), 0.f,
                static_cast<float>(mf.morphDeltaStrideFloat4) };
        }
        section(1);
        Engine::Components::MaterialAlphaMode alphaMode = Engine::Components::MaterialAlphaMode::Opaque;
        bool doubleSided = false;

        if (sprite)
        {
            // Resolved in preparation (HoldFrameMaterialRecords).
            const Engine::Graphics::IGraphicsTexture* graphicsTexture =
                renderItem->spriteGraphicsTexture;
            if (spriteShader)
            {
                // The material's colours and its other textures, for its shader.
                SceneRendererDrawPreparation::ResolveAndApplyMaterialRecord(
                    *this, mat, *record, objectData, preparedDraw.textures,
                    cameraPosition, bakedIrradiance, false, false, false, false, false,
                    doubleSided, alphaMode);
                objectData.baseColor *= renderItem->spriteColor;
            }
            else
            {
                objectData.baseColor = renderItem->spriteColor;
                objectData.emissiveOcclusion = { 0.f, 0.f, 0.f, 1.f };
            }
            preparedDraw.textures[0] = graphicsTexture;
            objectData.ambientUnlit = { 0.f, 0.f, 0.f, 1.f };
            // Sprites use the base-colour texture and alpha testing in addition
            // to blending. Discarding empty atlas pixels prevents their black
            // RGB values from ever reaching the render target, while the low
            // cutoff preserves anti-aliased translucent edge pixels.
            constexpr uint32_t kBaseColorTextureFlag = 1u;
            constexpr uint32_t kAlphaMaskFlag = 32u;
            const uint32_t spriteTextureFlags = graphicsTexture
                ? kBaseColorTextureFlag | kAlphaMaskFlag
                : kAlphaMaskFlag;
            objectData.materialParams = { 0.f, 1.f, 1.f,
                static_cast<float>(spriteTextureFlags) };
            objectData.viewPositionAlphaCutoff = glm::vec4(cameraPosition, 0.01f);
            objectData.spriteUvRect = renderItem->spriteUvRect;
            // Sprite.hlsl's own values; the wireframe view draws with Object.hlsl.
            if (!wireframeMode)
            {
                objectData.parallaxParams = renderItem->spriteParameters;
                objectData.parallaxParams.z = static_cast<float>(renderItem->spriteBlend);
                if (renderItem->spriteBlend >= static_cast<int>(Engine::Components::Sprite::FirstOverPicture))
                {
                    preparedDraw.overPicture = !shadowOnly && context->SupportsSceneColorCopy();
                    preparedDraw.pictureOwner = renderItem->tilemap;
                    if (preparedDraw.overPicture)
                        objectData.terrainTrailReserved = glm::vec4(viewportWidth, viewportHeight, Engine::Graphics::SceneColorRowPitch(viewportWidth), 0.f);
                    else
                    {
                        objectData.parallaxParams.z = 0.f;
                        if (!shadowOnly)
                            Engine::Core::EngineLogOnce(Engine::Core::EngineLogLevel::Warning, "sprite-over-picture",
                                "[Sprites] Screen, Overlay and the blend modes after them cannot read the picture below in this view: drawn as Alpha.");
                    }
                }
                objectData.textureUvSets0 = renderItem->spriteBorder;
                objectData.textureUvSets1 = renderItem->spritePixels;
                // 2D lights (Sprite.hlsl Lighting2D): lit, normal map, the sprite's own shadow caster.
                // ObjectData.textureFilter (Sprite.hlsl reservedLayout) y, z, w; x is Object.hlsl's filter.
                objectData.textureFilter = glm::vec4(objectData.textureFilter.x, 0.f, 0.f, 0.f);
                if (mode2D && renderItem->spriteLit && lights2D.active)
                {
                    const bool normal = renderItem->spriteNormalGraphicsTexture != nullptr;
                    objectData.textureFilter = glm::vec4(objectData.textureFilter.x, 1.f, normal ? 1.f : 0.f,
                        static_cast<float>(lights2D.CasterId(renderItem->object)));
                    if (normal) preparedDraw.textures[2] = renderItem->spriteNormalGraphicsTexture;
                }
            }
            alphaMode = Engine::Components::MaterialAlphaMode::Blend;
            doubleSided = true;
        }
        else if (mat && record)
        {
            // Material values and texture bindings are cached by revision and
            // lighting feature variant in SceneRendererDrawPreparation.
            SceneRendererDrawPreparation::ResolveAndApplyMaterialRecord(
                *this, mat, *record, objectData, preparedDraw.textures,
                cameraPosition, bakedIrradiance, allowNormalMapping, allowParallaxMapping,
                allowSubsurfaceScattering, allowEnvironmentDiffuse,
                allowReflections, doubleSided, alphaMode);
        }
        else
        {
            objectData.baseColor = { 0.8f, 0.8f, 0.8f, 1.f };
            objectData.ambientUnlit = glm::vec4(
                FrameSettings().ambientColor + bakedIrradiance, 0.f);
            objectData.emissiveOcclusion = { 0.f, 0.f, 0.f, 1.f };
            objectData.materialParams = { 0.f, 1.f, 1.f, 0.f };
            objectData.viewPositionAlphaCutoff = glm::vec4(
                cameraPosition, 0.5f);
        }
        section(4);
        SceneRendererDrawPreparation::PrepareTerrainMaterial(
            *this, *renderItem, preparedDraw, objectData, editorDrawsAll,
            forceUnlitMode, terrainMaterialState);
        materialLock.unlock();
        if (includeEditorVisuals && mesh == GetViewOverlays().weightPaintMesh &&
            GetViewOverlays().weightPaintBone >= 0)
        {
            // The visualization is transient GPU state. Authored materials,
            // textures, vertex colors, and mesh data remain untouched.
            preparedDraw.textures.fill(nullptr);
            objectData.baseColor = { 0.65f, 0.65f, 0.65f, 1.f };
            objectData.ambientUnlit = { 0.f, 0.f, 0.f, 1.f };
            objectData.emissiveOcclusion = { 0.f, 0.f, 0.f, 1.f };
            objectData.materialParams = { 0.f, 1.f, 1.f, 0.f };
            objectData.morphParams.z = static_cast<float>(GetViewOverlays().weightPaintBone + 1);
            objectData.environmentParams.z = 0.f;
            objectData.environmentParams.w = 0.f;
            alphaMode = Engine::Components::MaterialAlphaMode::Opaque;
        }
        // Resolve after cached material assembly: scene settings must also affect
        // static objects and material-less meshes without rebuilding their assets.
        applyTextureLod(objectData, record);
        if (alphaMode == Engine::Components::MaterialAlphaMode::Mask && record)
        {
            objectData.alphaLodParams.z =
                std::clamp(record->alphaCoverageTransmission, 0.f, 1.f);
            // Edge-on fading follows the camera; shadow casters keep full cards.
            objectData.alphaLodParams.w = shadowOnly ? 0.f :
                std::clamp(record->alphaEdgeFade, 0.f, 2.f);
        }
        bool terrainShadowDoubleSided = doubleSided;
        // Height fields have a single upward-facing surface, including cached
        // terrain and streamed batches. Backfaces do not contribute color or shadows.
        if (preparedDraw.terrainCell)
            doubleSided = terrainShadowDoubleSided = false;
        preparedDraw.doubleSided = doubleSided;
        preparedDraw.shadowDoubleSided = terrainShadowDoubleSided;
        section(5);
        if (shadowSelection.valid)
            applyShadowReceiver(preparedDraw);
        section(6);
        if (usesLegacyProbeBake)
        {
            objectData.bakedDirectional = glm::vec4(
                baked.directionalIrradiance, 0.f);
            objectData.bakedLightDirection = glm::vec4(baked.lightDirection, 1.f);
        }
        else if (probeLighting.valid)
        {
            objectData.bakedDirectional = glm::vec4(probeLighting.directionalIrradiance, 0.f);
            objectData.bakedLightDirection = glm::vec4(probeLighting.direction, 1.f);
        }
        if (isPreview)
            objectData.baseColor.a *= 0.45f;
        if (forceUnlitMode)
            objectData.ambientUnlit.w = 1.f;

        // Static terrain's inexpensive directional pass must keep the sun
        // through the detailed-to-far-field join. The generic lighting
        // distance cap otherwise leaves an ambient-only dark ring before the
        // unlit distant terrain starts.
        const bool fastTerrainLighting =
            (static_cast<uint32_t>(objectData.materialParams.w) & 8192u) != 0u &&
            objectData.ambientUnlit.w < 0.5f;
        const bool farTerrainVertexLighting =
            (static_cast<uint32_t>(objectData.materialParams.w) & 16384u) != 0u;
        if (fastTerrainLighting || farTerrainVertexLighting)
        {
            // w: shadowed sun index + 1. Distant tiles take far-cascade
            // shadows too (Object.hlsl, flag 16384).
            objectData.bakedDirectional = glm::vec4(terrainSunRadiance,
                shadowSelection.valid && terrainSunIndex ==
                    static_cast<int>(shadowSelection.lightIndex)
                    ? static_cast<float>(terrainSunIndex + 1) : 0.f);
            objectData.bakedLightDirection = glm::vec4(terrainSunDirection, 0.f);
            // Long-range sun shadow from the far height grid. Terrain leaves
            // material slots 0-5 empty, so the map borrows slot 4.
            // The packet's map (captured in prepare for the frame's sun); the
            // live manager only on the immediate paths.
            Engine::Components::TerrainManager::SunShadowMap sunShadow;
            if (terrainSunIndex >= 0 && renderItem->object)
            {
                if (const auto* constants = RecordingConstants(); constants && constants->terrain)
                {
                    if (const auto* managerFrame = constants->terrain->Find(renderItem->object))
                        sunShadow = managerFrame->sunShadow;
                }
                else if (auto* manager = renderItem->object->GetComponentInParent<
                        Engine::Components::TerrainManager>(); manager && manager->longRangeShadows)
                {
                    // Camera passes only (terrain lighting): the camera lock.
                    std::lock_guard<std::recursive_mutex> sunShadowLock(m_cameraRecordingMutex);
                    sunShadow = manager->GetSunShadowMap(m_graphicsProvider, terrainSunDirection);
                }
            }
            {
                if (sunShadow.texture)
                {
                    preparedDraw.textures[4] = sunShadow.texture;
                    objectData.terrainSunShadow = sunShadow.mapping;
                }
            }
        }
        const uint32_t qualityLightCount = fastTerrainLighting
            ? 0u : beyondLightingDistance ? 0u :
            (lightingBand
                ? std::min(passFrameLightCount, lightingBand->maxRealtimeLights)
                : passFrameLightCount);
        section(7);
        applyDrawFrameState(preparedDraw, casterFade, qualityLightCount);

        section(2);
        // Finish view constants, select raster state, then bind draw geometry.
        resolveDrawPipeline(preparedDraw, alphaMode, doubleSided, useSoftSurface);
        if (performanceHeatMode)
        {
            PerformanceHeatDrawInput heat;
            heat.key = PerformanceHeatMap::MakeKey(obj, mesh ? static_cast<const void*>(mesh)
                : renderItem->sprite ? static_cast<const void*>(renderItem->sprite) : static_cast<const void*>(renderItem->tilemap));
            heat.name = obj ? &obj->name : nullptr;
            heat.cpuMicroseconds = std::chrono::duration<double,std::micro>(
                RenderClock::now() - drawPreparationStart).count();
            glm::vec3 boundsMin(-0.5f, -0.5f, 0.f), boundsMax(0.5f, 0.5f, 0.f);
            if (mesh)
            {
                const uint64_t perInstance = mf.indexCount ? mf.indexCount : mf.vertexCount;
                if (mf.instanced && meshState)
                    for (const auto& range : meshState->geometry.instanceRanges)
                        heat.vertexElements += static_cast<uint64_t>(
                            range.vertexCount ? range.vertexCount : perInstance) *
                            range.instanceCount;
                else
                    heat.vertexElements = perInstance;
                if (meshConfig.hasBounds)
                {
                    boundsMin = meshConfig.boundsMinimum;
                    boundsMax = meshConfig.boundsMaximum;
                }
            }
            else if (sprite)
                heat.vertexElements = renderItem->spriteVertexCount;
            heat.vertexShaderWeight = 1.f +
                (renderItem->skinJointCount > 0 && !useSoftSurface ? 1.5f : 0.f) +
                (useGpuMorphs ? 0.25f * static_cast<float>(mf.activeMorphTargetCount) : 0.f) +
                (mesh && mf.foliageWindStrength > 0.f ? 0.5f : 0.f);
            heat.projectedPixels = (mesh && !meshConfig.hasBounds) ? 0.f :
                PerformanceHeatMap::ProjectedPixels(boundsMin, boundsMax,
                    world, viewProjection, viewportWidth, viewportHeight);
            const uint32_t materialFlags =
                static_cast<uint32_t>(objectData.materialParams.w);
            // 1 base, 2 metal/rough, 4 normal, 8 occlusion, 16 emissive,
            // 128 subsurface thickness, 256 sphere, 512 toon.
            float pixelWeight = 1.f + 0.3f * static_cast<float>(
                std::bitset<32>(materialFlags & 0x39Fu).count());
            if (materialFlags & 64u) pixelWeight += 3.f;    // parallax occlusion
            if (materialFlags & 2048u) pixelWeight += 2.f;  // painted terrain layers
            if (materialFlags & 32u) pixelWeight += 0.5f;   // alpha test/coverage
            const bool unlitSurface = objectData.ambientUnlit.w > 0.5f ||
                (materialFlags & 16384u) != 0u;
            if (!unlitSurface)
            {
                pixelWeight += 0.5f + 0.4f * static_cast<float>(
                    std::min(preparedDraw.drawData.lightCount, 8u));
                if (objectData.shadowParams.z > 0.f)
                    pixelWeight += 0.5f + 0.25f * objectData.shadowParams.w;
                if (objectData.subsurfaceColorWeight.w > 0.f) pixelWeight += 1.f;
                if (objectData.environmentParams.w > 0.f ||
                    objectData.reflectionEnvironmentParams.w > 0.f)
                    pixelWeight += 0.5f;
            }
            if (preparedDraw.blended) pixelWeight *= 1.5f;
            heat.pixelShaderWeight = pixelWeight;
            heat.shadowElements = preparedDraw.castsShadow
                ? heat.vertexElements * shadowCascadeCount : 0u;
            performanceHeatDraws.push_back(drawTarget->size() - 1);
            performanceHeatInputs.push_back(heat);
        }
        if (retainedEntry)
        {
            if (retainedHit)
            {
                // ENGINE_RETAINED_DRAWS_VERIFY=1: the retained record must equal the rebuilt one.
                const auto* rebuilt = reinterpret_cast<const unsigned char*>(&preparedDraw);
                const auto* retained = reinterpret_cast<const unsigned char*>(retainedCheck.get());
                if (std::memcmp(rebuilt, retained, sizeof(PreparedDraw)) != 0)
                {
                    ++retainedView->mismatches;
                    static int reported = 0;
                    if (reported < 40)
                    {
                        ++reported;
                        const size_t objectDataOffset = offsetof(PreparedDraw, objectData);
                        std::string ranges;
                        for (size_t i = 0; i < sizeof(PreparedDraw);)
                        {
                            if (rebuilt[i] == retained[i]) { ++i; continue; }
                            size_t j = i;
                            while (j < sizeof(PreparedDraw) && rebuilt[j] != retained[j]) ++j;
                            char text[96];
                            if (i >= objectDataOffset && i < objectDataOffset + sizeof(ObjectGPUData))
                                std::snprintf(text, sizeof(text), " objectData+%zu..%zu", i - objectDataOffset, j - objectDataOffset);
                            else
                                std::snprintf(text, sizeof(text), " draw+%zu..%zu", i, j);
                            ranges += text;
                            i = j;
                        }
                        std::fprintf(stderr, "[RetainedDraws] mismatch %s:%s\n",
                            obj ? obj->name.c_str() : "?", ranges.c_str());
                    }
                }
                else ++retainedView->hits;
            }
            else ++retainedView->misses;
            // Records that depend on more than the signature always rebuild:
            // a material's own reflection environment (its sky can change)
            // and the terrain lighting paths.
            retainedEntry->valid = preparedDraw.objectData.reflectionEnvironmentParams.z != 1.f &&
                (static_cast<uint32_t>(preparedDraw.objectData.materialParams.w) & (8192u | 16384u)) == 0u;
            if (retainedEntry->valid)
            {
                retainedEntry->draw = preparedDraw;
                retainedEntry->signature = retainedSignature;
                retainedEntry->alphaMode = static_cast<uint8_t>(alphaMode);
            }
        }
        section(3);
        ++slot;
        return 0;
    };
    // Retained records are most of a camera view's draws: the filters and the
    // per-frame half of every record run on the workers, the rest in order
    // here (2026-12-06: the serial loop was ~2.3 ms of camera recording with
    // every record retained). ENGINE_PARALLEL_DRAW_PREP=0: serial (A/B).
    static const bool parallelDrawPreparation = ReadEnvFlag("ENGINE_PARALLEL_DRAW_PREP", true);
    const bool fastPreparation = parallelDrawPreparation && retainedView && !retainedCheck &&
        !collectDetailCost && !performanceHeatMode && !m_diagnosticOpaqueDepthEqual &&
        renderObjects.size() >= 256;
    // Kept between passes of this thread; the workers write through these
    // references (a lambda does not capture a thread_local: on a worker the
    // name would mean the worker's own, empty, vector).
    static thread_local std::vector<PreparedDraw> threadFastDraws;
    static thread_local std::vector<uint8_t> threadFastResults;
    auto& fastDraws = threadFastDraws;
    auto& fastResults = threadFastResults;
    if (fastPreparation)
    {
        if (fastDraws.size() < renderObjects.size()) fastDraws.resize(renderObjects.size());
        fastResults.assign(renderObjects.size(), 2);
        // The scene owner waits in For: workers read the scene as its
        // delegates (as the parallel shadow pass does).
        Engine::Rendering::RenderJobs::Get().For(renderObjects.size(), 32, [&](size_t index)
        {
            Engine::Scene::Scene::ReadDelegate delegate(m_scene);
            fastResults[index] = static_cast<uint8_t>(prepareItem(renderObjects[index], &fastDraws[index]));
        });
    }
    if (fastPreparation)
    {
        // In order: the serial runs, then every draw's place (a prefix sum),
        // then the records copied to their places on the workers.
        // 1: a retained record, 2: left to this thread.
        size_t fastHits = 0;
        for (const auto result : fastResults) fastHits += result == 1;
        retainedView->hits += fastHits;
        m_shadowDebugSnapshot.bakedReceiverCount += fastBakedReceivers.load();
        m_shadowDebugSnapshot.dynamicReceiverCount += fastDynamicReceivers.load();
        std::vector<PreparedDraw> serialDraws;
        serialDraws.reserve(1);
        drawTarget = &serialDraws;
        for (size_t itemIndex = 0; itemIndex < renderObjects.size(); ++itemIndex)
        {
            if (fastResults[itemIndex] != 2) continue;
            serialDraws.clear();
            prepareItem(renderObjects[itemIndex], nullptr);
            fastResults[itemIndex] = serialDraws.empty() ? 0 : 1;
            if (!serialDraws.empty()) fastDraws[itemIndex] = serialDraws.back();
        }
        drawTarget = &preparedDraws;
        static thread_local std::vector<uint32_t> threadPlaces;
        auto& places = threadPlaces;
        places.resize(renderObjects.size());
        uint32_t count = static_cast<uint32_t>(preparedDraws.size());
        for (size_t itemIndex = 0; itemIndex < renderObjects.size(); ++itemIndex)
        {
            places[itemIndex] = count;
            count += fastResults[itemIndex] ? 1u : 0u;
        }
        preparedDraws.resize(count);
        Engine::Rendering::RenderJobs::Get().For(renderObjects.size(), 64, [&](size_t index)
        {
            if (fastResults[index]) preparedDraws[places[index]] = fastDraws[index];
        });
    }
    else
        for (size_t itemIndex = 0; itemIndex < renderObjects.size(); ++itemIndex)
            prepareItem(renderObjects[itemIndex], nullptr);
    if (retainedView && loopProfile)
    {
        static int retainedLogCount = 0;
        static const int retainedLogEvery = std::max(1, std::atoi(std::getenv("ENGINE_RENDER_PHASE_LOG")));
        if ((++retainedLogCount % retainedLogEvery) == 0)
            std::printf("[RetainedDraws] hits %zu, rebuilt %zu, mismatches %zu, records %zu\n",
                retainedView->hits, retainedView->misses, retainedView->mismatches, retainedView->draws.size());
    }
    if (retainedView) retainedView->hits = retainedView->misses = 0;
    if (loopProfile)
    {
        static int loopLogCount = 0;
        const size_t misses = std::exchange(Engine::Rendering::g_materialRecordMisses, size_t(0));
        static const int loopLogEvery = std::max(1, std::atoi(std::getenv("ENGINE_RENDER_PHASE_LOG")));
        if ((++loopLogCount % loopLogEvery) < 2)
            std::printf("[RenderLoop] %s: filter %.3f (%zu), setup %.3f (%zu), material+lights %.3f (%zu), pipeline+rest %.3f (%zu) ms | material %.3f, terrain+texture %.3f, shadow params %.3f, probes+lights %.3f, fades+wind %.3f\n",
                shadowOnly ? "shadow" : "camera", loopSections[0], loopSectionCounts[0], loopSections[1], loopSectionCounts[1],
                loopSections[2], loopSectionCounts[2], loopSections[3], loopSectionCounts[3],
                loopSections[4], loopSections[5], loopSections[6], loopSections[7], loopSections[2]);
        if ((loopLogCount % loopLogEvery) < 2) std::printf("[RenderLoop] material record misses %zu\n", misses);
    }
    const auto materialFootprintStart = RenderClock::now();
    PassTimings().materialDrawLoopMs = std::chrono::duration<double,
        std::milli>(materialFootprintStart - materialDrawLoopStart).count();
    // The camera's request already covers every shadow cascade (offscreen
    // casters included), so the shadow view does not ask again: 0.5 ms of
    // shadow recording with per-cell objects, 1.8 ms with shared prefab parts
    // (ForestFloor, 2026-11-22), and resident texture memory unchanged
    // (770 / 773 MiB). ENGINE_SHADOW_FOOTPRINTS=1 brings it back.
    static const bool shadowFootprints=[]{ const char* v=std::getenv("ENGINE_SHADOW_FOOTPRINTS"); return v && v[0]=='1'; }();
    // Texture footprints only feed texture residency requests, which nothing
    // later in recording reads: they run on their own thread from a copy of
    // the draws' inputs, overlapping the rest of recording (~1.1 ms of the
    // camera's main thread), and join when this view returns.
    // ENGINE_ASYNC_FOOTPRINTS=0 runs them inline (A/B).
    struct FootprintJoin { Engine::Threading::FrameJob job; ~FootprintJoin() { if (job.Valid()) job.Get(); } } footprintJoin;
    if(!shadowOnly || shadowFootprints)
    {
        static const bool asyncFootprints = ReadEnvFlag("ENGINE_ASYNC_FOOTPRINTS", true);
        auto request = [this, sources = SceneTextureFootprints::Snapshot(preparedDraws), viewProjection,
            detailWidth, detailHeight, shadowViewProjections, shadowCascadeCount,
            resolution = m_directionalShadowResolution,
            view = reinterpret_cast<uintptr_t>(cam) ^ (uintptr_t(viewportWidth) << 1) ^
                (uintptr_t(viewportHeight) << 17)]()
        {
            SceneTextureFootprints::Request(sources, viewProjection, detailWidth, detailHeight,
                shadowViewProjections, shadowCascadeCount, resolution, &m_caches->textureFootprint, view);
        };
        if (asyncFootprints) footprintJoin.job = Engine::Threading::FrameJob(std::move(request));
        else request();
    }
    if (performanceHeatMode)
    {
        // Object.hlsl reads a negative editor-bone slot as "Performance view":
        // morphParams.z = -(1 + heat), heat in [0, 1] from cold (blue) to hot (red).
        std::vector<float> heat;
        m_performanceHeat.Resolve(performanceHeatInputs, heat);
        for (size_t index = 0; index < performanceHeatDraws.size(); ++index)
            preparedDraws[performanceHeatDraws[index]].objectData.morphParams.z =
                -(1.f + heat[index]);
    }
    if (buildingsMode)
    {
        // Object.hlsl PerformanceHeatColor: flat colour by what the draw is
        // (morphParams.z -160 - Mesh::debugCategory). Tagged draws always: terrain-format
        // meshes (far buildings) carry a positive z of their own.
        for (auto& draw : preparedDraws)
            if (draw.meshConfig.front.debugCategory != 0 || draw.objectData.morphParams.z <= 0.f)
                draw.objectData.morphParams.z = -160.f - float(draw.meshConfig.front.debugCategory);
    }
    if (levelMode)
    {
        // Object.hlsl PerformanceHeatColor: flat colour by level (morphParams.z -150).
        for (auto& draw : preparedDraws)
            if (draw.objectData.morphParams.z <= 0.f) draw.objectData.morphParams.z = -150.f;
    }
    if (detailHeatMode)
    {
        // Object.hlsl colours each pixel by its geometry and texture detail.
        // Meshes without instanced LOD bands pass their mean triangle edge,
        // which the shader compares with the pixel footprint. Terrain is a
        // height grid, so its edge is the grid spacing (ground area over
        // triangles); other meshes use half their box surface as the area.
        for (auto& draw : preparedDraws)
        {
            if (draw.objectData.morphParams.z > 0.f) continue;
            draw.objectData.morphParams.z = -100.f;
            const auto& mf = draw.meshConfig.front;
            if (!draw.mesh || draw.meshConfig.instanceLodBand >= 0 || draw.frameItemIndex >= frameRenderItems.size())
                continue;
            if ((mf.instanced && !mf.hasInstanceSource) || !mf.sourceHasBounds) continue;
            const uint32_t elements = mf.sourceElements;
            if (elements < 3) continue;
            const auto& item = frameRenderItems[draw.frameItemIndex];
            const glm::mat4 world = mf.instanced ? glm::mat4(1.f) : item.world;
            const auto bounds = Engine::Rendering::TransformBounds(mf.sourceBoundsMinimum, mf.sourceBoundsMaximum, world);
            const glm::vec3 size = glm::max(bounds.maximum - bounds.minimum, glm::vec3(1.e-3f));
            const float area = item.terrainSurface ? size.x * size.z
                : size.x * size.y + size.y * size.z + size.z * size.x;
            const float edge = std::sqrt(2.f * area / (elements / 3.f));
            draw.objectData.morphParams.z = -1000.f - std::min(edge, 6000.f);
        }
        // Occlusion debug: draws the CPU test would hide (-9000 = magenta).
        for (auto& draw : preparedDraws)
            if (draw.frameItemIndex < occlusionMarked.size() && occlusionMarked[draw.frameItemIndex])
                draw.objectData.morphParams.z = -9000.f;
    }
    if (coverageMode)
    {
        // Reuses the Performance heat colours (Object.hlsl): heat 1 (red)
        // for terrain, heat 0.5 (green, never confused with sky) for
        // everything else.
        for (auto& draw : preparedDraws)
        {
            if (draw.objectData.morphParams.z > 0.f) continue;
            const bool terrain = draw.frameItemIndex < frameRenderItems.size() &&
                frameRenderItems[draw.frameItemIndex].terrainSurface;
            draw.objectData.morphParams.z = terrain ? -2.f : -1.5f;
        }
    }
    if (triangleMode)
    {
        // Object.hlsl colours each triangle from SV_PrimitiveID (see
        // IsTriangleDraw). Positive values are the editor weight-paint bone.
        for (auto& draw : preparedDraws)
            if (draw.objectData.morphParams.z <= 0.f)
                draw.objectData.morphParams.z = -20000.f;
    }
    if (!shadowOnly && Engine::Rendering::ImpostorBorders().load(std::memory_order_relaxed))
    {
        // ObjectFades.hlsli ImpostorBorder: texture flag 256 on impostors (1024 + 32).
        for (auto& draw : preparedDraws)
            if (const auto flags = static_cast<uint32_t>(draw.objectData.materialParams.w); (flags & 1056u) == 1056u)
                draw.objectData.materialParams.w = static_cast<float>(flags | 256u);
    }
    const auto materialRecordStart = RenderClock::now();
    PassTimings().materialFootprintMs = std::chrono::duration<double,
        std::milli>(materialRecordStart - materialFootprintStart).count();
    const auto phaseMark_p6 = std::chrono::steady_clock::now();
    // Terrain virtual texture (camera views): configured from the scene's
    // terrain manager; the terrain draws it covers read it (Object.hlsl) and
    // are drawn into it at the start of submission (phase 9).
    bool terrainVirtualTextureActive = false;
    if (!shadowOnly && m_terrainVirtualTexturePipeline)
    {
        Engine::Rendering::TerrainVirtualTexture::Settings settings;
        TerrainManagerFrame liveManager;
        const TerrainManagerFrame* manager = nullptr;
        if (const auto* constants = RecordingConstants(); constants && constants->terrain)
            manager = constants->terrain->managers.empty() ? nullptr : &constants->terrain->managers.front();
        else if (const auto& managers = m_scene.GetComponents<Engine::Components::TerrainManager>(); !managers.empty())
        {
            liveManager.virtualTexture = managers.front()->virtualTexture;
            liveManager.virtualTextureLevels = managers.front()->virtualTextureLevels;
            liveManager.virtualTextureResolution = managers.front()->virtualTextureResolution;
            liveManager.virtualTextureTexelMillimetres = managers.front()->virtualTextureTexelMillimetres;
            manager = &liveManager;
        }
        if (manager)
        {
            // ENGINE_TERRAIN_VIRTUAL_TEXTURE=0/1 overrides the property (A/B runs).
            static const int overrideValue = [] {
                const char* v = std::getenv("ENGINE_TERRAIN_VIRTUAL_TEXTURE");
                return v ? (v[0] == '1' ? 1 : 0) : -1;
            }();
            settings.enabled = overrideValue >= 0 ? overrideValue == 1 : manager->virtualTexture;
            settings.levels = uint32_t(std::max(manager->virtualTextureLevels, 1));
            settings.resolution = uint32_t(std::max(manager->virtualTextureResolution, 64));
            settings.texelSize = manager->virtualTextureTexelMillimetres * .001f;
        }
        if (!m_terrainVirtualTexture) m_terrainVirtualTexture = std::make_unique<Engine::Rendering::TerrainVirtualTexture>();
        terrainVirtualTextureActive = m_terrainVirtualTexture->Configure(m_graphicsProvider, settings);
        if (terrainVirtualTextureActive)
        {
            glm::vec4 constants = m_terrainVirtualTexture->ShaderConstants();
            static const bool vtDebug = std::getenv("ENGINE_TERRAIN_VT_DEBUG") != nullptr;
            static const int vtDebugLevel = vtDebug ? std::max(1, std::atoi(std::getenv("ENGINE_TERRAIN_VT_DEBUG"))) : 0;
            if (vtDebug) constants.w = 1.f + float(vtDebugLevel);
            const auto arrays = m_terrainVirtualTexture->Textures();
            // Terrain draws bind through slot 26, and the submission loop then
            // rebinds every slot up to the highest count bound so far from the
            // next draw's own array: slots 16-23 hold the view's cookies and
            // IES profiles (BindPhotometryTextures), so every draw carries them
            // there, or the sun's cookie turns black for later draws (grass
            // after terrain went dark).
            std::array<const Engine::Graphics::IGraphicsTexture*, 8> photometry{};
            for (size_t i = 0; i < photometryTextures.size() && i < photometry.size(); ++i)
                photometry[i] = photometryTextures[i].get();
            for (auto& draw : preparedDraws)
            {
                for (size_t i = 0; i < photometry.size(); ++i) draw.textures[16 + i] = photometry[i];
                if (Engine::Rendering::TerrainVirtualTexture::Fills(draw))
                {
                    draw.objectData.terrainTrailReserved = constants;
                    for (uint32_t i = 0; i < 3; ++i) draw.textures[24 + i] = arrays[i];
                    draw.textureSlotCount = std::max(draw.textureSlotCount, 27u);
                }
            }
        }
    }
    // Render phase 6: apply screen LOD, upload object records, and build instance batches.
    slowRenderLog.Mark(6);
    if (MeshStateVerifyEnabled())
    {
        VerifyMeshDrawConfigs(preparedDraws, frameRenderItems, shadowOnly ? 1 : 0);
        VerifyMeshRenderStates(preparedDraws, frameRenderItems, shadowOnly ? 1 : 0);
    }
    // Pipelined frame: from here on this pass reads its packet and the mesh
    // render states (A4). The camera pass waited for its occlusion buffer in visibility; an early
    // build nothing adopted (it reads occluder vertices) is joined first.
    // From then on the live meshes may change under this pass (the phase 7
    // check below is skipped: it would compare with the next frame's meshes).
    bool frontHalfReleased = false;
    if (frontHalfDone.signal)
    {
        if (!shadowOnly)
        {
            std::lock_guard<std::recursive_mutex> earlyLock(m_earlyCameraOcclusionMutex);
            if (earlyOcclusion.job.valid() && earlyOcclusion.camera != cam) earlyOcclusion.job.wait();
        }
        frontHalfDone.Fire();
        frontHalfReleased = true;
    }
    // Fixed editor LOD selection suppresses the other bands. Remove their
    // distance crossfade before publishing records or the selected band fades
    // into missing geometry (near LOD disappears beyond its first threshold).
    if (includeEditorVisuals && !shadowOnly && instanceLodDisplayOverride >= 0)
        for (auto& draw : preparedDraws)
            draw.objectData.geometryFade = Engine::Rendering::ResolveLodPreviewFade(
                draw.objectData.geometryFade, includeEditorVisuals, shadowOnly,
                instanceLodDisplayOverride);
    if (temporalDitherFrame > 0.f)
        for (auto& draw : preparedDraws) draw.objectData.skinParams.z = temporalDitherFrame;
    for (auto& draw : preparedDraws) draw.objectData.skinParams.w = lodFadeFraction;
    {
        // Near/far cell handover (Rendering/CellHandover.h), camera views only.
        const auto* frameConstants = RecordingConstants();
        const auto& handover = frameConstants ? frameConstants->handover : Engine::Rendering::CellHandover::Get();
        // ENGINE_HANDOVER_OFF=1 (diagnostic): no handover clipping at all.
        static const bool handoverOff = ReadEnvFlag("ENGINE_HANDOVER_OFF", false);
        if (!shadowOnly && !handoverOff && handover.scene == &m_scene)
            for (auto& draw : preparedDraws)
                if (draw.mesh && draw.meshConfig.handoverRole > 0)
                {
                    draw.objectData.viewTextureParams.y = handover.grid.x;
                    draw.objectData.viewTextureParams.z = handover.grid.y;
                    draw.objectData.viewTextureParams.w = draw.meshConfig.handoverRole == 2 ? -handover.grid.z : handover.grid.z;
                    for (size_t i = 0; i < handover.cells.size(); ++i)
                        draw.objectData.handoverCells[i] = handover.cells[i];
                }
    }
    if(!shadowOnly && !(includeEditorVisuals && instanceLodDisplayOverride >= 0)) for(auto& draw:preparedDraws)
        if(SceneRendererDrawPreparation::ScreenLodPolicy(*this, draw, includeEditorVisuals)) draw.drawData.flags|=0x00800000u;
    SceneRendererObjectRecordUpload recordUpload(
        *this, preparedDraws, shadowOnly);
    PassTimings().materialRecordUploadMs = std::chrono::duration<double,
        std::milli>(RenderClock::now() - materialRecordStart).count();
    PassTimings().materialMs = std::chrono::duration<double,std::milli>(RenderClock::now()-materialStart).count();
    if (collectDetailCost && !detailCostInput.groups.empty())
    {
        auto& collector = GetDetailCostCollector();
        collector.lastLaunch = std::chrono::steady_clock::now();
        // Keep snapshots of tiles seen in the last ~3 s of launches.
        const uint32_t launch = collector.launch++;
        for (auto entry = collector.snapshots.begin(); entry != collector.snapshots.end();)
            if (launch - entry->second.launch > 30u) entry = collector.snapshots.erase(entry); else ++entry;
        collector.job = Engine::Rendering::RenderJobs::Get().Submit(
            [input = std::move(detailCostInput)]() { return Engine::Rendering::BuildDetailCostCurve(input); });
    }
    PassTimings().materialPipelineMs = materialPipelineMs;
    PassTimings().materialGeometryBindingMs = materialGeometryBindingMs;
    PassTimings().materialOtherMs = std::max(0.0,
        PassTimings().materialMs-materialPipelineMs-materialGeometryBindingMs);
    PassTimings().candidateDraws=preparedDraws.size();
    using AutomaticGroup = Engine::Rendering::DrawBatchPreparation::Group;
    const auto phaseMark_p6Batching = std::chrono::steady_clock::now();
    auto instanceBatching = SceneInstanceBatching::Prepare(*this,
        preparedDraws, shadowOnly, automaticInstancing, includeEditorVisuals);
    if (traceLayer && !shadowOnly)
        for (const auto& draw : preparedDraws)
            PassTimings().traceDraws += TracedObject(draw.object);
    auto& automaticGroups = instanceBatching.automaticGroups;
    auto& instanceTiles = instanceBatching.instanceTiles;
    auto* residentPlacementPool = instanceBatching.residentPlacementPool;
    // Occlusion probe (ENGINE_OCCLUSION_PROBE=<x>,<z>,<radius>;<dir>;<first>;
    // <last>): a log of every occlusion test of placements and objects within
    // the circle (InstanceCull.hlsl ProbeRecord) in a u1 buffer, written to
    // <dir>/probe_<render serial>.bin for those serials.
    const Engine::Graphics::IGraphicsBuffer* occlusionHistory = nullptr;
    {
        auto* contexts = m_graphicsProvider ? m_graphicsProvider->GetContextFactory() : nullptr;
        if (OcclusionProbe().active && !shadowOnly && gpuDepthPyramid && contexts && contexts->SupportsComputeWriteBuffer1())
        {
            const uint64_t bytes = uint64_t(16u + 65535u * 16u) * sizeof(uint32_t);
            if (!m_occlusionHistory || m_occlusionHistory->GetSize() < bytes)
            {
                const std::vector<uint8_t> zeros(size_t(bytes), 0u);
                if (m_occlusionHistory) RetireSceneBuffer(std::move(m_occlusionHistory));
                m_occlusionHistory = m_graphicsProvider->GetBufferFactory()->CreateBuffer(
                    Engine::Graphics::IGraphicsBuffer::Usage::StorageBuffer,
                    Engine::Graphics::IGraphicsBuffer::AccessMode::Default, bytes, zeros.data(), sizeof(uint32_t));
            }
            occlusionHistory = m_occlusionHistory.get();
        }
    }
    // Prepass visibility culling (SceneSettings::prepassVisibilityCulling;
    // ENGINE_PREPASS_VISIBILITY=0/1 overrides): camera pool batches keep a
    // compacted list beside their visible list.
    const bool prepassVisibility = !shadowOnly && residentPlacementPool && [&] {
        static const char* overrideValue = std::getenv("ENGINE_PREPASS_VISIBILITY");
        // 2 (verification): odd frames only, so consecutive frames of a still
        // camera compare the two.
        if (overrideValue && overrideValue[0] == '2')
            return (FrameSerial() & 1u) != 0;
        if (overrideValue && overrideValue[0]) return overrideValue[0] != '0';
        return FrameSettings().prepassVisibilityCulling;
    }() && m_foliageIdPipelines[0] && m_foliageIdPipelines[1];
    // GPU-resident placement pool: copy this frame's changed ranges in before
    // the culls and draws below read it (PersistentInstancePool::FlushUploads).
    const auto phaseMark_p6Flush = std::chrono::steady_clock::now();
    if (residentPlacementPool)
    {
        auto flushLock = LockRecordingShared();
        m_caches->persistentInstances.FlushUploads(context, m_graphicsProvider);
    }
    const auto phaseMark_p6Lod = std::chrono::steady_clock::now();
    auto& drawViewStats = shadowOnly
        ? PassTimings().shadowVisibility
        : PassTimings().cameraVisibility;
    drawViewStats.drawGroups += automaticGroups.size();
    std::set<std::pair<uintptr_t, uintptr_t>> materialGroupKeys;
    for (const auto& draw : preparedDraws)
        materialGroupKeys.emplace(reinterpret_cast<uintptr_t>(draw.material),
            reinterpret_cast<uintptr_t>(draw.pipeline));
    drawViewStats.materialGroups += materialGroupKeys.size();
    // ENGINE_DRAW_DUMP=<file>[,<frame>]: the camera view's prepared draws at
    // that render frame (default 300), one tab-separated line each: object
    // path, mesh file, material file, material pointer, triangles, whether
    // it went into an automatic batch. Which objects are separate draws.
    if (!shadowOnly)
        if (static const char* dump = std::getenv("ENGINE_DRAW_DUMP"); dump && *dump)
        {
            static uint64_t frame = 0;
            static const uint64_t at = [] {
                const char* comma = std::strchr(std::getenv("ENGINE_DRAW_DUMP"), ',');
                return comma ? uint64_t(std::strtoull(comma + 1, nullptr, 10)) : uint64_t(300);
            }();
            if (++frame == at)
            {
                std::string file(dump);
                if (const auto comma = file.find(','); comma != std::string::npos) file.resize(comma);
                if (FILE* out = std::fopen(file.c_str(), "w"))
                {
                    for (const auto& draw : preparedDraws)
                    {
                        std::string path;
                        for (const auto* o = draw.object; o; o = o->Parent) path = o->name + (path.empty() ? "" : "/" + path);
                        std::fprintf(out, "%s\t%s\t%s\t%p\t%u\n", path.c_str(),
                            draw.meshState ? draw.meshState->geometry.filePath.c_str() : "",
                            draw.materialRecord ? draw.materialRecord->filePath.c_str() : "",
                            static_cast<const void*>(draw.material), draw.indexCount / 3u);
                    }
                    std::fclose(out);
                }
            }
        }

    const auto ensureRecordsUploaded = [&recordUpload]()
    {
        recordUpload.EnsureUploaded();
    };
    if(!shadowOnly)
    {
        context->SetStructuredBuffer(6,m_lightDataBuffer.get()); context->SetStructuredBuffer(7,m_objectDataBuffer.get());
        context->SetStructuredBuffer(8,RecordingBoneBuffer()); context->SetStructuredBuffer(10,m_emptyMorphDeltaBuffer.get());
        context->SetStructuredBuffer(11,m_emptyMorphWeightBuffer.get());
        // The material shader declares these buffers even when its clustered
        // branch is disabled. Bind valid zero data so DX12 never leaves the
        // corresponding root descriptors unset.
        context->SetStructuredBuffer(14, clusteredLightingEnabled
            ? m_clusterHeaderBuffer.get() : m_emptyMorphDeltaBuffer.get());
        context->SetStructuredBuffer(15, clusteredLightingEnabled
            ? m_clusterLightIndexBuffer.get() : m_emptyMorphWeightBuffer.get());
        // Last frame's screen-space AO (or an invalid placeholder).
        context->SetStructuredBuffer(47,
            Engine::Rendering::SceneRendererLighting::AmbientOcclusionBuffer(*this));
    }

    SceneRendererGeometrySubmission geometrySubmission(*this, context);

    SceneRendererLodSelection lodSelection;
    lodSelection.Prepare(*this, preparedDraws, cam, cameraPosition,
        viewProjection, detailWidth, detailHeight, instanceViewOrdinal,
        shadowOnly, includeEditorVisuals,
        instanceLodDisplayOverride);
    if (!shadowOnly)
        for (const auto& draw : preparedDraws)
            if (draw.frameItemIndex < frameRenderItems.size() && lodSelection.IsBeyondFinalLod(draw) &&
                IsFunnelMesh(frameRenderItems[draw.frameItemIndex]))
                PassTimings().visibilityFunnel.meshBeyondDistance.Add(1,
                    FunnelMeshTriangles(frameRenderItems[draw.frameItemIndex]));
    const auto selectedLodDraws = lodSelection.SelectedGpuLodDraws(shadowOnly);
    auto& lodDrawMetrics = shadowOnly
        ? PassTimings().shadowSelectedLodDraws
        : PassTimings().colorSelectedLodDraws;
    for (size_t lod = 0; lod < selectedLodDraws.size(); ++lod)
        lodDrawMetrics[lod] += selectedLodDraws[lod];
    auto& screenPlacementLevels = lodSelection.PlacementLevels();
    const auto phaseMark_p6End = std::chrono::steady_clock::now();
    std::vector<Engine::Rendering::PreparedInstanceDraw>* instanceDrawCapture = nullptr;
    // Hoisted culls (camera view): while deferCulls is set, instanced batches
    // record their cull dispatches here and only capture their draws; the
    // flush then runs every reset, one set of barriers, every cull and one
    // more set, instead of two GPU drains per batch between the draws.
    struct DeferredCull
    {
        const Engine::Graphics::IPipelineState* pipeline = nullptr;
        const Engine::Graphics::IGraphicsBuffer* input = nullptr;
        const Engine::Graphics::IGraphicsBuffer* pool = nullptr;
        const Engine::Graphics::IGraphicsBuffer* occlusion = nullptr;
        const Engine::Graphics::IGraphicsBuffer* output = nullptr;
        // Occlusion probe log (u1), while ENGINE_OCCLUSION_PROBE runs.
        const Engine::Graphics::IGraphicsBuffer* history = nullptr;
        std::array<uint8_t, 128> reset{}, cull{};
        uint32_t size = 0, groups = 0;
        // Instance batches schedule their visibility readback after the flush.
        Engine::Rendering::PersistentInstanceBatches::Batch* batch = nullptr;
        uint32_t lod = 0;
        uint64_t view = 0;
    };
    static_assert(sizeof(Engine::Rendering::InstanceCullConstants) <= 128);
    std::vector<DeferredCull> deferredCulls;
    bool deferCulls = false;
    // Two-phase occlusion: a hoisted pool batch's retest of what last frame's
    // depth hid (InstanceCull.hlsl mode 3) and its second draw, run once the
    // opaque draws are in (runRetests, before the first transparent draw).
    struct Retest
    {
        const Engine::Graphics::IGraphicsBuffer* input = nullptr;   // the batch's output
        const Engine::Graphics::IGraphicsBuffer* pool = nullptr;
        const Engine::Graphics::IGraphicsBuffer* output = nullptr;  // the batch's retest list
        std::array<uint8_t, 128> reset{}, cull{};
        uint32_t size = 0, groups = 0;
        Engine::Rendering::PreparedInstanceDraw draw;
        size_t group = 0;
        bool drawReady = false;
    };
    std::vector<Retest> retests;
    // Sized from the largest earlier pass on this thread: growing these from
    // empty every pass copied each record several times (~0.9 % of the
    // simulation thread, 2026-12-06 profile).
    static thread_local size_t deferredCullHint = 0, retestHint = 0;
    deferredCulls.reserve(deferredCullHint);
    retests.reserve(retestHint);
    // Parallel tile gathering (hoisted camera culls): an instanced group's
    // per-block tests and tile lists, run on a worker (collect) and used by
    // the ordered submission (replay). Collect touches no context, batch or
    // pass counter; its counters are added in on replay. Not used for screen-
    // size levels, the editor's fixed-level view, traces or sorted tiles
    // (those paths write shared state); `usable` is false then.
    enum FunnelStep : uint8_t { FunnelOutside, FunnelTerrainHidden, FunnelBeyond };
    struct GroupGather
    {
        bool collect = true, usable = true;
        struct Slot
        {
            std::vector<Engine::Rendering::InstanceTileRecord> tiles;
            uint32_t count = 0;
            // The batch looked up on the worker (tiles sorted, key built),
            // when lookedUp; the replay uses it if it builds the same key.
            Engine::Rendering::PersistentInstanceBatches::Key key;
            Engine::Rendering::PersistentInstanceBatches::Prefetch prefetch;
            bool lookedUp = false;
        };
        std::vector<Slot> slots;
        size_t next = 0;
        RenderVisibilityFunnel::Count funnel[3];
        uint64_t terrainHiddenBlocks = 0, terrainHiddenPlacements = 0;
        // Parallel replay (shadow pass, todo.md C1): the replay runs on a job
        // and writes its counters, culls and draws here; the pass adds them
        // to its own in item order afterwards.
        bool parallel = false;
        RenderCpuTimings timings;
        std::vector<DeferredCull> culls;
        std::vector<Engine::Rendering::PreparedInstanceDraw>* capture = nullptr;
        uint64_t shadowGpuGrassBatches = 0, shadowDrawnPlacements = 0, shadowDrawnTriangles = 0;
    };
    // The placement pool's stats of this pass so far (set after each
    // instanced group; the same values for every group of a pass).
    const auto assignPoolStats = [&]()
    {
        auto poolLock = LockRecordingShared();   // the other pass may be changing the pool
        const auto& stats=m_caches->persistentInstances.stats;
        auto& storage=PassTimings().instances;
        storage.newBytes=stats.newBytes-poolBefore.newBytes;
        storage.editedBytes=stats.editedBytes-poolBefore.editedBytes;
        storage.growthBytes=stats.growthBytes-poolBefore.growthBytes;
        storage.residentBytes=m_caches->persistentInstances.ResidentBytes();
        storage.preparedRecords=stats.preparedRecords-poolBefore.preparedRecords;
        storage.preparationWorkerPasses=stats.workerPasses-poolBefore.workerPasses;
        PassTimings().grassPlacementUploadBytes=stats.newBytes+stats.editedBytes+stats.growthBytes-
            poolBefore.newBytes-poolBefore.editedBytes-poolBefore.growthBytes;
    };
    const auto submitAutomaticGroup = [&](const AutomaticGroup& group,
        const glm::mat4& cullViewProjection, uint32_t objectBase,
        Engine::Graphics::IPipelineState* pipeline,
        const std::vector<uint8_t>* visibility,
        GroupGather* gather = nullptr)
        -> SubmittedGeometry
    {
        // A shadow cascade recording on a job records into its own packet
        // (SceneRendererDirectionalShadowSubmission, todo.md C1).
        Engine::Graphics::IGraphicsContext* const recordContext =
            t_shadowCascadeContext ? t_shadowCascadeContext : context;
        const auto& representative=preparedDraws[group.members.front()];
        const bool screenColor=!shadowOnly && !visibility &&
            instanceLodDisplayOverride < 0 &&
            SceneRendererDrawPreparation::ScreenLodPolicy(*this,
                representative, includeEditorVisuals);
        // The group's meshes as prepared (MeshRenderState), not the live ones.
        const auto& representativeState=*representative.meshState;
        if(gather && !representativeState.geometry.instanced) gather->usable=false;
        if(representativeState.geometry.instanced)
        {
            static const bool sortedTiles=ReadEnvFlag("ENGINE_SORT_BLOCK_TILES",false);
            if(gather && gather->collect && (screenColor || traceLayer || sortedTiles ||
                (includeEditorVisuals && instanceLodDisplayOverride>=0)))
            { gather->usable=false; return {}; }
            const bool collecting=gather && gather->collect;
            GroupGather* const replay=gather && !gather->collect && gather->usable ? gather:nullptr;
            // On a job of the parallel replay: counters, culls and draws into
            // the item's own (GroupGather), no recording lock but for buffer
            // creation (Acquire's createLock).
            const bool parallelReplay=replay && replay->parallel;
            struct TimingsScope
            {
                RenderCpuTimings* previous;
                ~TimingsScope() { t_passTimingsOverride=previous; }
            } timingsScope{t_passTimingsOverride};
            if(parallelReplay) t_passTimingsOverride=&replay->timings;
            auto& passCulls=parallelReplay ? replay->culls : deferredCulls;
            auto* const drawCapture=parallelReplay ? replay->capture : instanceDrawCapture;
            // Counters of skipped blocks: the pass's, or the gather's while collecting.
            const auto countTerrainHidden=[&](uint32_t placements)
            {
                if(collecting) { ++gather->terrainHiddenBlocks; gather->terrainHiddenPlacements+=placements; }
                else { ++PassTimings().terrainHiddenBlocks; PassTimings().terrainHiddenPlacements+=placements; }
            };
            if(replay)
            {
                auto& funnel=PassTimings().visibilityFunnel;
                funnel.placementOutsideView+=replay->funnel[FunnelOutside];
                funnel.placementTerrainHidden+=replay->funnel[FunnelTerrainHidden];
                funnel.placementBeyondDistance+=replay->funnel[FunnelBeyond];
                PassTimings().terrainHiddenBlocks+=replay->terrainHiddenBlocks;
                PassTimings().terrainHiddenPlacements+=replay->terrainHiddenPlacements;
            }
            SubmittedGeometry submitted{};
            const bool gpuLod=(representative.drawData.flags & 0x00100000u)!=0;
            // ENGINE_BLOCK_DISTANCE_CULL=0 turns the whole-block distance test off (A/B).
            static const bool blockDistanceCull=ReadEnvFlag("ENGINE_BLOCK_DISTANCE_CULL",true);
            const int lodCount=gpuLod ? representative.gpuMaximumLod+1:1;
            // Ground cover tiles: nearest and farthest distance from the
            // camera to each member's bounds (x < 0 until computed), so a
            // level or a short-reach range whose distances miss the whole
            // tile is left out of that batch. The GPU cull would reject
            // every plant of it anyway; this saves recording it (a field
            // has ~13 species ranges at 3 levels over every tile in reach).
            // ENGINE_COVER_TILE_SKIP=0 turns it off, for A/B runs.
            static const bool coverSkipEnabled=[]{ const char* v=std::getenv("ENGINE_COVER_TILE_SKIP"); return !(v && v[0]=='0'); }();
            const bool coverSkip=coverSkipEnabled && instanceLodDisplayOverride<0 && gpuLod &&
                representative.meshConfig.instanceLodBand<0 && representative.objectData.placementFade.y>0.f;
            std::vector<glm::vec2> memberDistances;
            const auto memberDistance=[&](size_t index)->glm::vec2
            {
                if(memberDistances.empty()) memberDistances.assign(preparedDraws.size(),glm::vec2(-1.f));
                auto& value=memberDistances[index];
                if(value.x>=0.f) return value;
                const auto& draw=preparedDraws[index];
                if(!draw.meshConfig.hasBounds) return value={0.f,1.e30f};
                const auto bounds=Engine::Rendering::TransformBounds(
                    draw.meshConfig.boundsMinimum,draw.meshConfig.boundsMaximum,draw.objectData.world);
                value.x=glm::length(glm::clamp(cameraPosition,bounds.minimum,bounds.maximum)-cameraPosition);
                value.y=glm::length(glm::max(glm::abs(bounds.minimum-cameraPosition),
                    glm::abs(bounds.maximum-cameraPosition)));
                return value;
            };
            // Owner cull groups (Mesh::InstanceCullGroup): each group's box is
            // tested once per view, against the side planes and, in the camera
            // view, the CPU occlusion buffer (the same tests as a block's), and
            // the result kept for every later part of this view. A building's
            // ~100 parts each held one block of it, all tested one by one
            // (~17 % of the simulation thread at Times Square, 2026-12-05).
            // ENGINE_CULL_GROUPS=0 turns it off (A/B).
            static const bool groupCullingEnabled=ReadEnvFlag("ENGINE_CULL_GROUPS",true);
            static const bool groupOcclusionEnabled=ReadEnvFlag("ENGINE_BLOCK_TERRAIN_OCCLUSION",true);
            const bool groupCulling=groupCullingEnabled;
            const bool groupOcclusion=groupOcclusionEnabled && !shadowOnly && !screenColor && occlusionBuffer;
            enum : uint8_t { GroupVisible=0, GroupOutside=1, GroupHidden=2 };
            // Per group: bit 0 view tested, bit 1 outside, bit 2 occlusion
            // tested, bit 3 hidden (cleared when the view or frame changes).
            struct GroupTable
            {
                glm::mat4 view{0.f};
                const void* occlusion=nullptr;
                uint64_t serial=0;
                std::vector<uint8_t> bits;
            };
            // Per recording thread (the shadow pass records on a worker).
            static thread_local GroupTable groupTable;
            if(groupCulling && (groupTable.serial!=instanceSerial || groupTable.view!=cullViewProjection ||
                groupTable.occlusion!=occlusionBuffer.get()))
            {
                groupTable.serial=instanceSerial;
                groupTable.view=cullViewProjection;
                groupTable.occlusion=occlusionBuffer.get();
                std::fill(groupTable.bits.begin(),groupTable.bits.end(),uint8_t(0));
            }
            const auto groupState=[&](const Engine::Components::Mesh::InstanceCullGroup& cullGroup)->uint8_t
            {
                auto& table=groupTable.bits;
                if(cullGroup.index>=table.size()) table.resize(size_t(cullGroup.index)*2+64,uint8_t(0));
                uint8_t& bits=table[cullGroup.index];
                if(!(bits&1u))
                {
                    const auto& m=cullViewProjection;
                    bool outside=false;
                    for(int plane=0;plane<4 && !outside;++plane)
                    {
                        const int r=plane>>1;
                        const glm::vec4 p=glm::vec4(m[0][3],m[1][3],m[2][3],m[3][3])+
                            (plane&1 ? -1.f:1.f)*glm::vec4(m[0][r],m[1][r],m[2][r],m[3][r]);
                        const glm::vec3 corner(p.x>=0.f ? cullGroup.maximum.x:cullGroup.minimum.x,
                            p.y>=0.f ? cullGroup.maximum.y:cullGroup.minimum.y,
                            p.z>=0.f ? cullGroup.maximum.z:cullGroup.minimum.z);
                        outside=glm::dot(glm::vec3(p),corner)+p.w<0.f;
                    }
                    bits|=outside ? 3u:1u;
                }
                if(bits&2u) return GroupOutside;
                if(!groupOcclusion) return GroupVisible;
                if(!(bits&4u))
                    bits|=occlusionBuffer->IsBoxHidden(cullGroup.minimum,cullGroup.maximum) ? 12u:4u;
                return (bits&8u) ? GroupHidden:GroupVisible;
            };
            for(int residentLod=0;residentLod<lodCount;++residentLod)
            {
            // This level's geometry (GetRuntimeLodMesh), as prepared.
            const auto& sourceGeometry=gpuLod ? *representativeState.Lod(residentLod):representativeState.geometry;
            // Each level's own vertex format (the lean static one or full).
            auto* const levelPipeline=VertexFormatPipeline(pipeline,sourceGeometry.surfaceFormat);
            for(size_t rangeIndex=0;rangeIndex<sourceGeometry.instanceRanges.size();++rangeIndex)
            {
                const auto& sourceRange=sourceGeometry.instanceRanges[rangeIndex];
                if(!sourceRange.vertexCount) continue;
                // Visibility funnel: placements the CPU skips by whole blocks,
                // counted once (level 0 pass; objects for the first range,
                // triangles for every range).
                const auto funnelSkip=[&](FunnelStep which,uint32_t placements,const PreparedDraw& skipped)
                {
                    if(shadowOnly || residentLod!=0 || skipped.meshConfig.instanceLodBand>0) return;
                    auto& funnel=PassTimings().visibilityFunnel;
                    auto& step=collecting ? gather->funnel[which] : which==FunnelOutside ? funnel.placementOutsideView :
                        which==FunnelTerrainHidden ? funnel.placementTerrainHidden : funnel.placementBeyondDistance;
                    step.Add(rangeIndex==0 ? placements:0u,uint64_t(placements)*(sourceRange.vertexCount/3u));
                };
                auto* sourceIndexBuffer=sourceGeometry.IndexBuffer();
                const bool indexed=sourceIndexBuffer!=nullptr;
                // This level and range's batch key (Acquire): built by the
                // ordered submission and by the gather's lookup alike.
                const auto buildBatchKey=[&](Engine::Rendering::PersistentInstanceBatches::Key& key)
                {
                    key.assign({
                        uintptr_t(cam),uintptr_t(shadowOnly),instanceViewOrdinal,objectBase/m_objectCapacity,
                        uintptr_t(sourceGeometry.VertexBuffer()),uintptr_t(levelPipeline),sourceRange.firstVertex,sourceRange.vertexCount,
                        uintptr_t(residentLod) | (uintptr_t(representative.meshConfig.instanceLodBand+1)<<8),representative.drawData.flags,representative.drawData.lightCount,uintptr_t(representative.doubleSided),uintptr_t(representative.castsShadow)});
                    // Bound slots only (count first, so keys stay unambiguous): the
                    // 30-slot array, mostly empty, doubled the hash and compare.
                    size_t textureCount=representative.textures.size();
                    while(textureCount && !representative.textures[textureCount-1]) --textureCount;
                    key.push_back(textureCount);
                    for(size_t t=0;t<textureCount;++t) key.push_back(uintptr_t(representative.textures[t]));
                    if(indexed) key.push_back(uintptr_t(sourceIndexBuffer));
                    if(!automaticInstancing) key.push_back(uintptr_t(representative.object));
                };
                // Camera sorting must not invalidate unchanged tile metadata.
                // Usually already in order (members and blocks keep theirs).
                const auto tileOrder=[](const auto& first,const auto& second) {
                    return std::tie(first.range.z,first.range.x)<std::tie(second.range.z,second.range.x);
                };
                // Scratch kept per recording thread (the shadow pass records on
                // a worker): cleared, not reallocated, for every range of every
                // group each frame (allocation was ~10 % of the simulation
                // thread, 2026-11-29 profile).
                static thread_local std::vector<Engine::Rendering::InstanceTileRecord> tileScratch;
                static thread_local std::vector<float> tileKeyScratch;
                auto& tiles=tileScratch;
                tiles.clear();
                // Nearest distance from the camera to each tile's block (0 for
                // others): tiles are culled and drawn nearest first, so the
                // depth pre-pass sees near forest before far and early depth
                // rejects the far trees' alpha-tested pixels (48 M
                // pre-pass pixel invocations at Vista, ~24 per screen pixel).
                auto& tileKeys=tileKeyScratch;
                tileKeys.clear();
                // Only ENGINE_SORT_BLOCK_TILES reads the keys.
                static const bool sortBlockTiles=ReadEnvFlag("ENGINE_SORT_BLOCK_TILES",false);
                uint32_t count=0;
                // Replay: this level and range's tiles, gathered on a worker.
                GroupGather::Slot* replaySlot=nullptr;
                if(replay && replay->next<replay->slots.size())
                {
                    auto& slot=replay->slots[replay->next++];
                    tiles.swap(slot.tiles);
                    count=slot.count;
                    replaySlot=&slot;
                }
                else for(auto index:group.members)
                {
                    if(visibility && !(*visibility)[index]) continue;
                    const auto& draw = preparedDraws[index];
                    if (includeEditorVisuals && !shadowOnly &&
                        instanceLodDisplayOverride >= 0)
                    {
                        if (draw.meshConfig.instanceLodBand >= 0)
                        {
                            const auto& data = draw.meshState->geometry.instanceData;
                            const int maximum = data
                                ? std::max(0, data->maximumLod) : 0;
                            if (draw.meshConfig.instanceLodBand !=
                                std::min(instanceLodDisplayOverride, maximum))
                                continue;
                        }
                        else if (gpuLod && residentLod !=
                            std::min(instanceLodDisplayOverride,
                                std::max(0, draw.gpuMaximumLod)))
                            continue;
                        else if (!gpuLod && !lodSelection.IsSelected(draw))
                            continue;
                    }
                    // Shared parts hold one tile per placement block
                    // (range-major, SceneInstanceBatching); others one per range.
                    const auto& drawState=*draw.meshState;
                    const bool blocked=drawState.usesInstanceBlocks;
                    const size_t blockCount=blocked ? drawState.InstanceBlocks().size() : 1;
                    for(size_t block=0;block<blockCount;++block)
                    {
                    const auto& tile=(*instanceTiles[index])[rangeIndex*blockCount+block];
                    if(!tile.range.y) continue;
                    float tileKey=0.f;
                    if(blocked && sortBlockTiles)
                    {
                        const auto& keyBounds=drawState.InstanceBlocks()[block];
                        tileKey=glm::length(glm::max(glm::max(keyBounds.minimum-cameraPosition,
                            cameraPosition-keyBounds.maximum),glm::vec3(0.f)));
                    }
                    // Whole blocks outside the view: the side planes only, so
                    // depth conventions do not matter (the GPU culls each
                    // placement against the full frustum anyway).
                    if(blocked)
                    {
                        const auto& bounds=drawState.InstanceBlocks()[block];
                        // The block's owner first (an assembled building): its
                        // box tested once per view for all its blocks in every part.
                        if(groupCulling && bounds.cullGroup)
                        {
                            const uint8_t state=groupState(*bounds.cullGroup);
                            if(state==GroupOutside) { funnelSkip(FunnelOutside,tile.range.y,draw); continue; }
                            if(state==GroupHidden)
                            {
                                countTerrainHidden(tile.range.y);
                                funnelSkip(FunnelTerrainHidden,tile.range.y,draw);
                                continue;
                            }
                        }
                        bool outside=false;
                        const auto row=[&](int r) { const auto& m=cullViewProjection;
                            return glm::vec4(m[0][r],m[1][r],m[2][r],m[3][r]); };
                        for(int plane=0;plane<4 && !outside;++plane)
                        {
                            const glm::vec4 p=row(3)+(plane&1 ? -1.f:1.f)*row(plane>>1);
                            const glm::vec3 corner(p.x>=0.f ? bounds.maximum.x:bounds.minimum.x,
                                p.y>=0.f ? bounds.maximum.y:bounds.minimum.y,
                                p.z>=0.f ? bounds.maximum.z:bounds.minimum.z);
                            outside=glm::dot(glm::vec3(p),corner)+p.w<0.f;
                        }
                        if(outside) { funnelSkip(FunnelOutside,tile.range.y,draw); continue; }
                        // Blocks wholly nearer than the layer's minimum distance
                        // (TerrainObjectLayer::minimumDistance: far stand-ins for
                        // what nearer cells draw themselves), in every pass.
                        if(draw.meshConfig.front.minimumDrawDistance>0.f)
                        {
                            const auto* data=bounds.data.get();
                            const float radius=data && data->hasCullStats
                                ? glm::length(glm::vec3(tile.maximum-tile.minimum)*.5f)*data->maximumMatrixNorm:0.f;
                            const float farthest=glm::length(glm::max(glm::abs(bounds.minimum-cameraPosition),
                                glm::abs(bounds.maximum-cameraPosition)))+radius;
                            if(farthest<draw.meshConfig.front.minimumDrawDistance)
                            { funnelSkip(FunnelBeyond,tile.range.y,draw); continue; }
                        }
                        // Whole blocks every placement of which the cull would
                        // reject by distance (InstanceCull.hlsl, per-placement
                        // bands): past the cull distance (lod.w), or outside this
                        // batch's level band. Bounds are widened by the largest
                        // placement radius and the coverage scale range, so a
                        // block is skipped only when none of its placements could
                        // pass. Without it every far tree was culled once per part
                        // and level each frame (~10 ms GPU, todo.md Step 0).
                        const auto* blockData=bounds.data.get();
                        bool identityWorld=true;
                        for(int r=0;r<3 && identityWorld;++r) for(int c=0;c<4;++c)
                            if(std::abs(tile.world[r][c]-(r==c ? 1.f:0.f))>1e-5f) { identityWorld=false; break; }
                        // Whole blocks behind this frame's terrain (the CPU
                        // occlusion buffer, SceneSettings::cpuOcclusionCulling):
                        // the GPU cull would reject each placement anyway, so
                        // none is uploaded or tested. The block's placement
                        // origins grown by the farthest the mesh reaches from
                        // its origin at the largest placement scale.
                        // ENGINE_BLOCK_TERRAIN_OCCLUSION=0 turns it off (A/B).
                        static const bool blockTerrainOcclusion=ReadEnvFlag("ENGINE_BLOCK_TERRAIN_OCCLUSION",true);
                        if(blockTerrainOcclusion && !shadowOnly && !screenColor && occlusionBuffer &&
                            identityWorld && blockData && blockData->hasCullStats)
                        {
                            const glm::vec3 reach=glm::max(glm::abs(glm::vec3(tile.minimum)),glm::abs(glm::vec3(tile.maximum)));
                            const float radius=glm::length(reach)*blockData->maximumMatrixNorm+
                                draw.meshConfig.deformationBoundsPadding;
                            if(occlusionBuffer->IsBoxHidden(bounds.minimum-glm::vec3(radius),bounds.maximum+glm::vec3(radius)))
                            {
                                countTerrainHidden(tile.range.y);
                                funnelSkip(FunnelTerrainHidden,tile.range.y,draw);
                                continue;
                            }
                        }
                        if(!shadowOnly && !screenColor && identityWorld && blockData && blockData->hasCullStats &&
                            draw.meshConfig.instanceLodBand>=0 && blockDistanceCull)
                        {
                            const glm::vec3 low=bounds.minimum,high=bounds.maximum;
                            const float blockNearest=glm::length(glm::max(glm::max(low-cameraPosition,cameraPosition-high),glm::vec3(0.f)));
                            const float blockFarthest=glm::length(glm::max(glm::abs(low-cameraPosition),glm::abs(high-cameraPosition)));
                            const float radius=glm::length(glm::vec3(tile.maximum-tile.minimum)*.5f)*blockData->maximumMatrixNorm;
                            const float closest=blockNearest-radius,furthest=blockFarthest+radius;
                            if(tile.lod.w>0.f && closest>=tile.lod.w)
                            { funnelSkip(FunnelBeyond,tile.range.y,draw); continue; }
                            const int band=gpuLod ? residentLod:draw.gpuLod;
                            if(band>=0)
                            {
                                const bool scaledBands=placementCoverageLod;
                                const float coverageMinimum=scaledBands ? blockData->coverageMinimum:1.f;
                                const float coverageMaximum=scaledBands ? blockData->coverageMaximum:1.f;
                                const float nearest=closest>=0.f ? closest/coverageMaximum:closest/coverageMinimum;
                                const float farthest=furthest/coverageMinimum;
                                // InstanceCull.hlsl's band widths (speed-scaled), plus a margin.
                                const float widthX=lodFadeHalf(tile.lod.x)+.5f;
                                const float widthY=lodFadeHalf(tile.lod.y)+.5f;
                                if(reviewLod>=0.f)
                                {
                                    if(!Engine::Rendering::ReviewBandVisible(band,reviewLod,tile.lod.y>=1.e19f ? 1:2)) continue;
                                }
                                else if((band==0 && nearest>tile.lod.x+widthX) ||
                                   (band==1 && (farthest<tile.lod.x-widthX || nearest>tile.lod.y+widthY)) ||
                                   (band==2 && farthest<tile.lod.y-widthY)) continue;
                            }
                        }
                    }
                    if(coverSkip && !screenColor)
                    {
                        const glm::vec2 distance=memberDistance(index);
                        // Past this range's reach (InstanceCull.hlsl, reachBits).
                        if(sourceRange.reachScale<.999f &&
                            distance.x>draw.objectData.placementFade.y*sourceRange.reachScale)
                        { funnelSkip(FunnelBeyond,tile.range.y,draw); continue; }
                        // Per-plant levels (geometryFade.w 6): the same test as
                        // the cull's root-distance bands, on the tile's bounds.
                        if(!shadowOnly && draw.objectData.geometryFade.w>=5.5f)
                        {
                            const float first=tile.lod.x,second=tile.lod.y; // what the cull compares
                            const float firstWidth=lodFadeHalf(first)+.5f;
                            const float secondWidth=lodFadeHalf(second)+.5f;
                            if(reviewLod>=0.f)
                            {
                                if(!Engine::Rendering::ReviewBandVisible(residentLod,reviewLod,second>=1.e19f ? 1:2)) continue;
                            }
                            else if((residentLod==0 && distance.x>first+firstWidth) ||
                               (residentLod==1 && (distance.y<first-firstWidth || distance.x>second+secondWidth)) ||
                               (residentLod==2 && distance.y<second-secondWidth)) continue;
                        }
                    }
                    if(traceLayer && !shadowOnly && blocked)
                        PassTimings().traceSources[std::min<size_t>(drawState.InstanceBlocks()[block].data->traceSource,3)*3+
                            std::min(draw.meshConfig.instanceLodBand>=0 ? draw.meshConfig.instanceLodBand:residentLod,2)]+=tile.range.y;
                    if(traceLayer && !shadowOnly && TracedObject(draw.object))
                    {
                        ++PassTimings().traceTiles; PassTimings().tracePlacements+=tile.range.y;
                        double sum=double(tile.lod.x)*3.1+double(tile.lod.y)*5.3+double(tile.lod.z)*7.7+double(tile.lod.w)*11.3+
                            double(glm::uintBitsToFloat(tile.reserved.x))*13.1+double(glm::uintBitsToFloat(tile.reserved.y))*17.3+double(glm::uintBitsToFloat(tile.reserved.z))*19.7;
                        for(int row=0;row<3;++row) for(int column=0;column<4;++column) sum+=double(tile.world[row][column])*(row*4+column+1);
                        for(uint32_t i=0;i<tile.range.y;++i)
                        {
                            const auto& record=m_caches->persistentInstances.Get(tile.range.x+i);
                            for(int row=0;row<3;++row) sum+=double(record.rows[row].w)*(row+2)+double(record.rows[row].x)*(row+5);
                        }
                        PassTimings().traceDataSum+=sum;
                        PassTimings().traceStaleRecords+=m_caches->persistentInstances.CountStaleRecords(tile.range.x,tile.range.y);
                    }
                    // Screen-size levels choose per placement on the CPU from
                    // the mesh's own placements; shared parts take the GPU's.
                    if(screenColor && !blocked)
                    {
                        const auto& data=*drawState.geometry.instanceData;
                        auto [decisions,created]=screenPlacementLevels.try_emplace(data.lodIdentity);
                        if(created)
                        {
                            glm::vec3 low=glm::vec3(tile.minimum),high=glm::vec3(tile.maximum);
                            const int maximum=draw.meshConfig.instanceLodBand>=0 ? data.maximumLod:draw.gpuMaximumLod;
                            if(data.hasLodBounds) {
                                const float padding=draw.meshConfig.deformationBoundsPadding;
                                const glm::vec3 deformationPadding(padding);
                                low=data.lodMinimum-deformationPadding;
                                high=data.lodMaximum+deformationPadding;
                            }
                            decisions->second.reserve(data.transforms.size());
                            for(size_t placement=0;placement<data.transforms.size();++placement)
                            {
                                const auto& affine=data.transforms[placement];
                                glm::mat4 matrix(1.f);
                                for(int row=0;row<3;++row) for(int column=0;column<4;++column)
                                    matrix[column][row]=affine.rows[row][column];
                                decisions->second.push_back(lodSelection.ChooseScreen(draw.meshConfig,low,high,
                                    draw.objectData.world*matrix,data.lodIdentity,placement,1,maximum,
                                    Engine::Rendering::DetailBudget::Get().LayerLodScale(draw.object ? draw.object->layer : 0)));
                            }
                            for (int selected : decisions->second)
                            {
                                ++PassScreenLodCounts()[selected];
                                auto& screenStats = PassTimings()
                                    .cameraVisibility;
                                ++screenStats.screenSelectedInstancesByLod[selected];
                                const auto* geometry = drawState.Lod(selected);
                                if (geometry)
                                    screenStats.screenSelectedTrianglesByLod[selected] +=
                                        (geometry->IndexBuffer()
                                            ? geometry->indexCount
                                            : geometry->vertexCount) / 3u;
                            }
                        }
                        const int band=gpuLod ? residentLod:draw.gpuLod;
                        // Emit contiguous runs into the existing persistent placement pool.
                        // Both compute and CPU fallback consume exactly the same decisions.
                        uint32_t run=0;
                        for(uint32_t offset=0;offset<=tile.range.y;++offset)
                        {
                            const bool selected=offset<tile.range.y &&
                                decisions->second[drawState.geometry.instanceRanges[rangeIndex].firstInstance+offset]==band;
                            if(selected) ++run;
                            else if(run)
                            {
                                auto selectedTile=tile;
                                selectedTile.range.x+=offset-run;
                                selectedTile.range.y=run;
                                tiles.push_back(selectedTile); count+=run; run=0;
                                if(sortBlockTiles) tileKeys.resize(tiles.size(),tileKey);
                            }
                        }
                    }
                    else
                    {
                        // CPU render blocks can contain thousands of placements.
                        // Keep compute work bounded per group without creating
                        // more CPU objects, materials, draws or placement copies.
                        // Two-level culling: a block wider than a run (a road's
                        // furniture, a terrain block) is tested again run by run
                        // (Mesh::InstanceData::cullRuns) with the block's tests,
                        // and only the runs that can show go to the GPU cull.
                        // ENGINE_CULL_RUNS=0 sends whole blocks (A/B).
                        static const bool cullRuns=ReadEnvFlag("ENGINE_CULL_RUNS",true);
                        const auto* runData=blocked ? drawState.InstanceBlocks()[block].data.get() : nullptr;
                        const auto* runs=cullRuns && runData && runData->hasCullStats &&
                            tile.range.y==runData->transforms.size() ? runData->ValidCullRuns() : nullptr;
                        if(runs)
                            for(int r=0;r<3 && runs;++r) for(int c=0;c<4;++c)
                                if(std::abs(tile.world[r][c]-(r==c ? 1.f:0.f))>1e-5f) { runs=nullptr; break; }
                        if(!runs)
                        {
                            Engine::Rendering::AppendInstanceCullChunks(tiles, tile);
                            if(sortBlockTiles) tileKeys.resize(tiles.size(),tileKey);
                            count += tile.range.y;
                        }
                        else
                        {
                            // A placement reaches at most this far from its origin.
                            const glm::vec3 reach=glm::max(glm::abs(glm::vec3(tile.minimum)),glm::abs(glm::vec3(tile.maximum)));
                            const float radius=glm::length(reach)*runData->maximumMatrixNorm+
                                draw.meshConfig.deformationBoundsPadding;
                            static const bool runTerrainOcclusion=ReadEnvFlag("ENGINE_BLOCK_TERRAIN_OCCLUSION",true);
                            const bool runOcclusion=runTerrainOcclusion && !shadowOnly && !screenColor && occlusionBuffer;
                            const bool runDistance=!shadowOnly && !screenColor && draw.meshConfig.instanceLodBand>=0 && blockDistanceCull;
                            const int runBand=gpuLod ? residentLod:draw.gpuLod;
                            const float runCoverageMinimum=placementCoverageLod ? runData->coverageMinimum:1.f;
                            const float runCoverageMaximum=placementCoverageLod ? runData->coverageMaximum:1.f;
                            const auto row=[&](int r) { const auto& m=cullViewProjection;
                                return glm::vec4(m[0][r],m[1][r],m[2][r],m[3][r]); };
                            std::array<glm::vec4,4> planes;
                            for(int plane=0;plane<4;++plane) planes[size_t(plane)]=row(3)+(plane&1 ? -1.f:1.f)*row(plane>>1);
                            uint32_t spanFirst=0,spanCount=0;
                            const auto flush=[&]()
                            {
                                if(!spanCount) return;
                                auto span=tile;
                                span.range.x+=spanFirst;
                                span.range.y=spanCount;
                                Engine::Rendering::AppendInstanceCullChunks(tiles,span);
                                if(sortBlockTiles) tileKeys.resize(tiles.size(),tileKey);
                                count+=spanCount;
                                spanCount=0;
                            };
                            for(const auto& run:*runs)
                            {
                                const glm::vec3 low=run.minimum-glm::vec3(radius),high=run.maximum+glm::vec3(radius);
                                bool outside=false;
                                for(const auto& p:planes)
                                {
                                    const glm::vec3 corner(p.x>=0.f ? high.x:low.x,p.y>=0.f ? high.y:low.y,p.z>=0.f ? high.z:low.z);
                                    if(glm::dot(glm::vec3(p),corner)+p.w<0.f) { outside=true; break; }
                                }
                                int skip=outside ? 1:0;
                                if(!skip && runOcclusion && occlusionBuffer->IsBoxHidden(low,high)) skip=2;
                                if(!skip && runDistance)
                                {
                                    // The block test's distances, from the run's box.
                                    const float closest=glm::length(glm::max(glm::max(low-cameraPosition,cameraPosition-high),glm::vec3(0.f)));
                                    const float furthest=glm::length(glm::max(glm::abs(low-cameraPosition),glm::abs(high-cameraPosition)));
                                    if(tile.lod.w>0.f && closest>=tile.lod.w) skip=3;
                                    else if(runBand>=0 && reviewLod<0.f)
                                    {
                                        const float nearest=closest/runCoverageMaximum;
                                        const float farthest=furthest/runCoverageMinimum;
                                        const float widthX=lodFadeHalf(tile.lod.x)+.5f;
                                        const float widthY=lodFadeHalf(tile.lod.y)+.5f;
                                        if((runBand==0 && nearest>tile.lod.x+widthX) ||
                                           (runBand==1 && (farthest<tile.lod.x-widthX || nearest>tile.lod.y+widthY)) ||
                                           (runBand==2 && farthest<tile.lod.y-widthY)) skip=4;
                                    }
                                }
                                if(skip)
                                {
                                    flush();
                                    if(skip==1) funnelSkip(FunnelOutside,run.count,draw);
                                    else if(skip==2) { countTerrainHidden(run.count); funnelSkip(FunnelTerrainHidden,run.count,draw); }
                                    else if(skip==3) funnelSkip(FunnelBeyond,run.count,draw);
                                    continue;
                                }
                                if(spanCount && spanFirst+spanCount==run.first) spanCount+=run.count;
                                else { flush(); spanFirst=run.first; spanCount=run.count; }
                            }
                            flush();
                        }
                    }
                    }
                }
                if(collecting)
                {
                    gather->slots.push_back({tiles,count});
                    // The batch's lookup and tile compare, here on the worker
                    // (the pass's own batches; PrepareFrame ran before the
                    // gather, and nothing acquires them until it ends). Needs
                    // the group's pipeline for the key.
                    // ENGINE_BATCH_PREFETCH=0 leaves both to Acquire (A/B);
                    // ENGINE_SHADOW_BATCH_PREFETCH=0 only in the shadow pass
                    // (todo.md C1: the shadow replay's Acquires were ~14 % of
                    // the shadow recording).
                    static const bool batchPrefetch=ReadEnvFlag("ENGINE_BATCH_PREFETCH",true);
                    static const bool shadowBatchPrefetch=ReadEnvFlag("ENGINE_SHADOW_BATCH_PREFETCH",true);
                    auto& slot=gather->slots.back();
                    if(batchPrefetch && pipeline && count && (!shadowOnly || shadowBatchPrefetch))
                    {
                        if(!std::is_sorted(slot.tiles.begin(),slot.tiles.end(),tileOrder))
                            std::sort(slot.tiles.begin(),slot.tiles.end(),tileOrder);
                        buildBatchKey(slot.key);
                        slot.prefetch=(shadowOnly ? m_caches->shadowPersistentBatches : m_caches->persistentBatches).Lookup(
                            m_graphicsProvider,slot.key,slot.tiles);
                        slot.lookedUp=true;
                    }
                    continue;
                }
                if(!count) continue;
                // Off by default: measured no change at Vista (pre-pass pixels
                // 48.3 M either way; each species is its own draw over the whole
                // landscape, so ordering within a draw cannot stop the overlap).
                if(sortBlockTiles && tileKeys.size()==tiles.size() && tiles.size()>1 &&
                    std::any_of(tileKeys.begin(),tileKeys.end(),[](float key){ return key>0.f; }))
                {
                    std::vector<uint32_t> order(tiles.size());
                    for(uint32_t i=0;i<order.size();++i) order[i]=i;
                    std::stable_sort(order.begin(),order.end(),[&](uint32_t a,uint32_t b){ return tileKeys[a]<tileKeys[b]; });
                    std::vector<Engine::Rendering::InstanceTileRecord> sorted;
                    sorted.reserve(tiles.size());
                    for(uint32_t i:order) sorted.push_back(tiles[i]);
                    tiles.swap(sorted);
                }
                auto& viewStats = shadowOnly
                    ? PassTimings().shadowVisibility
                    : PassTimings().cameraVisibility;
                const size_t lodMetric = static_cast<size_t>(std::clamp(
                    gpuLod ? residentLod : representative.gpuLod, 0, 2));
                viewStats.instanceTilesSubmitted += tiles.size();
                // This submission path is for ordinary Mesh instance ranges;
                // terrain-managed placements have their own terrain counters.
                viewStats.nonTerrainInstanceTilesSubmitted += tiles.size();
                viewStats.placementCandidates += count;
                viewStats.placementCandidatesByLod[lodMetric] += count;
                viewStats.placementTrianglesByLod[lodMetric] +=
                    uint64_t(sourceRange.vertexCount / 3u) * count;
                if(!(replaySlot && replaySlot->lookedUp) && !std::is_sorted(tiles.begin(),tiles.end(),tileOrder))
                    std::sort(tiles.begin(),tiles.end(),tileOrder);
                // Generated instances (GpuInstanceGenerator): its shader writes
                // the visible list. Camera only.
                auto* const generator=representative.meshConfig.instanceGenerator;
                if(generator && (shadowOnly || !generator->data)) continue;
                // Only with the carrier's own shader: until the material shader
                // has compiled the default pipeline would read the records as
                // pool indices (unbounded root SRV reads hang the GPU).
                if(generator && !representative.surfaceShaderResolved) continue;
                bool gpu=instanceLodDisplayOverride < 0 && gpuInstanceCulling &&
                    recordContext->SupportsIndirectDraws() &&
                    (count>=32 || gpuLod || representative.meshConfig.instanceLodBand>=0 || generator);
                // The parallel replay runs only once the cull pipeline was tried
                // (nothing below writes then) and never for generated instances.
                std::unique_lock<std::recursive_mutex> pipelineLock;
                if(!parallelReplay) pipelineLock=LockRecordingShared();
                const Engine::Graphics::IPipelineState* generatorPipeline=nullptr;
                if(generator && gpu)
                {
                    const auto [entry,added]=m_instanceGeneratorPipelines.try_emplace(generator->Shader());
                    if(added)
                    {
                        auto shader=m_graphicsProvider->GetShaderCompiler()->CompileFromFile(
                            EngineShaderPath(generator->Shader()),"CSMain",Engine::Graphics::IShaderCompiler::CompileProfile::CS_5_0);
                        if(shader) entry->second=m_graphicsProvider->GetPipelineStateFactory()->CreateComputePipeline(shader.get());
                        else std::fprintf(stderr,"%s: %s\n",generator->Shader(),m_graphicsProvider->GetShaderCompiler()->GetLastError().c_str());
                    }
                    generatorPipeline=entry->second.get();
                }
                if(generator && !generatorPipeline)
                {
                    // Not drawable here (the editor's fixed-LOD view aside):
                    // the owner draws another way.
                    if(instanceLodDisplayOverride < 0) generator->unavailable=true;
                    continue;
                }
                if(gpu && !m_instanceCullAttempted)
                {
                    m_instanceCullAttempted=true;
                    auto shader=m_graphicsProvider->GetShaderCompiler()->CompileFromFile(
                        EngineShaderPath("InstanceCull.hlsl"),"CSMain",Engine::Graphics::IShaderCompiler::CompileProfile::CS_5_0);
                    if(shader) m_instanceCullPipeline=m_graphicsProvider->GetPipelineStateFactory()->CreateComputePipeline(shader.get());
                    if(m_instanceCullPipeline && m_graphicsProvider->GetBufferFactory()->SupportsComputeArenaBinding())
                        if(auto jobs=m_graphicsProvider->GetShaderCompiler()->CompileFromFile(
                            EngineShaderPath("InstanceCullJobs.hlsl"),"CSJobs",Engine::Graphics::IShaderCompiler::CompileProfile::CS_5_0))
                            m_instanceCullJobsPipeline=m_graphicsProvider->GetPipelineStateFactory()->CreateComputePipeline(jobs.get());
                }
                gpu=gpu && (m_instanceCullPipeline || generator);
                // The lock covered the pipelines' first compile only; held to
                // the end of the range it made the camera and shadow passes'
                // batch loops take turns (todo.md C1). What the rest shares
                // takes it again: Acquire, buffer creation, the reference cull.
                // ENGINE_NARROW_BATCH_LOCK=0 holds it to the end (A/B).
                static const bool narrowBatchLock=ReadEnvFlag("ENGINE_NARROW_BATCH_LOCK",true);
                if(narrowBatchLock && pipelineLock.owns_lock()) pipelineLock.unlock();
                if(gpu && !deferCulls) gpu=recordContext->BeginComputePass();
                if(generator && !gpu) continue;
                DrawCBData constants=representative.drawData;
                constants.objectIndex=objectBase; constants.flags|=(uint32_t(residentLod)<<21)|0x00080000u;
                // A range with a shorter reach than its mesh (fine grass among shrubs).
                const uint32_t reachBits=sourceRange.reachScale<.999f
                    ? std::clamp(uint32_t(std::max(0.f,sourceRange.reachScale)*1024.f+.5f),1u,1023u):0u;
                constants.padding=reachBits|(sourceRange.thinned?0u:1024u);
                if(shadowOnly) { constants.lightCount=0; constants.flags&=~kClusteredLightingFlag; }
                // Scratch per recording thread (Acquire copies it only for a
                // new batch).
                static thread_local Engine::Rendering::PersistentInstanceBatches::Key key;
                buildBatchKey(key);
                // The gather's lookup holds when it built this same key.
                const Engine::Rendering::PersistentInstanceBatches::Prefetch* prefetch =
                    replaySlot && replaySlot->lookedUp && replaySlot->key==key ? &replaySlot->prefetch : nullptr;
                const auto uploadStart=RenderClock::now();
                auto* pool=residentPlacementPool;
                std::unique_lock<std::recursive_mutex> acquireLock;
                if(!parallelReplay) acquireLock=LockRecordingShared();
                // Two-phase occlusion for this batch (hoisted camera culls only).
                const bool retestBatch=gpu && twoPhaseOcclusion && deferCulls && !generator && cullOcclusionFlag==4 &&
                    !OcclusionProbe().active;
                auto& batches=shadowOnly ? m_caches->shadowPersistentBatches : m_caches->persistentBatches;
                auto& buffers=batches.Acquire(m_graphicsProvider,key,gpu,tiles,&constants,m_caches->persistentInstances,PassTimings().changedUploadBytes,
                    generator ? generator->capacity : 0u, shadowOnly ? Engine::Rendering::PersistentInstanceBatches::ShadowKeepFrames
                        : Engine::Rendering::PersistentInstanceBatches::SpareAfterFrames, retestBatch, prefetch,
                    parallelReplay ? &m_recordingMutex : nullptr);
                bool retestRecorded=false;
                if(acquireLock.owns_lock()) acquireLock.unlock();
                if(traceLayer && !shadowOnly && gpu && TracedObject(representative.object) && buffers.input)
                    if(const auto* mapped=static_cast<const uint8_t*>(buffers.input->Map()))
                    {
                        PassTimings().traceStaleInputs+=buffers.input->GetSize()<tiles.size()*sizeof(tiles[0]) ||
                            std::memcmp(mapped,tiles.data(),tiles.size()*sizeof(tiles[0]))!=0;
                    }
                if(traceLayer && !shadowOnly && gpu && representativeState.usesInstanceBlocks &&
                    !representativeState.InstanceBlocks().empty())
                    PassTimings().traceGpuSources[std::min<size_t>(
                        representativeState.InstanceBlocks().front().data->traceSource,3)*3+std::min(
                        representative.meshConfig.instanceLodBand>=0 ? representative.meshConfig.instanceLodBand:residentLod,2)]+=buffers.completedGpuCandidates;
                if(traceLayer && !shadowOnly && gpu && TracedObject(representative.object))
                    PassTimings().traceGpuVisible+=buffers.completedGpuCandidates;
                if (buffers.completedReadback && !buffers.readbackShadow && GpuMeshLogEnabled())
                    GpuMeshLogAdd((representative.object ? representative.object->name : std::string("?")) + " | " +
                        (representative.materialRecord ? std::filesystem::path(representative.materialRecord->filePath).stem().string() : std::string()) +
                        " lod" + std::to_string(residentLod) + " r" + std::to_string(rangeIndex),
                        buffers.completedGpuCandidates, sourceRange.vertexCount / 3u,
                        FrameSerial());
                if (buffers.completedReadback)
                {
                    auto& completed = buffers.readbackShadow
                        ? PassTimings().shadowVisibility
                        : PassTimings().cameraVisibility;
                    const size_t completedLod=std::min<size_t>(buffers.readbackLod,2);
                    completed.gpuSelectedInstancesByLod[completedLod]+=buffers.completedGpuCandidates;
                    completed.gpuTransitionBandInstancesByLod[completedLod]+=buffers.completedTransitionCandidates;
                    ++completed.gpuReadbackSamples;
                    completed.gpuReadbackViewIdentity=buffers.readbackViewIdentity;
                    if(buffers.readbackShadow && shadowOnly)
                    {
                        const uint64_t triangles=uint64_t(buffers.completedGpuCandidates)*(sourceRange.vertexCount/3u);
                        (parallelReplay ? replay->shadowDrawnPlacements : m_lastShadowCpuTiming.drawnPlacements)+=buffers.completedGpuCandidates;
                        (parallelReplay ? replay->shadowDrawnTriangles : m_lastShadowCpuTiming.drawnTriangles)+=triangles;
                    }
                    if(!buffers.readbackShadow)
                    {
                        // Visibility funnel: what this batch's latest cull kept
                        // and rejected (objects for the first range only).
                        auto& funnel=PassTimings().visibilityFunnel;
                        const uint64_t perPlacement=sourceRange.vertexCount/3u;
                        const auto add=[&](RenderVisibilityFunnel::Count& step,uint32_t placements)
                        { step.Add(rangeIndex==0 ? placements:0u,uint64_t(placements)*perPlacement); };
                        add(funnel.placementDrawn,buffers.completedGpuCandidates);
                        add(funnel.placementBeyondDistance,buffers.completedRejected[0]);
                        add(funnel.placementThinned,buffers.completedRejected[1]);
                        add(funnel.placementOutsideView,buffers.completedRejected[2]);
                        add(funnel.placementOccluded,buffers.completedRejected[3]);
                        ++funnel.placementReadbacks;
                    }
                    buffers.completedReadback=false;
                }
                PassTimings().uploadMs+=std::chrono::duration<double,std::milli>(RenderClock::now()-uploadStart).count();
                PassTimings().grassBatchCacheHits+=!buffers.metadataChanged;
                auto& storage=PassTimings().instances;
                storage.metadataBytes+=buffers.metadataUploadBytes; storage.visibleIdBytes+=buffers.idUploadBytes;
                storage.allocations+=buffers.allocations;
                if(buffers.cold) ++storage.cacheCold;
                else if(buffers.modeChanged) ++storage.cacheMode;
                else if(buffers.membershipChanged) ++storage.cacheMembership;
                else if(buffers.metadataChanged) ++storage.cacheMetadata;
                if(gpu && generator)
                {
                    // Reset the draw arguments, then the generator's groups.
                    recordContext->SetStructuredBuffer(45,m_emptyMorphDeltaBuffer.get());
                    const auto dispatch=generator->Prepare({cullViewProjection,cameraPosition,tiles.front().range.z,
                        sourceRange.vertexCount,cullOcclusionFlag && automaticOcclusion});
                    auto* data=generator->data.get();
                    if(deferCulls)
                    {
                        DeferredCull deferred{generatorPipeline,data,data,automaticOcclusion ? automaticOcclusion : data,buffers.output.get()};
                        deferred.size=dispatch.constantSize; deferred.groups=dispatch.groups;
                        deferred.reset=dispatch.reset; deferred.cull=dispatch.generate;
                        deferredCulls.push_back(deferred); ++PassTimings().gpuBatches;
                    }
                    else
                    {
                    const auto run=[&](const std::array<uint8_t,128>& constants,uint32_t groups){
                        recordContext->SetComputePipeline(generatorPipeline);
                        recordContext->SetComputeReadBuffer(data); recordContext->SetComputeReadBuffer(data,1);
                        recordContext->SetComputeReadBuffer(automaticOcclusion ? automaticOcclusion : data,2);
                        recordContext->SetComputeWriteBuffer(buffers.output.get());
                        recordContext->SetComputeConstants(constants.data(),dispatch.constantSize);
                        recordContext->DispatchCompute(groups); recordContext->StorageBarrier(buffers.output.get());
                    };
                    run(dispatch.reset,1); run(dispatch.generate,dispatch.groups);
                    recordContext->EndComputePass(); ++PassTimings().gpuBatches;
                    }
                }
                else if(gpu)
                {
                    ++PassTimings().gpuGrassBatches;
                    if(shadowOnly) ++(parallelReplay ? replay->shadowGpuGrassBatches : m_lastShadowCpuTiming.gpuGrassBatches);
                    Engine::Rendering::InstanceCullConstants cull;
                    cull.viewProjection=cullViewProjection; cull.cameraPosition=glm::vec4(cameraPosition,1); cull.occlusion.x=occlusionMargin;
                    cull.counts={uint32_t(tiles.size()),sourceRange.vertexCount,sourceRange.firstVertex,1};
                    int lodFadeBits=0; std::memcpy(&lodFadeBits,&lodFadeFraction,sizeof(lodFadeBits));
                    cull.selection={screenColor ? -1:gpuLod ? residentLod:representative.gpuLod,2,lodFadeBits,
                        (shadowOnly ? 1:0) | (representative.meshConfig.instanceLodBand>=0 ? (placementCoverageLod ? 2|32:2) : representative.objectData.geometryFade.w >= 5.5f ? 2|64:0) | cullOcclusionFlag | int(reachBits<<16) | (sourceRange.thinned?0:(1<<26))};
                    if (occlusionHistory && cullOcclusionFlag && OcclusionProbe().active)
                    {
                        cull.selection.w |= 1 << 28;
                        cull.occlusion.y = OcclusionProbe().x; cull.occlusion.z = OcclusionProbe().z; cull.occlusion.w = OcclusionProbe().radius;
                    }
                    // w: where this range's plants have faded out (0 = no shorter reach).
                    if(reachBits) cull.cameraPosition.w=representative.objectData.placementFade.y*(float(reachBits)/1024.f);
                    else cull.cameraPosition.w=0.f;
                    if(retestBatch && buffers.retest)
                    {
                        cull.selection.w|=1<<27;
                        // The second half of the output (records), for the hidden list.
                        const uint32_t half=uint32_t((buffers.output->GetSize()/48u-1u)/2u);
                        cull.occlusion.y=glm::uintBitsToFloat(half);
                        // ENGINE_TWO_PHASE_TEST=1 (check): the first phase hides everything
                        // it tests, so the retest alone must bring back what shows.
                        static const bool twoPhaseTest=[]{ const char* v=std::getenv("ENGINE_TWO_PHASE_TEST"); return v && (v[0]=='1' || v[0]=='2'); }();
                        if(twoPhaseTest) cull.selection.w|=16;
                    }
                    // Without a retest, past the move/turn limits: this frame's CPU buffer.
                    const auto* batchOcclusion=retestBatch && buffers.retest ? cullOcclusion : automaticOcclusion;
                    // Visibility monitor: what this cull should keep, for the
                    // traced layer's camera batches (VisibilityMonitor.h).
                    if(traceLayer && !shadowOnly && Engine::Rendering::VisibilityMonitor::Get().Enabled() &&
                        TracedObject(representative.object) && !buffers.monitor.pending)
                    {
                        auto referenceLock=LockRecordingShared();
                        auto reference=Engine::Rendering::ReferenceCull(cull,tiles,m_caches->persistentInstances);
                        std::unordered_map<uint32_t,std::string> slotNames;
                        for(auto memberIndex:group.members)
                            if(preparedDraws[memberIndex].object)
                                slotNames[preparedDraws[memberIndex].drawData.objectIndex]=preparedDraws[memberIndex].object->name;
                        auto& monitor=buffers.monitor;
                        monitor.armed=true;
                        monitor.serial=FrameSerial();
                        const auto& path=sourceGeometry.filePath;
                        monitor.label="lod "+std::to_string(representative.meshConfig.instanceLodBand>=0 ? representative.meshConfig.instanceLodBand:residentLod)+
                            " range "+std::to_string(rangeIndex)+" "+std::filesystem::path(path).stem().string();
                        monitor.tileNames.clear();
                        for(const auto tileIndex:reference.tileOf)
                        {
                            const auto found=slotNames.find(tiles[tileIndex].range.z);
                            monitor.tileNames.push_back(found!=slotNames.end() ? found->second:std::string());
                        }
                        monitor.expected=std::move(reference.indices);
                        monitor.info=std::move(reference.info);
                    }
                    if(deferCulls)
                    {
                        DeferredCull deferred{m_instanceCullPipeline.get(),buffers.input.get(),pool,batchOcclusion,buffers.output.get()};
                        deferred.history=occlusionHistory;
                        deferred.size=sizeof(cull); deferred.groups=uint32_t(tiles.size());
                        std::memcpy(deferred.reset.data(),&cull,sizeof(cull));
                        cull.counts.w=0; std::memcpy(deferred.cull.data(),&cull,sizeof(cull));
                        if(retestBatch && buffers.retest && buffers.candidates)
                        {
                            Retest retest;
                            retest.input=buffers.output.get(); retest.pool=pool; retest.output=buffers.retest.get();
                            auto again=cull;
                            again.selection.y=3; again.selection.w&=~((1<<27)|16); again.occlusion.x=0.f;
                            again.counts.w=1; std::memcpy(retest.reset.data(),&again,sizeof(again));
                            again.counts.w=0; std::memcpy(retest.cull.data(),&again,sizeof(again));
                            retest.size=sizeof(again); retest.groups=(buffers.candidates+63u)/64u;
                            retest.group=size_t(&group-automaticGroups.data());
                            retests.push_back(retest); retestRecorded=true;
                        }
                        deferred.batch=&buffers; deferred.lod=static_cast<uint32_t>(lodMetric); deferred.view=diagnosticViewIdentity;
                        passCulls.push_back(deferred); ++PassTimings().gpuBatches;
                    }
                    else
                    {
                    recordContext->SetStructuredBuffer(45,m_emptyMorphDeltaBuffer.get());
                    recordContext->SetComputePipeline(m_instanceCullPipeline.get());
                    recordContext->SetComputeReadBuffer(buffers.input.get()); recordContext->SetComputeReadBuffer(pool,1); recordContext->SetComputeWriteBuffer(buffers.output.get());
                    recordContext->SetComputeReadBuffer(batchOcclusion,2);
                    recordContext->SetComputeConstants(&cull,sizeof(cull)); recordContext->DispatchCompute(1); recordContext->StorageBarrier(buffers.output.get());
                    cull.counts.w=0;
                    recordContext->SetComputePipeline(m_instanceCullPipeline.get());
                    recordContext->SetComputeReadBuffer(buffers.input.get()); recordContext->SetComputeReadBuffer(pool,1); recordContext->SetComputeWriteBuffer(buffers.output.get());
                    recordContext->SetComputeReadBuffer(batchOcclusion,2);
                    if (occlusionHistory) recordContext->SetComputeWriteBuffer1(occlusionHistory);
                    recordContext->SetComputeConstants(&cull,sizeof(cull)); recordContext->DispatchCompute(uint32_t(tiles.size()));
                    recordContext->StorageBarrier(buffers.output.get()); recordContext->EndComputePass(); ++PassTimings().gpuBatches;
                    Engine::Rendering::PersistentInstanceBatches::ScheduleVisibilityReadback(
                        recordContext,buffers,static_cast<uint32_t>(lodMetric),shadowOnly,diagnosticViewIdentity);
                    {
                        auto monitorLock=LockRecordingShared();
                        Engine::Rendering::PersistentInstanceBatches::ScheduleMonitorReadback(m_graphicsProvider,recordContext,buffers);
                    }
                    }
                }
                ensureRecordsUploaded();
                Engine::Rendering::PreparedInstanceDraw instanceDraw{
                    buffers.draw.get(), buffers.output.get(), pool,
                    sourceGeometry.VertexBuffer(), sourceIndexBuffer,
                    sourceGeometry.vertexStride, sourceGeometry.indexCount,
                    sourceRange.vertexCount, sourceRange.firstVertex, buffers.candidates, gpu};
                instanceDraw.surfaceFormat = sourceGeometry.surfaceFormat;
                if (retestRecorded)
                {
                    auto& retest = retests.back();
                    retest.draw = instanceDraw;
                    retest.draw.visible = buffers.retest.get();
                    retest.draw.indirect = true;
                    retest.draw.compact = nullptr;
                    retest.drawReady = true;
                }
                if (prepassVisibility && gpu && !generator && buffers.output)
                {
                    const uint64_t bytes = buffers.output->GetSize();
                    if (!buffers.compact || buffers.compact->GetSize() < bytes)
                    {
                        auto compactLock = LockRecordingShared();
                        if (buffers.compact) RetireSceneBuffer(std::move(buffers.compact));
                        buffers.compact = m_graphicsProvider->GetBufferFactory()->CreateArenaStorageBuffer(
                            Engine::Graphics::IGraphicsBufferFactory::ArenaRole::InstanceCompact, bytes, 48);
                    }
                    instanceDraw.compact = buffers.compact.get();
                }
                if (drawTags)
                    tagDraw(instanceDrawCapture ? "instances(captured)" : "instances", representative.object,
                        "tiles " + std::to_string(tiles.size()) + " candidates " + std::to_string(buffers.candidates) +
                        " elements " + std::to_string(sourceRange.vertexCount) + " first " + std::to_string(sourceRange.firstVertex) +
                        (gpu ? " gpu" : " cpu") + " band " + std::to_string(representative.meshConfig.instanceLodBand) +
                        " lod " + std::to_string(residentLod) + " outputBytes " + std::to_string(buffers.output ? buffers.output->GetSize() : 0) +
                        (buffers.cold ? " cold" : "") + (buffers.membershipChanged ? " membership" : "") +
                        (buffers.metadataChanged ? " metadata" : "") + " allocations " + std::to_string(buffers.allocations));
                if(!deferCulls)
                instanceDraw.Submit(*recordContext, levelPipeline, m_emptyMorphDeltaBuffer.get(),
                    m_emptyMorphWeightBuffer.get());
                if (drawCapture) drawCapture->push_back(instanceDraw);
                ++submitted.draws;
                submitted.instances += buffers.candidates;
                submitted.triangles += static_cast<uint64_t>(
                    sourceRange.vertexCount / 3u) * buffers.candidates;
                ++PassTimings().automaticBatches;
                PassTimings().automaticInstances+=buffers.candidates;
            }
            }
            if(collecting) return {};
            // A parallel replay's: set once by the pass after the jobs.
            if(!parallelReplay) assignPoolStats();
            return submitted;
        }
        bool gpu=instanceLodDisplayOverride < 0 && gpuInstanceCulling &&
            recordContext->SupportsIndirectDraws() &&
            (group.members.size()>=32 || representative.gpuLod>=0);
        // The automatic instance cache (its scratch and batches) is shared.
        auto automaticLock=LockRecordingShared();
        if (gpu && !m_instanceCullAttempted)
        {
            m_instanceCullAttempted=true;
            auto shader=m_graphicsProvider->GetShaderCompiler()->CompileFromFile(
                EngineShaderPath("InstanceCull.hlsl"),"CSMain",Engine::Graphics::IShaderCompiler::CompileProfile::CS_5_0);
            if(shader) m_instanceCullPipeline=m_graphicsProvider->GetPipelineStateFactory()->CreateComputePipeline(shader.get());
        }
        gpu=gpu && m_instanceCullPipeline;
        if(gpu) gpu=recordContext->BeginComputePass();
        auto& instances=m_caches->automaticInstances.scratch;
        instances.clear();
        for(auto index:group.members)
        {
            const auto& draw=preparedDraws[index];
            if(visibility && !(*visibility)[index]) continue;
            if((!gpu || screenColor) && !lodSelection.IsSelected(draw, visibility || shadowOnly)) continue;
            const auto bounds=Engine::Rendering::TransformBounds(draw.meshConfig.boundsMinimum,draw.meshConfig.boundsMaximum,draw.objectData.world);
            Engine::Rendering::AutomaticInstance instance;
            instance.sphere=glm::vec4((bounds.minimum+bounds.maximum)*.5f,glm::length((bounds.maximum-bounds.minimum)*.5f));
            const auto origin=glm::vec3(draw.objectData.world[3]);
            instance.meta={draw.drawData.objectIndex,uint32_t(draw.gpuMaximumLod),
                glm::floatBitsToUint(origin.x),glm::floatBitsToUint(origin.y)};
            // The object's own Mesh component's policy (MeshDrawConfig::owner*),
            // not the runtime LOD level's.
            const float finalCullDistance = draw.meshConfig.ownerCullAfterLastLod
                ? std::max(0.f, draw.meshConfig.ownerFinalLodCullDistance) * draw.lodScale : 0.f;
            instance.lod={draw.gpuLodDistances,origin.z,finalCullDistance}; instances.push_back(instance);
        }
        if(instances.empty()) { if(gpu) recordContext->EndComputePass(); return {}; }
        DrawCBData constants=representative.drawData;
        constants.objectIndex=objectBase; constants.flags|=0x10000000u;
        if(shadowOnly) { constants.lightCount=0; constants.flags&=~kClusteredLightingFlag; }
        const auto batchUploadStart=RenderClock::now();
        auto& buffers=m_caches->automaticInstances.Acquire(m_graphicsProvider,gpu,instances,&constants,PassTimings().changedUploadBytes);
        if (buffers.completedReadback)
        {
            auto& completed=buffers.readbackShadow
                ? PassTimings().shadowVisibility
                : PassTimings().cameraVisibility;
            const size_t completedLod=std::min<size_t>(buffers.readbackLod,2);
            completed.gpuSelectedInstancesByLod[completedLod]+=buffers.completedGpuCandidates;
            ++completed.gpuReadbackSamples;
            completed.gpuReadbackViewIdentity=buffers.readbackViewIdentity;
            buffers.completedReadback=false;
        }
        PassTimings().uploadMs+=std::chrono::duration<double,std::milli>(RenderClock::now()-batchUploadStart).count();
        if(gpu)
        {
            recordContext->SetStructuredBuffer(45,m_emptyMorphDeltaBuffer.get());
            recordContext->SetComputePipeline(m_instanceCullPipeline.get());
            Engine::Rendering::InstanceCullConstants cull;
            cull.viewProjection=cullViewProjection; cull.cameraPosition=glm::vec4(cameraPosition,1); cull.occlusion.x=occlusionMargin;
            cull.counts={uint32_t(instances.size()),representative.indexBuffer ? representative.indexCount : representative.vertexCount,
                representative.indexBuffer ? 1u:0u,1u}; cull.selection.x=screenColor ? -1:representative.gpuLod;
            cull.selection.w|=cullOcclusionFlag;
            if (occlusionHistory && cullOcclusionFlag && OcclusionProbe().active)
            {
                cull.selection.w |= 1 << 28;
                cull.occlusion.y = OcclusionProbe().x; cull.occlusion.z = OcclusionProbe().z; cull.occlusion.w = OcclusionProbe().radius;
            }
            recordContext->SetComputeReadBuffer(buffers.input.get()); recordContext->SetComputeWriteBuffer(buffers.output.get());
            recordContext->SetComputeReadBuffer(automaticOcclusion,2);
            recordContext->SetComputeConstants(&cull,sizeof(cull)); recordContext->DispatchCompute(1); recordContext->StorageBarrier(buffers.output.get());
            cull.counts.w=0;
            recordContext->SetComputePipeline(m_instanceCullPipeline.get());
            recordContext->SetComputeWriteBuffer(buffers.output.get()); recordContext->SetComputeReadBuffer(buffers.input.get());
            recordContext->SetComputeReadBuffer(automaticOcclusion,2);
            if (occlusionHistory) recordContext->SetComputeWriteBuffer1(occlusionHistory);
            recordContext->SetComputeConstants(&cull,sizeof(cull)); recordContext->DispatchCompute((uint32_t(instances.size())+63)/64);
            recordContext->StorageBarrier(buffers.output.get()); recordContext->EndComputePass(); ++PassTimings().gpuBatches;
            Engine::Rendering::AutomaticInstanceCache::ScheduleVisibilityReadback(
                recordContext,buffers,static_cast<uint32_t>(std::clamp(representative.gpuLod,0,2)),
                shadowOnly,diagnosticViewIdentity);
        }
        ensureRecordsUploaded();
        recordContext->SetPipeline(VertexFormatPipeline(pipeline,representative.surfaceFormat));
        recordContext->SetConstantBuffer(0,buffers.draw.get());
        recordContext->SetStructuredBuffer(45,buffers.output.get());
        recordContext->SetStructuredBuffer(46,m_emptyMorphDeltaBuffer.get());
        recordContext->SetStructuredBuffer(10,m_emptyMorphDeltaBuffer.get());
        recordContext->SetStructuredBuffer(11,m_emptyMorphWeightBuffer.get());
        recordContext->SetVertexBuffer(0,representative.vertexBuffer,representative.vertexStride,0);
        if(representative.indexBuffer) recordContext->SetIndexBuffer(representative.indexBuffer,representative.indexCount,0);
        if (drawTags)
            tagDraw("automatic", representative.object, "instances " + std::to_string(instances.size()) +
                " elements " + std::to_string(representative.indexBuffer ? representative.indexCount : representative.vertexCount) +
                (gpu ? " gpu" : " cpu") + " outputBytes " + std::to_string(buffers.output ? buffers.output->GetSize() : 0));
        if(gpu) recordContext->DrawInstancesIndirect(buffers.output.get(),0,representative.indexBuffer!=nullptr);
        else if(representative.indexBuffer) recordContext->DrawIndexedInstanced(representative.indexCount,uint32_t(instances.size()));
        else recordContext->DrawInstanced(representative.vertexCount,uint32_t(instances.size()));
        ++PassTimings().automaticBatches; PassTimings().automaticInstances+=instances.size();
        const uint32_t primitiveCount = representative.indexBuffer
            ? representative.indexCount : representative.vertexCount;
        return {1u, static_cast<uint64_t>(instances.size()),
            static_cast<uint64_t>(primitiveCount / 3u) * instances.size()};
    };

    // Render the selected realtime directional light into its depth map during
    // the explicit pre-view phase. This keeps Vulkan render passes unnested and
    // lets DX12 bind a depth-only target without reconstructing prior OM state.
    const auto phaseMark_p7 = std::chrono::steady_clock::now();
    // Render phase 7: submit directional shadow passes.
    slowRenderLog.Mark(7);
    if (MeshStateVerifyEnabled() && !shadowOnly && !frontHalfReleased)
    {
        VerifyMeshDrawConfigs(preparedDraws, frameRenderItems, 2);
        VerifyMeshRenderStates(preparedDraws, frameRenderItems, 2);
        VerifyItemMeshRenderStates(frameRenderItems);
    }
    const auto shadowPreparationEnd = std::chrono::steady_clock::now();
    {
        // ENGINE_RENDER_PHASE_LOG=<n>: every n-th frame, this view's phase times.
        static const int phaseLogEvery = [] { const char* v = std::getenv("ENGINE_RENDER_PHASE_LOG"); return v ? std::max(1, std::atoi(v)) : 0; }();
        static int phaseLogCount = 0;
        if (phaseLogEvery && (++phaseLogCount % phaseLogEvery) < 2)
        {
            const auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
            std::printf("[RenderPhases] %s: 1-2 %.2f, 3 lighting %.2f, 4 candidates %.2f, 5 draws %.2f, 6 lod+batching %.2f ms, %zu draws\n",
                shadowOnly ? "shadow" : "camera", ms(shadowCpuStart, phaseMark_p3), ms(phaseMark_p3, phaseMark_p4),
                ms(phaseMark_p4, phaseMark_p5), ms(phaseMark_p5, phaseMark_p6), ms(phaseMark_p6, phaseMark_p7), preparedDraws.size());
            std::printf("[RenderPhases] %s 6: records %.2f, batching %.2f, flush %.2f, lod+stats %.2f, rest %.2f ms\n",
                shadowOnly ? "shadow" : "camera", ms(phaseMark_p6, phaseMark_p6Batching), ms(phaseMark_p6Batching, phaseMark_p6Flush),
                ms(phaseMark_p6Flush, phaseMark_p6Lod), ms(phaseMark_p6Lod, phaseMark_p6End), ms(phaseMark_p6End, phaseMark_p7));
            std::printf("[RenderPhases] %s batching: snapshot %.2f, build %.2f, wait %.2f, batching %.2f, tiles %.2f (reused %zu built %zu), upload %.2f ms, eligible %zu, tile inputs %.2f ms, registrations %zu, ranges %zu\n",
                shadowOnly ? "shadow" : "camera", PassTimings().batchSnapshotMs, PassTimings().batchBuildMs,
                PassTimings().batchWaitMs, PassTimings().batchingMs, PassTimings().instanceTilePrepareMs,
                size_t(PassTimings().instanceTileReused), size_t(PassTimings().instanceTileBuilt),
                PassTimings().uploadMs, size_t(PassTimings().batchEligibleDraws),
                PassTimings().instanceTileInputMs, PassTimings().instanceTileRegistrations,
                PassTimings().instanceTileRanges);
        }
    }
    if (shadowOnly)
        m_lastShadowCpuTiming.scenePreparationMs = shadowElapsedMs(
            shadowCpuStart, shadowPreparationEnd);
    // Runs the culls recorded while deferCulls was set: every reset, one set
    // of barriers, every cull and one more set, in one compute pass. False
    // (and nothing run) when the context has no compute pass here.
    const auto runDeferredCulls = [&]() -> bool
    {
        if (deferredCulls.empty()) return true;
        deferredCullHint = std::max(deferredCullHint, deferredCulls.size());
        retestHint = std::max(retestHint, retests.size());
        // Two batches sharing an output would keep only the last cull.
        static bool sharedOutputReported = false;
        if (!sharedOutputReported)
        {
            std::vector<const Engine::Graphics::IGraphicsBuffer*> outputs;
            for (const auto& cull : deferredCulls) outputs.push_back(cull.output);
            std::sort(outputs.begin(), outputs.end());
            if (std::adjacent_find(outputs.begin(), outputs.end()) != outputs.end())
            { std::fprintf(stderr, "Hoisted culls: two batches share an output buffer\n"); sharedOutputReported = true; }
        }
        // Job tables (DX12 and Vulkan, InstanceCullJobs.hlsl): placement culls whose
        // input and output share arena chunks, pool, occlusion buffer and
        // view run as one reset and one cull dispatch per table instead of
        // two per batch. ENGINE_CULL_JOBS=0: one dispatch per batch (A/B).
        struct JobTable
        {
            const Engine::Graphics::IGraphicsBuffer *input, *output, *pool, *occlusion;
            const void *inputKey, *outputKey;
            Engine::Rendering::InstanceCullConstants shared;
            std::vector<Engine::Rendering::InstanceCullJob> jobs;
            uint32_t groups = 0;
            std::unique_ptr<Engine::Graphics::IGraphicsBuffer> table;
        };
        std::vector<JobTable> jobTables;
        std::vector<uint8_t> inTable(deferredCulls.size(), 0);
        static const bool cullJobs = ReadEnvFlag("ENGINE_CULL_JOBS", true);
        if (cullJobs && m_instanceCullJobsPipeline)
        {
            for (size_t index = 0; index < deferredCulls.size(); ++index)
            {
                const auto& cull = deferredCulls[index];
                if (cull.pipeline != m_instanceCullPipeline.get() || cull.history || !cull.groups ||
                    cull.size != sizeof(Engine::Rendering::InstanceCullConstants) || !cull.input || !cull.output)
                    continue;
                Engine::Rendering::InstanceCullConstants constants;
                std::memcpy(&constants, cull.cull.data(), sizeof(constants));
                if (constants.selection.y != 2) continue;
                const auto sameView = [&](const Engine::Rendering::InstanceCullConstants& other)
                {
                    return std::memcmp(&other.viewProjection, &constants.viewProjection, sizeof(constants.viewProjection)) == 0 &&
                        glm::vec3(other.cameraPosition) == glm::vec3(constants.cameraPosition) &&
                        other.occlusion.x == constants.occlusion.x;
                };
                const void* inputKey = cull.input->GetArenaKey();
                const void* outputKey = cull.output->GetArenaKey();
                auto found = std::find_if(jobTables.begin(), jobTables.end(), [&](const JobTable& table)
                {
                    return table.inputKey == inputKey && table.outputKey == outputKey && table.pool == cull.pool &&
                        table.occlusion == cull.occlusion && sameView(table.shared);
                });
                if (found == jobTables.end())
                {
                    jobTables.push_back({cull.input, cull.output, cull.pool, cull.occlusion, inputKey, outputKey, constants});
                    found = std::prev(jobTables.end());
                }
                Engine::Rendering::InstanceCullJob job;
                job.inputOffset = uint32_t(cull.input->GetArenaOffset());
                job.outputOffset = uint32_t(cull.output->GetArenaOffset());
                job.firstGroup = found->groups; job.tiles = cull.groups;
                job.vertexCount = constants.counts.y; job.firstVertex = constants.counts.z;
                job.reachEndBits = glm::floatBitsToUint(constants.cameraPosition.w);
                job.outputHalf = glm::floatBitsToUint(constants.occlusion.y);
                job.selection = constants.selection;
                found->jobs.push_back(job);
                found->groups += cull.groups;
                inTable[index] = 1;
            }
            for (auto& table : jobTables)
            {
                const uint64_t bytes = table.jobs.size() * sizeof(Engine::Rendering::InstanceCullJob);
                table.table = m_graphicsProvider->GetBufferFactory()->CreateBuffer(
                    Engine::Graphics::IGraphicsBuffer::Usage::ShaderResource,
                    Engine::Graphics::IGraphicsBuffer::AccessMode::Upload, bytes, table.jobs.data(),
                    uint32_t(sizeof(Engine::Rendering::InstanceCullJob)));
            }
            // A table whose buffer could not be made leaves its batches to the
            // per-batch dispatches.
            for (auto& table : jobTables)
                if (!table.table)
                    for (size_t index = 0; index < deferredCulls.size(); ++index)
                        if (inTable[index] && deferredCulls[index].output->GetArenaKey() == table.outputKey &&
                            deferredCulls[index].input->GetArenaKey() == table.inputKey)
                            inTable[index] = 0;
            jobTables.erase(std::remove_if(jobTables.begin(), jobTables.end(),
                [](const JobTable& table) { return !table.table; }), jobTables.end());
        }
        if (!context->BeginComputePass()) { deferredCulls.clear(); return false; }
        context->SetStructuredBuffer(45, m_emptyMorphDeltaBuffer.get());
        const auto dispatch = [&](const DeferredCull& cull, bool reset)
        {
            context->SetComputePipeline(cull.pipeline);
            context->SetComputeReadBuffer(cull.input); context->SetComputeReadBuffer(cull.pool, 1);
            context->SetComputeReadBuffer(cull.occlusion, 2);
            context->SetComputeWriteBuffer(cull.output);
            if (cull.history) context->SetComputeWriteBuffer1(cull.history);
            context->SetComputeConstants(reset ? cull.reset.data() : cull.cull.data(), cull.size);
            context->DispatchCompute(reset ? 1u : cull.groups);
        };
        const auto dispatchTable = [&](const JobTable& table, bool reset)
        {
            using Context = Engine::Graphics::IGraphicsContext;
            context->SetComputePipeline(m_instanceCullJobsPipeline.get());
            context->SetComputeReadBuffer(table.input, Context::ComputeArenaBase);
            context->SetComputeReadBuffer(table.pool, 1);
            context->SetComputeReadBuffer(table.occlusion, 2);
            context->SetComputeReadBuffer(table.table.get(), 3);
            context->SetComputeWriteArena(table.output);
            auto constants = table.shared;
            constants.cameraPosition.w = 0.f; constants.selection = glm::ivec4(0);
            constants.occlusion = glm::vec4(table.shared.occlusion.x, 0.f, 0.f, 0.f);
            constants.counts = {uint32_t(table.jobs.size()), 0u, 0u, reset ? 1u : 0u};
            if (reset)
            {
                context->SetComputeConstants(&constants, sizeof(constants));
                context->DispatchCompute((uint32_t(table.jobs.size()) + 63u) / 64u);
                return;
            }
            // At most 65535 groups a dispatch.
            for (uint32_t first = 0; first < table.groups; first += 65535u)
            {
                constants.counts.y = first;
                context->SetComputeConstants(&constants, sizeof(constants));
                context->DispatchCompute(std::min(65535u, table.groups - first));
            }
        };
        for (size_t index = 0; index < deferredCulls.size(); ++index)
            if (!inTable[index]) dispatch(deferredCulls[index], true);
        for (const auto& table : jobTables) dispatchTable(table, true);
        for (size_t index = 0; index < deferredCulls.size(); ++index)
            if (!inTable[index]) context->StorageBarrier(deferredCulls[index].output);
        for (const auto& table : jobTables) context->StorageBarrier(table.output);
        for (size_t index = 0; index < deferredCulls.size(); ++index)
            if (!inTable[index]) dispatch(deferredCulls[index], false);
        for (const auto& table : jobTables) dispatchTable(table, false);
        for (size_t index = 0; index < deferredCulls.size(); ++index)
            if (!inTable[index]) context->StorageBarrier(deferredCulls[index].output);
        for (const auto& table : jobTables) context->StorageBarrier(table.output);
        context->EndComputePass();
        static int jobTablesReported = 0;
        if (jobTablesReported < 3 && deferredCulls.size() > 100)
        {
            size_t jobs = 0; for (const auto& table : jobTables) jobs += table.jobs.size();
            std::fprintf(stderr, "[CullJobs] %zu tables, %zu of %zu culls (pipeline %d)\n", jobTables.size(), jobs,
                deferredCulls.size(), m_instanceCullJobsPipeline ? 1 : 0);
            ++jobTablesReported;
        }
        for (auto& table : jobTables) RetireSceneBuffer(std::move(table.table));
        for (const auto& cull : deferredCulls)
            if (cull.batch)
            {
                Engine::Rendering::PersistentInstanceBatches::ScheduleVisibilityReadback(
                    context, *cull.batch, cull.lod, shadowOnly, cull.view);
                Engine::Rendering::PersistentInstanceBatches::ScheduleMonitorReadback(
                    m_graphicsProvider, context, *cull.batch);
            }
        deferredCulls.clear();
        return true;
    };
    if (shadowOnly && shadowSelection.valid && renderMainDirectionalShadow &&
        m_directionalShadowPipeline &&
        context->BeginDepthOnlyPass(m_directionalShadowMap.get(),
            preserveDirectionalShadowAtlas ? -1.f : Engine::Graphics::Depth::ClearValue))
    {
        slowRenderLog.Sub("s.begun");
        m_shadowUploadCache.Prepare(size_t(m_shadowObjectDataBuffer->GetSize()/sizeof(ObjectGPUData)),sizeof(ObjectGPUData));
        slowRenderLog.Sub("s.cache");
        context->BeginGpuTiming(Engine::Graphics::GpuTimingStage::Shadow);
        // The cascades as drawn: a region refresh draws through the
        // cropped projection, so culling, records and batches see only the
        // casters over its rectangle.
        auto drawShadowCascades = mainShadowCascades;
        for (uint32_t cascade = 0; cascade < shadowCascadeCount; ++cascade)
            if (cascadePreparation.regionMask & (1u << cascade))
                drawShadowCascades.viewProjections[cascade] =
                    cascadePreparation.regionViewProjections[cascade];
        const auto& drawShadowViewProjections = drawShadowCascades.viewProjections;
        std::array<std::vector<uint8_t>,4> cascadeVisible;
        // Each cascade owns its visibility and receiver results. The spatial
        // tree is immutable for this render, and uncached queries leave the
        // single-owner view cache untouched.
        Engine::Rendering::RenderJobs::Get().For(shadowCascadeCount,1,[&](size_t cascade)
        {
            const auto frameVisible=
                SpatialIndex(instanceSerial).QueryUncached(drawShadowViewProjections[cascade]);
            auto& visible=cascadeVisible[cascade];
            visible.resize(preparedDraws.size(),0);
            for(size_t drawIndex=0;drawIndex<preparedDraws.size();++drawIndex)
            {
                const PreparedDraw& draw=preparedDraws[drawIndex];
                if (!draw.castsShadow || !draw.shadowVertexBuffer) continue;
                if(!frameVisible.empty() &&
                    !frameVisible[frameRenderItems[draw.frameItemIndex].objectSlot]) continue;
                visible[drawIndex]=!SceneRendererShadows::IsOutsideCascade(draw, drawShadowCascades, static_cast<uint32_t>(cascade));
            }
            const uint32_t cascadeCasterBudget =
                m_realtimeShadowSettings.directionalCascadeCasterBudget;
            if (cascadeCasterBudget > 0u)
            {
                std::vector<std::pair<float, size_t>> candidates;
                candidates.reserve(preparedDraws.size());
                const glm::vec3 cascadeCenter =
                    mainShadowCascades.centers[cascade];
                for (size_t drawIndex = 0; drawIndex < preparedDraws.size();
                    ++drawIndex)
                {
                    if (!visible[drawIndex])
                        continue;
                    const PreparedDraw& draw = preparedDraws[drawIndex];
                    const glm::vec3 origin =
                        glm::vec3(draw.objectData.world[3]);
                    const float distance =
                        glm::length(origin - cascadeCenter);
                    const float lodPenalty = draw.gpuLod >= 0
                        ? static_cast<float>(draw.gpuLod) * 8.f : 0.f;
                    const float grassPenalty =
                        draw.mesh && draw.meshConfig.usesGrassShadowBudget ? 10.f : 0.f;
                    const float terrainPenalty = draw.terrainCell ? 4.f : 0.f;
                    candidates.emplace_back(distance + lodPenalty +
                        grassPenalty + terrainPenalty, drawIndex);
                }
                if (candidates.size() > cascadeCasterBudget)
                {
                    std::nth_element(candidates.begin(),
                        candidates.begin() + cascadeCasterBudget,
                        candidates.end(),
                        [](const auto& left, const auto& right)
                        {
                            return left.first == right.first
                                ? left.second < right.second
                                : left.first < right.first;
                        });
                    for (size_t index = cascadeCasterBudget;
                        index < candidates.size(); ++index)
                        visible[candidates[index].second] = 0;
                }
            }
        });
        std::vector<uint8_t> cascadeMasks(preparedDraws.size(), 0u);
        for(size_t drawIndex=0;drawIndex<preparedDraws.size();++drawIndex)
        {
            for (uint32_t cascade = 0; cascade < shadowCascadeCount; ++cascade)
                if (cascadeVisible[cascade][drawIndex])
                    cascadeMasks[drawIndex] |= static_cast<uint8_t>(1u << cascade);
        }
        const auto shadowCullingEnd = std::chrono::steady_clock::now();
        slowRenderLog.Sub("s.culled");
        m_lastShadowCpuTiming.cascadeCullingMs = shadowElapsedMs(
            shadowPreparationEnd, shadowCullingEnd);
        std::array<uint32_t,4> firstDirtyByCascade, lastDirtyByCascade{};
        firstDirtyByCascade.fill(UINT32_MAX);
        Engine::Rendering::RenderJobs::Get().For(shadowCascadeCount,1,[&](size_t cascade)
        {
            for (size_t drawIndex = 0; drawIndex < preparedDraws.size(); ++drawIndex)
            {
                if (!(cascadeMasks[drawIndex] & (1u << cascade)))
                    continue;
                const PreparedDraw& draw = preparedDraws[drawIndex];
                const uint32_t recordIndex = static_cast<uint32_t>(cascade) * m_objectCapacity +
                    draw.drawData.objectIndex;
                ObjectGPUData shadowData = draw.objectData;
                shadowData.viewProjection = drawShadowViewProjections[cascade];
                shadowData.shadowCasterFade.z=1.f;
                // 1024: an impostor turns to the light; without it its whole sheet of
                // views was the shadow, a checkered patch.
                shadowData.materialParams.w = static_cast<float>(
                    static_cast<uint32_t>(shadowData.materialParams.w) &
                    (1u | 32u | 1024u));
                shadowData.ambientUnlit.w = 1.f;
                shadowData.environmentParams = glm::vec4(0.f);
                // Stepped (cached) cascades: plants in their rest pose.
                if (cascade > 0 && Engine::Rendering::SteppedShadowCascades())
                    shadowData.grassAnimation.y = 0.f;
                if(m_shadowUploadCache.Write(recordIndex,&shadowData,m_shadowObjectDataMapped))
                {
                    firstDirtyByCascade[cascade]=std::min(firstDirtyByCascade[cascade],recordIndex);
                    // Camera-distance sorting is independent of persistent
                    // slot order. A later draw may have a lower slot; every
                    // changed record must remain inside the upload range.
                    lastDirtyByCascade[cascade]=std::max(lastDirtyByCascade[cascade],recordIndex);
                }
                DrawCBData shadowDraw = draw.drawData;
                shadowDraw.objectIndex = recordIndex;
                shadowDraw.lightCount = 0;
                shadowDraw.flags &= ~kClusteredLightingFlag;
                std::memcpy(static_cast<uint8_t*>(m_shadowCBMapped) +
                    static_cast<uint64_t>(recordIndex) * kCBStride,
                    &shadowDraw, sizeof(shadowDraw));
            }
        });
        slowRenderLog.Sub("s.records");
        uint32_t firstDirtyShadow=UINT32_MAX,lastDirtyShadow=0;
        for (uint32_t cascade = 0; cascade < shadowCascadeCount; ++cascade)
        {
            firstDirtyShadow=std::min(firstDirtyShadow,firstDirtyByCascade[cascade]);
            lastDirtyShadow=std::max(lastDirtyShadow,lastDirtyByCascade[cascade]);
        }
        if(firstDirtyShadow!=UINT32_MAX)
        {
            const uint64_t bytes=uint64_t(lastDirtyShadow-firstDirtyShadow+1)*sizeof(ObjectGPUData);
            m_shadowObjectDataBuffer->FlushMappedWrites(uint64_t(firstDirtyShadow)*sizeof(ObjectGPUData),bytes);
            PassTimings().changedUploadBytes+=bytes;
            RecordFrameUploadBytes(bytes);
        }
        context->SetStructuredBuffer(6, m_lightDataBuffer.get());
        context->SetStructuredBuffer(7, m_shadowObjectDataBuffer.get());
        context->SetStructuredBuffer(8, RecordingBoneBuffer());
        context->PrepareConstantBuffer(m_shadowConstantBuffer.get(),
            static_cast<uint64_t>(shadowCascadeCount) * m_objectCapacity * kCBStride);
        const auto shadowRecordsEnd = std::chrono::steady_clock::now();
        slowRenderLog.Sub("s.uploaded");
        m_lastShadowCpuTiming.recordUploadMs = shadowElapsedMs(
            shadowCullingEnd, shadowRecordsEnd);

        DirectionalShadowSubmissionContext shadowSubmission{
            *this, context, preparedDraws, cascadeVisible, cascadeMasks,
            directionalShadowDirtyMask, shadowCascadeCount,
            m_directionalShadowResolution, preserveDirectionalShadowAtlas,
            mainShadowCascades, quality, shadowSelection, cameraPosition,
            automaticGroups, lodSelection, geometrySubmission,
            submitAutomaticGroup, shadowRecordsEnd };
        shadowSubmission.drawViewProjections = drawShadowViewProjections;
        shadowSubmission.regionMask = cascadePreparation.regionMask;
        shadowSubmission.regionPixels = cascadePreparation.regionPixels;
        shadowSubmission.cascadeCacheCommitted = cascadeCacheCommittedEarly;
        // Hoisted shadow culls: every cascade's instanced groups record their
        // culls (tiles gathered on the workers), then one compute pass runs
        // them. Culling each group just before its draw paused the shadow
        // atlas pass once per group (Vulkan ends and reloads the render pass).
        // ENGINE_HOIST_SHADOW_CULLS=0 culls per group (A/B).
        if (ReadEnvFlag("ENGINE_HOIST_SHADOW_CULLS", true))
            shadowSubmission.hoistCulls = [&](std::vector<DirectionalShadowSubmissionContext::HoistedGroup>& items)
            {
                static const bool parallelGather = ReadEnvFlag("ENGINE_PARALLEL_GATHER", true);
                std::vector<GroupGather> gathers(parallelGather ? items.size() : 0);
                // The gather looks up the shadow batches: rotate their frame slot first.
                if (parallelGather && !items.empty())
                    m_caches->shadowPersistentBatches.PrepareFrame(m_graphicsProvider);
                if (parallelGather && !items.empty())
                    Engine::Rendering::RenderJobs::Get().For(items.size(), 4, [&](size_t i)
                    {
                        const auto& item = items[i];
                        submitAutomaticGroup(automaticGroups[item.group], drawShadowViewProjections[item.cascade],
                            item.cascade * m_objectCapacity, item.pipeline, &cascadeVisible[item.cascade], &gathers[i]);
                        gathers[i].collect = false;
                    });
                deferCulls = true;
                // Parallel replay (todo.md C1): the replay was 1.2-1.8 ms for
                // ~630-790 groups on one thread, Acquire under the recording
                // lock. Items whose every batch exists and was looked up by the
                // gather, used by no other item, replay on the jobs into their
                // own results (GroupGather), merged below in item order, so the
                // culls, draws and counters equal the serial replay's. The rest
                // (new batches, shared batches) replay serially in place.
                // ENGINE_PARALLEL_SHADOW_REPLAY=0 replays all serially (A/B).
                static const bool parallelReplay = ReadEnvFlag("ENGINE_PARALLEL_SHADOW_REPLAY", true);
                std::vector<uint8_t> replayed(items.size(), 0);
                const auto replayStart = std::chrono::steady_clock::now();
                size_t replayJobs = 0;
                if (parallelGather && parallelReplay && !items.empty() && !drawTags && m_instanceCullAttempted &&
                    m_graphicsProvider->GetBufferFactory()->SupportsConcurrentMappedWrites())
                {
                    bool usable = true;
                    std::vector<uint8_t> eligible(items.size(), 1);
                    std::unordered_map<const void*, size_t> batchItem;
                    for (size_t i = 0; i < items.size() && usable; ++i)
                    {
                        // A group without a usable gather tests its members on
                        // replay: its batch keys are unknown here.
                        if (!gathers[i].usable) { usable = false; break; }
                        for (const auto& slot : gathers[i].slots)
                        {
                            if (!slot.count) continue;
                            if (!slot.lookedUp) { usable = false; break; }
                            if (!slot.prefetch.batch) { eligible[i] = 0; continue; }
                            const auto [found, inserted] = batchItem.emplace(slot.prefetch.batch, i);
                            if (!inserted && found->second != i) { eligible[i] = 0; eligible[found->second] = 0; }
                        }
                    }
                    std::vector<size_t> jobs;
                    if (usable)
                        for (size_t i = 0; i < items.size(); ++i)
                            if (eligible[i]) jobs.push_back(i);
                    if (!jobs.empty())
                    {
                        // The pass's records are uploaded before any batch draw.
                        ensureRecordsUploaded();
                        for (const size_t i : jobs)
                        {
                            gathers[i].parallel = true;
                            gathers[i].capture = &items[i].draws;
                        }
                        Engine::Rendering::RenderJobs::Get().For(jobs.size(), 4, [&](size_t j)
                        {
                            auto& item = items[jobs[j]];
                            item.submitted = submitAutomaticGroup(automaticGroups[item.group],
                                drawShadowViewProjections[item.cascade], item.cascade * m_objectCapacity,
                                item.pipeline, &cascadeVisible[item.cascade], &gathers[jobs[j]]);
                        });
                        for (const size_t i : jobs) replayed[i] = 1;
                        replayJobs = jobs.size();
                    }
                }
                bool anyReplayed = false;
                for (size_t i = 0; i < items.size(); ++i)
                {
                    auto& item = items[i];
                    if (replayed[i])
                    {
                        auto& result = gathers[i];
                        deferredCulls.insert(deferredCulls.end(), result.culls.begin(), result.culls.end());
                        // Its pool stats were left out (assigned after the loop).
                        PassTimings() += result.timings;
                        m_lastShadowCpuTiming.gpuGrassBatches += result.shadowGpuGrassBatches;
                        m_lastShadowCpuTiming.drawnPlacements += result.shadowDrawnPlacements;
                        m_lastShadowCpuTiming.drawnTriangles += result.shadowDrawnTriangles;
                        anyReplayed = true;
                        continue;
                    }
                    instanceDrawCapture = &item.draws;
                    item.submitted = submitAutomaticGroup(automaticGroups[item.group],
                        drawShadowViewProjections[item.cascade], item.cascade * m_objectCapacity,
                        item.pipeline, &cascadeVisible[item.cascade], parallelGather ? &gathers[i] : nullptr);
                    instanceDrawCapture = nullptr;
                }
                if (anyReplayed) assignPoolStats();
                // ENGINE_SHADOW_REPLAY_LOG=1: every 60th replay, items run in
                // parallel and the replay's time (A/B diagnostics).
                static const bool replayLog = ReadEnvFlag("ENGINE_SHADOW_REPLAY_LOG", false);
                static int replayLogCount = 0;
                if (replayLog && !items.empty() && ++replayLogCount % 60 == 0)
                    std::printf("[ShadowReplay] items %zu, parallel %zu, replay %.3f ms\n", items.size(), replayJobs,
                        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - replayStart).count());
                deferCulls = false;
                if (!runDeferredCulls())
                    for (auto& item : items)
                        item.draws.erase(std::remove_if(item.draws.begin(), item.draws.end(),
                            [](const auto& draw) { return draw.indirect; }), item.draws.end());
            };
        SceneRendererDirectionalShadowSubmission::Submit(
            shadowSubmission);
        slowRenderLog.Sub("s.submitted");
    }
    else if (shadowOnly && shadowSelection.valid &&
        !renderMainDirectionalShadow)
    {
        m_lastShadowCpuTiming.cascadeCullingMs = 0.0;
        m_lastShadowCpuTiming.recordUploadMs = 0.0;
        m_lastShadowCpuTiming.drawSubmissionMs = 0.0;
        m_lastShadowCpuTiming.passRestoreMs = 0.0;
    }

    slowRenderLog.Mark(8);
    if (shadowOnly)
    {
        m_lastShadowCpuTiming.instances=PassTimings().instances;
        const auto shadowEnd = std::chrono::steady_clock::now();
        m_lastShadowCpuTiming.totalMs = shadowElapsedMs(
            shadowCpuStart, shadowEnd);
        return;
    }

    std::optional<Engine::Graphics::GpuTimingStage> activeGpuStage;
    std::array<const Engine::Graphics::IGraphicsTexture*, 30> boundTextures{};
    bool texturesBound = false;
    uint32_t boundTextureSlotCount = 12;
    const auto switchGpuStage = [&](Engine::Graphics::GpuTimingStage stage)
    {
        if (activeGpuStage && *activeGpuStage == stage)
            return;
        if (activeGpuStage)
            context->EndGpuTiming(*activeGpuStage);
        context->BeginGpuTiming(stage);
        activeGpuStage = stage;
    };
    const auto colorGpuStage = [](const PreparedDraw& draw)
    {
        using Stage = Engine::Graphics::GpuTimingStage;
        if (draw.terrain || draw.terrainCell) return Stage::Terrain;
        if (draw.mesh && draw.meshConfig.usesGrassShadowBudget) return Stage::Grass;
        if (draw.blended) return Stage::Transparent;
        // Bundled oak source geometry, including shared prefab instances.
        if (draw.treeGeometry)
            return draw.materialRecord && draw.materialRecord->doubleSided ? Stage::TreeLeaves : Stage::TreeBark;
        return Stage::Opaque;
    };
    PassOrdinaryDraws()=0;
    // Render phase 9: submit camera geometry and debug overlays.
    slowRenderLog.Mark(9);
    const auto submissionStart=RenderClock::now();
    // Terrain virtual texture fill: once per prepared frame, before any
    // terrain draw samples it.
    if (terrainVirtualTextureActive)
    {
        const auto serial = FrameSerial();
        static const bool skipFill = std::getenv("ENGINE_TERRAIN_VT_NOFILL") != nullptr; // diagnostics
        static const bool uploadOnly = std::getenv("ENGINE_TERRAIN_VT_UPLOADONLY") != nullptr; // diagnostics
        if (uploadOnly) ensureRecordsUploaded();
        if (serial != m_terrainVirtualTextureSerial && !skipFill && !uploadOnly)
        {
            m_terrainVirtualTextureSerial = serial;
            ensureRecordsUploaded();
            const auto fillStart = RenderClock::now();
            m_terrainVirtualTexture->Record(context, m_graphicsProvider, preparedDraws, cameraPosition,
                m_terrainVirtualTexturePipeline.get(),
                FrameSlot(),
                [&](const PreparedDraw& draw) { geometrySubmission.SubmitGeometry(draw); },
                VertexFormatPipeline(m_terrainVirtualTexturePipeline.get(), true) != m_terrainVirtualTexturePipeline.get()
                    ? VertexFormatPipeline(m_terrainVirtualTexturePipeline.get(), true) : nullptr);
            static const bool vtLog = std::getenv("ENGINE_TERRAIN_VT_LOG") != nullptr;
            if (vtLog)
            {
                const auto& vt = m_terrainVirtualTexture->LastStatistics();
                if (vt.rectangles)
                    std::printf("[TerrainVT] %u rects, %u draws, %llu texels, %u full levels, %.2f ms record\n",
                        vt.rectangles, vt.draws, static_cast<unsigned long long>(vt.texels), vt.fullLevels,
                        std::chrono::duration<double, std::milli>(RenderClock::now() - fillStart).count());
            }
        }
    }
    slowRenderLog.Sub("c.vt");
    const double uploadBeforeSubmission=PassTimings().uploadMs;
    // Resolve coverage before expensive masked-surface lighting. Both passes
    // consume the SAME visibility/LOD output and constants, including editor
    // LOD overrides. Unsupported shader/geometry policies keep the normal path.
    std::vector<std::vector<Engine::Rendering::PreparedInstanceDraw>> foliageDepthDraws(automaticGroups.size());
    std::vector<uint8_t> foliageDepthPrepared(automaticGroups.size(), 0);
    // ENGINE_TERRAIN_ONLY=1 (diagnostics): the camera view draws terrain only.
    static const bool terrainOnlyDebug = ReadEnvFlag("ENGINE_TERRAIN_ONLY", false);
    const bool foliageDepthEnabled = !wireframeMode && !terrainOnlyDebug &&
        !m_diagnosticOpaqueDepthEqual && ReadEnvFlag("ENGINE_FOLIAGE_DEPTH_PREPASS", true);
    // Opaque instanced groups (building kits, props) join the prepass too: the
    // colour replay then shades each pixel once instead of every interior
    // layer behind a facade. Their colour pass discards only what the prepass
    // coverage test does (fades, alpha LOD, clip planes; parallax excluded).
    // ENGINE_OPAQUE_DEPTH_PREPASS=0: alpha-tested groups only (A/B).
    static const bool opaquePrepass = ReadEnvFlag("ENGINE_OPAQUE_DEPTH_PREPASS", true);
    const auto depthEligible = [&](const PreparedDraw& draw)
    {
        const auto flags = static_cast<uint32_t>(draw.objectData.materialParams.w);
        return draw.mesh && draw.meshState->geometry.instanced && draw.materialRecord &&
            draw.materialRecord->shader.empty() && !draw.blended && !draw.preview &&
            !draw.terrain && !draw.terrainCell && !draw.pmxOutline &&
            !draw.meshConfig.usesGrassShadowBudget && ((flags & 32u) || opaquePrepass) && !(flags & 64u) &&
            draw.objectData.skinParams.y <= 0.f && !draw.meshConfig.hasMorphTargets &&
            !draw.meshConfig.hasSurfaceOffsets &&
            draw.vertexBuffer == draw.meshState->geometry.VertexBuffer() &&
            draw.pipeline == (draw.doubleSided ? m_objectDoubleSidedPipeline.get() : m_objectPipeline.get());
    };
    // The foliage depth pipeline of a group drawn depth first, else null.
    const auto foliageDepthPipeline = [&](size_t groupIndex) -> Engine::Graphics::IPipelineState*
    {
        if (!foliageDepthEnabled) return nullptr;
        const auto& group = automaticGroups[groupIndex];
        if (group.members.empty() || !std::all_of(group.members.begin(), group.members.end(),
            [&](auto index) {
                // Singleton candidates can remain on the ordinary draw
                // path and have no prepared instance tiles to replay.
                return preparedDraws[index].automaticGroup == groupIndex &&
                    depthEligible(preparedDraws[index]);
            })) return nullptr;
        const auto& draw = preparedDraws[group.members.front()];
        auto* depthPipeline = m_foliageDepthPipelines[draw.doubleSided ? 1 : 0].get();
        return depthPipeline && m_foliageEqualPipelines[draw.doubleSided ? 1 : 0] ? depthPipeline : nullptr;
    };
    // Hoisted culls: prepare every instanced group of the camera view first,
    // recording its cull dispatches, then run them all with two barriers in
    // total. The passes below replay the captured draws. ENGINE_HOIST_CULLS=0
    // culls each batch right before its draw (two GPU drains per batch).
    std::vector<std::vector<Engine::Rendering::PreparedInstanceDraw>> hoistedDraws(automaticGroups.size());
    std::vector<SubmittedGeometry> hoistedSubmitted(automaticGroups.size());
    std::vector<uint8_t> hoisted(automaticGroups.size(), 0);
    if (ReadEnvFlag("ENGINE_HOIST_CULLS", true) && !automaticGroups.empty())
    {
        deferCulls = true;
        // Instanced groups in submission order, each with its first draw.
        std::vector<std::pair<uint32_t, const PreparedDraw*>> hoistOrder;
        for (const PreparedDraw& draw : preparedDraws)
        {
            const auto groupIndex = draw.automaticGroup;
            if (groupIndex == UINT32_MAX || hoisted[groupIndex]) continue;
            const auto& group = automaticGroups[groupIndex];
            hoisted[groupIndex] = 1;
            if (!preparedDraws[group.members.front()].meshState->geometry.instanced) { hoisted[groupIndex] = 3; continue; }
            hoistOrder.emplace_back(groupIndex, &draw);
        }
        // Every group's block tests and tile lists on the workers (GroupGather);
        // the loop below acquires batches and captures draws in order with
        // them. ENGINE_PARALLEL_GATHER=0 gathers on this thread (A/B).
        static const bool parallelGather = ReadEnvFlag("ENGINE_PARALLEL_GATHER", true);
        // Each group's pipeline (its batch keys need it), resolved here in order.
        std::vector<Engine::Graphics::IPipelineState*> hoistPipelines(hoistOrder.size());
        for (size_t i = 0; i < hoistOrder.size(); ++i)
        {
            const auto groupIndex = hoistOrder[i].first;
            const PreparedDraw& draw = *hoistOrder[i].second;
            auto* depthPipeline = foliageDepthPipeline(groupIndex);
            if (depthPipeline) hoisted[groupIndex] = 2;
            hoistPipelines[i] = depthPipeline ? depthPipeline : geometrySubmission.GeometryPipeline(draw, draw.pipeline);
        }
        std::vector<GroupGather> gathers(parallelGather ? hoistOrder.size() : 0);
        if (parallelGather && !hoistOrder.empty())
        {
            // The gather looks up the camera's batches: rotate their frame slot first.
            m_caches->persistentBatches.PrepareFrame(m_graphicsProvider);
            Engine::Rendering::RenderJobs::Get().For(hoistOrder.size(), 4, [&](size_t i)
            {
                submitAutomaticGroup(automaticGroups[hoistOrder[i].first], viewProjection, 0, hoistPipelines[i], nullptr, &gathers[i]);
                gathers[i].collect = false;
            });
        }
        for (size_t i = 0; i < hoistOrder.size(); ++i)
        {
            const auto groupIndex = hoistOrder[i].first;
            instanceDrawCapture = &hoistedDraws[groupIndex];
            hoistedSubmitted[groupIndex] = submitAutomaticGroup(automaticGroups[groupIndex], viewProjection, 0,
                hoistPipelines[i], nullptr, parallelGather ? &gathers[i] : nullptr);
            instanceDrawCapture = nullptr;
        }
        deferCulls = false;
        for (auto& state : hoisted) if (state == 3) state = 0;
        if (!deferredCulls.empty())
        {
            switchGpuStage(Engine::Graphics::GpuTimingStage::InstanceCull);
            if (!runDeferredCulls())
            {
                // No compute here (cannot happen on the current backends):
                // drop the indirect draws rather than read stale arguments.
                for (auto& draws : hoistedDraws)
                    draws.erase(std::remove_if(draws.begin(), draws.end(),
                        [](const auto& draw) { return draw.indirect; }), draws.end());
            }
        }
    }
    // Prepass visibility culling: the prepass draws into a placement ID
    // target as well (BeginSceneIdPass); after it, PrepassVisibility.hlsl
    // flags the placements owning a pixel and compacts each pool batch's
    // list, which the colour replay below draws instead.
    slowRenderLog.Sub("c.hoisted");
    bool prepassIds = false;
    const bool prepassPrepared = foliageDepthEnabled && prepassVisibility && PreparePrepassVisibility(
        viewportWidth, viewportHeight, residentPlacementPool);
    if (prepassPrepared)
        prepassIds = context->BeginSceneIdPass();
    {
        // Once: why prepass visibility culling is not running.
        static bool reported = false;
        if (!reported && prepassVisibility && foliageDepthEnabled && !prepassIds && !automaticGroups.empty())
        {
            reported = true;
            std::fprintf(stderr, "[PrepassVisibility] off: depth prepass %d, setting/pipelines %d (id pipelines %d %d, pool %d), "
                "compute %d, scene ID pass %d\n", int(foliageDepthEnabled), int(prepassVisibility),
                int(bool(m_foliageIdPipelines[0])), int(bool(m_foliageIdPipelines[1])), int(residentPlacementPool != nullptr),
                int(prepassPrepared), int(prepassIds));
        }
    }
    // Prepass order: nearest level first, solid parts (trunks) before leaves
    // within a level, so early depth rejects the alpha-tested leaves behind
    // them (the prepass shaded ~12 fragments a pixel, 2026-11-29). The colour
    // replay tests depth EQUAL, so its order does not matter.
    // ENGINE_PREPASS_ORDER=0 keeps the group order (A/B).
    std::vector<size_t> prepassOrder(automaticGroups.size());
    for (size_t i = 0; i < prepassOrder.size(); ++i) prepassOrder[i] = i;
    static const bool prepassOrderEnabled = ReadEnvFlag("ENGINE_PREPASS_ORDER", true);
    if (foliageDepthEnabled && prepassOrderEnabled)
    {
        const auto orderKey = [&](size_t groupIndex) {
            const auto& group = automaticGroups[groupIndex];
            if (group.members.empty()) return 0;
            const auto& draw = preparedDraws[group.members.front()];
            const int band = draw.mesh && draw.meshConfig.instanceLodBand >= 0 ? draw.meshConfig.instanceLodBand
                : std::max(0, draw.gpuLod);
            return band * 2 + (draw.doubleSided ? 1 : 0);
        };
        std::stable_sort(prepassOrder.begin(), prepassOrder.end(),
            [&](size_t a, size_t b) { return orderKey(a) < orderKey(b); });
    }
    if (foliageDepthEnabled)
        for (const size_t groupIndex : prepassOrder)
        {
            auto* depthPipeline = foliageDepthPipeline(groupIndex);
            if (!depthPipeline) continue;
            const auto& group = automaticGroups[groupIndex];
            const auto& draw = preparedDraws[group.members.front()];
            if (prepassIds) depthPipeline = m_foliageIdPipelines[draw.doubleSided ? 1 : 0].get();
            switchGpuStage(Engine::Graphics::GpuTimingStage::FoliageDepth);
            for (uint32_t textureSlot = 0; textureSlot < std::max(draw.textureSlotCount, boundTextureSlotCount); ++textureSlot)
                if (!texturesBound || boundTextures[textureSlot] != draw.textures[textureSlot])
                    context->SetTexture(textureSlot, draw.textures[textureSlot]);
            boundTextures = draw.textures; boundTextureSlotCount = draw.textureSlotCount; texturesBound = true;
            SubmittedGeometry submitted{};
            if (hoisted[groupIndex] == 2)
            {
                submitted = hoistedSubmitted[groupIndex];
                foliageDepthDraws[groupIndex] = std::move(hoistedDraws[groupIndex]);
                for (const auto& instanceDraw : foliageDepthDraws[groupIndex])
                    instanceDraw.Submit(*context, VertexFormatPipeline(depthPipeline, instanceDraw.surfaceFormat),
                        m_emptyMorphDeltaBuffer.get(), m_emptyMorphWeightBuffer.get());
            }
            else
            {
                instanceDrawCapture = &foliageDepthDraws[groupIndex];
                submitted = submitAutomaticGroup(group, viewProjection, 0, depthPipeline, nullptr);
                instanceDrawCapture = nullptr;
            }
            foliageDepthPrepared[groupIndex] = 1;
            PassOrdinaryDraws() += static_cast<uint32_t>(submitted.draws);
            PassTimings().foliageDepthDraws += submitted.draws;
            PassTimings().submittedInstances += submitted.instances;
            PassTimings().submittedTriangles += submitted.triangles;
        }
    if (prepassIds)
    {
        prepassIds = context->EndSceneIdPass(m_prepassIds.get(), viewportWidth, viewportHeight);
        if (prepassIds)
        {
            switchGpuStage(Engine::Graphics::GpuTimingStage::PrepassVisibility);
            prepassIds = RunPrepassVisibility(context, viewportWidth, viewportHeight, foliageDepthDraws);
        }
    }
    slowRenderLog.Sub("c.prepass");
    std::vector<uint8_t> submittedAutomaticGroups(automaticGroups.size(),0);
    // Two-phase occlusion, second phase: with the opaque geometry drawn, the
    // pyramid is built from this frame's depth, each retest keeps what it
    // shows of what last frame's depth hid, and those placements are drawn,
    // all before the first transparent draw (glass in front stays in front).
    // Without a pyramid every hidden placement is drawn (empty pyramid).
    bool retestsDone = retests.empty();
    const auto runRetests = [&]()
    {
        if (retestsDone) return;
        retestsDone = true;
        // ENGINE_TWO_PHASE_TEST=2: the first phase hides everything and no retest
        // runs (the control: the image must lose what the retest brings back).
        static const bool skipRetests = [] {
            const char* value = std::getenv("ENGINE_TWO_PHASE_TEST");
            return value && value[0] == '2';
        }();
        if (skipRetests) { retests.clear(); return; }
        const bool built = Engine::Rendering::SceneRendererLighting::BuildCurrentDepthPyramid(
            *this, context, cam, view, viewProjection, proj, viewportWidth, viewportHeight);
        const auto* pyramid = built ? m_depthPyramid.get() : m_occlusionPyramidEmpty.get();
        switchGpuStage(Engine::Graphics::GpuTimingStage::InstanceCull);
        if (!pyramid || !context->BeginComputePass()) return;
        context->SetStructuredBuffer(45, m_emptyMorphDeltaBuffer.get());
        const auto dispatch = [&](const Retest& retest, bool reset)
        {
            context->SetComputePipeline(m_instanceCullPipeline.get());
            context->SetComputeReadBuffer(retest.input); context->SetComputeReadBuffer(retest.pool, 1);
            context->SetComputeReadBuffer(pyramid, 2);
            context->SetComputeWriteBuffer(retest.output);
            context->SetComputeConstants(reset ? retest.reset.data() : retest.cull.data(), retest.size);
            context->DispatchCompute(reset ? 1u : retest.groups);
        };
        for (const auto& retest : retests) if (retest.drawReady) dispatch(retest, true);
        for (const auto& retest : retests) if (retest.drawReady) context->StorageBarrier(retest.output);
        for (const auto& retest : retests) if (retest.drawReady) dispatch(retest, false);
        for (const auto& retest : retests) if (retest.drawReady) context->StorageBarrier(retest.output);
        context->EndComputePass();
        PassTimings().gpuBatches += retests.size();
        for (const auto& retest : retests)
        {
            if (!retest.drawReady || retest.group >= automaticGroups.size() ||
                automaticGroups[retest.group].members.empty()) continue;
            const PreparedDraw& draw = preparedDraws[automaticGroups[retest.group].members.front()];
            switchGpuStage(colorGpuStage(draw));
            for (uint32_t textureSlot = 0; textureSlot < std::max(draw.textureSlotCount, boundTextureSlotCount); ++textureSlot)
                if (!texturesBound || boundTextures[textureSlot] != draw.textures[textureSlot])
                    context->SetTexture(textureSlot, draw.textures[textureSlot]);
            boundTextures = draw.textures; boundTextureSlotCount = draw.textureSlotCount; texturesBound = true;
            auto* pipeline = geometrySubmission.GeometryPipeline(draw, draw.pipeline);
            retest.draw.Submit(*context, VertexFormatPipeline(pipeline, retest.draw.surfaceFormat),
                m_emptyMorphDeltaBuffer.get(), m_emptyMorphWeightBuffer.get());
            ++PassOrdinaryDraws();
        }
        retests.clear();
    };
    // The selection's outline. An impostor's is a frame round it, so it comes after
    // the last draw: the ground behind, drawn later, covered it (no depth is written).
    std::vector<std::pair<const PreparedDraw*, uint64_t>> impostorOutlines;
    const auto drawOutline = [&](const PreparedDraw& draw, uint64_t placementId)
    {
        context->SetPipeline(geometrySubmission.GeometryPipeline(
            draw, m_objectOutlinePipeline.get()));
        context->SetConstantBuffer(
            0, m_objectConstantBuffer.get(), draw.constantBufferOffset);
        geometrySubmission.SubmitGeometry(draw, false, placementId);
    };
    // Sprite batches: a run of sprites with the same pipeline (blend mode) and texture and no
    // material shader of their own is one instanced draw; their object slots go in a small
    // buffer at the mesh-instance binding (Sprite.hlsl SpriteObjectIndex).
    // ENGINE_SPRITE_BATCHING=0 draws them one by one (A/B).
    static const bool spriteBatching = ReadEnvFlag("ENGINE_SPRITE_BATCHING", true);
    const auto spriteBatchable = [&](const PreparedDraw& draw)
    {
        if (!draw.sprite || draw.overPicture || draw.materialRecord || draw.occlusionCandidate || !draw.vertexBuffer ||
            draw.automaticGroup != UINT32_MAX || !lodSelection.IsSelected(draw))
            return false;
        // The selection's outline is drawn after its own draw.
        if (includeEditorVisuals && GetViewOverlays().selectedMesh == nullptr &&
            draw.object == GetViewOverlays().selectedObject)
            return false;
        const auto& pipelines = draw.spriteClip ? m_clippedSpritePipelines : m_spritePipelines;
        return std::any_of(pipelines.begin(), pipelines.end(),
            [&](const auto& pipeline) { return pipeline.get() == draw.pipeline; });
    };
    // Clipped sprites (Sprite::clipTo): before one is drawn, the shapes of its masks are counted into the
    // stencil, and taken out again before the next draw that has others.
    using Engine::Components::SpriteClip;
    const SpriteClip* activeClip = nullptr;
    std::unordered_map<const Engine::Components::Sprite*, const PreparedDraw*> maskDraws;
    const auto drawMask = [&](const std::vector<const Engine::Components::Sprite*>& sprites, Engine::Graphics::IPipelineState* pipeline)
    {
        for (const auto* sprite : sprites)
        {
            const auto found = maskDraws.find(sprite);
            // Not there: outside the view, switched off or still loading.
            if (found == maskDraws.end() || !found->second->vertexBuffer) continue;
            const PreparedDraw& shape = *found->second;
            context->SetPipeline(geometrySubmission.GeometryPipeline(shape, pipeline));
            context->SetConstantBuffer(0, m_objectConstantBuffer.get(), shape.constantBufferOffset);
            context->SetTexture(0, shape.textures[0]);
            texturesBound = false;
            geometrySubmission.SubmitGeometry(shape);
            ++PassOrdinaryDraws();
        }
    };
    const auto useClip = [&](const SpriteClip* clip)
    {
        if (SpriteClip::Same(activeClip, clip)) return;
        ensureRecordsUploaded();
        if (activeClip) drawMask(activeClip->masks.front(), m_spriteMaskErasePipeline.get());   // the others lie inside it
        activeClip = clip;
        if (!clip) return;
        if (maskDraws.empty())
            for (const PreparedDraw& candidate : preparedDraws)
                if (candidate.frameItemIndex < frameRenderItems.size())
                    if (const auto* sprite = frameRenderItems[candidate.frameItemIndex].sprite) maskDraws.emplace(sprite, &candidate);
        uint32_t depth = 0;
        for (const auto& mask : clip->masks)
        {
            context->SetStencilReference(depth++);
            drawMask(mask, m_spriteMaskPipeline.get());
        }
        context->SetStencilReference(clip->inverted ? depth - 1u : depth);
    };
    // Overlay, Soft Light and the like (Sprite::FirstOverPicture) read what has been drawn so far.
    const auto copyPicture = [&]
    {
        const uint64_t bytes = uint64_t(Engine::Graphics::SceneColorRowPitch(viewportWidth)) * viewportHeight * 8u;
        if (!m_spritePicture || m_spritePictureBytes < bytes)
        {
            if (m_spritePicture) RetireSceneBuffer(std::move(m_spritePicture));
            const std::vector<uint8_t> zeros(size_t(bytes), 0u);
            m_spritePicture = m_graphicsProvider->GetBufferFactory()->CreateBuffer(Engine::Graphics::IGraphicsBuffer::Usage::StorageBuffer,
                Engine::Graphics::IGraphicsBuffer::AccessMode::Default, bytes, zeros.data(), sizeof(uint32_t));
            m_spritePictureBytes = m_spritePicture ? bytes : 0;
        }
        if (activeGpuStage) { context->EndGpuTiming(*activeGpuStage); activeGpuStage.reset(); }
        if (m_spritePicture && context->BeginComputePass())
        {
            context->CopySceneColor(m_spritePicture.get(), viewportWidth, viewportHeight);
            context->EndComputePass();
        }
    };
    const void* pictureOf = nullptr;    // the tilemap m_spritePicture was copied for, until something else is drawn
    size_t skipBatchedSprites = 0;
    std::vector<uint32_t> spriteBatchWords;
    // 2D: particles draw at their emitter's place among the sprites (sorting layer, then z), not
    // after all of them. The particle pass changes the pipeline, texture 0 and buffers 6-8.
    const bool interleaveParticles = FrameMode2D();
    ParticleSortWindow particleWindow;
    if (interleaveParticles) PrepareParticleSortWindow(particleWindow);
    const auto drawParticlesBefore = [&](const PreparedDraw& draw)
    {
        ensureRecordsUploaded();
        if (activeGpuStage) { context->EndGpuTiming(*activeGpuStage); activeGpuStage.reset(); }
        RenderParticles(context, proj * view, view, &particleWindow, false, draw.sortingLayer, draw.sortDepth);
        context->SetStructuredBuffer(6, m_lightDataBuffer.get());
        context->SetStructuredBuffer(7, m_objectDataBuffer.get());
        context->SetStructuredBuffer(8, RecordingBoneBuffer());
        texturesBound = false;
        pictureOf = nullptr;
        ++PassTimings().interleavedParticleDraws;
    };
    for (const PreparedDraw& draw : preparedDraws)
    {
        if (skipBatchedSprites) { --skipBatchedSprites; continue; }
        if (!draw.overPicture) pictureOf = nullptr;
        if (interleaveParticles && particleWindow.Pending(draw.sortingLayer, draw.sortDepth))
            drawParticlesBefore(draw);
        if (draw.blended && !retestsDone) runRetests();
        if (terrainOnlyDebug && !draw.terrain && !draw.terrainCell) continue;
        if (spriteBatching && spriteBatchable(draw))
        {
            const size_t first = static_cast<size_t>(&draw - preparedDraws.data());
            uint32_t count = 1;
            while (first + count < preparedDraws.size())
            {
                const PreparedDraw& next = preparedDraws[first + count];
                if (!spriteBatchable(next) || next.pipeline != draw.pipeline || next.textures != draw.textures ||
                    !SpriteClip::Same(draw.spriteClip, next.spriteClip) ||
                    (interleaveParticles && particleWindow.Pending(next.sortingLayer, next.sortDepth)) ||
                    next.textureSlotCount != draw.textureSlotCount || next.vertexStride != draw.vertexStride ||
                    next.vertexCount != draw.vertexCount)
                    break;
                ++count;
            }
            if (count > 1)
            {
                // The count, three unused words, then the slots, in whole uint4s.
                spriteBatchWords.assign(4u + ((count + 3u) & ~3u), 0u);
                spriteBatchWords[0] = count;
                for (uint32_t member = 0; member < count; ++member)
                    spriteBatchWords[4u + member] = preparedDraws[first + member].drawData.objectIndex;
                std::shared_ptr<Engine::Graphics::IGraphicsBuffer> slots =
                    m_graphicsProvider->GetBufferFactory()->CreateStaticShaderResource(
                        spriteBatchWords.size() * sizeof(uint32_t), spriteBatchWords.data(), sizeof(glm::uvec4));
                if (slots)
                {
                    ensureRecordsUploaded();
                    switchGpuStage(colorGpuStage(draw));
                    useClip(draw.spriteClip);
                    if (drawTags) tagDraw("sprites", draw.object, "instances " + std::to_string(count));
                    context->SetPipeline(geometrySubmission.GeometryPipeline(draw, draw.pipeline));
                    context->SetConstantBuffer(0, m_objectConstantBuffer.get(), draw.constantBufferOffset);
                    for (uint32_t textureSlot = 0; textureSlot < std::max(draw.textureSlotCount, boundTextureSlotCount); ++textureSlot)
                        if (!texturesBound || boundTextures[textureSlot] != draw.textures[textureSlot])
                            context->SetTexture(textureSlot, draw.textures[textureSlot]);
                    boundTextures = draw.textures;
                    texturesBound = true;
                    boundTextureSlotCount = draw.textureSlotCount;
                    context->SetStructuredBuffer(10, m_emptyMorphDeltaBuffer.get());
                    context->SetStructuredBuffer(11, m_emptyMorphWeightBuffer.get());
                    context->SetStructuredBuffer(45, slots.get());
                    context->SetStructuredBuffer(46, m_emptyMorphDeltaBuffer.get());
                    // Every sprite's quad is the same: the first one's buffer serves the run.
                    context->SetVertexBuffer(0, draw.vertexBuffer, draw.vertexStride, 0);
                    context->DrawInstanced(draw.vertexCount, count, 0, 0);
                    {
                        // Freed once the GPU is past this frame.
                        auto retireLock = LockRecordingShared();
                        m_caches->persistentInstances.Retire(std::move(slots));
                    }
                    ++PassOrdinaryDraws();
                    ++PassTimings().spriteBatches;
                    PassTimings().spriteBatchedSprites += count;
                    PassTimings().submittedInstances += count;
                    PassTimings().submittedTriangles += uint64_t(draw.vertexCount / 3u) * count;
                    skipBatchedSprites = count - 1;
                    continue;
                }
            }
        }
        if(draw.automaticGroup!=UINT32_MAX)
        {
            if(submittedAutomaticGroups[draw.automaticGroup]) continue;
            submittedAutomaticGroups[draw.automaticGroup]=1;
            switchGpuStage(colorGpuStage(draw));
            for(uint32_t textureSlot=0;textureSlot<std::max(draw.textureSlotCount,boundTextureSlotCount);++textureSlot)
                if(!texturesBound || boundTextures[textureSlot]!=draw.textures[textureSlot]) context->SetTexture(textureSlot,draw.textures[textureSlot]);
            boundTextures=draw.textures; boundTextureSlotCount=draw.textureSlotCount; texturesBound=true;
            if (foliageDepthPrepared[draw.automaticGroup])
            {
                // ENGINE_REPLAY_TEXTURE_LOG=1 (diagnostic): the colour replay
                // binds this draw's textures; the prepass bound the group's
                // first member's. Report groups where they differ.
                static const bool replayTextureLog = ReadEnvFlag("ENGINE_REPLAY_TEXTURE_LOG", false);
                if (replayTextureLog)
                {
                    const auto& front = preparedDraws[automaticGroups[draw.automaticGroup].members.front()];
                    if (&front != &draw && (front.textures != draw.textures || front.doubleSided != draw.doubleSided ||
                        front.material != draw.material))
                        std::printf("[ReplayTex] serial %llu group %u '%s' vs front '%s' textures %d sided %d material %d\n",
                            static_cast<unsigned long long>(FrameSerial()),
                            draw.automaticGroup, draw.object ? draw.object->name.c_str() : "?",
                            front.object ? front.object->name.c_str() : "?", int(front.textures != draw.textures),
                            int(front.doubleSided != draw.doubleSided), int(front.material != draw.material));
                }
                for (const auto& instanceDraw : foliageDepthDraws[draw.automaticGroup])
                {
                    if (drawTags)
                        tagDraw("replay", draw.object, "candidates " + std::to_string(instanceDraw.instanceCount) +
                            " elements " + std::to_string(instanceDraw.elementCount) +
                            (instanceDraw.indirect ? " gpu" : " cpu") + " outputBytes " +
                            std::to_string(instanceDraw.visible ? instanceDraw.visible->GetSize() : 0));
                    auto replay = instanceDraw;
                    if (prepassIds && replay.indirect && replay.compact) replay.visible = replay.compact;
                    replay.Submit(*context, VertexFormatPipeline(
                        m_foliageEqualPipelines[draw.doubleSided ? 1 : 0].get(), replay.surfaceFormat),
                        m_emptyMorphDeltaBuffer.get(), m_emptyMorphWeightBuffer.get());
                    ++PassOrdinaryDraws();
                    ++PassTimings().automaticBatches;
                    PassTimings().automaticInstances += instanceDraw.instanceCount;
                    PassTimings().submittedInstances += instanceDraw.instanceCount;
                    PassTimings().submittedTriangles +=
                        uint64_t(instanceDraw.elementCount / 3u) * instanceDraw.instanceCount;
                }
                continue;
            }
            if (hoisted[draw.automaticGroup] == 1)
            {
                auto* pipeline = geometrySubmission.GeometryPipeline(draw, draw.pipeline);
                for (const auto& instanceDraw : hoistedDraws[draw.automaticGroup])
                    instanceDraw.Submit(*context, VertexFormatPipeline(pipeline, instanceDraw.surfaceFormat),
                        m_emptyMorphDeltaBuffer.get(), m_emptyMorphWeightBuffer.get());
                const auto& submitted = hoistedSubmitted[draw.automaticGroup];
                PassOrdinaryDraws() += static_cast<uint32_t>(submitted.draws);
                PassTimings().submittedInstances += submitted.instances;
                PassTimings().submittedTriangles += submitted.triangles;
                continue;
            }
            const auto submitted = submitAutomaticGroup(automaticGroups[draw.automaticGroup],viewProjection,0,geometrySubmission.GeometryPipeline(draw,draw.pipeline),nullptr);
            PassOrdinaryDraws() += static_cast<uint32_t>(submitted.draws);
            PassTimings().submittedInstances += submitted.instances;
            PassTimings().submittedTriangles += submitted.triangles;
            continue;
        }
        if(!lodSelection.IsSelected(draw)) continue;
        if (!draw.vertexBuffer)
            continue;
        if (draw.occlusionCandidate &&
            context->IsOccluded(draw.occlusionId))
        {
            ++PassOcclusionCulled();
            if (!shadowOnly && draw.frameItemIndex < frameRenderItems.size())
            {
                // Counted at the object's LOD 0, like the rest of the funnel.
                const auto& item = frameRenderItems[draw.frameItemIndex];
                if (!item.previousLod && (!draw.mesh || !draw.meshState->geometry.instanced) && !draw.terrain && !draw.terrainCell)
                {
                    // The object's LOD 0 elements (MeshDrawConfig::ownerFullElements).
                    const uint32_t elements = draw.mesh ? draw.meshConfig.ownerFullElements : 0u;
                    PassTimings().visibilityFunnel.meshQueryHidden.Add(1, elements / 3u);
                }
            }
            continue;
        }
        ensureRecordsUploaded();
        switchGpuStage(colorGpuStage(draw));
        if (!shadowOnly && (draw.terrain || draw.terrainCell))
        {
            ++PassTimings().terrainDraws;
            PassTimings().terrainTriangles += (draw.indexBuffer ? draw.indexCount : draw.vertexCount) / 3u;
        }
        if (drawTags)
            tagDraw("object", draw.object, "elements " + std::to_string(draw.indexBuffer ? draw.indexCount : draw.vertexCount) +
                (draw.mesh && draw.meshState->geometry.instanced ? " instanced" : ""));
        if (draw.overPicture)
        {
            if (!draw.pictureOwner || draw.pictureOwner != pictureOf) copyPicture();
            context->SetStructuredBuffer(47, m_spritePicture ? m_spritePicture.get() : m_emptyMorphDeltaBuffer.get());
            pictureOf = draw.pictureOwner;
        }
        useClip(draw.spriteClip);
        if (draw.occlusionCandidate)
            context->BeginOcclusionQuery(draw.occlusionId);
        if (draw.pmxOutline && m_pmxOutlinePipeline)
        {
            context->SetPipeline(m_pmxOutlinePipeline.get());
            context->SetConstantBuffer(
                0, m_objectConstantBuffer.get(), draw.constantBufferOffset);
            geometrySubmission.SubmitGeometry(draw);
        }
        context->SetPipeline(geometrySubmission.GeometryPipeline(draw, draw.pipeline));
        context->SetConstantBuffer(
            0, m_objectConstantBuffer.get(), draw.constantBufferOffset);
        for (uint32_t textureSlot = 0;
            textureSlot < std::max(draw.textureSlotCount,
                boundTextureSlotCount); ++textureSlot)
            if (!texturesBound || boundTextures[textureSlot] != draw.textures[textureSlot])
                context->SetTexture(textureSlot, draw.textures[textureSlot]);
        boundTextures = draw.textures;
        texturesBound = true;
        boundTextureSlotCount = draw.textureSlotCount;
        if(draw.mesh && draw.meshState->geometry.instanced)
        {
            for(const auto& range:draw.meshState->geometry.instanceRanges)
            {
                if(!range.instanceCount || !range.vertexCount)
                    continue;
                ++PassOrdinaryDraws();
                PassTimings().submittedInstances += range.instanceCount;
                PassTimings().submittedTriangles +=
                    static_cast<uint64_t>(range.vertexCount / 3u) *
                    range.instanceCount;
            }
        }
        else
        {
            ++PassOrdinaryDraws();
            const uint32_t primitiveCount = draw.indexBuffer
                ? draw.indexCount : draw.vertexCount;
            PassTimings().submittedInstances += 1;
            PassTimings().submittedTriangles +=
                primitiveCount / 3u;
        }
        geometrySubmission.SubmitMaterialGeometry(draw, geometrySubmission.GeometryPipeline(draw, draw.pipeline));
        if (draw.occlusionCandidate)
            context->EndOcclusionQuery();
        if (draw.overPicture) context->SetStructuredBuffer(47, SceneRendererLighting::AmbientOcclusionBuffer(*this));

        // Draw selected object outline overlay. Structured buffers remain
        // bound across the pipeline change and do not need rebinding.
        // Editor views only: the selection test walks the draw's parents
        // (0.14 ms a game camera pass for nothing, 2026-12-06).
        if (!includeEditorVisuals) continue;
        const uint64_t selectedPlacementId = GetViewOverlays().selectedPlacementId;
        const auto* instanceData = draw.mesh && draw.meshState->geometry.instanced
            ? draw.meshState->geometry.instanceData.get() : nullptr;
        const auto* drawLayer = draw.object
            ? draw.object->GetComponentInParent<
                Engine::Components::TerrainObjectLayer>() : nullptr;
        const bool selectedPlacement = selectedPlacementId != 0 &&
            GetViewOverlays().selectedPlacementLayer && drawLayer &&
            drawLayer->Owner == GetViewOverlays().selectedPlacementLayer && instanceData &&
            std::find(instanceData->placementIds.begin(),
                instanceData->placementIds.end(), selectedPlacementId) !=
                    instanceData->placementIds.end();
        const bool selectedObject = selectedPlacementId == 0 &&
            (GetViewOverlays().selectedMesh ? draw.mesh == GetViewOverlays().selectedMesh
                : draw.object == GetViewOverlays().selectedObject);
        if (includeEditorVisuals && !draw.preview &&
            draw.mesh != GetViewOverlays().weightPaintMesh &&
            (selectedPlacement || selectedObject) && m_objectOutlinePipeline)
        {
            const uint64_t placementId = selectedPlacement ? selectedPlacementId : 0;
            if (draw.materialRecord && draw.materialRecord->impostorBillboard)
                impostorOutlines.emplace_back(&draw, placementId);
            else drawOutline(draw, placementId);
        }
    }
    for (const auto& [draw, placementId] : impostorOutlines) drawOutline(*draw, placementId);
    useClip(nullptr);
    runRetests();   // no transparent draw this view
    slowRenderLog.Sub("c.drawn");
    PassTimings().submissionMs=std::max(0.,std::chrono::duration<double,std::milli>(RenderClock::now()-submissionStart).count()-(PassTimings().uploadMs-uploadBeforeSubmission));
    if (activeGpuStage)
    {
        context->EndGpuTiming(*activeGpuStage);
        activeGpuStage.reset();
    }
    // The main view's depth is complete: ambient occlusion for next frame.
    if (!shadowOnly)
    {
        Engine::Rendering::SceneRendererLighting::ComputeAmbientOcclusion(
            *this, context, view, proj, viewportWidth, viewportHeight);
        slowRenderLog.Sub("c.ao");
        // Occlusion pyramid from this view's depth for next frame's culling.
        Engine::Rendering::SceneRendererLighting::BuildDepthPyramid(
            *this, context, cam, view, viewProjection, proj, viewportWidth, viewportHeight);
        slowRenderLog.Sub("c.pyramid");
        // ENGINE_DUMP_PYRAMID=<dir>;<first>;<last> (scene frames): writes the
        // GPU occlusion pyramid built from each frame's depth to
        // <dir>/pyramid_<render serial>.bin (raw floats, InstanceCull.hlsl layout:
        // header with the view-projection, then the levels). Diagnostic for
        // false occlusion (todo.md "Distant forest patches vanish").
        {
            struct DumpSettings { std::string dir; uint64_t first = 0, last = 0; };
            static const DumpSettings dump = [] {
                DumpSettings settings;
                const char* value = std::getenv("ENGINE_DUMP_PYRAMID");
                if (!value || !value[0]) return settings;
                std::string text = value;
                const size_t a = text.find(';'), b = a == std::string::npos ? a : text.find(';', a + 1);
                if (a == std::string::npos || b == std::string::npos) return settings;
                settings.dir = text.substr(0, a);
                settings.first = std::strtoull(text.substr(a + 1, b - a - 1).c_str(), nullptr, 10);
                settings.last = std::strtoull(text.substr(b + 1).c_str(), nullptr, 10);
                return settings;
            }();
            struct Pending { std::unique_ptr<Engine::Graphics::IGraphicsBuffer> buffer; uint64_t frame = 0; uint64_t bytes = 0; bool busy = false; };
            static std::array<Pending, 8> ring;
            static std::array<Pending, 8> probeRing;
            if (OcclusionProbe().active && m_occlusionHistory)
            {
                for (auto& slot : probeRing)
                    if (slot.busy && slot.buffer && slot.buffer->IsReadbackReady())
                        if (const auto* mapped = static_cast<const uint32_t*>(slot.buffer->Map()))
                        {
                            const std::string path = OcclusionProbe().dir + "/probe_" + std::to_string(slot.frame) + ".bin";
                            if (FILE* file = std::fopen(path.c_str(), "wb"))
                            {
                                std::fwrite(mapped, 1, size_t(slot.bytes), file);
                                std::fclose(file);
                            }
                            slot.buffer->Unmap();
                            slot.busy = false;
                        }
                const uint64_t serial = FrameSerial();
                if (serial >= OcclusionProbe().first && serial <= OcclusionProbe().last)
                    for (auto& slot : probeRing)
                    {
                        if (slot.busy) continue;
                        const uint64_t bytes = m_occlusionHistory->GetSize();
                        if (!slot.buffer || slot.bytes != bytes)
                        {
                            slot.buffer = m_graphicsProvider->GetBufferFactory()->CreateBuffer(
                                Engine::Graphics::IGraphicsBuffer::Usage::StorageBuffer,
                                Engine::Graphics::IGraphicsBuffer::AccessMode::Readback, bytes, nullptr, sizeof(uint32_t));
                            slot.bytes = bytes;
                        }
                        if (slot.buffer && context->CopyBuffer(m_occlusionHistory.get(), slot.buffer.get(), bytes))
                        {
                            slot.frame = serial;
                            slot.busy = true;
                        }
                        break;
                    }
            }
            if (!dump.dir.empty())
            {
                for (auto& slot : ring)
                    if (slot.busy && slot.buffer && slot.buffer->IsReadbackReady())
                        if (const auto* mapped = static_cast<const float*>(slot.buffer->Map()))
                        {
                            const std::string path = dump.dir + "/pyramid_" + std::to_string(slot.frame) + ".bin";
                            if (FILE* file = std::fopen(path.c_str(), "wb"))
                            {
                                std::fwrite(mapped, 1, size_t(slot.bytes), file);
                                std::fclose(file);
                            }
                            slot.buffer->Unmap();
                            slot.busy = false;
                        }
                const uint64_t frame = m_scene.GetFrameIndex();
                if (m_depthPyramidValid && m_depthPyramid && frame >= dump.first && frame <= dump.last)
                    for (auto& slot : ring)
                    {
                        if (slot.busy) continue;
                        if (!slot.buffer || slot.bytes != m_depthPyramidBytes)
                        {
                            slot.buffer = m_graphicsProvider->GetBufferFactory()->CreateBuffer(
                                Engine::Graphics::IGraphicsBuffer::Usage::StorageBuffer,
                                Engine::Graphics::IGraphicsBuffer::AccessMode::Readback, m_depthPyramidBytes, nullptr, sizeof(float));
                            slot.bytes = m_depthPyramidBytes;
                        }
                        if (slot.buffer && context->CopyBuffer(m_depthPyramid.get(), slot.buffer.get(), m_depthPyramidBytes))
                        {
                            slot.frame = m_depthPyramidFrameSerial;   // files by render serial (frames.jsonl render_serial)
                            slot.busy = true;
                        }
                        break;
                    }
            }
        }
    }

    ensureRecordsUploaded();
    RenderParticles(context, proj * view, view, interleaveParticles ? &particleWindow : nullptr);
    // Scene helpers (grid) after opaque objects so blending works correctly.
    if (includeEditorVisuals && FrameSettings().showGrid && m_gridPipeline)
    {
        const auto& settings = FrameSettings();
        GridCBData gridData{};
        // Reconstruct grid rays relative to the camera. Inverting a matrix
        // with a large camera translation loses precision near the horizon.
        gridData.invVP = glm::inverse(proj * glm::mat4(glm::mat3(view)));
        gridData.cameraPos = cameraPosition;
        gridData.cellSize = settings.gridCellSize;
        gridData.gridColor = { settings.gridColor.x, settings.gridColor.y, settings.gridColor.z, settings.gridOpacity };
        // One zoom level for the whole plane keeps the grid's hierarchy
        // stable as the camera moves. The shader uses axisColor.a for it.
        const float gridBaseSpacing = std::max(std::abs(settings.gridCellSize), 0.000001f);
        const float gridZoomLevel = mode2D ? 0.f : std::clamp(
            std::log10(std::max(std::abs(cameraPosition.y) / gridBaseSpacing,
                0.000001f)), -6.f, 8.f);
        gridData.axisColor = { settings.gridOriginColor.x, settings.gridOriginColor.y,
            settings.gridOriginColor.z, gridZoomLevel };
        gridData.fadeDistance = settings.gridFadeDistance;
        gridData.nearPlane = cameraProjection.nearPlane;
        gridData.farPlane = cameraProjection.farPlane;
        gridData.mode2D = mode2D ? 1.f : 0.f;
        std::memcpy(m_gridCBMapped, &gridData, sizeof(GridCBData));
        context->SetPipeline(m_gridPipeline.get());
        context->SetConstantBuffer(0, m_gridConstantBuffer.get(), 0);
        // Fullscreen triangle (3 vertices, no vertex buffer).
        context->DrawInstanced(3, 1, 0, 0);
    }
    slowRenderLog.Sub("c.overlays");
    const auto retainedUiStart=RenderClock::now();
    // Screen-space retained UI is a game-view pass. The scene editor camera
    // should inspect UI objects in the scene without applying runtime
    // fullscreen composition that anchors to the active viewport.
    // In-scene UI (editor views; a renderer without the overlay pipelines)
    // records on the scene's owner thread, which builds the draw list here.
    // The game's overlay is built in preparation instead (PrepareUiOverlay).
    if (m_uiRenderer && (!includeEditorVisuals || FrameSettings().sceneViewUiOverlay) &&
        !(m_uiDrawnAsOverlay && !includeEditorVisuals) && m_scene.IsOwnerThread())
        m_uiRenderer->Render(*this, context, aspect, static_cast<float>(viewportHeight), false,
            !t_recordingNativeCommands);
    slowRenderLog.Sub("c.ui");
    slowRenderLog.Sub("c.debug");
    // Texture footprints join here (not in FootprintJoin's destructor) so the
    // slow-render log times the wait: 1.4 ms median, 7 ms p90 in the city (2026-12-05).
    if (footprintJoin.job.Valid()) footprintJoin.job.Get();
    slowRenderLog.Sub("c.footprints");
    PassTimings().retainedUiMs=std::chrono::duration<double,std::milli>(RenderClock::now()-retainedUiStart).count();
}

}
