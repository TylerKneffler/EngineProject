#pragma once
#include <array>
#include <functional>
#include "Core/Graphics/IGraphicsContext.h"
#include "Core/Graphics/IGraphicsTexture.h"
#include <wrl/client.h>
#include <d3d12.h>
#include <vector>
#include <memory>
#include <mutex>
#include <unordered_set>

namespace Engine::Renderers
{
class D3D12GraphicsTexture;
struct D3D12OcclusionQueryState;
struct D3D12GpuTimingState;
struct D3D12IndirectSignatures;

class D3D12BufferFrameOwners
{
public:
    void Prepare(uint32_t slot)
    {
        std::lock_guard lock(m_mutex);
        if (m_slots.size() <= slot) m_slots.resize(size_t(slot) + 1);
        m_slot = slot;
        m_slots[slot].owners.clear();
        m_slots[slot].seen.clear();
    }
    void Retain(ID3D12Resource* resource)
    {
        if (!resource) return;
        std::lock_guard lock(m_mutex);
        if (m_slots.empty()) m_slots.resize(1);
        auto& slot = m_slots[m_slot];
        if (slot.seen.insert(resource).second)
            slot.owners.emplace_back(resource);
    }
private:
    struct Slot
    {
        std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> owners;
        std::unordered_set<ID3D12Resource*> seen;
    };
    std::mutex m_mutex;
    std::vector<Slot> m_slots;
    size_t m_slot = 0;
};

// ---------------------------------------------------------------------------
// D3D12GraphicsContext — DirectX 12 command recording wrapper
// ---------------------------------------------------------------------------
class D3D12GraphicsContext : public Engine::Graphics::IGraphicsContext
{
public:
    explicit D3D12GraphicsContext(ID3D12GraphicsCommandList* cmdList);
    D3D12GraphicsContext(ID3D12GraphicsCommandList* cmdList,
        ID3D12RootSignature* rootSig,
        std::shared_ptr<D3D12OcclusionQueryState> occlusionState = {},
        std::shared_ptr<D3D12GpuTimingState> gpuTimings = {},
        std::shared_ptr<D3D12IndirectSignatures> indirectSignatures = {},
        std::shared_ptr<Engine::Graphics::IGraphicsTexture> nullTexture = {},
        std::shared_ptr<Engine::Graphics::IGraphicsTexture> nullArrayTexture = {});
    void SetPipeline(const Engine::Graphics::IPipelineState* pipeline) override;
    void SetStencilReference(uint32_t reference) override;
    void SetConstantBuffer(uint32_t slot, const Engine::Graphics::IGraphicsBuffer* buffer, uint64_t offset = 0) override;
    void SetStructuredBuffer(uint32_t slot, const Engine::Graphics::IGraphicsBuffer* buffer) override;
    bool SetComputePipeline(const Engine::Graphics::IPipelineState* pipeline) override;
    void SetComputeConstants(const void* data, uint32_t size) override;
    void SetComputeReadBuffer(const Engine::Graphics::IGraphicsBuffer* buffer, uint32_t slot = 0) override;
    void SetComputeWriteBuffer(const Engine::Graphics::IGraphicsBuffer* buffer) override;
    void SetComputeWriteBuffer1(const Engine::Graphics::IGraphicsBuffer* buffer) override;
    void DispatchCompute(uint32_t x, uint32_t y = 1, uint32_t z = 1) override;
    void StorageBarrier(const Engine::Graphics::IGraphicsBuffer* buffer) override;
    bool SupportsIndirectDraws() const override { return true; }
    bool DrawInstancesIndirect(const Engine::Graphics::IGraphicsBuffer*, uint64_t, bool) override;
    bool CopyBuffer(const Engine::Graphics::IGraphicsBuffer* source,
        Engine::Graphics::IGraphicsBuffer* destination,
        uint64_t bytes = 0) override;
    bool CopyBufferRegion(const Engine::Graphics::IGraphicsBuffer* source, uint64_t sourceOffset,
        Engine::Graphics::IGraphicsBuffer* destination, uint64_t destinationOffset, uint64_t bytes) override;
    void SetVertexBuffer(uint32_t slot, const Engine::Graphics::IGraphicsBuffer* buffer, uint32_t stride, uint64_t offset = 0) override;
    void SetIndexBuffer(const Engine::Graphics::IGraphicsBuffer* buffer, uint32_t indexCount, uint64_t offset = 0) override;
    void SetTexture(uint32_t slot, const Engine::Graphics::IGraphicsTexture* texture) override;
    void SetTextureOwners(std::shared_ptr<Engine::Graphics::TextureFrameOwners> owners) { m_textureOwners = std::move(owners); }
    void SetBufferOwners(std::shared_ptr<D3D12BufferFrameOwners> owners) { m_bufferOwners = std::move(owners); }
    bool BeginDepthOnlyPass(const Engine::Graphics::IGraphicsTexture* texture,
        float clearDepth = Engine::Graphics::Depth::ClearValue) override;
    void EndDepthOnlyPass() override;
    bool BeginColorPass(const Engine::Graphics::IGraphicsTexture* const* targets, uint32_t count,
        uint32_t slice, const Engine::Graphics::IGraphicsTexture* depth) override;
    void EndColorPass() override;
    void ClearColorPassRectangle(const ScissorRect& rect, const float* color, float depth) override;
    bool SupportsDepthRectangleClear() const override { return true; }
    void ClearDepthRectangle(const ScissorRect&, float = Engine::Graphics::Depth::ClearValue) override;
    // D3D12 command lists cannot query their previously bound framebuffer.
    // Hosts that run a depth pass inside a color frame supply its restoration.
    void SetDepthOnlyPassRestore(std::function<void()> restore) { m_restoreDepthOnlyPass=std::move(restore); }
    // The host's scene depth target (D32_FLOAT_S8X24, resting in
    // DEPTH_WRITE) for CopySceneDepth.
    void SetSceneDepth(ID3D12Resource* depth) { m_sceneDepth = depth; }
    bool SupportsSceneDepthCopy() const override { return m_sceneDepth != nullptr; }
    void CopySceneDepth(Engine::Graphics::IGraphicsBuffer* destination,
        uint32_t width, uint32_t height) override;
    // The scene depth's DSV, for passes that bind their own colour target
    // against it (BeginSceneIdPass). Without it those passes are unsupported.
    void SetSceneDepthView(D3D12_CPU_DESCRIPTOR_HANDLE dsv) { m_sceneDsv = dsv; }
    bool BeginSceneIdPass() override;
    bool EndSceneIdPass(Engine::Graphics::IGraphicsBuffer* destination,
        uint32_t width, uint32_t height) override;

    void SetViewport(const Viewport& vp) override;
    void SetScissorRect(const ScissorRect& rect) override;

    void Clear(float r, float g, float b, float a, float depth = 1.0f) override;
    void DrawInstanced(
        uint32_t vertexCountPerInstance,
        uint32_t instanceCount,
        uint32_t startVertexLocation = 0,
        uint32_t startInstanceLocation = 0) override;

    void DrawIndexedInstanced(
        uint32_t indexCountPerInstance,
        uint32_t instanceCount,
        uint32_t startIndexLocation = 0,
        int32_t baseVertexLocation = 0,
        uint32_t startInstanceLocation = 0) override;

    bool BeginOcclusionFrame(uint64_t viewId, uint64_t sceneSignature) override;
    bool IsOccluded(uint64_t objectId) override;
    void BeginOcclusionQuery(uint64_t objectId) override;
    void EndOcclusionQuery() override;
    void BeginGpuTiming(Engine::Graphics::GpuTimingStage stage) override;
    void SetDebugMarker(uint64_t tag) override;
    void EndGpuTiming(Engine::Graphics::GpuTimingStage stage) override;

    void TransitionResource(void* resource, ResourceState stateBefore, ResourceState stateAfter) override;
    bool RequestTextureReadback(const Engine::Graphics::IGraphicsTexture* texture) override;
    bool TakeTextureReadback(std::vector<uint8_t>& bytes, uint32_t& width, uint32_t& height,
        uint32_t& rowPitch) override;

    void* GetNativeHandle() const override { return m_cmdList; }

private:
    ID3D12GraphicsCommandList* m_cmdList;
    std::shared_ptr<Engine::Graphics::TextureFrameOwners> m_textureOwners;
    std::shared_ptr<D3D12BufferFrameOwners> m_bufferOwners;
    uint64_t m_textureOwnerGeneration=0;
    std::unordered_set<const Engine::Graphics::IGraphicsTexture*> m_seenFrameTextures;
    void RetainTexture(const Engine::Graphics::IGraphicsTexture* texture)
    {
        if(!m_textureOwners || !texture) return;
        const auto generation=m_textureOwners->Generation();
        if(m_textureOwnerGeneration!=generation) {m_seenFrameTextures.clear();m_textureOwnerGeneration=generation;}
        if(m_seenFrameTextures.insert(texture).second) m_textureOwners->Retain(texture);
    }
    void RetainBuffer(ID3D12Resource* resource)
    { if (m_bufferOwners) m_bufferOwners->Retain(resource); }
    ID3D12RootSignature* m_rootSignature = nullptr;
    uint32_t m_indexCount = 0;
    std::shared_ptr<D3D12OcclusionQueryState> m_occlusionState;
    std::shared_ptr<D3D12GpuTimingState> m_gpuTimings;
    std::shared_ptr<D3D12IndirectSignatures> m_indirectSignatures;
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> m_nullTexture;
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> m_nullArrayTexture;
    uint64_t m_occlusionViewId = 0;
    uint64_t m_occlusionSceneSignature = 0;
    uint64_t m_activeOcclusionKey = 0;
    uint32_t m_activeOcclusionIndex = UINT32_MAX;
    D3D12GraphicsTexture* m_activeDepthTarget = nullptr;
    // BeginColorPass: its colour targets, slice and optional depth target.
    std::array<D3D12GraphicsTexture*, 4> m_activeColorTargets{};
    uint32_t m_activeColorCount = 0, m_activeColorSlice = 0;
    D3D12GraphicsTexture* m_activeColorDepth = nullptr;
    std::function<void()> m_restoreDepthOnlyPass;
    ID3D12Resource* m_sceneDepth = nullptr;
    D3D12_CPU_DESCRIPTOR_HANDLE m_sceneDsv{};
    ID3D12Resource* m_sceneIdTexture = nullptr;   // while a scene ID pass is open

    D3D12_RESOURCE_STATES ConvertResourceState(ResourceState state) const;
};

// ---------------------------------------------------------------------------
// D3D12GraphicsContextFactory — Create command lists
// ---------------------------------------------------------------------------
class D3D12GraphicsContextFactory : public Engine::Graphics::IGraphicsContextFactory
{
public:
    D3D12GraphicsContextFactory(
        ID3D12Device* device,
        ID3D12CommandQueue* commandQueue,
        ID3D12RootSignature* rootSignature,
        std::shared_ptr<Engine::Graphics::IGraphicsTexture> nullTexture = {},
        std::shared_ptr<Engine::Graphics::IGraphicsTexture> nullArrayTexture = {});

    void SetCommandBuffer(void* cmd) override;
    void PrepareFrame(uint32_t frameSlot) override;
    uint32_t GetPreparedFrameSlot() const override { return m_preparedFrameSlot; }
    uint64_t GetPreparedFrameSerial() const override { return m_preparedFrameSerial; }
    void FinalizeFrame() override;
    Engine::Graphics::FrameTimingTelemetry GetFrameTimingTelemetry() const override;
    std::unique_ptr<Engine::Graphics::IGraphicsContext> CreateContext() override;
    bool SupportsDepthRectangleClear() const override { return true; }
    std::unique_ptr<Engine::Graphics::IGraphicsContext> CreateContextForCommandBuffer(void*) override;
    // Set by the host renderer whenever its scene depth target changes;
    // contexts created afterwards can copy it (CopySceneDepth).
    void SetSceneDepth(ID3D12Resource* depth) { m_sceneDepth = depth; }
    bool SupportsSceneDepthCopy() const override { return m_sceneDepth != nullptr; }
    // Single-sample scene depth only (BeginSceneIdPass binds one R32_UINT target).
    bool SupportsSceneIdPass() const override
    { return m_sceneDepth && m_sceneDepth->GetDesc().SampleDesc.Count == 1u; }
    bool SupportsTemporalAntiAliasing() const override { return true; }
    bool SupportsComputeWriteBuffer1() const override { return true; }

private:
    uint32_t m_preparedFrameSlot = 0;
    std::shared_ptr<Engine::Graphics::TextureFrameOwners> m_textureOwners =
        std::make_shared<Engine::Graphics::TextureFrameOwners>();
    std::shared_ptr<D3D12BufferFrameOwners> m_bufferOwners =
        std::make_shared<D3D12BufferFrameOwners>();
    uint64_t m_preparedFrameSerial = 0;
    ID3D12Device* m_device;
    ID3D12CommandQueue* m_commandQueue;
    ID3D12RootSignature* m_rootSignature;
    Microsoft::WRL::ComPtr<ID3D12CommandAllocator> m_cmdAllocator;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> m_cmdList;
    ID3D12GraphicsCommandList* m_externalCmdList = nullptr; // set via SetCommandBuffer
    std::shared_ptr<D3D12OcclusionQueryState> m_occlusionState;
    std::shared_ptr<D3D12GpuTimingState> m_gpuTimings;
    std::shared_ptr<D3D12IndirectSignatures> m_indirectSignatures;
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> m_nullTexture;
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> m_nullArrayTexture;
    ID3D12Resource* m_sceneDepth = nullptr;
};
}
