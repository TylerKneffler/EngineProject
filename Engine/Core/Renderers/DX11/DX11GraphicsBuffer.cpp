#include "pch.h"
#include "Core/Renderers/DX11/DX11GraphicsBuffer.h"

namespace Engine::Renderers
{
D3D11GraphicsBuffer::D3D11GraphicsBuffer(
    Microsoft::WRL::ComPtr<ID3D11Buffer> buffer,
    Usage usage, AccessMode access, uint64_t size, const void* initialData,
    uint32_t elementStride, Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv,
    std::shared_ptr<Engine::Graphics::NativeSubmissionProbe> probe)
    : m_buffer(std::move(buffer)), m_usage(usage), m_access(access), m_size(size),
      m_elementStride(elementStride), m_srv(std::move(srv)),m_native(std::move(probe))
{
    if (access == AccessMode::Upload)
    {
        m_shadowData.resize(static_cast<size_t>(size));
        if (initialData)
            std::memcpy(m_shadowData.data(), initialData, static_cast<size_t>(size));
    }
}

void* D3D11GraphicsBuffer::Map()
{
    if (m_access == AccessMode::Readback)
    {
        if (m_readbackContext) return nullptr;
        Microsoft::WRL::ComPtr<ID3D11Device> device;
        m_buffer->GetDevice(&device);
        if (!device) return nullptr;
        device->GetImmediateContext(&m_readbackContext);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (!m_readbackContext || FAILED(Engine::Graphics::MeasureNative(m_native.get(),Engine::Graphics::NativeOperation::Readback,[&] { return m_readbackContext->Map(m_buffer.Get(),
            0, D3D11_MAP_READ, 0, &mapped); })))
        {
            m_readbackContext.Reset();
            return nullptr;
        }
        return mapped.pData;
    }
    if (m_access != AccessMode::Upload)
        throw std::runtime_error("Only upload buffers are CPU-writable in the DX11 backend");
    return m_shadowData.data();
}

bool D3D11GraphicsBuffer::IsReadbackReady() const
{
    if (m_access != AccessMode::Readback || !m_readbackFence) return false;
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    m_buffer->GetDevice(&device);
    if (!device) return false;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);
    return context && context->GetData(m_readbackFence.Get(),nullptr,0,
        D3D11_ASYNC_GETDATA_DONOTFLUSH)==S_OK;
}

void D3D11GraphicsBuffer::Unmap()
{
    if (m_access == AccessMode::Readback)
    {
        if (m_readbackContext)
            Engine::Graphics::MeasureNative(m_native.get(),Engine::Graphics::NativeOperation::Readback,[&] { return m_readbackContext->Unmap(m_buffer.Get(), 0); });
        m_readbackContext.Reset();
        return;
    }
    // Map() exposes the CPU shadow for every upload-buffer usage.  Callers
    // reasonably expect Unmap() to publish those writes regardless of whether
    // the buffer contains vertices, indices, constants, or structured data.
    // Restricting this to vertex buffers left reused terrain index buffers on
    // the GPU with their previous chunk's topology: new vertices were then
    // connected by stale indices, producing long stretched triangles along
    // streamed chunk edges.
    FlushMappedWrites();
}

void D3D11GraphicsBuffer::FlushMappedWrites(uint64_t offset, uint64_t size)
{
    if (m_access != AccessMode::Upload || !m_buffer || m_shadowData.empty())
        return;
    if (offset >= m_size)
        return;
    const uint64_t availableBytes = m_size - offset;
    const uint64_t requestedBytes = size == UINT64_MAX ? availableBytes : size;
    if (requestedBytes == 0 || requestedBytes > availableBytes)
        return;
    // D3D11_MAP_WRITE_DISCARD invalidates the complete native resource, not
    // merely the byte range requested by the caller.  The range still guards
    // empty/out-of-bounds flushes above, but a successful discard must restore
    // the entire CPU shadow.  Copying only [offset, offset + size) caused later
    // partial updates (morph weights, object records, and editor debug tails)
    // to leave every untouched byte in the GPU buffer undefined.
    D3D11_BUFFER_DESC bufferDesc{};
    m_buffer->GetDesc(&bufferDesc);
    const size_t nativeByteCount = static_cast<size_t>(
        std::min<uint64_t>(m_shadowData.size(), static_cast<uint64_t>(bufferDesc.ByteWidth)));
    if (nativeByteCount == 0)
        return;
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
    m_buffer->GetDevice(&device);
    if (!device) return;
    device->GetImmediateContext(&context);
    if (!context) return;
    if (bufferDesc.Usage == D3D11_USAGE_DEFAULT)
    {
        const uint64_t end=std::min<uint64_t>(offset+requestedBytes,nativeByteCount);
        if(end<=offset) return;
        D3D11_BOX region{};
        region.left=static_cast<UINT>(offset); region.right=static_cast<UINT>(end);
        region.bottom=1; region.back=1;
        Engine::Graphics::MeasureNative(m_native.get(),Engine::Graphics::NativeOperation::Upload,[&] { return context->UpdateSubresource(m_buffer.Get(),0,&region,m_shadowData.data()+offset,0,0); });
        return;
    }
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (SUCCEEDED(Engine::Graphics::MeasureNative(m_native.get(),Engine::Graphics::NativeOperation::Map,[&] { return context->Map(m_buffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped); })))
    {
        const size_t copyBytes = std::min<size_t>(nativeByteCount, m_shadowData.size());
        std::memcpy(mapped.pData, m_shadowData.data(), copyBytes);
        Engine::Graphics::MeasureNative(m_native.get(),Engine::Graphics::NativeOperation::Unmap,[&] { return context->Unmap(m_buffer.Get(), 0); });
    }
}

std::unique_ptr<Engine::Graphics::IGraphicsBuffer> D3D11BufferFactory::CreateStaticShaderResource(
    uint64_t sizeBytes, const void* initialData, uint32_t elementStride)
{
    if (!initialData)
        throw std::runtime_error("Static DX11 buffers require initial data");
    return CreateBuffer(Engine::Graphics::IGraphicsBuffer::Usage::ShaderResource,
        Engine::Graphics::IGraphicsBuffer::AccessMode::Default,
        sizeBytes, initialData, elementStride);
}

std::unique_ptr<Engine::Graphics::IGraphicsBuffer> D3D11BufferFactory::CreateStaticVertexBuffer(
    uint64_t sizeBytes, const void* initialData)
{
    if (!initialData)
        throw std::runtime_error("Static DX11 buffers require initial data");
    return CreateBuffer(Engine::Graphics::IGraphicsBuffer::Usage::VertexBuffer,
        Engine::Graphics::IGraphicsBuffer::AccessMode::Default,
        sizeBytes, initialData);
}

std::unique_ptr<Engine::Graphics::IGraphicsBuffer> D3D11BufferFactory::CreateBuffer(
    Engine::Graphics::IGraphicsBuffer::Usage usage,
    Engine::Graphics::IGraphicsBuffer::AccessMode access,
    uint64_t sizeBytes,
    const void* initialData, uint32_t elementStride)
{
    if (!m_device || sizeBytes == 0 || sizeBytes > UINT_MAX)
        throw std::runtime_error("Invalid DX11 buffer request");

    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = static_cast<UINT>(sizeBytes);
    desc.Usage = access == Engine::Graphics::IGraphicsBuffer::AccessMode::Upload
        ? D3D11_USAGE_DYNAMIC : (access == Engine::Graphics::IGraphicsBuffer::AccessMode::Readback ? D3D11_USAGE_STAGING : D3D11_USAGE_DEFAULT);
    desc.CPUAccessFlags = access == Engine::Graphics::IGraphicsBuffer::AccessMode::Upload
        ? D3D11_CPU_ACCESS_WRITE : (access == Engine::Graphics::IGraphicsBuffer::AccessMode::Readback ? D3D11_CPU_ACCESS_READ : 0);
    if(usage == Engine::Graphics::IGraphicsBuffer::Usage::ShaderResource &&
        access == Engine::Graphics::IGraphicsBuffer::AccessMode::Upload)
    { desc.Usage=D3D11_USAGE_DEFAULT; desc.CPUAccessFlags=0; }

    switch (usage)
    {
        case Engine::Graphics::IGraphicsBuffer::Usage::ConstantBuffer:
            desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            // D3D11GraphicsContext snapshots one logical record from the CPU
            // shadow arena into its own native constant buffer at draw time.
            // Keep this placeholder legal when the logical arena contains
            // stable ranges for many deferred draws.
            desc.ByteWidth = std::min<UINT>(
                (desc.ByteWidth + 15u) & ~15u,
                D3D11_REQ_CONSTANT_BUFFER_ELEMENT_COUNT * 16u);
            break;
        case Engine::Graphics::IGraphicsBuffer::Usage::VertexBuffer: desc.BindFlags = D3D11_BIND_VERTEX_BUFFER; break;
        case Engine::Graphics::IGraphicsBuffer::Usage::IndexBuffer: desc.BindFlags = D3D11_BIND_INDEX_BUFFER; break;
        case Engine::Graphics::IGraphicsBuffer::Usage::ShaderResource:
        case Engine::Graphics::IGraphicsBuffer::Usage::StorageBuffer:
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (usage == Engine::Graphics::IGraphicsBuffer::Usage::StorageBuffer)
            {
                if (access == Engine::Graphics::IGraphicsBuffer::AccessMode::Upload)
                    throw std::runtime_error("Writable DX11 storage requires Default access");
                desc.BindFlags |= D3D11_BIND_UNORDERED_ACCESS;
            }
            if (!elementStride || sizeBytes % elementStride != 0)
                throw std::runtime_error("Structured DX11 buffers require a valid element stride");
            desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
            desc.StructureByteStride = elementStride;
            break;
    }
    if (access == Engine::Graphics::IGraphicsBuffer::AccessMode::Readback)
    {
        desc.BindFlags = 0;
        desc.MiscFlags = 0;
        desc.StructureByteStride = 0;
    }

    D3D11_SUBRESOURCE_DATA data{};
    data.pSysMem = initialData;
    Microsoft::WRL::ComPtr<ID3D11Buffer> buffer;
    ThrowIfFailed(Engine::Graphics::MeasureNative(m_native.get(),Engine::Graphics::NativeOperation::ResourceCreate,[&] { return m_device->CreateBuffer(&desc, initialData ? &data : nullptr, &buffer); }));
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    if (access != Engine::Graphics::IGraphicsBuffer::AccessMode::Readback &&
        (usage == Engine::Graphics::IGraphicsBuffer::Usage::ShaderResource ||
         usage == Engine::Graphics::IGraphicsBuffer::Usage::StorageBuffer))
    {
        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format = DXGI_FORMAT_UNKNOWN;
        srvDesc.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
        srvDesc.Buffer.NumElements = static_cast<UINT>(sizeBytes / elementStride);
        ThrowIfFailed(Engine::Graphics::MeasureNative(m_native.get(),Engine::Graphics::NativeOperation::ResourceCreate,[&] { return m_device->CreateShaderResourceView(buffer.Get(), &srvDesc, &srv); }));
    }
    auto result = std::make_unique<D3D11GraphicsBuffer>(
        std::move(buffer), usage, access, sizeBytes, initialData, elementStride, std::move(srv),m_native);
    if (usage == Engine::Graphics::IGraphicsBuffer::Usage::StorageBuffer &&
        access == Engine::Graphics::IGraphicsBuffer::AccessMode::Default)
    {
        D3D11_UNORDERED_ACCESS_VIEW_DESC viewDesc{};
        viewDesc.Format = DXGI_FORMAT_UNKNOWN;
        viewDesc.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
        viewDesc.Buffer.NumElements = static_cast<UINT>(sizeBytes / elementStride);
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> view;
        ThrowIfFailed(Engine::Graphics::MeasureNative(m_native.get(),Engine::Graphics::NativeOperation::ResourceCreate,[&] { return m_device->CreateUnorderedAccessView(result->GetBuffer(),
            &viewDesc, &view); }));
        result->SetUnorderedAccessView(std::move(view));
    }
    return result;
}
}
