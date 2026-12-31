#pragma once
#if defined(ENGINE_WEBGPU_ENABLED)
#include "Core/Graphics/IGraphicsContext.h"
#include "Core/Renderers/WebGPU/WebGPUPipeline.h"
#include "Core/Renderers/WebGPU/WebGPUResources.h"

namespace Engine::Renderers
{
// The frame being recorded: its commands and the render pass that is open. Copies end the
// pass; the next draw opens it again with what it had drawn.
class WebGPUFrame
{
public:
    explicit WebGPUFrame(WebGPUDevice& device) : device(device) {}
    struct Views
    {
        wgpu::TextureView color, depth;
        uint32_t width = 0, height = 0;
        wgpu::Color clearColor{};
        float clearDepth = 0.f;
        WebGPUTarget target = WebGPUTarget::Scene;
        bool stencil = true;
        bool load = false;      // keep what is there
    };
    WebGPUDevice& device;
    wgpu::CommandEncoder encoder;
    wgpu::Texture sceneColor, sceneDepth;

    void Begin();
    // The target of the draws from here on. The shadow pass inside a scene goes back to it.
    void SetTarget(const Views& views);
    void PushTarget(const Views& views);
    void PopTarget();
    const Views* Target() const { return m_hasTarget ? &m_views : nullptr; }
    // The open pass, or null without a target.
    wgpu::RenderPassEncoder* Pass();
    // Counts up with each pass opened: what was set in the one before is gone.
    uint64_t PassSerial() const { return m_serial; }
    // Counts up with each change of the target: draws start with all of it as their viewport.
    uint64_t TargetSerial() const { return m_targetSerial; }
    void EndPass();
    // Opens the pass if nothing was drawn, so that its target is cleared, and closes it.
    void FinishTarget();

private:
    Views m_views, m_saved;
    bool m_hasTarget = false, m_hadTarget = false;
    wgpu::RenderPassEncoder m_pass;
    uint64_t m_serial = 0, m_targetSerial = 0;
};

class WebGPUGraphicsContext final : public Engine::Graphics::IGraphicsContext
{
public:
    explicit WebGPUGraphicsContext(std::shared_ptr<WebGPUFrame> frame) : m_frame(std::move(frame)) {}
    void SetPipeline(const Engine::Graphics::IPipelineState* pipeline) override;
    void SetStencilReference(uint32_t reference) override { m_stencilReference = reference; m_stencilChanged = true; }
    void SetConstantBuffer(uint32_t slot, const Engine::Graphics::IGraphicsBuffer* buffer, uint64_t offset = 0) override;
    void SetStructuredBuffer(uint32_t slot, const Engine::Graphics::IGraphicsBuffer* buffer) override;
    // A dispatch ends the render pass; WebGPU itself orders it with what reads its result.
    bool SetComputePipeline(const Engine::Graphics::IPipelineState* pipeline) override
    { m_compute = static_cast<const WebGPUComputePipeline*>(pipeline); return m_compute && m_frame->encoder; }
    void SetComputeConstants(const void* data, uint32_t bytes) override;
    void SetComputeReadBuffer(const Engine::Graphics::IGraphicsBuffer* buffer, uint32_t slot = 0) override;
    void SetComputeWriteBuffer(const Engine::Graphics::IGraphicsBuffer* buffer) override
    { m_computeBuffers[1] = static_cast<const WebGPUBuffer*>(buffer); }
    void DispatchCompute(uint32_t x, uint32_t y = 1, uint32_t z = 1) override;
    void SetVertexBuffer(uint32_t slot, const Engine::Graphics::IGraphicsBuffer* buffer, uint32_t stride, uint64_t offset = 0) override;
    void SetIndexBuffer(const Engine::Graphics::IGraphicsBuffer* buffer, uint32_t indexCount, uint64_t offset = 0) override;
    void SetTexture(uint32_t slot, const Engine::Graphics::IGraphicsTexture* texture) override;
    void SetViewport(const Viewport& viewport) override
    { FollowTarget(); m_viewport = viewport; m_hasViewport = m_viewportChanged = true; }
    void SetScissorRect(const ScissorRect& rect) override
    { FollowTarget(); m_scissor = rect; m_hasScissor = m_viewportChanged = true; }
    bool BeginDepthOnlyPass(const Engine::Graphics::IGraphicsTexture* texture,
        float clearDepth = Engine::Graphics::Depth::ClearValue) override;
    void EndDepthOnlyPass() override;
    bool SupportsDepthRectangleClear() const override { return true; }
    void ClearDepthRectangle(const ScissorRect& rect, float depth = Engine::Graphics::Depth::ClearValue) override;
    bool SupportsSceneDepthCopy() const override { return true; }
    void CopySceneDepth(Engine::Graphics::IGraphicsBuffer* destination, uint32_t width, uint32_t height) override;
    bool SupportsSceneColorCopy() const override { return true; }
    void CopySceneColor(Engine::Graphics::IGraphicsBuffer* destination, uint32_t width, uint32_t height) override;
    bool CopyBuffer(const Engine::Graphics::IGraphicsBuffer* source, Engine::Graphics::IGraphicsBuffer* destination,
        uint64_t bytes = 0) override;
    bool CopyBufferRegion(const Engine::Graphics::IGraphicsBuffer* source, uint64_t sourceOffset,
        Engine::Graphics::IGraphicsBuffer* destination, uint64_t destinationOffset, uint64_t bytes) override;
    void Clear(float, float, float, float, float = 1.f) override {}   // the renderer's Clear
    void DrawInstanced(uint32_t vertices, uint32_t instances, uint32_t firstVertex = 0, uint32_t firstInstance = 0) override;
    void DrawIndexedInstanced(uint32_t indices, uint32_t instances, uint32_t firstIndex = 0, int32_t baseVertex = 0,
        uint32_t firstInstance = 0) override;
    void TransitionResource(void*, ResourceState, ResourceState) override {}
    void* GetNativeHandle() const override { return m_frame->encoder.Get(); }

private:
    // Sets what changed since the last draw; null when the draw cannot be made.
    wgpu::RenderPassEncoder* Prepare(bool indexed);
    void FollowTarget();
    uint64_t m_targetSerial = 0;
    wgpu::BindGroup Group(const WebGPUGroupLayout& layout);
    void CopyScene(const wgpu::Texture& image, wgpu::TextureAspect aspect, uint32_t texelBytes, uint32_t rowPitch,
        Engine::Graphics::IGraphicsBuffer* destination, uint32_t width, uint32_t height);

    std::shared_ptr<WebGPUFrame> m_frame;
    const WebGPUPipelineState* m_pipeline = nullptr;
    const WebGPUComputePipeline* m_compute = nullptr;
    std::array<const WebGPUBuffer*, 4> m_computeBuffers{};   // by binding: read, written, read, read
    WebGPUDevice::Constants m_computeConstants;
    // By their number in the shaders (Vulkan's bindings).
    static constexpr uint32_t BindingCount = 50;
    std::array<const WebGPUTexture*, BindingCount> m_textures{};
    std::array<const WebGPUBuffer*, BindingCount> m_buffers{};
    // Identities too: an address may be used again by a new object.
    std::array<uint64_t, BindingCount> m_identities{};
    struct Vertices { const WebGPUBuffer* buffer = nullptr; uint64_t offset = 0; };
    std::array<Vertices, 8> m_vertices{};
    const WebGPUBuffer* m_indices = nullptr;
    uint64_t m_indexOffset = 0;
    WebGPUDevice::Constants m_constants;
    Viewport m_viewport{};
    ScissorRect m_scissor{};
    uint32_t m_stencilReference = 0;
    bool m_hasViewport = false, m_hasScissor = false;
    uint64_t m_passSerial = 0;
    bool m_pipelineChanged = true, m_resourcesChanged = true, m_verticesChanged = true, m_indicesChanged = true,
        m_constantsChanged = true, m_viewportChanged = true, m_stencilChanged = true;
    std::vector<uint64_t> m_key;
};

class WebGPUGraphicsContextFactory final : public Engine::Graphics::IGraphicsContextFactory
{
public:
    explicit WebGPUGraphicsContextFactory(std::shared_ptr<WebGPUFrame> frame) : m_frame(std::move(frame)) {}
    std::unique_ptr<Engine::Graphics::IGraphicsContext> CreateContext() override
    { return std::make_unique<WebGPUGraphicsContext>(m_frame); }
    void PrepareFrame(uint32_t slot) override { m_slot = slot; ++m_serial; }
    uint32_t GetPreparedFrameSlot() const override { return m_slot; }
    uint64_t GetPreparedFrameSerial() const override { return m_serial; }
    bool SupportsDepthRectangleClear() const override { return true; }
    bool SupportsTemporalAntiAliasing() const override { return true; }
    bool SupportsSceneDepthCopy() const override { return true; }
    bool SupportsSceneColorCopy() const override { return true; }
private:
    std::shared_ptr<WebGPUFrame> m_frame;
    uint32_t m_slot = 0;
    uint64_t m_serial = 0;
};
}
#endif
