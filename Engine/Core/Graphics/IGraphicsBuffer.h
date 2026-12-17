#pragma once
#include <cstdint>
#include <memory>
#include <atomic>

namespace Engine::Graphics
{

// ---------------------------------------------------------------------------
// IGraphicsBuffer — GPU-side buffer (constant, vertex, index, etc.)
// 
// Abstracts ID3D12Resource and Vulkan VkBuffer
// ---------------------------------------------------------------------------
class IGraphicsBuffer : public std::enable_shared_from_this<IGraphicsBuffer>
{
public:
    virtual ~IGraphicsBuffer() = default;

    enum class Usage
    {
        ConstantBuffer,
        VertexBuffer,
        IndexBuffer,
        ShaderResource,
        StorageBuffer, // GPU writable structured data, also readable by shaders.
    };

    enum class AccessMode
    {
        Default,    // GPU read/write only
        Upload,     // CPU write → GPU read
        Readback,   // GPU write → CPU read
    };

    virtual Usage GetUsage() const = 0;
    virtual AccessMode GetAccessMode() const = 0;
    virtual uint64_t GetSize() const = 0;
    virtual uint32_t GetElementStride() const { return 0; }
    // Extra system-memory copy retained by a backend for deferred uploads.
    // This is separate from both the owning mesh and the native GPU buffer.
    virtual uint64_t GetUploadShadowSize() const { return 0; }

    // Map for CPU access (for Upload buffers)
    // Returns nullptr if buffer is not mappable
    virtual void* Map() = 0;
    virtual void Unmap() = 0;
    // Nonblocking readiness check for asynchronous readback. Explicit APIs
    // may rely on the retired frame-slot fence; DX11 uses an event query.
    virtual bool IsReadbackReady() const { return true; }
    // Makes a written byte range visible when a backend uses a CPU shadow
    // allocation (currently D3D11). Other backends are coherent. UINT64_MAX
    // means the remainder of the buffer.
    virtual void FlushMappedWrites(uint64_t = 0,
        uint64_t = UINT64_MAX) {}

    // For internal use: get D3D12 GPU virtual address, Vulkan buffer, etc.
    // The actual type depends on the graphics API
    virtual void* GetNativeHandle() const = 0;

    // Arena suballocation (IGraphicsBufferFactory::CreateArenaStorageBuffer):
    // buffers with one key share one native buffer (Vulkan: one memory block,
    // which a buffer of its own covers), this one starting GetArenaOffset()
    // bytes into it. Others are their own key at offset 0.
    virtual const void* GetArenaKey() const { return this; }
    virtual uint64_t GetArenaOffset() const { return 0; }

    // Command packet tracking stamp (GraphicsCommandPacket::TrackBuffer): true
    // when the packet id differs from the last one that tracked this buffer.
    bool MarkPacketTracked(uint64_t packet) const
    {
        // A plain load first: no locked exchange for the common repeat.
        if (m_packetStamp.load(std::memory_order_relaxed) == packet) return false;
        m_packetStamp.store(packet, std::memory_order_relaxed);
        return true;
    }
private:
    mutable std::atomic<uint64_t> m_packetStamp{0};
};

// ---------------------------------------------------------------------------
// IGraphicsBufferFactory — Creates graphics buffers
// 
// Each renderer implements this to create D3D12, Vulkan, Metal, etc. buffers
// ---------------------------------------------------------------------------
class IGraphicsBufferFactory
{
public:
    virtual ~IGraphicsBufferFactory() = default;

    virtual std::unique_ptr<IGraphicsBuffer> CreateBuffer(
        IGraphicsBuffer::Usage usage,
        IGraphicsBuffer::AccessMode access,
        uint64_t sizeBytes,
        const void* initialData = nullptr,
        uint32_t elementStride = 0) = 0;

    // Whether compute passes can bind an arena buffer's whole native buffer
    // (IGraphicsContext::ComputeArenaBase, SetComputeWriteArena), so one
    // dispatch reaches every range of an arena chunk by byte offset (DX12, Vulkan).
    virtual bool SupportsComputeArenaBinding() const { return false; }

    // GPU-written storage (Default access) suballocated from a shared arena
    // per role, where the backend supports it (DX12): no resource per buffer.
    // Ranges of one role share a resource and its state, so a compute pass
    // must never read one range of a role while writing another; give each
    // role one job (e.g. instance batch outputs, their retest lists, their
    // compacted lists). Other backends create an ordinary buffer.
    enum class ArenaRole : uint32_t { InstanceOutput, InstanceRetest, InstanceCompact, Count };
    virtual std::unique_ptr<IGraphicsBuffer> CreateArenaStorageBuffer(ArenaRole,
        uint64_t sizeBytes, uint32_t elementStride)
    {
        return CreateBuffer(IGraphicsBuffer::Usage::StorageBuffer,
            IGraphicsBuffer::AccessMode::Default, sizeBytes, nullptr, elementStride);
    }

    // Whether graphics contexts can copy Upload -> Default buffer regions
    // (IGraphicsContext::CopyBufferRegion).
    virtual bool SupportsBufferRegionCopy() const { return false; }

    // Initialized once and never mapped by callers. Backends can avoid a CPU
    // upload shadow; the fallback preserves initialization on upload-only APIs.
    virtual std::unique_ptr<IGraphicsBuffer> CreateStaticShaderResource(
        uint64_t sizeBytes, const void* initialData, uint32_t elementStride)
    {
        return CreateBuffer(IGraphicsBuffer::Usage::ShaderResource,
            IGraphicsBuffer::AccessMode::Upload, sizeBytes, initialData,
            elementStride);
    }

    virtual std::unique_ptr<IGraphicsBuffer> CreateStaticVertexBuffer(
        uint64_t sizeBytes, const void* initialData)
    {
        return CreateBuffer(IGraphicsBuffer::Usage::VertexBuffer,
            IGraphicsBuffer::AccessMode::Upload, sizeBytes, initialData);
    }
    // The returned buffer may still be uploading. Callers must submit its use
    // to the same graphics queue after this call; backends without deferred
    // upload support retain the synchronous behavior.
    virtual std::unique_ptr<IGraphicsBuffer> CreateStaticVertexBufferDeferred(
        uint64_t sizeBytes, const void* initialData)
    { return CreateStaticVertexBuffer(sizeBytes, initialData); }

    // A static index buffer (32-bit indices), on a worker where
    // SupportsWorkerThreadStaticVertexBufferCreation says so (the same upload
    // as CreateStaticVertexBuffer); elsewhere an ordinary index buffer.
    virtual std::unique_ptr<IGraphicsBuffer> CreateStaticIndexBuffer(
        uint64_t sizeBytes, const void* initialData)
    {
        return CreateBuffer(IGraphicsBuffer::Usage::IndexBuffer,
            IGraphicsBuffer::AccessMode::Default, sizeBytes, initialData, sizeof(uint32_t));
    }

    // Opt in only when device resource creation and static uploads are safe
    // from a worker thread. The default preserves backend thread affinity.
    virtual bool SupportsWorkerThreadStaticVertexBufferCreation() const { return false; }

    // Opt in when Map and FlushMappedWrites of distinct, already created
    // buffers may run on several threads at once (no shared device context).
    virtual bool SupportsConcurrentMappedWrites() const { return false; }
};
}
