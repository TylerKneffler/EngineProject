#include "pch.h"
#if defined(ENGINE_WEBGPU_ENABLED)
#include "Core/Renderers/WebGPU/WebGPUGraphicsContext.h"

namespace Engine::Renderers
{
using Engine::Graphics::IGraphicsBuffer;

void WebGPUFrame::Begin()
{
    m_pass = nullptr;
    m_hasTarget = m_hadTarget = false;
    encoder = device.device.CreateCommandEncoder();
}

void WebGPUFrame::SetTarget(const Views& views)
{
    EndPass();
    m_views = views;
    m_hasTarget = true;
    ++m_targetSerial;
}

void WebGPUFrame::PushTarget(const Views& views)
{
    EndPass();
    m_saved = m_views;
    m_hadTarget = m_hasTarget;
    SetTarget(views);
}

void WebGPUFrame::PopTarget()
{
    FinishTarget();
    m_views = m_saved;
    m_hasTarget = m_hadTarget;
    ++m_targetSerial;
}

wgpu::RenderPassEncoder* WebGPUFrame::Pass()
{
    if (m_pass) return &m_pass;
    if (!m_hasTarget || !encoder) return nullptr;
    const wgpu::LoadOp loadOp = m_views.load ? wgpu::LoadOp::Load : wgpu::LoadOp::Clear;
    wgpu::RenderPassColorAttachment color{};
    color.view = m_views.color;
    color.loadOp = loadOp;
    color.storeOp = wgpu::StoreOp::Store;
    color.clearValue = m_views.clearColor;
    wgpu::RenderPassDepthStencilAttachment depth{};
    depth.view = m_views.depth;
    depth.depthLoadOp = loadOp;
    depth.depthStoreOp = wgpu::StoreOp::Store;
    depth.depthClearValue = m_views.clearDepth;
    if (m_views.stencil)
    {
        depth.stencilLoadOp = loadOp;
        depth.stencilStoreOp = wgpu::StoreOp::Store;
    }
    wgpu::RenderPassDescriptor description{};
    description.colorAttachmentCount = m_views.color ? 1 : 0;
    description.colorAttachments = &color;
    description.depthStencilAttachment = m_views.depth ? &depth : nullptr;
    m_pass = encoder.BeginRenderPass(&description);
    m_views.load = true;
    ++m_serial;
    return &m_pass;
}

void WebGPUFrame::EndPass()
{
    if (m_pass) m_pass.End();
    m_pass = nullptr;
}

void WebGPUFrame::FinishTarget()
{
    if (m_hasTarget && !m_views.load) Pass();
    EndPass();
}

namespace
{
// Engine slots to the numbers in the shaders, as VulkanTextureSystem::Bind.
uint32_t TextureBinding(uint32_t slot)
{
    if (slot < 6) return slot;
    switch (slot)
    {
    case 6: return 10;
    case 7: return 13;
    case 8: return 14;
    case 9: return 25;
    case 10: return 26;
    case 11: return 27;
    default: break;
    }
    // Slots 16 to 23 are in two places: the light cookies and profiles, and (12 to 29) 28 to 45.
    return slot < 30 ? slot + 16 : UINT32_MAX;
}

uint32_t BufferBinding(uint32_t slot)
{
    if ((slot >= 6 && slot <= 8) || slot == 10 || slot == 11 || slot == 14 || slot == 15 || (slot >= 45 && slot <= 47))
        return slot + 1;
    return UINT32_MAX;
}
}

void WebGPUGraphicsContext::SetPipeline(const Engine::Graphics::IPipelineState* pipeline)
{
    const auto* native = static_cast<const WebGPUPipelineState*>(pipeline);
    if (m_pipeline == native) return;
    m_pipeline = native;
    m_pipelineChanged = m_resourcesChanged = true;
}

void WebGPUGraphicsContext::SetConstantBuffer(uint32_t, const IGraphicsBuffer* buffer, uint64_t offset)
{
    const auto* native = static_cast<const WebGPUBuffer*>(buffer);
    if (!native || !native->Data() || offset >= native->GetSize()) return;
    const uint64_t bytes = native->GetElementStride() ? native->GetElementStride() : native->GetSize() - offset;
    m_constants = m_frame->device.PushConstants(native->Data() + offset,
        static_cast<uint32_t>(std::min({ bytes, native->GetSize() - offset, uint64_t(WebGPUDevice::ConstantBytes) })));
    m_constantsChanged = true;
}

void WebGPUGraphicsContext::SetStructuredBuffer(uint32_t slot, const IGraphicsBuffer* buffer)
{
    const uint32_t binding = BufferBinding(slot);
    if (binding == UINT32_MAX) return;
    const auto* native = static_cast<const WebGPUBuffer*>(buffer);
    const uint64_t identity = native ? native->Identity() : 0;
    if (m_buffers[binding] == native && m_identities[binding] == identity) return;
    m_buffers[binding] = native;
    m_identities[binding] = identity;
    m_resourcesChanged = true;
}

void WebGPUGraphicsContext::SetTexture(uint32_t slot, const Engine::Graphics::IGraphicsTexture* texture)
{
    const auto* native = static_cast<const WebGPUTexture*>(texture);
    const uint64_t identity = native ? native->Identity() : 0;
    const auto set = [&](uint32_t binding)
    {
        if (binding >= BindingCount || (m_textures[binding] == native && m_identities[binding] == identity)) return;
        m_textures[binding] = native;
        m_identities[binding] = identity;
        m_resourcesChanged = true;
    };
    set(TextureBinding(slot));
    if (slot >= 16 && slot < 24) set(slot + 1);
}

void WebGPUGraphicsContext::SetVertexBuffer(uint32_t slot, const IGraphicsBuffer* buffer, uint32_t, uint64_t offset)
{
    if (slot >= m_vertices.size()) return;
    m_vertices[slot] = { static_cast<const WebGPUBuffer*>(buffer), offset };
    m_verticesChanged = true;
}

void WebGPUGraphicsContext::SetIndexBuffer(const IGraphicsBuffer* buffer, uint32_t, uint64_t offset)
{
    m_indices = static_cast<const WebGPUBuffer*>(buffer);
    m_indexOffset = offset;
    m_indicesChanged = true;
}

void WebGPUGraphicsContext::FollowTarget()
{
    if (m_targetSerial == m_frame->TargetSerial()) return;
    m_targetSerial = m_frame->TargetSerial();
    m_hasViewport = m_hasScissor = false;
    m_viewportChanged = true;
}

wgpu::BindGroup WebGPUGraphicsContext::Group(const WebGPUGroupLayout& layout)
{
    WebGPUDevice& device = m_frame->device;
    m_key.assign(1, layout.identity);
    for (const WebGPUBinding& binding : layout.bindings)
        m_key.push_back(binding.binding < BindingCount ? m_identities[binding.binding] : 0);
    if (wgpu::BindGroup found = device.FindGroup(m_key)) return found;

    std::vector<wgpu::BindGroupEntry> entries;
    for (const WebGPUBinding& binding : layout.bindings)
    {
        wgpu::BindGroupEntry entry{};
        entry.binding = binding.binding;
        const bool known = binding.binding < BindingCount;
        switch (binding.kind)
        {
        case WebGPUBinding::Kind::Sampler: entry.sampler = device.materialSampler; break;
        case WebGPUBinding::Kind::PointSampler: entry.sampler = device.pointSampler; break;
        case WebGPUBinding::Kind::Storage:
        case WebGPUBinding::Kind::Uniform:
        {
            const WebGPUBuffer* buffer = known ? m_buffers[binding.binding] : nullptr;
            entry.buffer = buffer && buffer->Native() ? buffer->Native() : device.emptyBuffer;
            entry.size = buffer && buffer->Native() ? buffer->Native().GetSize() : WebGPUDevice::EmptyBufferSize;
            break;
        }
        default:
        {
            const bool array = binding.kind == WebGPUBinding::Kind::TextureArray;
            const WebGPUTexture* texture = known ? m_textures[binding.binding] : nullptr;
            const bool fits = texture && texture->IsArray() == array && (texture->IsFilterable() || !binding.filtered);
            entry.textureView = fits ? texture->View() : array ? device.whiteArray : device.white;
        }
        }
        entries.push_back(entry);
    }
    wgpu::BindGroupDescriptor description{};
    description.layout = layout.layout;
    description.entryCount = entries.size();
    description.entries = entries.data();
    wgpu::BindGroup group = device.device.CreateBindGroup(&description);
    device.KeepGroup(m_key, group);
    return group;
}

wgpu::RenderPassEncoder* WebGPUGraphicsContext::Prepare(bool indexed)
{
    if (!m_pipeline || (indexed && !m_indices)) return nullptr;
    wgpu::RenderPassEncoder* pass = m_frame->Pass();
    if (!pass) return nullptr;
    const WebGPUFrame::Views& target = *m_frame->Target();
    FollowTarget();
    if (m_passSerial != m_frame->PassSerial())
    {
        m_passSerial = m_frame->PassSerial();
        m_pipelineChanged = m_resourcesChanged = m_verticesChanged = m_indicesChanged = m_constantsChanged =
            m_viewportChanged = m_stencilChanged = true;
    }
    if (m_pipelineChanged)
    {
        const wgpu::RenderPipeline& pipeline = m_pipeline->Pipeline(target.target);
        if (!pipeline) return nullptr;
        pass->SetPipeline(pipeline);
        m_pipelineChanged = false;
        m_verticesChanged = true;
    }
    if (m_resourcesChanged)
    {
        pass->SetBindGroup(0, Group(m_pipeline->Material()));
        pass->SetBindGroup(1, Group(m_pipeline->Draw()));
        m_resourcesChanged = false;
    }
    if (m_constantsChanged)
    {
        if (!m_constants.group) m_constants = m_frame->device.PushConstants(nullptr, 0);
        pass->SetBindGroup(2, m_constants.group, 1, &m_constants.offset);
        m_constantsChanged = false;
    }
    if (m_verticesChanged)
    {
        const auto& buffers = m_pipeline->State().vertexBuffers;
        for (uint32_t slot = 0; slot < buffers.size() && slot < m_vertices.size(); ++slot)
        {
            if (buffers[slot].attributes.empty()) continue;
            const Vertices& vertices = m_vertices[slot];
            const bool usable = vertices.buffer && vertices.buffer->Native() && vertices.offset < vertices.buffer->GetSize();
            pass->SetVertexBuffer(slot, usable ? vertices.buffer->Native() : m_frame->device.emptyBuffer,
                usable ? vertices.offset : 0);
        }
        m_verticesChanged = false;
    }
    if (indexed && m_indicesChanged)
    {
        if (!m_indices->Native() || m_indexOffset >= m_indices->GetSize()) return nullptr;
        pass->SetIndexBuffer(m_indices->Native(), wgpu::IndexFormat::Uint32, m_indexOffset);
        m_indicesChanged = false;
    }
    if (m_viewportChanged)
    {
        const float width = float(target.width), height = float(target.height);
        const Viewport view = m_hasViewport ? m_viewport : Viewport{ 0.f, 0.f, width, height, 0.f, 1.f };
        const float nearest = std::clamp(view.minDepth, 0.f, 1.f);
        pass->SetViewport(view.x, view.y, std::max(view.width, 0.f), std::max(view.height, 0.f), nearest,
            std::clamp(view.maxDepth, nearest, 1.f));
        // The scissor must lie inside the target.
        const ScissorRect all{ 0, 0, int32_t(target.width), int32_t(target.height) };
        const ScissorRect rect = m_hasScissor ? m_scissor : all;
        const int32_t left = std::clamp(rect.left, 0, all.right), top = std::clamp(rect.top, 0, all.bottom);
        pass->SetScissorRect(uint32_t(left), uint32_t(top), uint32_t(std::clamp(rect.right, left, all.right) - left),
            uint32_t(std::clamp(rect.bottom, top, all.bottom) - top));
        m_viewportChanged = false;
    }
    if (m_stencilChanged)
    {
        if (target.stencil) pass->SetStencilReference(m_stencilReference);
        m_stencilChanged = false;
    }
    return pass;
}

void WebGPUGraphicsContext::SetComputeConstants(const void* data, uint32_t bytes)
{
    m_computeConstants = m_frame->device.PushConstants(data, bytes);
}

void WebGPUGraphicsContext::SetComputeReadBuffer(const IGraphicsBuffer* buffer, uint32_t slot)
{
    if (slot < 3) m_computeBuffers[slot ? slot + 1 : 0] = static_cast<const WebGPUBuffer*>(buffer);
}

void WebGPUGraphicsContext::DispatchCompute(uint32_t x, uint32_t y, uint32_t z)
{
    if (!m_frame->encoder || !m_compute || !m_computeBuffers[1] || !x || !y || !z) return;
    const wgpu::ComputePipeline& pipeline = m_compute->Pipeline();
    if (!pipeline) return;
    WebGPUDevice& device = m_frame->device;
    const WebGPUGroupLayout& layout = m_compute->Resources();
    const auto bound = [&](const WebGPUBinding& binding)
    { return binding.binding < m_computeBuffers.size() ? m_computeBuffers[binding.binding] : nullptr; };
    m_key.assign(1, layout.identity);
    for (const WebGPUBinding& binding : layout.bindings) m_key.push_back(bound(binding) ? bound(binding)->Identity() : 0);
    wgpu::BindGroup group = device.FindGroup(m_key);
    if (!group)
    {
        std::vector<wgpu::BindGroupEntry> entries;
        for (const WebGPUBinding& binding : layout.bindings)
        {
            const WebGPUBuffer* buffer = bound(binding);
            wgpu::BindGroupEntry entry{};
            entry.binding = binding.binding;
            entry.buffer = buffer && buffer->Native() ? buffer->Native() : device.emptyBuffer;
            entry.size = entry.buffer.GetSize();
            entries.push_back(entry);
        }
        wgpu::BindGroupDescriptor description{};
        description.layout = layout.layout;
        description.entryCount = entries.size();
        description.entries = entries.data();
        group = device.device.CreateBindGroup(&description);
        device.KeepGroup(m_key, group);
    }
    if (!m_computeConstants.group) m_computeConstants = device.PushConstants(nullptr, 0);
    m_frame->EndPass();
    wgpu::ComputePassEncoder pass = m_frame->encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, group);
    pass.SetBindGroup(1, device.nothing);
    pass.SetBindGroup(2, m_computeConstants.group, 1, &m_computeConstants.offset);
    pass.DispatchWorkgroups(x, y, z);
    pass.End();
}

void WebGPUGraphicsContext::DrawInstanced(uint32_t vertices, uint32_t instances, uint32_t firstVertex, uint32_t firstInstance)
{
    if (!vertices || !instances) return;
    if (auto* pass = Prepare(false)) pass->Draw(vertices, instances, firstVertex, firstInstance);
}

void WebGPUGraphicsContext::DrawIndexedInstanced(uint32_t indices, uint32_t instances, uint32_t firstIndex,
    int32_t baseVertex, uint32_t firstInstance)
{
    if (!indices || !instances) return;
    if (auto* pass = Prepare(true)) pass->DrawIndexed(indices, instances, firstIndex, baseVertex, firstInstance);
}

bool WebGPUGraphicsContext::BeginDepthOnlyPass(const Engine::Graphics::IGraphicsTexture* texture, float clearDepth)
{
    const auto* native = static_cast<const WebGPUTexture*>(texture);
    if (!native || !native->IsDepth() || !m_frame->encoder) return false;
    WebGPUFrame::Views views;
    views.depth = native->View();
    views.width = native->Native().GetWidth();
    views.height = native->Native().GetHeight();
    views.clearDepth = std::max(clearDepth, 0.f);
    views.target = WebGPUTarget::DepthOnly;
    views.stencil = false;
    views.load = clearDepth < 0.f;   // keep the shadow map; parts of it are drawn again
    m_frame->PushTarget(views);
    return true;
}

void WebGPUGraphicsContext::EndDepthOnlyPass()
{
    const auto* target = m_frame->Target();
    if (target && target->target == WebGPUTarget::DepthOnly) m_frame->PopTarget();
}

// There is no clear of a part: a triangle at that depth, cut to the rectangle.
void WebGPUGraphicsContext::ClearDepthRectangle(const ScissorRect& rect, float depth)
{
    const auto* target = m_frame->Target();
    if (!target || target->target != WebGPUTarget::DepthOnly) return;
    const int32_t left = std::clamp(rect.left, 0, int32_t(target->width));
    const int32_t top = std::clamp(rect.top, 0, int32_t(target->height));
    const int32_t right = std::clamp(rect.right, left, int32_t(target->width));
    const int32_t bottom = std::clamp(rect.bottom, top, int32_t(target->height));
    if (left == right || top == bottom) return;
    WebGPUDevice& device = m_frame->device;
    if (!device.depthClear)
    {
        const wgpu::ShaderModule module = CreateWebGPUShaderModule(device,
            "@vertex fn main(@builtin(vertex_index) index : u32) -> @builtin(position) vec4<f32> {\n"
            "  return vec4<f32>(f32((index << 1u) & 2u) * 2.0 - 1.0, f32(index & 2u) * 2.0 - 1.0, 0.0, 1.0);\n}\n");
        wgpu::DepthStencilState state{};
        state.format = wgpu::TextureFormat::Depth32Float;
        state.depthWriteEnabled = wgpu::OptionalBool::True;
        state.depthCompare = wgpu::CompareFunction::Always;
        wgpu::PipelineLayoutDescriptor layout{};
        wgpu::RenderPipelineDescriptor description{};
        description.layout = device.device.CreatePipelineLayout(&layout);
        description.vertex.module = module;
        description.vertex.entryPoint = "main";
        description.depthStencil = &state;
        device.depthClear = device.device.CreateRenderPipeline(&description);
    }
    wgpu::RenderPassEncoder* pass = m_frame->Pass();
    if (!pass) return;
    const float value = std::clamp(depth, 0.f, 1.f);
    pass->SetPipeline(device.depthClear);
    pass->SetViewport(0.f, 0.f, float(target->width), float(target->height), value, value);
    pass->SetScissorRect(uint32_t(left), uint32_t(top), uint32_t(right - left), uint32_t(bottom - top));
    pass->Draw(3);
    m_pipelineChanged = m_viewportChanged = true;
}

void WebGPUGraphicsContext::CopyScene(const wgpu::Texture& image, wgpu::TextureAspect aspect, uint32_t texelBytes,
    uint32_t rowPitch, IGraphicsBuffer* destination, uint32_t width, uint32_t height)
{
    auto* native = static_cast<WebGPUBuffer*>(destination);
    if (!image || !native || !native->Native() || !m_frame->encoder) return;
    width = std::min(width, image.GetWidth());
    height = std::min(height, image.GetHeight());
    if (!width || !height || native->GetSize() < uint64_t(rowPitch) * height * texelBytes) return;
    m_frame->EndPass();
    wgpu::TexelCopyTextureInfo source{};
    source.texture = image;
    source.aspect = aspect;
    wgpu::TexelCopyBufferInfo target{};
    target.buffer = native->Native();
    target.layout.bytesPerRow = rowPitch * texelBytes;
    target.layout.rowsPerImage = height;
    const wgpu::Extent3D extent{ width, height, 1 };
    m_frame->encoder.CopyTextureToBuffer(&source, &target, &extent);
}

void WebGPUGraphicsContext::CopySceneDepth(IGraphicsBuffer* destination, uint32_t width, uint32_t height)
{
    // Depth24Plus cannot be copied out.
    if (m_frame->device.depthFormat == wgpu::TextureFormat::Depth32FloatStencil8 && m_frame->sceneDepth &&
        width == m_frame->sceneDepth.GetWidth() && height == m_frame->sceneDepth.GetHeight())
        CopyScene(m_frame->sceneDepth, wgpu::TextureAspect::DepthOnly, 4, Engine::Graphics::SceneDepthRowPitch(width),
            destination, width, height);
}

void WebGPUGraphicsContext::CopySceneColor(IGraphicsBuffer* destination, uint32_t width, uint32_t height)
{
    if (m_frame->sceneColor)
        CopyScene(m_frame->sceneColor, wgpu::TextureAspect::All, 8,
            Engine::Graphics::SceneColorRowPitch(std::min(width, m_frame->sceneColor.GetWidth())), destination, width, height);
}

bool WebGPUGraphicsContext::CopyBuffer(const IGraphicsBuffer* source, IGraphicsBuffer* destination, uint64_t bytes)
{
    return source && destination && destination->GetAccessMode() == IGraphicsBuffer::AccessMode::Readback &&
        CopyBufferRegion(source, 0, destination, 0, bytes ? bytes : source->GetSize());
}

bool WebGPUGraphicsContext::CopyBufferRegion(const IGraphicsBuffer* source, uint64_t sourceOffset,
    IGraphicsBuffer* destination, uint64_t destinationOffset, uint64_t bytes)
{
    const auto* from = static_cast<const WebGPUBuffer*>(source);
    auto* to = static_cast<WebGPUBuffer*>(destination);
    if (!m_frame->encoder || !from || !to || !from->Native() || !to->Native() || !bytes ||
        sourceOffset + bytes > from->GetSize() || destinationOffset + bytes > to->GetSize()) return false;
    m_frame->EndPass();
    m_frame->encoder.CopyBufferToBuffer(from->Native(), sourceOffset, to->Native(), destinationOffset,
        (bytes + 3) & ~uint64_t(3));
    to->Written();
    return true;
}
}
#endif
