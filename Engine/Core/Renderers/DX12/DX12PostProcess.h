#pragma once

#include "Core/Graphics/PostProcess.h"
#include <d3d12.h>
#include <wrl/client.h>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace Engine::Renderers
{
class DX12PostProcess
{
public:
    // samples > 1 renders the scene into a multisampled target (MSAA) that
    // Compose resolves before post-processing; unsupported counts are
    // lowered (SupportedSamples). width x height is the output; a smaller
    // render size (0 = the output) renders the scene into its own target,
    // which TAA upscales (temporal upscaling) or, without TAA, a bilinear
    // pass stretches to the output before bloom, exposure and compose.
    void Create(ID3D12Device* device, uint32_t width, uint32_t height, uint32_t samples = 1u,
        uint32_t renderWidth = 0u, uint32_t renderHeight = 0u);
    uint32_t GetSampleCount() const { return m_samples; }
    bool IsUpscaling() const { return m_sceneColorRender != nullptr; }
    // The highest count up to `samples` that the device supports for the
    // scene colour and depth formats.
    static uint32_t SupportedSamples(ID3D12Device* device, uint32_t samples);
    // Sample count of the scene target bound on a command list by BindScene
    // or RebindScene (1 after Compose). Pipelines pick a matching variant.
    static uint32_t BoundSceneSamples(const ID3D12GraphicsCommandList* commandList);
    // After Compose: the list now draws on the single-sample output.
    static void ResetBoundSceneSamples(const ID3D12GraphicsCommandList* commandList)
    { SetBoundSceneSamples(commandList, 1u); }
    void BindScene(ID3D12GraphicsCommandList* commandList,
        D3D12_CPU_DESCRIPTOR_HANDLE depth, const float clearColor[4]);
    void RebindScene(ID3D12GraphicsCommandList* commandList,
        D3D12_CPU_DESCRIPTOR_HANDLE depth);
    void ClearScene(ID3D12GraphicsCommandList* commandList,
        const float clearColor[4]);
    // Bloom passes leave the viewport and scissor at the full scene size,
    // which is what every caller has bound when composing.
    void Compose(ID3D12GraphicsCommandList* commandList,
        D3D12_CPU_DESCRIPTOR_HANDLE output);
    ID3D12Resource* GetSceneColor() const { return m_sceneColor.Get(); }
    // The target the scene draws into, for IGraphicsContext::CopySceneColor,
    // and with MSAA the single-sample one it is resolved into (else null).
    ID3D12Resource* GetSceneCopySource() const
    { return m_samples > 1u ? m_sceneColorMultisampled.Get() : SceneTarget(); }
    ID3D12Resource* GetSceneCopyResolve() const
    { return m_samples > 1u ? SceneTarget() : nullptr; }
    // Scene depth (typeless D32_FLOAT_S8X24, resting in DEPTH_WRITE) for
    // temporal anti-aliasing; null leaves TAA off. Set before Compose.
    void SetSceneDepth(ID3D12Resource* depth);

private:
    // Bloom chain from the scene; with a lens flare, also that (reading
    // exposure target `exposure`). Skips the upsampling without bloom.
    void RenderBloom(ID3D12GraphicsCommandList* commandList,
        const Engine::Graphics::PostProcessSettings& settings, uint32_t exposure);
    // Meters the scene; returns the exposure target it wrote.
    uint32_t RenderExposure(ID3D12GraphicsCommandList* commandList,
        const Engine::Graphics::PostProcessSettings& settings);
    D3D12_GPU_DESCRIPTOR_HANDLE SrvTable(uint32_t index) const;
    D3D12_CPU_DESCRIPTOR_HANDLE Rtv(uint32_t index) const;
    D3D12_CPU_DESCRIPTOR_HANDLE SrvSlot(uint32_t index) const;
    // TAA (TemporalResolvePS): blends the scene with its reprojected history
    // into the next history target and copies that into the scene colour,
    // so bloom, exposure and compose read it unchanged.
    void RenderTemporal(ID3D12GraphicsCommandList* commandList,
        const Engine::Graphics::PostProcessSettings& settings);
    // The shared shape of TAA, depth of field and motion blur: a full-screen
    // pass reading table `table` into history target `target`, copied over
    // the scene colour. The scene depth must already be in the pixel-shader
    // resource state (Compose moves it once for all of them).
    void RenderSceneToHistory(ID3D12GraphicsCommandList* commandList, ID3D12PipelineState* pipeline,
        uint32_t table, uint32_t target, const Engine::Graphics::PostProcessConstants& constants);
    // Auto focus easing (DofFocusPS) into the next 1x1 focus target; returns
    // the depth of field table that reads it.
    uint32_t RenderDofFocus(ID3D12GraphicsCommandList* commandList,
        const Engine::Graphics::PostProcessSettings& settings);
    // Camera motion blur (MotionBlurPS), the same shape as depth of field.
    void RenderMotionBlur(ID3D12GraphicsCommandList* commandList,
        const Engine::Graphics::PostProcessSettings& settings);
    // Creates the history targets on first use; (re)writes the temporal
    // tables' history and depth views.
    void PrepareTemporalResources();
    // Depth of field (DepthOfFieldPS) from the scene colour and depth into
    // the history target TAA no longer needs this frame, copied back over
    // the scene colour. Needs single-sample depth.
    void RenderDepthOfField(ID3D12GraphicsCommandList* commandList,
        const Engine::Graphics::PostProcessSettings& settings);
    // The same at half resolution (DofPrefilterPS .. DofGatherPS), composited
    // over the scene; `focus` is the focus target to read.
    void RenderHalfDepthOfField(ID3D12GraphicsCommandList* commandList,
        const Engine::Graphics::PostProcessSettings& settings, uint32_t focus);
    // One full-screen pass into its own target, which rests in the
    // pixel-shader resource state.
    void DrawPass(ID3D12GraphicsCommandList* commandList, ID3D12PipelineState* pipeline,
        ID3D12Resource* target, uint32_t rtv, uint32_t width, uint32_t height, uint32_t table,
        const Engine::Graphics::PostProcessConstants& constants);
    // Points the next compose tables at this frame's lens dirt texture.
    void UpdateLensDirt(const Engine::Graphics::PostProcessSettings& settings);
    void DescribeLensDirt(uint32_t slot);
    // Stretches the render-size scene into m_sceneColor (UpscalePS).
    void RenderUpscale(ID3D12GraphicsCommandList* commandList);
    // The single-sample target the scene renders into (or MSAA resolves
    // into): m_sceneColorRender when upscaling, else m_sceneColor.
    ID3D12Resource* SceneTarget() const
    { return m_sceneColorRender ? m_sceneColorRender.Get() : m_sceneColor.Get(); }
    static void SetBoundSceneSamples(const ID3D12GraphicsCommandList* commandList, uint32_t samples);

    // Single-sample scene colour that every post pass reads (SRV 0). With
    // MSAA the scene renders into m_sceneColorMultisampled (RTV 0, resting in
    // the resolve-source state) and Compose resolves it into m_sceneColor.
    Microsoft::WRL::ComPtr<ID3D12Resource> m_sceneColor;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_sceneColorMultisampled;
    // Render-size scene colour when the render size is below the output
    // (pixel-shader resource state between frames); null otherwise.
    Microsoft::WRL::ComPtr<ID3D12Resource> m_sceneColorRender;
    uint32_t m_samples = 1u;
    // Half-resolution bloom mip chain; every level rests in the pixel-shader
    // resource state between passes.
    Microsoft::WRL::ComPtr<ID3D12Resource> m_bloom;
    // Auto exposure (Graphics/PostProcess.h): log-luminance map, histogram
    // and two 1x1 exposure targets alternating frames; all rest in the
    // pixel-shader resource state between passes.
    Microsoft::WRL::ComPtr<ID3D12Resource> m_exposureMap;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_exposureHistogram;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_exposure[2];
    Engine::Graphics::ExposureState m_exposureState;
    // RTVs: [0] scene, [1 + level] bloom levels, then exposure map,
    // histogram, exposure 0 and 1 (ExposureRtv).
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_rtvHeap;
    // SRVs: [0] scene, [1 + level] bloom levels, four nulls. A table at
    // index i exposes (t0 .. t4) = entries i..i + 4: the pass reading
    // bloom level k uses 1 + k. Exposure and compose tables follow
    // (ExposureTable).
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_srvHeap;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> m_rootSignature;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_pipeline;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_bloomDownsamplePipeline;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_bloomUpsamplePipeline;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_exposureLuminancePipeline;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_exposureHistogramPipeline;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_exposureAdaptPipeline;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_temporalPipeline;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_depthOfFieldPipeline;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_motionBlurPipeline;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_dofFocusPipeline;
    // Auto focus: two 1x1 targets alternating frames (r = eased focus
    // distance), resting in the pixel-shader resource state.
    Microsoft::WRL::ComPtr<ID3D12Resource> m_focus[2];
    uint32_t m_focusIndex = 0;
    bool m_focusValid = false;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_upscalePipeline;
    // Half-resolution depth of field targets: prefiltered scene, gather (half
    // size), blur per tile, the same dilated; created on first use.
    enum DofTarget : uint32_t { DofPrefilter, DofGather, DofTile, DofDilated, DofTargetCount };
    Microsoft::WRL::ComPtr<ID3D12Resource> m_dofImages[DofTargetCount];
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_dofPipelines[DofTargetCount];
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_dofCompositePipeline;
    // Lens flare target, a quarter of the scene.
    Microsoft::WRL::ComPtr<ID3D12Resource> m_flare;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_flarePipeline;
    // A new lens dirt texture goes into the next slot's compose tables, as
    // frames in flight still read the others.
    static constexpr uint32_t LensDirtSlots = 4;
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> m_lensDirt[LensDirtSlots];
    uint32_t m_lensDirtSlot = 0;
    // TAA history, two targets alternating frames (pixel-shader resource
    // state between passes); created on first use.
    Microsoft::WRL::ComPtr<ID3D12Resource> m_history[2];
    Microsoft::WRL::ComPtr<ID3D12Device> m_device;
    ID3D12Resource* m_sceneDepth = nullptr;
    ID3D12Resource* m_describedDepth = nullptr;
    uint32_t m_historyIndex = 0;
    bool m_historyValid = false;
    uint32_t m_rtvStride = 0;
    uint32_t m_srvStride = 0;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    uint32_t m_renderWidth = 0;
    uint32_t m_renderHeight = 0;
    uint32_t m_bloomLevels = 0;
};
}
