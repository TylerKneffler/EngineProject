#include "pch.h"
#include "Editor/UI/Base/Rendering/UiRendererShared.h"
#include "Editor/UI/Base/Rendering/UiShaderD3D.h"

#include "Core/Renderers/DX11/DX11EditorRenderer.h"
#include <unordered_map>

namespace Engine::Editor
{
namespace
{
using Microsoft::WRL::ComPtr;

// The engine's DX11 context remembers what it bound, so everything changed here is put back.
class SavedState
{
public:
    explicit SavedState(ID3D11DeviceContext* context) : m_context(context)
    {
        m_context->OMGetRenderTargets(1, &m_target, &m_depthTarget);
        m_context->RSGetViewports(&m_viewports, m_viewport);
        m_context->RSGetScissorRects(&m_scissors, m_scissor);
        m_context->RSGetState(&m_raster);
        m_context->OMGetBlendState(&m_blend, m_blendFactor, &m_sampleMask);
        m_context->OMGetDepthStencilState(&m_depth, &m_stencil);
        m_context->VSGetShader(&m_vertexShader, nullptr, nullptr);
        m_context->PSGetShader(&m_pixelShader, nullptr, nullptr);
        m_context->GSGetShader(&m_geometryShader, nullptr, nullptr);
        m_context->HSGetShader(&m_hullShader, nullptr, nullptr);
        m_context->DSGetShader(&m_domainShader, nullptr, nullptr);
        m_context->VSGetConstantBuffers(0, 1, &m_vertexConstants);
        m_context->PSGetConstantBuffers(0, 1, &m_pixelConstants);
        m_context->PSGetShaderResources(0, 2, m_textures);
        m_context->PSGetSamplers(0, 1, &m_sampler);
        m_context->IAGetInputLayout(&m_layout);
        m_context->IAGetPrimitiveTopology(&m_topology);
        m_context->IAGetIndexBuffer(&m_indices, &m_indexFormat, &m_indexOffset);
        m_context->IAGetVertexBuffers(0, 1, &m_vertices, &m_stride, &m_offset);
    }
    ~SavedState()
    {
        m_context->OMSetRenderTargets(1, m_target.GetAddressOf(), m_depthTarget.Get());
        m_context->RSSetViewports(m_viewports, m_viewport);
        m_context->RSSetScissorRects(m_scissors, m_scissor);
        m_context->RSSetState(m_raster.Get());
        m_context->OMSetBlendState(m_blend.Get(), m_blendFactor, m_sampleMask);
        m_context->OMSetDepthStencilState(m_depth.Get(), m_stencil);
        m_context->VSSetShader(m_vertexShader.Get(), nullptr, 0);
        m_context->PSSetShader(m_pixelShader.Get(), nullptr, 0);
        m_context->GSSetShader(m_geometryShader.Get(), nullptr, 0);
        m_context->HSSetShader(m_hullShader.Get(), nullptr, 0);
        m_context->DSSetShader(m_domainShader.Get(), nullptr, 0);
        m_context->VSSetConstantBuffers(0, 1, m_vertexConstants.GetAddressOf());
        m_context->PSSetConstantBuffers(0, 1, m_pixelConstants.GetAddressOf());
        m_context->PSSetShaderResources(0, 2, m_textures);
        for (ID3D11ShaderResourceView* texture : m_textures) if (texture) texture->Release();
        m_context->PSSetSamplers(0, 1, m_sampler.GetAddressOf());
        m_context->IASetInputLayout(m_layout.Get());
        m_context->IASetPrimitiveTopology(m_topology);
        m_context->IASetIndexBuffer(m_indices.Get(), m_indexFormat, m_indexOffset);
        m_context->IASetVertexBuffers(0, 1, m_vertices.GetAddressOf(), &m_stride, &m_offset);
    }
    SavedState(const SavedState&) = delete;
    SavedState& operator=(const SavedState&) = delete;

private:
    ID3D11DeviceContext* m_context;
    ComPtr<ID3D11RenderTargetView> m_target;
    ComPtr<ID3D11DepthStencilView> m_depthTarget;
    UINT m_viewports = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE, m_scissors = m_viewports;
    D3D11_VIEWPORT m_viewport[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
    D3D11_RECT m_scissor[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
    ComPtr<ID3D11RasterizerState> m_raster;
    ComPtr<ID3D11BlendState> m_blend;
    FLOAT m_blendFactor[4]{};
    UINT m_sampleMask = 0, m_stencil = 0;
    ComPtr<ID3D11DepthStencilState> m_depth;
    ComPtr<ID3D11VertexShader> m_vertexShader;
    ComPtr<ID3D11PixelShader> m_pixelShader;
    ComPtr<ID3D11GeometryShader> m_geometryShader;
    ComPtr<ID3D11HullShader> m_hullShader;
    ComPtr<ID3D11DomainShader> m_domainShader;
    ComPtr<ID3D11Buffer> m_vertexConstants, m_pixelConstants, m_indices, m_vertices;
    ID3D11ShaderResourceView* m_textures[2]{};
    ComPtr<ID3D11SamplerState> m_sampler;
    ComPtr<ID3D11InputLayout> m_layout;
    D3D11_PRIMITIVE_TOPOLOGY m_topology{};
    DXGI_FORMAT m_indexFormat = DXGI_FORMAT_UNKNOWN;
    UINT m_indexOffset = 0, m_stride = 0, m_offset = 0;
};

class UiRendererDX11 final : public IUiRenderer
{
public:
    bool Create(::Engine::Renderers::DX11EditorRenderer& renderer, std::string& error)
    {
        m_device = renderer.GetDevice();
        m_context = renderer.GetDeviceContext();
        const std::string path = std::string(ENGINE_SHADERS_PATH) + UiShaderFile;
        const auto vertex = CompileUiShader(path, "VSMain", "vs_5_0", error);
        const auto plain = vertex ? CompileUiShader(path, "PSMain", "ps_5_0", error) : nullptr;
        const auto textured = plain ? CompileUiShader(path, "PSTextured", "ps_5_0", error) : nullptr;
        if (!textured) return false;
        const D3D11_INPUT_ELEMENT_DESC elements[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 0, 40, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 3, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0 } };
        D3D11_BLEND_DESC blend{};
        blend.RenderTarget[0] = { TRUE, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE,
            D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL };
        D3D11_RASTERIZER_DESC raster{};
        raster.FillMode = D3D11_FILL_SOLID;
        raster.CullMode = D3D11_CULL_NONE;
        raster.ScissorEnable = raster.DepthClipEnable = TRUE;
        D3D11_DEPTH_STENCIL_DESC depth{};
        D3D11_SAMPLER_DESC sampler{};
        sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler.MaxLOD = D3D11_FLOAT32_MAX;
        D3D11_BUFFER_DESC constants{};
        constants.ByteWidth = sizeof(UiShaderConstants);
        constants.Usage = D3D11_USAGE_DYNAMIC;
        constants.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        constants.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (SUCCEEDED(m_device->CreateVertexShader(vertex->GetBufferPointer(), vertex->GetBufferSize(), nullptr, &m_vertexShader)) &&
            SUCCEEDED(m_device->CreatePixelShader(plain->GetBufferPointer(), plain->GetBufferSize(), nullptr, &m_plain)) &&
            SUCCEEDED(m_device->CreatePixelShader(textured->GetBufferPointer(), textured->GetBufferSize(), nullptr, &m_textured)) &&
            SUCCEEDED(m_device->CreateInputLayout(elements, static_cast<UINT>(std::size(elements)), vertex->GetBufferPointer(),
                vertex->GetBufferSize(), &m_layout)) &&
            SUCCEEDED(m_device->CreateBlendState(&blend, &m_blend)) && SUCCEEDED(m_device->CreateRasterizerState(&raster, &m_raster)) &&
            SUCCEEDED(m_device->CreateDepthStencilState(&depth, &m_depth)) && SUCCEEDED(m_device->CreateSamplerState(&sampler, &m_sampler)) &&
            SUCCEEDED(m_device->CreateBuffer(&constants, nullptr, &m_constants)))
            return true;
        error = "Could not create the UI's DX11 pipeline.";
        return false;
    }

    void Render(const std::vector<const UiKit::DrawList*>& lists, const UiKit::FontAtlas& fonts, UiKit::Vec2 size, void*) override
    { Draw(lists, fonts, {}, size, nullptr); }

    void RenderWindows(const std::vector<UiWindowTarget>& targets, const UiKit::FontAtlas& fonts) override
    {
        for (const UiWindowTarget& target : targets)
        {
            WindowTarget& window = m_windows[target.window];
            if (!Prepare(window, target)) continue;
            Draw(*target.lists, fonts, target.rect.Min(), { static_cast<float>(window.width), static_cast<float>(window.height) }, window.view.Get());
            window.swapChain->Present(0, m_tearing ? DXGI_PRESENT_ALLOW_TEARING : 0);
        }
    }

    void ForgetWindow(void* window) override
    {
        if (!m_windows.erase(window)) return;
        // Flip-model swap chains go away with the flush, and only then can the window get another one.
        m_context->Flush();
    }

private:
    struct WindowTarget
    {
        ComPtr<IDXGISwapChain1> swapChain;
        ComPtr<ID3D11RenderTargetView> view;
        UINT width = 0, height = 0;
    };

    bool Prepare(WindowTarget& window, const UiWindowTarget& target)
    {
        const UINT width = static_cast<UINT>(std::max(target.rect.Width(), 1.f)), height = static_cast<UINT>(std::max(target.rect.Height(), 1.f));
        if (window.view && window.width == width && window.height == height) return true;
        window.view.Reset();
        if (!window.swapChain)
        {
            ComPtr<IDXGIDevice> device;
            ComPtr<IDXGIAdapter> adapter;
            ComPtr<IDXGIFactory2> factory;
            ComPtr<IDXGIFactory5> tearing;
            if (FAILED(m_device->QueryInterface(IID_PPV_ARGS(&device))) || FAILED(device->GetAdapter(&adapter)) ||
                FAILED(adapter->GetParent(IID_PPV_ARGS(&factory)))) return false;
            BOOL allowed = FALSE;
            m_tearing = SUCCEEDED(factory.As(&tearing)) &&
                SUCCEEDED(tearing->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allowed, sizeof(allowed))) && allowed;
            DXGI_SWAP_CHAIN_DESC1 desc{};
            desc.Width = width;
            desc.Height = height;
            desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            desc.BufferCount = 2;
            desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            desc.Flags = m_tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
            const auto handle = static_cast<HWND>(target.window);
            if (FAILED(factory->CreateSwapChainForHwnd(m_device, handle, &desc, nullptr, nullptr, &window.swapChain))) return false;
            factory->MakeWindowAssociation(handle, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
        }
        else if (FAILED(window.swapChain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, m_tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0)))
            return false;
        ComPtr<ID3D11Texture2D> buffer;
        if (FAILED(window.swapChain->GetBuffer(0, IID_PPV_ARGS(&buffer))) ||
            FAILED(m_device->CreateRenderTargetView(buffer.Get(), nullptr, &window.view))) return false;
        window.width = width;
        window.height = height;
        return true;
    }

    // `target` null: what is bound.
    void Draw(const std::vector<const UiKit::DrawList*>& lists, const UiKit::FontAtlas& fonts, UiKit::Vec2 origin, UiKit::Vec2 size,
        ID3D11RenderTargetView* target)
    {
        const UiGeometrySize geometry = MeasureGeometry(lists);
        if (!geometry.indices || !Grow(m_vertices, m_vertexBytes, geometry.vertices * sizeof(UiKit::Vertex), D3D11_BIND_VERTEX_BUFFER) ||
            !Grow(m_indices, m_indexBytes, geometry.indices * sizeof(uint32_t), D3D11_BIND_INDEX_BUFFER) || !UpdateFont(fonts)) return;
        D3D11_MAPPED_SUBRESOURCE vertices{}, indices{}, constants{};
        if (FAILED(m_context->Map(m_vertices.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &vertices))) return;
        const bool mapped = SUCCEEDED(m_context->Map(m_indices.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &indices));
        if (mapped) { WriteGeometry(lists, vertices.pData, indices.pData, origin); m_context->Unmap(m_indices.Get(), 0); }
        m_context->Unmap(m_vertices.Get(), 0);
        if (!mapped || FAILED(m_context->Map(m_constants.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &constants))) return;
        *static_cast<UiShaderConstants*>(constants.pData) = { { size.x, size.y }, { fonts.Width(), fonts.Height() } };
        m_context->Unmap(m_constants.Get(), 0);

        const SavedState saved(m_context);
        if (target)
        {
            const FLOAT black[4]{ 0.f, 0.f, 0.f, 1.f };
            m_context->OMSetRenderTargets(1, &target, nullptr);
            m_context->ClearRenderTargetView(target, black);
        }
        const D3D11_VIEWPORT viewport{ 0.f, 0.f, size.x, size.y, 0.f, 1.f };
        m_context->RSSetViewports(1, &viewport);
        m_context->RSSetState(m_raster.Get());
        const FLOAT factor[4]{};
        m_context->OMSetBlendState(m_blend.Get(), factor, ~0u);
        m_context->OMSetDepthStencilState(m_depth.Get(), 0);
        const UINT stride = sizeof(UiKit::Vertex), offset = 0;
        m_context->IASetInputLayout(m_layout.Get());
        m_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_context->IASetVertexBuffers(0, 1, m_vertices.GetAddressOf(), &stride, &offset);
        m_context->IASetIndexBuffer(m_indices.Get(), DXGI_FORMAT_R32_UINT, 0);
        m_context->VSSetShader(m_vertexShader.Get(), nullptr, 0);
        m_context->GSSetShader(nullptr, nullptr, 0);
        m_context->HSSetShader(nullptr, nullptr, 0);
        m_context->DSSetShader(nullptr, nullptr, 0);
        m_context->VSSetConstantBuffers(0, 1, m_constants.GetAddressOf());
        m_context->PSSetConstantBuffers(0, 1, m_constants.GetAddressOf());
        m_context->PSSetSamplers(0, 1, m_sampler.GetAddressOf());
        m_context->PSSetShaderResources(1, 1, m_fontView.GetAddressOf());
        ForEachDraw(lists, size, [&](const UiKit::DrawCommand& command, uint32_t first, const UiKit::Rect& clip)
        {
            const D3D11_RECT scissor{ static_cast<LONG>(clip.x0), static_cast<LONG>(clip.y0), static_cast<LONG>(clip.x1), static_cast<LONG>(clip.y1) };
            m_context->RSSetScissorRects(1, &scissor);
            const bool textured = HasOwnTexture(command);
            m_context->PSSetShader(textured ? m_textured.Get() : m_plain.Get(), nullptr, 0);
            auto* texture = textured ? reinterpret_cast<ID3D11ShaderResourceView*>(static_cast<uintptr_t>(command.texture)) : nullptr;
            m_context->PSSetShaderResources(0, 1, &texture);
            m_context->DrawIndexed(command.indexCount, first, 0);
        }, origin);
    }

    bool Grow(ComPtr<ID3D11Buffer>& buffer, size_t& bytes, size_t needed, UINT bind)
    {
        if (buffer && bytes >= needed) return true;
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = static_cast<UINT>(needed + needed / 2 + 4096);
        desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.BindFlags = bind;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        bytes = desc.ByteWidth;
        return SUCCEEDED(m_device->CreateBuffer(&desc, nullptr, buffer.ReleaseAndGetAddressOf()));
    }

    bool UpdateFont(const UiKit::FontAtlas& fonts)
    {
        if (m_fontView && m_fontVersion == fonts.Version()) return true;
        std::vector<uint8_t> pixels(fonts.Pixels());
        pixels.resize(std::max<size_t>(FontBytes(fonts), 4));
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = static_cast<UINT>(pixels.size());
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
        if (!m_font || m_fontBytes != pixels.size())
        {
            const D3D11_SUBRESOURCE_DATA data{ pixels.data(), 0, 0 };
            D3D11_SHADER_RESOURCE_VIEW_DESC view{};
            view.Format = DXGI_FORMAT_R32_TYPELESS;
            view.ViewDimension = D3D11_SRV_DIMENSION_BUFFEREX;
            view.BufferEx.NumElements = desc.ByteWidth / 4;
            view.BufferEx.Flags = D3D11_BUFFEREX_SRV_FLAG_RAW;
            if (FAILED(m_device->CreateBuffer(&desc, &data, m_font.ReleaseAndGetAddressOf())) ||
                FAILED(m_device->CreateShaderResourceView(m_font.Get(), &view, m_fontView.ReleaseAndGetAddressOf()))) return false;
            m_fontBytes = pixels.size();
        }
        else m_context->UpdateSubresource(m_font.Get(), 0, nullptr, pixels.data(), 0, 0);
        m_fontVersion = fonts.Version();
        return true;
    }

    ID3D11Device* m_device = nullptr;
    ID3D11DeviceContext* m_context = nullptr;
    ComPtr<ID3D11VertexShader> m_vertexShader;
    ComPtr<ID3D11PixelShader> m_plain, m_textured;
    ComPtr<ID3D11InputLayout> m_layout;
    ComPtr<ID3D11BlendState> m_blend;
    ComPtr<ID3D11RasterizerState> m_raster;
    ComPtr<ID3D11DepthStencilState> m_depth;
    ComPtr<ID3D11SamplerState> m_sampler;
    ComPtr<ID3D11Buffer> m_constants, m_vertices, m_indices, m_font;
    ComPtr<ID3D11ShaderResourceView> m_fontView;
    size_t m_vertexBytes = 0, m_indexBytes = 0, m_fontBytes = 0;
    uint32_t m_fontVersion = 0;
    std::unordered_map<void*, WindowTarget> m_windows;
    bool m_tearing = false;
};
}

std::unique_ptr<IUiRenderer> CreateUiRendererDX11(::Engine::Renderers::DX11EditorRenderer& renderer, std::string& error)
{
    auto result = std::make_unique<UiRendererDX11>();
    return result->Create(renderer, error) ? std::move(result) : nullptr;
}
}
