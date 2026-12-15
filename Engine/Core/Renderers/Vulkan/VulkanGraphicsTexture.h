#pragma once
#if defined(ENGINE_VULKAN_ENABLED)

#include "Core/Graphics/IGraphicsTexture.h"
#include "Core/Renderers/Vulkan/VulkanCommon.h"

#include <array>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <atomic>


namespace Engine::Renderers
{
class VulkanGraphicsTexture;
class VulkanGraphicsBuffer;

class VulkanTextureSystem : public std::enable_shared_from_this<VulkanTextureSystem>
{
public:
    VulkanTextureSystem(
        VkPhysicalDevice physicalDevice,
        VkDevice device,
        VkQueue queue,
        uint32_t queueFamily);
    ~VulkanTextureSystem();
    void Shutdown();
    void RegisterTexture(VulkanGraphicsTexture* texture);
    void UnregisterTexture(VulkanGraphicsTexture* texture);

    std::shared_ptr<VulkanGraphicsTexture> CreateTexture(
        uint32_t width, uint32_t height, const uint8_t* rgbaPixels,
        uint32_t mipLevels, Engine::Graphics::GraphicsTextureFormat format,
        bool srgb = true, uint32_t layers = 1, bool arrayView = false);
    std::shared_ptr<VulkanGraphicsTexture> CreateDepthTexture(
        uint32_t width, uint32_t height);
    // Binds the material set for these slots (cached per frame slot) and returns it.
    // `compatibility` names the family of identically defined pipeline layouts it was bound
    // with (VulkanPipelineState::GetMaterialLayout).
    VkDescriptorSet Bind(
        VkCommandBuffer commands,
        VkPipelineLayout pipelineLayout,
        const std::array<const VulkanGraphicsTexture*, 30>& textures,
        const std::array<const VulkanGraphicsBuffer*, 10>& buffers,
        VkDescriptorSetLayout compatibility = VK_NULL_HANDLE);
    // Whether `set` is still the material set Bind last bound on this thread to `commands`
    // for pipelines of this compatibility family, in the current frame (sets are recycled
    // between frames). A context whose slots have not changed then skips Bind and its key
    // (D1 stage 4).
    bool IsBound(VkCommandBuffer commands, VkDescriptorSetLayout compatibility, VkDescriptorSet set) const;
    // Another graphics set was bound on this thread's command buffer outside Bind (post-process).
    static void ForgetBoundSet();
    VkDescriptorSetLayout GetDescriptorSetLayout() const { return m_layout; }
    VkSampler GetSampler() const { return m_sampler; }
    // Set 1 of the graphics pipeline layout: the per-draw storage buffers (see the constructor).
    static constexpr uint32_t DrawBufferCount = 4;
    static constexpr uint32_t DrawBufferBindings[DrawBufferCount] = { 11, 12, 46, 47 };
    VkDescriptorSetLayout GetDrawSetLayout() const { return m_drawLayout; }
    // Bound for an empty slot.
    VkBuffer GetDummyBuffer() const { return m_dummyBuffer; }
    VkDevice GetDevice() const { return m_device; }
    VkPhysicalDevice GetPhysicalDevice() const { return m_physicalDevice; }
    void PrepareFrame(uint32_t frameSlot);
    void PollUploads();
    uint64_t PendingUploadBytes() const;
    bool UploadComplete(VkImage image) const;
    void ReleaseUploadedImage(VulkanImageResource& image);
    uint64_t EstimateAllocationBytes(uint32_t, uint32_t, uint32_t,
        Engine::Graphics::GraphicsTextureFormat, bool) const;
    bool SupportsBlockCompression() const;

private:
    struct TextureKey
    {
        std::array<VkImageView, 30> views{};
        std::array<uint64_t,30> identities{};
        std::array<VkBuffer, 10> buffers{};
        std::array<uint64_t, 10> bufferIdentities{};
        bool operator==(const TextureKey& other) const
        {
            return views == other.views && identities == other.identities && buffers == other.buffers && bufferIdentities == other.bufferIdentities;
        }
    };
    struct TextureKeyHash
    {
        size_t operator()(const TextureKey& key) const;
    };

    VulkanImageResource Upload(
        uint32_t width, uint32_t height, const uint8_t* rgbaPixels,
        uint32_t mipLevels, Engine::Graphics::GraphicsTextureFormat format,
        bool srgb = true, uint32_t layers = 1, bool arrayView = false);

    VkPhysicalDevice m_physicalDevice = VK_NULL_HANDLE;
    VkDevice m_device = VK_NULL_HANDLE;
    VkQueue m_queue = VK_NULL_HANDLE;
    uint32_t m_queueFamily = 0;
    VkDescriptorSetLayout m_layout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_drawLayout = VK_NULL_HANDLE;
    VkSampler m_sampler = VK_NULL_HANDLE;
    VkBuffer m_dummyBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_dummyBufferMemory = VK_NULL_HANDLE;
    VulkanImageResource m_white;
    // Default for the terrain array bindings (logical slots 12-15),
    // whose shader declarations are 2D arrays.
    VulkanImageResource m_whiteArray;
    struct DescriptorFrame
    {
        std::vector<VkDescriptorPool> pools;
        size_t activePool=0;
        // Sets per pool these pools were created with
        // (MaterialCacheSettings::descriptorSetsPerPool).
        uint32_t setsPerPool=0;
        std::unordered_map<TextureKey,VkDescriptorSet,TextureKeyHash> sets;
    };
    std::vector<DescriptorFrame> m_descriptorFrames;
    size_t m_descriptorFrame=0;
    // Advances at every PrepareFrame: a set bound in an earlier frame may be recycled.
    std::atomic<uint64_t> m_frameSerial{1};
    struct BoundSet
    {
        VkCommandBuffer commands = VK_NULL_HANDLE;
        VkDescriptorSetLayout compatibility = VK_NULL_HANDLE;
        VkDescriptorSet set = VK_NULL_HANDLE;
        uint64_t frameSerial = 0;
    };
    static thread_local BoundSet s_boundSet;
    VkDescriptorPool CreateDescriptorPool(uint32_t setsPerPool);
    std::unordered_set<VulkanGraphicsTexture*> m_liveTextures;
    struct PendingUpload
    {
        VkFence fence = VK_NULL_HANDLE;
        VkCommandPool pool = VK_NULL_HANDLE;
        VkBuffer staging = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImage image = VK_NULL_HANDLE;
        VulkanImageResource retiredImage{};
        uint64_t bytes = 0;
        std::shared_ptr<Engine::Graphics::IGraphicsTexture> owner;
    };
    std::vector<PendingUpload> m_uploads;
    // Guards m_uploads and m_liveTextures: textures are created on the
    // recording side while the render thread polls uploads (pipelined
    // recording), and released on whichever thread drops the last owner.
    // Recursive: releasing an upload's owner can unregister its texture.
    mutable std::recursive_mutex m_uploadMutex;
};

// Editor UI images of engine textures (IGraphicsTexture::GetUiHandle): an ImGui descriptor per
// texture, made on first use through the hooks VulkanEditorRenderer installs (none in the game,
// where GetUiHandle is null). A texture an image drew stays alive until that frame's submission
// completes, and descriptors are freed on the editor's frame thread, which owns ImGui's pool.
class VulkanUiTextures
{
public:
    using RegisterHook = std::function<void*(VkSampler, VkImageView, VkImageLayout)>;
    using UnregisterHook = std::function<void(void*)>;
    // Empty hooks (UI shut down) drop every registration: the pool they came from is gone.
    static void SetHooks(RegisterHook registerTexture, UnregisterHook unregisterTexture);
    // UI thread, while drawing a frame. `handle`/`generation` are the texture's cache.
    static void* Acquire(const VulkanGraphicsTexture& texture, VkSampler sampler,
        void*& handle, uint64_t& generation);
    // Any thread: the texture is being destroyed.
    static void Release(void* handle, uint64_t generation);
    // Editor frame thread: the frame that drew the acquired images was submitted as `token`.
    static void FrameSubmitted(uint64_t token);
    // Editor frame thread, before the UI draws: release finished frames, free descriptors.
    static void Collect(const std::function<bool(uint64_t)>& complete);
};

class VulkanGraphicsTexture final : public Engine::Graphics::IGraphicsTexture
{
public:
    VulkanGraphicsTexture(
        std::shared_ptr<VulkanTextureSystem> system,
        VulkanImageResource image);
    ~VulkanGraphicsTexture() override;
    void* GetNativeHandle() const override
    {
        return reinterpret_cast<void*>(m_image.image);
    }
    void* GetUiHandle() const override;
    VkImageView GetView() const { return m_image.view; }
    uint64_t GetIdentity() const { return m_identity; }
    // Dedicated image allocation size (excludes staging and descriptors).
    bool IsUploadComplete() const override { return !m_system || m_system->UploadComplete(m_image.image); }
    uint64_t GetAllocationSizeBytes() const override
    {
        if (!m_system || !m_system->GetDevice() || !m_image.image) return 0;
        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(m_system->GetDevice(), m_image.image, &requirements);
        return requirements.size;
    }
    bool IsDepthTarget() const { return m_framebuffer != VK_NULL_HANDLE; }
    VkRenderPass GetRenderPass() const { return m_renderPass; }
    VkRenderPass GetLoadRenderPass() const { return m_loadRenderPass; }
    VkFramebuffer GetFramebuffer() const { return m_framebuffer; }
    uint32_t GetWidth() const { return m_width; }
    uint32_t GetHeight() const { return m_height; }
    void SetDepthTargetResources(VulkanImageResource color,
        VkRenderPass renderPass, VkRenderPass loadRenderPass, VkFramebuffer framebuffer,
        uint32_t width, uint32_t height);

private:
    friend class VulkanTextureSystem;
    inline static std::atomic<uint64_t> s_nextIdentity{1};
    uint64_t m_identity=s_nextIdentity.fetch_add(1,std::memory_order_relaxed);
    void ReleaseImage(VkDevice device);
    std::shared_ptr<VulkanTextureSystem> m_system;
    VulkanImageResource m_image;
    VulkanImageResource m_depthColor;
    VkRenderPass m_renderPass = VK_NULL_HANDLE;
    VkRenderPass m_loadRenderPass = VK_NULL_HANDLE;
    VkFramebuffer m_framebuffer = VK_NULL_HANDLE;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    bool m_arrayView = false;
    mutable void* m_uiHandle = nullptr;
    mutable uint64_t m_uiGeneration = 0;
};

class VulkanTextureFactory final : public Engine::Graphics::IGraphicsTextureFactory
{
public:
    explicit VulkanTextureFactory(std::shared_ptr<VulkanTextureSystem> system)
        : m_system(std::move(system)) {}
    void PollUploads() override { m_system->PollUploads(); }
    uint64_t GetPendingUploadBytes() const override { return m_system->PendingUploadBytes(); }
    uint64_t EstimateAllocationBytes(uint32_t w, uint32_t h, uint32_t levels,
        Engine::Graphics::GraphicsTextureFormat format, bool srgb = true) const override
    { return m_system->EstimateAllocationBytes(w,h,levels,format,srgb); }
    bool SupportsBlockCompression() const override
    { return m_system && m_system->SupportsBlockCompression(); }
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> CreateTexture2D(
        uint32_t width, uint32_t height, const uint8_t* rgbaPixels,
        uint32_t mipLevels, Engine::Graphics::GraphicsTextureFormat format,
        bool srgb = true) override;
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> CreateTexture2DArray(
        uint32_t width, uint32_t height, uint32_t layers, const uint8_t* pixels,
        uint32_t mipLevels, Engine::Graphics::GraphicsTextureFormat format,
        bool srgb = true) override;
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> CreateDepthTexture2D(
        uint32_t width, uint32_t height) override;

private:
    std::shared_ptr<VulkanTextureSystem> m_system;
};
}
#endif
