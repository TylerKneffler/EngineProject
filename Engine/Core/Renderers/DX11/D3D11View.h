#pragma once
#include "Core/Renderers/IView.h"
#include <wrl/client.h>
#include <d3d11.h>
#include "Core/Renderers/DX11/DX11PostProcess.h"

namespace Engine::Renderers
{
class D3D11View : public IView
{
public:
    void Init(void* device, uint32_t width, uint32_t height,
              void* srvCpu, void* srvGpu, uint32_t srvSlotIndex = 0) override;
    void Resize(void* device, uint32_t width, uint32_t height) override;
    void Render(void* context, void* mainRtv,
                std::function<void(void*)> drawFn = nullptr,
                std::function<void(void*)> preDrawFn = nullptr,
                std::function<void(void*)> overlayFn = nullptr) override;
    void SetClearColor(float r, float g, float b, float a = 1.0f) override
    {
        m_clearColor[0] = r; m_clearColor[1] = g;
        m_clearColor[2] = b; m_clearColor[3] = a;
    }
    void ShareSceneTargets(Engine::Graphics::IGraphicsContextFactory* factory, bool share) override;
    float GetAspect() const override { return m_aspect; }
    uint32_t GetWidth() const override { return m_width; }
    uint32_t GetHeight() const override { return m_height; }
    void* GetUiTextureHandle() const override { return m_srv.Get(); }
    uint32_t GetSrvSlotIndex() const override { return m_srvSlotIndex; }
    bool TakePixels(std::vector<uint8_t>& rgba, uint32_t& width, uint32_t& height) override;

private:
    void CreateResources(ID3D11Device* device, uint32_t width, uint32_t height);
    // The project's MSAA count (RenderingEffects), lowered to one the device
    // supports for the scene formats.
    static uint32_t DesiredSamples(ID3D11Device* device);

    // Copies m_texture into m_readback, which is created for the capture and
    // released by TakePixels.
    void RecordPixelCopy(ID3D11DeviceContext* context);

    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_texture;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_readback;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_rtv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_srv;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_depthTexture;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> m_dsv;
    // Single-sample depth is readable, for temporal anti-aliasing.
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_depthSrv;
    DX11PostProcess m_postProcess;
    uint32_t m_samples = 1;
    uint32_t m_srvSlotIndex = 0;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    float m_aspect = 1.0f;
    float m_clearColor[4] = { 0.0f, 0.0f, 0.502f, 1.0f };
};
}
