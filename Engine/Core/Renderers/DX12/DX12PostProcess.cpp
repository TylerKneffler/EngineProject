#include "pch.h"
#include "Core/Renderers/DX12/DX12PostProcess.h"
#include "Core/Graphics/PostProcess.h"
#include "Core/Graphics/IGraphicsTexture.h"
#include <d3dcompiler.h>
#include <stdexcept>

namespace Engine::Renderers
{
namespace
{
constexpr DXGI_FORMAT HdrFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
// Exposure results: full float, per-frame adaptation steps are far below
// half precision.
constexpr DXGI_FORMAT ExposureFormat = DXGI_FORMAT_R32G32B32A32_FLOAT;
constexpr uint32_t ConstantCount = sizeof(Engine::Graphics::PostProcessConstants) / 4u;
constexpr uint32_t TableSize = 5;

// RTV heap: exposure map, histogram, exposure 0, exposure 1 after the bloom
// levels.
constexpr uint32_t ExposureRtv(uint32_t index)
{
    return 1u + Engine::Graphics::MaxBloomLevels + index;
}
// TAA history targets follow the exposure targets.
constexpr uint32_t HistoryRtv(uint32_t index) { return ExposureRtv(4) + index; }
// Output-size scene colour, written by the upscale pass when the scene
// renders at a smaller size (RTV 0 is then the render-size target).
constexpr uint32_t UpscaleRtv = HistoryRtv(2);
// Auto focus targets (1x1, ExposureFormat).
constexpr uint32_t FocusRtv(uint32_t index) { return UpscaleRtv + 1u + index; }
// Half-resolution depth of field targets, lens flare.
constexpr uint32_t DofRtv(uint32_t index) { return FocusRtv(2) + index; }
constexpr uint32_t FlareRtv = DofRtv(4);
constexpr uint32_t RtvCount = FlareRtv + 1u;
// SRV heap: five-entry tables after the scene, bloom levels and four nulls
// (entries not listed are null).
enum ExposureTableIndex : uint32_t
{
    LuminanceMapTable,  // (map, null, null): histogram input
    AdaptTable0,        // (histogram, exposure 1, null): writes exposure 0
    AdaptTable1,        // (histogram, exposure 0, null): writes exposure 1
    TemporalTable0,     // (scene target, history 0, depth): writes history 1
    TemporalTable1,     // (scene target, history 1, depth): writes history 0
    UpscaleTable,       // (scene target, null, null): writes the scene colour
    DepthOfFieldTable0, // (scene, focus 0, depth): writes the history TAA is done with
    DepthOfFieldTable1, // (scene, focus 1, depth); table 0 also serves motion blur
    FocusTable0,        // (scene, focus 1, depth): writes focus 0
    FocusTable1,        // (scene, focus 0, depth): writes focus 1
    DofTileTable,       // (prefiltered)
    DofDilateTable,     // (tiles)
    DofGatherTable,     // (prefiltered, dilated tiles)
    DofCompositeTable0, // (scene, gather, depth, prefiltered, focus 0)
    DofCompositeTable1, // (scene, gather, depth, prefiltered, focus 1)
    FlareTable0,        // (bloom source level, null, exposure 0)
    FlareTable1,        // (bloom source level, null, exposure 1)
    // (scene, bloom 0, exposure e, lens dirt slot s, lens flare), one per
    // exposure target and lens dirt slot (ComposeTable).
    ComposeTables,
    ExposureTableCount = ComposeTables + 8
};
constexpr uint32_t ComposeTable(uint32_t exposure, uint32_t dirt) { return ComposeTables + exposure * 4u + dirt; }
constexpr uint32_t ExposureTable(uint32_t index)
{
    return 5u + Engine::Graphics::MaxBloomLevels + index * TableSize;
}
constexpr uint32_t SrvCount = ExposureTable(ExposureTableCount);

Microsoft::WRL::ComPtr<ID3DBlob> Compile(const std::string& source,
    const char* entry, const char* target)
{
    Microsoft::WRL::ComPtr<ID3DBlob> blob, errors;
    const HRESULT result = D3DCompile(source.data(), source.size(),
        "PostProcess.hlsl", nullptr, nullptr, entry, target,
        D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &blob, &errors);
    if (FAILED(result))
        throw std::runtime_error(std::string("Post-process shader ") + entry + ": " +
            (errors ? static_cast<const char*>(errors->GetBufferPointer()) : "compile failed"));
    return blob;
}

D3D12_RESOURCE_BARRIER Transition(ID3D12Resource* resource, UINT subresource,
    D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
{
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = subresource;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    return barrier;
}
}

D3D12_GPU_DESCRIPTOR_HANDLE DX12PostProcess::SrvTable(uint32_t index) const
{
    auto handle = m_srvHeap->GetGPUDescriptorHandleForHeapStart();
    handle.ptr += static_cast<UINT64>(index) * m_srvStride;
    return handle;
}

D3D12_CPU_DESCRIPTOR_HANDLE DX12PostProcess::Rtv(uint32_t index) const
{
    auto handle = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += static_cast<SIZE_T>(index) * m_rtvStride;
    return handle;
}

namespace
{
std::mutex g_boundSamplesMutex;
std::unordered_map<const ID3D12GraphicsCommandList*, uint32_t> g_boundSamples;
}

void DX12PostProcess::SetBoundSceneSamples(const ID3D12GraphicsCommandList* list, uint32_t samples)
{
    std::lock_guard lock(g_boundSamplesMutex);
    if (samples <= 1u) g_boundSamples.erase(list);
    else g_boundSamples[list] = samples;
}

uint32_t DX12PostProcess::BoundSceneSamples(const ID3D12GraphicsCommandList* list)
{
    std::lock_guard lock(g_boundSamplesMutex);
    const auto found = g_boundSamples.find(list);
    return found == g_boundSamples.end() ? 1u : found->second;
}

uint32_t DX12PostProcess::SupportedSamples(ID3D12Device* device, uint32_t samples)
{
    for (samples = samples >= 8u ? 8u : samples >= 4u ? 4u : samples >= 2u ? 2u : 1u;
         device && samples > 1u; samples /= 2u)
    {
        bool supported = true;
        for (const DXGI_FORMAT format : { HdrFormat, DXGI_FORMAT_D32_FLOAT_S8X24_UINT })
        {
            D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS levels{};
            levels.Format = format;
            levels.SampleCount = samples;
            supported = supported && SUCCEEDED(device->CheckFeatureSupport(
                D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &levels, sizeof(levels))) &&
                levels.NumQualityLevels > 0u;
        }
        if (supported) break;
    }
    return std::max(1u, samples);
}

D3D12_CPU_DESCRIPTOR_HANDLE DX12PostProcess::SrvSlot(uint32_t index) const
{
    auto handle = m_srvHeap->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += static_cast<SIZE_T>(index) * m_srvStride;
    return handle;
}

void DX12PostProcess::SetSceneDepth(ID3D12Resource* depth)
{
    m_sceneDepth = depth;
}

void DX12PostProcess::PrepareTemporalResources()
{
    if (!m_device) return;
    if (!m_history[0])
    {
        D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC texture{}; texture.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        texture.Width = m_width; texture.Height = m_height; texture.DepthOrArraySize = 1;
        texture.MipLevels = 1; texture.Format = HdrFormat; texture.SampleDesc.Count = 1;
        texture.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE clear{}; clear.Format = HdrFormat;
        for (uint32_t index = 0; index < 2; ++index)
        {
            ThrowIfFailed(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE,
                &texture, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear,
                IID_PPV_ARGS(&m_history[index])));
            m_device->CreateRenderTargetView(m_history[index].Get(), nullptr, Rtv(HistoryRtv(index)));
        }
        // Half-resolution depth of field targets, and the tables reading them.
        for (uint32_t index = 0; index < DofTargetCount; ++index)
        {
            const bool tiles = index == DofTile || index == DofDilated;
            texture.Width = tiles ? Engine::Graphics::DofTileExtent(m_width) : Engine::Graphics::DofHalfExtent(m_width);
            texture.Height = tiles ? Engine::Graphics::DofTileExtent(m_height) : Engine::Graphics::DofHalfExtent(m_height);
            ThrowIfFailed(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE,
                &texture, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear,
                IID_PPV_ARGS(&m_dofImages[index])));
            m_device->CreateRenderTargetView(m_dofImages[index].Get(), nullptr, Rtv(DofRtv(index)));
        }
        const auto describe = [&](uint32_t table, uint32_t entry, DofTarget target)
        {
            m_device->CreateShaderResourceView(m_dofImages[target].Get(), nullptr,
                SrvSlot(ExposureTable(table) + entry));
        };
        describe(DofTileTable, 0, DofPrefilter);
        describe(DofDilateTable, 0, DofTile);
        describe(DofGatherTable, 0, DofPrefilter);
        describe(DofGatherTable, 1, DofDilated);
        for (const uint32_t table : { DofCompositeTable0, DofCompositeTable1 })
        {
            describe(table, 1, DofGather);
            describe(table, 3, DofPrefilter);
        }
        m_historyValid = false;
        m_describedDepth = nullptr;
    }
    if (m_describedDepth == m_sceneDepth && m_describedDepth) return;
    for (uint32_t table = 0; table < 2; ++table)
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC view{};
        view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        view.Texture2D.MipLevels = 1;
        view.Format = HdrFormat;
        const uint32_t base = ExposureTable(table ? TemporalTable1 : TemporalTable0);
        m_device->CreateShaderResourceView(m_history[table].Get(), &view, SrvSlot(base + 1));
        view.Format = DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
        m_device->CreateShaderResourceView(m_sceneDepth, &view, SrvSlot(base + 2));
        for (const uint32_t depthTable : { DepthOfFieldTable0 + table, FocusTable0 + table,
            DofCompositeTable0 + table })
            m_device->CreateShaderResourceView(m_sceneDepth, &view,
                SrvSlot(ExposureTable(depthTable) + 2));
    }
    m_describedDepth = m_sceneDepth;
}

void DX12PostProcess::RenderSceneToHistory(ID3D12GraphicsCommandList* list,
    ID3D12PipelineState* pipeline, uint32_t table, uint32_t target,
    const Engine::Graphics::PostProcessConstants& constants)
{
    auto toTarget = Transition(m_history[target].Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    list->ResourceBarrier(1, &toTarget);
    const auto rtv = Rtv(HistoryRtv(target));
    list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    const D3D12_VIEWPORT viewport{ 0.f, 0.f, static_cast<float>(m_width),
        static_cast<float>(m_height), 0.f, 1.f };
    const D3D12_RECT scissor{ 0, 0, static_cast<LONG>(m_width), static_cast<LONG>(m_height) };
    list->RSSetViewports(1, &viewport);
    list->RSSetScissorRects(1, &scissor);
    list->SetPipelineState(pipeline);
    list->SetGraphicsRoot32BitConstants(0, ConstantCount, &constants, 0);
    list->SetGraphicsRootDescriptorTable(1, SrvTable(table));
    list->DrawInstanced(3, 1, 0, 0);
    D3D12_RESOURCE_BARRIER toCopy[2] = {
        Transition(m_history[target].Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE),
        Transition(m_sceneColor.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST) };
    list->ResourceBarrier(2, toCopy);
    list->CopyResource(m_sceneColor.Get(), m_history[target].Get());
    D3D12_RESOURCE_BARRIER after[2] = {
        Transition(m_history[target].Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
        Transition(m_sceneColor.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE) };
    list->ResourceBarrier(2, after);
}

void DX12PostProcess::RenderTemporal(ID3D12GraphicsCommandList* list,
    const Engine::Graphics::PostProcessSettings& settings)
{
    PrepareTemporalResources();
    const uint32_t target = 1u - m_historyIndex;
    RenderSceneToHistory(list, m_temporalPipeline.Get(),
        ExposureTable(m_historyIndex ? TemporalTable1 : TemporalTable0), target,
        Engine::Graphics::MakeTemporalConstants(settings, m_historyValid));
    m_historyIndex = target;
    m_historyValid = true;
}

uint32_t DX12PostProcess::RenderDofFocus(ID3D12GraphicsCommandList* list,
    const Engine::Graphics::PostProcessSettings& settings)
{
    const uint32_t target = 1u - m_focusIndex;
    auto barrier = Transition(m_focus[target].Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    list->ResourceBarrier(1, &barrier);
    const auto rtv = Rtv(FocusRtv(target));
    list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    const D3D12_VIEWPORT viewport{ 0.f, 0.f, 1.f, 1.f, 0.f, 1.f };
    const D3D12_RECT scissor{ 0, 0, 1, 1 };
    list->RSSetViewports(1, &viewport);
    list->RSSetScissorRects(1, &scissor);
    list->SetPipelineState(m_dofFocusPipeline.Get());
    const auto values = Engine::Graphics::MakeDofFocusConstants(settings, m_focusValid);
    list->SetGraphicsRoot32BitConstants(0, ConstantCount, &values, 0);
    list->SetGraphicsRootDescriptorTable(1, SrvTable(ExposureTable(target ? FocusTable1 : FocusTable0)));
    list->DrawInstanced(3, 1, 0, 0);
    barrier = Transition(m_focus[target].Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
        D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    list->ResourceBarrier(1, &barrier);
    m_focusIndex = target;
    m_focusValid = true;
    return ExposureTable(target ? DepthOfFieldTable1 : DepthOfFieldTable0);
}

void DX12PostProcess::RenderDepthOfField(ID3D12GraphicsCommandList* list,
    const Engine::Graphics::PostProcessSettings& settings)
{
    PrepareTemporalResources();
    uint32_t table = ExposureTable(DepthOfFieldTable0);
    if (Engine::Graphics::DepthOfFieldAutoFocus(settings) && m_dofFocusPipeline && m_focus[0])
        table = RenderDofFocus(list, settings);
    else
        m_focusValid = false;
    if (settings.dofHalfResolution)
    {
        RenderHalfDepthOfField(list, settings, m_focusIndex);
        return;
    }
    // The history TAA reads next frame is m_historyIndex; the other is free.
    RenderSceneToHistory(list, m_depthOfFieldPipeline.Get(), table, 1u - m_historyIndex,
        Engine::Graphics::MakeDepthOfFieldConstants(settings));
}

void DX12PostProcess::DrawPass(ID3D12GraphicsCommandList* list, ID3D12PipelineState* pipeline,
    ID3D12Resource* target, uint32_t rtv, uint32_t width, uint32_t height, uint32_t table,
    const Engine::Graphics::PostProcessConstants& constants)
{
    auto barrier = Transition(target, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    list->ResourceBarrier(1, &barrier);
    const auto handle = Rtv(rtv);
    list->OMSetRenderTargets(1, &handle, FALSE, nullptr);
    const D3D12_VIEWPORT viewport{ 0.f, 0.f, static_cast<float>(width), static_cast<float>(height), 0.f, 1.f };
    const D3D12_RECT scissor{ 0, 0, static_cast<LONG>(width), static_cast<LONG>(height) };
    list->RSSetViewports(1, &viewport);
    list->RSSetScissorRects(1, &scissor);
    list->SetPipelineState(pipeline);
    list->SetGraphicsRoot32BitConstants(0, ConstantCount, &constants, 0);
    list->SetGraphicsRootDescriptorTable(1, SrvTable(table));
    list->DrawInstanced(3, 1, 0, 0);
    barrier = Transition(target, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
        D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    list->ResourceBarrier(1, &barrier);
}

void DX12PostProcess::RenderHalfDepthOfField(ID3D12GraphicsCommandList* list,
    const Engine::Graphics::PostProcessSettings& settings, uint32_t focus)
{
    using namespace Engine::Graphics;
    const uint32_t width = DofHalfExtent(m_width), height = DofHalfExtent(m_height);
    const uint32_t tilesX = DofTileExtent(m_width), tilesY = DofTileExtent(m_height);
    const PostProcessConstants constants = MakeDepthOfFieldConstants(settings);
    const auto pass = [&](DofTarget target, uint32_t targetWidth, uint32_t targetHeight, uint32_t table,
        const PostProcessConstants& values)
    {
        DrawPass(list, m_dofPipelines[target].Get(), m_dofImages[target].Get(), DofRtv(target),
            targetWidth, targetHeight, ExposureTable(table), values);
    };
    pass(DofPrefilter, width, height, focus ? DepthOfFieldTable1 : DepthOfFieldTable0, constants);
    pass(DofTile, tilesX, tilesY, DofTileTable, constants);
    pass(DofDilated, tilesX, tilesY, DofDilateTable, MakeDofDilateConstants(settings, m_height));
    pass(DofGather, width, height, DofGatherTable, constants);
    RenderSceneToHistory(list, m_dofCompositePipeline.Get(),
        ExposureTable(focus ? DofCompositeTable1 : DofCompositeTable0), 1u - m_historyIndex, constants);
}

void DX12PostProcess::UpdateLensDirt(const Engine::Graphics::PostProcessSettings& settings)
{
    // Off or still loading: compose ignores the texture (MakeComposeConstants).
    if (!settings.lensDirtTexture || settings.lensDirtTexture == m_lensDirt[m_lensDirtSlot]) return;
    m_lensDirtSlot = (m_lensDirtSlot + 1u) % LensDirtSlots;
    m_lensDirt[m_lensDirtSlot] = settings.lensDirtTexture;
    DescribeLensDirt(m_lensDirtSlot);
}

void DX12PostProcess::DescribeLensDirt(uint32_t slot)
{
    if (!m_lensDirt[slot]) return;
    auto* resource = static_cast<ID3D12Resource*>(m_lensDirt[slot]->GetNativeHandle());
    const D3D12_RESOURCE_DESC desc = resource->GetDesc();
    D3D12_SHADER_RESOURCE_VIEW_DESC view{};
    // Uncompressed 8-bit textures are stored typeless (DX12GraphicsTexture.cpp).
    view.Format = desc.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS ? DXGI_FORMAT_R8G8B8A8_UNORM : desc.Format;
    view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    view.Texture2D.MipLevels = desc.MipLevels;
    for (uint32_t exposure = 0; exposure < 2; ++exposure)
        m_device->CreateShaderResourceView(resource, &view,
            SrvSlot(ExposureTable(ComposeTable(exposure, slot)) + 3));
}

void DX12PostProcess::RenderMotionBlur(ID3D12GraphicsCommandList* list,
    const Engine::Graphics::PostProcessSettings& settings)
{
    PrepareTemporalResources();
    RenderSceneToHistory(list, m_motionBlurPipeline.Get(), ExposureTable(DepthOfFieldTable0),
        1u - m_historyIndex, Engine::Graphics::MakeMotionBlurConstants(settings, m_height));
}

void DX12PostProcess::RenderUpscale(ID3D12GraphicsCommandList* list)
{
    auto barrier = Transition(m_sceneColor.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    list->ResourceBarrier(1, &barrier);
    const auto rtv = Rtv(UpscaleRtv);
    list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    const D3D12_VIEWPORT viewport{ 0.f, 0.f, static_cast<float>(m_width),
        static_cast<float>(m_height), 0.f, 1.f };
    const D3D12_RECT scissor{ 0, 0, static_cast<LONG>(m_width), static_cast<LONG>(m_height) };
    list->RSSetViewports(1, &viewport);
    list->RSSetScissorRects(1, &scissor);
    list->SetPipelineState(m_upscalePipeline.Get());
    const Engine::Graphics::PostProcessConstants values{};
    list->SetGraphicsRoot32BitConstants(0, ConstantCount, &values, 0);
    list->SetGraphicsRootDescriptorTable(1, SrvTable(ExposureTable(UpscaleTable)));
    list->DrawInstanced(3, 1, 0, 0);
    barrier = Transition(m_sceneColor.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
        D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    list->ResourceBarrier(1, &barrier);
}

void DX12PostProcess::Create(ID3D12Device* device, uint32_t width, uint32_t height, uint32_t samples,
    uint32_t renderWidth, uint32_t renderHeight)
{
    using Engine::Graphics::MaxBloomLevels;
    m_device = device;
    for (auto& history : m_history) history.Reset();
    m_historyValid = false;
    m_describedDepth = nullptr;
    m_sceneColor.Reset();
    m_sceneColorMultisampled.Reset();
    m_sceneColorRender.Reset();
    m_samples = SupportedSamples(device, samples);
    m_bloom.Reset();
    m_flare.Reset();
    for (auto& image : m_dofImages) image.Reset();
    m_width = width; m_height = height;
    const bool renderSizeGiven = renderWidth > 0u && renderHeight > 0u;
    m_renderWidth = renderSizeGiven ? std::min(renderWidth, width) : width;
    m_renderHeight = renderSizeGiven ? std::min(renderHeight, height) : height;
    const bool upscaling = m_renderWidth != width || m_renderHeight != height;
    D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC texture{}; texture.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    texture.Width = width; texture.Height = height; texture.DepthOrArraySize = 1;
    texture.MipLevels = 1; texture.Format = HdrFormat;
    texture.SampleDesc.Count = 1; texture.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_CLEAR_VALUE clear{}; clear.Format = texture.Format; clear.Color[3] = 1.f;
    ThrowIfFailed(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE,
        &texture, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear,
        IID_PPV_ARGS(&m_sceneColor)));
    D3D12_RESOURCE_DESC renderTexture = texture;
    renderTexture.Width = m_renderWidth; renderTexture.Height = m_renderHeight;
    if (upscaling)
        ThrowIfFailed(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE,
            &renderTexture, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear,
            IID_PPV_ARGS(&m_sceneColorRender)));
    if (m_samples > 1u)
    {
        D3D12_RESOURCE_DESC multisampled = renderTexture;
        multisampled.SampleDesc.Count = m_samples;
        multisampled.SampleDesc.Quality = 0;
        ThrowIfFailed(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE,
            &multisampled, D3D12_RESOURCE_STATE_RESOLVE_SOURCE, &clear,
            IID_PPV_ARGS(&m_sceneColorMultisampled)));
    }

    m_bloomLevels = Engine::Graphics::BloomLevelCount(width, height);
    D3D12_RESOURCE_DESC bloom = texture;
    bloom.Width = Engine::Graphics::BloomLevelExtent(width, 0);
    bloom.Height = Engine::Graphics::BloomLevelExtent(height, 0);
    bloom.MipLevels = static_cast<UINT16>(m_bloomLevels);
    D3D12_CLEAR_VALUE bloomClear{}; bloomClear.Format = HdrFormat;
    ThrowIfFailed(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE,
        &bloom, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &bloomClear,
        IID_PPV_ARGS(&m_bloom)));
    bloom.Width = Engine::Graphics::LensFlareExtent(width);
    bloom.Height = Engine::Graphics::LensFlareExtent(height);
    bloom.MipLevels = 1;
    ThrowIfFailed(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE,
        &bloom, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &bloomClear,
        IID_PPV_ARGS(&m_flare)));

    if (!m_rtvHeap)
    {
        D3D12_DESCRIPTOR_HEAP_DESC rtv{}; rtv.NumDescriptors = RtvCount;
        rtv.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        ThrowIfFailed(device->CreateDescriptorHeap(&rtv, IID_PPV_ARGS(&m_rtvHeap)));
        D3D12_DESCRIPTOR_HEAP_DESC srv{}; srv.NumDescriptors = SrvCount;
        srv.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        srv.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        ThrowIfFailed(device->CreateDescriptorHeap(&srv, IID_PPV_ARGS(&m_srvHeap)));
        m_rtvStride = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        m_srvStride = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    }
    const auto srvSlot = [&](uint32_t index)
    {
        auto handle = m_srvHeap->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += static_cast<SIZE_T>(index) * m_srvStride;
        return handle;
    };
    device->CreateRenderTargetView(m_samples > 1u ? m_sceneColorMultisampled.Get()
        : SceneTarget(), nullptr, Rtv(0));
    if (upscaling)
        device->CreateRenderTargetView(m_sceneColor.Get(), nullptr, Rtv(UpscaleRtv));
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{}; srv.Format = HdrFormat;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2D.MipLevels = 1;
    device->CreateShaderResourceView(m_sceneColor.Get(), &srv, srvSlot(0));
    for (uint32_t level = 0; level < MaxBloomLevels + TableSize - 1u; ++level)
    {
        // Unused trailing entries hold null views so every five-entry
        // table stays valid.
        const bool exists = level < m_bloomLevels;
        srv.Texture2D.MostDetailedMip = exists ? level : 0;
        device->CreateShaderResourceView(exists ? m_bloom.Get() : nullptr, &srv,
            srvSlot(1 + level));
        if (exists && level < MaxBloomLevels)
        {
            D3D12_RENDER_TARGET_VIEW_DESC rtv{}; rtv.Format = HdrFormat;
            rtv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D; rtv.Texture2D.MipSlice = level;
            device->CreateRenderTargetView(m_bloom.Get(), &rtv, Rtv(1 + level));
        }
    }

    // Auto exposure targets do not depend on the frame size.
    if (!m_exposureMap)
    {
        using namespace Engine::Graphics;
        const auto create = [&](uint32_t width, uint32_t height, DXGI_FORMAT format,
            Microsoft::WRL::ComPtr<ID3D12Resource>& resource)
        {
            D3D12_RESOURCE_DESC desc = texture;
            desc.Width = width; desc.Height = height; desc.MipLevels = 1; desc.Format = format;
            D3D12_CLEAR_VALUE value{}; value.Format = format;
            ThrowIfFailed(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE,
                &desc, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &value,
                IID_PPV_ARGS(&resource)));
        };
        create(ExposureMapWidth, ExposureMapHeight, HdrFormat, m_exposureMap);
        create(ExposureBins, 1, HdrFormat, m_exposureHistogram);
        create(1, 1, ExposureFormat, m_exposure[0]);
        create(1, 1, ExposureFormat, m_exposure[1]);
        create(1, 1, ExposureFormat, m_focus[0]);
        create(1, 1, ExposureFormat, m_focus[1]);
        m_exposureState.Reset();
        m_focusValid = false;
    }
    {
        ID3D12Resource* rtvTargets[4] = { m_exposureMap.Get(), m_exposureHistogram.Get(),
            m_exposure[0].Get(), m_exposure[1].Get() };
        for (uint32_t index = 0; index < 4; ++index)
            device->CreateRenderTargetView(rtvTargets[index], nullptr, Rtv(ExposureRtv(index)));
        for (uint32_t index = 0; index < 2; ++index)
            device->CreateRenderTargetView(m_focus[index].Get(), nullptr, Rtv(FocusRtv(index)));
        device->CreateRenderTargetView(m_flare.Get(), nullptr, Rtv(FlareRtv));
        // Table entries: resource and format, nullptr for a null view.
        struct Entry { ID3D12Resource* resource = nullptr; DXGI_FORMAT format = HdrFormat; uint32_t mip = 0; };
        const Entry none{};
        const Entry scene{ m_sceneColor.Get(), HdrFormat };
        const Entry sceneTarget{ SceneTarget(), HdrFormat };
        const Entry bloom0{ m_bloomLevels ? m_bloom.Get() : nullptr, HdrFormat };
        const Entry map{ m_exposureMap.Get(), HdrFormat };
        const Entry histogram{ m_exposureHistogram.Get(), HdrFormat };
        const Entry exposure0{ m_exposure[0].Get(), ExposureFormat };
        const Entry exposure1{ m_exposure[1].Get(), ExposureFormat };
        const Entry focus0{ m_focus[0].Get(), ExposureFormat };
        const Entry focus1{ m_focus[1].Get(), ExposureFormat };
        const Entry flare{ m_flare.Get(), HdrFormat };
        const Entry flareGhosts{ m_bloom.Get(), HdrFormat,
            Engine::Graphics::LensFlareLevel(height, m_bloomLevels, Engine::Graphics::LensFlareGhostRows) };
        const Entry flareHalo{ m_bloom.Get(), HdrFormat,
            Engine::Graphics::LensFlareLevel(height, m_bloomLevels, Engine::Graphics::LensFlareHaloRows) };
        const Entry tables[ExposureTableCount][TableSize] = {
            { map, none, none },
            { histogram, exposure1, none },
            { histogram, exposure0, none },
            // History and depth views are written by PrepareTemporalResources.
            { sceneTarget, none, none },
            { sceneTarget, none, none },
            { sceneTarget, none, none },
            // Their depth views are written by PrepareTemporalResources too.
            { scene, focus0, none },
            { scene, focus1, none },
            { scene, focus1, none },
            { scene, focus0, none },
            // PrepareTemporalResources writes the half-resolution targets.
            {}, {}, {},
            { scene, none, none, none, focus0 },
            { scene, none, none, none, focus1 },
            { flareGhosts, flareHalo, exposure0 },
            { flareGhosts, flareHalo, exposure1 },
            { scene, bloom0, exposure0, none, flare }, { scene, bloom0, exposure0, none, flare },
            { scene, bloom0, exposure0, none, flare }, { scene, bloom0, exposure0, none, flare },
            { scene, bloom0, exposure1, none, flare }, { scene, bloom0, exposure1, none, flare },
            { scene, bloom0, exposure1, none, flare }, { scene, bloom0, exposure1, none, flare } };
        for (uint32_t table = 0; table < ExposureTableCount; ++table)
            for (uint32_t entry = 0; entry < TableSize; ++entry)
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC view = srv;
                view.Format = tables[table][entry].format;
                view.Texture2D.MostDetailedMip = tables[table][entry].mip;
                device->CreateShaderResourceView(tables[table][entry].resource, &view,
                    srvSlot(ExposureTable(table) + entry));
            }
        for (uint32_t slot = 0; slot < LensDirtSlots; ++slot)
            DescribeLensDirt(slot);
    }

    if (!m_rootSignature)
    {
        D3D12_DESCRIPTOR_RANGE range{}; range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        range.NumDescriptors = TableSize; range.BaseShaderRegister = 0;
        D3D12_ROOT_PARAMETER parameters[2]{};
        parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[0].Constants.ShaderRegister = 0;
        parameters[0].Constants.Num32BitValues = ConstantCount;
        parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[1].DescriptorTable.NumDescriptorRanges = 1;
        parameters[1].DescriptorTable.pDescriptorRanges = &range;
        parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC sampler{}; sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.ShaderRegister = 0; sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        sampler.MaxLOD = D3D12_FLOAT32_MAX;
        D3D12_ROOT_SIGNATURE_DESC root{}; root.NumParameters = 2; root.pParameters = parameters;
        root.NumStaticSamplers = 1; root.pStaticSamplers = &sampler;
        root.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
        Microsoft::WRL::ComPtr<ID3DBlob> signature, error;
        ThrowIfFailed(D3D12SerializeRootSignature(&root, D3D_ROOT_SIGNATURE_VERSION_1, &signature, &error));
        ThrowIfFailed(device->CreateRootSignature(0, signature->GetBufferPointer(), signature->GetBufferSize(), IID_PPV_ARGS(&m_rootSignature)));
        const std::string source = Engine::Graphics::LoadPostProcessShaderSource();
        const auto vs = Compile(source, "VSMain", "vs_5_0");
        const auto ps = Compile(source, "PSMain", "ps_5_0");
        const auto down = Compile(source, "BloomDownsamplePS", "ps_5_0");
        const auto up = Compile(source, "BloomUpsamplePS", "ps_5_0");
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{}; pso.pRootSignature = m_rootSignature.Get();
        pso.VS = { vs->GetBufferPointer(), vs->GetBufferSize() }; pso.PS = { ps->GetBufferPointer(), ps->GetBufferSize() };
        pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        pso.SampleMask = UINT_MAX; pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE; pso.RasterizerState.DepthClipEnable = TRUE;
        pso.DepthStencilState.DepthEnable = FALSE; pso.DepthStencilState.StencilEnable = FALSE;
        pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pso.NumRenderTargets = 1; pso.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM; pso.SampleDesc.Count = 1;
        ThrowIfFailed(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_pipeline)));
        pso.RTVFormats[0] = HdrFormat;
        pso.PS = { down->GetBufferPointer(), down->GetBufferSize() };
        ThrowIfFailed(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_bloomDownsamplePipeline)));
        auto& blend = pso.BlendState.RenderTarget[0];
        blend.BlendEnable = TRUE;
        blend.SrcBlend = blend.DestBlend = D3D12_BLEND_ONE; blend.BlendOp = D3D12_BLEND_OP_ADD;
        blend.SrcBlendAlpha = blend.DestBlendAlpha = D3D12_BLEND_ONE; blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        pso.PS = { up->GetBufferPointer(), up->GetBufferSize() };
        ThrowIfFailed(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_bloomUpsamplePipeline)));
        blend.BlendEnable = FALSE;
        const auto luminance = Compile(source, "ExposureLuminancePS", "ps_5_0");
        const auto histogram = Compile(source, "ExposureHistogramPS", "ps_5_0");
        const auto adapt = Compile(source, "ExposureAdaptPS", "ps_5_0");
        pso.PS = { luminance->GetBufferPointer(), luminance->GetBufferSize() };
        ThrowIfFailed(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_exposureLuminancePipeline)));
        pso.PS = { histogram->GetBufferPointer(), histogram->GetBufferSize() };
        ThrowIfFailed(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_exposureHistogramPipeline)));
        pso.RTVFormats[0] = ExposureFormat;
        pso.PS = { adapt->GetBufferPointer(), adapt->GetBufferSize() };
        ThrowIfFailed(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_exposureAdaptPipeline)));
        const auto temporal = Compile(source, "TemporalResolvePS", "ps_5_0");
        pso.RTVFormats[0] = HdrFormat;
        pso.PS = { temporal->GetBufferPointer(), temporal->GetBufferSize() };
        ThrowIfFailed(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_temporalPipeline)));
        const auto depthOfField = Compile(source, "DepthOfFieldPS", "ps_5_0");
        pso.PS = { depthOfField->GetBufferPointer(), depthOfField->GetBufferSize() };
        ThrowIfFailed(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_depthOfFieldPipeline)));
        const auto motionBlur = Compile(source, "MotionBlurPS", "ps_5_0");
        pso.PS = { motionBlur->GetBufferPointer(), motionBlur->GetBufferSize() };
        ThrowIfFailed(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_motionBlurPipeline)));
        const auto dofFocus = Compile(source, "DofFocusPS", "ps_5_0");
        pso.RTVFormats[0] = ExposureFormat;
        pso.PS = { dofFocus->GetBufferPointer(), dofFocus->GetBufferSize() };
        ThrowIfFailed(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_dofFocusPipeline)));
        pso.RTVFormats[0] = HdrFormat;
        const auto createPass = [&](const char* entry, Microsoft::WRL::ComPtr<ID3D12PipelineState>& pipeline)
        {
            const auto shader = Compile(source, entry, "ps_5_0");
            pso.PS = { shader->GetBufferPointer(), shader->GetBufferSize() };
            ThrowIfFailed(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&pipeline)));
        };
        createPass("DofPrefilterPS", m_dofPipelines[DofPrefilter]);
        createPass("DofTilePS", m_dofPipelines[DofTile]);
        createPass("DofDilatePS", m_dofPipelines[DofDilated]);
        createPass("DofGatherPS", m_dofPipelines[DofGather]);
        createPass("DofCompositePS", m_dofCompositePipeline);
        createPass("LensFlarePS", m_flarePipeline);
        const auto upscale = Compile(source, "UpscalePS", "ps_5_0");
        pso.PS = { upscale->GetBufferPointer(), upscale->GetBufferSize() };
        ThrowIfFailed(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_upscalePipeline)));
    }
}

void DX12PostProcess::BindScene(ID3D12GraphicsCommandList* list,
    D3D12_CPU_DESCRIPTOR_HANDLE depth, const float clearColor[4])
{
    const auto barrier = m_samples > 1u
        ? Transition(m_sceneColorMultisampled.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_RESOLVE_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET)
        : Transition(SceneTarget(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    list->ResourceBarrier(1, &barrier);
    const auto target = Rtv(0);
    list->OMSetRenderTargets(1, &target, FALSE, depth.ptr ? &depth : nullptr);
    list->ClearRenderTargetView(target, clearColor, 0, nullptr);
    SetBoundSceneSamples(list, m_samples);
}

void DX12PostProcess::RebindScene(ID3D12GraphicsCommandList* list,
    D3D12_CPU_DESCRIPTOR_HANDLE depth)
{
    const auto target = Rtv(0);
    list->OMSetRenderTargets(1, &target, FALSE, depth.ptr ? &depth : nullptr);
    SetBoundSceneSamples(list, m_samples);
}

void DX12PostProcess::ClearScene(ID3D12GraphicsCommandList* list,
    const float clearColor[4])
{
    list->ClearRenderTargetView(Rtv(0), clearColor, 0, nullptr);
}

void DX12PostProcess::RenderBloom(ID3D12GraphicsCommandList* list,
    const Engine::Graphics::PostProcessSettings& settings, uint32_t exposure)
{
    const uint32_t bloomWidth = Engine::Graphics::BloomLevelExtent(m_width, 0);
    const uint32_t bloomHeight = Engine::Graphics::BloomLevelExtent(m_height, 0);
    const auto drawLevel = [&](uint32_t target, uint32_t sourceTable,
        uint32_t sourceWidth, uint32_t sourceHeight)
    {
        auto barrier = Transition(m_bloom.Get(), target,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        list->ResourceBarrier(1, &barrier);
        const auto rtv = Rtv(1 + target);
        list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        const uint32_t width = std::max(1u, bloomWidth >> target);
        const uint32_t height = std::max(1u, bloomHeight >> target);
        const D3D12_VIEWPORT viewport{ 0.f, 0.f, static_cast<float>(width),
            static_cast<float>(height), 0.f, 1.f };
        const D3D12_RECT scissor{ 0, 0, static_cast<LONG>(width), static_cast<LONG>(height) };
        list->RSSetViewports(1, &viewport);
        list->RSSetScissorRects(1, &scissor);
        const auto values = Engine::Graphics::MakeBloomPassConstants(sourceWidth, sourceHeight);
        list->SetGraphicsRoot32BitConstants(0, ConstantCount, &values, 0);
        list->SetGraphicsRootDescriptorTable(1, SrvTable(sourceTable));
        list->DrawInstanced(3, 1, 0, 0);
        barrier = Transition(m_bloom.Get(), target,
            D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        list->ResourceBarrier(1, &barrier);
    };
    list->SetPipelineState(m_bloomDownsamplePipeline.Get());
    drawLevel(0, 0, m_width, m_height);
    for (uint32_t level = 1; level < m_bloomLevels; ++level)
        drawLevel(level, level, std::max(1u, bloomWidth >> (level - 1)),
            std::max(1u, bloomHeight >> (level - 1)));
    if (Engine::Graphics::LensFlareActive(settings))
        DrawPass(list, m_flarePipeline.Get(), m_flare.Get(), FlareRtv,
            Engine::Graphics::LensFlareExtent(m_width), Engine::Graphics::LensFlareExtent(m_height),
            ExposureTable(exposure ? FlareTable1 : FlareTable0),
            Engine::Graphics::MakeLensFlareConstants(settings));
    if (settings.bloomIntensity > 0.f)
    {
        list->SetPipelineState(m_bloomUpsamplePipeline.Get());
        for (uint32_t level = m_bloomLevels; level-- > 1;)
            drawLevel(level - 1, 1 + level, std::max(1u, bloomWidth >> level),
                std::max(1u, bloomHeight >> level));
    }

    const D3D12_VIEWPORT viewport{ 0.f, 0.f, static_cast<float>(m_width),
        static_cast<float>(m_height), 0.f, 1.f };
    const D3D12_RECT scissor{ 0, 0, static_cast<LONG>(m_width), static_cast<LONG>(m_height) };
    list->RSSetViewports(1, &viewport);
    list->RSSetScissorRects(1, &scissor);
}

uint32_t DX12PostProcess::RenderExposure(ID3D12GraphicsCommandList* list,
    const Engine::Graphics::PostProcessSettings& settings)
{
    using namespace Engine::Graphics;
    const ExposureFrame frame = m_exposureState.Next();
    const auto values = MakeExposureConstants(settings, frame.deltaSeconds, frame.history);
    const auto pass = [&](ID3D12PipelineState* pipeline, ID3D12Resource* target,
        uint32_t rtv, uint32_t width, uint32_t height, uint32_t table)
    {
        auto barrier = Transition(target, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        list->ResourceBarrier(1, &barrier);
        const auto handle = Rtv(rtv);
        list->OMSetRenderTargets(1, &handle, FALSE, nullptr);
        const D3D12_VIEWPORT viewport{ 0.f, 0.f, float(width), float(height), 0.f, 1.f };
        const D3D12_RECT scissor{ 0, 0, LONG(width), LONG(height) };
        list->RSSetViewports(1, &viewport);
        list->RSSetScissorRects(1, &scissor);
        list->SetPipelineState(pipeline);
        list->SetGraphicsRoot32BitConstants(0, ConstantCount, &values, 0);
        list->SetGraphicsRootDescriptorTable(1, SrvTable(table));
        list->DrawInstanced(3, 1, 0, 0);
        barrier = Transition(target, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        list->ResourceBarrier(1, &barrier);
    };
    // Table 0 starts at the scene.
    pass(m_exposureLuminancePipeline.Get(), m_exposureMap.Get(), ExposureRtv(0),
        ExposureMapWidth, ExposureMapHeight, 0);
    pass(m_exposureHistogramPipeline.Get(), m_exposureHistogram.Get(), ExposureRtv(1),
        ExposureBins, 1, ExposureTable(LuminanceMapTable));
    pass(m_exposureAdaptPipeline.Get(), m_exposure[frame.target].Get(),
        ExposureRtv(2 + frame.target), 1, 1,
        ExposureTable(frame.target ? AdaptTable1 : AdaptTable0));

    const D3D12_VIEWPORT viewport{ 0.f, 0.f, static_cast<float>(m_width),
        static_cast<float>(m_height), 0.f, 1.f };
    const D3D12_RECT scissor{ 0, 0, static_cast<LONG>(m_width), static_cast<LONG>(m_height) };
    list->RSSetViewports(1, &viewport);
    list->RSSetScissorRects(1, &scissor);
    return frame.target;
}

void DX12PostProcess::Compose(ID3D12GraphicsCommandList* list,
    D3D12_CPU_DESCRIPTOR_HANDLE output)
{
    if (m_samples > 1u)
    {
        // Resolve the multisampled scene into the colour every pass reads.
        D3D12_RESOURCE_BARRIER toResolve[2] = {
            Transition(m_sceneColorMultisampled.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_RESOLVE_SOURCE),
            Transition(SceneTarget(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RESOLVE_DEST) };
        list->ResourceBarrier(2, toResolve);
        list->ResolveSubresource(SceneTarget(), 0, m_sceneColorMultisampled.Get(), 0, HdrFormat);
        const auto toRead = Transition(SceneTarget(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        list->ResourceBarrier(1, &toRead);
    }
    else
    {
        const auto barrier = Transition(SceneTarget(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        list->ResourceBarrier(1, &barrier);
    }
    SetBoundSceneSamples(list, 1u);
    auto settings = Engine::Graphics::GetPostProcessSettings();
    ID3D12DescriptorHeap* heaps[] = { m_srvHeap.Get() }; list->SetDescriptorHeaps(1, heaps);
    list->SetGraphicsRootSignature(m_rootSignature.Get());
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    // TAA, depth of field and motion blur need single-sample depth (MSAA
    // takes precedence). The depth moves to the shader-read state once for
    // all of them: each move of a compressed depth-stencil target out of the
    // depth-write state costs a decompression.
    const bool singleSampleDepth = m_samples == 1u && m_sceneDepth &&
        m_sceneDepth->GetDesc().SampleDesc.Count == 1u;
    const bool temporal = settings.taa && singleSampleDepth && m_temporalPipeline;
    const bool depthOfField = Engine::Graphics::DepthOfFieldActive(settings) && singleSampleDepth &&
        m_depthOfFieldPipeline;
    const bool motionBlur = Engine::Graphics::MotionBlurActive(settings) && singleSampleDepth &&
        m_motionBlurPipeline;
    const bool readDepth = temporal || depthOfField || motionBlur;
    if (readDepth)
    {
        const auto toRead = Transition(m_sceneDepth, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        list->ResourceBarrier(1, &toRead);
    }
    if (temporal)
        RenderTemporal(list, settings);
    else
    {
        m_historyValid = false;
        if (m_sceneColorRender)
            RenderUpscale(list);
    }
    if (depthOfField)
        RenderDepthOfField(list, settings);
    else
        m_focusValid = false;
    if (motionBlur)
        RenderMotionBlur(list, settings);
    if (readDepth)
    {
        const auto toWrite = Transition(m_sceneDepth, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
        list->ResourceBarrier(1, &toWrite);
    }
    // Exposure first: the lens flare measures its threshold against it.
    uint32_t exposure = 0;
    if (settings.autoExposure && m_exposureMap)
        exposure = RenderExposure(list, settings);
    else
    {
        settings.autoExposure = false;
        m_exposureState.Reset();
    }
    if ((settings.bloomIntensity > 0.f || Engine::Graphics::LensFlareActive(settings)) && m_bloom)
        RenderBloom(list, settings, exposure);
    else
        settings.bloomIntensity = settings.lensFlareIntensity = 0.f;
    UpdateLensDirt(settings);
    list->OMSetRenderTargets(1, &output, FALSE, nullptr);
    const auto values = Engine::Graphics::MakeComposeConstants(settings, m_bloomLevels);
    list->SetPipelineState(m_pipeline.Get());
    list->SetGraphicsRoot32BitConstants(0, ConstantCount, &values, 0);
    list->SetGraphicsRootDescriptorTable(1, SrvTable(ExposureTable(ComposeTable(exposure, m_lensDirtSlot))));
    list->DrawInstanced(3, 1, 0, 0);
}
}
