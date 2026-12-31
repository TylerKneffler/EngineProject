#include <cstdlib>
#include "Core/Renderers/DX12/DX12GraphicsContext.h"
#include "Core/Graphics/IGraphicsBuffer.h"
#include "Core/Graphics/IPipelineState.h"
#include "Core/Renderers/DX12/DX12GraphicsBuffer.h"
#include "Core/Renderers/DX12/DX12DredDiagnostics.h"
#include "Core/Renderers/DX12/DX12PipelineStateBuilder.h"
#include "Core/Renderers/DX12/DX12PostProcess.h"
#include "Core/Renderers/DX12/DX12GraphicsTexture.h"
#include <algorithm>
#include <chrono>
#include "Core/Renderers/D3D.h"
#include <mutex>
#include <stdexcept>
#include <string>

// ---------------------------------------------------------------------------
// D3D12GraphicsContext
// ---------------------------------------------------------------------------

namespace Engine::Renderers
{
struct D3D12OcclusionQueryState
{
    static constexpr uint32_t QueryCapacity = 16384;
    struct Entry
    {
        uint64_t viewId = 0;
        uint64_t issueSignature = 0;
        uint64_t lastProbeFrame = 0;
        uint64_t lastTouchedFrame = 0;
        bool pending = false;
        bool occluded = false;
    };
    struct Record
    {
        uint64_t key = 0;
        uint64_t signature = 0;
    };
    struct FrameSlot
    {
        Microsoft::WRL::ComPtr<ID3D12QueryHeap> heap;
        Microsoft::WRL::ComPtr<ID3D12Resource> readback;
        uint64_t* mappedResults = nullptr;
        std::vector<Record> records;
        uint32_t used = 0;
    };

    explicit D3D12OcclusionQueryState(ID3D12Device* value) : device(value) {}
    ~D3D12OcclusionQueryState()
    {
        for (auto& slot : slots)
            if (slot.readback && slot.mappedResults)
                slot.readback->Unmap(0, nullptr);
    }

    bool EnsureSlot(uint32_t frameSlot)
    {
        if (!device) return false;
        if (slots.size() <= frameSlot) slots.resize(frameSlot + 1u);
        auto& slot = slots[frameSlot];
        if (slot.heap) return true;

        D3D12_QUERY_HEAP_DESC queryDesc{};
        queryDesc.Type = D3D12_QUERY_HEAP_TYPE_OCCLUSION;
        queryDesc.Count = QueryCapacity;
        if (FAILED(device->CreateQueryHeap(&queryDesc, IID_PPV_ARGS(&slot.heap))))
            return false;

        D3D12_HEAP_PROPERTIES heapProperties{};
        heapProperties.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC bufferDesc{};
        bufferDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        bufferDesc.Width = uint64_t(QueryCapacity) * sizeof(uint64_t);
        bufferDesc.Height = 1;
        bufferDesc.DepthOrArraySize = 1;
        bufferDesc.MipLevels = 1;
        bufferDesc.SampleDesc.Count = 1;
        bufferDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (FAILED(device->CreateCommittedResource(&heapProperties,
            D3D12_HEAP_FLAG_NONE, &bufferDesc, D3D12_RESOURCE_STATE_COPY_DEST,
            nullptr, IID_PPV_ARGS(&slot.readback))))
            return false;
        D3D12_RANGE readRange{ 0, static_cast<SIZE_T>(bufferDesc.Width) };
        return SUCCEEDED(slot.readback->Map(0, &readRange,
            reinterpret_cast<void**>(&slot.mappedResults)));
    }

    void Prepare(uint32_t frameSlot)
    {
        if (!EnsureSlot(frameSlot)) { currentSlot = UINT32_MAX; return; }
        auto& slot = slots[frameSlot];
        // The renderer calls this only after its existing fence wait proves
        // this slot's previous command list has completed.
        for (uint32_t index = 0; index < slot.used; ++index)
        {
            const auto& record = slot.records[index];
            const auto found = entries.find(record.key);
            if (found == entries.end()) continue;
            auto& entry = found->second;
            if (entry.pending && entry.issueSignature == record.signature)
            {
                entry.pending = false;
                entry.occluded = slot.mappedResults[index] == 0;
            }
        }
        slot.used = 0;
        slot.records.clear();
        currentSlot = frameSlot;
    }

    ID3D12Device* device = nullptr;
    std::vector<FrameSlot> slots;
    std::unordered_map<uint64_t, Entry> entries;
    std::unordered_map<uint64_t, uint64_t> viewSignatures;
    uint64_t frameIndex = 0;
    uint32_t currentSlot = UINT32_MAX;
};

struct D3D12GpuTimingState
{
    static constexpr uint32_t QueryCapacity = 2048;
    struct Record { Engine::Graphics::GpuTimingStage stage{}; uint32_t begin = 0; uint32_t end = 0; };
    struct FrameSlot
    {
        Microsoft::WRL::ComPtr<ID3D12QueryHeap> heap;
        Microsoft::WRL::ComPtr<ID3D12Resource> readback;
        uint64_t* mapped = nullptr;
        Microsoft::WRL::ComPtr<ID3D12QueryHeap> statisticsHeap;
        Microsoft::WRL::ComPtr<ID3D12Resource> statisticsReadback;
        D3D12_QUERY_DATA_PIPELINE_STATISTICS* statistics = nullptr;
        std::vector<Record> records;
        uint32_t used = 0;
        bool pending = false; bool overflow = false;
        // Recorded with pipeline statistics (GpuWorkloadCountersEnabled).
        bool workload = false;
        bool frameTimed = false;   // queries 0/1 hold the whole frame
    };
    D3D12GpuTimingState(ID3D12Device* value, ID3D12CommandQueue* queue)
        : device(value)
    { if (queue) queue->GetTimestampFrequency(&frequency); }
    ~D3D12GpuTimingState()
    { for (auto& slot : slots) if (slot.readback && slot.mapped) slot.readback->Unmap(0, nullptr);
      for (auto& slot : slots) if (slot.statisticsReadback && slot.statistics) slot.statisticsReadback->Unmap(0, nullptr); }
    bool EnsureSlot(uint32_t index)
    {
        if (!device) return false;
        if (slots.size() <= index) slots.resize(index + 1u);
        auto& slot = slots[index]; if (slot.heap && slot.mapped) return true;
        D3D12_QUERY_HEAP_DESC query{}; query.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP; query.Count = QueryCapacity;
        if (FAILED(device->CreateQueryHeap(&query, IID_PPV_ARGS(&slot.heap)))) return false;
        D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC buffer{}; buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Width = uint64_t(QueryCapacity) * sizeof(uint64_t); buffer.Height = 1;
        buffer.DepthOrArraySize = 1; buffer.MipLevels = 1; buffer.SampleDesc.Count = 1;
        buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&slot.readback)))) return false;
        D3D12_RANGE range{0, static_cast<SIZE_T>(buffer.Width)};
        if (FAILED(slot.readback->Map(0, &range, reinterpret_cast<void**>(&slot.mapped)))) return false;
        return true;
    }
    // Created on first use: counters can be switched on at run time.
    bool EnsureStatistics(FrameSlot& slot)
    {
        if (slot.statistics) return true;
        D3D12_QUERY_HEAP_DESC query{}; query.Type = D3D12_QUERY_HEAP_TYPE_PIPELINE_STATISTICS; query.Count = QueryCapacity;
        if (!slot.statisticsHeap && FAILED(device->CreateQueryHeap(&query, IID_PPV_ARGS(&slot.statisticsHeap)))) return false;
        D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC buffer{}; buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Width = uint64_t(QueryCapacity) * sizeof(D3D12_QUERY_DATA_PIPELINE_STATISTICS); buffer.Height = 1;
        buffer.DepthOrArraySize = 1; buffer.MipLevels = 1; buffer.SampleDesc.Count = 1;
        buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (!slot.statisticsReadback && FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&slot.statisticsReadback)))) return false;
        D3D12_RANGE range{0, static_cast<SIZE_T>(buffer.Width)};
        if (FAILED(slot.statisticsReadback->Map(0, &range, reinterpret_cast<void**>(&slot.statistics))))
        { slot.statistics = nullptr; return false; }
        return true;
    }
    void Prepare(uint32_t index)
    {
        if (!EnsureSlot(index)) { currentSlot = UINT32_MAX; return; }
        auto& slot = slots[index];
        if (slot.pending && frequency)
        {
            telemetry.gpuMilliseconds.fill(0.0);
            telemetry.gpuWorkload = {};
            telemetry.gpuWorkloadValid = slot.workload && slot.statistics;
            if (telemetry.gpuWorkloadValid)
                for (size_t i = 0; i < slot.records.size(); ++i)
                {
                    auto& workload = telemetry.gpuWorkload[static_cast<size_t>(slot.records[i].stage)];
                    workload.vertices += slot.statistics[i].VSInvocations;
                    workload.primitives += slot.statistics[i].IAPrimitives;
                    workload.fragments += slot.statistics[i].PSInvocations;
                    workload.clipInvocations += slot.statistics[i].CInvocations;
                    workload.clipPrimitives += slot.statistics[i].CPrimitives;
                }
            for (const auto& record : slot.records)
                if (slot.mapped[record.end] >= slot.mapped[record.begin])
                    telemetry.gpuMilliseconds[static_cast<size_t>(record.stage)] +=
                        double(slot.mapped[record.end] - slot.mapped[record.begin]) * 1000.0 / double(frequency);
            // Whole frame (queries 0 and 1): from the later of this frame's
            // start and the previous frame's end, so queued frames do not overlap.
            telemetry.gpuFrameMilliseconds = 0.0;
            if (slot.frameTimed && slot.mapped[1] >= slot.mapped[0])
            {
                const uint64_t start = std::max(slot.mapped[0], lastFrameEnd);
                if (slot.mapped[1] >= start)
                    telemetry.gpuFrameMilliseconds = double(slot.mapped[1] - start) * 1000.0 / double(frequency);
                lastFrameEnd = slot.mapped[1];
            }
            telemetry.gpuTimingsValid = !slot.overflow;
                if (slot.overflow) telemetry.gpuWorkloadValid = false; telemetry.gpuRegionCount = static_cast<uint32_t>(slot.records.size());
            ++telemetry.gpuSampleId;
        }
        // Queries 0 and 1 are the whole frame (StartFrame, Finalize).
        slot.used = 2; slot.records.clear(); slot.pending = false; slot.overflow = false;
        slot.frameTimed = false; frameStarted = false;
        slot.workload = collectWorkload = Engine::Graphics::GpuWorkloadCountersEnabled() && EnsureStatistics(slot);
        currentSlot = index; active = UINT32_MAX; cpuStart = std::chrono::steady_clock::now();
    }
    void Begin(ID3D12GraphicsCommandList* list, Engine::Graphics::GpuTimingStage stage)
    {
        if (!list || currentSlot >= slots.size() || active != UINT32_MAX) return;
        auto& slot = slots[currentSlot]; if (slot.used + 2 > QueryCapacity) { slot.overflow = true; return; }
        Record record{stage, slot.used++, slot.used++}; slot.records.push_back(record);
        active = static_cast<uint32_t>(slot.records.size() - 1u);
        list->EndQuery(slot.heap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, record.begin);
        if (collectWorkload) list->BeginQuery(slot.statisticsHeap.Get(), D3D12_QUERY_TYPE_PIPELINE_STATISTICS, active);
    }
    void End(ID3D12GraphicsCommandList* list, Engine::Graphics::GpuTimingStage stage)
    {
        if (!list || currentSlot >= slots.size() || active == UINT32_MAX) return;
        auto& slot = slots[currentSlot]; auto& record = slot.records[active]; if (record.stage != stage) return;
        if (collectWorkload) list->EndQuery(slot.statisticsHeap.Get(), D3D12_QUERY_TYPE_PIPELINE_STATISTICS, active);
        list->EndQuery(slot.heap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, record.end); active = UINT32_MAX;
    }
    // The frame's first command (the renderer calls it right after resetting
    // its list): the start of the whole-frame time.
    void StartFrame(ID3D12GraphicsCommandList* list)
    {
        if (!list || currentSlot >= slots.size()) return;
        list->EndQuery(slots[currentSlot].heap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0);
        frameStarted = true;
    }
    void Finalize(ID3D12GraphicsCommandList* list)
    {
        if (!list || currentSlot >= slots.size()) return;
        auto& slot = slots[currentSlot];
        if (active != UINT32_MAX) End(list, slot.records[active].stage);
        if (frameStarted)
        {
            list->EndQuery(slot.heap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 1);
            slot.frameTimed = true;
        }
        else
        {
            // Hosts without StartFrame (editor views): both written, so the
            // resolve below never reads a query that was not ended.
            list->EndQuery(slot.heap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0);
            list->EndQuery(slot.heap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 1);
        }
        if (slot.used) list->ResolveQueryData(slot.heap.Get(), D3D12_QUERY_TYPE_TIMESTAMP,
            0, slot.used, slot.readback.Get(), 0);
        if (slot.workload && !slot.records.empty())
            list->ResolveQueryData(slot.statisticsHeap.Get(), D3D12_QUERY_TYPE_PIPELINE_STATISTICS,
                0, static_cast<UINT>(slot.records.size()), slot.statisticsReadback.Get(), 0);
        slot.pending = slot.used != 0;
        telemetry.cpuSubmissionMilliseconds = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - cpuStart).count();
    }
    // The frame being recorded collects pipeline statistics.
    bool collectWorkload = false;
    bool frameStarted = false;   // StartFrame wrote query 0 this frame
    uint64_t lastFrameEnd = 0;   // the previous resolved frame's end timestamp
    ID3D12Device* device = nullptr; uint64_t frequency = 0; std::vector<FrameSlot> slots;
    uint32_t currentSlot = UINT32_MAX, active = UINT32_MAX;
    Engine::Graphics::FrameTimingTelemetry telemetry{};
    std::chrono::steady_clock::time_point cpuStart{};
};

namespace
{
uint64_t D3D12OcclusionKey(uint64_t viewId, uint64_t objectId)
{
    objectId ^= viewId + 0x9e3779b97f4a7c15ull +
        (objectId << 6u) + (objectId >> 2u);
    return objectId;
}
}

struct D3D12IndirectSignatures
{
    Microsoft::WRL::ComPtr<ID3D12CommandSignature> signatures[2];
    explicit D3D12IndirectSignatures(ID3D12Device* device)
    {
        for(unsigned indexed=0;indexed<2;++indexed)
        {
            D3D12_INDIRECT_ARGUMENT_DESC argument{};
            argument.Type=indexed ? D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED:D3D12_INDIRECT_ARGUMENT_TYPE_DRAW;
            D3D12_COMMAND_SIGNATURE_DESC descriptor{};
            descriptor.ByteStride=indexed?20u:16u; descriptor.NumArgumentDescs=1; descriptor.pArgumentDescs=&argument;
            if(FAILED(device->CreateCommandSignature(&descriptor,nullptr,IID_PPV_ARGS(&signatures[indexed]))))
                throw std::runtime_error("Failed to create indirect draw signature");
        }
    }
};

namespace
{
bool DrawStateCacheEnabled()
{
    static const bool enabled = Engine::Graphics::D1SubmissionSwitch("ENGINE_DX12_DRAW_STATE_CACHE");
    return enabled;
}
bool BatchedRetainEnabled()
{
    static const bool enabled = Engine::Graphics::D1SubmissionSwitch("ENGINE_DX12_BATCHED_RETAIN");
    return enabled;
}
}

D3D12GraphicsContext::D3D12GraphicsContext(ID3D12GraphicsCommandList* cmdList)
    : m_cmdList(cmdList)
{
    InvalidateDrawState();
}

D3D12GraphicsContext::~D3D12GraphicsContext()
{
    FlushPendingRetains();
}

void D3D12GraphicsContext::InvalidateDrawTables()
{
    std::fill(std::begin(m_drawState.tables), std::end(m_drawState.tables), Unbound);
}

void D3D12GraphicsContext::InvalidateDrawState()
{
    m_drawState.pipeline = nullptr;
    m_drawState.pipelineSamples = 0;
    m_drawState.sceneSamples = 0;
    m_drawState.rootCbv0 = Unbound;
    std::fill(std::begin(m_drawState.rootSrv), std::end(m_drawState.rootSrv), Unbound);
    InvalidateDrawTables();
    m_drawState.vertices0Valid = false;
    m_drawState.indicesValid = false;
    m_drawState.topology = false;
}

void D3D12GraphicsContext::BeginPacketReplay()
{
    // Host code may have used the list since the last replay.
    InvalidateDrawState();
    m_stateCache = DrawStateCacheEnabled();
}

void D3D12GraphicsContext::EndPacketReplay()
{
    m_stateCache = false;
    InvalidateDrawState();
    FlushPendingRetains();
}

void D3D12GraphicsContext::SubmitInstanceDraw(const Engine::Graphics::InstanceDrawCommand& command, bool draw)
{
    // IGraphicsContext::SubmitInstanceDraw's order, without virtual calls.
    D3D12GraphicsContext::SetPipeline(command.pipeline);
    D3D12GraphicsContext::SetConstantBuffer(0, command.constants);
    D3D12GraphicsContext::SetStructuredBuffer(45, command.visible);
    D3D12GraphicsContext::SetStructuredBuffer(46, command.placements);
    D3D12GraphicsContext::SetStructuredBuffer(10, command.morphDelta);
    D3D12GraphicsContext::SetStructuredBuffer(11, command.morphWeights);
    D3D12GraphicsContext::SetVertexBuffer(0, command.vertices, command.stride, 0);
    if (command.indices) D3D12GraphicsContext::SetIndexBuffer(command.indices, command.indexCount, 0);
    if (!draw) return;
    if (command.indirect)
        D3D12GraphicsContext::DrawInstancesIndirect(command.visible, 0, command.indices != nullptr);
    else if (command.indices)
        D3D12GraphicsContext::DrawIndexedInstanced(command.elementCount, command.instanceCount, command.firstElement, 0, 0);
    else
        D3D12GraphicsContext::DrawInstanced(command.elementCount, command.instanceCount, command.firstElement, 0);
}

D3D12GraphicsContext::D3D12GraphicsContext(ID3D12GraphicsCommandList* cmdList,
    ID3D12RootSignature* rootSig,
    std::shared_ptr<D3D12OcclusionQueryState> occlusionState,
    std::shared_ptr<D3D12GpuTimingState> gpuTimings,
    std::shared_ptr<D3D12IndirectSignatures> indirectSignatures,
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> nullTexture,
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> nullArrayTexture)
    : m_cmdList(cmdList), m_rootSignature(rootSig),
      m_occlusionState(std::move(occlusionState)), m_gpuTimings(std::move(gpuTimings)), m_indirectSignatures(std::move(indirectSignatures)), m_nullTexture(std::move(nullTexture)),
      m_nullArrayTexture(std::move(nullArrayTexture))
{
    InvalidateDrawState();
    // Set the root signature immediately if provided
    if (m_cmdList && m_rootSignature)
    {
        m_cmdList->SetGraphicsRootSignature(m_rootSignature);
    }
}

void D3D12GraphicsContext::BeginGpuTiming(Engine::Graphics::GpuTimingStage stage)
{ if (m_gpuTimings) m_gpuTimings->Begin(m_cmdList, stage); }
void D3D12GraphicsContext::EndGpuTiming(Engine::Graphics::GpuTimingStage stage)
{ if (m_gpuTimings) m_gpuTimings->End(m_cmdList, stage); }

void D3D12GraphicsContext::SetDebugMarker(uint64_t tag)
{
    if (!m_cmdList || !Engine::Renderers::IsDredEnabled()) return;
    // A wide string marker (metadata 0): DRED keeps it as the breadcrumb's
    // context, which the device-removed report prints.
    wchar_t text[32];
    const int length = swprintf_s(text, L"tag %llu", static_cast<unsigned long long>(tag));
    if (length > 0)
        m_cmdList->SetMarker(0, text, static_cast<UINT>((length + 1) * sizeof(wchar_t)));
}

bool D3D12GraphicsContext::BeginOcclusionFrame(uint64_t viewId,
    uint64_t sceneSignature)
{
    m_occlusionViewId = viewId;
    m_occlusionSceneSignature = sceneSignature;
    m_activeOcclusionKey = 0;
    m_activeOcclusionIndex = UINT32_MAX;
    if (!m_cmdList || !m_occlusionState ||
        m_occlusionState->currentSlot == UINT32_MAX)
        return false;

    ++m_occlusionState->frameIndex;
    const auto previous = m_occlusionState->viewSignatures.find(viewId);
    const bool invalidated = previous == m_occlusionState->viewSignatures.end() ||
        previous->second != sceneSignature;
    m_occlusionState->viewSignatures[viewId] = sceneSignature;
    for (auto iterator = m_occlusionState->entries.begin();
        iterator != m_occlusionState->entries.end();)
    {
        auto& entry = iterator->second;
        if (entry.viewId == viewId && invalidated)
            entry.occluded = false;
        const bool stale = !entry.pending && m_occlusionState->frameIndex >
            entry.lastTouchedFrame + 600u;
        if (stale) iterator = m_occlusionState->entries.erase(iterator);
        else ++iterator;
    }
    return !invalidated;
}

bool D3D12GraphicsContext::IsOccluded(uint64_t objectId)
{
    if (!m_occlusionState || !m_occlusionViewId || !objectId) return false;
    const auto found = m_occlusionState->entries.find(
        D3D12OcclusionKey(m_occlusionViewId, objectId));
    if (found == m_occlusionState->entries.end() ||
        found->second.viewId != m_occlusionViewId)
        return false;
    auto& entry = found->second;
    entry.lastTouchedFrame = m_occlusionState->frameIndex;
    constexpr uint64_t reprobeInterval = 8u;
    if (entry.occluded && m_occlusionState->frameIndex <
        entry.lastProbeFrame + reprobeInterval)
        return true;
    entry.occluded = false;
    return false;
}

void D3D12GraphicsContext::BeginOcclusionQuery(uint64_t objectId)
{
    m_activeOcclusionKey = 0;
    m_activeOcclusionIndex = UINT32_MAX;
    if (!m_cmdList || !m_occlusionState || !m_occlusionViewId || !objectId ||
        m_occlusionState->currentSlot >= m_occlusionState->slots.size())
        return;
    auto& slot = m_occlusionState->slots[m_occlusionState->currentSlot];
    if (!slot.heap || slot.used >= D3D12OcclusionQueryState::QueryCapacity)
        return;
    const uint64_t key = D3D12OcclusionKey(m_occlusionViewId, objectId);
    auto [iterator, inserted] = m_occlusionState->entries.try_emplace(key);
    auto& entry = iterator->second;
    if (!inserted && entry.viewId != m_occlusionViewId) entry = {};
    entry.viewId = m_occlusionViewId;
    entry.lastTouchedFrame = m_occlusionState->frameIndex;
    if (entry.pending) return;

    m_activeOcclusionIndex = slot.used++;
    m_activeOcclusionKey = key;
    m_cmdList->BeginQuery(slot.heap.Get(), D3D12_QUERY_TYPE_OCCLUSION,
        m_activeOcclusionIndex);
    entry.lastProbeFrame = m_occlusionState->frameIndex;
}

void D3D12GraphicsContext::EndOcclusionQuery()
{
    if (!m_cmdList || !m_occlusionState ||
        m_activeOcclusionIndex == UINT32_MAX ||
        m_occlusionState->currentSlot >= m_occlusionState->slots.size())
        return;
    auto& slot = m_occlusionState->slots[m_occlusionState->currentSlot];
    m_cmdList->EndQuery(slot.heap.Get(), D3D12_QUERY_TYPE_OCCLUSION,
        m_activeOcclusionIndex);
    m_cmdList->ResolveQueryData(slot.heap.Get(), D3D12_QUERY_TYPE_OCCLUSION,
        m_activeOcclusionIndex, 1, slot.readback.Get(),
        uint64_t(m_activeOcclusionIndex) * sizeof(uint64_t));
    auto& entry = m_occlusionState->entries[m_activeOcclusionKey];
    entry.pending = true;
    entry.issueSignature = m_occlusionSceneSignature;
    slot.records.push_back({ m_activeOcclusionKey, m_occlusionSceneSignature });
    m_activeOcclusionKey = 0;
    m_activeOcclusionIndex = UINT32_MAX;
}

void D3D12GraphicsContext::SetPipeline(const Engine::Graphics::IPipelineState* pipeline)
{
    if (!pipeline || !m_cmdList) return;

    uint32_t samples = 0;
    if (m_stateCache)
    {
        // The bound scene's sample count changes only in host code (pass
        // restore callbacks), after which the state is invalidated.
        if (!m_drawState.sceneSamples)
            m_drawState.sceneSamples = DX12PostProcess::BoundSceneSamples(m_cmdList);
        samples = m_activeDepthTarget ? 1u : m_drawState.sceneSamples;
        if (pipeline == m_drawState.pipeline && samples == m_drawState.pipelineSamples) return;
    }
    auto* nativeHandle = static_cast<ID3D12PipelineState*>(const_cast<void*>(pipeline->GetNativeHandle()));
    // Match the bound target's sample count: the MSAA scene target outside
    // depth-only passes (shadow maps are always single-sample).
    if (auto* state = dynamic_cast<const D3D12PipelineState*>(pipeline))
        nativeHandle = state->ForSamples(m_stateCache ? samples : m_activeDepthTarget ? 1u
            : DX12PostProcess::BoundSceneSamples(m_cmdList));
    if (nativeHandle)
    {
        m_cmdList->SetPipelineState(nativeHandle);
        m_drawState.pipeline = m_stateCache ? pipeline : nullptr;
        m_drawState.pipelineSamples = samples;
    }
}

void D3D12GraphicsContext::RetainBuffer(const D3D12GraphicsBuffer* buffer)
{
    if (!m_bufferOwners || !buffer) return;
    if (!buffer->MarkRetained(m_bufferOwners->Generation())) return;
    if (!BatchedRetainEnabled())
    {
        m_bufferOwners->Retain(buffer->GetResource());
        return;
    }
    // Arena ranges bound one after another often share their chunk.
    if (!m_pendingRetains.empty() && m_pendingRetains.back().Get() == buffer->GetResource()) return;
    m_pendingRetains.emplace_back(buffer->GetResource());
}

void D3D12GraphicsContext::SetConstantBuffer(uint32_t slot, const Engine::Graphics::IGraphicsBuffer* buffer, uint64_t offset)
{
    if (!buffer || !m_cmdList) return;

    auto* d3dBuffer = static_cast<D3D12GraphicsBuffer*>(const_cast<Engine::Graphics::IGraphicsBuffer*>(buffer));
    RetainBuffer(d3dBuffer);
    D3D12_GPU_VIRTUAL_ADDRESS gpuAddr = d3dBuffer->GetGPUVirtualAddress() + offset;
    if (m_stateCache && slot == 0)
    {
        if (m_drawState.rootCbv0 == gpuAddr) return;
        m_drawState.rootCbv0 = gpuAddr;
    }
    m_cmdList->SetGraphicsRootConstantBufferView(slot, gpuAddr);
}

void D3D12GraphicsContext::SetVertexBuffer(uint32_t slot, const Engine::Graphics::IGraphicsBuffer* buffer, uint32_t stride, uint64_t offset)
{
    if (!buffer || !m_cmdList) return;

    auto* d3dBuffer = static_cast<D3D12GraphicsBuffer*>(const_cast<Engine::Graphics::IGraphicsBuffer*>(buffer));
    RetainBuffer(d3dBuffer);
    
    D3D12_VERTEX_BUFFER_VIEW vbv{};
    vbv.BufferLocation = d3dBuffer->GetGPUVirtualAddress() + offset;
    vbv.SizeInBytes = static_cast<UINT>(d3dBuffer->GetSize() - offset);
    vbv.StrideInBytes = stride;

    if (m_stateCache && slot == 0)
    {
        auto& bound = m_drawState.vertices0;
        if (m_drawState.vertices0Valid && bound.BufferLocation == vbv.BufferLocation &&
            bound.SizeInBytes == vbv.SizeInBytes && bound.StrideInBytes == vbv.StrideInBytes)
            return;
        bound = vbv;
        m_drawState.vertices0Valid = true;
    }
    m_cmdList->IASetVertexBuffers(slot, 1, &vbv);
}

void D3D12GraphicsContext::SetIndexBuffer(const Engine::Graphics::IGraphicsBuffer* buffer, uint32_t indexCount, uint64_t offset)
{
    if (!buffer || !m_cmdList) return;

    auto* d3dBuffer = static_cast<D3D12GraphicsBuffer*>(const_cast<Engine::Graphics::IGraphicsBuffer*>(buffer));
    RetainBuffer(d3dBuffer);
    
    D3D12_INDEX_BUFFER_VIEW ibv{};
    ibv.BufferLocation = d3dBuffer->GetGPUVirtualAddress() + offset;
    ibv.SizeInBytes = static_cast<UINT>(d3dBuffer->GetSize() - offset);
    ibv.Format = DXGI_FORMAT_R32_UINT;

    m_indexCount = indexCount;
    if (m_stateCache)
    {
        auto& bound = m_drawState.indices;
        if (m_drawState.indicesValid && bound.BufferLocation == ibv.BufferLocation &&
            bound.SizeInBytes == ibv.SizeInBytes)
            return;
        bound = ibv;
        m_drawState.indicesValid = true;
    }
    m_cmdList->IASetIndexBuffer(&ibv);
}

namespace
{
// A GPU-written buffer not in the read state a draw needs. Storage arena
// ranges share their chunk's state: a cull writing another range moves the
// whole chunk to UNORDERED_ACCESS after this range's barrier, and a compute
// read of another range (retest, compaction) narrows it to
// NON_PIXEL_SHADER_RESOURCE, which lacks the pixel-shader and indirect-argument
// reads. Draw-time reads put the full read state back (after a UAV barrier
// when leaving a write). COMMON (never transitioned) promotes implicitly.
void MakeDrawReadable(ID3D12GraphicsCommandList* commands, const D3D12GraphicsBuffer* constBuffer,
    D3D12_RESOURCE_STATES needed)
{
    constexpr D3D12_RESOURCE_STATES readState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE |
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
    auto* buffer = const_cast<D3D12GraphicsBuffer*>(constBuffer);
    const auto state = buffer->GetResourceState();
    if (state == D3D12_RESOURCE_STATE_COMMON || (state & needed) == needed) return;
    if (buffer->GetAccessMode() != Engine::Graphics::IGraphicsBuffer::AccessMode::Default) return;
    D3D12_RESOURCE_BARRIER barriers[2]{};
    UINT count = 0;
    if (state == D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
    {
        barriers[count].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        barriers[count++].UAV.pResource = buffer->GetResource();
    }
    auto& transition = barriers[count++];
    transition.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    transition.Transition.pResource = buffer->GetResource();
    transition.Transition.StateBefore = state;
    transition.Transition.StateAfter = readState;
    transition.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    commands->ResourceBarrier(count, barriers);
    buffer->SetResourceState(readState);
}
}

void D3D12GraphicsContext::SetStructuredBuffer(uint32_t slot, const Engine::Graphics::IGraphicsBuffer* buffer)
{
    if (!buffer || !m_cmdList ||
        !((slot >= 6 && slot <= 8) || (slot >= 10 && slot <= 11) ||
          (slot >= 14 && slot <= 15) || (slot >= 45 && slot <= 47))) return;
    const auto* structured = dynamic_cast<const D3D12GraphicsBuffer*>(buffer);
    if (!structured) return;
    RetainBuffer(structured);
    MakeDrawReadable(m_cmdList, structured,
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    // Root parameters 7-9 and 11-12 are root SRVs matching t6-t8/t10-t11.
    const uint32_t rootParameter = slot + 1;
    if (m_stateCache)
    {
        if (m_drawState.rootSrv[rootParameter] == structured->GetGPUVirtualAddress()) return;
        m_drawState.rootSrv[rootParameter] = structured->GetGPUVirtualAddress();
    }
    m_cmdList->SetGraphicsRootShaderResourceView(
        rootParameter, structured->GetGPUVirtualAddress());
}

namespace
{
// Whether a buffer in `state` can already be read as `destination`: both are
// read states and `state` includes every read `destination` asks for.
bool CoversRead(D3D12_RESOURCE_STATES state, D3D12_RESOURCE_STATES destination)
{
    constexpr D3D12_RESOURCE_STATES reads = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE |
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
    return destination && (destination & ~reads) == 0 && (state & ~reads) == 0 &&
        (state & destination) == destination;
}

void TransitionComputeBuffer(ID3D12GraphicsCommandList* commands,
    D3D12GraphicsBuffer* buffer, D3D12_RESOURCE_STATES destination)
{
    if (!commands || !buffer || buffer->GetResourceState() == destination) return;
    // Upload and readback heaps keep their one state (GENERIC_READ covers
    // every read; arena ranges share it).
    if (buffer->GetAccessMode() != Engine::Graphics::IGraphicsBuffer::AccessMode::Default) return;
    // A buffer already in a wider read state (every shader stage, or the
    // storage read state with indirect arguments) satisfies a narrower read.
    if (CoversRead(buffer->GetResourceState(), destination)) return;
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = buffer->GetResource();
    barrier.Transition.StateBefore = buffer->GetResourceState();
    barrier.Transition.StateAfter = destination;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    commands->ResourceBarrier(1, &barrier);
    buffer->SetResourceState(destination);
}
}

bool D3D12GraphicsContext::SetComputePipeline(
    const Engine::Graphics::IPipelineState* pipeline)
{
    const auto* compute = dynamic_cast<const D3D12ComputePipeline*>(pipeline);
    if (!m_cmdList || !compute) return false;
    m_cmdList->SetComputeRootSignature(compute->GetRootSignature());
    m_cmdList->SetPipelineState(static_cast<ID3D12PipelineState*>(
        compute->GetNativeHandle()));
    m_drawState.pipeline = nullptr;   // one pipeline slot for graphics and compute
    return true;
}

void D3D12GraphicsContext::SetComputeConstants(const void* data, uint32_t size)
{
    if (m_cmdList && data && size && size <= 128 && size % 4 == 0)
        m_cmdList->SetComputeRoot32BitConstants(0, size / 4, data, 0);
}

void D3D12GraphicsContext::SetComputeReadBuffer(
    const Engine::Graphics::IGraphicsBuffer* buffer, uint32_t slot)
{
    auto* native = dynamic_cast<D3D12GraphicsBuffer*>(
        const_cast<Engine::Graphics::IGraphicsBuffer*>(buffer));
    if (!m_cmdList || !native) return;
    RetainBuffer(native);
    TransitionComputeBuffer(m_cmdList, native,
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    // ComputeArenaBase: the whole resource (an arena chunk) from its start.
    const bool base = (slot & ComputeArenaBase) != 0;
    slot &= ~ComputeArenaBase;
    m_cmdList->SetComputeRootShaderResourceView(slot == 3 ? 6 : slot == 2 ? 4 : slot == 1 ? 3 : 1,
        native->GetGPUVirtualAddress() - (base ? native->GetResourceOffset() : 0));
}

void D3D12GraphicsContext::SetComputeWriteBuffer(
    const Engine::Graphics::IGraphicsBuffer* buffer)
{
    auto* native = dynamic_cast<D3D12GraphicsBuffer*>(
        const_cast<Engine::Graphics::IGraphicsBuffer*>(buffer));
    if (!m_cmdList || !native || native->GetUsage() !=
        Engine::Graphics::IGraphicsBuffer::Usage::StorageBuffer) return;
    RetainBuffer(native);
    TransitionComputeBuffer(m_cmdList, native,
        D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    m_cmdList->SetComputeRootUnorderedAccessView(2,
        native->GetGPUVirtualAddress());
}

void D3D12GraphicsContext::SetComputeWriteArena(
    const Engine::Graphics::IGraphicsBuffer* buffer)
{
    auto* native = dynamic_cast<D3D12GraphicsBuffer*>(
        const_cast<Engine::Graphics::IGraphicsBuffer*>(buffer));
    if (!m_cmdList || !native || native->GetUsage() !=
        Engine::Graphics::IGraphicsBuffer::Usage::StorageBuffer) return;
    RetainBuffer(native);
    TransitionComputeBuffer(m_cmdList, native, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    m_cmdList->SetComputeRootUnorderedAccessView(2,
        native->GetGPUVirtualAddress() - native->GetResourceOffset());
}

void D3D12GraphicsContext::SetComputeWriteBuffer1(
    const Engine::Graphics::IGraphicsBuffer* buffer)
{
    auto* native = dynamic_cast<D3D12GraphicsBuffer*>(
        const_cast<Engine::Graphics::IGraphicsBuffer*>(buffer));
    if (!m_cmdList || !native || native->GetUsage() !=
        Engine::Graphics::IGraphicsBuffer::Usage::StorageBuffer) return;
    RetainBuffer(native);
    TransitionComputeBuffer(m_cmdList, native,
        D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    m_cmdList->SetComputeRootUnorderedAccessView(5,
        native->GetGPUVirtualAddress());
}

void D3D12GraphicsContext::DispatchCompute(uint32_t x, uint32_t y, uint32_t z)
{
    if (m_cmdList && x && y && z) m_cmdList->Dispatch(x, y, z);
}

namespace
{
// Copies sample 0 of a multisampled scene depth into a float buffer. MSAA
// depth cannot be copied with CopyTextureRegion, and D3D12 does not resolve
// depth formats. Its own root signature: (b0) extent, (t0) depth table,
// (u0) output buffer; one shader-visible descriptor for the depth view.
struct MultisampledDepthCopy
{
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> pipeline;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> heap;
    ID3D12Resource* describedDepth = nullptr;
    bool failed = false;
};

MultisampledDepthCopy* AcquireMultisampledDepthCopy(ID3D12Device* device)
{
    static std::mutex mutex;
    static MultisampledDepthCopy copy;
    std::lock_guard lock(mutex);
    if (copy.device.Get() != device)
        copy = MultisampledDepthCopy{ device };
    if (copy.pipeline || copy.failed) return copy.pipeline ? &copy : nullptr;
    copy.failed = true;
    static const char source[] =
        "Texture2DMS<float> sceneDepth : register(t0);\n"
        "RWStructuredBuffer<float> depthOutput : register(u0);\n"
        "cbuffer CopyConstants : register(b0) { uint4 extent; };\n"
        "[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID)\n"
        "{\n"
        "    if (id.x >= extent.x || id.y >= extent.y) return;\n"
        "    depthOutput[id.y * extent.z + id.x] = sceneDepth.Load(int2(id.xy), 0);\n"
        "}\n";
    Microsoft::WRL::ComPtr<ID3DBlob> shader, errors;
    if (FAILED(D3DCompile(source, sizeof(source) - 1, "MultisampledDepthCopy", nullptr, nullptr,
            "main", "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &shader, &errors)))
        return nullptr;
    D3D12_DESCRIPTOR_RANGE range{};
    range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    range.NumDescriptors = 1;
    D3D12_ROOT_PARAMETER parameters[3]{};
    parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[0].Constants.Num32BitValues = 4;
    parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[1].DescriptorTable.NumDescriptorRanges = 1;
    parameters[1].DescriptorTable.pDescriptorRanges = &range;
    parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
    D3D12_ROOT_SIGNATURE_DESC signatureDesc{};
    signatureDesc.NumParameters = 3;
    signatureDesc.pParameters = parameters;
    Microsoft::WRL::ComPtr<ID3DBlob> signature;
    if (FAILED(D3D12SerializeRootSignature(&signatureDesc, D3D_ROOT_SIGNATURE_VERSION_1,
            &signature, &errors)) ||
        FAILED(device->CreateRootSignature(0, signature->GetBufferPointer(),
            signature->GetBufferSize(), IID_PPV_ARGS(&copy.rootSignature))))
        return nullptr;
    D3D12_COMPUTE_PIPELINE_STATE_DESC pipelineDesc{};
    pipelineDesc.pRootSignature = copy.rootSignature.Get();
    pipelineDesc.CS = { shader->GetBufferPointer(), shader->GetBufferSize() };
    D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
    heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    heapDesc.NumDescriptors = 1;
    heapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(device->CreateComputePipelineState(&pipelineDesc, IID_PPV_ARGS(&copy.pipeline))) ||
        FAILED(device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&copy.heap))))
    {
        copy.pipeline.Reset();
        return nullptr;
    }
    copy.failed = false;
    return &copy;
}
}

void D3D12GraphicsContext::CopySceneDepth(Engine::Graphics::IGraphicsBuffer* destination,
    uint32_t width, uint32_t height)
{
    auto* native = dynamic_cast<D3D12GraphicsBuffer*>(destination);
    if (!m_cmdList || !m_sceneDepth || !native || !width || !height) return;
    const D3D12_RESOURCE_DESC depthDesc = m_sceneDepth->GetDesc();
    width = std::min<uint32_t>(width, static_cast<uint32_t>(depthDesc.Width));
    height = std::min<uint32_t>(height, depthDesc.Height);
    const uint32_t pitch = Engine::Graphics::SceneDepthRowPitch(width);
    if (destination->GetSize() < uint64_t(pitch) * height * 4u) return;
    RetainBuffer(native);
    InvalidateDrawState();   // pipeline and descriptor heap below
    if (depthDesc.SampleDesc.Count > 1u)
    {
        Microsoft::WRL::ComPtr<ID3D12Device> device;
        if (FAILED(m_cmdList->GetDevice(IID_PPV_ARGS(&device)))) return;
        auto* copy = AcquireMultisampledDepthCopy(device.Get());
        if (!copy || native->GetUsage() !=
            Engine::Graphics::IGraphicsBuffer::Usage::StorageBuffer) return;
        if (copy->describedDepth != m_sceneDepth)
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC view{};
            view.Format = DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
            view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS;
            view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            device->CreateShaderResourceView(m_sceneDepth, &view,
                copy->heap->GetCPUDescriptorHandleForHeapStart());
            copy->describedDepth = m_sceneDepth;
        }
        TransitionComputeBuffer(m_cmdList, native, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        D3D12_RESOURCE_BARRIER toRead{};
        toRead.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        toRead.Transition.pResource = m_sceneDepth;
        toRead.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        toRead.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        toRead.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        m_cmdList->ResourceBarrier(1, &toRead);
        m_cmdList->SetComputeRootSignature(copy->rootSignature.Get());
        m_cmdList->SetPipelineState(copy->pipeline.Get());
        ID3D12DescriptorHeap* heaps[] = { copy->heap.Get() };
        m_cmdList->SetDescriptorHeaps(1, heaps);
        const uint32_t extent[4] = { width, height, pitch, 0u };
        m_cmdList->SetComputeRoot32BitConstants(0, 4, extent, 0);
        m_cmdList->SetComputeRootDescriptorTable(1, copy->heap->GetGPUDescriptorHandleForHeapStart());
        m_cmdList->SetComputeRootUnorderedAccessView(2, native->GetGPUVirtualAddress());
        m_cmdList->Dispatch((width + 7u) / 8u, (height + 7u) / 8u, 1u);
        D3D12_RESOURCE_BARRIER after[2]{};
        after[0] = toRead;
        std::swap(after[0].Transition.StateBefore, after[0].Transition.StateAfter);
        after[1].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        after[1].UAV.pResource = native->GetResource();
        m_cmdList->ResourceBarrier(2, after);
        // Engine textures all live in one shared heap; put it back for the
        // descriptor tables bound after this copy.
        m_boundTextureHeap = nullptr;
        if (const auto* shared = dynamic_cast<const D3D12GraphicsTexture*>(m_nullTexture.get()))
        {
            ID3D12DescriptorHeap* restore[] = { shared->GetHeap() };
            m_cmdList->SetDescriptorHeaps(1, restore);
            m_boundTextureHeap = shared->GetHeap();
        }
        return;
    }
    TransitionComputeBuffer(m_cmdList, native, D3D12_RESOURCE_STATE_COPY_DEST);
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = m_sceneDepth;
    // Plane 0 of D32_FLOAT_S8X24 holds the depth.
    barrier.Transition.Subresource = 0;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    m_cmdList->ResourceBarrier(1, &barrier);
    D3D12_TEXTURE_COPY_LOCATION source{};
    source.pResource = m_sceneDepth;
    source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    source.SubresourceIndex = 0;
    D3D12_TEXTURE_COPY_LOCATION target{};
    target.pResource = native->GetResource();
    target.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    target.PlacedFootprint.Offset = native->GetResourceOffset();
    target.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R32_TYPELESS;
    target.PlacedFootprint.Footprint.Width = width;
    target.PlacedFootprint.Footprint.Height = height;
    target.PlacedFootprint.Footprint.Depth = 1;
    target.PlacedFootprint.Footprint.RowPitch = pitch * 4u;
    const D3D12_BOX box{ 0, 0, 0, width, height, 1 };
    m_cmdList->CopyTextureRegion(&target, 0, 0, 0, &source, &box);
    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
    m_cmdList->ResourceBarrier(1, &barrier);
}

void D3D12GraphicsContext::CopySceneColor(Engine::Graphics::IGraphicsBuffer* destination,
    uint32_t width, uint32_t height)
{
    auto* native = dynamic_cast<D3D12GraphicsBuffer*>(destination);
    if (!m_cmdList || !m_sceneColor || !native || !width || !height) return;
    const D3D12_RESOURCE_DESC colorDesc = m_sceneColor->GetDesc();
    const bool multisampled = colorDesc.SampleDesc.Count > 1u;
    if ((multisampled && !m_sceneColorResolved) || colorDesc.Format != DXGI_FORMAT_R16G16B16A16_FLOAT) return;
    width = std::min<uint32_t>(width, static_cast<uint32_t>(colorDesc.Width));
    height = std::min<uint32_t>(height, colorDesc.Height);
    const uint32_t pitch = Engine::Graphics::SceneColorRowPitch(width);
    if (destination->GetSize() < uint64_t(pitch) * height * 8u) return;
    RetainBuffer(native);
    TransitionComputeBuffer(m_cmdList, native, D3D12_RESOURCE_STATE_COPY_DEST);
    const auto transition = [&](ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = resource;
        barrier.Transition.Subresource = 0;
        barrier.Transition.StateBefore = before;
        barrier.Transition.StateAfter = after;
        m_cmdList->ResourceBarrier(1, &barrier);
    };
    ID3D12Resource* const picture = multisampled ? m_sceneColorResolved : m_sceneColor;
    if (multisampled)
    {
        transition(m_sceneColor, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
        transition(picture, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RESOLVE_DEST);
        m_cmdList->ResolveSubresource(picture, 0, m_sceneColor, 0, colorDesc.Format);
        transition(m_sceneColor, D3D12_RESOURCE_STATE_RESOLVE_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        transition(picture, D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
    }
    else transition(picture, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION source{};
    source.pResource = picture;
    source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    source.SubresourceIndex = 0;
    D3D12_TEXTURE_COPY_LOCATION target{};
    target.pResource = native->GetResource();
    target.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    target.PlacedFootprint.Offset = native->GetResourceOffset();
    target.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    target.PlacedFootprint.Footprint.Width = width;
    target.PlacedFootprint.Footprint.Height = height;
    target.PlacedFootprint.Footprint.Depth = 1;
    target.PlacedFootprint.Footprint.RowPitch = pitch * 8u;
    const D3D12_BOX box{ 0, 0, 0, width, height, 1 };
    m_cmdList->CopyTextureRegion(&target, 0, 0, 0, &source, &box);
    transition(picture, D3D12_RESOURCE_STATE_COPY_SOURCE,
        multisampled ? D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE : D3D12_RESOURCE_STATE_RENDER_TARGET);
}

namespace
{
// The scene ID target (BeginSceneIdPass): one R32_UINT texture the size of
// the scene depth, resting in RENDER_TARGET. One per device; a resize
// keeps the old texture alive (frames in flight may still use it).
struct SceneIdTarget
{
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    Microsoft::WRL::ComPtr<ID3D12Resource> texture;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> rtvHeap;
    UINT64 width = 0;
    UINT height = 0;
    std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> retired;
};

SceneIdTarget* AcquireSceneIdTarget(ID3D12Device* device, UINT64 width, UINT height)
{
    static std::mutex mutex;
    static SceneIdTarget target;
    std::lock_guard lock(mutex);
    if (target.device.Get() != device)
        target = SceneIdTarget{ device };
    if (target.texture && target.width == width && target.height == height)
        return &target;
    if (target.texture)
        target.retired.push_back(std::move(target.texture));
    if (!target.rtvHeap)
    {
        D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
        heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        heapDesc.NumDescriptors = 1;
        if (FAILED(device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&target.rtvHeap))))
            return nullptr;
    }
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = width;
    desc.Height = height;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_R32_UINT;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_CLEAR_VALUE clear{};
    clear.Format = DXGI_FORMAT_R32_UINT;
    if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
            D3D12_RESOURCE_STATE_RENDER_TARGET, &clear, IID_PPV_ARGS(&target.texture))))
        return nullptr;
    device->CreateRenderTargetView(target.texture.Get(), nullptr,
        target.rtvHeap->GetCPUDescriptorHandleForHeapStart());
    target.width = width;
    target.height = height;
    return &target;
}
}

bool D3D12GraphicsContext::BeginSceneIdPass()
{
    if (!m_cmdList || !m_sceneDepth || !m_sceneDsv.ptr || m_activeDepthTarget ||
        m_activeColorCount || m_sceneIdTexture)
        return false;
    const D3D12_RESOURCE_DESC depthDesc = m_sceneDepth->GetDesc();
    if (depthDesc.SampleDesc.Count != 1u) return false;
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    if (FAILED(m_cmdList->GetDevice(IID_PPV_ARGS(&device)))) return false;
    auto* target = AcquireSceneIdTarget(device.Get(), depthDesc.Width, depthDesc.Height);
    if (!target) return false;
    RetainBuffer(target->texture.Get());
    const auto rtv = target->rtvHeap->GetCPUDescriptorHandleForHeapStart();
    const float zero[4] = { 0.f, 0.f, 0.f, 0.f };
    m_cmdList->ClearRenderTargetView(rtv, zero, 0, nullptr);
    m_cmdList->OMSetRenderTargets(1, &rtv, FALSE, &m_sceneDsv);
    m_sceneIdTexture = target->texture.Get();
    InvalidateDrawState();
    return true;
}

bool D3D12GraphicsContext::EndSceneIdPass(Engine::Graphics::IGraphicsBuffer* destination,
    uint32_t width, uint32_t height)
{
    if (!m_cmdList || !m_sceneIdTexture) return false;
    ID3D12Resource* texture = std::exchange(m_sceneIdTexture, nullptr);
    bool copied = false;
    auto* native = dynamic_cast<D3D12GraphicsBuffer*>(destination);
    const D3D12_RESOURCE_DESC desc = texture->GetDesc();
    width = std::min<uint32_t>(width, static_cast<uint32_t>(desc.Width));
    height = std::min<uint32_t>(height, desc.Height);
    const uint32_t pitch = Engine::Graphics::SceneDepthRowPitch(width);
    if (native && width && height && destination->GetSize() >= uint64_t(pitch) * height * 4u)
    {
        RetainBuffer(native);
        TransitionComputeBuffer(m_cmdList, native, D3D12_RESOURCE_STATE_COPY_DEST);
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = texture;
        barrier.Transition.Subresource = 0;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        m_cmdList->ResourceBarrier(1, &barrier);
        D3D12_TEXTURE_COPY_LOCATION source{};
        source.pResource = texture;
        source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION target{};
        target.pResource = native->GetResource();
        target.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        target.PlacedFootprint.Offset = native->GetResourceOffset();
        target.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R32_UINT;
        target.PlacedFootprint.Footprint.Width = width;
        target.PlacedFootprint.Footprint.Height = height;
        target.PlacedFootprint.Footprint.Depth = 1;
        target.PlacedFootprint.Footprint.RowPitch = pitch * 4u;
        const D3D12_BOX box{ 0, 0, 0, width, height, 1 };
        m_cmdList->CopyTextureRegion(&target, 0, 0, 0, &source, &box);
        std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
        m_cmdList->ResourceBarrier(1, &barrier);
        copied = true;
    }
    if (m_restoreDepthOnlyPass) m_restoreDepthOnlyPass();
    InvalidateDrawState();   // the host's restore may rebind anything
    return copied;
}

void D3D12GraphicsContext::StorageBarrier(
    const Engine::Graphics::IGraphicsBuffer* buffer)
{
    auto* native = dynamic_cast<D3D12GraphicsBuffer*>(
        const_cast<Engine::Graphics::IGraphicsBuffer*>(buffer));
    if (!m_cmdList || !native) return;
    RetainBuffer(native);
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    barrier.UAV.pResource = native->GetResource();
    m_cmdList->ResourceBarrier(1, &barrier);
    // In a compute pass the read transition waits for EndComputePass.
    if (m_inComputePass) { m_pendingReadTransitions.push_back(native); return; }
    TransitionComputeBuffer(m_cmdList, native,
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE |
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
}

namespace
{
// TransitionComputeBuffer's barrier appended to a list instead of issued.
void AppendComputeTransition(std::vector<D3D12_RESOURCE_BARRIER>& barriers,
    D3D12GraphicsBuffer* buffer, D3D12_RESOURCE_STATES destination)
{
    if (!buffer || buffer->GetResourceState() == destination) return;
    if (buffer->GetAccessMode() != Engine::Graphics::IGraphicsBuffer::AccessMode::Default) return;
    if (CoversRead(buffer->GetResourceState(), destination)) return;
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = buffer->GetResource();
    barrier.Transition.StateBefore = buffer->GetResourceState();
    barrier.Transition.StateAfter = destination;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barriers.push_back(barrier);
    buffer->SetResourceState(destination);
}
}

// The pass's outputs to unordered access and its read-only inputs to
// non-pixel shader resource, in one ResourceBarrier call. The per-dispatch
// SetComputeWriteBuffer / SetComputeReadBuffer then find each buffer in its
// state already and issue nothing; buffers both read and written in the pass
// keep their per-command transitions (the order inside the pass decides).
void D3D12GraphicsContext::PrepareComputePass(
    const Engine::Graphics::IGraphicsBuffer* const* writes, size_t writeCount,
    const Engine::Graphics::IGraphicsBuffer* const* reads, size_t readCount)
{
    if (!m_cmdList) return;
    thread_local std::vector<D3D12_RESOURCE_BARRIER> barriers;
    thread_local std::unordered_set<const Engine::Graphics::IGraphicsBuffer*> written;
    barriers.clear(); written.clear();
    for (size_t i = 0; i < writeCount; ++i)
    {
        auto* native = dynamic_cast<D3D12GraphicsBuffer*>(
            const_cast<Engine::Graphics::IGraphicsBuffer*>(writes[i]));
        if (!native || native->GetUsage() != Engine::Graphics::IGraphicsBuffer::Usage::StorageBuffer)
            continue;
        written.insert(writes[i]);
        AppendComputeTransition(barriers, native, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    }
    for (size_t i = 0; i < readCount; ++i)
    {
        if (written.count(reads[i])) continue;
        auto* native = dynamic_cast<D3D12GraphicsBuffer*>(
            const_cast<Engine::Graphics::IGraphicsBuffer*>(reads[i]));
        if (native)
            AppendComputeTransition(barriers, native, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    }
    if (!barriers.empty()) m_cmdList->ResourceBarrier(UINT(barriers.size()), barriers.data());
}

namespace
{
constexpr D3D12_RESOURCE_STATES StorageReadState =
    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE |
    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
// ENGINE_DX12_DEFER_COMPUTE_READS=0: storage barriers transition at once
// inside compute passes too (A/B).
bool DeferComputeReads()
{
    static const bool enabled = [] { const char* v = std::getenv("ENGINE_DX12_DEFER_COMPUTE_READS"); return !(v && v[0] == '0'); }();
    return enabled;
}
}

bool D3D12GraphicsContext::BeginComputePass()
{
    m_inComputePass = DeferComputeReads();
    m_pendingReadTransitions.clear();
    return true;
}

void D3D12GraphicsContext::EndComputePass()
{
    m_inComputePass = false;
    if (!m_cmdList || m_pendingReadTransitions.empty()) return;
    thread_local std::vector<D3D12_RESOURCE_BARRIER> barriers;
    barriers.clear();
    // A buffer read inside the pass after its barrier went to a read state
    // already; this widens it to the full read state like StorageBarrier.
    for (auto* buffer : m_pendingReadTransitions)
        AppendComputeTransition(barriers, buffer, StorageReadState);
    m_pendingReadTransitions.clear();
    if (!barriers.empty()) m_cmdList->ResourceBarrier(UINT(barriers.size()), barriers.data());
}

// Every buffer's UAV barrier and transition in one ResourceBarrier call; in a
// compute pass the transitions wait for EndComputePass.
void D3D12GraphicsContext::StorageBarriers(
    const Engine::Graphics::IGraphicsBuffer* const* buffers, size_t count)
{
    if (!m_cmdList || !count) return;
    thread_local std::vector<D3D12_RESOURCE_BARRIER> barriers;
    barriers.clear();
    for (size_t i = 0; i < count; ++i)
    {
        auto* native = dynamic_cast<D3D12GraphicsBuffer*>(
            const_cast<Engine::Graphics::IGraphicsBuffer*>(buffers[i]));
        if (!native) continue;
        RetainBuffer(native);
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        barrier.UAV.pResource = native->GetResource();
        barriers.push_back(barrier);
        // Repeats are harmless: EndComputePass skips a buffer already moved.
        if (m_inComputePass) m_pendingReadTransitions.push_back(native);
        else
            AppendComputeTransition(barriers, native, StorageReadState);
    }
    if (!barriers.empty()) m_cmdList->ResourceBarrier(UINT(barriers.size()), barriers.data());
}

// The sources' transitions to copy source in one call, the copies, and the
// transitions back in one more (CopyBuffer: two per copy).
void D3D12GraphicsContext::CopyBuffers(const BufferCopy* copies, size_t count)
{
    if (!m_cmdList || !count) return;
    struct Copy { D3D12GraphicsBuffer* src; D3D12GraphicsBuffer* dst; uint64_t size; };
    thread_local std::vector<Copy> valid;
    thread_local std::vector<std::pair<D3D12GraphicsBuffer*, D3D12_RESOURCE_STATES>> previous;
    thread_local std::vector<D3D12_RESOURCE_BARRIER> barriers;
    valid.clear(); previous.clear(); barriers.clear();
    for (size_t i = 0; i < count; ++i)
    {
        auto* src = dynamic_cast<D3D12GraphicsBuffer*>(
            const_cast<Engine::Graphics::IGraphicsBuffer*>(copies[i].source));
        auto* dst = dynamic_cast<D3D12GraphicsBuffer*>(copies[i].destination);
        if (!src || !dst || dst->GetAccessMode() != Engine::Graphics::IGraphicsBuffer::AccessMode::Readback)
            continue;
        const uint64_t size = copies[i].bytes ? copies[i].bytes : src->GetSize();
        if (!size || size > src->GetSize() || size > dst->GetSize()) continue;
        RetainBuffer(src);
        RetainBuffer(dst);
        // A source copied twice (a batch's counters and its monitor list)
        // returns to the state it had before the first copy.
        if (std::none_of(previous.begin(), previous.end(), [&](const auto& p) { return p.first == src; }))
            previous.emplace_back(src, src->GetResourceState());
        AppendComputeTransition(barriers, src, D3D12_RESOURCE_STATE_COPY_SOURCE);
        valid.push_back({src, dst, size});
    }
    if (!barriers.empty()) m_cmdList->ResourceBarrier(UINT(barriers.size()), barriers.data());
    for (const auto& copy : valid)
        m_cmdList->CopyBufferRegion(copy.dst->GetResource(), copy.dst->GetResourceOffset(),
            copy.src->GetResource(), copy.src->GetResourceOffset(), copy.size);
    barriers.clear();
    for (const auto& [buffer, state] : previous) AppendComputeTransition(barriers, buffer, state);
    if (!barriers.empty()) m_cmdList->ResourceBarrier(UINT(barriers.size()), barriers.data());
}

bool D3D12GraphicsContext::DrawInstancesIndirect(const Engine::Graphics::IGraphicsBuffer* buffer,
    uint64_t offset, bool indexed)
{
    const auto* native = dynamic_cast<const D3D12GraphicsBuffer*>(buffer);
    if (!m_cmdList || !native || offset + (indexed ? 20u : 16u) > buffer->GetSize()) return false;
    if(!m_indirectSignatures) return false;
    if (m_inComputePass) EndComputePass();   // a pass left open: its outputs readable
    RetainBuffer(native);
    MakeDrawReadable(m_cmdList, native, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
    if (!m_drawState.topology)
    {
        m_cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_drawState.topology = m_stateCache;
    }
    m_cmdList->ExecuteIndirect(m_indirectSignatures->signatures[indexed?1:0].Get(),1,native->GetResource(),
        native->GetResourceOffset()+offset,nullptr,0);
    return true;
}

bool D3D12GraphicsContext::CopyBuffer(
    const Engine::Graphics::IGraphicsBuffer* source,
    Engine::Graphics::IGraphicsBuffer* destination, uint64_t bytes)
{
    auto* src = dynamic_cast<D3D12GraphicsBuffer*>(
        const_cast<Engine::Graphics::IGraphicsBuffer*>(source));
    auto* dst = dynamic_cast<D3D12GraphicsBuffer*>(destination);
    if (!m_cmdList || !src || !dst || destination->GetAccessMode() !=
        Engine::Graphics::IGraphicsBuffer::AccessMode::Readback)
        return false;
    const uint64_t size = bytes ? bytes : source->GetSize();
    if (!size || size > source->GetSize() || size > destination->GetSize())
        return false;
    RetainBuffer(src);
    RetainBuffer(dst);
    const auto previous = src->GetResourceState();
    TransitionComputeBuffer(m_cmdList, src, D3D12_RESOURCE_STATE_COPY_SOURCE);
    m_cmdList->CopyBufferRegion(dst->GetResource(), dst->GetResourceOffset(),
        src->GetResource(), src->GetResourceOffset(), size);
    TransitionComputeBuffer(m_cmdList, src, previous);
    return true;
}

bool D3D12GraphicsContext::CopyBufferRegion(
    const Engine::Graphics::IGraphicsBuffer* source, uint64_t sourceOffset,
    Engine::Graphics::IGraphicsBuffer* destination, uint64_t destinationOffset, uint64_t bytes)
{
    auto* src = dynamic_cast<D3D12GraphicsBuffer*>(
        const_cast<Engine::Graphics::IGraphicsBuffer*>(source));
    auto* dst = dynamic_cast<D3D12GraphicsBuffer*>(destination);
    using Access = Engine::Graphics::IGraphicsBuffer::AccessMode;
    if (!m_cmdList || !src || !dst || !bytes ||
        source->GetAccessMode() != Access::Upload || destination->GetAccessMode() != Access::Default ||
        sourceOffset + bytes > source->GetSize() || destinationOffset + bytes > destination->GetSize())
        return false;
    RetainBuffer(src);
    RetainBuffer(dst);
    TransitionComputeBuffer(m_cmdList, dst, D3D12_RESOURCE_STATE_COPY_DEST);
    m_cmdList->CopyBufferRegion(dst->GetResource(), dst->GetResourceOffset() + destinationOffset,
        src->GetResource(), src->GetResourceOffset() + sourceOffset, bytes);
    TransitionComputeBuffer(m_cmdList, dst, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
    return true;
}

void D3D12GraphicsContext::SetTexture(uint32_t slot, const Engine::Graphics::IGraphicsTexture* texture)
{
    // Logical slots 12-15 are the terrain layer arrays and paint map (t27-t30).
    const bool terrainArray = slot >= 12 && slot <= 15;
    // Logical slots 24-26: the terrain virtual texture arrays (t31-t33).
    const bool virtualTextureArray = slot >= 24 && slot <= 26;
    if (!m_cmdList || (slot >= 12 && !terrainArray && !virtualTextureArray && (slot < 16 || slot >= 24)))
        return;
    const auto* nullTexture = terrainArray || virtualTextureArray
        ? m_nullArrayTexture.get() : m_nullTexture.get();
    const auto* nativeTexture = dynamic_cast<const D3D12GraphicsTexture*>(texture ? texture : nullTexture);
    if (!nativeTexture)
        return;
    RetainTexture(nativeTexture);
    // Textures share one heap: bind it once per context, not per texture
    // (each SetDescriptorHeaps can flush the driver's descriptor state). A
    // context's list sees other heaps only from post-processing's composition
    // (after the scene contexts) and the depth copy, which restores this one.
    if (nativeTexture->GetHeap() != m_boundTextureHeap)
    {
        ID3D12DescriptorHeap* heaps[] = { nativeTexture->GetHeap() };
        m_cmdList->SetDescriptorHeaps(1, heaps);
        m_boundTextureHeap = nativeTexture->GetHeap();
        InvalidateDrawTables();   // a heap change leaves the tables undefined
    }
    const uint32_t rootParameter = terrainArray ? slot + 16 : virtualTextureArray ? slot + 8 :
        slot == 10 ? 26 : slot == 11 ? 27 :
        slot >= 16 ? slot + 2 : slot == 6 ? 10 :
        (slot == 7 ? 13 : (slot == 8 ? 14 : (slot == 9 ? 17 : slot + 1)));
    const auto handle = nativeTexture->GetGpuHandle();
    if (m_stateCache && rootParameter < RootParameterCount)
    {
        if (m_drawState.tables[rootParameter] == handle.ptr) return;
        m_drawState.tables[rootParameter] = handle.ptr;
    }
    m_cmdList->SetGraphicsRootDescriptorTable(rootParameter, handle);
}

bool D3D12GraphicsContext::BeginDepthOnlyPass(
    const Engine::Graphics::IGraphicsTexture* texture, float clearDepth)
{
    if (!m_cmdList || m_activeDepthTarget) return false;
    if (m_inComputePass) EndComputePass();   // a pass left open: its outputs readable
    auto* depth = dynamic_cast<D3D12GraphicsTexture*>(
        const_cast<Engine::Graphics::IGraphicsTexture*>(texture));
    if (!depth || !depth->IsDepthTarget()) return false;
    RetainTexture(depth);
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = static_cast<ID3D12Resource*>(depth->GetNativeHandle());
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    m_cmdList->ResourceBarrier(1, &barrier);
    const auto dsv = depth->GetDsvHandle();
    m_cmdList->OMSetRenderTargets(0, nullptr, FALSE, &dsv);
    if (clearDepth >= 0.f)
        m_cmdList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH,
            clearDepth, 0, 0, nullptr);
    m_activeDepthTarget = depth;
    InvalidateDrawState();
    return true;
}

void D3D12GraphicsContext::ClearDepthRectangle(const ScissorRect& rect,float depth)
{
    if(!m_cmdList || !m_activeDepthTarget || rect.left>=rect.right || rect.top>=rect.bottom) return;
    const D3D12_RECT area{rect.left,rect.top,rect.right,rect.bottom};
    m_cmdList->ClearDepthStencilView(m_activeDepthTarget->GetDsvHandle(),
        D3D12_CLEAR_FLAG_DEPTH,depth,0,1,&area);
}

void D3D12GraphicsContext::EndDepthOnlyPass()
{
    if (!m_cmdList || !m_activeDepthTarget) return;
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = static_cast<ID3D12Resource*>(
        m_activeDepthTarget->GetNativeHandle());
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    m_cmdList->ResourceBarrier(1, &barrier);
    m_activeDepthTarget = nullptr;
    if(m_restoreDepthOnlyPass) m_restoreDepthOnlyPass();
    InvalidateDrawState();   // the host's restore may rebind anything
}

bool D3D12GraphicsContext::BeginColorPass(const Engine::Graphics::IGraphicsTexture* const* targets,
    uint32_t count, uint32_t slice, const Engine::Graphics::IGraphicsTexture* depthTexture)
{
    if (!m_cmdList || m_activeDepthTarget || m_activeColorCount || !targets || !count || count > 4)
        return false;
    if (m_inComputePass) EndComputePass();   // a pass left open: its outputs readable
    std::array<D3D12GraphicsTexture*, 4> colors{};
    for (uint32_t i = 0; i < count; ++i)
    {
        colors[i] = dynamic_cast<D3D12GraphicsTexture*>(const_cast<Engine::Graphics::IGraphicsTexture*>(targets[i]));
        if (!colors[i] || !colors[i]->IsColorTarget() || slice >= colors[i]->GetRenderTargetSlices())
            return false;
    }
    auto* depth = depthTexture ? dynamic_cast<D3D12GraphicsTexture*>(
        const_cast<Engine::Graphics::IGraphicsTexture*>(depthTexture)) : nullptr;
    if (depthTexture && (!depth || !depth->IsDepthTarget())) return false;
    std::array<D3D12_RESOURCE_BARRIER, 5> barriers{};
    std::array<D3D12_CPU_DESCRIPTOR_HANDLE, 4> rtvs{};
    uint32_t barrierCount = 0;
    for (uint32_t i = 0; i < count; ++i)
    {
        RetainTexture(colors[i]);
        auto& barrier = barriers[barrierCount++];
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = static_cast<ID3D12Resource*>(colors[i]->GetNativeHandle());
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        rtvs[i] = colors[i]->GetRtvHandle(slice);
    }
    if (depth)
    {
        RetainTexture(depth);
        auto& barrier = barriers[barrierCount++];
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = static_cast<ID3D12Resource*>(depth->GetNativeHandle());
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    }
    m_cmdList->ResourceBarrier(barrierCount, barriers.data());
    const auto dsv = depth ? depth->GetDsvHandle() : D3D12_CPU_DESCRIPTOR_HANDLE{};
    m_cmdList->OMSetRenderTargets(count, rtvs.data(), FALSE, depth ? &dsv : nullptr);
    m_activeColorTargets = colors;
    m_activeColorCount = count;
    m_activeColorSlice = slice;
    m_activeColorDepth = depth;
    InvalidateDrawState();
    return true;
}

void D3D12GraphicsContext::ClearColorPassRectangle(const ScissorRect& rect, const float* color, float depth)
{
    if (!m_cmdList || !m_activeColorCount || rect.left >= rect.right || rect.top >= rect.bottom) return;
    const D3D12_RECT area{rect.left, rect.top, rect.right, rect.bottom};
    if (color)
        for (uint32_t i = 0; i < m_activeColorCount; ++i)
            m_cmdList->ClearRenderTargetView(m_activeColorTargets[i]->GetRtvHandle(m_activeColorSlice),
                color, 1, &area);
    if (m_activeColorDepth)
        m_cmdList->ClearDepthStencilView(m_activeColorDepth->GetDsvHandle(), D3D12_CLEAR_FLAG_DEPTH,
            depth, 0, 1, &area);
}

void D3D12GraphicsContext::EndColorPass()
{
    if (!m_cmdList || !m_activeColorCount) return;
    std::array<D3D12_RESOURCE_BARRIER, 5> barriers{};
    uint32_t barrierCount = 0;
    for (uint32_t i = 0; i < m_activeColorCount; ++i)
    {
        auto& barrier = barriers[barrierCount++];
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = static_cast<ID3D12Resource*>(m_activeColorTargets[i]->GetNativeHandle());
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    }
    if (m_activeColorDepth)
    {
        auto& barrier = barriers[barrierCount++];
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = static_cast<ID3D12Resource*>(m_activeColorDepth->GetNativeHandle());
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    }
    m_cmdList->ResourceBarrier(barrierCount, barriers.data());
    m_activeColorTargets = {};
    m_activeColorCount = 0;
    m_activeColorDepth = nullptr;
    if (m_restoreDepthOnlyPass) m_restoreDepthOnlyPass();
    InvalidateDrawState();   // the host's restore may rebind anything
}

void D3D12GraphicsContext::SetStencilReference(uint32_t reference)
{
    if (m_cmdList)
        m_cmdList->OMSetStencilRef(reference);
}

void D3D12GraphicsContext::SetViewport(const Viewport& vp)
{
    if (!m_cmdList) return;

    D3D12_VIEWPORT viewport{};
    viewport.TopLeftX = vp.x;
    viewport.TopLeftY = vp.y;
    viewport.Width = vp.width;
    viewport.Height = vp.height;
    viewport.MinDepth = vp.minDepth;
    viewport.MaxDepth = vp.maxDepth;

    m_cmdList->RSSetViewports(1, &viewport);
}

void D3D12GraphicsContext::SetScissorRect(const ScissorRect& rect)
{
    if (!m_cmdList) return;

    D3D12_RECT scissorRect{};
    scissorRect.left = rect.left;
    scissorRect.top = rect.top;
    scissorRect.right = rect.right;
    scissorRect.bottom = rect.bottom;

    m_cmdList->RSSetScissorRects(1, &scissorRect);
}

void D3D12GraphicsContext::Clear(float r, float g, float b, float a, float depth)
{
    (void)r;
    (void)g;
    (void)b;
    (void)a;
    (void)depth;
    // This would typically clear the current render target
    // Implementation depends on having RTV/DSV descriptors
    // For now, this is a placeholder
}

void D3D12GraphicsContext::DrawInstanced(
    uint32_t vertexCountPerInstance,
    uint32_t instanceCount,
    uint32_t startVertexLocation,
    uint32_t startInstanceLocation)
{
    if (!m_cmdList) return;
    if (m_inComputePass) EndComputePass();   // a pass left open: its outputs readable
    // D3D12 requires primitive topology to be set before drawing
    if (!m_drawState.topology)
    {
        m_cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_drawState.topology = m_stateCache;
    }
    m_cmdList->DrawInstanced(vertexCountPerInstance, instanceCount, startVertexLocation, startInstanceLocation);
}

void D3D12GraphicsContext::DrawIndexedInstanced(
    uint32_t indexCountPerInstance,
    uint32_t instanceCount,
    uint32_t startIndexLocation,
    int32_t baseVertexLocation,
    uint32_t startInstanceLocation)
{
    if (!m_cmdList) return;
    if (m_inComputePass) EndComputePass();   // a pass left open: its outputs readable
    if (!m_drawState.topology)
    {
        m_cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_drawState.topology = m_stateCache;
    }
    m_cmdList->DrawIndexedInstanced(indexCountPerInstance, instanceCount, startIndexLocation, baseVertexLocation, startInstanceLocation);
}

void D3D12GraphicsContext::TransitionResource(void* resource, ResourceState stateBefore, ResourceState stateAfter)
{
    if (!resource || !m_cmdList) return;

    auto* d3dResource = static_cast<ID3D12Resource*>(resource);
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = d3dResource;
    barrier.Transition.StateBefore = ConvertResourceState(stateBefore);
    barrier.Transition.StateAfter = ConvertResourceState(stateAfter);
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;

    m_cmdList->ResourceBarrier(1, &barrier);
}

D3D12_RESOURCE_STATES D3D12GraphicsContext::ConvertResourceState(ResourceState state) const
{
    switch (state)
    {
        case ResourceState::Common: return D3D12_RESOURCE_STATE_COMMON;
        case ResourceState::VertexAndConstantBuffer: return D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
        case ResourceState::IndexBuffer: return D3D12_RESOURCE_STATE_INDEX_BUFFER;
        case ResourceState::RenderTarget: return D3D12_RESOURCE_STATE_RENDER_TARGET;
        case ResourceState::UnorderedAccess: return D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        case ResourceState::DepthWrite: return D3D12_RESOURCE_STATE_DEPTH_WRITE;
        case ResourceState::DepthRead: return D3D12_RESOURCE_STATE_DEPTH_READ;
        case ResourceState::ShaderResource: return D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        case ResourceState::StreamOut: return D3D12_RESOURCE_STATE_STREAM_OUT;
        case ResourceState::IndirectArgument: return D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
        case ResourceState::CopyDest: return D3D12_RESOURCE_STATE_COPY_DEST;
        case ResourceState::CopySrc: return D3D12_RESOURCE_STATE_COPY_SOURCE;
        case ResourceState::Present: return D3D12_RESOURCE_STATE_PRESENT;
        default: return D3D12_RESOURCE_STATE_COMMON;
    }
}

// ---------------------------------------------------------------------------
// D3D12GraphicsContextFactory
// ---------------------------------------------------------------------------

D3D12GraphicsContextFactory::D3D12GraphicsContextFactory(
    ID3D12Device* device,
    ID3D12CommandQueue* commandQueue,
    ID3D12RootSignature* rootSignature,
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> nullTexture,
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> nullArrayTexture)
    : m_device(device), m_commandQueue(commandQueue), m_rootSignature(rootSignature),
      m_occlusionState(std::make_shared<D3D12OcclusionQueryState>(device)),
      m_gpuTimings(std::make_shared<D3D12GpuTimingState>(device, commandQueue)),
      m_indirectSignatures(std::make_shared<D3D12IndirectSignatures>(device)),
      m_nullTexture(std::move(nullTexture)),
      m_nullArrayTexture(std::move(nullArrayTexture))
{
    // Create command allocator
    HRESULT hr = device->CreateCommandAllocator(
        D3D12_COMMAND_LIST_TYPE_DIRECT,
        IID_PPV_ARGS(&m_cmdAllocator));
    
    if (FAILED(hr))
        throw std::runtime_error("Failed to create D3D12 command allocator");

    // Create command list
    hr = device->CreateCommandList(
        0,
        D3D12_COMMAND_LIST_TYPE_DIRECT,
        m_cmdAllocator.Get(),
        nullptr,
        IID_PPV_ARGS(&m_cmdList));
    
    if (FAILED(hr))
        throw std::runtime_error("Failed to create D3D12 command list");
}

std::unique_ptr<Engine::Graphics::IGraphicsContext> D3D12GraphicsContextFactory::CreateContext()
{
    // Use the externally-supplied command list if one was set via SetCommandBuffer,
    // otherwise fall back to the factory's own command list.
    auto* list = m_externalCmdList ? m_externalCmdList : m_cmdList.Get();
    auto result = std::make_unique<D3D12GraphicsContext>(
        list, m_rootSignature, m_occlusionState, m_gpuTimings, m_indirectSignatures, m_nullTexture, m_nullArrayTexture);
    result->SetTextureOwners(m_textureOwners);
    result->SetBufferOwners(m_bufferOwners);
    result->SetSceneDepth(m_sceneDepth.load());
    result->SetSceneColor(m_sceneColor.load(), m_sceneColorResolved.load());
    return result;
}

std::unique_ptr<Engine::Graphics::IGraphicsContext> D3D12GraphicsContextFactory::CreateContextForCommandBuffer(void* commandBuffer)
{
    if (!commandBuffer) return nullptr;
    auto result = std::make_unique<D3D12GraphicsContext>(
        static_cast<ID3D12GraphicsCommandList*>(commandBuffer), m_rootSignature,
        m_occlusionState, m_gpuTimings, m_indirectSignatures, m_nullTexture, m_nullArrayTexture);
    result->SetTextureOwners(m_textureOwners);
    result->SetBufferOwners(m_bufferOwners);
    result->SetSceneDepth(m_sceneDepth.load());
    result->SetSceneColor(m_sceneColor.load(), m_sceneColorResolved.load());
    return result;
}

void D3D12GraphicsContextFactory::SetCommandBuffer(void* cmd)
{
    m_externalCmdList = static_cast<ID3D12GraphicsCommandList*>(cmd);
}

void D3D12GraphicsContextFactory::PrepareFrame(uint32_t frameSlot)
{
    PrepareRecordingFrame(frameSlot);
    PrepareReplayFrame(frameSlot);
}

// The slot and serial the scene renderer records against (its per-slot
// upload rings and readbacks): the caller has waited for the GPU to finish
// the frame that last recorded into this slot.
void D3D12GraphicsContextFactory::PrepareRecordingFrame(uint32_t frameSlot)
{
    m_preparedFrameSlot.store(frameSlot);
    ++m_preparedFrameSerial;
}

// Resource owners, occlusion queries and GPU timings of the replay into the
// frame's command list. On the replaying thread, after its back-buffer
// slot's fence wait.
void D3D12GraphicsContextFactory::PrepareReplayFrame(uint32_t frameSlot)
{
    m_textureOwners->Prepare(frameSlot);
    m_bufferOwners->Prepare(frameSlot);
    if (m_occlusionState) m_occlusionState->Prepare(frameSlot);
    if (m_gpuTimings) m_gpuTimings->Prepare(frameSlot);
}

void D3D12GraphicsContextFactory::StartFrameTiming(ID3D12GraphicsCommandList* list)
{ if (m_gpuTimings) m_gpuTimings->StartFrame(list); }

void D3D12GraphicsContextFactory::FinalizeFrame()
{ if (m_gpuTimings) m_gpuTimings->Finalize(m_externalCmdList ? m_externalCmdList : m_cmdList.Get()); }
Engine::Graphics::FrameTimingTelemetry D3D12GraphicsContextFactory::GetFrameTimingTelemetry() const
{ return m_gpuTimings ? m_gpuTimings->telemetry : Engine::Graphics::FrameTimingTelemetry{}; }
}

namespace Engine::Renderers
{
namespace
{
// One debug texture readback at a time (ENGINE_SHADOW_DUMP), shared by the
// contexts: the copy is recorded on one frame's command list and mapped once
// enough frames have passed that its fence has surely completed.
struct TextureReadback
{
    Microsoft::WRL::ComPtr<ID3D12Resource> buffer;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    uint32_t width = 0, height = 0;
    uint32_t waits = 0;
    bool pending = false;
};
TextureReadback& Readback()
{
    static TextureReadback readback;
    return readback;
}
}

bool D3D12GraphicsContext::RequestTextureReadback(const Engine::Graphics::IGraphicsTexture* texture)
{
    auto& readback = Readback();
    if (readback.pending || !texture || !m_cmdList) return false;
    auto* resource = static_cast<ID3D12Resource*>(texture->GetNativeHandle());
    if (!resource) return false;
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    if (FAILED(m_cmdList->GetDevice(IID_PPV_ARGS(&device)))) return false;
    const auto desc = resource->GetDesc();
    UINT64 bytes = 0;
    device->GetCopyableFootprints(&desc, 0, 1, 0, &readback.footprint, nullptr, nullptr, &bytes);
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC buffer{};
    buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    buffer.Width = bytes;
    buffer.Height = 1;
    buffer.DepthOrArraySize = 1;
    buffer.MipLevels = 1;
    buffer.SampleDesc.Count = 1;
    buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    readback.buffer.Reset();
    if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback.buffer))))
        return false;
    // Depth targets rest as shader resources between their passes.
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    m_cmdList->ResourceBarrier(1, &barrier);
    D3D12_TEXTURE_COPY_LOCATION source{};
    source.pResource = resource;
    source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    source.SubresourceIndex = 0;
    D3D12_TEXTURE_COPY_LOCATION destination{};
    destination.pResource = readback.buffer.Get();
    destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    destination.PlacedFootprint = readback.footprint;
    m_cmdList->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
    m_cmdList->ResourceBarrier(1, &barrier);
    readback.width = static_cast<uint32_t>(desc.Width);
    readback.height = desc.Height;
    readback.waits = 0;
    readback.pending = true;
    return true;
}

bool D3D12GraphicsContext::TakeTextureReadback(std::vector<uint8_t>& bytes, uint32_t& width,
    uint32_t& height, uint32_t& rowPitch)
{
    auto& readback = Readback();
    // Frames in flight are fenced well within eight frames.
    if (!readback.pending || ++readback.waits < 8) return false;
    readback.pending = false;
    const auto& footprint = readback.footprint.Footprint;
    const size_t size = size_t(footprint.RowPitch) * footprint.Height;
    void* mapped = nullptr;
    const D3D12_RANGE range{0, size};
    if (FAILED(readback.buffer->Map(0, &range, &mapped)) || !mapped) return false;
    bytes.assign(static_cast<const uint8_t*>(mapped), static_cast<const uint8_t*>(mapped) + size);
    const D3D12_RANGE none{0, 0};
    readback.buffer->Unmap(0, &none);
    readback.buffer.Reset();
    width = readback.width;
    height = readback.height;
    rowPitch = footprint.RowPitch;
    return true;
}
}
