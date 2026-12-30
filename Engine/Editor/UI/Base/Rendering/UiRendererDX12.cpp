#include "pch.h"
#include "Editor/UI/Base/Rendering/UiRendererShared.h"
#include "Editor/UI/Base/Rendering/UiShaderD3D.h"

#include "Core/Renderers/DX12/DX12EditorRenderer.h"
#include <unordered_map>

namespace Engine::Editor
{
namespace
{
class UiRendererDX12 final : public IUiRenderer
{
public:
    explicit UiRendererDX12(::Engine::Renderers::DX12EditorRenderer& renderer) : m_renderer(renderer) {}
    // The caller has waited for the GPU (IEditorUiBackend::Shutdown).

    bool Create(std::string& error)
    {
        ID3D12Device* device = m_renderer.GetDevice();
        const std::string path = std::string(ENGINE_SHADERS_PATH) + UiShaderFile;
        const auto vertex = CompileUiShader(path, "VSMain", "vs_5_0", error);
        const auto plain = vertex ? CompileUiShader(path, "PSMain", "ps_5_0", error) : nullptr;
        const auto textured = plain ? CompileUiShader(path, "PSTextured", "ps_5_0", error) : nullptr;
        if (!textured) return false;

        const D3D12_DESCRIPTOR_RANGE range{ D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0 };
        D3D12_ROOT_PARAMETER parameters[3]{};
        parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[0].Constants = { 0, 0, sizeof(UiShaderConstants) / 4 };
        parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        parameters[1].Descriptor = { 1, 0 };
        parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[2].DescriptorTable = { 1, &range };
        parameters[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.MaxLOD = D3D12_FLOAT32_MAX;
        sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        const D3D12_ROOT_SIGNATURE_DESC signature{ 3, parameters, 1, &sampler, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT };
        ComPtr<ID3DBlob> blob, messages;
        if (FAILED(D3D12SerializeRootSignature(&signature, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &messages)) ||
            FAILED(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&m_signature))))
        {
            error = "Could not create the UI's DX12 root signature.";
            return false;
        }
        const D3D12_INPUT_ELEMENT_DESC elements[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 0, 40, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 3, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 48, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 } };
        D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
        desc.pRootSignature = m_signature.Get();
        desc.VS = { vertex->GetBufferPointer(), vertex->GetBufferSize() };
        desc.InputLayout = { elements, static_cast<UINT>(std::size(elements)) };
        desc.BlendState.RenderTarget[0].BlendEnable = TRUE;
        desc.BlendState.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
        desc.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        desc.BlendState.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
        desc.BlendState.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
        desc.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
        desc.BlendState.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
        desc.BlendState.RenderTarget[0].LogicOp = D3D12_LOGIC_OP_NOOP;
        desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        desc.RasterizerState.DepthClipEnable = TRUE;
        desc.SampleMask = UINT_MAX;
        desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        desc.NumRenderTargets = 1;
        desc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.PS = { plain->GetBufferPointer(), plain->GetBufferSize() };
        HRESULT result = device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&m_plain));
        desc.PS = { textured->GetBufferPointer(), textured->GetBufferSize() };
        if (SUCCEEDED(result)) result = device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&m_textured));
        if (SUCCEEDED(result)) return true;
        error = "Could not create the UI's DX12 pipelines.";
        return false;
    }

    void Render(const std::vector<const UiKit::DrawList*>& lists, const UiKit::FontAtlas& fonts, UiKit::Vec2 size, void* commandBuffer) override
    {
        auto* commands = static_cast<ID3D12GraphicsCommandList*>(commandBuffer);
        ID3D12DescriptorHeap* heap = m_renderer.GetUiDescriptorHeap();
        const UiGeometrySize geometry = MeasureGeometry(lists);
        if (!commands || !heap || !geometry.indices) return;
        // The renderer has waited for the frame that used this slot last.
        Slot& slot = m_slots[m_slot = m_frame++ % SlotCount];
        if (slot.fontVersion != fonts.Version() || !slot.font.data)
        {
            if (!slot.font.Grow(m_renderer.GetDevice(), std::max<size_t>(FontBytes(fonts), 4))) return;
            if (!fonts.Pixels().empty()) std::memcpy(slot.font.data, fonts.Pixels().data(), fonts.Pixels().size());
            slot.fontVersion = fonts.Version();
        }
        Draw(commands, lists, slot.geometry, fonts, {}, size);
    }

    void RenderWindows(const std::vector<UiWindowTarget>& targets, const UiKit::FontAtlas& fonts) override
    {
        // The slot of this frame, whose glyphs the main window has just brought up to date.
        Slot& slot = m_slots[m_slot];
        if (targets.empty() || !slot.font.data || slot.fontVersion != fonts.Version()) return;
        ID3D12Device* device = m_renderer.GetDevice();
        if (!slot.allocator && FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&slot.allocator)))) return;
        if (FAILED(slot.allocator->Reset())) return;
        if (!m_commands)
        {
            if (FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, slot.allocator.Get(), nullptr, IID_PPV_ARGS(&m_commands)))) return;
        }
        else if (FAILED(m_commands->Reset(slot.allocator.Get(), nullptr))) return;
        std::vector<WindowTarget*> drawn;
        for (const UiWindowTarget& target : targets)
        {
            WindowTarget& window = m_windows[target.window];
            if (!Prepare(window, target)) continue;
            const UINT index = window.swapChain->GetCurrentBackBufferIndex();
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition = { window.buffers[index].Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_PRESENT,
                D3D12_RESOURCE_STATE_RENDER_TARGET };
            m_commands->ResourceBarrier(1, &barrier);
            D3D12_CPU_DESCRIPTOR_HANDLE view = window.views->GetCPUDescriptorHandleForHeapStart();
            view.ptr += static_cast<SIZE_T>(index) * device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            m_commands->OMSetRenderTargets(1, &view, FALSE, nullptr);
            const FLOAT black[4]{ 0.f, 0.f, 0.f, 1.f };
            m_commands->ClearRenderTargetView(view, black, 0, nullptr);
            Draw(m_commands.Get(), *target.lists, window.geometry[m_slot], fonts, target.rect.Min(),
                { static_cast<float>(window.width), static_cast<float>(window.height) });
            std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
            m_commands->ResourceBarrier(1, &barrier);
            drawn.push_back(&window);
        }
        if (FAILED(m_commands->Close()) || drawn.empty()) return;
        ID3D12CommandList* lists[] = { m_commands.Get() };
        m_renderer.GetCommandQueue()->ExecuteCommandLists(1, lists);
        for (WindowTarget* window : drawn) window->swapChain->Present(0, m_tearing ? DXGI_PRESENT_ALLOW_TEARING : 0);
    }

    void ForgetWindow(void* window) override
    {
        if (!m_windows.count(window)) return;
        m_renderer.WaitIdle();
        m_windows.erase(window);
    }

private:
    struct UploadBuffer
    {
        ComPtr<ID3D12Resource> resource;
        void* data = nullptr;
        size_t bytes = 0;

        bool Grow(ID3D12Device* device, size_t needed)
        {
            if (resource && bytes >= needed) return true;
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width = needed + needed / 2 + 4096;
            desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1;
            desc.SampleDesc.Count = 1;
            desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            data = nullptr;
            if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                IID_PPV_ARGS(resource.ReleaseAndGetAddressOf())))) { resource.Reset(); return false; }
            const D3D12_RANGE nothing{};
            if (FAILED(resource->Map(0, &nothing, &data))) { resource.Reset(); data = nullptr; return false; }
            bytes = static_cast<size_t>(desc.Width);
            return true;
        }
    };
    static constexpr size_t SlotCount = ::Engine::Renderers::DX12EditorRenderer::FRAME_COUNT + 1;
    struct Geometry { UploadBuffer vertices, indices; };
    struct Slot { Geometry geometry; UploadBuffer font; uint32_t fontVersion = 0; ComPtr<ID3D12CommandAllocator> allocator; };
    struct WindowTarget
    {
        static constexpr UINT BufferCount = 2;
        ComPtr<IDXGISwapChain3> swapChain;
        ComPtr<ID3D12DescriptorHeap> views;
        ComPtr<ID3D12Resource> buffers[BufferCount];
        Geometry geometry[SlotCount];
        UINT width = 0, height = 0;
    };

    bool Prepare(WindowTarget& window, const UiWindowTarget& target)
    {
        const UINT width = static_cast<UINT>(std::max(target.rect.Width(), 1.f)), height = static_cast<UINT>(std::max(target.rect.Height(), 1.f));
        if (window.width == width && window.height == height) return true;
        ID3D12Device* device = m_renderer.GetDevice();
        window.width = window.height = 0;
        if (!window.swapChain)
        {
            if (!m_factory)
            {
                BOOL allowed = FALSE;
                if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&m_factory)))) return false;
                m_tearing = SUCCEEDED(m_factory->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allowed, sizeof(allowed))) && allowed;
            }
            DXGI_SWAP_CHAIN_DESC1 desc{};
            desc.Width = width;
            desc.Height = height;
            desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            desc.BufferCount = WindowTarget::BufferCount;
            desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            desc.Flags = m_tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
            D3D12_DESCRIPTOR_HEAP_DESC views{};
            views.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            views.NumDescriptors = WindowTarget::BufferCount;
            ComPtr<IDXGISwapChain1> created;
            const auto handle = static_cast<HWND>(target.window);
            if (FAILED(device->CreateDescriptorHeap(&views, IID_PPV_ARGS(&window.views))) ||
                FAILED(m_factory->CreateSwapChainForHwnd(m_renderer.GetCommandQueue(), handle, &desc, nullptr, nullptr, &created)) ||
                FAILED(created.As(&window.swapChain))) return false;
            m_factory->MakeWindowAssociation(handle, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
        }
        else
        {
            m_renderer.WaitIdle();
            for (auto& buffer : window.buffers) buffer.Reset();
            if (FAILED(window.swapChain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, m_tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0)))
                return false;
        }
        D3D12_CPU_DESCRIPTOR_HANDLE view = window.views->GetCPUDescriptorHandleForHeapStart();
        for (UINT index = 0; index < WindowTarget::BufferCount; ++index)
        {
            if (FAILED(window.swapChain->GetBuffer(index, IID_PPV_ARGS(&window.buffers[index])))) return false;
            device->CreateRenderTargetView(window.buffers[index].Get(), nullptr, view);
            view.ptr += device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        }
        window.width = width;
        window.height = height;
        return true;
    }

    void Draw(ID3D12GraphicsCommandList* commands, const std::vector<const UiKit::DrawList*>& lists, Geometry& buffers,
        const UiKit::FontAtlas& fonts, UiKit::Vec2 origin, UiKit::Vec2 size)
    {
        ID3D12DescriptorHeap* heap = m_renderer.GetUiDescriptorHeap();
        const UiGeometrySize geometry = MeasureGeometry(lists);
        if (!heap || !geometry.indices) return;
        const size_t vertexBytes = geometry.vertices * sizeof(UiKit::Vertex), indexBytes = geometry.indices * sizeof(uint32_t);
        if (!buffers.vertices.Grow(m_renderer.GetDevice(), vertexBytes) || !buffers.indices.Grow(m_renderer.GetDevice(), indexBytes)) return;
        WriteGeometry(lists, buffers.vertices.data, buffers.indices.data, origin);
        commands->SetDescriptorHeaps(1, &heap);
        commands->SetGraphicsRootSignature(m_signature.Get());
        const UiShaderConstants constants{ { size.x, size.y }, { fonts.Width(), fonts.Height() } };
        commands->SetGraphicsRoot32BitConstants(0, sizeof(constants) / 4, &constants, 0);
        commands->SetGraphicsRootShaderResourceView(1, m_slots[m_slot].font.resource->GetGPUVirtualAddress());
        const D3D12_VIEWPORT viewport{ 0.f, 0.f, size.x, size.y, 0.f, 1.f };
        commands->RSSetViewports(1, &viewport);
        const D3D12_VERTEX_BUFFER_VIEW vertices{ buffers.vertices.resource->GetGPUVirtualAddress(), static_cast<UINT>(vertexBytes), sizeof(UiKit::Vertex) };
        const D3D12_INDEX_BUFFER_VIEW indices{ buffers.indices.resource->GetGPUVirtualAddress(), static_cast<UINT>(indexBytes), DXGI_FORMAT_R32_UINT };
        commands->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        commands->IASetVertexBuffers(0, 1, &vertices);
        commands->IASetIndexBuffer(&indices);

        const uint64_t first = heap->GetGPUDescriptorHandleForHeapStart().ptr;
        const uint64_t step = m_renderer.GetDevice()->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        const uint64_t end = first + step * heap->GetDesc().NumDescriptors;
        ID3D12PipelineState* bound = nullptr;
        ForEachDraw(lists, size, [&](const UiKit::DrawCommand& command, uint32_t firstIndex, const UiKit::Rect& clip)
        {
            const bool textured = HasOwnTexture(command);
            // A handle from outside the bound heap would remove the device: such an image is left out.
            if (textured && (command.texture < first || command.texture >= end || (command.texture - first) % step)) return;
            ID3D12PipelineState* pipeline = textured ? m_textured.Get() : m_plain.Get();
            if (pipeline != bound) commands->SetPipelineState(bound = pipeline);
            if (textured) commands->SetGraphicsRootDescriptorTable(2, { command.texture });
            const D3D12_RECT scissor{ static_cast<LONG>(clip.x0), static_cast<LONG>(clip.y0), static_cast<LONG>(clip.x1), static_cast<LONG>(clip.y1) };
            commands->RSSetScissorRects(1, &scissor);
            commands->DrawIndexedInstanced(command.indexCount, 1, firstIndex, 0, 0);
        }, origin);
    }

    ::Engine::Renderers::DX12EditorRenderer& m_renderer;
    ComPtr<ID3D12RootSignature> m_signature;
    ComPtr<ID3D12PipelineState> m_plain, m_textured;
    Slot m_slots[SlotCount];
    size_t m_frame = 0, m_slot = 0;
    ComPtr<ID3D12GraphicsCommandList> m_commands;
    ComPtr<IDXGIFactory5> m_factory;
    std::unordered_map<void*, WindowTarget> m_windows;
    bool m_tearing = false;
};
}

std::unique_ptr<IUiRenderer> CreateUiRendererDX12(::Engine::Renderers::DX12EditorRenderer& renderer, std::string& error)
{
    auto result = std::make_unique<UiRendererDX12>(renderer);
    return result->Create(error) ? std::move(result) : nullptr;
}
}
