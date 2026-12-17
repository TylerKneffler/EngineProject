#include "pch.h"
#if defined(ENGINE_VULKAN_ENABLED)
#include "Core/Renderers/Vulkan/VulkanGraphicsBuffer.h"
#include "Core/Renderers/Vulkan/VulkanQueueMutex.h"


namespace Engine::Renderers
{
VulkanGraphicsBuffer::VulkanGraphicsBuffer(VkDevice device, VkBuffer buffer, VkDeviceMemory memory,
    Usage usage, AccessMode access, uint64_t size, void* mapped)
    : m_device(device), m_buffer(buffer), m_memory(memory), m_usage(usage),
      m_access(access), m_size(size), m_mapped(mapped) {}

VulkanMemoryArena::~VulkanMemoryArena()
{
    std::lock_guard lock(m_mutex);
    for (auto& block : m_blocks)
    {
        if (block.whole) vkDestroyBuffer(m_device, block.whole, nullptr);
        if (block.mapped) vkUnmapMemory(m_device, block.memory);
        if (block.memory) vkFreeMemory(m_device, block.memory, nullptr);
    }
    m_blocks.clear();
}

bool VulkanMemoryArena::Allocate(uint32_t memoryType, VkDeviceSize size, VkDeviceSize alignment, Range& range,
    bool mapped, VkDeviceSize growBeyond)
{
    if (size == 0 || size > LargestRange) return false;
    alignment = std::max<VkDeviceSize>(alignment, 1);
    std::lock_guard lock(m_mutex);
    const auto carve = [&](size_t index) {
        auto& block = m_blocks[index];
        if (block.largest < size) return false;
        VkDeviceSize largest = 0;
        for (auto it = block.free.begin(); it != block.free.end(); ++it)
        {
            const VkDeviceSize start = it->first, end = it->first + it->second;
            const VkDeviceSize aligned = (start + alignment - 1) / alignment * alignment;
            largest = std::max(largest, it->second);
            if (aligned + size > end) continue;
            block.free.erase(it);
            if (aligned > start) block.free[start] = aligned - start;
            if (aligned + size < end) block.free[aligned + size] = end - aligned - size;
            block.used += size;
            range = {block.memory, aligned, size, index,
                block.mapped ? static_cast<void*>(static_cast<char*>(block.mapped) + aligned) : nullptr,
                block.whole};
            return true;   // `largest` stays an upper bound
        }
        block.largest = largest;   // searched it all: exact
        return false;
    };
    for (size_t index = 0; index < m_blocks.size(); ++index)
        if (m_blocks[index].memory && m_blocks[index].type == memoryType &&
            (m_blocks[index].mapped != nullptr) == mapped && carve(index)) return true;
    if (growBeyond != ~VkDeviceSize(0))
    {
        VkDeviceSize held = 0;
        for (const auto& block : m_blocks)
            if (block.memory && block.type == memoryType) held += BlockSize;
        if (held + BlockSize > growBeyond) return false;
        std::fprintf(stderr, "[Vulkan] memory type %u (capped): %llu of %llu MB in blocks\n", memoryType,
            static_cast<unsigned long long>((held + BlockSize) >> 20), static_cast<unsigned long long>(growBeyond >> 20));
    }
    // A new block (in a freed slot if there is one).
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocation.allocationSize = BlockSize;
    allocation.memoryTypeIndex = memoryType;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VulkanMemoryTag tag(mapped ? "buffers: arena (mapped)" : "buffers: arena (device)");
    if (vkAllocateMemory(m_device, &allocation, nullptr, &memory) != VK_SUCCESS) return false;
    void* base = nullptr;
    if (mapped && vkMapMemory(m_device, memory, 0, VK_WHOLE_SIZE, 0, &base) != VK_SUCCESS)
    {
        vkFreeMemory(m_device, memory, nullptr);
        return false;
    }
    // The buffer over the whole block (Block::whole).
    VkBufferCreateInfo wholeInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    wholeInfo.size = BlockSize;
    wholeInfo.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    wholeInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkBuffer whole = VK_NULL_HANDLE;
    if (vkCreateBuffer(m_device, &wholeInfo, nullptr, &whole) == VK_SUCCESS)
    {
        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(m_device, whole, &requirements);
        if (requirements.size > BlockSize || !(requirements.memoryTypeBits & (1u << memoryType)) ||
            vkBindBufferMemory(m_device, whole, memory, 0) != VK_SUCCESS)
        {
            vkDestroyBuffer(m_device, whole, nullptr);
            whole = VK_NULL_HANDLE;
        }
    }
    else whole = VK_NULL_HANDLE;
    size_t index = m_blocks.size();
    for (size_t i = 0; i < m_blocks.size(); ++i)
        if (!m_blocks[i].memory) { index = i; break; }
    if (index == m_blocks.size()) m_blocks.emplace_back();
    auto& block = m_blocks[index];
    block.memory = memory;
    block.type = memoryType;
    block.mapped = base;
    block.whole = whole;
    block.used = 0;
    block.largest = BlockSize;
    block.free.clear();
    block.free[0] = BlockSize;
    const bool carved = carve(index);
    if (VulkanMemoryTallyOn())
    {
        // How full this type's blocks are (ENGINE_VULKAN_MEMORY_LOG): held against used.
        size_t blocks = 0;
        VkDeviceSize used = 0;
        for (const auto& other : m_blocks)
            if (other.memory && other.type == memoryType && (other.mapped != nullptr) == mapped)
            {
                ++blocks;
                used += other.used;
            }
        std::fprintf(stderr, "[VulkanMemory] arena type %u%s: %zu blocks (%llu MB held), %.1f MB used" "\n",
            memoryType, mapped ? " mapped" : "", blocks, static_cast<unsigned long long>((blocks * BlockSize) >> 20),
            double(used) / 1048576.0);
    }
    return carved;
}

void VulkanMemoryArena::Free(const Range& range)
{
    std::lock_guard lock(m_mutex);
    if (range.block >= m_blocks.size()) return;
    auto& block = m_blocks[range.block];
    if (block.memory != range.memory) return;
    // Back into the free list, merged with its neighbours.
    VkDeviceSize start = range.offset, size = range.size;
    auto next = block.free.lower_bound(start);
    if (next != block.free.begin())
    {
        auto previous = std::prev(next);
        if (previous->first + previous->second == start)
        {
            start = previous->first;
            size += previous->second;
            block.free.erase(previous);
        }
    }
    if (next != block.free.end() && start + size == next->first)
    {
        size += next->second;
        block.free.erase(next);
    }
    block.free[start] = size;
    block.largest = std::max(block.largest, size);
    block.used -= std::min(block.used, range.size);
    if (block.used > 0) return;
    // Empty: kept as the one spare of its type, else given back.
    const bool spare = std::none_of(m_blocks.begin(), m_blocks.end(), [&](const Block& other) {
        return &other != &block && other.memory && other.type == block.type &&
            (other.mapped != nullptr) == (block.mapped != nullptr) && other.used == 0;
    });
    if (spare) return;
    if (block.whole) vkDestroyBuffer(m_device, block.whole, nullptr);
    if (block.mapped) vkUnmapMemory(m_device, block.memory);
    vkFreeMemory(m_device, block.memory, nullptr);
    block.memory = VK_NULL_HANDLE;
    block.whole = VK_NULL_HANDLE;
    block.mapped = nullptr;
    block.free.clear();
}

VulkanUploadRecycler::~VulkanUploadRecycler()
{
    std::lock_guard lock(m_mutex);
    for (auto& slot : m_free) Destroy(slot);
    m_free.clear();
}

void VulkanUploadRecycler::Destroy(VulkanUploadSlot& slot) const
{
    slot.staging.reset();
    if (slot.fence) vkDestroyFence(m_device, slot.fence, nullptr);
    if (slot.pool) vkDestroyCommandPool(m_device, slot.pool, nullptr);   // frees its command buffer
    slot = {};
}

bool VulkanUploadRecycler::Take(uint64_t size, VulkanUploadSlot& slot)
{
    std::lock_guard lock(m_mutex);
    if (m_free.empty()) return false;
    // The smallest staging that holds it, else the largest (its staging replaced).
    size_t best = m_free.size();
    for (size_t i = 0; i < m_free.size(); ++i)
        if (m_free[i].capacity >= size && (best == m_free.size() || m_free[i].capacity < m_free[best].capacity))
            best = i;
    if (best == m_free.size())
        best = size_t(std::max_element(m_free.begin(), m_free.end(), [](const auto& a, const auto& b) {
            return a.capacity < b.capacity; }) - m_free.begin());
    m_keptBytes -= m_free[best].capacity;
    slot = std::move(m_free[best]);
    m_free.erase(m_free.begin() + std::ptrdiff_t(best));
    return true;
}

void VulkanUploadRecycler::Give(VulkanUploadSlot slot)
{
    vkResetFences(m_device, 1, &slot.fence);
    vkResetCommandPool(m_device, slot.pool, 0);
    if (slot.capacity > MaximumKeptStaging)
    {
        slot.staging.reset();   // a one-off large upload keeps its pool and fence only
        slot.capacity = 0;
    }
    std::lock_guard lock(m_mutex);
    if (m_free.size() >= MaximumSlots || m_keptBytes + slot.capacity > MaximumKeptBytes)
    {
        Destroy(slot);
        return;
    }
    m_keptBytes += slot.capacity;
    m_free.push_back(std::move(slot));
}

bool VulkanPendingUpload::Poll()
{
    if (!m_submitted.load()) return false;
    std::lock_guard lock(m_mutex);
    if (!m_done && vkGetFenceStatus(m_device, m_slot.fence) == VK_SUCCESS) Release();
    return m_done;
}

void VulkanPendingUpload::Wait()
{
    // Still recording or full but not sent: send it first, or its fence never signals.
    if (!m_submitted.load())
    {
        if (const auto batcher = m_batcher.lock()) batcher->Submit();
        if (!m_submitted.load())
        {
            // No batcher left to send it (never recorded): nothing runs on the GPU.
            std::lock_guard lock(m_mutex);
            if (!m_done) Release();
            return;
        }
    }
    std::lock_guard lock(m_mutex);
    if (m_done) return;
    vkWaitForFences(m_device, 1, &m_slot.fence, VK_TRUE, UINT64_MAX);
    Release();
}

void VulkanPendingUpload::Release()
{
    m_extraStaging.clear();
    if (m_slot.pool)
    {
        if (m_submitted.load()) m_recycler->Give(std::move(m_slot));
        else m_recycler->Destroy(m_slot);   // never submitted: its fence is unsignalled, Give would keep it so
    }
    m_slot = {};
    m_done = true;
}

std::shared_ptr<VulkanPendingUpload> VulkanUploadBatcher::NewBatch(const std::shared_ptr<VulkanUploadBatcher>& self)
{
    using Buffer = Engine::Graphics::IGraphicsBuffer;
    // A recycled slot (pool, command buffer, fence, staging), else a new one; destroyed on failure.
    struct SlotGuard {
        VulkanUploadRecycler& recycler; VulkanUploadSlot slot;
        ~SlotGuard() { recycler.Destroy(slot); }
    } upload{*m_recycler};
    if (!m_recycler->Take(BatchStaging, upload.slot))
    {
        VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT; poolInfo.queueFamilyIndex = m_queueFamily;
        VkCheck(vkCreateCommandPool(m_device, &poolInfo, nullptr, &upload.slot.pool), "vkCreateCommandPool(static geometry)");
        VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocate.commandPool = upload.slot.pool; allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; allocate.commandBufferCount = 1;
        VkCheck(vkAllocateCommandBuffers(m_device, &allocate, &upload.slot.commands), "vkAllocateCommandBuffers(static geometry)");
        VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VkCheck(vkCreateFence(m_device, &fenceInfo, nullptr, &upload.slot.fence), "vkCreateFence(static geometry)");
    }
    if (!upload.slot.staging || upload.slot.capacity < BatchStaging)
    {
        upload.slot.staging.reset();
        upload.slot.staging = m_makeStaging(BatchStaging);
        upload.slot.capacity = BatchStaging;
    }
    auto batch = std::make_shared<VulkanPendingUpload>(m_device, std::move(upload.slot), m_recycler, self);
    upload.slot = {};
    return batch;
}

std::shared_ptr<VulkanPendingUpload> VulkanUploadBatcher::Record(const std::shared_ptr<VulkanUploadBatcher>& self,
    VkBuffer destination, const void* data, uint64_t size)
{
    bool submit = false;
    std::shared_ptr<VulkanPendingUpload> batch;
    {
        std::lock_guard lock(m_mutex);
        const uint64_t offset = m_open ? (m_open->m_used + 15) & ~uint64_t(15) : 0;
        // A copy that does not fit closes the batch (one larger than a whole batch's staging
        // gets a staging buffer of its own in the open batch).
        if (m_open && size <= BatchStaging && offset + size > BatchStaging)
        {
            m_full.push_back(std::move(m_open));
            submit = true;
        }
        if (!m_open) m_open = NewBatch(self);
        batch = m_open;
        VkBuffer source = VK_NULL_HANDLE;
        uint64_t at = 0;
        if (size > BatchStaging)
        {
            batch->m_extraStaging.push_back(m_makeStaging(size));
            std::memcpy(batch->m_extraStaging.back()->Map(), data, size_t(size));
            source = static_cast<VulkanGraphicsBuffer*>(batch->m_extraStaging.back().get())->GetBuffer();
        }
        else
        {
            at = (batch->m_used + 15) & ~uint64_t(15);
            std::memcpy(static_cast<uint8_t*>(batch->m_slot.staging->Map()) + at, data, size_t(size));
            batch->m_used = at + size;
            source = static_cast<VulkanGraphicsBuffer*>(batch->m_slot.staging.get())->GetBuffer();
        }
        VkCommandBuffer commands = batch->m_slot.commands;
        if (batch->m_copies++ == 0)
        {
            VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            VkCheck(vkBeginCommandBuffer(commands, &begin), "vkBeginCommandBuffer(static geometry)");
        }
        const VkBufferCopy copy{at, 0, size};
        vkCmdCopyBuffer(commands, source, destination, 1, &copy);
    }
    if (submit) Submit();
    return batch;
}

void VulkanUploadBatcher::Submit()
{
    std::lock_guard queueLock(VulkanQueueMutex());
    SubmitHoldingQueue();
}

void VulkanUploadBatcher::SubmitHoldingQueue()
{
    std::lock_guard lock(m_mutex);
    if (m_open && m_open->m_copies) m_full.push_back(std::move(m_open));
    for (auto& batch : m_full)
    {
        VkCommandBuffer commands = batch->m_slot.commands;
        // One barrier for the whole batch: its copies before any use by everything submitted
        // after it (the frames): vertex input, and since device-local Default buffers come
        // through here too, shader, index and indirect reads and later writes.
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0,
            1, &barrier, 0, nullptr, 0, nullptr);
        VkCheck(vkEndCommandBuffer(commands), "vkEndCommandBuffer(static geometry)");
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO}; submit.commandBufferCount = 1; submit.pCommandBuffers = &commands;
        VkCheck(vkQueueSubmit(m_queue, 1, &submit, batch->m_slot.fence), "vkQueueSubmit(static geometry)");
        batch->m_submitted.store(true);
        m_running.push_back(std::move(batch));
    }
    m_full.clear();
}

void VulkanUploadBatcher::Reap()
{
    std::lock_guard lock(m_mutex);
    m_running.erase(std::remove_if(m_running.begin(), m_running.end(),
        [](const std::shared_ptr<VulkanPendingUpload>& batch) { return batch->Poll(); }), m_running.end());
}

void VulkanUploadBatcher::WaitAll()
{
    Submit();
    std::vector<std::shared_ptr<VulkanPendingUpload>> running;
    {
        std::lock_guard lock(m_mutex);
        running.swap(m_running);
    }
    for (auto& batch : running) batch->Wait();
}

VulkanBufferFactory::~VulkanBufferFactory()
{
    VulkanRemoveSubmitHook(this);
    if (m_batcher) m_batcher->WaitAll();
}

VulkanGraphicsBuffer::~VulkanGraphicsBuffer()
{
    if (m_upload) m_upload->Wait();   // the GPU may still be copying into it
    if (m_mapped && m_memory) vkUnmapMemory(m_device, m_memory);   // an arena range's block stays mapped
    if (m_buffer) vkDestroyBuffer(m_device, m_buffer, nullptr);
    if (m_memory) vkFreeMemory(m_device, m_memory, nullptr);
    if (m_arena) m_arena->Free(m_range);
}

std::unique_ptr<Engine::Graphics::IGraphicsBuffer> VulkanBufferFactory::CreateBuffer(
    Engine::Graphics::IGraphicsBuffer::Usage usage, Engine::Graphics::IGraphicsBuffer::AccessMode access,
    uint64_t sizeBytes, const void* initialData, uint32_t elementStride)
{
    VkBufferUsageFlags vkUsage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    switch (usage)
    {
        case Engine::Graphics::IGraphicsBuffer::Usage::ConstantBuffer: vkUsage |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT; break;
        case Engine::Graphics::IGraphicsBuffer::Usage::VertexBuffer: vkUsage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT; break;
        case Engine::Graphics::IGraphicsBuffer::Usage::IndexBuffer: vkUsage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT; break;
        case Engine::Graphics::IGraphicsBuffer::Usage::ShaderResource: vkUsage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT; break;
        case Engine::Graphics::IGraphicsBuffer::Usage::StorageBuffer: vkUsage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT; break;
    }
    // GPU-only buffers (compute outputs, depth copies, cull lists) in device memory, as D3D12's
    // DEFAULT heap: host-visible memory is system RAM on a discrete GPU, and ambient occlusion
    // read its depth copy across PCIe (17.5 of 72 ms a frame in Midtown, D2 2026-12-07).
    // Constant buffers stay mapped: SetConstantBuffer pushes their bytes from the CPU.
    // ENGINE_VULKAN_DEVICE_LOCAL_BUFFERS=0: every buffer host-visible as before (A/B).
    static const bool deviceLocal = [] {
        const char* value = std::getenv("ENGINE_VULKAN_DEVICE_LOCAL_BUFFERS");
        return !(value && value[0] == '0');
    }();
    if (deviceLocal && sizeBytes && access == Engine::Graphics::IGraphicsBuffer::AccessMode::Default &&
        usage != Engine::Graphics::IGraphicsBuffer::Usage::ConstantBuffer && (!initialData || m_queue))
        return CreateDeviceLocalBuffer(vkUsage, usage, sizeBytes, initialData, elementStride);
    // Buffers the CPU fills each frame for the GPU to read (instance data, object records,
    // dynamic geometry) in CPU-writable video memory where the GPU has it (resizable BAR):
    // in system memory every vertex shader read crosses PCIe. Not constant buffers (their bytes
    // are read back on the CPU for push constants, and CPU reads of this memory are slow) nor
    // readback. ENGINE_VULKAN_REBAR_UPLOADS=0: system memory as before (A/B).
    static const bool barUploads = [] {
        const char* value = std::getenv("ENGINE_VULKAN_REBAR_UPLOADS");
        return !(value && value[0] == '0');
    }();
    return CreateMappedBuffer(vkUsage, usage, access, sizeBytes, initialData, elementStride,
        barUploads && access == Engine::Graphics::IGraphicsBuffer::AccessMode::Upload &&
        usage != Engine::Graphics::IGraphicsBuffer::Usage::ConstantBuffer);
}

const VulkanBufferFactory::BarMemory& VulkanBufferFactory::Bar()
{
    std::call_once(m_barOnce, [this] {
        VkPhysicalDeviceMemoryProperties properties{};
        vkGetPhysicalDeviceMemoryProperties(m_physicalDevice, &properties);
        constexpr VkMemoryPropertyFlags wanted = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        for (uint32_t i = 0; i < properties.memoryTypeCount; ++i)
        {
            const auto& type = properties.memoryTypes[i];
            const VkDeviceSize heap = properties.memoryHeaps[type.heapIndex].size;
            if ((type.propertyFlags & wanted) == wanted && heap >= (VkDeviceSize(1) << 30))
            {
                // A quarter of video memory at most (engine-internal): textures and static
                // geometry keep the rest. ENGINE_VULKAN_REBAR_MB: another cap (A/B).
                VkDeviceSize share = heap / 4;
                if (const char* value = std::getenv("ENGINE_VULKAN_REBAR_MB"))
                    share = VkDeviceSize(std::max(0, std::atoi(value))) << 20;
                m_bar = {i, share};
                break;
            }
        }
    });
    return m_bar;
}

std::unique_ptr<Engine::Graphics::IGraphicsBuffer> VulkanBufferFactory::CreateMappedBuffer(
    VkBufferUsageFlags vkUsage, Engine::Graphics::IGraphicsBuffer::Usage usage,
    Engine::Graphics::IGraphicsBuffer::AccessMode access, uint64_t sizeBytes, const void* initialData,
    uint32_t elementStride, bool deviceMemory)
{
    VkBufferCreateInfo bufferInfo{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    bufferInfo.size = sizeBytes;
    bufferInfo.usage = vkUsage;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkCheck(vkCreateBuffer(m_device, &bufferInfo, nullptr, &buffer), "vkCreateBuffer");
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(m_device, buffer, &requirements);
    uint32_t memoryType = VulkanFindMemoryType(m_physicalDevice, requirements.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    // Buffers the CPU reads, constant buffers (SetConstantBuffer copies every draw's push
    // constants out of them) and readback, in the cached host type where there is one: the
    // first coherent type is write-combined, and every CPU read of it goes to memory uncached
    // (D1 stage 4, 2026-12-07). ENGINE_VULKAN_CACHED_CPU_READS=0: as before (A/B).
    static const bool cachedReads = [] {
        const char* value = std::getenv("ENGINE_VULKAN_CACHED_CPU_READS");
        return !(value && value[0] == '0');
    }();
    if (cachedReads && !deviceMemory && (usage == Engine::Graphics::IGraphicsBuffer::Usage::ConstantBuffer ||
        access == Engine::Graphics::IGraphicsBuffer::AccessMode::Readback))
    {
        VkPhysicalDeviceMemoryProperties properties{};
        vkGetPhysicalDeviceMemoryProperties(m_physicalDevice, &properties);
        constexpr VkMemoryPropertyFlags cached = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
            VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
        for (uint32_t i = 0; i < properties.memoryTypeCount; ++i)
            if ((requirements.memoryTypeBits & (1u << i)) &&
                (properties.memoryTypes[i].propertyFlags & cached) == cached &&
                !(properties.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
            {
                memoryType = i;
                break;
            }
    }
    // A range of a mapped arena block, or (too large, or no block to be had) its own memory.
    // Video memory only as arena ranges within its share; anything else in system memory.
    VulkanMemoryArena::Range range;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void* mapped = nullptr;
    bool inBar = false;
    if (deviceMemory)
    {
        const BarMemory& bar = Bar();
        inBar = bar.type != UINT32_MAX && (requirements.memoryTypeBits & (1u << bar.type)) &&
            m_arena->Allocate(bar.type, requirements.size, requirements.alignment, range, true, bar.share);
    }
    if (inBar || m_arena->Allocate(memoryType, requirements.size, requirements.alignment, range, true))
    {
        if (vkBindBufferMemory(m_device, buffer, range.memory, range.offset) != VK_SUCCESS)
        {
            m_arena->Free(range);
            vkDestroyBuffer(m_device, buffer, nullptr);
            VkCheck(VK_ERROR_INITIALIZATION_FAILED, "vkBindBufferMemory(arena)");
        }
        mapped = range.mapped;
    }
    else
    {
        VkMemoryAllocateInfo allocation{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        allocation.allocationSize = requirements.size;
        allocation.memoryTypeIndex = memoryType;
        VulkanMemoryTag tag("buffers: mapped (own)");
        VkCheck(vkAllocateMemory(m_device, &allocation, nullptr, &memory), "vkAllocateMemory(buffer)");
        VkCheck(vkBindBufferMemory(m_device, buffer, memory, 0), "vkBindBufferMemory");
        VkCheck(vkMapMemory(m_device, memory, 0, sizeBytes, 0, &mapped), "vkMapMemory");
    }
    if (initialData) std::memcpy(mapped, initialData, static_cast<size_t>(sizeBytes));
    auto result = std::make_unique<VulkanGraphicsBuffer>(
        m_device, buffer, memory, usage, access, sizeBytes, mapped);
    if (!memory) result->SetArenaRange(m_arena, range);
    result->SetElementStride(elementStride);
    return result;
}

std::unique_ptr<Engine::Graphics::IGraphicsBuffer> VulkanBufferFactory::CreateStaticVertexBuffer(
    uint64_t sizeBytes, const void* initialData)
{
    if(!m_queue || !initialData || !sizeBytes)
        return IGraphicsBufferFactory::CreateStaticVertexBuffer(sizeBytes,initialData);
    return CreateDeviceLocalBuffer(VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT, Engine::Graphics::IGraphicsBuffer::Usage::VertexBuffer, sizeBytes,
        initialData, 0);
}

std::shared_ptr<VulkanUploadBatcher> VulkanBufferFactory::Batcher()
{
    using Buffer=Engine::Graphics::IGraphicsBuffer;
    std::shared_ptr<VulkanUploadBatcher> batcher;
    {
        std::lock_guard lock(m_batcherMutex);
        if(!m_batcher)
        {
            m_batcher=std::make_shared<VulkanUploadBatcher>(m_device,m_queue,m_queueFamily,m_recycler,
                // Staging: written once, copied once; system memory, not the video memory uploads use.
                [this](uint64_t size){ return CreateMappedBuffer(VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT|
                    VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,Buffer::Usage::VertexBuffer,Buffer::AccessMode::Upload,size,nullptr,0,false); });
            // The open batch reaches the queue before each frame (VulkanRenderCore::EndFrame).
            VulkanAddSubmitHook(this,[batcher=m_batcher]{ batcher->SubmitHoldingQueue(); });
        }
        batcher=m_batcher;
    }
    // Finished batches give back their staging memory.
    batcher->Reap();
    return batcher;
}

uint32_t VulkanBufferFactory::SystemMemoryType(uint32_t typeBits) const
{
    VkPhysicalDeviceMemoryProperties properties{};
    vkGetPhysicalDeviceMemoryProperties(m_physicalDevice, &properties);
    for (uint32_t i = 0; i < properties.memoryTypeCount; ++i)
    {
        const VkMemoryPropertyFlags flags = properties.memoryTypes[i].propertyFlags;
        if ((typeBits & (1u << i)) && (flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) &&
            !(flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
            return i;
    }
    return UINT32_MAX;
}

std::unique_ptr<Engine::Graphics::IGraphicsBuffer> VulkanBufferFactory::CreateDeviceLocalBuffer(
    VkBufferUsageFlags vkUsage, Engine::Graphics::IGraphicsBuffer::Usage usage, uint64_t sizeBytes,
    const void* initialData, uint32_t elementStride)
{
    using Buffer=Engine::Graphics::IGraphicsBuffer;
    const std::shared_ptr<VulkanUploadBatcher> batcher=initialData ? Batcher() : nullptr;
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size=sizeBytes;
    info.usage=vkUsage;
    info.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
    VkBuffer buffer=VK_NULL_HANDLE;
    VkCheck(vkCreateBuffer(m_device,&info,nullptr,&buffer),"vkCreateBuffer(device local)");
    // Its memory: a range of an arena block, or (too large, or no block to be had) its own.
    VkDeviceMemory memory=VK_NULL_HANDLE;
    VulkanMemoryArena::Range range;
    bool arenaRange=false;
    try {
        VkMemoryRequirements requirements{}; vkGetBufferMemoryRequirements(m_device,buffer,&requirements);
        const uint32_t memoryType=VulkanFindMemoryType(m_physicalDevice,requirements.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        arenaRange=m_arena->Allocate(memoryType,requirements.size,requirements.alignment,range);
        if(!arenaRange)
        {
            VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            allocation.allocationSize=requirements.size;
            allocation.memoryTypeIndex=memoryType;
            VkResult allocated;
            {
                VulkanMemoryTag tag("buffers: static geometry (own)");
                allocated=vkAllocateMemory(m_device,&allocation,nullptr,&memory);
            }
            // Video memory full: system memory. Vulkan does not page video memory out as WDDM
            // does for DX12; the frame failed instead (2026-12-14, Times Square, 4 GB laptop GPU).
            const uint32_t systemType=allocated==VK_ERROR_OUT_OF_DEVICE_MEMORY
                ? SystemMemoryType(requirements.memoryTypeBits) : UINT32_MAX;
            if(systemType!=UINT32_MAX)
            {
                memory=VK_NULL_HANDLE;
                // Reported on the first fallback and at every further 256 MB.
                const uint64_t before=m_systemFallbackBytes.fetch_add(requirements.size);
                const uint64_t after=before+requirements.size;
                if(before==0 || (before>>28)!=(after>>28))
                    std::fprintf(stderr,"[Vulkan] video memory full: static geometry in system memory (%llu MB so far)\n",
                        static_cast<unsigned long long>(after>>20));
                arenaRange=m_arena->Allocate(systemType,requirements.size,requirements.alignment,range);
                if(arenaRange) allocated=VK_SUCCESS;
                else
                {
                    allocation.memoryTypeIndex=systemType;
                    VulkanMemoryTag tag("buffers: static geometry (system)");
                    allocated=vkAllocateMemory(m_device,&allocation,nullptr,&memory);
                }
            }
            VkCheck(allocated,"vkAllocateMemory(static geometry)");
        }
        if(arenaRange)
            VkCheck(vkBindBufferMemory(m_device,buffer,range.memory,range.offset),"vkBindBufferMemory(static geometry)");
        else
            VkCheck(vkBindBufferMemory(m_device,buffer,memory,0),"vkBindBufferMemory(static geometry)");
    } catch(...) {
        vkDestroyBuffer(m_device,buffer,nullptr);
        if(memory) vkFreeMemory(m_device,memory,nullptr);
        if(arenaRange) m_arena->Free(range);
        throw;
    }
    auto destination=std::make_unique<VulkanGraphicsBuffer>(m_device,buffer,memory,
        usage,Buffer::AccessMode::Default,sizeBytes,nullptr);
    if(arenaRange) destination->SetArenaRange(m_arena,range);
    destination->SetElementStride(elementStride);
    // Batched: recorded with the other static buffers' copies and submitted when the batch is full
    // or before the next frame (VulkanUploadBatcher), not waited for: the frames' queue runs it
    // ahead of any draw that reads the buffer. Destroying the buffer waits for its batch.
    if(batcher) destination->SetPendingUpload(batcher->Record(batcher,buffer,initialData,sizeBytes));
    return destination;
}

}
#endif
