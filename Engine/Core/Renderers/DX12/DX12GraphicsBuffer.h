#pragma once
#include "Core/Graphics/IGraphicsBuffer.h"
#include <wrl/client.h>
#include <d3d12.h>
#include <atomic>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

// ---------------------------------------------------------------------------
// D3D12GraphicsBuffer — DirectX 12 GPU buffer wrapper
// ---------------------------------------------------------------------------

namespace Engine::Renderers
{
// Advanced once per prepared frame by every D3D12BufferFrameOwners; also the
// generation buffers stamp when a context retains them.
inline std::atomic<uint64_t>& D3D12FrameGenerations()
{
    static std::atomic<uint64_t> generations{0};
    return generations;
}

// Released buffer resources, reused by new buffers of the same heap, flags and
// power-of-two size. CreateCommittedResource cost ~5 % of the city's
// simulation thread (2026-12-05: batches and terrain re-created every frame);
// Vulkan suballocates from an arena and never paid it. A resource is handed out
// again only when nothing else references it (the frame owners hold one until
// the frame's fence) and a few frames have passed. Contents are not cleared,
// as with Vulkan's arena.
// A miss places a new resource in one of a few large heaps (CreatePlacedResource
// skips the per-buffer memory allocation). Placed resources always return to
// the pool, so their heap range is never handed to another resource while the
// GPU may still use it; the heaps live as long as the recycler.
class D3D12BufferRecycler
{
public:
    static constexpr uint64_t MinBytes = 256;
    static constexpr uint64_t MaxBytes = 16ull * 1024 * 1024;
    static constexpr uint64_t MaxPooledBytes = 256ull * 1024 * 1024;
    static constexpr size_t MaxPerBucket = 128;
    static uint64_t Capacity(uint64_t bytes)
    {
        uint64_t capacity = MinBytes;
        while (capacity < bytes) capacity *= 2;
        return capacity;
    }
    bool Take(D3D12_HEAP_TYPE heap, bool uav, uint64_t capacity,
        Microsoft::WRL::ComPtr<ID3D12Resource>& resource, bool& placed);
    void Give(D3D12_HEAP_TYPE heap, bool uav, uint64_t capacity,
        Microsoft::WRL::ComPtr<ID3D12Resource> resource, bool placed);
    // A new placed resource of capacity bytes, or null (heaps full or
    // unavailable: the caller creates a committed one).
    Microsoft::WRL::ComPtr<ID3D12Resource> CreatePlaced(ID3D12Device* device, D3D12_HEAP_TYPE heap,
        const D3D12_RESOURCE_DESC& desc, D3D12_RESOURCE_STATES state);
    void Clear();
    static constexpr uint64_t HeapBytes = 64ull * 1024 * 1024;
    static constexpr uint64_t MaxHeapBytesPerType = 768ull * 1024 * 1024;
private:
    struct Entry
    {
        Microsoft::WRL::ComPtr<ID3D12Resource> resource;
        uint64_t released = 0;
        bool placed = false;
    };
    struct PlacedHeaps
    {
        std::vector<Microsoft::WRL::ComPtr<ID3D12Heap>> heaps;
        uint64_t used = HeapBytes;   // in the last heap; full until one exists
        bool failed = false;
    };
    std::mutex m_placedMutex;
    std::unordered_map<int, PlacedHeaps> m_placed;
    static uint64_t Key(D3D12_HEAP_TYPE heap, bool uav, uint64_t capacity)
    {
        uint32_t log2 = 0; while ((MinBytes << log2) < capacity) ++log2;
        return (uint64_t(heap) << 8) | (uav ? 0x80u : 0u) | log2;
    }
    std::mutex m_mutex;
    std::unordered_map<uint64_t, std::vector<Entry>> m_buckets;
    uint64_t m_pooledBytes = 0;
    std::atomic<bool> m_closed{false};   // the factory is gone
};

// Small upload and readback buffers as ranges of a few large, persistently
// mapped buffers (step 2.1 of the 80 fps plan): creating one is a few CPU
// instructions instead of a resource. Those heaps keep one read (or copy-
// destination) state, so ranges sharing a resource never need different
// states; the chunk's tracked state is shared by its ranges anyway. A freed
// range waits FreeSettleFrames frame generations before reuse, since the GPU
// may still read it (a resource's own lifetime covered that before).
class D3D12BufferArena
{
public:
    static constexpr uint64_t MinBytes = 512;   // texture copy placement alignment
    static constexpr uint64_t MaxBytes = 1024 * 1024;
    static constexpr uint64_t ChunkBytes = 32ull * 1024 * 1024;
    static constexpr uint64_t FreeSettleFrames = 6;
    // Default-heap storage arenas (CreateArenaStorageBuffer): larger ranges.
    static constexpr uint64_t StorageMaxBytes = 16ull * 1024 * 1024;
    static constexpr uint64_t StorageChunkBytes = 64ull * 1024 * 1024;
    struct Chunk
    {
        Microsoft::WRL::ComPtr<ID3D12Resource> resource;
        uint8_t* mapped = nullptr;
        uint64_t used = 0;
        D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    };
    struct Range
    {
        Chunk* chunk = nullptr;
        uint64_t offset = 0, capacity = 0;
    };
    D3D12BufferArena(D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES state, bool uav = false)
        : m_heap(heap), m_state(state), m_uav(uav),
          m_maxBytes(uav ? StorageMaxBytes : MaxBytes), m_chunkBytes(uav ? StorageChunkBytes : ChunkBytes) {}
    uint64_t MaxRangeBytes() const { return m_maxBytes; }
    bool Allocate(ID3D12Device* device, uint64_t bytes, Range& range);
    void Free(const Range& range);
private:
    static uint32_t ClassOf(uint64_t capacity)
    {
        uint32_t index = 0; while ((MinBytes << index) < capacity) ++index;
        return index;
    }
    struct Released { Range range; uint64_t generation = 0; };
    D3D12_HEAP_TYPE m_heap;
    D3D12_RESOURCE_STATES m_state;
    bool m_uav = false;
    uint64_t m_maxBytes, m_chunkBytes;
    std::mutex m_mutex;
    std::vector<std::unique_ptr<Chunk>> m_chunks;   // stable addresses
    std::vector<std::vector<Released>> m_free;      // by size class, oldest first
    bool m_failed = false;
};

class D3D12GraphicsBuffer : public Engine::Graphics::IGraphicsBuffer
{
public:
    // A range of an arena chunk (D3D12BufferArena).
    D3D12GraphicsBuffer(std::shared_ptr<D3D12BufferArena> arena, const D3D12BufferArena::Range& range,
        Usage usage, AccessMode access, uint64_t size);
    D3D12GraphicsBuffer(
        Microsoft::WRL::ComPtr<ID3D12Resource> resource,
        Usage usage,
        AccessMode access,
        uint64_t size);

    ~D3D12GraphicsBuffer() override;

    Usage GetUsage() const override { return m_usage; }
    AccessMode GetAccessMode() const override { return m_access; }
    uint64_t GetSize() const override { return m_size; }
    uint32_t GetElementStride() const override { return m_elementStride; }
    // An arena range shares its chunk's state (one resource).
    D3D12_RESOURCE_STATES GetResourceState() const { return *m_state; }
    void SetResourceState(D3D12_RESOURCE_STATES state) { *m_state = state; }
    // Where this buffer starts in GetResource() (non-zero for arena ranges):
    // every copy addressing the resource directly adds it.
    uint64_t GetResourceOffset() const { return m_arenaRange.offset; }
    const void* GetArenaKey() const override
    { return m_arenaRange.chunk ? static_cast<const void*>(m_arenaRange.chunk) : this; }
    uint64_t GetArenaOffset() const override { return m_arenaRange.offset; }
    void SetElementStride(uint32_t value) { m_elementStride = value; }

    void* Map() override;
    void Unmap() override;

    void* GetNativeHandle() const override { return m_resource.Get(); }
    
    // D3D12-specific accessors
    ID3D12Resource* GetResource() const { return m_resource.Get(); }
    // Cached at creation: the resource never changes (the driver call showed
    // up at several percent of DX12 replay).
    D3D12_GPU_VIRTUAL_ADDRESS GetGPUVirtualAddress() const { return m_gpuAddress; }
    // Frame keep-alive stamp: true the first time a frame generation marks
    // this buffer, so contexts retain it once without a hash lookup.
    bool MarkRetained(uint64_t generation) const
    {
        // A plain load first: no locked exchange for the common repeat.
        if (m_retainedGeneration.load(std::memory_order_relaxed) == generation) return false;
        m_retainedGeneration.store(generation, std::memory_order_relaxed);
        return true;
    }
    // The destructor gives the resource back (D3D12BufferRecycler).
    void SetRecycler(std::shared_ptr<D3D12BufferRecycler> recycler, D3D12_HEAP_TYPE heap,
        bool uav, uint64_t capacity, bool placed)
    {
        m_recycler = std::move(recycler); m_recycleHeap = heap; m_recycleUav = uav;
        m_recycleCapacity = capacity; m_recyclePlaced = placed;
    }

private:
    std::shared_ptr<D3D12BufferRecycler> m_recycler;
    D3D12_HEAP_TYPE m_recycleHeap = D3D12_HEAP_TYPE_DEFAULT;
    bool m_recycleUav = false;
    bool m_recyclePlaced = false;
    uint64_t m_recycleCapacity = 0;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_resource;
    D3D12_GPU_VIRTUAL_ADDRESS m_gpuAddress = 0;
    mutable std::atomic<uint64_t> m_retainedGeneration{~0ull};
    Usage m_usage;
    AccessMode m_access;
    uint64_t m_size;
    void* m_mappedData = nullptr;
    uint32_t m_elementStride = 0;
    D3D12_RESOURCE_STATES m_resourceState = D3D12_RESOURCE_STATE_COMMON;
    D3D12_RESOURCE_STATES* m_state = &m_resourceState;
    std::shared_ptr<D3D12BufferArena> m_arena;
    D3D12BufferArena::Range m_arenaRange;
};

// ---------------------------------------------------------------------------
// D3D12BufferFactory — Create DirectX 12 buffers
// ---------------------------------------------------------------------------
class D3D12BufferFactory : public Engine::Graphics::IGraphicsBufferFactory
{
public:
    explicit D3D12BufferFactory(ID3D12Device* device, ID3D12CommandQueue* queue = nullptr)
        : m_device(device), m_queue(queue) {}
    ~D3D12BufferFactory() override;

    std::unique_ptr<Engine::Graphics::IGraphicsBuffer> CreateBuffer(
        Engine::Graphics::IGraphicsBuffer::Usage usage,
        Engine::Graphics::IGraphicsBuffer::AccessMode access,
        uint64_t sizeBytes,
        const void* initialData = nullptr,
        uint32_t elementStride = 0) override;

    std::unique_ptr<Engine::Graphics::IGraphicsBuffer> CreateStaticVertexBuffer(
        uint64_t sizeBytes, const void* initialData) override;
    std::unique_ptr<Engine::Graphics::IGraphicsBuffer> CreateStaticVertexBufferDeferred(
        uint64_t sizeBytes, const void* initialData) override;
    std::unique_ptr<Engine::Graphics::IGraphicsBuffer> CreateStaticIndexBuffer(
        uint64_t sizeBytes, const void* initialData) override;
    bool SupportsWorkerThreadStaticVertexBufferCreation() const override { return true; }
    bool SupportsBufferRegionCopy() const override { return true; }
    bool SupportsComputeArenaBinding() const override { return true; }
    // Map returns the resource's or arena chunk's persistent pointer.
    bool SupportsConcurrentMappedWrites() const override { return true; }
    std::unique_ptr<Engine::Graphics::IGraphicsBuffer> CreateArenaStorageBuffer(ArenaRole role,
        uint64_t sizeBytes, uint32_t elementStride) override;

private:
    ID3D12Device* m_device;
    ID3D12CommandQueue* m_queue;
    std::shared_ptr<D3D12BufferRecycler> m_recycler = std::make_shared<D3D12BufferRecycler>();
    std::shared_ptr<D3D12BufferArena> m_uploadArena = std::make_shared<D3D12BufferArena>(
        D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
    std::shared_ptr<D3D12BufferArena> m_readbackArena = std::make_shared<D3D12BufferArena>(
        D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
    std::shared_ptr<D3D12BufferArena> m_storageArenas[size_t(ArenaRole::Count)];
    std::mutex m_storageArenaMutex;
    // One bounded upload scratch buffer, returned only after its copy finishes.
    std::mutex m_staticStagingMutex;
    std::unique_ptr<Engine::Graphics::IGraphicsBuffer> m_staticStaging;
    struct StaticUploadCommands
    {
        Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator;
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> commands;
        Microsoft::WRL::ComPtr<ID3D12Fence> fence;
        HANDLE event = nullptr;
        uint64_t fenceValue = 0;
        ~StaticUploadCommands() { if (event) CloseHandle(event); }
    };
    // One idle bundle. Each upload leases it exclusively and returns it only
    // after completion. Concurrent uploads use independent local bundles.
    std::unique_ptr<StaticUploadCommands> m_staticCommands;
    struct PendingStaticUpload
    {
        std::unique_ptr<Engine::Graphics::IGraphicsBuffer> staging;
        std::unique_ptr<StaticUploadCommands> commands;
        Microsoft::WRL::ComPtr<ID3D12Resource> destination;
    };
    std::vector<PendingStaticUpload> m_pendingStaticUploads;
    void CollectCompletedStaticUploads();
    std::unique_ptr<Engine::Graphics::IGraphicsBuffer> CreateStaticVertexBufferImpl(
        uint64_t sizeBytes, const void* initialData, bool deferred,
        Engine::Graphics::IGraphicsBuffer::Usage usage = Engine::Graphics::IGraphicsBuffer::Usage::VertexBuffer);
};
}
