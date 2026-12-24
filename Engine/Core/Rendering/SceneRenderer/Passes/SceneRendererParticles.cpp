#include "Core/Rendering/SceneRenderer/Passes/SceneRendererParticles.h"

#include "Core/Rendering/SceneRenderer.h"
#include "Core/Rendering/SceneRenderer/Passes/SceneRendererLighting.h"
#include "Core/Components/Particles/ParticleEmitter.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Graphics/IGraphicsBuffer.h"
#include "Core/Graphics/IGraphicsContext.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Graphics/IPipelineState.h"
#include "Core/Rendering/RenderJobs.h"
#include "Core/Rendering/RenderUtilities.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <vector>

namespace Engine::Rendering
{
using Scene = Engine::Scene::Scene;
using Engine::Core::Object;
using Engine::Graphics::IGraphicsContext;
using Engine::Graphics::IGraphicsBuffer;
namespace
{
struct ParticleGPUData
{
    glm::vec4 positionSize;
    glm::vec4 colorAlpha;
    glm::vec4 rotation;
};

struct FluidSurfaceParticleData
{
    glm::vec4 positionAge;
    glm::vec4 velocityLife;
    glm::vec4 colorSize;
    glm::uvec4 meta;
};

struct ParticleCBData
{
    glm::mat4 viewProjection;
    glm::vec4 cameraRight;
    glm::vec4 cameraUp;
    glm::vec4 particleParams;
};

static_assert(sizeof(ParticleGPUData) == 48, "Particle vertex layout must match Particle.hlsl");
static_assert(sizeof(ParticleFrame::Record) == sizeof(ParticleGPUData), "Particle frame records are vertices");
static_assert(sizeof(ParticleFrame::FluidSample) == sizeof(FluidSurfaceParticleData), "Fluid samples are buffer entries");
static_assert(sizeof(FluidSurfaceParticleData) == 64, "Fluid surface buffer must match Particle.hlsl");
static_assert(sizeof(ParticleCBData) == 112, "Particle constants must fit Vulkan push constants");
}

void SceneRendererParticles::RecordGpuSimulation(SceneRenderer& renderer, IGraphicsContext* context)
{
    Scene& scene = renderer.GetScene();
    if (!context) return;
    // The component registry lists emitters directly; scanning every scene
    // object with GetComponent cost milliseconds in large landscapes.
    for (auto* emitter : scene.GetComponents<Engine::Components::ParticleEmitter>())
        if (emitter->Owner && emitter->Owner->IsEnabledInHierarchy())
            emitter->RecordGpuSimulation(context);
}

namespace
{
// An emitter texture's GPU texture as the frame is prepared (todo.md A5):
// recording binds it without reading the Texture.
std::shared_ptr<Engine::Graphics::IGraphicsTexture> GraphicsTextureOf(
    const std::shared_ptr<Engine::Components::Texture>& texture)
{
    return texture ? texture->GetGraphicsTextureOwner() : nullptr;
}

// The frame's particle snapshot: the packet's while recording a packet
// (SceneRenderer::RecordingConstants), else one taken from the live scene
// once per prepared frame serial (immediate paths).
const ParticleFrame& CurrentParticleFrame(SceneRenderer& renderer, uint64_t serial)
{
    if (const auto* constants = SceneRenderer::RecordingConstants();
        constants && constants->particles)
        return *constants->particles;
    thread_local ParticleFrame live;
    thread_local uint64_t liveSerial = UINT64_MAX;
    thread_local const SceneRenderer* liveRenderer = nullptr;
    if (serial == 0 || serial != liveSerial || liveRenderer != &renderer)
    {
        SceneRendererParticles::Snapshot(renderer, live);
        liveSerial = serial;
        liveRenderer = &renderer;
    }
    return live;
}
}

void SceneRendererParticles::Snapshot(SceneRenderer& renderer, ParticleFrame& frame)
{
    Scene& scene = renderer.GetScene();
    frame.records.clear();
    frame.batches.clear();
    frame.fluidSurfaces.clear();
    frame.gpuEmitters.clear();
    constexpr size_t RenderLimit = 100000;
    auto& records = frame.records;
    for (auto* emitter : scene.GetComponents<Engine::Components::ParticleEmitter>())
    {
        Object* const object = emitter->Owner;
        if (!object || !object->IsEnabledInHierarchy()) continue;
        if (emitter->GetGpuDrawBuffer())
        {
            const auto texture = emitter->PrepareTexture(renderer.m_graphicsProvider);
            frame.gpuEmitters.push_back({ emitter, object, GraphicsTextureOf(texture),
                std::clamp(emitter->opacity, 0.f, 1.f),
                emitter->blendMode == static_cast<int>(
                    Engine::Components::ParticleEmitter::BlendMode::Alpha), texture != nullptr,
                emitter->GetSortingOrder(), object->transform.GetWorldPosition().z });
        }
        if (records.size() >= RenderLimit) continue;
        const uint32_t batchFirst = static_cast<uint32_t>(records.size());
        const glm::mat4 world = object->transform.GetWorldMatrix();
        constexpr size_t FluidSurfaceLimit = 512;
        if (emitter->fluidEnabled && emitter->fluidVisual &&
            !emitter->GetParticles().empty())
        {
            const auto& particles = emitter->GetParticles();
            const size_t sampleCount = std::min(particles.size(), FluidSurfaceLimit);
            auto& surfaceEntry = frame.fluidSurfaces.emplace_back();
            auto& surface = surfaceEntry.samples;
            surface.assign(sampleCount + 1u, {});
            surface[0].meta.x = static_cast<uint32_t>(sampleCount);
            Engine::Rendering::RenderJobs::Get().For(sampleCount, 128, [&](size_t i)
            {
                const auto& particle = particles[i * particles.size() / sampleCount];
                const glm::vec3 position = emitter->worldSpace
                    ? particle.position
                    : glm::vec3(world * glm::vec4(particle.position, 1.f));
                surface[i + 1u].positionAge = glm::vec4(position, 0.f);
                surface[i + 1u].velocityLife = glm::vec4(
                    emitter->worldSpace ? particle.velocity :
                    glm::mat3(world) * particle.velocity, 0.f);
                surface[i + 1u].colorSize = glm::vec4(emitter->ColorOf(particle),
                    emitter->SizeOf(particle) * std::clamp(emitter->fluidVisualRadiusScale,
                        0.5f, 3.f));
            });
            surfaceEntry.owner = object;
            surfaceEntry.opacity = std::clamp(emitter->opacity, 0.f, 1.f);
            surfaceEntry.particleCount = static_cast<uint32_t>(particles.size());
            surfaceEntry.sortingLayer = emitter->GetSortingOrder();
            surfaceEntry.sortDepth = world[3].z;
            continue;
        }
        const auto& particles = emitter->GetParticles();
        const bool sheet = emitter->SheetFrameCount() > 1;
        const size_t count = std::min(particles.size(),
            RenderLimit - records.size());
        records.resize(records.size() + count);
        Engine::Rendering::RenderJobs::Get().For(count, 512, [&](size_t index)
        {
            const auto& particle = particles[index];
            const glm::vec3 position = emitter->worldSpace
                ? particle.position
                : glm::vec3(world * glm::vec4(particle.position, 1.f));
            float fade = std::clamp(1.f - particle.age /
                std::max(particle.lifetime, 0.001f), 0.f, 1.f);
            if (emitter->fadeInTime > 0.f)
                fade = std::min(fade, std::clamp(particle.age / emitter->fadeInTime, 0.f, 1.f));
            records[batchFirst + index] = { glm::vec4(position, emitter->SizeOf(particle)),
                glm::vec4(emitter->ColorOf(particle), fade *
                    std::clamp(emitter->opacity, 0.f, 1.f)),
                glm::vec4(particle.rotation, sheet ? static_cast<float>(emitter->SheetFrame(
                    particle.age, particle.lifetime, particle.id)) : 0.f, 0.f, 0.f) };
        });
        const uint32_t batchCount = static_cast<uint32_t>(records.size()) - batchFirst;
        if (batchCount)
        {
            const auto texture = emitter->PrepareTexture(renderer.m_graphicsProvider);
            frame.batches.push_back({ batchFirst, batchCount, GraphicsTextureOf(texture),
                emitter->blendMode == static_cast<int>(
                    Engine::Components::ParticleEmitter::BlendMode::Alpha),
                object, std::max(0.f, emitter->softness),
                std::max(0.f, emitter->nearFadeDistance), texture != nullptr,
                emitter->GetSortingOrder(), world[3].z,
                sheet ? std::clamp(emitter->sheetColumns, 1, 255) : 1, sheet ? std::clamp(emitter->sheetRows, 1, 255) : 1 });
        }
    }
}

void SceneRendererParticles::PrepareSortWindow(SceneRenderer& renderer, ParticleSortWindow& window)
{
    const ParticleFrame& frame = CurrentParticleFrame(renderer, renderer.FrameSerial());
    window = {};
    for (const auto& batch : frame.batches) window.keys.emplace_back(batch.sortingLayer, batch.sortDepth);
    for (const auto& surface : frame.fluidSurfaces) window.keys.emplace_back(surface.sortingLayer, surface.sortDepth);
    for (const auto& gpu : frame.gpuEmitters) window.keys.emplace_back(gpu.sortingLayer, gpu.sortDepth);
    window.order.resize(window.keys.size());
    for (uint32_t i = 0; i < window.order.size(); ++i) window.order[i] = i;
    std::stable_sort(window.order.begin(), window.order.end(), [&](uint32_t a, uint32_t b)
    {
        return ParticleSortWindow::Before(window.keys[a].first, window.keys[a].second,
            window.keys[b].first, window.keys[b].second);
    });
    window.drawn.assign(window.keys.size(), 0);
    window.prepared = true;
}

void SceneRendererParticles::Render(SceneRenderer& renderer, IGraphicsContext* context,
    const glm::mat4& viewProjection, const glm::mat4& view,
    ParticleSortWindow* window, bool all, int layer, float depth)
{
    // A 2D view's call draws only its window's emitters (in back-to-front order).
    std::vector<uint32_t> windowItems;
    if (window)
    {
        if (!window->prepared) PrepareSortWindow(renderer, *window);
        while (window->cursor < window->order.size())
        {
            const uint32_t item = window->order[window->cursor];
            const auto& key = window->keys[item];
            if (!all && !ParticleSortWindow::Before(key.first, key.second, layer, depth)) break;
            windowItems.push_back(item);
            window->drawn[item] = 1;
            ++window->cursor;
        }
        if (windowItems.empty()) return;
    }
    if (!context || !renderer.m_particlePipeline || !renderer.m_particleAlphaPipeline ||
        !renderer.m_graphicsProvider)
        return;
    auto* contextFactory = renderer.m_graphicsProvider->GetContextFactory();
    auto* bufferFactory = renderer.m_graphicsProvider->GetBufferFactory();
    if (!contextFactory || !bufferFactory)
        return;
    const uint32_t frameSlot = renderer.FrameSlot();
    if (frameSlot >= renderer.m_particleDrawSlots.size())
        renderer.m_particleDrawSlots.resize(static_cast<size_t>(frameSlot) + 1u);
    const uint64_t serial = renderer.FrameSerial();
    auto& slot = renderer.m_particleDrawSlots[frameSlot];
    if (serial == 0 || serial != slot.preparedSerial)
    {
        slot.preparedSerial = serial;
        slot.constantCursor = 0;
        slot.fogCursor = 0;
        slot.batches.clear();
        slot.fluidSurfaces.clear();
        const ParticleFrame& frame = CurrentParticleFrame(renderer, serial);
        const auto& records = frame.records;
        for (const auto& batch : frame.batches)
            slot.batches.push_back({ batch.first, batch.count, batch.texture, batch.alphaBlend,
                batch.owner, batch.softness, batch.nearFadeDistance, batch.textured,
                batch.sheetColumns, batch.sheetRows });
        for (const auto& surface : frame.fluidSurfaces)
        {
            auto buffer = bufferFactory->CreateBuffer(
                IGraphicsBuffer::Usage::ShaderResource,
                IGraphicsBuffer::AccessMode::Upload,
                static_cast<uint64_t>(surface.samples.size()) * sizeof(surface.samples[0]),
                surface.samples.data(), sizeof(surface.samples[0]));
            if (!buffer)
                throw std::runtime_error("Could not create fluid surface buffer");
            slot.fluidSurfaces.push_back({ std::move(buffer),
                const_cast<Object*>(surface.owner), surface.opacity, surface.particleCount });
        }
        slot.particleCount = static_cast<uint32_t>(records.size());
        if (slot.particleCount)
        {
            if (slot.particleCount > slot.vertexCapacity)
            {
                if (slot.vertices)
                    renderer.RetireSceneBuffer(std::move(slot.vertices));
                slot.vertexCapacity = ExpandedCapacity(slot.vertexCapacity,
                    slot.particleCount);
                slot.vertices = bufferFactory->CreateBuffer(
                    IGraphicsBuffer::Usage::VertexBuffer,
                    IGraphicsBuffer::AccessMode::Upload,
                    static_cast<uint64_t>(slot.vertexCapacity) * sizeof(ParticleGPUData));
                slot.mappedVertices = slot.vertices ? slot.vertices->Map() : nullptr;
                if (!slot.mappedVertices)
                    throw std::runtime_error("Could not map particle vertex buffer");
            }
            const uint64_t bytes = static_cast<uint64_t>(slot.particleCount) *
                sizeof(ParticleGPUData);
            std::memcpy(slot.mappedVertices, records.data(), static_cast<size_t>(bytes));
            slot.vertices->FlushMappedWrites(0, bytes);
        }
    }
    const ParticleFrame& frame = CurrentParticleFrame(renderer, serial);
    const uint32_t gpuBatchCount = static_cast<uint32_t>(frame.gpuEmitters.size());
    if ((!slot.particleCount || !slot.vertices) && !gpuBatchCount &&
        slot.fluidSurfaces.empty()) return;

    const uint32_t requiredConstants = slot.constantCursor +
        static_cast<uint32_t>(slot.batches.size() + slot.fluidSurfaces.size()) +
        gpuBatchCount;
    if (requiredConstants > slot.constantCapacity)
    {
        if (slot.constants)
            renderer.RetireSceneBuffer(std::move(slot.constants));
        slot.constantCapacity = ExpandedCapacity(slot.constantCapacity,
            requiredConstants);
        slot.constants = bufferFactory->CreateBuffer(
            IGraphicsBuffer::Usage::ConstantBuffer,
            IGraphicsBuffer::AccessMode::Upload,
            static_cast<uint64_t>(slot.constantCapacity) * 256u,
            nullptr, sizeof(ParticleCBData));
        slot.mappedConstants = slot.constants ? slot.constants->Map() : nullptr;
        if (!slot.mappedConstants)
            throw std::runtime_error("Could not map particle constant buffer");
    }
    const glm::mat4 cameraWorld = glm::inverse(view);
    // Soft particles read the main view's depth.
    const IGraphicsBuffer* sceneDepth = nullptr;
    if (std::any_of(slot.batches.begin(), slot.batches.end(),
            [](const auto& batch) { return batch.softness > 0.f; }))
        sceneDepth = Engine::Rendering::SceneRendererLighting::SceneDepthForPixelShaders(
            renderer, context);
    // Height fog (Particle.hlsl particleFog): this pass's camera position and
    // the lit view's packed fog, then the soft-particle depth reconstruction.
    // Each pass in a frame gets its own buffer, since structured buffers bind
    // without an offset.
    constexpr uint32_t FogEntries = 7u;
    if (slot.fogCursor >= slot.fogBuffers.size())
    {
        slot.fogBuffers.push_back(bufferFactory->CreateBuffer(
            IGraphicsBuffer::Usage::ShaderResource,
            IGraphicsBuffer::AccessMode::Upload,
            sizeof(glm::vec4) * FogEntries, nullptr, sizeof(glm::vec4)));
        if (!slot.fogBuffers.back())
            throw std::runtime_error("Could not create particle fog buffer");
    }
    IGraphicsBuffer* fogBuffer = slot.fogBuffers[slot.fogCursor++].get();
    {
        glm::vec4 fog[FogEntries] = { glm::vec4(glm::vec3(cameraWorld[3]), 0.f),
            renderer.m_viewAtmosphereFog[0], renderer.m_viewAtmosphereFog[1],
            renderer.m_viewAtmosphereFog[2], renderer.m_viewAtmosphereFog[3],
            // view depth = y / (depth - x); z: row pitch; w: depth bound.
            glm::vec4(renderer.m_sceneDepthReconstruct,
                float(Engine::Graphics::SceneDepthRowPitch(renderer.m_sceneDepthWidth)),
                sceneDepth ? 1.f : 0.f),
            glm::vec4(float(renderer.m_sceneDepthWidth), float(renderer.m_sceneDepthHeight), 0.f, 0.f) };
        void* mapped = fogBuffer->Map();
        if (!mapped) throw std::runtime_error("Could not map particle fog buffer");
        std::memcpy(mapped, fog, sizeof(fog));
        fogBuffer->FlushMappedWrites(0, sizeof(fog));
    }
    ParticleCBData constants{};
    constants.viewProjection = viewProjection;
    constants.cameraRight = glm::vec4(glm::normalize(glm::vec3(cameraWorld[0])), 0.f);
    constants.cameraUp = glm::vec4(glm::normalize(glm::vec3(cameraWorld[1])), 0.f);
    context->BeginGpuTiming(Engine::Graphics::GpuTimingStage::Transparent);
    const auto drawBatch = [&](const SceneRenderer::ParticleDrawSlot::Batch& batch)
    {
        const uint64_t offset = static_cast<uint64_t>(slot.constantCursor++) * 256u;
        constants.particleParams.x = batch.textured ? 1.f : 0.f;
        // Particle.hlsl: a sprite sheet's grid, columns * 256 + rows (0: the whole texture).
        constants.particleParams.z = batch.textured && batch.sheetColumns * batch.sheetRows > 1
            ? static_cast<float>(batch.sheetColumns * 256 + batch.sheetRows) : 0.f;
        constants.particleParams.w = batch.alphaBlend ? 1.f : 0.f;
        // Particle.hlsl SoftParticleFade: w lanes of the camera axes.
        constants.cameraRight.w = sceneDepth ? batch.softness : 0.f;
        constants.cameraUp.w = batch.nearFadeDistance;
        std::memcpy(static_cast<uint8_t*>(slot.mappedConstants) + offset,
            &constants, sizeof(constants));
        slot.constants->FlushMappedWrites(offset, sizeof(constants));
        context->SetPipeline(batch.alphaBlend ? renderer.m_particleAlphaPipeline.get()
            : renderer.m_particlePipeline.get());
        context->SetConstantBuffer(0, slot.constants.get(), offset);
        context->SetStructuredBuffer(7, fogBuffer);
        if (sceneDepth) context->SetStructuredBuffer(8, sceneDepth);
        if(batch.texture) Engine::Components::Texture::RequestGraphicsFootprint(batch.texture.get(),
            std::numeric_limits<float>::infinity()); // CPU/GPU particle size varies after preparation.
        context->SetTexture(0, batch.texture.get());
        context->SetVertexBuffer(0, slot.vertices.get(), sizeof(ParticleGPUData),
            static_cast<uint64_t>(batch.first) * sizeof(ParticleGPUData));
        context->DrawInstanced(6, batch.count);
    };
    // GPU-simulated and fluid draws are not soft.
    const auto drawFluid = [&](const SceneRenderer::ParticleDrawSlot::FluidSurfaceBatch& surface)
    {
        constants.cameraRight.w = 0.f;
        constants.cameraUp.w = 0.f;
        const uint64_t offset = static_cast<uint64_t>(slot.constantCursor++) * 256u;
        constants.particleParams = glm::vec4(0.f, surface.opacity,
            static_cast<float>(renderer.FrameElapsedTime()), 1.f);
        std::memcpy(static_cast<uint8_t*>(slot.mappedConstants) + offset,
            &constants, sizeof(constants));
        slot.constants->FlushMappedWrites(offset, sizeof(constants));
        context->SetPipeline(renderer.m_fluidSurfacePipeline.get());
        context->SetConstantBuffer(0, slot.constants.get(), offset);
        context->SetStructuredBuffer(6, surface.particles.get());
        context->SetStructuredBuffer(7, fogBuffer);
        context->DrawInstanced(6, 1);
    };
    const auto drawGpu = [&](const ParticleFrame::GpuEmitter& gpu)
    {
        constants.cameraRight.w = 0.f;
        constants.cameraUp.w = 0.f;
        const auto* emitter = gpu.emitter;
        if (!emitter->GetGpuDrawBuffer()) return;
        const auto& texture = gpu.texture;
        const uint64_t offset = static_cast<uint64_t>(slot.constantCursor++) * 256u;
        constants.particleParams.x = gpu.textured ? 1.f : 0.f;
        constants.particleParams.y = gpu.opacity;
        constants.particleParams.z = 0.f;
        const bool alpha = gpu.alphaBlend;
        constants.particleParams.w = alpha ? 1.f : 0.f;
        std::memcpy(static_cast<uint8_t*>(slot.mappedConstants) + offset,
            &constants, sizeof(constants));
        slot.constants->FlushMappedWrites(offset, sizeof(constants));
        context->SetPipeline(alpha ? renderer.m_particleGpuAlphaPipeline.get()
            : renderer.m_particleGpuPipeline.get());
        context->SetConstantBuffer(0, slot.constants.get(), offset);
        if(texture) Engine::Components::Texture::RequestGraphicsFootprint(texture.get(),std::numeric_limits<float>::infinity());
        context->SetTexture(0, texture.get());
        context->SetStructuredBuffer(6, emitter->GetGpuDrawBuffer());
        context->SetStructuredBuffer(7, fogBuffer);
        context->DrawInstanced(6, emitter->GetGpuDrawCapacity());
    };
    const size_t batchCount = slot.batches.size(), fluidCount = slot.fluidSurfaces.size();
    if (window)
    {
        for (const uint32_t item : windowItems)
        {
            if (item < batchCount) drawBatch(slot.batches[item]);
            else if (item < batchCount + fluidCount) drawFluid(slot.fluidSurfaces[item - batchCount]);
            else if (item - batchCount - fluidCount < frame.gpuEmitters.size())
                drawGpu(frame.gpuEmitters[item - batchCount - fluidCount]);
        }
    }
    else
    {
        for (const auto& batch : slot.batches) drawBatch(batch);
        for (const auto& surface : slot.fluidSurfaces) drawFluid(surface);
        for (const auto& gpu : frame.gpuEmitters) drawGpu(gpu);
    }
    context->EndGpuTiming(Engine::Graphics::GpuTimingStage::Transparent);
}

}
