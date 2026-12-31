#include "pch.h"
#if defined(ENGINE_WEBGPU_ENABLED)
#include "Core/Renderers/WebGPU/WebGPUPostProcess.h"

namespace Engine::Renderers
{
using namespace Engine::Graphics;

namespace
{
constexpr wgpu::TextureFormat Hdr = WebGPUDevice::SceneFormat;
// The exposure and the focus distance are kept exactly from frame to frame.
constexpr wgpu::TextureFormat Exact = wgpu::TextureFormat::RGBA32Float;

std::string ShaderText(const char* entry, IShaderCompiler::CompileProfile profile)
{
    WebGPUShaderCompiler compiler;
    const auto shader = compiler.CompileFromFile(std::string(ENGINE_SHADERS_PATH) + "PostProcess/PostProcess.hlsl", entry, profile);
    if (!shader) throw std::runtime_error(compiler.GetLastError());
    return { static_cast<const char*>(shader->GetBytecode()), shader->GetBytecodeSize() };
}
}

WebGPUPostProcess::Target WebGPUPostProcess::MakeTarget(uint32_t width, uint32_t height, wgpu::TextureFormat format,
    uint32_t levels) const
{
    wgpu::TextureDescriptor description{};
    description.size = { width, height, 1 };
    description.format = format;
    description.mipLevelCount = levels;
    description.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding |
        wgpu::TextureUsage::CopySrc | wgpu::TextureUsage::CopyDst;
    Target target;
    target.texture = m_frame->device.device.CreateTexture(&description);
    wgpu::TextureViewDescriptor view{};
    view.mipLevelCount = 1;
    target.view = target.texture.CreateView(&view);
    return target;
}

WebGPUPostProcess::Pass WebGPUPostProcess::MakePass(const char* entry, wgpu::TextureFormat format, bool additive,
    bool depthStencil) const
{
    WebGPUDevice& device = m_frame->device;
    static const std::string vertexText = ShaderText("VSMain", IShaderCompiler::CompileProfile::VS_5_0);
    // Named by pass in the build, not by entry point (cmake/Shaders.cmake).
    const std::string text = ShaderText(entry, IShaderCompiler::CompileProfile::PS_5_0);
    Pass pass;
    pass.layout = device.GroupLayout(0, ParseWebGPUBindings(text, wgpu::ShaderStage::Fragment));
    const auto nothing = device.GroupLayout(1, {});
    const wgpu::BindGroupLayout groups[] = { pass.layout->layout, nothing->layout, device.constantsLayout };
    wgpu::PipelineLayoutDescriptor layout{};
    layout.bindGroupLayoutCount = std::size(groups);
    layout.bindGroupLayouts = groups;

    wgpu::BlendState blend{};
    blend.color = blend.alpha = { wgpu::BlendOperation::Add, wgpu::BlendFactor::One, wgpu::BlendFactor::One };
    wgpu::ColorTargetState color{};
    color.format = format;
    color.blend = additive ? &blend : nullptr;
    wgpu::FragmentState fragment{};
    fragment.module = CreateWebGPUShaderModule(device, text);
    fragment.entryPoint = "PSMain";
    fragment.targetCount = 1;
    fragment.targets = &color;
    wgpu::DepthStencilState depth{};
    depth.format = device.depthFormat;
    depth.depthWriteEnabled = wgpu::OptionalBool::False;
    depth.depthCompare = wgpu::CompareFunction::Always;
    wgpu::RenderPipelineDescriptor description{};
    description.layout = device.device.CreatePipelineLayout(&layout);
    description.vertex.module = CreateWebGPUShaderModule(device, vertexText);
    description.vertex.entryPoint = "VSMain";
    description.fragment = &fragment;
    description.depthStencil = depthStencil ? &depth : nullptr;
    pass.pipeline = device.device.CreateRenderPipeline(&description);
    return pass;
}

void WebGPUPostProcess::Init(WebGPUFrame& frame, uint32_t width, uint32_t height)
{
    m_frame = &frame;
    m_compose = MakePass("PSMain", frame.device.surfaceFormat, false, true);
    m_bloomDown = MakePass("BloomDown", Hdr);
    m_bloomUp = MakePass("BloomUp", Hdr, true);
    m_flarePass = MakePass("LensFlare", Hdr);
    m_luminance = MakePass("ExposureLuminance", Hdr);
    m_histogramPass = MakePass("ExposureHistogram", Hdr);
    m_adapt = MakePass("ExposureAdapt", Exact);
    m_temporal = MakePass("Temporal", Hdr);
    m_dofFull = MakePass("DepthOfField", Hdr);
    m_dofFocus = MakePass("DofFocus", Exact);
    m_dofPasses[DofPrefilter] = MakePass("DofPrefilter", Hdr);
    m_dofPasses[DofTile] = MakePass("DofTile", Hdr);
    m_dofPasses[DofDilated] = MakePass("DofDilate", Hdr);
    m_dofPasses[DofGather] = MakePass("DofGather", Hdr);
    m_dofComposite = MakePass("DofComposite", Hdr);
    m_motionBlur = MakePass("MotionBlur", Hdr);
    m_exposureMap = MakeTarget(ExposureMapWidth, ExposureMapHeight, Hdr);
    m_exposureHistogram = MakeTarget(ExposureBins, 1, Hdr);
    for (uint32_t index = 0; index < 2; ++index)
    {
        m_exposure[index] = MakeTarget(1, 1, Exact);
        m_focus[index] = MakeTarget(1, 1, Exact);
    }
    Resize(width, height);
}

void WebGPUPostProcess::Resize(uint32_t width, uint32_t height)
{
    if (!m_frame || !width || !height || (width == m_width && height == m_height)) return;
    m_width = width;
    m_height = height;
    m_scene = MakeTarget(width, height, Hdr);
    m_depth = MakeTarget(width, height, m_frame->device.depthFormat);
    wgpu::TextureViewDescriptor depthOnly{};
    depthOnly.aspect = wgpu::TextureAspect::DepthOnly;
    m_depthRead = m_depth.texture.CreateView(&depthOnly);
    for (Target& history : m_history) history = MakeTarget(width, height, Hdr);
    m_bloomLevels = BloomLevelCount(width, height);
    m_bloom = MakeTarget(BloomLevelExtent(width, 0), BloomLevelExtent(height, 0), Hdr, m_bloomLevels);
    for (uint32_t level = 0; level < m_bloomLevels; ++level)
    {
        wgpu::TextureViewDescriptor view{};
        view.baseMipLevel = level;
        view.mipLevelCount = 1;
        m_bloomViews[level] = m_bloom.texture.CreateView(&view);
    }
    m_flare = MakeTarget(LensFlareExtent(width), LensFlareExtent(height), Hdr);
    m_dof[DofPrefilter] = MakeTarget(DofHalfExtent(width), DofHalfExtent(height), Hdr);
    m_dof[DofGather] = MakeTarget(DofHalfExtent(width), DofHalfExtent(height), Hdr);
    m_dof[DofTile] = MakeTarget(DofTileExtent(width), DofTileExtent(height), Hdr);
    m_dof[DofDilated] = MakeTarget(DofTileExtent(width), DofTileExtent(height), Hdr);
    m_historyValid = m_focusValid = false;
    m_exposureState.Reset();
    m_frame->sceneColor = m_scene.texture;
    m_frame->sceneDepth = m_depth.texture;
}

void WebGPUPostProcess::BeginScene(const float clearColor[4])
{
    WebGPUFrame::Views views;
    views.color = m_scene.view;
    views.depth = m_depth.view;
    views.width = m_width;
    views.height = m_height;
    views.clearColor = { clearColor[0], clearColor[1], clearColor[2], clearColor[3] };
    views.clearDepth = Depth::ClearValue;
    m_frame->SetTarget(views);
}

void WebGPUPostProcess::DrawInto(wgpu::RenderPassEncoder& encoder, const Pass& pass, const Images& images,
    const PostProcessConstants& constants)
{
    WebGPUDevice& device = m_frame->device;
    std::vector<wgpu::BindGroupEntry> entries;
    for (const WebGPUBinding& binding : pass.layout->bindings)
    {
        wgpu::BindGroupEntry entry{};
        entry.binding = binding.binding;
        const wgpu::TextureView* const views[] = { &images.source, nullptr, &images.second, &images.third,
            &images.fourth, &images.fifth };
        if (binding.kind == WebGPUBinding::Kind::Sampler) entry.sampler = device.clampSampler;
        else
        {
            const wgpu::TextureView* view = binding.binding < std::size(views) ? views[binding.binding] : nullptr;
            entry.textureView = view && *view ? *view : device.white;
        }
        entries.push_back(entry);
    }
    wgpu::BindGroupDescriptor description{};
    description.layout = pass.layout->layout;
    description.entryCount = entries.size();
    description.entries = entries.data();
    const auto values = device.PushConstants(&constants, sizeof(constants));
    encoder.SetPipeline(pass.pipeline);
    encoder.SetBindGroup(0, device.device.CreateBindGroup(&description));
    encoder.SetBindGroup(1, device.nothing);
    encoder.SetBindGroup(2, values.group, 1, &values.offset);
    encoder.Draw(3);
}

void WebGPUPostProcess::Draw(const Pass& pass, const wgpu::TextureView& target, const Images& images,
    const PostProcessConstants& constants, bool load)
{
    wgpu::RenderPassColorAttachment color{};
    color.view = target;
    color.loadOp = load ? wgpu::LoadOp::Load : wgpu::LoadOp::Clear;
    color.storeOp = wgpu::StoreOp::Store;
    wgpu::RenderPassDescriptor description{};
    description.colorAttachmentCount = 1;
    description.colorAttachments = &color;
    wgpu::RenderPassEncoder encoder = m_frame->encoder.BeginRenderPass(&description);
    DrawInto(encoder, pass, images, constants);
    encoder.End();
}

void WebGPUPostProcess::DrawOverScene(const Pass& pass, uint32_t history, Images images, const PostProcessConstants& constants)
{
    images.source = m_scene.view;
    Draw(pass, m_history[history].view, images, constants);
    wgpu::TexelCopyTextureInfo from{}, to{};
    from.texture = m_history[history].texture;
    to.texture = m_scene.texture;
    const wgpu::Extent3D extent{ m_width, m_height, 1 };
    m_frame->encoder.CopyTextureToTexture(&from, &to, &extent);
}

uint32_t WebGPUPostProcess::RenderExposure(const PostProcessSettings& settings)
{
    const ExposureFrame frame = m_exposureState.Next();
    const auto constants = MakeExposureConstants(settings, frame.deltaSeconds, frame.history);
    Draw(m_luminance, m_exposureMap.view, { m_scene.view }, constants);
    Draw(m_histogramPass, m_exposureHistogram.view, { m_exposureMap.view }, constants);
    Draw(m_adapt, m_exposure[frame.target].view, { m_exposureHistogram.view, m_exposure[1u - frame.target].view }, constants);
    return frame.target;
}

void WebGPUPostProcess::RenderBloom(const PostProcessSettings& settings, uint32_t exposure)
{
    const auto constants = [&](uint32_t level)
    { return MakeBloomPassConstants(BloomLevelExtent(m_width, level), BloomLevelExtent(m_height, level)); };
    Draw(m_bloomDown, m_bloomViews[0], { m_scene.view }, MakeBloomPassConstants(m_width, m_height));
    for (uint32_t level = 1; level < m_bloomLevels; ++level)
        Draw(m_bloomDown, m_bloomViews[level], { m_bloomViews[level - 1] }, constants(level - 1));
    if (LensFlareActive(settings))
        Draw(m_flarePass, m_flare.view, { m_bloomViews[LensFlareLevel(m_height, m_bloomLevels, LensFlareGhostRows)],
            m_bloomViews[LensFlareLevel(m_height, m_bloomLevels, LensFlareHaloRows)], m_exposure[exposure].view },
            MakeLensFlareConstants(settings));
    if (settings.bloomIntensity <= 0.f) return;
    for (uint32_t level = m_bloomLevels; level-- > 1;)
        Draw(m_bloomUp, m_bloomViews[level - 1], { m_bloomViews[level] }, constants(level), true);
}

void WebGPUPostProcess::RenderDepthOfField(const PostProcessSettings& settings)
{
    if (DepthOfFieldAutoFocus(settings))
    {
        const uint32_t target = 1u - m_focusIndex;
        Draw(m_dofFocus, m_focus[target].view, { m_scene.view, m_focus[m_focusIndex].view, m_depthRead },
            MakeDofFocusConstants(settings, m_focusValid));
        m_focusIndex = target;
        m_focusValid = true;
    }
    else m_focusValid = false;
    const auto constants = MakeDepthOfFieldConstants(settings);
    const wgpu::TextureView& focus = m_focus[m_focusIndex].view;
    // The temporal pass reads m_historyIndex next frame; the other image is free.
    const uint32_t free = 1u - m_historyIndex;
    if (!settings.dofHalfResolution)
    {
        DrawOverScene(m_dofFull, free, { {}, focus, m_depthRead }, constants);
        return;
    }
    Draw(m_dofPasses[DofPrefilter], m_dof[DofPrefilter].view, { m_scene.view, focus, m_depthRead }, constants);
    Draw(m_dofPasses[DofTile], m_dof[DofTile].view, { m_dof[DofPrefilter].view }, constants);
    Draw(m_dofPasses[DofDilated], m_dof[DofDilated].view, { m_dof[DofTile].view }, MakeDofDilateConstants(settings, m_height));
    Draw(m_dofPasses[DofGather], m_dof[DofGather].view, { m_dof[DofPrefilter].view, m_dof[DofDilated].view }, constants);
    DrawOverScene(m_dofComposite, free, { {}, m_dof[DofGather].view, m_depthRead, m_dof[DofPrefilter].view, focus }, constants);
}

void WebGPUPostProcess::Compose(const wgpu::TextureView& output, uint32_t width, uint32_t height, const float clearColor[4])
{
    m_frame->FinishTarget();
    PostProcessSettings settings = GetPostProcessSettings();
    if (settings.taa)
    {
        const uint32_t target = 1u - m_historyIndex;
        DrawOverScene(m_temporal, target, { {}, m_history[m_historyIndex].view, m_depthRead },
            MakeTemporalConstants(settings, m_historyValid));
        m_historyIndex = target;
        m_historyValid = true;
    }
    else m_historyValid = false;
    if (DepthOfFieldActive(settings)) RenderDepthOfField(settings);
    else m_focusValid = false;
    if (MotionBlurActive(settings))
        DrawOverScene(m_motionBlur, 1u - m_historyIndex, { {}, m_focus[0].view, m_depthRead },
            MakeMotionBlurConstants(settings, m_height));
    // Exposure first: the lens flare measures its threshold against it.
    uint32_t exposure = 0;
    if (settings.autoExposure) exposure = RenderExposure(settings);
    else m_exposureState.Reset();
    if (settings.bloomIntensity > 0.f || LensFlareActive(settings)) RenderBloom(settings, exposure);

    if (settings.lensDirtTexture) m_lensDirt = settings.lensDirtTexture;
    if (m_outputWidth != width || m_outputHeight != height)
    {
        m_outputDepth = MakeTarget(width, height, m_frame->device.depthFormat);
        m_outputWidth = width;
        m_outputHeight = height;
    }
    WebGPUFrame::Views views;
    views.color = output;
    views.depth = m_outputDepth.view;
    views.width = width;
    views.height = height;
    views.clearColor = { clearColor[0], clearColor[1], clearColor[2], clearColor[3] };
    views.clearDepth = Depth::ClearValue;
    views.target = WebGPUTarget::Output;
    m_frame->SetTarget(views);
    const auto* dirt = static_cast<const WebGPUTexture*>(m_lensDirt.get());
    if (auto* pass = m_frame->Pass())
        DrawInto(*pass, m_compose, { m_scene.view, m_bloomViews[0], m_exposure[exposure].view,
            dirt ? dirt->View() : wgpu::TextureView{}, m_flare.view }, MakeComposeConstants(settings, m_bloomLevels));
}
}
#endif
