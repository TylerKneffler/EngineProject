#include "pch.h"
#include "Core/Graphics/DepthConvention.h"
#include "Core/Renderers/DX12/D3D12View.h"
#include "Core/Renderers/DX12/DX12GraphicsContext.h"
#include "Core/Rendering/RenderingEffects.h"
#include <algorithm>
#include <cmath>

namespace Engine::Renderers
{
static constexpr DXGI_FORMAT VIEW_FORMAT = DXGI_FORMAT_R8G8B8A8_UNORM;

// ---------------------------------------------------------------------------
// Init
// ---------------------------------------------------------------------------
void D3D12View::Init(void* device,
                     uint32_t width, uint32_t height,
                     void* srvCpu,
                     void* srvGpu,
                     uint32_t srvSlotIndex)
{
    OutputDebugStringA("[D3D12View::Init] Entry\n");
    
    OutputDebugStringA("[D3D12View::Init] Casting handles\n");
    D3D12_CPU_DESCRIPTOR_HANDLE srvCpuHandle{};
    srvCpuHandle.ptr = reinterpret_cast<SIZE_T>(srvCpu);
    D3D12_GPU_DESCRIPTOR_HANDLE srvGpuHandle{};
    srvGpuHandle.ptr = reinterpret_cast<UINT64>(srvGpu);
    
    OutputDebugStringA("[D3D12View::Init] Storing handles\n");
    m_srvCpu       = srvCpuHandle;
    m_srvGpu       = srvGpuHandle;
    m_srvSlotIndex = srvSlotIndex;
    
    OutputDebugStringA("[D3D12View::Init] Calling CreateResources\n");
    CreateResources(device, width, height);
    OutputDebugStringA("[D3D12View::Init] Complete\n");
}

// ---------------------------------------------------------------------------
// Resize
// ---------------------------------------------------------------------------
void D3D12View::Resize(void* device, uint32_t width, uint32_t height)
{
    if (width == 0 || height == 0)              return;
    if (width == m_width && height == m_height) return;

    m_texture.Reset();
    m_depthBuffer.Reset();
    CreateResources(device, width, height);
}

// ---------------------------------------------------------------------------
// CreateResources
// ---------------------------------------------------------------------------
void D3D12View::CreateResources(void* device, uint32_t width, uint32_t height)
{
    OutputDebugStringA("[D3D12View::CreateResources] Entry\n");
    
    OutputDebugStringA("[D3D12View::CreateResources] Casting device\n");
    auto* d3dDevice = static_cast<ID3D12Device*>(device);
    
    OutputDebugStringA("[D3D12View::CreateResources] Setting dimensions\n");
    m_width  = width;
    m_height = height;
    m_aspect = static_cast<float>(width) / static_cast<float>(height);

    OutputDebugStringA("[D3D12View::CreateResources] Creating texture descriptor\n");
    D3D12_RESOURCE_DESC texDesc{};
    texDesc.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    texDesc.Width            = width;
    texDesc.Height           = height;
    texDesc.DepthOrArraySize = 1;
    texDesc.MipLevels        = 1;
    texDesc.Format           = VIEW_FORMAT;
    texDesc.SampleDesc       = { 1, 0 };
    texDesc.Layout           = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    texDesc.Flags            = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

    OutputDebugStringA("[D3D12View::CreateResources] Creating clear value\n");
    const float clearColor[4] = { 0.1f, 0.1f, 0.1f, 1.0f };
    D3D12_CLEAR_VALUE clearVal{};
    clearVal.Format = VIEW_FORMAT;
    memcpy(clearVal.Color, clearColor, sizeof(clearColor));

    OutputDebugStringA("[D3D12View::CreateResources] Creating heap properties\n");
    D3D12_HEAP_PROPERTIES heapProps{};
    heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;

    OutputDebugStringA("[D3D12View::CreateResources] Creating committed resource (texture)\n");
    ThrowIfFailed(d3dDevice->CreateCommittedResource(
        &heapProps, D3D12_HEAP_FLAG_NONE, &texDesc,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
        &clearVal, IID_PPV_ARGS(&m_texture)));
    OutputDebugStringA("[D3D12View::CreateResources] Texture created\n");

    if (!m_rtvHeap)
    {
        D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{};
        rtvDesc.NumDescriptors = 1;
        rtvDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        rtvDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        ThrowIfFailed(d3dDevice->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&m_rtvHeap)));
    }
    d3dDevice->CreateRenderTargetView(
        m_texture.Get(), nullptr,
        m_rtvHeap->GetCPUDescriptorHandleForHeapStart());

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format                  = VIEW_FORMAT;
    srvDesc.ViewDimension           = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Texture2D.MipLevels     = 1;
    d3dDevice->CreateShaderResourceView(m_texture.Get(), &srvDesc, m_srvCpu);

    CreateDepthAndPostProcess(d3dDevice, DesiredSamples(d3dDevice));
}

uint32_t D3D12View::DesiredSamples(ID3D12Device* device)
{
    return DX12PostProcess::SupportedSamples(device,
        Engine::Rendering::RenderingEffects::Get().Settings().antiAliasing.msaaSamples);
}

void D3D12View::CreateDepthAndPostProcess(ID3D12Device* d3dDevice, uint32_t samples)
{
    m_samples = samples;
    m_renderScale = m_desiredRenderScale;
    m_renderWidth = ScaledExtent(m_width);
    m_renderHeight = ScaledExtent(m_height);
    D3D12_HEAP_PROPERTIES heapProps{};
    heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC depthDesc{};
    depthDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    depthDesc.Width = m_renderWidth;
    depthDesc.Height = m_renderHeight;
    depthDesc.DepthOrArraySize = 1;
    depthDesc.MipLevels = 1;
    depthDesc.SampleDesc = { samples, 0 };
    depthDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    depthDesc.Format = DXGI_FORMAT_R32G8X24_TYPELESS;
    depthDesc.Flags  = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

    D3D12_CLEAR_VALUE depthClear{};
    depthClear.Format               = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
    depthClear.DepthStencil.Depth   = Engine::Graphics::Depth::ClearValue;
    depthClear.DepthStencil.Stencil = 0;

    ThrowIfFailed(d3dDevice->CreateCommittedResource(
        &heapProps, D3D12_HEAP_FLAG_NONE, &depthDesc,
        D3D12_RESOURCE_STATE_DEPTH_WRITE, &depthClear,
        IID_PPV_ARGS(&m_depthBuffer)));

    if (!m_dsvHeap)
    {
        D3D12_DESCRIPTOR_HEAP_DESC dsvDesc{};
        dsvDesc.NumDescriptors = 1;
        dsvDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        dsvDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        ThrowIfFailed(d3dDevice->CreateDescriptorHeap(&dsvDesc, IID_PPV_ARGS(&m_dsvHeap)));
    }
    D3D12_DEPTH_STENCIL_VIEW_DESC dsvViewDesc{};
    dsvViewDesc.Format        = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
    dsvViewDesc.ViewDimension = samples > 1u
        ? D3D12_DSV_DIMENSION_TEXTURE2DMS : D3D12_DSV_DIMENSION_TEXTURE2D;
    d3dDevice->CreateDepthStencilView(
        m_depthBuffer.Get(), &dsvViewDesc,
        m_dsvHeap->GetCPUDescriptorHandleForHeapStart());
    m_postProcess.Create(d3dDevice, m_width, m_height, samples, m_renderWidth, m_renderHeight);
}

// ---------------------------------------------------------------------------
// Render
// ---------------------------------------------------------------------------
void D3D12View::Render(void* cmdList,
                       void* mainRtv,
                       std::function<void(void*)> drawFn,
                       std::function<void(void*)> preDrawFn,
                       std::function<void(void*)> overlayFn)
{
    auto* d3dCmdList = static_cast<ID3D12GraphicsCommandList*>(cmdList);
    auto mainRtvHandle = *static_cast<D3D12_CPU_DESCRIPTOR_HANDLE*>(mainRtv);

    // Release targets retired by an MSAA change once frames in flight are done.
    for (auto& retired : m_retired) ++retired.age;
    m_retired.erase(std::remove_if(m_retired.begin(), m_retired.end(),
        [](const RetiredTargets& retired) { return retired.age > 4u; }), m_retired.end());
    {
        ComPtr<ID3D12Device> device;
        if (SUCCEEDED(d3dCmdList->GetDevice(IID_PPV_ARGS(&device))) && m_depthBuffer)
            if (const uint32_t samples = DesiredSamples(device.Get());
                samples != m_samples || m_desiredRenderScale != m_renderScale)
            {
                m_retired.push_back({ m_depthBuffer,
                    std::make_unique<DX12PostProcess>(std::move(m_postProcess)), 0u });
                m_postProcess = DX12PostProcess{};
                m_depthBuffer.Reset();
                CreateDepthAndPostProcess(device.Get(), samples);
            }
    }

    if (preDrawFn) preDrawFn(cmdList);
    
    D3D12_RESOURCE_BARRIER toRtv{};
    toRtv.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    toRtv.Transition.pResource   = m_texture.Get();
    toRtv.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    toRtv.Transition.StateAfter  = D3D12_RESOURCE_STATE_RENDER_TARGET;
    toRtv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    d3dCmdList->ResourceBarrier(1, &toRtv);

    D3D12_CPU_DESCRIPTOR_HANDLE sceneRtv = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    D3D12_CPU_DESCRIPTOR_HANDLE dsv      = m_dsvHeap->GetCPUDescriptorHandleForHeapStart();

    // The scene renders at the render size; the overlay at the view size.
    D3D12_VIEWPORT vp{ 0.f, 0.f,
        static_cast<float>(m_width), static_cast<float>(m_height), 0.f, 1.f };
    D3D12_RECT sr{ 0, 0,
        static_cast<LONG>(m_width), static_cast<LONG>(m_height) };
    const D3D12_VIEWPORT sceneViewport{ 0.f, 0.f,
        static_cast<float>(GetRenderWidth()), static_cast<float>(GetRenderHeight()), 0.f, 1.f };
    const D3D12_RECT sceneScissor{ 0, 0,
        static_cast<LONG>(GetRenderWidth()), static_cast<LONG>(GetRenderHeight()) };

    d3dCmdList->RSSetViewports(1, &sceneViewport);
    d3dCmdList->RSSetScissorRects(1, &sceneScissor);
    m_postProcess.BindScene(d3dCmdList, dsv, m_clearColor);
    d3dCmdList->ClearDepthStencilView(
        dsv, D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL,
        Engine::Graphics::Depth::ClearValue, 0, 0, nullptr);

    if (drawFn)
        drawFn(cmdList);

    m_postProcess.SetSceneDepth(m_depthBuffer.Get());
    m_postProcess.Compose(d3dCmdList, sceneRtv);
    // Screen-space UI on the composed view, as the game draws it.
    if (overlayFn)
    {
        d3dCmdList->OMSetRenderTargets(1, &sceneRtv, FALSE, nullptr);
        DX12PostProcess::ResetBoundSceneSamples(d3dCmdList);
        d3dCmdList->RSSetViewports(1, &vp);
        d3dCmdList->RSSetScissorRects(1, &sr);
        overlayFn(cmdList);
    }

    const bool copied = m_pixelsRequested;
    if (copied) RecordPixelCopy(d3dCmdList);

    D3D12_RESOURCE_BARRIER toSrv{};
    toSrv.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    toSrv.Transition.pResource   = m_texture.Get();
    toSrv.Transition.StateBefore = copied ? D3D12_RESOURCE_STATE_COPY_SOURCE : D3D12_RESOURCE_STATE_RENDER_TARGET;
    toSrv.Transition.StateAfter  = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    toSrv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    d3dCmdList->ResourceBarrier(1, &toSrv);

    d3dCmdList->OMSetRenderTargets(1, &mainRtvHandle, FALSE, nullptr);
}

void D3D12View::ShareSceneTargets(Engine::Graphics::IGraphicsContextFactory* factory, bool share)
{
    auto* native = dynamic_cast<D3D12GraphicsContextFactory*>(factory);
    if (!native) return;
    native->SetSceneDepth(share ? m_depthBuffer.Get() : nullptr);
    native->SetSceneColor(share ? m_postProcess.GetSceneCopySource() : nullptr, share ? m_postProcess.GetSceneCopyResolve() : nullptr);
}

void D3D12View::RecordPixelCopy(ID3D12GraphicsCommandList* commandList)
{
    m_pixelsRequested = false;
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource   = m_texture.Get();
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_SOURCE;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    commandList->ResourceBarrier(1, &barrier);

    ComPtr<ID3D12Device> device;
    if (FAILED(commandList->GetDevice(IID_PPV_ARGS(&device)))) return;
    const D3D12_RESOURCE_DESC source = m_texture->GetDesc();
    UINT64 size = 0;
    device->GetCopyableFootprints(&source, 0, 1, 0, &m_readbackLayout, nullptr, nullptr, &size);
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC buffer{};
    buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    buffer.Width = size;
    buffer.Height = 1;
    buffer.DepthOrArraySize = 1;
    buffer.MipLevels = 1;
    buffer.SampleDesc.Count = 1;
    buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    m_readback.Reset();
    if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&m_readback))))
        return;
    D3D12_TEXTURE_COPY_LOCATION from{}, to{};
    from.pResource = m_texture.Get();
    from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    to.pResource = m_readback.Get();
    to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    to.PlacedFootprint = m_readbackLayout;
    commandList->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    m_pixelsRecorded = true;
}

bool D3D12View::TakePixels(std::vector<uint8_t>& rgba, uint32_t& width, uint32_t& height)
{
    if (!m_pixelsRecorded || !m_readback) return false;
    m_pixelsRecorded = false;
    width = m_readbackLayout.Footprint.Width;
    height = m_readbackLayout.Footprint.Height;
    void* mapped = nullptr;
    if (FAILED(m_readback->Map(0, nullptr, &mapped))) return false;
    rgba.resize(size_t(width) * height * 4u);
    for (uint32_t y = 0; y < height; ++y)
        std::memcpy(rgba.data() + size_t(y) * width * 4u,
            static_cast<const uint8_t*>(mapped) + size_t(y) * m_readbackLayout.Footprint.RowPitch,
            size_t(width) * 4u);
    const D3D12_RANGE written{ 0, 0 };
    m_readback->Unmap(0, &written);
    m_readback.Reset();
    return true;
}
}
