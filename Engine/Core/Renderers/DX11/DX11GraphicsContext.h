#pragma once
#include "Core/Graphics/IGraphicsContext.h"
#include <wrl/client.h>
#include <d3d11.h>
#include <d3d11_1.h>
#include <array>
#include <memory>
#include <unordered_map>
#include <chrono>
#include <vector>
#include <deque>
#include <mutex>
#include <unordered_set>

namespace Engine::Renderers
{
struct D3D11OcclusionQueryState
{
    struct Entry
    {
        Microsoft::WRL::ComPtr<ID3D11Query> query;
        uint64_t viewId = 0;
        uint64_t issueSignature = 0;
        uint64_t lastProbeFrame = 0;
        uint64_t lastTouchedFrame = 0;
        bool pending = false;
        bool occluded = false;
    };
    std::unordered_map<uint64_t, Entry> entries;
    std::unordered_map<uint64_t, uint64_t> viewSignatures;
    uint64_t frameIndex = 0;
};

// The host's single-sample scene depth (R32G8X24 typeless) as a shader
// resource, and the compute shader that copies it into a buffer
// (D3D11GraphicsContext::CopySceneDepth). Shared by a factory's contexts.
struct D3D11SceneDepthState
{
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> depth;
    // The variant matching depth: copySingle for a Texture2D, copyMulti
    // (sample 0 of a Texture2DMS) when the scene renders with MSAA.
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> copyShader;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> copySingle, copyMulti;
    // Scene colour copy (D3D11GraphicsContext::CopySceneColor): shaders for a
    // single-sample and a multisampled target (the samples' average), compiled
    // on first use, and a view of the last render target copied.
    bool colorShared = false;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> colorCopySingle, colorCopyMulti;
    Microsoft::WRL::ComPtr<ID3D11Resource> colorSource;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> colorView;
};

struct D3D11FrameResourceState
{
    static constexpr uint32_t ConstantSize = 256;
    static constexpr uint32_t ConstantSlots = 16;
    static constexpr uint32_t ArenaSize = 4u * 1024u * 1024u;

    D3D11FrameResourceState(ID3D11Device* device, ID3D11DeviceContext* context,
        std::shared_ptr<Engine::Graphics::NativeSubmissionProbe> probe={});
    void PrepareFrame();
    void RetainTexture(const Engine::Graphics::IGraphicsTexture* texture);
    void FinalizeTextures();
    Microsoft::WRL::ComPtr<ID3D11Device> textureDevice;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> textureContext;
    std::mutex textureMutex;
    std::unordered_set<const Engine::Graphics::IGraphicsTexture*> textureSeen;
    std::vector<std::shared_ptr<const Engine::Graphics::IGraphicsTexture>> textureOwners;
    struct TextureBatch
    {
        Microsoft::WRL::ComPtr<ID3D11Query> fence;
        std::vector<std::shared_ptr<const Engine::Graphics::IGraphicsTexture>> owners;
    };
    std::deque<TextureBatch> textureBatches;

    Microsoft::WRL::ComPtr<ID3D11Buffer> constantArena;
    std::shared_ptr<Engine::Graphics::NativeSubmissionProbe> native;
    std::array<Microsoft::WRL::ComPtr<ID3D11Buffer>, ConstantSlots>
        fallbackConstantBuffers;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> materialSampler;
    Microsoft::WRL::ComPtr<ID3D11Buffer> indirectArguments;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> indirectArgumentsUav;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> copyIndirectShader;
    uint32_t arenaCursor = 0;
    uint64_t arenaGeneration = 0;
    bool firstArenaWrite = true;
    bool arenaSupported = false;
    bool depthRectangleClearSupported = false;
    uint32_t arenaWrites = 0;
    uint32_t discardMaps = 0;
    uint32_t computeArenaWrites=0,computeDiscardMaps=0;
    bool computeArenaEnabled=true;
};

struct D3D11GpuTimingState
{
    static constexpr uint32_t BufferedFrames = 16;
    static constexpr uint32_t MaximumRegions = 512;
    struct Region
    {
        Engine::Graphics::GpuTimingStage stage{};
        Microsoft::WRL::ComPtr<ID3D11Query> begin;
        Microsoft::WRL::ComPtr<ID3D11Query> end;
        Microsoft::WRL::ComPtr<ID3D11Query> statistics;
    };
    struct Frame
    {
        Microsoft::WRL::ComPtr<ID3D11Query> disjoint;
        std::vector<Region> regions;
        uint32_t regionCount = 0;
        bool pending = false;
        bool overflow = false;
        // Recorded with pipeline statistics (GpuWorkloadCountersEnabled).
        bool workload = false;
    };
    D3D11GpuTimingState(ID3D11Device*, ID3D11DeviceContext*);
    void PrepareFrame();
    void FinalizeFrame();
    void Begin(Engine::Graphics::GpuTimingStage);
    void End(Engine::Graphics::GpuTimingStage);
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    std::array<Frame, BufferedFrames> frames;
    uint32_t frameIndex = 0;
    uint32_t activeRegion = UINT32_MAX;
    bool recording = false;
    // The frame being recorded collects pipeline statistics.
    bool collectWorkload = false;
    Engine::Graphics::FrameTimingTelemetry telemetry{};
    std::chrono::steady_clock::time_point cpuSubmissionStart{};
};

class D3D11GraphicsContext : public Engine::Graphics::IGraphicsContext
{
    Engine::Graphics::NativeSubmissionProbe* NativeProbe() const
    { return m_frameResources ? m_frameResources->native.get():nullptr; }
public:
    Engine::Graphics::NativePhase GetNativeTimingPhase() const override
    { return m_frameResources && m_frameResources->native ? m_frameResources->native->phase:Engine::Graphics::NativePhase::Other; }
    void SetNativeTimingPhase(Engine::Graphics::NativePhase phase) override
    { if(m_frameResources && m_frameResources->native) m_frameResources->native->phase=phase; }
    D3D11GraphicsContext(ID3D11Device* device, ID3D11DeviceContext* context,
        std::shared_ptr<D3D11OcclusionQueryState> occlusionState = {},
        std::shared_ptr<D3D11FrameResourceState> frameResources = {},
        std::shared_ptr<D3D11GpuTimingState> gpuTimings = {});

    void SetPipeline(const Engine::Graphics::IPipelineState* pipeline) override;
    void SetStencilReference(uint32_t reference) override;
    void PrepareConstantBuffer(const Engine::Graphics::IGraphicsBuffer* buffer, uint64_t bytes) override;
    void SetConstantBuffer(uint32_t slot, const Engine::Graphics::IGraphicsBuffer* buffer, uint64_t offset = 0) override;
    void SetStructuredBuffer(uint32_t slot, const Engine::Graphics::IGraphicsBuffer* buffer) override;
    bool SetComputePipeline(const Engine::Graphics::IPipelineState* pipeline) override;
    void SetComputeConstants(const void* data, uint32_t size) override;
    void SetComputeReadBuffer(const Engine::Graphics::IGraphicsBuffer* buffer, uint32_t slot = 0) override;
    void SetComputeWriteBuffer(const Engine::Graphics::IGraphicsBuffer* buffer) override;
    void DispatchCompute(uint32_t x, uint32_t y = 1, uint32_t z = 1) override;
    void StorageBarrier(const Engine::Graphics::IGraphicsBuffer* buffer) override;
    void SetSceneDepth(std::shared_ptr<D3D11SceneDepthState> state) { m_sceneDepth = std::move(state); }
    bool SupportsSceneDepthCopy() const override
    { return m_sceneDepth && m_sceneDepth->depth && m_sceneDepth->copyShader; }
    void CopySceneDepth(Engine::Graphics::IGraphicsBuffer* destination,
        uint32_t width, uint32_t height) override;
    // Copies render target 0 (the scene colour while the scene draws).
    bool SupportsSceneColorCopy() const override { return m_sceneDepth && m_sceneDepth->colorShared; }
    void CopySceneColor(Engine::Graphics::IGraphicsBuffer* destination,
        uint32_t width, uint32_t height) override;
    bool SupportsIndirectDraws() const override { return true; }
    bool DrawInstancesIndirect(const Engine::Graphics::IGraphicsBuffer*, uint64_t, bool) override;
    bool CopyBuffer(const Engine::Graphics::IGraphicsBuffer* source,
        Engine::Graphics::IGraphicsBuffer* destination,
        uint64_t bytes = 0) override;
    void SetVertexBuffer(uint32_t slot, const Engine::Graphics::IGraphicsBuffer* buffer, uint32_t stride, uint64_t offset = 0) override;
    void SetIndexBuffer(const Engine::Graphics::IGraphicsBuffer* buffer, uint32_t indexCount, uint64_t offset = 0) override;
    void SetTexture(uint32_t slot, const Engine::Graphics::IGraphicsTexture* texture) override;
    bool BeginDepthOnlyPass(const Engine::Graphics::IGraphicsTexture* texture,
        float clearDepth = Engine::Graphics::Depth::ClearValue) override;
    void EndDepthOnlyPass() override;
    bool SupportsDepthRectangleClear() const override
    { return m_context1 && m_frameResources && m_frameResources->depthRectangleClearSupported; }
    void ClearDepthRectangle(const ScissorRect&, float = Engine::Graphics::Depth::ClearValue) override;
    void SetViewport(const Viewport& vp) override;
    void SetScissorRect(const ScissorRect& rect) override;
    void Clear(float r, float g, float b, float a, float depth = 1.0f) override;
    void DrawInstanced(uint32_t vertexCountPerInstance, uint32_t instanceCount,
                       uint32_t startVertexLocation = 0, uint32_t startInstanceLocation = 0) override;
    void DrawIndexedInstanced(uint32_t indexCountPerInstance, uint32_t instanceCount,
                              uint32_t startIndexLocation = 0, int32_t baseVertexLocation = 0,
                              uint32_t startInstanceLocation = 0) override;
    bool BeginOcclusionFrame(uint64_t viewId, uint64_t sceneSignature) override;
    bool IsOccluded(uint64_t objectId) override;
    void BeginOcclusionQuery(uint64_t objectId) override;
    void EndOcclusionQuery() override;
    void BeginGpuTiming(Engine::Graphics::GpuTimingStage stage) override;
    void EndGpuTiming(Engine::Graphics::GpuTimingStage stage) override;
    void TransitionResource(void* resource, ResourceState stateBefore, ResourceState stateAfter) override;
    void* GetNativeHandle() const override { return m_context; }

private:
    ID3D11Device* m_device = nullptr;
    ID3D11DeviceContext* m_context = nullptr;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext1> m_context1;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_computeConstants;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_depthStencilState;
    const Engine::Graphics::IPipelineState* m_boundPipeline = nullptr;
    std::array<ID3D11ShaderResourceView*,
        D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT> m_boundTextureViews{};
    std::array<bool, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT>
        m_textureSlotInitialized{};
    bool m_materialSamplerBound = false;
    bool m_explicitScissor=false, m_savedExplicitScissor=false;
    const Engine::Graphics::IGraphicsBuffer* m_preparedConstants = nullptr;
    uint32_t m_preparedConstantStart = 0;
    uint64_t m_preparedConstantGeneration = 0;
    uint32_t m_preparedConstantBytes = 0;
    uint32_t m_stencilReference = 0;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_savedRenderTarget;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> m_savedDepthTarget;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> m_activeDepthOnlyView;
    std::vector<D3D11_VIEWPORT> m_savedViewports;
    std::vector<D3D11_RECT> m_savedScissors;
    bool m_depthOnlyPassActive = false;
    std::shared_ptr<D3D11OcclusionQueryState> m_occlusionState;
    std::shared_ptr<D3D11FrameResourceState> m_frameResources;
    uint64_t m_textureOwnerGeneration=0;
    std::unordered_set<const Engine::Graphics::IGraphicsTexture*> m_seenFrameTextures;
    std::shared_ptr<D3D11GpuTimingState> m_gpuTimings;
    D3D11OcclusionQueryState::Entry* m_activeOcclusionQuery = nullptr;
    uint64_t m_occlusionViewId = 0;
    uint64_t m_occlusionSceneSignature = 0;
    std::shared_ptr<D3D11SceneDepthState> m_sceneDepth;
};

class D3D11GraphicsContextFactory : public Engine::Graphics::IGraphicsContextFactory
{
public:
    D3D11GraphicsContextFactory(ID3D11Device* device, ID3D11DeviceContext* context,
        std::shared_ptr<Engine::Graphics::NativeSubmissionProbe> probe={});

    void SetCommandBuffer(void* context) override
    {
        m_externalContext = static_cast<ID3D11DeviceContext*>(context);
    }
    void PrepareFrame(uint32_t) override
    {
        ++m_preparedFrameSerial;
        if(m_frameResources && m_frameResources->native) m_frameResources->native->Reset(m_preparedFrameSerial);
        if (m_frameResources) m_frameResources->PrepareFrame();
        if (m_gpuTimings && m_gpuTimingEnabled) m_gpuTimings->PrepareFrame();
    }
    uint64_t GetPreparedFrameSerial() const override { return m_preparedFrameSerial; }
    uint32_t GetPreparedFrameSlot() const override { return 0; }
    void FinalizeFrame() override
    {
        if (m_frameResources) m_frameResources->FinalizeTextures();
        if (m_gpuTimings && m_gpuTimingEnabled) m_gpuTimings->FinalizeFrame();
    }
    void SetGpuTimingEnabled(bool enabled) override
    {
        m_gpuTimingEnabled=enabled;
        if(!enabled && m_gpuTimings) { m_gpuTimings->recording=false; m_gpuTimings->telemetry.gpuTimingsValid=false; }
    }
    void SetNativeCallTimingEnabled(bool enabled) override
    { if(m_frameResources && m_frameResources->native) m_frameResources->native->timings.enabled=enabled; }
    Engine::Graphics::NativeSubmissionTimings GetNativeSubmissionTimings() const override
    {
        auto value=m_frameResources && m_frameResources->native ? m_frameResources->native->timings:Engine::Graphics::NativeSubmissionTimings{};
        if(m_frameResources) { value.computeArenaWrites=m_frameResources->computeArenaWrites; value.computeDiscardMaps=m_frameResources->computeDiscardMaps; }
        return value;
    }
    Engine::Graphics::NativeSubmissionProbe* GetNativeProbe() const
    { return m_frameResources ? m_frameResources->native.get() : nullptr; }
    void SetComputeConstantArenaEnabled(bool enabled) { if(m_frameResources) m_frameResources->computeArenaEnabled=enabled; }
    bool SupportsDepthRectangleClear() const override
    { return m_frameResources && m_frameResources->depthRectangleClearSupported; }
    Engine::Graphics::FrameTimingTelemetry GetFrameTimingTelemetry() const override
    { return m_gpuTimings ? m_gpuTimings->telemetry : Engine::Graphics::FrameTimingTelemetry{}; }
    bool UsesPersistentConstantBufferArena() const override
    { return m_frameResources && m_frameResources->arenaSupported; }
    uint32_t GetConstantBufferArenaWrites() const override
    { return m_frameResources ? m_frameResources->arenaWrites : 0; }
    uint32_t GetConstantBufferDiscardMaps() const override
    { return m_frameResources ? m_frameResources->discardMaps : 0; }
    std::unique_ptr<Engine::Graphics::IGraphicsContext> CreateContext() override
    {
        auto context = std::make_unique<D3D11GraphicsContext>(
            m_device, m_externalContext ? m_externalContext : m_context,
            m_occlusionState, m_frameResources, m_gpuTimings);
        context->SetSceneDepth(m_sceneDepth);
        return context;
    }
    std::unique_ptr<Engine::Graphics::IGraphicsContext> CreateContextForCommandBuffer(void* commandBuffer) override
    {
        auto context = std::make_unique<D3D11GraphicsContext>(m_device,
            static_cast<ID3D11DeviceContext*>(commandBuffer),
            nullptr, m_frameResources, nullptr);
        context->SetSceneDepth(m_sceneDepth);
        return context;
    }
    // The host's scene depth as a shader resource view (R32_FLOAT_X8X24_TYPELESS),
    // or null (unavailable), and whether the scene draws into a colour target
    // that CopySceneColor can read.
    void SetSceneTargets(ID3D11ShaderResourceView* depth, bool colorShared);
    bool SupportsSceneDepthCopy() const override
    { return m_sceneDepth->depth && m_sceneDepth->copyShader; }
    bool SupportsSceneColorCopy() const override { return m_sceneDepth->colorShared; }
    bool SupportsTemporalAntiAliasing() const override { return true; }

private:
    uint64_t m_preparedFrameSerial=0;
    bool m_gpuTimingEnabled=true;
    ID3D11Device* m_device = nullptr;
    ID3D11DeviceContext* m_context = nullptr;
    ID3D11DeviceContext* m_externalContext = nullptr;
    std::shared_ptr<D3D11OcclusionQueryState> m_occlusionState;
    std::shared_ptr<D3D11FrameResourceState> m_frameResources;
    std::shared_ptr<D3D11GpuTimingState> m_gpuTimings;
    std::shared_ptr<D3D11SceneDepthState> m_sceneDepth = std::make_shared<D3D11SceneDepthState>();
};
}
