#include "pch.h"
#if defined(ENGINE_WEBGPU_ENABLED)
#include "Core/Platform/WindowThread.h"
#include "Core/Renderers/WebGPU/WebGPUResources.h"
#include <cstring>

namespace Engine::Renderers
{
using Engine::Graphics::GraphicsTextureFormat;
using Engine::Graphics::IGraphicsBuffer;
using Engine::Core::RunLaterOnWindowThread;
using Engine::Core::RunOnWindowThread;

namespace
{
// Sizes and offsets of writes and copies are multiples of four.
constexpr uint64_t Align4(uint64_t value) { return (value + 3) & ~uint64_t(3); }

uint16_t HalfFloat(float value)
{
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    const uint32_t sign = (bits >> 16) & 0x8000u;
    const uint32_t magnitude = bits & 0x7fffffffu;
    if (magnitude >= 0x477ff000u) return static_cast<uint16_t>(sign | (magnitude > 0x7f800000u ? 0x7e00u : 0x7bffu));
    if (magnitude < 0x33000000u) return static_cast<uint16_t>(sign);
    if (magnitude < 0x38800000u)
    {
        const uint32_t shift = 113u - (magnitude >> 23);
        const uint32_t mantissa = (magnitude & 0x7fffffu) | 0x800000u;
        return static_cast<uint16_t>(sign | ((mantissa >> (shift + 13u)) + ((mantissa >> (shift + 12u)) & 1u)));
    }
    return static_cast<uint16_t>(sign | ((magnitude - 0x38000000u + 0x1000u) >> 13));
}
}

WebGPUBuffer::WebGPUBuffer(WebGPUDevice& device, Usage usage, AccessMode access, uint64_t size,
    const void* initialData, uint32_t elementStride)
    : m_device(device), m_usage(usage), m_access(access), m_size(size), m_stride(elementStride)
{
    if (access == AccessMode::Upload)
    {
        m_data.resize(static_cast<size_t>(Align4(size)));
        if (initialData) std::memcpy(m_data.data(), initialData, static_cast<size_t>(size));
    }
    if (usage != Usage::ConstantBuffer) RunOnWindowThread([&] { Create(initialData); });
}

WebGPUBuffer::~WebGPUBuffer()
{
    if (m_buffer) RunLaterOnWindowThread([buffer = std::move(m_buffer)]() mutable { buffer = nullptr; });
}

void WebGPUBuffer::Create(const void* initialData)
{
    wgpu::BufferDescriptor description{};
    // A buffer must hold one element of whatever shader it is bound to; the largest, an
    // object's record, has 2048 bytes.
    description.size = m_usage == Usage::ShaderResource ? std::max<uint64_t>(Align4(m_size), 2048) : Align4(m_size);
    description.usage = m_access == AccessMode::Readback
        ? wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst
        : wgpu::BufferUsage::Vertex | wgpu::BufferUsage::Index | wgpu::BufferUsage::Storage |
            wgpu::BufferUsage::Indirect | wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::CopySrc;
    m_buffer = m_device.device.CreateBuffer(&description);
    if (!m_buffer) throw std::runtime_error("WebGPU: a buffer of " + std::to_string(m_size) + " bytes could not be made.");
    if (!initialData || m_access == AccessMode::Readback) return;
    const uint64_t whole = m_size & ~uint64_t(3);
    if (whole) m_device.queue.WriteBuffer(m_buffer, 0, initialData, static_cast<size_t>(whole));
    if (whole != m_size)
    {
        uint8_t last[4]{};
        std::memcpy(last, static_cast<const uint8_t*>(initialData) + whole, static_cast<size_t>(m_size - whole));
        m_device.queue.WriteBuffer(m_buffer, whole, last, sizeof(last));
    }
}

void* WebGPUBuffer::Map()
{
    if (m_access == AccessMode::Upload) return m_data.data();
    if (m_access != AccessMode::Readback) throw std::runtime_error("Only upload buffers can be written with WebGPU");
#if defined(__EMSCRIPTEN__)
    return nullptr;
#else
    m_device.WaitFor(std::min(m_writtenIn, m_device.Submitted()));
    bool mapped = false;
    m_device.instance.WaitAny(m_buffer.MapAsync(wgpu::MapMode::Read, 0, wgpu::kWholeMapSize, wgpu::CallbackMode::WaitAnyOnly,
        [&](wgpu::MapAsyncStatus status, wgpu::StringView) { mapped = status == wgpu::MapAsyncStatus::Success; }), UINT64_MAX);
    return mapped ? const_cast<void*>(m_buffer.GetConstMappedRange()) : nullptr;
#endif
}

void WebGPUBuffer::Unmap()
{
    if (m_access == AccessMode::Readback) m_buffer.Unmap();
    else FlushMappedWrites();
}

bool WebGPUBuffer::IsReadbackReady() const
{
    return m_access == AccessMode::Readback && m_writtenIn && m_device.Complete(m_writtenIn);
}

void WebGPUBuffer::FlushMappedWrites(uint64_t offset, uint64_t size)
{
    if (m_access != AccessMode::Upload || !m_buffer || offset >= m_size) return;
    const uint64_t start = offset & ~uint64_t(3);
    const uint64_t end = std::min<uint64_t>(Align4(offset + std::min(size, m_size - offset)), m_data.size());
    if (end > start)
        RunOnWindowThread([&]
            { m_device.queue.WriteBuffer(m_buffer, start, m_data.data() + start, static_cast<size_t>(end - start)); });
}

std::unique_ptr<IGraphicsBuffer> WebGPUBufferFactory::CreateBuffer(IGraphicsBuffer::Usage usage,
    IGraphicsBuffer::AccessMode access, uint64_t size, const void* initialData, uint32_t elementStride)
{
    if (!size) throw std::runtime_error("WebGPU: an empty buffer was asked for.");
    return std::make_unique<WebGPUBuffer>(m_device, usage, access, size, initialData, elementStride);
}

std::unique_ptr<IGraphicsBuffer> WebGPUBufferFactory::CreateStaticShaderResource(uint64_t size, const void* initialData,
    uint32_t elementStride)
{
    return CreateBuffer(IGraphicsBuffer::Usage::ShaderResource, IGraphicsBuffer::AccessMode::Default, size, initialData,
        elementStride);
}

std::unique_ptr<IGraphicsBuffer> WebGPUBufferFactory::CreateStaticVertexBuffer(uint64_t size, const void* initialData)
{
    return CreateBuffer(IGraphicsBuffer::Usage::VertexBuffer, IGraphicsBuffer::AccessMode::Default, size, initialData);
}

WebGPUTexture::WebGPUTexture(wgpu::Texture texture, bool array, bool depth, bool filterable, uint64_t bytes)
    : m_texture(std::move(texture)), m_array(array), m_depth(depth), m_filterable(filterable), m_bytes(bytes)
{
    wgpu::TextureViewDescriptor view{};
    view.dimension = array ? wgpu::TextureViewDimension::e2DArray : wgpu::TextureViewDimension::e2D;
    m_view = m_texture.CreateView(&view);
}

WebGPUTexture::~WebGPUTexture()
{
    RunLaterOnWindowThread([view = std::move(m_view), texture = std::move(m_texture)]() mutable { view = nullptr; texture = nullptr; });
}

std::shared_ptr<Engine::Graphics::IGraphicsTexture> WebGPUTextureFactory::CreateDepthTexture2D(uint32_t width, uint32_t height)
{
    if (!width || !height) return nullptr;
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> result;
    RunOnWindowThread([&]
    {
        wgpu::TextureDescriptor description{};
        description.size = { width, height, 1 };
        description.format = wgpu::TextureFormat::Depth32Float;
        description.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
        wgpu::Texture texture = m_device.device.CreateTexture(&description);
        if (!texture) return;
        result = std::make_shared<WebGPUTexture>(std::move(texture), false, true, false, uint64_t(width) * height * 4);
    });
    return result;
}

std::shared_ptr<Engine::Graphics::IGraphicsTexture> WebGPUTextureFactory::Create(uint32_t width, uint32_t height,
    uint32_t layers, bool array, const uint8_t* pixels, uint32_t mipLevels, GraphicsTextureFormat format, bool srgb)
{
    if (!width || !height || !layers || !pixels || !mipLevels ||
        !Engine::Graphics::GraphicsTextureIsValidBase(format, width, height)) return nullptr;
    const bool blocks = Engine::Graphics::GraphicsTextureIsBlockCompressed(format);
    if (blocks && !m_device.blockCompression) return nullptr;
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> result;
    RunOnWindowThread([&]
    {
        // Not every GPU filters 32-bit floats: halves there.
        const bool halves = format == GraphicsTextureFormat::Rgba32Float && !m_device.filterFloat32;
        wgpu::TextureDescriptor description{};
        description.size = { width, height, layers };
        description.mipLevelCount = mipLevels;
        description.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst | wgpu::TextureUsage::CopySrc;
        switch (format)
        {
        case GraphicsTextureFormat::Rgba32Float:
            description.format = halves ? wgpu::TextureFormat::RGBA16Float : wgpu::TextureFormat::RGBA32Float; break;
        case GraphicsTextureFormat::Bc1:
            description.format = srgb ? wgpu::TextureFormat::BC1RGBAUnormSrgb : wgpu::TextureFormat::BC1RGBAUnorm; break;
        case GraphicsTextureFormat::Bc4: description.format = wgpu::TextureFormat::BC4RUnorm; break;
        case GraphicsTextureFormat::Bc5: description.format = wgpu::TextureFormat::BC5RGUnorm; break;
        case GraphicsTextureFormat::Bc7:
            description.format = srgb ? wgpu::TextureFormat::BC7RGBAUnormSrgb : wgpu::TextureFormat::BC7RGBAUnorm; break;
        default: description.format = srgb ? wgpu::TextureFormat::RGBA8UnormSrgb : wgpu::TextureFormat::RGBA8Unorm;
        }
        wgpu::Texture texture = m_device.device.CreateTexture(&description);
        if (!texture) return;

        // The source holds each layer's whole mip chain, largest level first.
        size_t offset = 0;
        uint64_t total = 0;
        std::vector<uint16_t> converted;
        for (uint32_t layer = 0; layer < layers; ++layer)
        {
            uint32_t mipWidth = width, mipHeight = height;
            for (uint32_t mip = 0; mip < mipLevels; ++mip)
            {
                const size_t bytes = static_cast<size_t>(Engine::Graphics::GraphicsTextureMipBytes(format, mipWidth, mipHeight));
                wgpu::TexelCopyTextureInfo target{};
                target.texture = texture;
                target.mipLevel = mip;
                target.origin = { 0, 0, layer };
                wgpu::TexelCopyBufferLayout layout{};
                layout.bytesPerRow = Engine::Graphics::GraphicsTextureRowBytes(format, mipWidth);
                layout.rowsPerImage = Engine::Graphics::GraphicsTextureRowCount(format, mipHeight);
                // Small levels of a compressed texture still take a whole block.
                const wgpu::Extent3D extent{ blocks ? (mipWidth + 3u) & ~3u : mipWidth,
                    blocks ? (mipHeight + 3u) & ~3u : mipHeight, 1 };
                const void* source = pixels + offset;
                size_t written = bytes;
                if (halves)
                {
                    const auto* values = reinterpret_cast<const float*>(source);
                    converted.resize(bytes / sizeof(float));
                    for (size_t index = 0; index < converted.size(); ++index) converted[index] = HalfFloat(values[index]);
                    source = converted.data();
                    written = converted.size() * sizeof(uint16_t);
                    layout.bytesPerRow /= 2;
                }
                m_device.queue.WriteTexture(&target, source, written, &layout, &extent);
                total += written;
                offset += bytes;
                mipWidth = std::max(1u, mipWidth / 2);
                mipHeight = std::max(1u, mipHeight / 2);
            }
        }
        result = std::make_shared<WebGPUTexture>(std::move(texture), array, false, true, total);
    });
    return result;
}
}
#endif
