#pragma once
#if defined(ENGINE_WEBGPU_ENABLED)
#include "Core/Graphics/PostProcess.h"
#include "Core/Renderers/WebGPU/WebGPUGraphicsContext.h"
#include <array>

namespace Engine::Renderers
{
// The scene's HDR target and the passes from it to the window (Shaders/PostProcess), as
// VulkanPostProcess.
class WebGPUPostProcess
{
public:
    // Throws when a shader is missing.
    void Init(WebGPUFrame& frame, uint32_t width, uint32_t height);
    void Resize(uint32_t width, uint32_t height);
    void BeginScene(const float clearColor[4]);
    // Ends the scene, runs the passes and leaves `output` as the target, for the UI on top.
    void Compose(const wgpu::TextureView& output, uint32_t width, uint32_t height, const float clearColor[4]);

private:
    struct Target { wgpu::Texture texture; wgpu::TextureView view; };
    struct Pass
    {
        wgpu::RenderPipeline pipeline;
        std::shared_ptr<const WebGPUGroupLayout> layout;
    };
    // Images at the numbers the shader declares: 0, 2, 3, 4, 5 (1 is the sampler).
    struct Images { wgpu::TextureView source, second, third, fourth, fifth; };

    Target MakeTarget(uint32_t width, uint32_t height, wgpu::TextureFormat format, uint32_t levels = 1) const;
    Pass MakePass(const char* entry, wgpu::TextureFormat format, bool additive = false, bool depthStencil = false) const;
    void Draw(const Pass& pass, const wgpu::TextureView& target, const Images& images,
        const Engine::Graphics::PostProcessConstants& constants, bool load = false);
    void DrawInto(wgpu::RenderPassEncoder& encoder, const Pass& pass, const Images& images,
        const Engine::Graphics::PostProcessConstants& constants);
    // A pass over the scene into the free history image, copied back over the scene.
    void DrawOverScene(const Pass& pass, uint32_t history, Images images, const Engine::Graphics::PostProcessConstants& constants);
    uint32_t RenderExposure(const Engine::Graphics::PostProcessSettings& settings);
    void RenderBloom(const Engine::Graphics::PostProcessSettings& settings, uint32_t exposure);
    void RenderDepthOfField(const Engine::Graphics::PostProcessSettings& settings);

    WebGPUFrame* m_frame = nullptr;
    uint32_t m_width = 0, m_height = 0;
    Target m_scene, m_depth, m_bloom, m_flare, m_exposureMap, m_exposureHistogram;
    wgpu::TextureView m_depthRead;
    std::array<Target, 2> m_history, m_exposure, m_focus;
    std::array<wgpu::TextureView, Engine::Graphics::MaxBloomLevels> m_bloomViews;
    uint32_t m_bloomLevels = 0;
    enum DofTarget : uint32_t { DofPrefilter, DofGather, DofTile, DofDilated, DofTargetCount };
    std::array<Target, DofTargetCount> m_dof;
    // For the output pass: the UI's pipelines expect a depth-stencil target.
    Target m_outputDepth;
    uint32_t m_outputWidth = 0, m_outputHeight = 0;
    Pass m_compose, m_bloomDown, m_bloomUp, m_flarePass, m_luminance, m_histogramPass, m_adapt, m_temporal, m_dofFull,
        m_dofFocus, m_dofComposite, m_motionBlur;
    std::array<Pass, DofTargetCount> m_dofPasses;
    Engine::Graphics::ExposureState m_exposureState;
    uint32_t m_historyIndex = 0, m_focusIndex = 0;
    bool m_historyValid = false, m_focusValid = false;
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> m_lensDirt;
};
}
#endif
