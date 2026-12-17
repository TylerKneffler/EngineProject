#pragma once
#include "Core/Renderers/IView.h"
#include <wrl/client.h>
#include <d3d12.h>
#include <functional>
#include <memory>
#include <vector>
#include "Core/Renderers/DX12/DX12PostProcess.h"

using Microsoft::WRL::ComPtr;

// ---------------------------------------------------------------------------
// D3D12View — Direct3D 12 implementation of IView
//
// Owns offscreen render target and depth buffer resources for editor views.
// Creates DirectX 12 textures, descriptor heaps, and manages transitions.
// ---------------------------------------------------------------------------

namespace Engine::Renderers
{
class D3D12View : public IView
{
public:
    D3D12View() = default;
    virtual ~D3D12View() = default;

    void Init(void* device,
              uint32_t width, uint32_t height,
              void* srvCpu, void* srvGpu,
              uint32_t srvSlotIndex = 0) override;

    void Resize(void* device, uint32_t width, uint32_t height) override;

    void Render(void* cmdList, void* mainRtv,
                std::function<void(void*)> drawFn = nullptr,
                std::function<void(void*)> preDrawFn = nullptr,
                std::function<void(void*)> overlayFn = nullptr) override;

    void SetClearColor(float r, float g, float b, float a = 1.0f) override
    {
        m_clearColor[0] = r; m_clearColor[1] = g;
        m_clearColor[2] = b; m_clearColor[3] = a;
    }

    void ShareSceneTargets(Engine::Graphics::IGraphicsContextFactory* factory, bool share) override;

    float    GetAspect() const override { return m_aspect; }
    uint32_t GetWidth()  const override { return m_width;  }
    uint32_t GetHeight() const override { return m_height; }
    void SetRenderScale(float scale) override
    { m_desiredRenderScale = scale > 0.f ? (scale < .5f ? .5f : scale > 1.f ? 1.f : scale) : 1.f; }
    // For the requested scale: recording reads it before Render recreates
    // the targets for a changed scale, and both must agree.
    uint32_t GetRenderWidth()  const override { return ScaledExtent(m_width); }
    uint32_t GetRenderHeight() const override { return ScaledExtent(m_height); }
    void* GetUiTextureHandle() const override { return reinterpret_cast<void*>(m_srvGpu.ptr); }

    uint32_t GetSrvSlotIndex() const override { return m_srvSlotIndex; }
    bool TakePixels(std::vector<uint8_t>& rgba, uint32_t& width, uint32_t& height) override;

    // Access the GPU descriptor used by the selected UI package.
    D3D12_GPU_DESCRIPTOR_HANDLE GetSrvGpu() const { return m_srvGpu; }

private:
    void CreateResources(void* device, uint32_t width, uint32_t height);
    // Copies m_texture (render target state) into m_readback, which is created
    // for the capture and released by TakePixels.
    void RecordPixelCopy(ID3D12GraphicsCommandList* commandList);
    uint32_t ScaledExtent(uint32_t extent) const
    {
        const auto scaled = static_cast<uint32_t>(double(extent) * m_desiredRenderScale + .5);
        return scaled < 1u ? 1u : scaled > extent ? extent : scaled;
    }

    ComPtr<ID3D12Resource>       m_texture;     // offscreen colour render target / SRV
    ComPtr<ID3D12Resource>       m_readback;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT m_readbackLayout{};
    ComPtr<ID3D12DescriptorHeap> m_rtvHeap;     // 1-slot non-shader-visible RTV heap
    ComPtr<ID3D12Resource>       m_depthBuffer; // depth buffer for 3-D rendering
    ComPtr<ID3D12DescriptorHeap> m_dsvHeap;     // 1-slot non-shader-visible DSV heap
    DX12PostProcess m_postProcess;
    // MSAA: the project's sample count (RenderingEffects), lowered to one the
    // device supports. A change recreates the depth buffer and post targets;
    // the old ones may still be in use by frames in flight, so they are kept
    // for a few renders before release.
    uint32_t m_samples = 1;
    struct RetiredTargets
    {
        ComPtr<ID3D12Resource> depth;
        std::unique_ptr<DX12PostProcess> postProcess;
        uint32_t age = 0;
    };
    std::vector<RetiredTargets> m_retired;
    void CreateDepthAndPostProcess(ID3D12Device* device, uint32_t samples);
    static uint32_t DesiredSamples(ID3D12Device* device);

    D3D12_CPU_DESCRIPTOR_HANDLE  m_srvCpu{};
    D3D12_GPU_DESCRIPTOR_HANDLE  m_srvGpu{};

    uint32_t m_srvSlotIndex = 0;
    uint32_t m_width  = 0;
    uint32_t m_height = 0;
    // Scene size under the internal render scale (SetRenderScale); depth
    // and the post-process scene targets use it, the view image does not.
    float    m_renderScale = 1.f, m_desiredRenderScale = 1.f;
    uint32_t m_renderWidth = 0, m_renderHeight = 0;
    float    m_aspect = 1.0f;
    float    m_clearColor[4] = { 0.0f, 0.0f, 0.502f, 1.0f };
};
}
