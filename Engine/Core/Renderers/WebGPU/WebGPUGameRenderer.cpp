#include "pch.h"
#if defined(ENGINE_WEBGPU_ENABLED)
#include "Core/Platform/WindowThread.h"
#include "Core/Renderers/WebGPU/WebGPUGameRenderer.h"
#include "Core/Renderers/WebGPU/WebGPURenderer.h"
#include "Core/Graphics/GraphicsCommandPacket.h"
#include <cmath>

namespace Engine::Renderers
{
namespace
{
double MillisecondsSince(std::chrono::steady_clock::time_point start)
{ return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(); }
}

std::unique_ptr<IGameRenderer> CreateWebGPUGameRenderer(const std::string& graphicsDevice)
{ return std::make_unique<WebGPUGameRenderer>(graphicsDevice); }

WebGPUGameRenderer::~WebGPUGameRenderer() { WaitIdle(); }

bool WebGPUGameRenderer::Init(void* window, uint32_t width, uint32_t height)
{
    m_width = std::max(width, 1u);
    m_height = std::max(height, 1u);
    UpdateRenderExtent();
    m_device = std::make_unique<WebGPUDevice>();
    m_device->Init(window);
    if (m_graphicsDevice != "Auto" && !m_graphicsDevice.empty() && m_graphicsDevice != m_device->adapterName)
        WebGPULog("The project asks for " + m_graphicsDevice + "; WebGPU chooses the GPU itself.");
    m_frame = std::make_shared<WebGPUFrame>(*m_device);
    m_provider = std::make_unique<WebGPUGraphicsProvider>(*m_device, m_frame);
    m_postProcess = std::make_unique<WebGPUPostProcess>();
    Engine::Core::RunOnWindowThread([this] { m_postProcess->Init(*m_frame, m_renderWidth, m_renderHeight); });
    return true;
}

void WebGPUGameRenderer::UpdateRenderExtent()
{
    const auto scaled = [scale = m_renderScale](uint32_t extent)
    { return std::clamp(static_cast<uint32_t>(std::lround(double(extent) * scale)), 1u, std::max(1u, extent)); };
    m_renderWidth = scaled(m_width);
    m_renderHeight = scaled(m_height);
}

void WebGPUGameRenderer::Resize(uint32_t width, uint32_t height)
{
    if (!width || !height || (width == m_width && height == m_height)) return;
    m_width = width;
    m_height = height;
    m_configured = false;
    UpdateRenderExtent();
    if (m_postProcess) m_postProcess->Resize(m_renderWidth, m_renderHeight);
}

void WebGPUGameRenderer::ApplyRenderScale(float scale)
{
    const float previous = m_renderScale;
    SetRenderScale(scale);
    if (m_renderScale == previous) return;
    UpdateRenderExtent();
    if (m_postProcess)
        Engine::Core::RunOnWindowThread([this] { m_postProcess->Resize(m_renderWidth, m_renderHeight); });
}

void WebGPUGameRenderer::SetVsync(bool enabled)
{
    if (m_vsync == enabled) return;
    m_vsync = enabled;
    m_configured = false;
}

void WebGPUGameRenderer::Configure()
{
    wgpu::SurfaceConfiguration configuration{};
    configuration.device = m_device->device;
    configuration.format = m_device->surfaceFormat;
    configuration.usage = wgpu::TextureUsage::RenderAttachment;
    if (m_device->surfaceCopy) configuration.usage |= wgpu::TextureUsage::CopySrc;
    configuration.width = m_width;
    configuration.height = m_height;
    configuration.presentMode = wgpu::PresentMode::Fifo;
    if (!m_vsync)
        for (const auto mode : { wgpu::PresentMode::Mailbox, wgpu::PresentMode::Immediate })
            if (std::find(m_device->presentModes.begin(), m_device->presentModes.end(), mode) != m_device->presentModes.end())
                configuration.presentMode = mode;
    m_device->surface.Configure(&configuration);
    m_configured = true;
}

void WebGPUGameRenderer::BeginFrame()
{
    m_device->Poll();
    // Two frames on their way at most, so that input is not shown late.
    if (m_device->Submitted() > 1) m_device->WaitFor(m_device->Submitted() - 1);
    m_frame->Begin();
    m_slot ^= 1u;
    m_provider->GetContextFactory()->PrepareFrame(m_slot);
    m_recording = true;
    m_sceneBegun = false;
}

void WebGPUGameRenderer::Clear(float r, float g, float b, float a)
{
    if (!m_recording || m_sceneBegun) return;
    m_clearColor[0] = r; m_clearColor[1] = g; m_clearColor[2] = b; m_clearColor[3] = a;
    m_postProcess->BeginScene(m_clearColor);
    m_sceneBegun = true;
}

std::unique_ptr<Engine::Graphics::IGraphicsContext> WebGPUGameRenderer::CreateFrameGraphicsContext()
{ return m_recording ? m_provider->GetContextFactory()->CreateContext() : nullptr; }

void WebGPUGameRenderer::EndFrame()
{
    if (!m_recording) return;
    if (!m_sceneBegun) Clear(m_clearColor[0], m_clearColor[1], m_clearColor[2], m_clearColor[3]);
    m_recording = false;
    const auto overlay = TakeOverlayCommands();

    if (!m_configured) Configure();
    auto start = std::chrono::steady_clock::now();
    wgpu::SurfaceTexture image{};
    m_device->surface.GetCurrentTexture(&image);
    const bool visible = image.status == wgpu::SurfaceGetCurrentTextureStatus::SuccessOptimal ||
        image.status == wgpu::SurfaceGetCurrentTextureStatus::SuccessSuboptimal;
    if (image.status != wgpu::SurfaceGetCurrentTextureStatus::SuccessOptimal) m_configured = false;
    m_telemetry.cpuPresentationMilliseconds = MillisecondsSince(start);
    const bool capture = visible && m_captureRequested && m_device->surfaceCopy;
    if (visible)
    {
        const uint32_t width = image.texture.GetWidth(), height = image.texture.GetHeight();
        m_postProcess->Compose(image.texture.CreateView(), width, height, m_clearColor);
        if (overlay)
            if (auto context = m_provider->GetContextFactory()->CreateContext()) overlay->Replay(*context);
        m_frame->FinishTarget();
        if (capture)
        {
            const uint32_t rowBytes = (width * 4 + 255) & ~255u;
            if (!m_capture || m_captureWidth != width || m_captureHeight != height)
                m_capture = std::make_unique<WebGPUBuffer>(*m_device, WebGPUBuffer::Usage::ShaderResource,
                    WebGPUBuffer::AccessMode::Readback, uint64_t(rowBytes) * height, nullptr, 0);
            m_captureWidth = width;
            m_captureHeight = height;
            wgpu::TexelCopyTextureInfo from{};
            from.texture = image.texture;
            wgpu::TexelCopyBufferInfo to{};
            to.buffer = m_capture->Native();
            to.layout.bytesPerRow = rowBytes;
            to.layout.rowsPerImage = height;
            const wgpu::Extent3D extent{ width, height, 1 };
            m_frame->encoder.CopyTextureToBuffer(&from, &to, &extent);
            m_capture->Written();
            m_captureRequested = false;
        }
    }
    else m_frame->FinishTarget();

    start = std::chrono::steady_clock::now();
    m_device->Submit(m_frame->encoder.Finish());
    m_frame->encoder = nullptr;
    m_telemetry.cpuSubmissionMilliseconds = MillisecondsSince(start);
#if !defined(__EMSCRIPTEN__)   // a browser shows the picture when the frame's function returns
    start = std::chrono::steady_clock::now();
    if (visible) m_device->surface.Present();
    m_telemetry.cpuPresentationMilliseconds += MillisecondsSince(start);
#endif
}

bool WebGPUGameRenderer::ReadSceneCaptureRGBA(std::vector<uint8_t>& pixels, uint32_t& width, uint32_t& height)
{
    if (!m_capture) return false;
    const auto* rows = static_cast<const uint8_t*>(m_capture->Map());
    if (!rows) return false;
    width = m_captureWidth;
    height = m_captureHeight;
    const size_t rowBytes = size_t(width) * 4, stride = (rowBytes + 255) & ~size_t(255);
    pixels.resize(rowBytes * height);
    for (uint32_t row = 0; row < height; ++row) std::memcpy(pixels.data() + row * rowBytes, rows + row * stride, rowBytes);
    m_capture->Unmap();
    if (m_device->surfaceFormat == wgpu::TextureFormat::BGRA8Unorm)
        for (size_t index = 0; index < pixels.size(); index += 4) std::swap(pixels[index], pixels[index + 2]);
    return true;
}
}
#endif
