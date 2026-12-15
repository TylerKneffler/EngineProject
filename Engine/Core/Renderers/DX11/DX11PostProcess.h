#pragma once

#include "Core/Graphics/PostProcess.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <cstdint>
#include <initializer_list>
#include <vector>

namespace Engine::Renderers
{
class DX11PostProcess
{
public:
    void Create(ID3D11Device* device, uint32_t width, uint32_t height,
        uint32_t sampleCount = 1u, uint32_t hdrBits = 16u);
    void BindScene(ID3D11DeviceContext* context,
        ID3D11DepthStencilView* depth, const float clearColor[4]);
    void ClearAccumulation(ID3D11DeviceContext* context);
    void AccumulateScene(ID3D11DeviceContext* context, float sampleWeight);
    void Compose(ID3D11DeviceContext* context,
        ID3D11RenderTargetView* output, bool useAccumulation = false);
    ID3D11Texture2D* GetSceneTexture() const { return m_sceneColor.Get(); }
    // Scene depth for temporal anti-aliasing (single-sample, typeless SRV);
    // null leaves TAA off. Set before Compose each frame.
    void SetSceneDepth(ID3D11ShaderResourceView* depth) { m_sceneDepth = depth; }

private:
    void UploadConstants(ID3D11DeviceContext* context, const void* data);
    // Builds the bloom chain from source; leaves level 0 holding the sum.
    // With a lens flare, also that (measured against `exposure`); skips the
    // upsampling without bloom.
    void RenderBloom(ID3D11DeviceContext* context, ID3D11ShaderResourceView* source,
        const Engine::Graphics::PostProcessSettings& settings, ID3D11ShaderResourceView* exposure);
    struct PassTarget
    {
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
        uint32_t width = 0, height = 0;
    };
    void CreatePassTarget(ID3D11Device* device, uint32_t width, uint32_t height, PassTarget& target);
    // One full-screen pass into its own target, reading up to five views.
    void DrawPass(ID3D11DeviceContext* context, ID3D11PixelShader* shader, const PassTarget& target,
        const Engine::Graphics::PostProcessConstants& constants,
        std::initializer_list<ID3D11ShaderResourceView*> inputs);
    // Depth of field at half resolution (DofPrefilterPS .. DofGatherPS),
    // composited over the scene.
    void RenderHalfDepthOfField(ID3D11DeviceContext* context,
        const Engine::Graphics::PostProcessSettings& settings, ID3D11ShaderResourceView* focus);
    // Meters source into the exposure target this frame writes; returns it.
    ID3D11ShaderResourceView* RenderExposure(ID3D11DeviceContext* context,
        ID3D11ShaderResourceView* source,
        const Engine::Graphics::PostProcessSettings& settings);
    void CreateExposureTargets(ID3D11Device* device);
    // Blends the scene with its reprojected history (TemporalResolvePS) into
    // the next history target, then copies the result into the scene colour
    // so bloom, exposure and compose read it unchanged.
    void RenderTemporal(ID3D11DeviceContext* context,
        const Engine::Graphics::PostProcessSettings& settings);
    // Depth of field (DepthOfFieldPS) from the scene and its depth into the
    // history target TAA no longer needs this frame, copied back over the
    // scene colour. Needs single-sample depth.
    void RenderDepthOfField(ID3D11DeviceContext* context,
        const Engine::Graphics::PostProcessSettings& settings);
    // Camera motion blur (MotionBlurPS), the same shape as depth of field.
    void RenderMotionBlur(ID3D11DeviceContext* context,
        const Engine::Graphics::PostProcessSettings& settings);
    // Full-screen pass (scene t0, depth t2, the inputs) into the free history
    // target, copied back over the scene colour.
    void RenderSceneToScratch(ID3D11DeviceContext* context, ID3D11PixelShader* shader,
        const Engine::Graphics::PostProcessConstants& constants, ID3D11ShaderResourceView* input1,
        ID3D11ShaderResourceView* input3 = nullptr, ID3D11ShaderResourceView* input4 = nullptr);
    // Auto focus easing (DofFocusPS) into the next 1x1 focus target; returns
    // its view for depth of field.
    ID3D11ShaderResourceView* RenderDofFocus(ID3D11DeviceContext* context,
        const Engine::Graphics::PostProcessSettings& settings);
    // Creates the two history targets on first use (TAA, depth of field).
    void EnsureHistory(ID3D11DeviceContext* context);

    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_sceneColor;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_resolvedColor;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_accumulationColor;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_sceneRtv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_sceneSrv;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_resolvedRtv;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_accumulationRtv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_accumulationSrv;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_bloom;
    std::vector<Microsoft::WRL::ComPtr<ID3D11RenderTargetView>> m_bloomRtvs;
    std::vector<Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>> m_bloomSrvs;
    uint32_t m_bloomLevels = 0;
    // Auto exposure: log-luminance map, histogram, two 1x1 exposure targets
    // alternating frames (see Graphics/PostProcess.h).
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_exposureMapRtv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_exposureMapSrv;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_exposureHistogramRtv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_exposureHistogramSrv;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_exposureRtvs[2];
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_exposureSrvs[2];
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_exposureLuminanceShader;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_exposureHistogramShader;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_exposureAdaptShader;
    Engine::Graphics::ExposureState m_exposure;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> m_vertexShader;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_pixelShader;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_bloomDownsampleShader;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_bloomUpsampleShader;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> m_sampler;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_constants;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_depthDisabled;
    Microsoft::WRL::ComPtr<ID3D11BlendState> m_additiveBlend;
    // TAA history: two targets alternating frames, created on first use.
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_history[2];
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_historyRtv[2];
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_historySrv[2];
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_temporalShader;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_depthOfFieldShader;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_motionBlurShader;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_dofFocusShader;
    // Half-resolution depth of field: prefiltered scene, gather (half size),
    // blur per tile, the same dilated; created on first use.
    enum DofTarget : uint32_t { DofPrefilter, DofGather, DofTile, DofDilated, DofTargetCount };
    PassTarget m_dofTargets[DofTargetCount];
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_dofShaders[DofTargetCount];
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_dofCompositeShader;
    PassTarget m_flare; // a quarter of the scene, created on first use
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_flareShader;
    // Auto focus: two 1x1 targets alternating frames (r = eased focus distance).
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_focusRtvs[2];
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_focusSrvs[2];
    uint32_t m_focusIndex = 0;
    bool m_focusValid = false;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_sceneDepth;
    uint32_t m_historyIndex = 0;
    bool m_historyValid = false;
    uint32_t m_sampleCount = 1u;
    DXGI_FORMAT m_sceneFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
};
}
