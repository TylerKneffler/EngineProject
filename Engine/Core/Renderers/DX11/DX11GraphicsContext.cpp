#include "pch.h"
#include "Core/Renderers/DX11/DX11GraphicsContext.h"
#include "Core/Model/Settings/GraphicsQualitySettings.h"
#include "Core/Renderers/D3D.h"
#include <d3d11_2.h>
#include "Core/Renderers/DX11/DX11GraphicsBuffer.h"
#include "Core/Renderers/DX11/DX11PipelineStateBuilder.h"
#include "Core/Renderers/DX11/DX11GraphicsTexture.h"

namespace Engine::Renderers
{
D3D11FrameResourceState::D3D11FrameResourceState(ID3D11Device* device,
    ID3D11DeviceContext* context,std::shared_ptr<Engine::Graphics::NativeSubmissionProbe> probe)
    :native(probe ? std::move(probe):std::make_shared<Engine::Graphics::NativeSubmissionProbe>())
{
    textureDevice=device; textureContext=context;
    native->timings.supported=true;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext1> context1;
    D3D11_FEATURE_DATA_D3D11_OPTIONS options{};
    arenaSupported = device && context &&
        SUCCEEDED(context->QueryInterface(IID_PPV_ARGS(&context1))) &&
        SUCCEEDED(device->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS,
            &options, sizeof(options))) &&
        options.MapNoOverwriteOnDynamicConstantBuffer;
    if (arenaSupported)
    {
        D3D11_BUFFER_DESC descriptor{};
        descriptor.ByteWidth = ArenaSize;
        descriptor.Usage = D3D11_USAGE_DYNAMIC;
        descriptor.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        descriptor.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(device->CreateBuffer(&descriptor, nullptr, &constantArena)))
            arenaSupported = false;
    }

    D3D11_FEATURE_DATA_D3D11_OPTIONS1 options1{};
    depthRectangleClearSupported=device && context1 &&
        SUCCEEDED(device->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS1,&options1,sizeof(options1))) &&
        options1.ClearViewAlsoSupportsDepthOnlyFormats;

    if (device)
    {
        D3D11_SAMPLER_DESC descriptor{};
        // The graphics profile's texture filtering (1 = trilinear only).
        const int anisotropy = std::clamp(Engine::Model::SharedGraphicsProfile().anisotropy.load(), 1, 16);
        descriptor.Filter = anisotropy > 1 ? D3D11_FILTER_ANISOTROPIC : D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        descriptor.MaxAnisotropy = static_cast<UINT>(anisotropy);
        descriptor.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
        descriptor.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
        descriptor.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        descriptor.MaxLOD = D3D11_FLOAT32_MAX;
        device->CreateSamplerState(&descriptor, &materialSampler);
    }
}

void D3D11FrameResourceState::PrepareFrame()
{
    while(!textureBatches.empty() && textureContext &&
        textureContext->GetData(textureBatches.front().fence.Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH)==S_OK)
        textureBatches.pop_front();
    arenaCursor = 0;
    ++arenaGeneration;
    firstArenaWrite = true;
    arenaWrites = 0;
    discardMaps = 0;
    computeArenaWrites=computeDiscardMaps=0;
}
void D3D11FrameResourceState::RetainTexture(const Engine::Graphics::IGraphicsTexture* texture)
{
    if(!texture) return;
    std::lock_guard lock(textureMutex);
    if(textureSeen.insert(texture).second)
        if(auto owner=texture->weak_from_this().lock()) textureOwners.push_back(std::move(owner));
}
void D3D11FrameResourceState::FinalizeTextures()
{
    std::lock_guard lock(textureMutex);
    if(textureOwners.empty() || !textureDevice || !textureContext) return;
    D3D11_QUERY_DESC desc{D3D11_QUERY_EVENT,0};
    Microsoft::WRL::ComPtr<ID3D11Query> fence;
    if(FAILED(textureDevice->CreateQuery(&desc,&fence))) return; // retain conservatively
    textureContext->End(fence.Get());
    textureBatches.push_back({std::move(fence),std::move(textureOwners)});
    textureOwners.clear();textureSeen.clear();
}

D3D11GpuTimingState::D3D11GpuTimingState(ID3D11Device* timingDevice,
    ID3D11DeviceContext* timingContext)
    : device(timingDevice), context(timingContext)
{
}

void D3D11GpuTimingState::PrepareFrame()
{
    if (!device || !context)
        return;
    const auto resolveBegin = std::chrono::steady_clock::now();
    frameIndex = (frameIndex + 1u) % BufferedFrames;
    Frame& frame = frames[frameIndex];
    if (frame.pending && frame.disjoint)
    {
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint{};
        if (context->GetData(frame.disjoint.Get(), &disjoint,
                sizeof(disjoint), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK)
        {
            telemetry.cpuGpuQueryResolveMilliseconds =
                std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - resolveBegin).count();
            return;
        }
        std::array<double, static_cast<size_t>(
            Engine::Graphics::GpuTimingStage::Count)> completed{};
        decltype(telemetry.gpuWorkload) workload{};
        bool available = !disjoint.Disjoint && disjoint.Frequency != 0;
        for (uint32_t index = 0; available && index < frame.regionCount; ++index)
        {
            UINT64 begin = 0, end = 0;
            Region& region = frame.regions[index];
            available = context->GetData(region.begin.Get(), &begin,
                sizeof(begin), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK &&
                context->GetData(region.end.Get(), &end,
                sizeof(end), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK;
            if (available && frame.workload)
            {
                D3D11_QUERY_DATA_PIPELINE_STATISTICS statistics{};
                available = context->GetData(region.statistics.Get(), &statistics,
                    sizeof(statistics), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK;
                if (available)
                {
                    auto& counts = workload[static_cast<size_t>(region.stage)];
                    counts.vertices += statistics.VSInvocations;
                    counts.primitives += statistics.IAPrimitives;
                    counts.fragments += statistics.PSInvocations;
                    counts.clipInvocations += statistics.CInvocations;
                    counts.clipPrimitives += statistics.CPrimitives;
                }
            }
            if (available && end >= begin)
                completed[static_cast<size_t>(region.stage)] +=
                    static_cast<double>(end - begin) * 1000.0 /
                    static_cast<double>(disjoint.Frequency);
        }
        if (available)
        {
            telemetry.gpuMilliseconds = completed;
            telemetry.gpuWorkload = workload;
            telemetry.gpuWorkloadValid = frame.workload && !frame.overflow;
            ++telemetry.gpuSampleId;
            telemetry.gpuRegionCount = frame.regionCount;
            telemetry.gpuTimingsValid = !frame.overflow;
            frame.pending = false;
        }
        else if (disjoint.Disjoint)
            frame.pending = false;
    }
    telemetry.cpuGpuQueryResolveMilliseconds =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - resolveBegin).count();

    if (frame.pending)
        return;
    if (!frame.disjoint)
    {
        D3D11_QUERY_DESC descriptor{};
        descriptor.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
        if (FAILED(device->CreateQuery(&descriptor, &frame.disjoint)))
            return;
    }
    frame.regionCount = 0;
    frame.overflow = false;
    frame.workload = collectWorkload = Engine::Graphics::GpuWorkloadCountersEnabled();
    activeRegion = UINT32_MAX;
    recording = true;
    cpuSubmissionStart = std::chrono::steady_clock::now();
    const auto beginQuery = std::chrono::steady_clock::now();
    context->Begin(frame.disjoint.Get());
    telemetry.cpuGpuQueryBeginMilliseconds =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - beginQuery).count();
}

void D3D11GpuTimingState::FinalizeFrame()
{
    if (!recording || !context)
        return;
    if (activeRegion != UINT32_MAX)
        End(frames[frameIndex].regions[activeRegion].stage);
    context->End(frames[frameIndex].disjoint.Get());
    frames[frameIndex].pending = true;
    telemetry.cpuSubmissionMilliseconds =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - cpuSubmissionStart).count();
    recording = false;
}

void D3D11GpuTimingState::Begin(Engine::Graphics::GpuTimingStage stage)
{
    if (!recording || !device || !context || activeRegion != UINT32_MAX)
        return;
    Frame& frame = frames[frameIndex];
    if (frame.regionCount >= MaximumRegions) { frame.overflow = true; return; }
    if (frame.regionCount == frame.regions.size())
    {
        D3D11_QUERY_DESC descriptor{};
        descriptor.Query = D3D11_QUERY_TIMESTAMP;
        Region region{};
        if (FAILED(device->CreateQuery(&descriptor, &region.begin)) ||
            FAILED(device->CreateQuery(&descriptor, &region.end)))
            return;
        frame.regions.push_back(std::move(region));
    }
    Region& region = frame.regions[frame.regionCount];
    // Created on first use: counters can be switched on at run time.
    if (collectWorkload && !region.statistics)
    {
        D3D11_QUERY_DESC descriptor{};
        descriptor.Query = D3D11_QUERY_PIPELINE_STATISTICS;
        if (FAILED(device->CreateQuery(&descriptor, &region.statistics)))
            frame.workload = collectWorkload = false;
    }
    region.stage = stage;
    activeRegion = frame.regionCount++;
    context->End(region.begin.Get());
    if (collectWorkload) context->Begin(region.statistics.Get());
}

void D3D11GpuTimingState::End(Engine::Graphics::GpuTimingStage stage)
{
    if (!recording || !context || activeRegion == UINT32_MAX)
        return;
    Region& region = frames[frameIndex].regions[activeRegion];
    if (region.stage != stage)
        return;
    if (collectWorkload) context->End(region.statistics.Get());
    context->End(region.end.Get());
    activeRegion = UINT32_MAX;
}

D3D11GraphicsContextFactory::D3D11GraphicsContextFactory(
    ID3D11Device* device, ID3D11DeviceContext* context,std::shared_ptr<Engine::Graphics::NativeSubmissionProbe> probe)
    : m_device(device), m_context(context),
      m_occlusionState(std::make_shared<D3D11OcclusionQueryState>()),
      m_frameResources(std::make_shared<D3D11FrameResourceState>(device, context,std::move(probe))),
      m_gpuTimings(std::make_shared<D3D11GpuTimingState>(device, context))
{
    if(const char* value=std::getenv("ENGINE_NATIVE_CALL_TIMINGS"))
        m_frameResources->native->timings.enabled=std::string(value)!="0";
    if(const char* value=std::getenv("ENGINE_DX11_COMPUTE_ARENA"))
        m_frameResources->computeArenaEnabled=std::string(value)!="0";
}

D3D11GraphicsContext::D3D11GraphicsContext(ID3D11Device* device,
    ID3D11DeviceContext* context,
    std::shared_ptr<D3D11OcclusionQueryState> occlusionState,
    std::shared_ptr<D3D11FrameResourceState> frameResources,
    std::shared_ptr<D3D11GpuTimingState> gpuTimings)
    : m_device(device), m_context(context),
      m_occlusionState(std::move(occlusionState)),
      m_frameResources(std::move(frameResources)),
      m_gpuTimings(std::move(gpuTimings))
{
    if (m_context)
    {
        m_context->QueryInterface(IID_PPV_ARGS(&m_context1));
        UINT count=1; D3D11_VIEWPORT viewport{};
        m_context->RSGetViewports(&count,&viewport);
        if(count) SetViewport({viewport.TopLeftX,viewport.TopLeftY,viewport.Width,viewport.Height,viewport.MinDepth,viewport.MaxDepth});
    }
}

void D3D11GraphicsContext::BeginGpuTiming(
    Engine::Graphics::GpuTimingStage stage)
{
    if (m_gpuTimings) m_gpuTimings->Begin(stage);
}

void D3D11GraphicsContext::EndGpuTiming(
    Engine::Graphics::GpuTimingStage stage)
{
    if (m_gpuTimings) m_gpuTimings->End(stage);
}

namespace
{
uint64_t OcclusionKey(uint64_t viewId, uint64_t objectId)
{
    objectId ^= viewId + 0x9e3779b97f4a7c15ull +
        (objectId << 6u) + (objectId >> 2u);
    return objectId;
}
}

bool D3D11GraphicsContext::BeginOcclusionFrame(uint64_t viewId,
    uint64_t sceneSignature)
{
    m_occlusionViewId = viewId;
    m_occlusionSceneSignature = sceneSignature;
    m_activeOcclusionQuery = nullptr;
    if (!m_context || !m_occlusionState)
        return false;

    ++m_occlusionState->frameIndex;
    const auto previous = m_occlusionState->viewSignatures.find(viewId);
    const bool invalidated = previous == m_occlusionState->viewSignatures.end() ||
        previous->second != sceneSignature;
    m_occlusionState->viewSignatures[viewId] = sceneSignature;

    for (auto iterator = m_occlusionState->entries.begin();
        iterator != m_occlusionState->entries.end();)
    {
        D3D11OcclusionQueryState::Entry& entry = iterator->second;
        if (entry.viewId == viewId && entry.pending && entry.query)
        {
            UINT64 visibleSamples = 0;
            const HRESULT status = m_context->GetData(entry.query.Get(),
                &visibleSamples, sizeof(visibleSamples),
                D3D11_ASYNC_GETDATA_DONOTFLUSH);
            if (status == S_OK)
            {
                entry.pending = false;
                if (!invalidated && entry.issueSignature == sceneSignature)
                    entry.occluded = visibleSamples == 0;
            }
        }
        if (entry.viewId == viewId && invalidated)
            entry.occluded = false;

        const bool stale = !entry.pending &&
            m_occlusionState->frameIndex > entry.lastTouchedFrame + 600u;
        if (stale)
            iterator = m_occlusionState->entries.erase(iterator);
        else
            ++iterator;
    }
    return !invalidated;
}

bool D3D11GraphicsContext::IsOccluded(uint64_t objectId)
{
    if (!m_occlusionState || !m_occlusionViewId || !objectId)
        return false;
    const auto found = m_occlusionState->entries.find(
        OcclusionKey(m_occlusionViewId, objectId));
    if (found == m_occlusionState->entries.end() ||
        found->second.viewId != m_occlusionViewId)
        return false;
    auto& entry = found->second;
    entry.lastTouchedFrame = m_occlusionState->frameIndex;
    // Hidden objects are periodically rendered again so animated occluders or
    // topology changes cannot leave an object suppressed indefinitely.
    constexpr uint64_t reprobeInterval = 8u;
    if (entry.occluded && m_occlusionState->frameIndex <
        entry.lastProbeFrame + reprobeInterval)
        return true;
    entry.occluded = false;
    return false;
}

void D3D11GraphicsContext::BeginOcclusionQuery(uint64_t objectId)
{
    m_activeOcclusionQuery = nullptr;
    if (!m_device || !m_context || !m_occlusionState ||
        !m_occlusionViewId || !objectId)
        return;

    const uint64_t key = OcclusionKey(m_occlusionViewId, objectId);
    auto [iterator, inserted] = m_occlusionState->entries.try_emplace(key);
    auto& entry = iterator->second;
    if (!inserted && entry.viewId != m_occlusionViewId)
        entry = {};
    entry.viewId = m_occlusionViewId;
    entry.lastTouchedFrame = m_occlusionState->frameIndex;
    if (entry.pending)
        return;
    if (!entry.query)
    {
        D3D11_QUERY_DESC descriptor{};
        descriptor.Query = D3D11_QUERY_OCCLUSION;
        if (FAILED(m_device->CreateQuery(&descriptor, &entry.query)))
            return;
    }
    m_context->Begin(entry.query.Get());
    entry.lastProbeFrame = m_occlusionState->frameIndex;
    m_activeOcclusionQuery = &entry;
}

void D3D11GraphicsContext::EndOcclusionQuery()
{
    if (!m_context || !m_activeOcclusionQuery ||
        !m_activeOcclusionQuery->query)
        return;
    m_context->End(m_activeOcclusionQuery->query.Get());
    m_activeOcclusionQuery->pending = true;
    m_activeOcclusionQuery->issueSignature = m_occlusionSceneSignature;
    m_activeOcclusionQuery = nullptr;
}

void D3D11GraphicsContext::SetPipeline(const Engine::Graphics::IPipelineState* state)
{
    if (!m_context || !state) return;
    if (state == m_boundPipeline)
        return;
    const auto* pipeline = dynamic_cast<const D3D11PipelineState*>(state);
    if (!pipeline) return;

    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->VSSetShader(pipeline->vertexShader.Get(), nullptr, 0); });
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->PSSetShader(pipeline->pixelShader.Get(), nullptr, 0); });
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->IASetInputLayout(pipeline->inputLayout.Get()); });
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->IASetPrimitiveTopology(pipeline->topology); });
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->RSSetState(pipeline->rasterizerState.Get()); });
    const float blendFactor[4]{};
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->OMSetBlendState(pipeline->blendState.Get(), blendFactor, UINT_MAX); });
    m_depthStencilState = pipeline->depthStencilState;
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->OMSetDepthStencilState(m_depthStencilState.Get(), m_stencilReference); });
    m_boundPipeline = state;
}

void D3D11GraphicsContext::SetStencilReference(uint32_t reference)
{
    m_stencilReference = reference;
    if (m_context)
        Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->OMSetDepthStencilState(m_depthStencilState.Get(), reference); });
}

void D3D11GraphicsContext::PrepareConstantBuffer(
    const Engine::Graphics::IGraphicsBuffer* buffer, uint64_t bytes)
{
    m_preparedConstants = nullptr;
    m_preparedConstantBytes = 0;
    const auto* source = dynamic_cast<const D3D11GraphicsBuffer*>(buffer);
    if (!m_context1 || !m_frameResources || !m_frameResources->arenaSupported ||
        !m_frameResources->constantArena || !source || !source->GetShadowData() ||
        !bytes || bytes > source->GetSize() ||
        bytes > D3D11FrameResourceState::ArenaSize ||
        bytes % D3D11FrameResourceState::ConstantSize) return;
    auto& resources = *m_frameResources;
    if (resources.arenaCursor + bytes > D3D11FrameResourceState::ArenaSize)
    { resources.arenaCursor = 0; resources.firstArenaWrite = true; }
    const auto mapType = resources.firstArenaWrite ? D3D11_MAP_WRITE_DISCARD :
        D3D11_MAP_WRITE_NO_OVERWRITE;
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Map,[&] { return m_context->Map(resources.constantArena.Get(), 0, mapType, 0, &mapped); }))) return;
    std::memcpy(static_cast<uint8_t*>(mapped.pData) + resources.arenaCursor,
        source->GetShadowData(), static_cast<size_t>(bytes));
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Unmap,[&] { return m_context->Unmap(resources.constantArena.Get(), 0); });
    if(mapType == D3D11_MAP_WRITE_DISCARD) ++resources.arenaGeneration;
    m_preparedConstantGeneration = resources.arenaGeneration;
    m_preparedConstants = buffer;
    m_preparedConstantStart = resources.arenaCursor;
    m_preparedConstantBytes = static_cast<uint32_t>(bytes);
    resources.arenaCursor += m_preparedConstantBytes;
    resources.firstArenaWrite = false;
    ++resources.arenaWrites;
    if (mapType == D3D11_MAP_WRITE_DISCARD) ++resources.discardMaps;
}

void D3D11GraphicsContext::SetConstantBuffer(uint32_t slot, const Engine::Graphics::IGraphicsBuffer* buffer, uint64_t offset)
{
    if (!m_device || !m_context || !buffer || !m_frameResources ||
        slot >= D3D11FrameResourceState::ConstantSlots) return;
    const auto* source = dynamic_cast<const D3D11GraphicsBuffer*>(buffer);
    if (!source || !source->GetShadowData() || offset >= source->GetSize()) return;

    if (buffer == m_preparedConstants && m_preparedConstantGeneration == m_frameResources->arenaGeneration && offset % D3D11FrameResourceState::ConstantSize == 0 &&
        offset + D3D11FrameResourceState::ConstantSize <= m_preparedConstantBytes)
    {
        ID3D11Buffer* native = m_frameResources->constantArena.Get();
        const UINT first = (m_preparedConstantStart + static_cast<uint32_t>(offset)) / 16u;
        const UINT count = D3D11FrameResourceState::ConstantSize / 16u;
        Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { m_context1->VSSetConstantBuffers1(slot, 1, &native, &first, &count); });
        Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { m_context1->PSSetConstantBuffers1(slot, 1, &native, &first, &count); });
        return;
    }
    // A later discard renames the arena. Do not reuse a previous pass snapshot.
    m_preparedConstants = nullptr;
    const size_t available = static_cast<size_t>(source->GetSize() - offset);
    const size_t copySize = std::min<size_t>(
        D3D11FrameResourceState::ConstantSize, available);
    if (m_frameResources->arenaSupported &&
        m_frameResources->constantArena && m_context1)
    {
        if (m_frameResources->arenaCursor +
            D3D11FrameResourceState::ConstantSize >
            D3D11FrameResourceState::ArenaSize)
        {
            m_frameResources->arenaCursor = 0;
            m_frameResources->firstArenaWrite = true;
        }
        D3D11_MAPPED_SUBRESOURCE mapped{};
        const D3D11_MAP mapType = m_frameResources->firstArenaWrite
            ? D3D11_MAP_WRITE_DISCARD : D3D11_MAP_WRITE_NO_OVERWRITE;
        if (SUCCEEDED(Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Map,[&] { return m_context->Map(m_frameResources->constantArena.Get(), 0,
            mapType, 0, &mapped); })))
        {
            auto* destination = static_cast<uint8_t*>(mapped.pData) +
                m_frameResources->arenaCursor;
            std::memset(destination, 0, D3D11FrameResourceState::ConstantSize);
            std::memcpy(destination, source->GetShadowData() + offset, copySize);
            Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Unmap,[&] { return m_context->Unmap(m_frameResources->constantArena.Get(), 0); });

            ID3D11Buffer* native = m_frameResources->constantArena.Get();
            const UINT firstConstant = m_frameResources->arenaCursor / 16u;
            const UINT constantCount = D3D11FrameResourceState::ConstantSize / 16u;
            Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { m_context1->VSSetConstantBuffers1(slot, 1, &native,
                &firstConstant, &constantCount); });
            Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { m_context1->PSSetConstantBuffers1(slot, 1, &native,
                &firstConstant, &constantCount); });
            m_frameResources->arenaCursor +=
                D3D11FrameResourceState::ConstantSize;
            ++m_frameResources->arenaWrites;
            if (mapType == D3D11_MAP_WRITE_DISCARD)
            { ++m_frameResources->discardMaps; ++m_frameResources->arenaGeneration; }
            m_frameResources->firstArenaWrite = false;
            return;
        }
    }

    auto& fallback = m_frameResources->fallbackConstantBuffers[slot];
    if (!fallback)
    {
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = D3D11FrameResourceState::ConstantSize;
        desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        ThrowIfFailed(Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::ResourceCreate,[&] { return m_device->CreateBuffer(&desc, nullptr, &fallback); }));
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    ThrowIfFailed(Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Map,[&] { return m_context->Map(fallback.Get(), 0,
        D3D11_MAP_WRITE_DISCARD, 0, &mapped); }));
    ++m_frameResources->discardMaps;
    std::memset(mapped.pData, 0, D3D11FrameResourceState::ConstantSize);
    std::memcpy(mapped.pData, source->GetShadowData() + offset,
        copySize);
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Unmap,[&] { return m_context->Unmap(fallback.Get(), 0); });

    ID3D11Buffer* native = fallback.Get();
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->VSSetConstantBuffers(slot, 1, &native); });
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->PSSetConstantBuffers(slot, 1, &native); });
}

void D3D11GraphicsContext::SetStructuredBuffer(uint32_t slot, const Engine::Graphics::IGraphicsBuffer* buffer)
{
    if (!m_context || slot >= D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT) return;
    const auto* structured = dynamic_cast<const D3D11GraphicsBuffer*>(buffer);
    ID3D11ShaderResourceView* view = structured ? structured->GetShaderResourceView() : nullptr;
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->VSSetShaderResources(slot, 1, &view); });
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->PSSetShaderResources(slot, 1, &view); });
}

bool D3D11GraphicsContext::SetComputePipeline(
    const Engine::Graphics::IPipelineState* pipeline)
{
    const auto* compute = dynamic_cast<const D3D11ComputePipeline*>(pipeline);
    if (!m_context || !compute) return false;
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->CSSetShader(compute->GetShader(), nullptr, 0); });
    return true;
}

void D3D11GraphicsContext::SetComputeConstants(const void* data, uint32_t size)
{
    if (!m_device || !m_context || !data || !size || size > 256) return;
    if(m_frameResources && m_frameResources->computeArenaEnabled && m_frameResources->arenaSupported &&
        m_frameResources->constantArena && m_context1)
    {
        auto& resources=*m_frameResources;
        if(resources.arenaCursor+256>resources.ArenaSize) { resources.arenaCursor=0; resources.firstArenaWrite=true; }
        const auto mapType=resources.firstArenaWrite ? D3D11_MAP_WRITE_DISCARD:D3D11_MAP_WRITE_NO_OVERWRITE;
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if(SUCCEEDED(Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Map,[&] {
            return m_context->Map(resources.constantArena.Get(),0,mapType,0,&mapped);
        })))
        {
            auto* destination=static_cast<uint8_t*>(mapped.pData)+resources.arenaCursor;
            std::memset(destination,0,256); std::memcpy(destination,data,size);
            Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Unmap,[&] { m_context->Unmap(resources.constantArena.Get(),0); });
            ID3D11Buffer* native=resources.constantArena.Get();
            const UINT first=resources.arenaCursor/16,count=16;
            Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { m_context1->CSSetConstantBuffers1(0,1,&native,&first,&count); });
            if(mapType==D3D11_MAP_WRITE_DISCARD)
            {
                ++resources.discardMaps; ++resources.arenaGeneration;
                // Discard renames the whole arena, including prior graphics snapshots.
                m_preparedConstants=nullptr; m_preparedConstantBytes=0;
            }
            resources.firstArenaWrite=false; resources.arenaCursor+=256;
            ++resources.arenaWrites; ++resources.computeArenaWrites; return;
        }
    }
    if (!m_computeConstants)
    {
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = 256;
        desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        ThrowIfFailed(Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::ResourceCreate,[&] { return m_device->CreateBuffer(&desc, nullptr, &m_computeConstants); }));
    }
    D3D11_MAPPED_SUBRESOURCE mapped{};
    ThrowIfFailed(Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Map,[&] { return m_context->Map(m_computeConstants.Get(), 0,
        D3D11_MAP_WRITE_DISCARD, 0, &mapped); }));
    if(m_frameResources) ++m_frameResources->computeDiscardMaps;
    std::memset(mapped.pData, 0, 256);
    std::memcpy(mapped.pData, data, size);
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Unmap,[&] { return m_context->Unmap(m_computeConstants.Get(), 0); });
    ID3D11Buffer* native = m_computeConstants.Get();
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->CSSetConstantBuffers(0, 1, &native); });
}

void D3D11GraphicsContext::SetComputeReadBuffer(
    const Engine::Graphics::IGraphicsBuffer* buffer, uint32_t slot)
{
    if (!m_context) return;
    const auto* native = dynamic_cast<const D3D11GraphicsBuffer*>(buffer);
    ID3D11ShaderResourceView* view = native ? native->GetShaderResourceView() : nullptr;
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->CSSetShaderResources(slot, 1, &view); });
}

void D3D11GraphicsContext::SetComputeWriteBuffer(
    const Engine::Graphics::IGraphicsBuffer* buffer)
{
    if (!m_context) return;
    const auto* native = dynamic_cast<const D3D11GraphicsBuffer*>(buffer);
    ID3D11UnorderedAccessView* view = native ? native->GetUnorderedAccessView() : nullptr;
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->CSSetUnorderedAccessViews(0, 1, &view, nullptr); });
}

void D3D11GraphicsContext::DispatchCompute(uint32_t x, uint32_t y, uint32_t z)
{
    if (m_context && x && y && z) Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Dispatch,[&] { return m_context->Dispatch(x, y, z); });
}

void D3D11GraphicsContextFactory::SetSceneTargets(ID3D11ShaderResourceView* depth, bool colorShared)
{
    m_sceneDepth->colorShared = colorShared;
    m_sceneDepth->depth = depth;
    m_sceneDepth->copyShader.Reset();
    if (!depth || !m_device) return;
    D3D11_SHADER_RESOURCE_VIEW_DESC view{};
    depth->GetDesc(&view);
    const bool multisampled = view.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2DMS;
    auto& shader = multisampled ? m_sceneDepth->copyMulti : m_sceneDepth->copySingle;
    if (!shader)
    {
        // MSAA depth: sample 0 stands in for the pixel, which is what
        // screen-space effects reading this copy expect.
        const std::string source = std::string(multisampled
            ? "Texture2DMS<float> sceneDepth : register(t0);\n"
              "#define LOAD_DEPTH(p) sceneDepth.Load(p, 0)\n"
            : "Texture2D<float> sceneDepth : register(t0);\n"
              "#define LOAD_DEPTH(p) sceneDepth.Load(int3(p, 0))\n") +
            "RWStructuredBuffer<float> depthOutput : register(u0);\n"
            "cbuffer CopyConstants : register(b0) { uint4 extent; };\n"
            "[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID)\n"
            "{\n"
            "    if (id.x >= extent.x || id.y >= extent.y) return;\n"
            "    depthOutput[id.y * extent.z + id.x] = LOAD_DEPTH(int2(id.xy));\n"
            "}\n";
        Microsoft::WRL::ComPtr<ID3DBlob> blob, errors;
        if (SUCCEEDED(D3DCompile(source.data(), source.size(), "SceneDepthCopy", nullptr, nullptr,
                "main", "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &blob, &errors)))
            m_device->CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(),
                nullptr, &shader);
    }
    m_sceneDepth->copyShader = shader;
}

void D3D11GraphicsContext::CopySceneDepth(Engine::Graphics::IGraphicsBuffer* destination,
    uint32_t width, uint32_t height)
{
    const auto* native = dynamic_cast<const D3D11GraphicsBuffer*>(destination);
    if (!m_context || !SupportsSceneDepthCopy() || !native || !native->GetUnorderedAccessView() ||
        !width || !height)
        return;
    Microsoft::WRL::ComPtr<ID3D11Resource> resource;
    m_sceneDepth->depth->GetResource(&resource);
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    if (FAILED(resource.As(&texture))) return;
    D3D11_TEXTURE2D_DESC desc{};
    texture->GetDesc(&desc);
    width = std::min(width, desc.Width);
    height = std::min(height, desc.Height);
    const uint32_t pitch = Engine::Graphics::SceneDepthRowPitch(width);
    if (destination->GetSize() < uint64_t(pitch) * height * 4u) return;
    // The depth cannot be read while bound for output: detach it, keeping
    // the color targets, and restore both afterwards.
    ID3D11RenderTargetView* targets[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
    ID3D11DepthStencilView* depthTarget = nullptr;
    m_context->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, targets, &depthTarget);
    UINT targetCount = 0;
    while (targetCount < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT && targets[targetCount]) ++targetCount;
    m_context->OMSetRenderTargets(targetCount, targets, nullptr);
    const uint32_t extent[4] = { width, height, pitch, 0 };
    SetComputeConstants(extent, sizeof(extent));
    m_context->CSSetShader(m_sceneDepth->copyShader.Get(), nullptr, 0);
    ID3D11ShaderResourceView* view = m_sceneDepth->depth.Get();
    m_context->CSSetShaderResources(0, 1, &view);
    ID3D11UnorderedAccessView* output = native->GetUnorderedAccessView();
    m_context->CSSetUnorderedAccessViews(0, 1, &output, nullptr);
    m_context->Dispatch((width + 7u) / 8u, (height + 7u) / 8u, 1);
    ID3D11ShaderResourceView* nullView = nullptr;
    ID3D11UnorderedAccessView* nullOutput = nullptr;
    m_context->CSSetShaderResources(0, 1, &nullView);
    m_context->CSSetUnorderedAccessViews(0, 1, &nullOutput, nullptr);
    m_context->CSSetShader(nullptr, nullptr, 0);
    m_context->OMSetRenderTargets(targetCount, targets, depthTarget);
    for (UINT index = 0; index < targetCount; ++index) targets[index]->Release();
    if (depthTarget) depthTarget->Release();
}

void D3D11GraphicsContext::CopySceneColor(Engine::Graphics::IGraphicsBuffer* destination,
    uint32_t width, uint32_t height)
{
    const auto* native = dynamic_cast<const D3D11GraphicsBuffer*>(destination);
    if (!m_context || !m_device || !m_sceneDepth || !native || !native->GetUnorderedAccessView() ||
        !width || !height)
        return;
    ID3D11RenderTargetView* targets[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
    ID3D11DepthStencilView* depthTarget = nullptr;
    m_context->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, targets, &depthTarget);
    UINT targetCount = 0;
    while (targetCount < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT && targets[targetCount]) ++targetCount;
    const auto release = [&] {
        for (UINT index = 0; index < targetCount; ++index) targets[index]->Release();
        if (depthTarget) depthTarget->Release();
    };
    Microsoft::WRL::ComPtr<ID3D11Resource> resource;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    D3D11_TEXTURE2D_DESC desc{};
    if (targetCount) targets[0]->GetResource(&resource);
    if (!resource || FAILED(resource.As(&texture)))
    { release(); return; }
    texture->GetDesc(&desc);
    if ((desc.Format != DXGI_FORMAT_R16G16B16A16_FLOAT && desc.Format != DXGI_FORMAT_R32G32B32A32_FLOAT) || !(desc.BindFlags & D3D11_BIND_SHADER_RESOURCE))
    { release(); return; }
    width = std::min(width, desc.Width);
    height = std::min(height, desc.Height);
    const uint32_t pitch = Engine::Graphics::SceneColorRowPitch(width);
    if (destination->GetSize() < uint64_t(pitch) * height * 8u)
    { release(); return; }
    auto& state = *m_sceneDepth;
    const bool multisampled = desc.SampleDesc.Count > 1u;
    if (state.colorSource.Get() != resource.Get())
    {
        state.colorView.Reset();
        state.colorSource = resource;
        D3D11_SHADER_RESOURCE_VIEW_DESC view{};
        view.Format = desc.Format;
        view.ViewDimension = multisampled ? D3D11_SRV_DIMENSION_TEXTURE2DMS : D3D11_SRV_DIMENSION_TEXTURE2D;
        view.Texture2D.MipLevels = 1;
        m_device->CreateShaderResourceView(resource.Get(), &view, &state.colorView);
    }
    auto& shader = multisampled ? state.colorCopyMulti : state.colorCopySingle;
    if (!shader)
    {
        const std::string source = std::string(multisampled
            ? "Texture2DMS<float4> sceneColor : register(t0);\n"
              "float4 Average(int2 p)\n"
              "{\n"
              "    uint width, height, samples;\n"
              "    sceneColor.GetDimensions(width, height, samples);\n"
              "    float4 sum = 0.0;\n"
              "    for (uint index = 0u; index < samples; ++index) sum += sceneColor.Load(p, index);\n"
              "    return sum / samples;\n"
              "}\n"
              "#define LOAD_COLOR(p) Average(p)\n"
            : "Texture2D<float4> sceneColor : register(t0);\n"
              "#define LOAD_COLOR(p) sceneColor.Load(int3(p, 0))\n") +
            "RWStructuredBuffer<uint> colorOutput : register(u0);\n"
            "cbuffer CopyConstants : register(b0) { uint4 extent; };\n"
            "[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID)\n"
            "{\n"
            "    if (id.x >= extent.x || id.y >= extent.y) return;\n"
            "    const float4 c = LOAD_COLOR(int2(id.xy));\n"
            "    const uint index = (id.y * extent.z + id.x) * 2u;\n"
            "    colorOutput[index] = f32tof16(c.r) | (f32tof16(c.g) << 16);\n"
            "    colorOutput[index + 1u] = f32tof16(c.b) | (f32tof16(c.a) << 16);\n"
            "}\n";
        Microsoft::WRL::ComPtr<ID3DBlob> blob, errors;
        if (SUCCEEDED(D3DCompile(source.data(), source.size(), "SceneColorCopy", nullptr, nullptr,
                "main", "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &blob, &errors)))
            m_device->CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(),
                nullptr, &shader);
    }
    if (!shader || !state.colorView)
    { release(); return; }
    // The colour cannot be read while bound for output: detach the targets
    // (keeping the depth) and restore them afterwards.
    m_context->OMSetRenderTargets(0, nullptr, depthTarget);
    const uint32_t extent[4] = { width, height, pitch, 0 };
    SetComputeConstants(extent, sizeof(extent));
    m_context->CSSetShader(shader.Get(), nullptr, 0);
    ID3D11ShaderResourceView* view = state.colorView.Get();
    m_context->CSSetShaderResources(0, 1, &view);
    ID3D11UnorderedAccessView* output = native->GetUnorderedAccessView();
    m_context->CSSetUnorderedAccessViews(0, 1, &output, nullptr);
    m_context->Dispatch((width + 7u) / 8u, (height + 7u) / 8u, 1);
    ID3D11ShaderResourceView* nullView = nullptr;
    ID3D11UnorderedAccessView* nullOutput = nullptr;
    m_context->CSSetShaderResources(0, 1, &nullView);
    m_context->CSSetUnorderedAccessViews(0, 1, &nullOutput, nullptr);
    m_context->CSSetShader(nullptr, nullptr, 0);
    m_context->OMSetRenderTargets(targetCount, targets, depthTarget);
    release();
}

void D3D11GraphicsContext::StorageBarrier(const Engine::Graphics::IGraphicsBuffer*)
{
    if (!m_context) return;
    ID3D11UnorderedAccessView* emptyUav = nullptr;
    ID3D11ShaderResourceView* emptySrv = nullptr;
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->CSSetUnorderedAccessViews(0, 1, &emptyUav, nullptr); });
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->CSSetShaderResources(0, 1, &emptySrv); });
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->CSSetShader(nullptr, nullptr, 0); });
}

bool D3D11GraphicsContext::DrawInstancesIndirect(const Engine::Graphics::IGraphicsBuffer* buffer,
    uint64_t offset, bool indexed)
{
    const auto* native = dynamic_cast<const D3D11GraphicsBuffer*>(buffer);
    if (!m_context || !native || offset + (indexed ? 20u : 16u) > buffer->GetSize()) return false;
    if(!m_frameResources) m_frameResources=std::make_shared<D3D11FrameResourceState>(m_device,m_context);
    auto& m_indirectArguments=m_frameResources->indirectArguments;
    auto& m_indirectArgumentsUav=m_frameResources->indirectArgumentsUav;
    auto& m_copyIndirectShader=m_frameResources->copyIndirectShader;
    if(!m_indirectArguments)
    {
        D3D11_BUFFER_DESC descriptor{}; descriptor.ByteWidth=20;
        descriptor.Usage=D3D11_USAGE_DEFAULT;
        descriptor.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
        descriptor.MiscFlags=D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS | D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
        if(FAILED(Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::ResourceCreate,[&] { return m_device->CreateBuffer(&descriptor,nullptr,&m_indirectArguments); }))) return false;
        D3D11_UNORDERED_ACCESS_VIEW_DESC view{};
        view.Format=DXGI_FORMAT_R32_TYPELESS; view.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;
        view.Buffer.NumElements=5; view.Buffer.Flags=D3D11_BUFFER_UAV_FLAG_RAW;
        if(FAILED(Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::ResourceCreate,[&] { return m_device->CreateUnorderedAccessView(m_indirectArguments.Get(),&view,&m_indirectArgumentsUav); }))) return false;
        const char source[] = "struct Record { uint4 a; uint4 b; uint4 c; }; StructuredBuffer<Record> inputArgs:register(t0); RWByteAddressBuffer outputArgs:register(u0); [numthreads(1,1,1)] void CSMain(uint3 id:SV_DispatchThreadID) { outputArgs.Store4(0,inputArgs[0].a); outputArgs.Store(16,inputArgs[0].b.x); }";
        Microsoft::WRL::ComPtr<ID3DBlob> code,errors;
        if(FAILED(D3DCompile(source,sizeof(source)-1,nullptr,nullptr,nullptr,"CSMain","cs_5_0",0,0,&code,&errors)) ||
            FAILED(Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::ResourceCreate,[&] { return m_device->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&m_copyIndirectShader); }))) return false;
    }
    // D3D11 does not permit a partial copy from a structured buffer into an
    // indirect argument buffer. Copy its header on the GPU without readback.
    if(offset || !m_copyIndirectShader) return false;
    ID3D11ShaderResourceView* source=native->GetShaderResourceView();
    ID3D11UnorderedAccessView* destination=m_indirectArgumentsUav.Get();
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->CSSetShader(m_copyIndirectShader.Get(),nullptr,0); });
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->CSSetShaderResources(0,1,&source); }); Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->CSSetUnorderedAccessViews(0,1,&destination,nullptr); });
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::IndirectArguments,[&] { return m_context->Dispatch(1,1,1); });
    source=nullptr; destination=nullptr;
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->CSSetShaderResources(0,1,&source); }); Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->CSSetUnorderedAccessViews(0,1,&destination,nullptr); });
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->CSSetShader(nullptr,nullptr,0); });
    if (indexed) Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Draw,[&] { return m_context->DrawIndexedInstancedIndirect(m_indirectArguments.Get(),0); });
    else Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Draw,[&] { return m_context->DrawInstancedIndirect(m_indirectArguments.Get(),0); });
    return true;
}

bool D3D11GraphicsContext::CopyBuffer(
    const Engine::Graphics::IGraphicsBuffer* source,
    Engine::Graphics::IGraphicsBuffer* destination, uint64_t bytes)
{
    const auto* src = dynamic_cast<const D3D11GraphicsBuffer*>(source);
    auto* dst = dynamic_cast<D3D11GraphicsBuffer*>(destination);
    if (!m_context || !src || !dst || !source || !destination ||
        destination->GetAccessMode() !=
            Engine::Graphics::IGraphicsBuffer::AccessMode::Readback)
        return false;
    const uint64_t size = bytes ? bytes : source->GetSize();
    if (!size || size > source->GetSize() || size > destination->GetSize() ||
        size > UINT_MAX) return false;
    D3D11_BOX region{};
    region.right = static_cast<UINT>(size);
    region.bottom = 1;
    region.back = 1;
    m_context->CopySubresourceRegion(dst->GetBuffer(), 0, 0, 0, 0,
        src->GetBuffer(), 0, &region);
    D3D11_QUERY_DESC queryDesc{D3D11_QUERY_EVENT,0};
    Microsoft::WRL::ComPtr<ID3D11Query> fence;
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    m_context->GetDevice(&device);
    if (device && SUCCEEDED(device->CreateQuery(&queryDesc,&fence)))
    {
        m_context->End(fence.Get());
        dst->SetReadbackFence(std::move(fence));
    }
    return true;
}

void D3D11GraphicsContext::SetVertexBuffer(uint32_t slot, const Engine::Graphics::IGraphicsBuffer* buffer, uint32_t stride, uint64_t offset)
{
    if (!m_context || !buffer || offset > UINT_MAX) return;
    const auto* nativeBuffer = dynamic_cast<const D3D11GraphicsBuffer*>(buffer);
    if (!nativeBuffer) return;
    ID3D11Buffer* native = nativeBuffer->GetBuffer();
    UINT nativeOffset = static_cast<UINT>(offset);
    Engine::Graphics::MeasureNative(NativeProbe(), Engine::Graphics::NativeOperation::Bind,
        [&] { m_context->IASetVertexBuffers(slot, 1, &native, &stride, &nativeOffset); });
}

void D3D11GraphicsContext::SetIndexBuffer(const Engine::Graphics::IGraphicsBuffer* buffer, uint32_t, uint64_t offset)
{
    if (!m_context || !buffer || offset > UINT_MAX) return;
    const auto* nativeBuffer = dynamic_cast<const D3D11GraphicsBuffer*>(buffer);
    if (nativeBuffer)
        Engine::Graphics::MeasureNative(NativeProbe(), Engine::Graphics::NativeOperation::Bind,
            [&] { m_context->IASetIndexBuffer(nativeBuffer->GetBuffer(), DXGI_FORMAT_R32_UINT, static_cast<UINT>(offset)); });
}

void D3D11GraphicsContext::SetTexture(uint32_t slot, const Engine::Graphics::IGraphicsTexture* texture)
{
    if(m_frameResources && texture)
    {
        if(m_textureOwnerGeneration!=m_frameResources->arenaGeneration)
        {m_seenFrameTextures.clear();m_textureOwnerGeneration=m_frameResources->arenaGeneration;}
        if(m_seenFrameTextures.insert(texture).second) m_frameResources->RetainTexture(texture);
    }
    if (!m_device || !m_context || slot >= D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT)
        return;
    // Logical texture slots 6 and 7 are the reflection panorama and shadow
    // map. Object shaders reserve t6-t8/t10-t11 for structured scene buffers.
    // 12-15 are the terrain layer arrays and paint map (t27-t30), 16-23 the
    // lights' cookies and IES profiles (t16-t23), 24-26 the terrain virtual
    // texture (t31-t33).
    const uint32_t shaderSlot = slot >= 12 && slot <= 15 ? slot + 15 :
        slot >= 24 && slot <= 26 ? slot + 7 :
        slot == 6 ? 9 :
        (slot == 7 ? 12 : (slot == 8 ? 13 :
            (slot == 9 ? 24 : (slot == 10 ? 25 :
            (slot == 11 ? 26 : slot)))));
    const auto* nativeTexture = dynamic_cast<const D3D11GraphicsTexture*>(texture);
    ID3D11ShaderResourceView* view = nativeTexture ? nativeTexture->GetView() : nullptr;
    if (!m_textureSlotInitialized[shaderSlot] ||
        m_boundTextureViews[shaderSlot] != view)
    {
        Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->PSSetShaderResources(shaderSlot, 1, &view); });
        m_boundTextureViews[shaderSlot] = view;
        m_textureSlotInitialized[shaderSlot] = true;
    }

    if (!m_materialSamplerBound && m_frameResources &&
        m_frameResources->materialSampler)
    {
        ID3D11SamplerState* sampler = m_frameResources->materialSampler.Get();
        Engine::Graphics::MeasureNative(NativeProbe(), Engine::Graphics::NativeOperation::Bind,
            [&] { m_context->PSSetSamplers(0, 1, &sampler); });
        m_materialSamplerBound = true;
    }
}

bool D3D11GraphicsContext::BeginDepthOnlyPass(
    const Engine::Graphics::IGraphicsTexture* texture, float clearDepth)
{
    if (!m_context || m_depthOnlyPassActive)
        return false;
    const auto* nativeTexture = dynamic_cast<const D3D11GraphicsTexture*>(texture);
    if (!nativeTexture || !nativeTexture->GetDepthView())
        return false;
    m_savedExplicitScissor=m_explicitScissor;

    m_context->OMGetRenderTargets(1,
        m_savedRenderTarget.ReleaseAndGetAddressOf(),
        m_savedDepthTarget.ReleaseAndGetAddressOf());
    UINT viewportCount = 0;
    m_context->RSGetViewports(&viewportCount, nullptr);
    m_savedViewports.resize(viewportCount);
    if (viewportCount)
        m_context->RSGetViewports(&viewportCount, m_savedViewports.data());
    UINT scissorCount = 0;
    m_context->RSGetScissorRects(&scissorCount, nullptr);
    m_savedScissors.resize(scissorCount);
    if (scissorCount)
        m_context->RSGetScissorRects(&scissorCount, m_savedScissors.data());

    ID3D11ShaderResourceView* nullView = nullptr;
    Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Bind,[&] { return m_context->PSSetShaderResources(12, 1, &nullView); });
    m_boundTextureViews[12] = nullptr;
    m_textureSlotInitialized[12] = true;
    ID3D11DepthStencilView* depthView = nativeTexture->GetDepthView();
    m_context->OMSetRenderTargets(0, nullptr, depthView);
    m_activeDepthOnlyView=depthView;
    if (clearDepth >= 0.f)
        m_context->ClearDepthStencilView(depthView, D3D11_CLEAR_DEPTH,
            std::clamp(clearDepth, 0.f, 1.f), 0);
    m_depthOnlyPassActive = true;
    return true;
}

void D3D11GraphicsContext::ClearDepthRectangle(const ScissorRect& rect,float depth)
{
    if(!SupportsDepthRectangleClear() || !m_depthOnlyPassActive || !m_activeDepthOnlyView ||
        rect.left>=rect.right || rect.top>=rect.bottom) return;
    const D3D11_RECT area{rect.left,rect.top,rect.right,rect.bottom};
    const float value[4]{depth,0,0,0};
    m_context1->ClearView(m_activeDepthOnlyView.Get(),value,&area,1);
}

void D3D11GraphicsContext::EndDepthOnlyPass()
{
    if (!m_context || !m_depthOnlyPassActive)
        return;
    ID3D11RenderTargetView* renderTarget = m_savedRenderTarget.Get();
    m_context->OMSetRenderTargets(1, &renderTarget, m_savedDepthTarget.Get());
    if (!m_savedViewports.empty())
        m_context->RSSetViewports(static_cast<UINT>(m_savedViewports.size()),
            m_savedViewports.data());
    if (!m_savedScissors.empty())
        m_context->RSSetScissorRects(static_cast<UINT>(m_savedScissors.size()),
            m_savedScissors.data());
    m_savedRenderTarget.Reset();
    m_savedDepthTarget.Reset();
    m_activeDepthOnlyView.Reset();
    m_savedViewports.clear();
    m_savedScissors.clear();
    m_explicitScissor=m_savedExplicitScissor;
    m_depthOnlyPassActive = false;
}

void D3D11GraphicsContext::SetViewport(const Viewport& value)
{
    if (!m_context) return;
    D3D11_VIEWPORT viewport{ value.x, value.y, value.width, value.height, value.minDepth, value.maxDepth };
    m_context->RSSetViewports(1, &viewport);
    if(!m_explicitScissor)
    {
        D3D11_RECT rect{static_cast<LONG>(value.x),static_cast<LONG>(value.y),
            static_cast<LONG>(value.x+value.width),static_cast<LONG>(value.y+value.height)};
        m_context->RSSetScissorRects(1,&rect);
    }
}

void D3D11GraphicsContext::SetScissorRect(const ScissorRect& value)
{
    if (!m_context) return;
    D3D11_RECT rect{ value.left, value.top, value.right, value.bottom };
    m_explicitScissor=true;
    m_context->RSSetScissorRects(1, &rect);
}

void D3D11GraphicsContext::Clear(float, float, float, float, float) {}

void D3D11GraphicsContext::DrawInstanced(uint32_t vertices, uint32_t instances,
                                         uint32_t startVertex, uint32_t startInstance)
{
    if (m_context) Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Draw,[&] { return m_context->DrawInstanced(vertices, instances, startVertex, startInstance); });
}

void D3D11GraphicsContext::DrawIndexedInstanced(uint32_t indices, uint32_t instances,
                                                uint32_t startIndex, int32_t baseVertex,
                                                uint32_t startInstance)
{
    if (m_context) Engine::Graphics::MeasureNative(NativeProbe(),Engine::Graphics::NativeOperation::Draw,[&] { return m_context->DrawIndexedInstanced(indices, instances, startIndex, baseVertex, startInstance); });
}

void D3D11GraphicsContext::TransitionResource(void*, ResourceState, ResourceState) {}
}
