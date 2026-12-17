#pragma once
#if defined(ENGINE_VULKAN_ENABLED)
#include "Core/Graphics/IGraphicsBuffer.h"
#include "Core/Renderers/Vulkan/VulkanCommon.h"
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

namespace Engine::Renderers
{
// Device-local memory for static buffers in large blocks, each buffer bound at an offset in one.
// A vkAllocateMemory per static buffer was most of what was left of their creation cost in the
// city (2026-12-04), and drivers limit how many allocations may exist at once.
class VulkanMemoryArena
{
public:
    explicit VulkanMemoryArena(VkDevice device) : m_device(device) {}
    ~VulkanMemoryArena();
    struct Range
    {
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkDeviceSize offset = 0, size = 0;
        size_t block = 0;
        void* mapped = nullptr;   // host-visible: the range's bytes (its block is mapped once)
        VkBuffer whole = VK_NULL_HANDLE;   // the block's own buffer (Block::whole)
    };
    // A range of `size` bytes at `alignment` in memory of `memoryType` (`mapped`: a host-visible
    // type, its blocks kept mapped). False: too large for a block, or no new block could be made
    // (the caller allocates the buffer its own memory).
    // `growBeyond`: a new block is made only while the type's blocks stay within that many bytes.
    bool Allocate(uint32_t memoryType, VkDeviceSize size, VkDeviceSize alignment, Range& range,
        bool mapped = false, VkDeviceSize growBeyond = ~VkDeviceSize(0));
    void Free(const Range& range);
    // Engine-internal sizes, not settings.
    static constexpr VkDeviceSize BlockSize = VkDeviceSize(64) << 20;
    static constexpr VkDeviceSize LargestRange = BlockSize / 4;
private:
    struct Block
    {
        VkDeviceMemory memory = VK_NULL_HANDLE;   // null: a free slot in m_blocks
        uint32_t type = 0;
        void* mapped = nullptr;
        // A storage buffer over the whole block, aliasing the buffers bound in it: compute passes
        // reach every range by its offset (IGraphicsContext::ComputeArenaBase). Null: not possible
        // for this memory type.
        VkBuffer whole = VK_NULL_HANDLE;
        VkDeviceSize used = 0;
        // At least its largest free range (exact after a failed search, raised by frees): blocks
        // that cannot hold a request are skipped without a search.
        VkDeviceSize largest = 0;
        std::map<VkDeviceSize, VkDeviceSize> free;   // offset -> size
    };
    std::mutex m_mutex;
    VkDevice m_device;
    std::vector<Block> m_blocks;   // indices stay (Range::block)
};
// What one static buffer upload uses: a command pool with its command buffer, a fence and a
// host-visible staging buffer (`capacity` bytes). Reused once the copy finished.
struct VulkanUploadSlot
{
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    std::unique_ptr<Engine::Graphics::IGraphicsBuffer> staging;
    uint64_t capacity = 0;
};

// Finished upload slots kept for the next uploads: creating and freeing a staging allocation,
// command pool and fence per static buffer was most of its cost in the driver (2026-12-04).
class VulkanUploadRecycler
{
public:
    explicit VulkanUploadRecycler(VkDevice device) : m_device(device) {}
    ~VulkanUploadRecycler();
    // A slot whose staging holds `size` bytes (false: none kept; make one). Its staging may be
    // missing or too small: the caller replaces it.
    bool Take(uint64_t size, VulkanUploadSlot& slot);
    // A finished slot (its fence signalled): reset and kept, or destroyed past the limits.
    void Give(VulkanUploadSlot slot);
    void Destroy(VulkanUploadSlot& slot) const;
private:
    // Engine-internal memory bounds, not settings.
    static constexpr size_t MaximumSlots = 32;
    static constexpr uint64_t MaximumKeptBytes = uint64_t(128) << 20;
    static constexpr uint64_t MaximumKeptStaging = uint64_t(32) << 20;
    std::mutex m_mutex;
    VkDevice m_device;
    std::vector<VulkanUploadSlot> m_free;
    uint64_t m_keptBytes = 0;
};

class VulkanUploadBatcher;

// A batch of static buffer copies (VulkanUploadBatcher): one command buffer copying from its
// staging into each buffer, submitted when full or before the next frame, not waited for. Done:
// the GPU finished it and its slot went back to the recycler.
class VulkanPendingUpload
{
public:
    VulkanPendingUpload(VkDevice device, VulkanUploadSlot slot, std::shared_ptr<VulkanUploadRecycler> recycler,
        std::weak_ptr<VulkanUploadBatcher> batcher)
        : m_device(device), m_slot(std::move(slot)), m_recycler(std::move(recycler)), m_batcher(std::move(batcher)) {}
    ~VulkanPendingUpload() { Wait(); }
    // Finished (gives back what the copies held then), without waiting.
    bool Poll();
    // Waits for the copies (a buffer destroyed before they finished), submitting the batch first
    // when it is still open.
    void Wait();
private:
    friend class VulkanUploadBatcher;
    void Release();
    std::mutex m_mutex;
    VkDevice m_device;
    VulkanUploadSlot m_slot;
    // Uploads larger than the slot's staging: a staging buffer each, kept until the batch is done.
    std::vector<std::unique_ptr<Engine::Graphics::IGraphicsBuffer>> m_extraStaging;
    std::shared_ptr<VulkanUploadRecycler> m_recycler;
    std::weak_ptr<VulkanUploadBatcher> m_batcher;
    uint64_t m_used = 0;        // staging bytes taken
    uint32_t m_copies = 0;      // recorded copies (0: not begun)
    std::atomic<bool> m_submitted{false};
    bool m_done = false;
};

// Static buffer copies recorded into one command buffer per batch and submitted together: a
// vkQueueSubmit per buffer was most of what was left of static buffer creation (2026-12-05). A
// batch is submitted when its staging is full and, through VulkanAddSubmitHook, before every
// frame submit, so a frame never draws a buffer whose copy has not reached the queue first.
class VulkanUploadBatcher
{
public:
    using MakeStaging = std::function<std::unique_ptr<Engine::Graphics::IGraphicsBuffer>(uint64_t)>;
    VulkanUploadBatcher(VkDevice device, VkQueue queue, uint32_t queueFamily,
        std::shared_ptr<VulkanUploadRecycler> recycler, MakeStaging makeStaging)
        : m_device(device), m_queue(queue), m_queueFamily(queueFamily), m_recycler(std::move(recycler)),
          m_makeStaging(std::move(makeStaging)) {}
    // Records copying `size` bytes of `data` into `destination` (a buffer made for it). Returns
    // the batch holding the copy: the destination keeps it (destroying it waits for the batch).
    std::shared_ptr<VulkanPendingUpload> Record(const std::shared_ptr<VulkanUploadBatcher>& self,
        VkBuffer destination, const void* data, uint64_t size);
    // Submits the full and open batches: Submit takes the queue mutex, SubmitHoldingQueue is for a
    // caller that holds it (the frame's submit hook).
    void Submit();
    void SubmitHoldingQueue();
    // Gives back finished batches; WaitAll waits for every batch (shutdown).
    void Reap();
    void WaitAll();
    // Staging per batch (engine-internal, not a setting): a city cell's buffers are mostly far below.
    static constexpr uint64_t BatchStaging = uint64_t(8) << 20;
private:
    std::shared_ptr<VulkanPendingUpload> NewBatch(const std::shared_ptr<VulkanUploadBatcher>& self);
    std::mutex m_mutex;
    VkDevice m_device;
    VkQueue m_queue;
    uint32_t m_queueFamily;
    std::shared_ptr<VulkanUploadRecycler> m_recycler;
    MakeStaging m_makeStaging;
    std::shared_ptr<VulkanPendingUpload> m_open;                  // recording
    std::vector<std::shared_ptr<VulkanPendingUpload>> m_full;     // full, not yet submitted
    std::vector<std::shared_ptr<VulkanPendingUpload>> m_running;  // submitted
};

class VulkanGraphicsBuffer : public Engine::Graphics::IGraphicsBuffer
{
public:
    VulkanGraphicsBuffer(VkDevice device, VkBuffer buffer, VkDeviceMemory memory,
                         Usage usage, AccessMode access, uint64_t size, void* mapped);
    ~VulkanGraphicsBuffer() override;
    Usage GetUsage() const override { return m_usage; }
    AccessMode GetAccessMode() const override { return m_access; }
    uint64_t GetSize() const override { return m_size; }
    uint32_t GetElementStride() const override { return m_elementStride; }
    void SetElementStride(uint32_t value) { m_elementStride = value; }
    void* Map() override { return m_access == AccessMode::Default ? nullptr : m_mapped; }
    void Unmap() override {}
    void* GetNativeHandle() const override { return reinterpret_cast<void*>(m_buffer); }
    VkBuffer GetBuffer() const { return m_buffer; }
    uint64_t GetIdentity() const { return m_identity; }
    const uint8_t* GetMappedData() const { return static_cast<const uint8_t*>(m_mapped); }
    // The block its memory is a range of, as one storage buffer (null: none).
    VkBuffer GetArenaBuffer() const { return m_range.whole; }
    const void* GetArenaKey() const override
    { return m_range.whole ? reinterpret_cast<const void*>(m_range.whole) : this; }
    uint64_t GetArenaOffset() const override { return m_range.whole ? m_range.offset : 0; }
    // The copy filling it (static buffers): destroying the buffer waits for it.
    void SetPendingUpload(std::shared_ptr<VulkanPendingUpload> upload) { m_upload = std::move(upload); }
    // Its memory is a range of an arena block (the buffer then owns no memory of its own).
    void SetArenaRange(std::shared_ptr<VulkanMemoryArena> arena, const VulkanMemoryArena::Range& range)
    { m_arena = std::move(arena); m_range = range; }
private:
    std::shared_ptr<VulkanPendingUpload> m_upload;
    std::shared_ptr<VulkanMemoryArena> m_arena;
    VulkanMemoryArena::Range m_range;
    VkDevice m_device = VK_NULL_HANDLE;
    VkBuffer m_buffer = VK_NULL_HANDLE;
    VkDeviceMemory m_memory = VK_NULL_HANDLE;
    Usage m_usage;
    AccessMode m_access;
    uint64_t m_size = 0;
    void* m_mapped = nullptr;
    uint32_t m_elementStride = 0;
    inline static std::atomic<uint64_t> s_nextIdentity{1};
    uint64_t m_identity = s_nextIdentity.fetch_add(1,std::memory_order_relaxed);
};

class VulkanBufferFactory : public Engine::Graphics::IGraphicsBufferFactory
{
public:
    VulkanBufferFactory(VkPhysicalDevice physicalDevice, VkDevice device,
        VkQueue queue = VK_NULL_HANDLE, uint32_t queueFamily = 0)
        : m_queue(queue), m_queueFamily(queueFamily), m_physicalDevice(physicalDevice), m_device(device) {}
    std::unique_ptr<Engine::Graphics::IGraphicsBuffer> CreateBuffer(Engine::Graphics::IGraphicsBuffer::Usage usage,
        Engine::Graphics::IGraphicsBuffer::AccessMode access, uint64_t sizeBytes,
        const void* initialData = nullptr,
        uint32_t elementStride = 0) override;
    std::unique_ptr<Engine::Graphics::IGraphicsBuffer> CreateStaticVertexBuffer(
        uint64_t sizeBytes, const void* initialData) override;
    // Mapped buffers are persistently mapped and coherent (Map returns the pointer).
    bool SupportsConcurrentMappedWrites() const override { return true; }
    bool SupportsBufferRegionCopy() const override { return true; }
    // Through the memory blocks' own buffers (VulkanGraphicsBuffer::GetArenaBuffer); a buffer
    // outside a block is its own arena.
    bool SupportsComputeArenaBinding() const override { return true; }
    ~VulkanBufferFactory() override;
private:
    // A mapped buffer. `deviceMemory`: in the CPU-writable part of video memory (resizable BAR)
    // when the GPU offers it, else (or past its share) system memory.
    std::unique_ptr<Engine::Graphics::IGraphicsBuffer> CreateMappedBuffer(VkBufferUsageFlags vkUsage,
        Engine::Graphics::IGraphicsBuffer::Usage usage, Engine::Graphics::IGraphicsBuffer::AccessMode access,
        uint64_t sizeBytes, const void* initialData, uint32_t elementStride, bool deviceMemory);
    // The memory type that is device-local, host-visible and coherent over a heap of 1 GiB or
    // more (resizable BAR, not the 256 MiB window), and how much of it uploads may hold; type
    // UINT32_MAX when there is none.
    struct BarMemory { uint32_t type = UINT32_MAX; VkDeviceSize share = 0; };
    const BarMemory& Bar();
    BarMemory m_bar;
    std::once_flag m_barOnce;
    // The upload batcher, made with the first buffer that needs one; finished batches reaped.
    std::shared_ptr<VulkanUploadBatcher> Batcher();
    // A buffer in device-local memory (an arena range or its own), `initialData` copied in
    // through the batcher. Not mappable. Video memory full: system memory instead (slower to
    // draw from, but the frame goes on; DX12 pages to system memory the same way).
    std::unique_ptr<Engine::Graphics::IGraphicsBuffer> CreateDeviceLocalBuffer(VkBufferUsageFlags vkUsage,
        Engine::Graphics::IGraphicsBuffer::Usage usage, uint64_t sizeBytes, const void* initialData,
        uint32_t elementStride);
    // A memory type for a buffer whose video memory ran out: host-visible, not device-local
    // (UINT32_MAX: none in `typeBits`).
    uint32_t SystemMemoryType(uint32_t typeBits) const;
    std::atomic<uint64_t> m_systemFallbackBytes{0};
    VkQueue m_queue;
    uint32_t m_queueFamily;
    VkPhysicalDevice m_physicalDevice;
    VkDevice m_device;
    std::shared_ptr<VulkanUploadRecycler> m_recycler = std::make_shared<VulkanUploadRecycler>(m_device);
    std::shared_ptr<VulkanMemoryArena> m_arena = std::make_shared<VulkanMemoryArena>(m_device);
    std::shared_ptr<VulkanUploadBatcher> m_batcher;   // made with the first static buffer
    std::mutex m_batcherMutex;
};
}
#endif
