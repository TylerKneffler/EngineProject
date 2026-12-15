#include "Core/Renderers/DX12/DX12GraphicsBuffer.h"
#include "Core/Renderers/DX12/DX12QueueMutex.h"
#include "Core/Renderers/DX12/DX12DredDiagnostics.h"
#include "Core/Serialization/PrefabLoadProfile.h"
#include <cstring>
#include <cstdlib>
#include <stdexcept>
#include <sstream>
#include <fstream>
#include <atomic>
#include <mutex>

namespace Engine::Renderers
{
namespace
{
void LogD3D12BufferAddress(ID3D12Resource* resource,
    Engine::Graphics::IGraphicsBuffer::Usage usage,
    Engine::Graphics::IGraphicsBuffer::AccessMode access,
    uint64_t sizeBytes)
{
    if (!IsGraphicsDebugLayerEnabled())
        return;

    static std::atomic<uint64_t> nextId{1};
    static std::mutex logMutex;
    const uint64_t id = nextId.fetch_add(1, std::memory_order_relaxed);
    std::ostringstream name;
    name << "EngineBuffer#" << id << " bytes=" << sizeBytes
        << " usage=" << static_cast<int>(usage)
        << " access=" << static_cast<int>(access);
    const std::string label = name.str();
    std::wstring wideLabel(label.begin(), label.end());
    resource->SetName(wideLabel.c_str());
    std::lock_guard lock(logMutex);
    std::ofstream log("dx12-buffer-addresses.log", std::ios::app);
    if (log)
        log << "id=" << id << " gpuVA=0x" << std::hex
            << resource->GetGPUVirtualAddress() << std::dec
            << " bytes=" << sizeBytes
            << " usage=" << static_cast<int>(usage)
            << " access=" << static_cast<int>(access) << '\n';
}
}

D3D12GraphicsBuffer::D3D12GraphicsBuffer(
    Microsoft::WRL::ComPtr<ID3D12Resource> resource,
    Usage usage,
    AccessMode access,
    uint64_t size)
    : m_resource(resource), m_usage(usage), m_access(access), m_size(size)
{
    if (m_resource)
        m_gpuAddress = m_resource->GetGPUVirtualAddress();
}

D3D12GraphicsBuffer::D3D12GraphicsBuffer(std::shared_ptr<D3D12BufferArena> arena,
    const D3D12BufferArena::Range& range, Usage usage, AccessMode access, uint64_t size)
    : m_resource(range.chunk->resource), m_usage(usage), m_access(access), m_size(size),
      m_arena(std::move(arena)), m_arenaRange(range)
{
    m_gpuAddress = m_resource->GetGPUVirtualAddress() + range.offset;
    m_state = &range.chunk->state;
}

D3D12GraphicsBuffer::~D3D12GraphicsBuffer()
{
    if (m_arena)
    {
        // The chunk stays mapped; only the range goes back.
        m_arena->Free(m_arenaRange);
        return;
    }
    if (m_mappedData)
        Unmap();
    if (m_recycler && m_resource)
        m_recycler->Give(m_recycleHeap, m_recycleUav, m_recycleCapacity, std::move(m_resource),
            m_recyclePlaced);
}

bool D3D12BufferRecycler::Take(D3D12_HEAP_TYPE heap, bool uav, uint64_t capacity,
    Microsoft::WRL::ComPtr<ID3D12Resource>& resource, bool& placed)
{
    // Two frames in flight; a few more for contexts outside the frame owners.
    constexpr uint64_t SettleFrames = 4;
    const uint64_t now = D3D12FrameGenerations().load(std::memory_order_relaxed);
    std::lock_guard lock(m_mutex);
    const auto found = m_buckets.find(Key(heap, uav, capacity));
    if (found == m_buckets.end()) return false;
    auto& entries = found->second;
    for (size_t i = 0; i < entries.size(); ++i)   // oldest first
    {
        auto& entry = entries[i];
        if (entry.released + SettleFrames > now) break;
        // Only the pool's reference left: no frame owner still keeps it.
        entry.resource->AddRef();
        if (entry.resource->Release() != 1) continue;
        resource = std::move(entry.resource);
        placed = entry.placed;
        if (!placed) m_pooledBytes -= capacity;
        entries.erase(entries.begin() + i);
        return true;
    }
    return false;
}

void D3D12BufferRecycler::Give(D3D12_HEAP_TYPE heap, bool uav, uint64_t capacity,
    Microsoft::WRL::ComPtr<ID3D12Resource> resource, bool placed)
{
    std::lock_guard lock(m_mutex);
    if (m_closed) return;
    auto& entries = m_buckets[Key(heap, uav, capacity)];
    // Placed resources are always kept (their heap range is never reused by
    // another resource); committed ones within the pool's bounds.
    if (!placed && (m_pooledBytes + capacity > MaxPooledBytes || entries.size() >= MaxPerBucket)) return;
    entries.push_back({std::move(resource), D3D12FrameGenerations().load(std::memory_order_relaxed), placed});
    if (!placed) m_pooledBytes += capacity;
}

Microsoft::WRL::ComPtr<ID3D12Resource> D3D12BufferRecycler::CreatePlaced(ID3D12Device* device,
    D3D12_HEAP_TYPE heapType, const D3D12_RESOURCE_DESC& desc, D3D12_RESOURCE_STATES state)
{
    // Buffers are placed at 64 KB boundaries.
    constexpr uint64_t Alignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
    const uint64_t bytes = (desc.Width + Alignment - 1) / Alignment * Alignment;
    if (!device || bytes > HeapBytes) return nullptr;
    std::lock_guard lock(m_placedMutex);
    if (m_closed) return nullptr;
    auto& placed = m_placed[int(heapType)];
    if (placed.failed) return nullptr;
    if (placed.used + bytes > HeapBytes)
    {
        if ((placed.heaps.size() + 1) * HeapBytes > MaxHeapBytesPerType) return nullptr;
        D3D12_HEAP_DESC heapDesc{};
        heapDesc.SizeInBytes = HeapBytes;
        heapDesc.Properties.Type = heapType;
        heapDesc.Alignment = Alignment;
        heapDesc.Flags = D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS;
        Microsoft::WRL::ComPtr<ID3D12Heap> heap;
        if (FAILED(device->CreateHeap(&heapDesc, IID_PPV_ARGS(&heap))))
        {
            placed.failed = true;
            return nullptr;
        }
        placed.heaps.push_back(std::move(heap));
        placed.used = 0;
    }
    Microsoft::WRL::ComPtr<ID3D12Resource> resource;
    if (FAILED(device->CreatePlacedResource(placed.heaps.back().Get(), placed.used, &desc, state,
        nullptr, IID_PPV_ARGS(&resource))))
        return nullptr;
    placed.used += bytes;
    return resource;
}

void D3D12BufferRecycler::Clear()
{
    std::lock_guard lock(m_mutex);
    m_buckets.clear();
    m_pooledBytes = 0;
    m_closed = true;
}

bool D3D12BufferArena::Allocate(ID3D12Device* device, uint64_t bytes, Range& range)
{
    if (!device || !bytes || bytes > m_maxBytes) return false;
    uint64_t capacity = MinBytes;
    while (capacity < bytes) capacity *= 2;
    const uint32_t sizeClass = ClassOf(capacity);
    const uint64_t now = D3D12FrameGenerations().load(std::memory_order_relaxed);
    std::lock_guard lock(m_mutex);
    if (m_free.size() <= sizeClass) m_free.resize(size_t(sizeClass) + 1);
    auto& released = m_free[sizeClass];
    // ENGINE_DX12_ARENA_SETTLE (debugging): generations before a range is reused.
    static const uint64_t settle = []
    {
        const char* value = std::getenv("ENGINE_DX12_ARENA_SETTLE");
        return value ? uint64_t(std::max(1, std::atoi(value))) : FreeSettleFrames;
    }();
    if (!released.empty() && released.front().generation + settle <= now)
    {
        range = released.front().range;
        released.erase(released.begin());
        return true;
    }
    if (m_failed) return false;
    if (m_chunks.empty() || m_chunks.back()->used + capacity > m_chunkBytes)
    {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = m_heap;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = m_chunkBytes;
        if (m_uav) desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        desc.Height = 1;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        auto chunk = std::make_unique<Chunk>();
        D3D12_RANGE noRead{0, 0};
        if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, m_state, nullptr,
                IID_PPV_ARGS(&chunk->resource))) ||
            (m_heap != D3D12_HEAP_TYPE_DEFAULT &&
             FAILED(chunk->resource->Map(0, m_heap == D3D12_HEAP_TYPE_READBACK ? nullptr : &noRead,
                reinterpret_cast<void**>(&chunk->mapped)))))
        {
            m_failed = true;
            return false;
        }
        chunk->state = m_state;
        m_chunks.push_back(std::move(chunk));
    }
    auto& chunk = *m_chunks.back();
    range.chunk = &chunk;
    range.offset = chunk.used;
    range.capacity = capacity;
    chunk.used += capacity;
    return true;
}

void D3D12BufferArena::Free(const Range& range)
{
    if (!range.chunk) return;
    std::lock_guard lock(m_mutex);
    const uint32_t sizeClass = ClassOf(range.capacity);
    if (m_free.size() <= sizeClass) m_free.resize(size_t(sizeClass) + 1);
    m_free[sizeClass].push_back({range, D3D12FrameGenerations().load(std::memory_order_relaxed)});
}

void* D3D12GraphicsBuffer::Map()
{
    if (m_arena) return m_arenaRange.chunk->mapped + m_arenaRange.offset;
    if (m_mappedData)
        return m_mappedData;  // Already mapped

    if (m_access == AccessMode::Default)
        throw std::runtime_error("Cannot map a Default access buffer");

    D3D12_RANGE readRange = m_access == AccessMode::Readback
        ? D3D12_RANGE{ 0, static_cast<SIZE_T>(m_size) }
        : D3D12_RANGE{ 0, 0 };
    HRESULT hr = m_resource->Map(0, &readRange, &m_mappedData);
    if (FAILED(hr))
    {
        Engine::Renderers::ReportGpuFailure("buffer Map");
        throw std::runtime_error("Failed to map D3D12 buffer");
    }

    return m_mappedData;
}

void D3D12GraphicsBuffer::Unmap()
{
    if (m_arena) return;   // chunks stay mapped
    if (m_mappedData)
    {
        m_resource->Unmap(0, nullptr);
        m_mappedData = nullptr;
    }
}

// ---------------------------------------------------------------------------
// D3D12BufferFactory::CreateBuffer
// ---------------------------------------------------------------------------

std::unique_ptr<Engine::Graphics::IGraphicsBuffer> D3D12BufferFactory::CreateBuffer(
    Engine::Graphics::IGraphicsBuffer::Usage usage,
    Engine::Graphics::IGraphicsBuffer::AccessMode access,
    uint64_t sizeBytes,
    const void* initialData, uint32_t elementStride)
{
    D3D12_HEAP_TYPE heapType = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_STATES initialState = D3D12_RESOURCE_STATE_COMMON;

    // Determine heap type based on access mode
    switch (access)
    {
        case Engine::Graphics::IGraphicsBuffer::AccessMode::Default:
            heapType = D3D12_HEAP_TYPE_DEFAULT;
            break;
        case Engine::Graphics::IGraphicsBuffer::AccessMode::Upload:
            heapType = D3D12_HEAP_TYPE_UPLOAD;
            initialState = D3D12_RESOURCE_STATE_GENERIC_READ;
            break;
        case Engine::Graphics::IGraphicsBuffer::AccessMode::Readback:
            heapType = D3D12_HEAP_TYPE_READBACK;
            initialState = D3D12_RESOURCE_STATE_COPY_DEST;
            break;
    }

    // D3D12 buffers are created in COMMON regardless of the requested
    // InitialState. Keep the tracker in COMMON as well; the first binding
    // then emits an explicit transition to vertex/index/SRV/UAV state.
    if (access == Engine::Graphics::IGraphicsBuffer::AccessMode::Default)
        initialState = D3D12_RESOURCE_STATE_COMMON;

    D3D12_HEAP_PROPERTIES heapProps{};
    heapProps.Type = heapType;

    D3D12_RESOURCE_DESC bufDesc{};
    bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    bufDesc.Width = sizeBytes;
    bufDesc.Height = 1;
    bufDesc.DepthOrArraySize = 1;
    bufDesc.MipLevels = 1;
    bufDesc.Format = DXGI_FORMAT_UNKNOWN;
    bufDesc.SampleDesc.Count = 1;
    bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (usage == Engine::Graphics::IGraphicsBuffer::Usage::StorageBuffer &&
        access == Engine::Graphics::IGraphicsBuffer::AccessMode::Default)
        bufDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    // Small upload/readback buffers: arena ranges (D3D12BufferArena);
    // ENGINE_DX12_BUFFER_ARENA=0 for A/B.
    static const bool arenas = []
    {
        const char* value = std::getenv("ENGINE_DX12_BUFFER_ARENA");
        return !value || std::strcmp(value, "0") != 0;
    }();
    if (arenas && sizeBytes && sizeBytes <= D3D12BufferArena::MaxBytes &&
        (access == Engine::Graphics::IGraphicsBuffer::AccessMode::Upload ||
         access == Engine::Graphics::IGraphicsBuffer::AccessMode::Readback))
    {
        auto& arena = access == Engine::Graphics::IGraphicsBuffer::AccessMode::Upload
            ? m_uploadArena : m_readbackArena;
        D3D12BufferArena::Range range;
        if (arena->Allocate(m_device, sizeBytes, range))
        {
            auto buffer = std::make_unique<D3D12GraphicsBuffer>(arena, range, usage, access, sizeBytes);
            buffer->SetElementStride(elementStride);
            if (initialData && access == Engine::Graphics::IGraphicsBuffer::AccessMode::Upload)
                std::memcpy(buffer->Map(), initialData, sizeBytes);
            return buffer;
        }
    }

    // Recycled resources (D3D12BufferRecycler); ENGINE_DX12_RECYCLE_BUFFERS=0 for A/B.
    static const bool recycle = []
    {
        const char* value = std::getenv("ENGINE_DX12_RECYCLE_BUFFERS");
        return !value || std::strcmp(value, "0") != 0;
    }();
    const bool uav = (bufDesc.Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS) != 0;
    const bool pooled = recycle && sizeBytes && sizeBytes <= D3D12BufferRecycler::MaxBytes;
    const uint64_t capacity = pooled ? D3D12BufferRecycler::Capacity(sizeBytes) : sizeBytes;
    bufDesc.Width = capacity;

    Microsoft::WRL::ComPtr<ID3D12Resource> resource;
    if (pooled)
    {
        // Buffers decay to COMMON once the command lists using them complete
        // (and upload/readback heaps keep their one state), so a settled
        // resource starts in the same state as a new one.
        bool placed = false;
        if (m_recycler->Take(heapType, uav, capacity, resource, placed))
        {
            auto buffer = std::make_unique<D3D12GraphicsBuffer>(resource, usage, access, sizeBytes);
            buffer->SetResourceState(initialState);
            buffer->SetElementStride(elementStride);
            buffer->SetRecycler(m_recycler, heapType, uav, capacity, placed);
            if (initialData && access == Engine::Graphics::IGraphicsBuffer::AccessMode::Upload)
            {
                void* mapped = buffer->Map();
                memcpy(mapped, initialData, sizeBytes);
                buffer->Unmap();
            }
            return buffer;
        }
    }
    // ENGINE_DX12_PLACED_BUFFERS=0: committed resources only (A/B).
    static const bool placedBuffers = []
    {
        const char* value = std::getenv("ENGINE_DX12_PLACED_BUFFERS");
        return !value || std::strcmp(value, "0") != 0;
    }();
    const bool placed = pooled && placedBuffers &&
        (resource = m_recycler->CreatePlaced(m_device, heapType, bufDesc, initialState)) != nullptr;
    HRESULT hr = placed ? S_OK : m_device->CreateCommittedResource(
        &heapProps,
        D3D12_HEAP_FLAG_NONE,
        &bufDesc,
        initialState,
        nullptr,
        IID_PPV_ARGS(&resource));

    if (FAILED(hr))
    {
        std::ostringstream message;
        message << "Failed to create D3D12 buffer: HRESULT=0x"
            << std::hex << static_cast<unsigned long>(hr) << std::dec
            << ", bytes=" << sizeBytes
            << ", usage=" << static_cast<int>(usage)
            << ", access=" << static_cast<int>(access)
            << ", stride=" << elementStride;
        const HRESULT removedReason = m_device->GetDeviceRemovedReason();
        if (FAILED(removedReason))
            message << ", deviceRemovedReason=0x" << std::hex
                << static_cast<unsigned long>(removedReason);
        AppendDredDiagnostics(m_device, message);
        OutputDebugStringA((message.str() + "\n").c_str());
        // Preserve allocation diagnostics even when the editor exits without
        // an attached debugger or a visible console.
        std::ofstream log("dx12-buffer-error.log", std::ios::app);
        if (log) log << message.str() << std::endl;
        throw std::runtime_error(message.str());
    }

    auto buffer = std::make_unique<D3D12GraphicsBuffer>(resource, usage, access, sizeBytes);
    LogD3D12BufferAddress(resource.Get(), usage, access, sizeBytes);
    buffer->SetResourceState(initialState);
    buffer->SetElementStride(elementStride);
    if (pooled)
        buffer->SetRecycler(m_recycler, heapType, uav, capacity, placed);

    // If initial data provided, copy it
    if (initialData && access == Engine::Graphics::IGraphicsBuffer::AccessMode::Upload)
    {
        void* mapped = buffer->Map();
        memcpy(mapped, initialData, sizeBytes);
        buffer->Unmap();
    }

    return buffer;
}

std::unique_ptr<Engine::Graphics::IGraphicsBuffer> D3D12BufferFactory::CreateArenaStorageBuffer(
    ArenaRole role, uint64_t sizeBytes, uint32_t elementStride)
{
    using Buffer = Engine::Graphics::IGraphicsBuffer;
    static const uint32_t arenas = []
    {
        // ENGINE_DX12_STORAGE_ARENA: 0 off; else a mask of roles (bit per ArenaRole, A/B).
        const char* value = std::getenv("ENGINE_DX12_STORAGE_ARENA");
        return value ? uint32_t(std::strtoul(value, nullptr, 0)) : ~0u;
    }();
    const auto index = size_t(role);
    if ((arenas >> index & 1u) && index < size_t(ArenaRole::Count) && sizeBytes && sizeBytes <= D3D12BufferArena::StorageMaxBytes)
    {
        std::shared_ptr<D3D12BufferArena> arena;
        {
            std::lock_guard lock(m_storageArenaMutex);
            auto& slot = m_storageArenas[index];
            if (!slot) slot = std::make_shared<D3D12BufferArena>(D3D12_HEAP_TYPE_DEFAULT,
                D3D12_RESOURCE_STATE_COMMON, true);
            arena = slot;
        }
        D3D12BufferArena::Range range;
        if (arena->Allocate(m_device, sizeBytes, range))
        {
            auto buffer = std::make_unique<D3D12GraphicsBuffer>(arena, range, Buffer::Usage::StorageBuffer,
                Buffer::AccessMode::Default, sizeBytes);
            buffer->SetElementStride(elementStride);
            return buffer;
        }
    }
    return CreateBuffer(Buffer::Usage::StorageBuffer, Buffer::AccessMode::Default, sizeBytes, nullptr, elementStride);
}

D3D12BufferFactory::~D3D12BufferFactory()
{
    // Pooled resources go with the factory (before the device); buffers still
    // alive keep the recycler but no longer find anything in it.
    m_recycler->Clear();
    for (auto& pending : m_pendingStaticUploads)
        if (pending.commands && pending.commands->fence &&
            pending.commands->fence->GetCompletedValue() != UINT64_MAX &&
            pending.commands->fence->GetCompletedValue() < pending.commands->fenceValue)
            WaitForSingleObject(pending.commands->event, INFINITE);
}

void D3D12BufferFactory::CollectCompletedStaticUploads()
{
    std::lock_guard lock(m_staticStagingMutex);
    for (auto it = m_pendingStaticUploads.begin(); it != m_pendingStaticUploads.end(); )
    {
        const auto completed = it->commands->fence->GetCompletedValue();
        if (completed != UINT64_MAX && completed < it->commands->fenceValue)
        { ++it; continue; }
        if (!m_staticCommands) m_staticCommands = std::move(it->commands);
        if (it->staging && it->staging->GetSize() <= 16ull * 1024 * 1024 &&
            (!m_staticStaging || m_staticStaging->GetSize() < it->staging->GetSize()))
            m_staticStaging = std::move(it->staging);
        it = m_pendingStaticUploads.erase(it);
    }
}

std::unique_ptr<Engine::Graphics::IGraphicsBuffer> D3D12BufferFactory::CreateStaticVertexBuffer(
    uint64_t sizeBytes, const void* initialData)
{ return CreateStaticVertexBufferImpl(sizeBytes, initialData, false); }

std::unique_ptr<Engine::Graphics::IGraphicsBuffer> D3D12BufferFactory::CreateStaticVertexBufferDeferred(
    uint64_t sizeBytes, const void* initialData)
{ return CreateStaticVertexBufferImpl(sizeBytes, initialData, true); }

std::unique_ptr<Engine::Graphics::IGraphicsBuffer> D3D12BufferFactory::CreateStaticIndexBuffer(
    uint64_t sizeBytes, const void* initialData)
{ return CreateStaticVertexBufferImpl(sizeBytes, initialData, false, Engine::Graphics::IGraphicsBuffer::Usage::IndexBuffer); }

std::unique_ptr<Engine::Graphics::IGraphicsBuffer> D3D12BufferFactory::CreateStaticVertexBufferImpl(
    uint64_t sizeBytes, const void* initialData, bool deferred, Engine::Graphics::IGraphicsBuffer::Usage usage)
{
    using Buffer = Engine::Graphics::IGraphicsBuffer;
    const bool index = usage == Buffer::Usage::IndexBuffer;
    if (!m_queue || !initialData || !sizeBytes)
        return index ? IGraphicsBufferFactory::CreateStaticIndexBuffer(sizeBytes, initialData)
            : IGraphicsBufferFactory::CreateStaticVertexBuffer(sizeBytes, initialData);
    // Read in place after the copy (back in COMMON, promoted on use).
    const D3D12_RESOURCE_STATES readState = index ? D3D12_RESOURCE_STATE_INDEX_BUFFER
        : D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
    CollectCompletedStaticUploads();
    if (deferred)
    {
        std::lock_guard lock(m_staticStagingMutex);
        // Bound retained staging and command resources if the GPU falls behind.
        if (m_pendingStaticUploads.size() >= 4) deferred = false;
    }

    // Static geometry is read many times per frame by forest instances. Keep
    // it in a default heap rather than repeatedly fetching upload-heap data.
    std::unique_ptr<Buffer> destination, staging;
    constexpr uint64_t stagingCacheLimit = 16ull * 1024 * 1024;
    {
        Engine::Serialization::PrefabLoadProfile::Stage stage("dx12_static_allocate_copy");
        {
        Engine::Serialization::PrefabLoadProfile::Stage allocation("dx12_static_destination_allocate");
        destination = CreateBuffer(usage, Buffer::AccessMode::Default, sizeBytes, nullptr,
            index ? uint32_t(sizeof(uint32_t)) : 0u);
        }
        {
        Engine::Serialization::PrefabLoadProfile::Stage allocation("dx12_static_staging_allocate");
        if (sizeBytes <= stagingCacheLimit)
        {
            std::lock_guard lock(m_staticStagingMutex);
            staging = std::move(m_staticStaging);
        }
        if (!staging || staging->GetSize() < sizeBytes)
        {
            Engine::Serialization::PrefabLoadProfile::Stage fresh("dx12_static_staging_new");
            // Grow geometrically within the cap to avoid reallocating for each
            // slightly larger part. Oversized uploads are never retained.
            const uint64_t capacity = sizeBytes > stagingCacheLimit ? sizeBytes :
                std::max(sizeBytes, std::min(stagingCacheLimit,
                    staging ? staging->GetSize() * 2 : uint64_t(64 * 1024)));
            staging = CreateBuffer(Buffer::Usage::VertexBuffer,
                Buffer::AccessMode::Upload, capacity);
        }
        }
        {
        Engine::Serialization::PrefabLoadProfile::Stage copy("dx12_static_staging_copy");
        void* mapped = staging->Map();
        std::memcpy(mapped, initialData, sizeBytes);
        staging->Unmap();
        }
    }
    auto* native = static_cast<D3D12GraphicsBuffer*>(destination.get());
    auto* upload = static_cast<D3D12GraphicsBuffer*>(staging.get());
    std::unique_ptr<StaticUploadCommands> bundle;
    {
    Engine::Serialization::PrefabLoadProfile::Stage stage("dx12_static_record");
    {
        std::lock_guard lock(m_staticStagingMutex);
        bundle = std::move(m_staticCommands);
    }
    if (bundle)
    {
        Engine::Serialization::PrefabLoadProfile::Stage reuse("dx12_static_commands_reuse");
        // A bundle can enter the cache only after its own fence completed.
        if (FAILED(bundle->allocator->Reset()) ||
            FAILED(bundle->commands->Reset(bundle->allocator.Get(), nullptr)))
            throw std::runtime_error("Failed to reset static geometry upload commands");
    }
    else
    {
        Engine::Serialization::PrefabLoadProfile::Stage fresh("dx12_static_commands_new");
        bundle = std::make_unique<StaticUploadCommands>();
        if (FAILED(m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                IID_PPV_ARGS(&bundle->allocator))) ||
            FAILED(m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                bundle->allocator.Get(), nullptr, IID_PPV_ARGS(&bundle->commands))) ||
            FAILED(m_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&bundle->fence))))
            throw std::runtime_error("Failed to create static geometry upload commands");
        bundle->event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!bundle->event)
            throw std::runtime_error("Failed to create static geometry upload event");
    }
    auto* commands = bundle->commands.Get();
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = native->GetResource();
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
    commands->ResourceBarrier(1, &barrier);
    commands->CopyBufferRegion(native->GetResource(), native->GetResourceOffset(),
        upload->GetResource(), upload->GetResourceOffset(), sizeBytes);
    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
    commands->ResourceBarrier(1, &barrier);
    if (FAILED(commands->Close()))
        throw std::runtime_error("Failed to close static geometry upload commands");
    }
    if (bundle->fenceValue == UINT64_MAX)
        throw std::runtime_error("Static geometry upload fence exhausted");
    const uint64_t completion = ++bundle->fenceValue;
    ResetEvent(bundle->event);
    if (FAILED(bundle->fence->SetEventOnCompletion(completion, bundle->event)))
        throw std::runtime_error("Failed to arm static geometry upload fence");
    {
        Engine::Serialization::PrefabLoadProfile::Stage stage("dx12_static_submit");
        // Use the same submission lock as rendering and texture uploads. Wait
        // outside the lock, and retain staging/commands until the copy finishes.
        std::lock_guard queueLock(DX12QueueMutex());
        ID3D12CommandList* lists[] = {bundle->commands.Get()};
        m_queue->ExecuteCommandLists(1, lists);
        if (FAILED(m_queue->Signal(bundle->fence.Get(), completion)))
            throw std::runtime_error("Failed to signal static geometry upload fence");
    }
    if (deferred)
    {
        native->SetResourceState(readState);
        PendingStaticUpload pending;
        pending.staging = std::move(staging);
        pending.commands = std::move(bundle);
        pending.destination = native->GetResource();
        try
        {
            std::lock_guard lock(m_staticStagingMutex);
            m_pendingStaticUploads.push_back(std::move(pending));
        }
        catch (...)
        {
            // A failed bookkeeping allocation must not free in-flight resources.
            if (pending.commands) WaitForSingleObject(pending.commands->event, INFINITE);
            throw;
        }
        return destination;
    }
    {
        Engine::Serialization::PrefabLoadProfile::Stage stage("dx12_static_wait");
        if (WaitForSingleObject(bundle->event, INFINITE) != WAIT_OBJECT_0 ||
            bundle->fence->GetCompletedValue() == UINT64_MAX ||
            bundle->fence->GetCompletedValue() < completion)
        {
            Engine::Renderers::ReportGpuFailure("static geometry upload wait");
            throw std::runtime_error("Failed to wait for static geometry upload");
        }
    }
    native->SetResourceState(readState);
    {
        std::lock_guard lock(m_staticStagingMutex);
        if (!m_staticCommands) m_staticCommands = std::move(bundle);
    }
    if (staging->GetSize() <= stagingCacheLimit)
    {
        std::lock_guard lock(m_staticStagingMutex);
        // Concurrent uploads may return another buffer first. Keep the larger
        // scratch allocation and release the other after leaving this lock.
        if (!m_staticStaging || m_staticStaging->GetSize() < staging->GetSize())
            m_staticStaging.swap(staging);
    }
    return destination;
}

}
