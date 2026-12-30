#pragma once
#include <array>
#include <atomic>
#include <functional>
#include <iterator>
#include "Core/Graphics/IGraphicsContext.h"
#include "Core/Graphics/IGraphicsTexture.h"
#include "Core/Renderers/DX12/DX12GraphicsBuffer.h"
#include <wrl/client.h>
#include <d3d12.h>
#include <vector>
#include <memory>
#include <mutex>
#include <unordered_set>

namespace Engine::Renderers
{
class D3D12GraphicsTexture;
class D3D12GraphicsBuffer;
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
        // Unique across all owners: buffers keep the last generation that
        // retained them (D3D12GraphicsBuffer::MarkRetained).
        m_generation = ++D3D12FrameGenerations();
    }
    // Changes with every Prepare.
    uint64_t Generation() const { return m_generation.load(std::memory_order_relaxed); }
    void Retain(ID3D12Resource* resource)
    {
        if (!resource) return;
        std::lock_guard lock(m_mutex);
        if (m_slots.empty()) m_slots.resize(1);
        auto& slot = m_slots[m_slot];
        if (slot.seen.insert(resource).second)
            slot.owners.emplace_back(resource);
    }
    // A context's collected owners in one lock (D1 stage 1: a lock and a set
    // insert per buffer were ~8 % of the DX12 render thread). Duplicates (arena
    // ranges share their chunk's resource) only hold one more reference.
    void RetainBatch(std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>>& owners)
    {
        if (owners.empty()) return;
        std::lock_guard lock(m_mutex);
        if (m_slots.empty()) m_slots.resize(1);
        auto& slot = m_slots[m_slot];
        slot.owners.insert(slot.owners.end(), std::make_move_iterator(owners.begin()),
            std::make_move_iterator(owners.end()));
        owners.clear();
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
    std::atomic<uint64_t> m_generation{0};
};

// ---------------------------------------------------------------------------
// D3D12GraphicsContext — DirectX 12 command recording wrapper
// ---------------------------------------------------------------------------
class D3D12GraphicsContext : public Engine::Graphics::IGraphicsContext
{
public:
    explicit D3D12GraphicsContext(ID3D12GraphicsCommandList* cmdList);
    ~D3D12GraphicsContext() override;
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
    void SetComputeWriteArena(const Engine::Graphics::IGraphicsBuffer* buffer) override;
    void DispatchCompute(uint32_t x, uint32_t y = 1, uint32_t z = 1) override;
    void StorageBarrier(const Engine::Graphics::IGraphicsBuffer* buffer) override;
    void StorageBarriers(const Engine::Graphics::IGraphicsBuffer* const* buffers, size_t count) override;
    void PrepareComputePass(const Engine::Graphics::IGraphicsBuffer* const* writes, size_t writeCount,
        const Engine::Graphics::IGraphicsBuffer* const* reads, size_t readCount) override;
    // Inside a compute pass, storage barriers order writes only (UAV
    // barriers) and the buffers stay in unordered access; EndComputePass moves
    // them all to their read state in one call. Between the hoisted culls'
    // resets and culls this saves a transition back to unordered access per
    // dispatch, each of which serialised the queue (~1,400 a frame).
    bool BeginComputePass() override;
    void EndComputePass() override;
    bool SupportsIndirectDraws() const override { return true; }
    bool DrawInstancesIndirect(const Engine::Graphics::IGraphicsBuffer*, uint64_t, bool) override;
    void SubmitInstanceDraw(const Engine::Graphics::InstanceDrawCommand& command, bool draw = true) override;
    // Packet replays skip binds that repeat the last one (D1 stage 1; see
    // m_drawState). ENGINE_DX12_DRAW_STATE_CACHE=0: every bind reaches the list.
    void BeginPacketReplay() override;
    void EndPacketReplay() override;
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
    // The host's scene colour (RGBA16F, resting in RENDER_TARGET while the
    // scene draws) for CopySceneColor. With MSAA also a single-sample target
    // of its size, resting in PIXEL_SHADER_RESOURCE, that it is resolved into.
    void SetSceneColor(ID3D12Resource* color, ID3D12Resource* resolved) { m_sceneColor = color; m_sceneColorResolved = resolved; }
    bool SupportsSceneColorCopy() const override { return m_sceneColor != nullptr; }
    void CopySceneColor(Engine::Graphics::IGraphicsBuffer* destination,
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
    void RetainTexture(const Engine::Graphics::IGraphicsTexture* texture)
    {
        if(!m_textureOwners || !texture) return;
        if(texture->MarkFrameRetained(m_textureOwners->Generation())) m_textureOwners->Retain(texture);
    }
    // Once per buffer and frame: the buffer carries the generation that last
    // retained it, so repeat binds cost one compare (no lock, no hash set).
    void RetainBuffer(const D3D12GraphicsBuffer* buffer);
    void RetainBuffer(ID3D12Resource* resource)
    {
        if (m_bufferOwners && resource) m_bufferOwners->Retain(resource);
    }
    // Buffers first retained by this context this frame, handed to
    // m_bufferOwners at the end of each packet replay and on destruction
    // (ENGINE_DX12_BATCHED_RETAIN=0: one locked Retain each, as before).
    std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> m_pendingRetains;
    void FlushPendingRetains()
    {
        if (m_bufferOwners) m_bufferOwners->RetainBatch(m_pendingRetains);
        else m_pendingRetains.clear();
    }
    // What this context last bound on its list, valid only while a packet
    // replays (m_stateCache) and reset where the list may have changed
    // behind it: compute pipelines, pass begin/end (their restore callbacks),
    // the depth copy and scene ID pass, a descriptor heap change (tables).
    // Root arguments survive pipeline changes under one root signature.
    static constexpr uint32_t RootParameterCount = 49;
    static constexpr uint64_t Unbound = ~0ull;
    struct DrawState
    {
        const Engine::Graphics::IPipelineState* pipeline = nullptr;
        uint32_t pipelineSamples = 0;
        uint32_t sceneSamples = 0;   // DX12PostProcess::BoundSceneSamples; 0 unknown
        uint64_t rootCbv0 = Unbound;
        uint64_t rootSrv[RootParameterCount];
        uint64_t tables[RootParameterCount];
        D3D12_VERTEX_BUFFER_VIEW vertices0{};
        bool vertices0Valid = false;
        D3D12_INDEX_BUFFER_VIEW indices{};
        bool indicesValid = false;
        bool topology = false;
    } m_drawState;
    bool m_stateCache = false;
    void InvalidateDrawState();
    void InvalidateDrawTables();
    // The shader-visible heap last bound on this list (textures share one).
    ID3D12DescriptorHeap* m_boundTextureHeap = nullptr;
    // Open compute pass (BeginComputePass) and the buffers its storage
    // barriers left in unordered access, for EndComputePass.
    bool m_inComputePass = false;
    std::vector<D3D12GraphicsBuffer*> m_pendingReadTransitions;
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
    ID3D12Resource* m_sceneColor = nullptr;
    ID3D12Resource* m_sceneColorResolved = nullptr;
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
    // PrepareFrame in two halves, for recording a frame while the previous one
    // replays (DX12GameRenderer::BeginRecording): the slot and serial the scene
    // renderer records against, and what a replay into the frame's command
    // list uses (resource owners, query and timing slots).
    void PrepareRecordingFrame(uint32_t frameSlot);
    void PrepareReplayFrame(uint32_t frameSlot);
    // First command of the frame's list (after PrepareReplayFrame): starts
    // the whole-frame GPU time (gpu_frame_ms) that FinalizeFrame ends.
    void StartFrameTiming(ID3D12GraphicsCommandList* list);
    uint32_t GetPreparedFrameSlot() const override { return m_preparedFrameSlot.load(); }
    uint64_t GetPreparedFrameSerial() const override { return m_preparedFrameSerial.load(); }
    void FinalizeFrame() override;
    Engine::Graphics::FrameTimingTelemetry GetFrameTimingTelemetry() const override;
    std::unique_ptr<Engine::Graphics::IGraphicsContext> CreateContext() override;
    bool SupportsDepthRectangleClear() const override { return true; }
    std::unique_ptr<Engine::Graphics::IGraphicsContext> CreateContextForCommandBuffer(void*) override;
    // Set by the host renderer whenever its scene depth target changes;
    // contexts created afterwards can copy it (CopySceneDepth). The recording
    // thread asks only the two questions below, answered from values stored
    // here: the target itself may be replaced on the render thread meanwhile.
    void SetSceneDepth(ID3D12Resource* depth)
    {
        m_sceneDepthSingleSample.store(depth && depth->GetDesc().SampleDesc.Count == 1u);
        m_sceneDepth.store(depth);
    }
    bool SupportsSceneDepthCopy() const override { return m_sceneDepth.load() != nullptr; }
    // Set with the scene depth: the scene colour, and with MSAA what it is resolved into.
    void SetSceneColor(ID3D12Resource* color, ID3D12Resource* resolved) { m_sceneColorResolved.store(resolved); m_sceneColor.store(color); }
    bool SupportsSceneColorCopy() const override { return m_sceneColor.load() != nullptr; }
    // Single-sample scene depth only (BeginSceneIdPass binds one R32_UINT target).
    bool SupportsSceneIdPass() const override { return m_sceneDepthSingleSample.load(); }
    bool SupportsTemporalAntiAliasing() const override { return true; }
    bool SupportsComputeWriteBuffer1() const override { return true; }

private:
    // Written by the recording side, read on any thread.
    std::atomic<uint32_t> m_preparedFrameSlot{0};
    std::shared_ptr<Engine::Graphics::TextureFrameOwners> m_textureOwners =
        std::make_shared<Engine::Graphics::TextureFrameOwners>();
    std::shared_ptr<D3D12BufferFrameOwners> m_bufferOwners =
        std::make_shared<D3D12BufferFrameOwners>();
    std::atomic<uint64_t> m_preparedFrameSerial{0};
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
    std::atomic<ID3D12Resource*> m_sceneDepth{nullptr};
    std::atomic<ID3D12Resource*> m_sceneColor{nullptr};
    std::atomic<ID3D12Resource*> m_sceneColorResolved{nullptr};
    std::atomic<bool> m_sceneDepthSingleSample{false};
};
}
