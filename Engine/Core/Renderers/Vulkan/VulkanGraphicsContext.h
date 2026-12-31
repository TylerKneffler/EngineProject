#pragma once
#if defined(ENGINE_VULKAN_ENABLED)
#include "Core/Graphics/IGraphicsContext.h"
#include "Core/Renderers/Vulkan/VulkanCommon.h"
#include "Core/Renderers/Vulkan/VulkanGraphicsTexture.h"
#include <atomic>
#include <memory>


namespace Engine::Renderers
{
class VulkanPipelineState;
class VulkanGraphicsBuffer;
struct VulkanOcclusionQueryState;
struct VulkanGpuTimingState;
struct VulkanComputeDescriptorArena;
class VulkanGraphicsContext : public Engine::Graphics::IGraphicsContext
{
public:
    VulkanGraphicsContext(
        VkCommandBuffer commandBuffer,
        std::shared_ptr<VulkanTextureSystem> textureSystem,
        std::shared_ptr<VulkanOcclusionQueryState> occlusionState,
        std::shared_ptr<VulkanGpuTimingState> gpuTimings,
        std::shared_ptr<VulkanComputeDescriptorArena> computeDescriptors)
        : m_commandBuffer(commandBuffer), m_textureSystem(std::move(textureSystem)),
          m_occlusionState(std::move(occlusionState)), m_gpuTimings(std::move(gpuTimings)),
          m_computeDescriptors(std::move(computeDescriptors)) {}
    void SetPipeline(const Engine::Graphics::IPipelineState* pipeline) override;
    // Binds m_pipeline for the pass in progress (its depth-only twin in a depth-only pass).
    void BindPipeline();
    void SetStencilReference(uint32_t reference) override;
    void SetConstantBuffer(uint32_t slot, const Engine::Graphics::IGraphicsBuffer* buffer, uint64_t offset = 0) override;
    void SetStructuredBuffer(uint32_t slot, const Engine::Graphics::IGraphicsBuffer* buffer) override;
    bool SetComputePipeline(const Engine::Graphics::IPipelineState* pipeline) override;
    void SetComputeConstants(const void* data, uint32_t size) override;
    void SetComputeReadBuffer(const Engine::Graphics::IGraphicsBuffer* buffer, uint32_t slot = 0) override;
    void SetComputeWriteBuffer(const Engine::Graphics::IGraphicsBuffer* buffer) override;
    void SetComputeWriteArena(const Engine::Graphics::IGraphicsBuffer* buffer) override;
    void DispatchCompute(uint32_t x, uint32_t y = 1, uint32_t z = 1) override;
    void StorageBarrier(const Engine::Graphics::IGraphicsBuffer* buffer) override;
    void StorageBarriers(const Engine::Graphics::IGraphicsBuffer* const* buffers, size_t count) override;
    bool BeginComputePass() override;
    void EndComputePass() override;
    bool SupportsSceneDepthCopy() const override;
    void CopySceneDepth(Engine::Graphics::IGraphicsBuffer* destination,
        uint32_t width, uint32_t height) override;
    bool SupportsSceneColorCopy() const override;
    void CopySceneColor(Engine::Graphics::IGraphicsBuffer* destination,
        uint32_t width, uint32_t height) override;
    bool SupportsIndirectDraws() const override { return true; }
    bool DrawInstancesIndirect(const Engine::Graphics::IGraphicsBuffer*, uint64_t, bool) override;
    bool CopyBuffer(const Engine::Graphics::IGraphicsBuffer* source,
        Engine::Graphics::IGraphicsBuffer* destination,
        uint64_t bytes = 0) override;
    void CopyBuffers(const BufferCopy* copies, size_t count) override;
    bool CopyBufferRegion(const Engine::Graphics::IGraphicsBuffer* source, uint64_t sourceOffset,
        Engine::Graphics::IGraphicsBuffer* destination, uint64_t destinationOffset, uint64_t bytes) override;
    void SetVertexBuffer(uint32_t slot, const Engine::Graphics::IGraphicsBuffer* buffer, uint32_t stride, uint64_t offset = 0) override;
    void SetIndexBuffer(const Engine::Graphics::IGraphicsBuffer* buffer, uint32_t indexCount, uint64_t offset = 0) override;
    void SetTexture(uint32_t slot, const Engine::Graphics::IGraphicsTexture* texture) override;
    void SetTextureOwners(std::shared_ptr<Engine::Graphics::TextureFrameOwners> owners) { m_textureOwners = std::move(owners); }
    bool BeginDepthOnlyPass(const Engine::Graphics::IGraphicsTexture* texture,
        float clearDepth = Engine::Graphics::Depth::ClearValue) override;
    void EndDepthOnlyPass() override;
    bool SupportsDepthRectangleClear() const override { return true; }
    void ClearDepthRectangle(const ScissorRect&, float = Engine::Graphics::Depth::ClearValue) override;
    void SetViewport(const Viewport& viewport) override;
    void SetScissorRect(const ScissorRect& rect) override;
    void Clear(float, float, float, float, float = 1.0f) override {}
    void DrawInstanced(uint32_t vertexCount, uint32_t instanceCount, uint32_t startVertex = 0, uint32_t startInstance = 0) override;
    void DrawIndexedInstanced(uint32_t indexCount, uint32_t instanceCount, uint32_t startIndex = 0,
                              int32_t baseVertex = 0, uint32_t startInstance = 0) override;
    bool BeginOcclusionFrame(uint64_t viewId, uint64_t sceneSignature) override;
    bool IsOccluded(uint64_t objectId) override;
    void BeginOcclusionQuery(uint64_t objectId) override;
    void EndOcclusionQuery() override;
    void BeginGpuTiming(Engine::Graphics::GpuTimingStage stage) override;
    void EndGpuTiming(Engine::Graphics::GpuTimingStage stage) override;
    void TransitionResource(void* resource, ResourceState before, ResourceState after) override;
    void* GetNativeHandle() const override { return reinterpret_cast<void*>(m_commandBuffer); }
private:
    bool PausePassForCopy(bool& paused);
    // Compute writes before later shader and indirect reads, for every buffer.
    void GlobalStorageBarrier();
    VkCommandBuffer m_commandBuffer;
    std::shared_ptr<Engine::Graphics::TextureFrameOwners> m_textureOwners;
    uint64_t m_textureOwnerGeneration=0;
    std::unordered_set<const Engine::Graphics::IGraphicsTexture*> m_seenFrameTextures;
    void RetainTexture(const Engine::Graphics::IGraphicsTexture* texture)
    {
        if(!m_textureOwners || !texture) return;
        const auto generation=m_textureOwners->Generation();
        if(m_textureOwnerGeneration!=generation) {m_seenFrameTextures.clear();m_textureOwnerGeneration=generation;}
        if(m_seenFrameTextures.insert(texture).second) m_textureOwners->Retain(texture);
    }
    const VulkanPipelineState* m_pipeline = nullptr;
    const class VulkanComputePipeline* m_computePipeline = nullptr;
    const VulkanGraphicsBuffer* m_computeRead = nullptr;
    const VulkanGraphicsBuffer* m_computePool = nullptr;
    const VulkanGraphicsBuffer* m_computeExtra = nullptr;
    const VulkanGraphicsBuffer* m_computeJobs = nullptr;   // slot 3: binding 4
    const VulkanGraphicsBuffer* m_computeWrite = nullptr;
    // The read or write buffer is bound as its whole arena block (ComputeArenaBase).
    bool m_computeReadArena = false, m_computeWriteArena = false;
    std::shared_ptr<VulkanComputeDescriptorArena> m_computeDescriptors;
    std::shared_ptr<VulkanTextureSystem> m_textureSystem;
    std::array<const VulkanGraphicsTexture*, 30> m_textures{};
    // Graphics structured slots 6-8, 10-11, 14-15, 45-47.
    std::array<const VulkanGraphicsBuffer*, 10> m_structuredBuffers{};
    // Identities of the slots above (a pointer may be reused by a new object).
    std::array<uint64_t, 30> m_textureIdentities{};
    std::array<uint64_t, 10> m_bufferIdentities{};
    // The material set this context bound last, and whether a slot changed since.
    VkDescriptorSet m_boundSet = VK_NULL_HANDLE;
    bool m_slotsChanged = true;
    // Binds the material set unless the bound one still matches the slots; false when it failed.
    bool BindMaterial();
    // Set 1: structured slots 10, 11, 45, 46 (VulkanTextureSystem::DrawBufferBindings), given
    // with each draw rather than through the material set.
    std::array<const VulkanGraphicsBuffer*, 4> m_drawBuffers{};
    bool BindDrawBuffers();
    std::shared_ptr<VulkanOcclusionQueryState> m_occlusionState;
    std::shared_ptr<VulkanGpuTimingState> m_gpuTimings;
    uint64_t m_occlusionViewId = 0;
    uint64_t m_occlusionSceneSignature = 0;
    uint64_t m_activeOcclusionKey = 0;
    uint32_t m_activeOcclusionIndex = UINT32_MAX;
    const VulkanGraphicsTexture* m_activeDepthTarget = nullptr;
    const VulkanGraphicsTexture* m_pausedDepthTarget = nullptr;
};

class VulkanGraphicsContextFactory : public Engine::Graphics::IGraphicsContextFactory
{
public:
    void SetCommandBuffer(void* commandBuffer) override
    { m_commandBuffer = reinterpret_cast<VkCommandBuffer>(commandBuffer); }
    bool SupportsDepthRectangleClear() const override { return true; }
    // The host's scene pass registers its depth image (VulkanPostProcess).
    void SetSceneDepthCopySupported(bool supported) { m_sceneDepthCopySupported = supported; }
    bool SupportsSceneDepthCopy() const override { return m_sceneDepthCopySupported; }
    // The same scene pass registers its colour image.
    bool SupportsSceneColorCopy() const override { return m_sceneDepthCopySupported; }
    // Set by hosts whose post-process resolves TAA (VulkanGameRenderer).
    void SetTemporalAntiAliasingSupported(bool supported) { m_temporalAntiAliasingSupported = supported; }
    bool SupportsTemporalAntiAliasing() const override { return m_temporalAntiAliasingSupported; }
    void PrepareFrame(uint32_t frameSlot) override;
    void PrepareFrameForCommandBuffer(uint32_t frameSlot, VkCommandBuffer commandBuffer);
    // PrepareFrameForCommandBuffer in two halves, for recording a frame while
    // the previous one replays (VulkanGameRenderer::BeginRecording).
    void PrepareRecordingFrame(uint32_t frameSlot);
    void PrepareReplayFrame(uint32_t frameSlot, VkCommandBuffer commandBuffer);
    uint32_t GetPreparedFrameSlot() const override { return m_preparedFrameSlot; }
    uint64_t GetPreparedFrameSerial() const override { return m_preparedFrameSerial; }
    void FinalizeFrame() override;
    Engine::Graphics::FrameTimingTelemetry GetFrameTimingTelemetry() const override;
    std::unique_ptr<Engine::Graphics::IGraphicsContext> CreateContext() override
    {
        return CreateContextForCommandBuffer(reinterpret_cast<void*>(m_commandBuffer));
    }
    std::unique_ptr<Engine::Graphics::IGraphicsContext> CreateContextForCommandBuffer(void* commandBuffer) override
    {
        if (!commandBuffer) return nullptr;
        auto result = std::make_unique<VulkanGraphicsContext>(
            reinterpret_cast<VkCommandBuffer>(commandBuffer), m_textureSystem,
            m_occlusionState, m_gpuTimings, m_computeDescriptors);
        result->SetTextureOwners(m_textureOwners);
        return result;
    }
    void SetDevice(VkDevice device, float timestampPeriod, bool pipelineStatisticsEnabled);
    void SetTextureSystem(std::shared_ptr<VulkanTextureSystem> textureSystem)
    { m_textureSystem = std::move(textureSystem); }
private:
    // Written by the recording side, read on any thread.
    std::atomic<uint32_t> m_preparedFrameSlot{0};
    std::shared_ptr<Engine::Graphics::TextureFrameOwners> m_textureOwners =
        std::make_shared<Engine::Graphics::TextureFrameOwners>();
    std::atomic<uint64_t> m_preparedFrameSerial{0};
    VkCommandBuffer m_commandBuffer = VK_NULL_HANDLE;
    std::shared_ptr<VulkanTextureSystem> m_textureSystem;
    std::shared_ptr<VulkanOcclusionQueryState> m_occlusionState;
    std::shared_ptr<VulkanGpuTimingState> m_gpuTimings;
    std::shared_ptr<VulkanComputeDescriptorArena> m_computeDescriptors;
    bool m_sceneDepthCopySupported = false;
    bool m_temporalAntiAliasingSupported = false;
};
}
#endif
