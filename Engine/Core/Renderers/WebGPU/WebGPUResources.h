#pragma once
#if defined(ENGINE_WEBGPU_ENABLED)
#include "Core/Graphics/IGraphicsBuffer.h"
#include "Core/Graphics/IGraphicsTexture.h"
#include "Core/Renderers/WebGPU/WebGPUDevice.h"

namespace Engine::Renderers
{
// Upload buffers are written in memory; Unmap and FlushMappedWrites queue the changed
// bytes for the GPU. Constant buffers stay in memory: draws copy from them.
class WebGPUBuffer final : public Engine::Graphics::IGraphicsBuffer
{
public:
    WebGPUBuffer(WebGPUDevice& device, Usage usage, AccessMode access, uint64_t size, const void* initialData,
        uint32_t elementStride);
    ~WebGPUBuffer() override;
    Usage GetUsage() const override { return m_usage; }
    AccessMode GetAccessMode() const override { return m_access; }
    uint64_t GetSize() const override { return m_size; }
    uint32_t GetElementStride() const override { return m_stride; }
    uint64_t GetUploadShadowSize() const override { return m_data.size(); }
    void* Map() override;
    void Unmap() override;
    bool IsReadbackReady() const override;
    void FlushMappedWrites(uint64_t offset = 0, uint64_t size = UINT64_MAX) override;
    void* GetNativeHandle() const override { return m_buffer ? static_cast<void*>(m_buffer.Get()) : const_cast<uint8_t*>(m_data.data()); }

    const wgpu::Buffer& Native() const { return m_buffer; }
    uint64_t Identity() const { return m_identity; }
    const uint8_t* Data() const { return m_data.empty() ? nullptr : m_data.data(); }
    // A copy into this readback buffer was recorded: its data come with that frame.
    void Written() { m_writtenIn = m_device.Submitted() + 1; }

private:
    void Create(const void* initialData);
    WebGPUDevice& m_device;
    Usage m_usage;
    AccessMode m_access;
    uint64_t m_size;
    uint32_t m_stride;
    wgpu::Buffer m_buffer;
    std::vector<uint8_t> m_data;
    uint64_t m_identity = WebGPUDevice::NextIdentity();
    uint64_t m_writtenIn = 0;
};

class WebGPUBufferFactory final : public Engine::Graphics::IGraphicsBufferFactory
{
public:
    explicit WebGPUBufferFactory(WebGPUDevice& device) : m_device(device) {}
    std::unique_ptr<Engine::Graphics::IGraphicsBuffer> CreateBuffer(Engine::Graphics::IGraphicsBuffer::Usage usage,
        Engine::Graphics::IGraphicsBuffer::AccessMode access, uint64_t size, const void* initialData = nullptr,
        uint32_t elementStride = 0) override;
    std::unique_ptr<Engine::Graphics::IGraphicsBuffer> CreateStaticShaderResource(uint64_t size, const void* initialData,
        uint32_t elementStride) override;
    std::unique_ptr<Engine::Graphics::IGraphicsBuffer> CreateStaticVertexBuffer(uint64_t size, const void* initialData) override;
    bool SupportsBufferRegionCopy() const override { return true; }

private:
    WebGPUDevice& m_device;
};

class WebGPUTexture final : public Engine::Graphics::IGraphicsTexture
{
public:
    WebGPUTexture(wgpu::Texture texture, bool array, bool depth, bool filterable, uint64_t bytes);
    ~WebGPUTexture() override;
    void* GetNativeHandle() const override { return m_view.Get(); }
    uint64_t GetAllocationSizeBytes() const override { return m_bytes; }
    const wgpu::Texture& Native() const { return m_texture; }
    const wgpu::TextureView& View() const { return m_view; }
    uint64_t Identity() const { return m_identity; }
    bool IsArray() const { return m_array; }
    bool IsDepth() const { return m_depth; }
    bool IsFilterable() const { return m_filterable; }

private:
    wgpu::Texture m_texture;
    wgpu::TextureView m_view;
    bool m_array, m_depth, m_filterable;
    uint64_t m_bytes;
    uint64_t m_identity = WebGPUDevice::NextIdentity();
};

class WebGPUTextureFactory final : public Engine::Graphics::IGraphicsTextureFactory
{
public:
    explicit WebGPUTextureFactory(WebGPUDevice& device) : m_device(device) {}
    bool SupportsBlockCompression() const override { return m_device.blockCompression; }
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> CreateTexture2D(uint32_t width, uint32_t height,
        const uint8_t* pixels, uint32_t mipLevels, Engine::Graphics::GraphicsTextureFormat format, bool srgb = true) override
    { return Create(width, height, 1, false, pixels, mipLevels, format, srgb); }
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> CreateTexture2DArray(uint32_t width, uint32_t height,
        uint32_t layers, const uint8_t* pixels, uint32_t mipLevels, Engine::Graphics::GraphicsTextureFormat format,
        bool srgb = true) override
    { return Create(width, height, layers, true, pixels, mipLevels, format, srgb); }
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> CreateDepthTexture2D(uint32_t width, uint32_t height) override;

private:
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> Create(uint32_t width, uint32_t height, uint32_t layers,
        bool array, const uint8_t* pixels, uint32_t mipLevels, Engine::Graphics::GraphicsTextureFormat format, bool srgb);
    WebGPUDevice& m_device;
};
}
#endif
