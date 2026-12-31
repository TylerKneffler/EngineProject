#pragma once
#if defined(ENGINE_WEBGPU_ENABLED)
#include "Core/Renderers/IGameRenderer.h"
#include "Core/Renderers/WebGPU/WebGPUPostProcess.h"

namespace Engine::Renderers
{
class WebGPUGraphicsProvider final : public Engine::Graphics::IGraphicsProvider
{
public:
    WebGPUGraphicsProvider(WebGPUDevice& device, std::shared_ptr<WebGPUFrame> frame)
        : m_buffers(device), m_pipelines(device), m_contexts(std::move(frame)), m_textures(device) {}
    Engine::Graphics::IShaderCompiler* GetShaderCompiler() override { return &m_compiler; }
    Engine::Graphics::IGraphicsBufferFactory* GetBufferFactory() override { return &m_buffers; }
    Engine::Graphics::IPipelineStateFactory* GetPipelineStateFactory() override { return &m_pipelines; }
    Engine::Graphics::IGraphicsContextFactory* GetContextFactory() override { return &m_contexts; }
    Engine::Graphics::IGraphicsTextureFactory* GetTextureFactory() override { return &m_textures; }
private:
    WebGPUShaderCompiler m_compiler;
    WebGPUBufferFactory m_buffers;
    WebGPUPipelineStateFactory m_pipelines;
    WebGPUGraphicsContextFactory m_contexts;
    WebGPUTextureFactory m_textures;
};

// Games on WebGPU: the browser's own, or Dawn on top of DirectX 12, Vulkan or Metal. Not
// for the editor. No compute shaders yet: particles and culling run on the processor.
class WebGPUGameRenderer final : public IGameRenderer
{
public:
    explicit WebGPUGameRenderer(std::string graphicsDevice = "Auto") : m_graphicsDevice(std::move(graphicsDevice)) {}
    ~WebGPUGameRenderer() override;
    bool Init(void* window, uint32_t width, uint32_t height) override;
    void Resize(uint32_t width, uint32_t height) override;
    uint32_t GetWidth() const override { return m_width; }
    uint32_t GetHeight() const override { return m_height; }
    uint32_t GetRenderWidth() const override { return m_renderWidth; }
    uint32_t GetRenderHeight() const override { return m_renderHeight; }
    void ApplyRenderScale(float scale) override;
    const char* GetBackendName() const override { return "webgpu"; }
    std::string GetGraphicsDeviceName() const override { return m_device ? m_device->adapterName : "unknown"; }
    void Clear(float r, float g, float b, float a = 1.f) override;
    Engine::Graphics::IGraphicsProvider* GetGraphicsProvider() override { return m_provider.get(); }
    void WaitIdle() override { if (m_device) m_device->WaitFor(m_device->Submitted()); }
    void SetVsync(bool enabled) override;
    void BeginFrame() override;
    void EndFrame() override;
    std::unique_ptr<Engine::Graphics::IGraphicsContext> CreateFrameGraphicsContext() override;
    uint64_t GetSubmittedFrameToken() const override { return m_device ? m_device->Submitted() : 0; }
    bool IsFrameComplete(uint64_t token) override { return !m_device || m_device->Complete(token); }
    void RequestSceneCapture() override { m_captureRequested = true; }
    bool ReadSceneCaptureRGBA(std::vector<uint8_t>& pixels, uint32_t& width, uint32_t& height) override;
    Engine::Graphics::FrameTimingTelemetry GetFrameTimingTelemetry() const override { return m_telemetry; }

private:
    void Configure();
    void UpdateRenderExtent();
    std::string m_graphicsDevice;
    std::unique_ptr<WebGPUDevice> m_device;
    std::shared_ptr<WebGPUFrame> m_frame;
    std::unique_ptr<WebGPUGraphicsProvider> m_provider;
    std::unique_ptr<WebGPUPostProcess> m_postProcess;
    uint32_t m_width = 0, m_height = 0, m_renderWidth = 0, m_renderHeight = 0;
    bool m_recording = false, m_sceneBegun = false, m_vsync = true, m_configured = false, m_captureRequested = false;
    float m_clearColor[4] = { .1f, .1f, .1f, 1.f };
    uint32_t m_slot = 0;
    std::unique_ptr<WebGPUBuffer> m_capture;
    uint32_t m_captureWidth = 0, m_captureHeight = 0;
    Engine::Graphics::FrameTimingTelemetry m_telemetry{};
};
}
#endif
