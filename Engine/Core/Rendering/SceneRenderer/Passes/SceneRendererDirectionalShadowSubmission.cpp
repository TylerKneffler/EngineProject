#include "Core/Rendering/SceneRenderer.h"
#include "Core/Rendering/SceneRenderer/Passes/SceneRendererDirectionalShadowSubmission.h"

#include "Core/Graphics/IGraphicsContext.h"
#include "Core/Graphics/IPipelineState.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Mesh/MeshRenderState.h"
#include "Core/Rendering/RenderJobs.h"
#include "Core/Rendering/RenderUtilities.h"
#include "Core/Graphics/GraphicsCommandPacket.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace Engine::Rendering
{
void SceneRendererDirectionalShadowSubmission::Submit(
    DirectionalShadowSubmissionContext& input)
{
    SceneRenderer& renderer = input.renderer;
    auto& scene = renderer.GetScene();
    auto* context = input.graphics;
    using Clock = std::chrono::steady_clock;
    const auto elapsedMs = [](Clock::time_point start, Clock::time_point end)
    {
        return std::chrono::duration<double, std::milli>(end - start).count();
    };
    const auto threadCycles = []() -> uint64_t
    {
#if defined(_WIN32)
        ULONG64 cycles = 0;
        QueryThreadCycleTime(GetCurrentThread(), &cycles);
        return cycles;
#else
        return 0;
#endif
    };
    const auto submissionCyclesStart = scene.IsUpdateProfilingEnabled()
        ? threadCycles() : 0;
    const uint32_t tileResolution = input.cascadeCount > 1u
        ? input.atlasResolution / 2u : input.atlasResolution;
    // Hoisted culls: list every instanced group each redrawn cascade draws,
    // in submission order, and cull them all before the first draw.
    using HoistedGroup = DirectionalShadowSubmissionContext::HoistedGroup;
    std::vector<HoistedGroup> hoisted;
    std::array<std::vector<uint32_t>, 4> hoistedIndex;
    if (input.hoistCulls)
    {
        for (uint32_t cascade = 0; cascade < input.cascadeCount; ++cascade)
        {
            if (!input.dirtyMask[cascade]) continue;
            auto& index = hoistedIndex[cascade];
            index.assign(input.automaticGroups.size(), UINT32_MAX);
            for (size_t drawIndex = 0; drawIndex < input.draws.size(); ++drawIndex)
            {
                if (!(input.cascadeMasks[drawIndex] & (1u << cascade))) continue;
                const PreparedDraw& draw = input.draws[drawIndex];
                if (draw.automaticGroup == UINT32_MAX || index[draw.automaticGroup] != UINT32_MAX) continue;
                const auto& group = input.automaticGroups[draw.automaticGroup];
                const PreparedDraw& first = input.draws[group.members.front()];
                if (!first.mesh || !first.meshState->geometry.instanced) continue;
                auto* shadowPipeline = draw.shadowDoubleSided
                    ? renderer.m_directionalShadowDoubleSidedPipeline.get()
                    : renderer.m_directionalShadowPipeline.get();
                index[draw.automaticGroup] = uint32_t(hoisted.size());
                HoistedGroup item;
                item.cascade = cascade; item.group = draw.automaticGroup;
                item.pipeline = input.geometry.GeometryPipeline(draw, shadowPipeline, true);
                hoisted.push_back(std::move(item));
            }
        }
        input.hoistCulls(hoisted);
    }
    // Counters of one cascade's recording, added to the pass's after it.
    struct CascadeCounts
    {
        uint64_t casterDraws = 0, automaticDraws = 0, explicitInstanceDraws = 0,
            ordinaryDraws = 0, drawnTriangles = 0;
        double constantBindingMs = 0, textureBindingMs = 0, geometryDrawMs = 0, maxBatchMs = 0;
    };
    // One redrawn cascade's draws into `cascadeContext`, through `geometry`
    // (which records into the same context).
    const auto recordCascade = [&](uint32_t cascade,
        Engine::Graphics::IGraphicsContext* cascadeContext,
        SceneRendererGeometrySubmission& geometry, CascadeCounts& counts)
    {
        std::array<const Engine::Graphics::IGraphicsTexture*, 30> shadowTextures{};
        bool shadowTexturesBound = false;
        // The cascade's atlas tile (2 x 2, or 2 x 3 with the refresh blend's
        // spares; SceneRendererShadows assigns them).
        const uint32_t tile = renderer.m_directionalShadowCascadeTile[cascade];
        const uint32_t tileX = input.cascadeCount > 1u ? tile & 1u : 0u;
        const uint32_t tileY = input.cascadeCount > 1u ? tile >> 1u : 0u;
        // The rectangle redrawn: the whole tile, or a far region refresh's
        // texels (drawn through the matching cropped projection).
        const bool region = input.farRegionRefresh && input.cascades.hasFarCascade &&
            cascade + 1u == input.cascadeCount;
        const glm::uvec4 rect = region
            ? input.farRegionPixels
            : glm::uvec4(0u, 0u, tileResolution, tileResolution);
        const uint32_t left = tileX * tileResolution + rect.x;
        const uint32_t top = tileY * tileResolution + rect.y;
        const uint32_t right = tileX * tileResolution + rect.z;
        const uint32_t bottom = tileY * tileResolution + rect.w;
        cascadeContext->SetViewport({
            static_cast<float>(left), static_cast<float>(top),
            static_cast<float>(right - left), static_cast<float>(bottom - top), 0.f, 1.f });
        cascadeContext->SetScissorRect({
            static_cast<int32_t>(left), static_cast<int32_t>(top),
            static_cast<int32_t>(right), static_cast<int32_t>(bottom) });
        if (input.preserveAtlas)
            cascadeContext->ClearDepthRectangle({
                int32_t(left), int32_t(top), int32_t(right), int32_t(bottom) },
                Engine::Graphics::Depth::ClearValue);

        std::vector<uint8_t> automaticSubmitted(input.automaticGroups.size(), 0);
        for (size_t drawIndex = 0; drawIndex < input.draws.size(); ++drawIndex)
        {
            if (!(input.cascadeMasks[drawIndex] & (1u << cascade)))
                continue;
            const PreparedDraw& draw = input.draws[drawIndex];
            if (draw.automaticGroup != UINT32_MAX &&
                automaticSubmitted[draw.automaticGroup])
                continue;
            if (draw.automaticGroup == UINT32_MAX &&
                !input.lodSelection.IsSelected(draw, true))
                continue;

            auto* shadowPipeline = draw.shadowDoubleSided
                ? renderer.m_directionalShadowDoubleSidedPipeline.get()
                : renderer.m_directionalShadowPipeline.get();
            const auto bindStarted = scene.IsUpdateProfilingEnabled()
                ? Clock::now() : Clock::time_point{};
            auto* resolvedPipeline = input.geometry.GeometryPipeline(
                draw, shadowPipeline, true);
            cascadeContext->SetPipeline(resolvedPipeline);
            const uint32_t recordIndex = cascade * renderer.m_objectCapacity +
                draw.drawData.objectIndex;
            cascadeContext->SetConstantBuffer(0, renderer.m_shadowConstantBuffer.get(),
                static_cast<uint64_t>(recordIndex) * renderer.kCBStride);
            const auto afterConstants = scene.IsUpdateProfilingEnabled()
                ? Clock::now() : Clock::time_point{};
            for (uint32_t textureSlot = 0; textureSlot < 12; ++textureSlot)
            {
                if (textureSlot != 7u && (!shadowTexturesBound ||
                    shadowTextures[textureSlot] != draw.textures[textureSlot]))
                    cascadeContext->SetTexture(textureSlot, draw.textures[textureSlot]);
            }
            shadowTextures = draw.textures;
            shadowTexturesBound = true;
            const auto beforeGeometry = scene.IsUpdateProfilingEnabled()
                ? Clock::now() : Clock::time_point{};
            if (draw.automaticGroup != UINT32_MAX)
            {
                automaticSubmitted[draw.automaticGroup] = 1;
                const uint32_t hoistedItem = hoistedIndex[cascade].empty()
                    ? UINT32_MAX : hoistedIndex[cascade][draw.automaticGroup];
                SubmittedGeometry submitted{};
                if (hoistedItem != UINT32_MAX)
                {
                    const auto& item = hoisted[hoistedItem];
                    for (const auto& instanceDraw : item.draws)
                        instanceDraw.Submit(*cascadeContext,
                            renderer.VertexFormatPipeline(item.pipeline, instanceDraw.surfaceFormat),
                            renderer.m_emptyMorphDeltaBuffer.get(), renderer.m_emptyMorphWeightBuffer.get());
                    submitted = item.submitted;
                }
                else
                    submitted = input.submitAutomaticGroup(
                        input.automaticGroups[draw.automaticGroup],
                        input.drawViewProjections[cascade],
                        cascade * renderer.m_objectCapacity, resolvedPipeline,
                        &input.cascadeVisible[cascade]);
                counts.casterDraws +=
                    submitted.draws;
                counts.automaticDraws += submitted.draws;
                if (scene.IsUpdateProfilingEnabled())
                {
                    counts.constantBindingMs +=
                        elapsedMs(bindStarted, afterConstants);
                    counts.textureBindingMs +=
                        elapsedMs(afterConstants, beforeGeometry);
                    const double batchMs = elapsedMs(beforeGeometry, Clock::now());
                    counts.geometryDrawMs += batchMs;
                    counts.maxBatchMs = std::max(
                        counts.maxBatchMs, batchMs);
                }
                continue;
            }

            geometry.SubmitGeometry(draw, true);
            if (scene.IsUpdateProfilingEnabled())
            {
                counts.constantBindingMs +=
                    elapsedMs(bindStarted, afterConstants);
                counts.textureBindingMs +=
                    elapsedMs(afterConstants, beforeGeometry);
                const double batchMs = elapsedMs(beforeGeometry, Clock::now());
                counts.geometryDrawMs += batchMs;
                counts.maxBatchMs = std::max(
                    counts.maxBatchMs, batchMs);
            }
            if (draw.mesh && draw.meshState->geometry.instanced)
            {
                const auto& ranges = draw.meshState->geometry.instanceRanges;
                const auto draws = static_cast<uint32_t>(std::count_if(
                    ranges.begin(), ranges.end(),
                    [](const auto& range)
                    { return range.instanceCount && range.vertexCount; }));
                counts.casterDraws += draws;
                counts.explicitInstanceDraws += draws;
                for (const auto& range : ranges)
                    counts.drawnTriangles += uint64_t(range.instanceCount) * (range.vertexCount / 3u);
            }
            else
            {
                ++counts.casterDraws;
                ++counts.ordinaryDraws;
                counts.drawnTriangles += (draw.shadowIndexBuffer
                    ? draw.shadowIndexCount : draw.shadowVertexCount) / 3u;
            }
        }
    };
    std::vector<uint32_t> redrawn;
    for (uint32_t cascade = 0; cascade < input.cascadeCount; ++cascade)
    {
        if (!input.dirtyMask[cascade])
            continue;
        renderer.m_shadowDebugSnapshot.refreshedCascadeMask |= 1u << cascade;
        renderer.m_lastShadowCpuTiming.refreshedCascadeMask |= 1u << cascade;
        redrawn.push_back(cascade);
    }
    std::vector<CascadeCounts> counts(redrawn.size());
    // Each redrawn cascade its own job (todo.md C1), recording into a packet
    // of its own that the pass's packet replays in cascade order. Needs the
    // hoisted culls (the per-group culls write the pass's counters unlocked)
    // and a packet to record into. Automatic groups take the recording lock
    // and record into the job's packet (t_shadowCascadeContext).
    // ENGINE_PARALLEL_SHADOW_CASCADES=0 records them one after another (A/B).
    static const bool parallelCascades = [] {
        const char* value = std::getenv("ENGINE_PARALLEL_SHADOW_CASCADES");
        return !(value && value[0] == '0');
    }();
    auto* packet = dynamic_cast<Engine::Graphics::GraphicsCommandPacket*>(context);
    if (parallelCascades && packet && input.hoistCulls && redrawn.size() > 1u)
    {
        std::vector<std::shared_ptr<Engine::Graphics::GraphicsCommandPacket>> children(redrawn.size());
        for (size_t index = 0; index < redrawn.size(); ++index)
        {
            children[index] = renderer.m_shadowCascadePackets[redrawn[index]].Acquire();
            children[index]->CopyCapabilities(*packet);
        }
        RenderJobs::Get().For(redrawn.size(), 1, [&](size_t index)
        {
            auto* child = children[index].get();
            const bool previousShadowPass = SceneRenderer::t_shadowPass;
            auto* const previousContext = SceneRenderer::t_shadowCascadeContext;
            SceneRenderer::t_shadowPass = true;
            SceneRenderer::t_shadowCascadeContext = child;
            struct Restore
            {
                bool shadowPass; Engine::Graphics::IGraphicsContext* context;
                ~Restore()
                {
                    SceneRenderer::t_shadowPass = shadowPass;
                    SceneRenderer::t_shadowCascadeContext = context;
                }
            } restore{ previousShadowPass, previousContext };
            SceneRendererGeometrySubmission geometry(renderer, child);
            recordCascade(redrawn[index], child, geometry, counts[index]);
        });
        for (auto& child : children)
            packet->AppendPacket(std::move(child));
    }
    else
        for (size_t index = 0; index < redrawn.size(); ++index)
            recordCascade(redrawn[index], context, input.geometry, counts[index]);
    for (const auto& cascadeCounts : counts)
    {
        auto& timing = renderer.m_lastShadowCpuTiming;
        renderer.m_shadowDebugSnapshot.submittedCasterDrawCount +=
            static_cast<uint32_t>(cascadeCounts.casterDraws);
        timing.automaticDraws += cascadeCounts.automaticDraws;
        timing.explicitInstanceDraws += cascadeCounts.explicitInstanceDraws;
        timing.ordinaryDraws += cascadeCounts.ordinaryDraws;
        timing.drawnTriangles += cascadeCounts.drawnTriangles;
        timing.constantBindingMs += cascadeCounts.constantBindingMs;
        timing.textureBindingMs += cascadeCounts.textureBindingMs;
        timing.geometryDrawMs += cascadeCounts.geometryDrawMs;
        timing.maxBatchMs = std::max(timing.maxBatchMs, cascadeCounts.maxBatchMs);
    }

    if (scene.IsUpdateProfilingEnabled())
    {
        renderer.m_lastShadowCpuTiming.submissionThreadCycles =
            threadCycles() - submissionCyclesStart;
        renderer.m_lastShadowCpuTiming.submissionWallMs = elapsedMs(
            input.recordsUploadedAt, Clock::now());
    }
    const auto restoreStarted = Clock::now();
    context->EndDepthOnlyPass();
    context->EndGpuTiming(Engine::Graphics::GpuTimingStage::Shadow);
    renderer.m_lastShadowCpuTiming.passRestoreMs = elapsedMs(
        restoreStarted, Clock::now());
    renderer.m_lastShadowCpuTiming.drawSubmissionMs = elapsedMs(
        input.recordsUploadedAt, Clock::now());

    if (!input.cascadeCacheCommitted)
        CommitCascadeCache(renderer, input.quality, input.atlasResolution, input.cascades,
            input.cascadeCount, input.dirtyMask, input.shadowSelection, input.cameraPosition,
            input.farRegionRefresh);

    // ENGINE_SHADOW_DUMP=<path>: the sun's shadow atlas as the shadows see it,
    // once, after ENGINE_SHADOW_DUMP_PASS shadow passes (default 600; a still
    // camera's cascades have all been drawn by then). Writes <path>.f32 (the
    // depths, rows tightly packed, reverse-Z: casters nearest the light are
    // largest) and <path>.json (atlas size, each cascade's tile and the
    // view-projection its image was drawn with, the direction to the light).
    // tools/shadow_dump.py turns it into images and world positions.
    static const char* dumpPath = std::getenv("ENGINE_SHADOW_DUMP");
    if (dumpPath && *dumpPath)
    {
        static const uint64_t dumpPass = [] {
            const char* value = std::getenv("ENGINE_SHADOW_DUMP_PASS");
            return value ? std::strtoull(value, nullptr, 10) : 600ull;
        }();
        static uint64_t passes = 0;
        static bool requested = false, written = false;
        struct Metadata { uint32_t count = 0; std::array<uint32_t, 4> tiles{}; std::array<glm::mat4, 4> viewProjections{};
            glm::vec3 toLight{0.f}; };
        static Metadata metadata;
        if (!requested && ++passes >= dumpPass && renderer.m_directionalShadowMap &&
            context->RequestTextureReadback(renderer.m_directionalShadowMap.get()))
        {
            std::fprintf(stderr, "[Shadows] atlas readback requested after %llu shadow passes\n",
                static_cast<unsigned long long>(passes));
            requested = true;
            metadata.count = input.cascadeCount;
            for (uint32_t cascade = 0; cascade < input.cascadeCount && cascade < 4u; ++cascade)
            {
                metadata.tiles[cascade] = renderer.m_directionalShadowCascadeTile[cascade];
                metadata.viewProjections[cascade] = renderer.m_directionalShadowCachedViewProjections[cascade];
            }
            metadata.toLight = glm::normalize(input.shadowSelection.directionToLight);
        }
        std::vector<uint8_t> bytes;
        uint32_t width = 0, height = 0, rowPitch = 0;
        if (requested && !written && context->TakeTextureReadback(bytes, width, height, rowPitch))
        {
            written = true;
            const std::string base(dumpPath);
            if (FILE* depth = std::fopen((base + ".f32").c_str(), "wb"))
            {
                for (uint32_t row = 0; row < height; ++row)
                    std::fwrite(bytes.data() + size_t(row) * rowPitch, sizeof(float), width, depth);
                std::fclose(depth);
            }
            if (FILE* json = std::fopen((base + ".json").c_str(), "w"))
            {
                std::fprintf(json, "{\"width\": %u, \"height\": %u, \"tileSize\": %u, \"cascades\": %u,"
                    " \"toLight\": [%.6f, %.6f, %.6f], \"tiles\": [", width, height,
                    metadata.count > 1u ? width / 2u : width, metadata.count,
                    metadata.toLight.x, metadata.toLight.y, metadata.toLight.z);
                for (uint32_t cascade = 0; cascade < metadata.count; ++cascade)
                    std::fprintf(json, "%s%u", cascade ? ", " : "", metadata.tiles[cascade]);
                std::fprintf(json, "], \"viewProjections\": [");
                for (uint32_t cascade = 0; cascade < metadata.count; ++cascade)
                {
                    std::fprintf(json, "%s[", cascade ? ", " : "");
                    // Column-major, as glm stores it.
                    for (int element = 0; element < 16; ++element)
                        std::fprintf(json, "%s%.9g", element ? ", " : "",
                            metadata.viewProjections[cascade][element / 4][element % 4]);
                    std::fprintf(json, "]");
                }
                std::fprintf(json, "]}\n");
                std::fclose(json);
            }
            std::fprintf(stderr, "[Shadows] dumped the %ux%u atlas to %s.f32/.json\n", width, height, dumpPath);
        }
    }
}

void SceneRendererDirectionalShadowSubmission::CommitCascadeCache(SceneRenderer& renderer,
    const Engine::Model::GraphicsQualityValues& quality, uint32_t atlasResolution,
    const SceneRendererShadows::ShadowCascadeSet& cascades, uint32_t cascadeCount,
    const std::array<uint8_t, 4>& dirtyMask,
    const Engine::Model::RealtimeShadowSelection& shadowSelection,
    const glm::vec3& cameraPosition, bool farRegionRefresh)
{
    auto& scene = renderer.GetScene();
    renderer.m_directionalShadowCacheValid = true;
    renderer.m_directionalShadowCachedQuality = quality;
    renderer.m_directionalShadowLastRenderedFrame =
        renderer.m_directionalShadowFrameCounter;
    renderer.m_directionalShadowCachedResolution = atlasResolution;
    renderer.m_directionalShadowCachedCascadeCount = cascades.count;
    renderer.m_directionalShadowCachedLightKey =
        shadowSelection.stableLightKey;
    renderer.m_directionalShadowCachedCameraPosition = cameraPosition;
    renderer.m_directionalShadowCachedDirection = glm::normalize(
        shadowSelection.directionToLight);
    for (uint32_t cascade = 0; cascade < cascadeCount; ++cascade)
    {
        if (!dirtyMask[cascade])
            continue;
        // A region refresh keeps the tile's square, age and revision: the
        // rest of the tile is still the earlier drawing.
        if (farRegionRefresh && cascades.hasFarCascade &&
            cascade + 1u == cascadeCount)
            continue;
        renderer.m_directionalShadowCachedViewProjections[cascade] =
            cascades.viewProjections[cascade];
        renderer.m_directionalShadowCachedCascadeCenters[cascade] =
            cascades.centers[cascade];
        renderer.m_directionalShadowCachedCascadeRadii[cascade] =
            cascades.radii[cascade];
        renderer.m_directionalShadowCascadeLastRenderedFrame[cascade] =
            renderer.m_directionalShadowFrameCounter;
        if (cascades.hasFarCascade && cascade + 1u == cascadeCount)
            renderer.m_directionalShadowFarStructureRevision =
                scene.GetStructureRevision();
    }
    renderer.m_directionalShadowCachedCascadeSplits = cascades.splits;
    renderer.m_directionalShadowCachedCascadeData = cascades.data;
    renderer.m_directionalShadowCachedCameraData = cascades.cameraData;
}
}
