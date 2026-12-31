#include "pch.h"
#if defined(ENGINE_WEBGPU_ENABLED)
#include "Core/Platform/WindowThread.h"
#include "Core/Renderers/WebGPU/WebGPUPipeline.h"
#include <chrono>
#include <filesystem>
#include <fstream>

#ifndef ENGINE_WEBGPU_SHADER_PATH
#define ENGINE_WEBGPU_SHADER_PATH "WebGPUShaders/"
#endif
#ifndef ENGINE_ASSETS_PATH
#define ENGINE_ASSETS_PATH "Engine/Core/Assets/"
#endif

namespace Engine::Renderers
{
using Engine::Graphics::IPipelineStateBuilder;

namespace
{
// D3D12_BLEND order of the engine's interface, as VulkanPipelineStateBuilder.
wgpu::BlendFactor Blend(int mode)
{
    constexpr wgpu::BlendFactor factors[] = { wgpu::BlendFactor::Zero, wgpu::BlendFactor::One, wgpu::BlendFactor::Src,
        wgpu::BlendFactor::OneMinusSrc, wgpu::BlendFactor::SrcAlpha, wgpu::BlendFactor::OneMinusSrcAlpha,
        wgpu::BlendFactor::DstAlpha, wgpu::BlendFactor::OneMinusDstAlpha, wgpu::BlendFactor::Dst,
        wgpu::BlendFactor::OneMinusDst };
    return mode >= 0 && mode < int(std::size(factors)) ? factors[mode] : wgpu::BlendFactor::One;
}

wgpu::BlendOperation BlendOp(int op)
{
    constexpr wgpu::BlendOperation operations[] = { wgpu::BlendOperation::Add, wgpu::BlendOperation::Subtract,
        wgpu::BlendOperation::ReverseSubtract, wgpu::BlendOperation::Min, wgpu::BlendOperation::Max };
    return operations[std::clamp(op, 0, 4)];
}

wgpu::CompareFunction Compare(int function)
{
    constexpr wgpu::CompareFunction functions[] = { wgpu::CompareFunction::Never, wgpu::CompareFunction::Less,
        wgpu::CompareFunction::Equal, wgpu::CompareFunction::LessEqual, wgpu::CompareFunction::Greater,
        wgpu::CompareFunction::NotEqual, wgpu::CompareFunction::GreaterEqual, wgpu::CompareFunction::Always };
    return functions[std::clamp(function, 0, 7)];
}

wgpu::StencilOperation StencilOp(int op)
{
    constexpr wgpu::StencilOperation operations[] = { wgpu::StencilOperation::Keep, wgpu::StencilOperation::Zero,
        wgpu::StencilOperation::Replace, wgpu::StencilOperation::IncrementClamp, wgpu::StencilOperation::DecrementClamp,
        wgpu::StencilOperation::Invert, wgpu::StencilOperation::IncrementWrap, wgpu::StencilOperation::DecrementWrap };
    return op >= 0 && op < int(std::size(operations)) ? operations[op] : wgpu::StencilOperation::Keep;
}
}

// The same names as the Vulkan shaders (VulkanShaderCompiler, cmake/Shaders.cmake).
std::unique_ptr<Engine::Graphics::IShader> WebGPUShaderCompiler::CompileFromFile(const std::string& filePath,
    const char* entryPoint, CompileProfile profile)
{
    namespace fs = std::filesystem;
    m_lastError.clear();
    const char* stage = profile == CompileProfile::VS_5_0 ? "VS" : profile == CompileProfile::PS_5_0 ? "PS" : "CS";
    const std::string defaultEntry = std::string(stage) + "Main";
    const std::string suffix = (entryPoint && entryPoint != defaultEntry ? "." + std::string(entryPoint) : std::string{}) +
        "." + stage + ".wgsl";
    const fs::path source = fs::absolute(filePath).lexically_normal();
    fs::path relative = source.stem().string() + suffix;
    for (const auto& [root, name] : { std::pair{ fs::path(ENGINE_ASSETS_PATH), "Materials/Engine" },
        std::pair{ fs::path("Assets"), "Materials/Project" } })
    {
        const fs::path inside = source.lexically_relative(fs::absolute(root).lexically_normal());
        if (inside.empty() || *inside.begin() == "..") continue;
        relative = fs::path(name) / (inside.generic_string() + suffix);
        break;
    }
    fs::path file = fs::path("WebGPUShaders") / relative;
    if (!fs::is_regular_file(file)) file = fs::path(ENGINE_WEBGPU_SHADER_PATH) / relative;
    std::ifstream stream(file, std::ios::binary);
    std::string text{ std::istreambuf_iterator<char>(stream), {} };
    if (text.empty())
    {
        m_lastError = "WebGPU shader not found: " + file.string();
        return nullptr;
    }
    constexpr std::string_view unavailable = "// NOT AVAILABLE: ";
    if (text.compare(0, unavailable.size(), unavailable) == 0)
    {
        m_lastError = relative.generic_string() + " cannot be used with WebGPU: " + text.substr(unavailable.size());
        return nullptr;
    }
    return std::make_unique<WebGPUShader>(std::move(text));
}

wgpu::ShaderModule CreateWebGPUShaderModule(const WebGPUDevice& device, const std::string& wgsl)
{
    wgpu::ShaderSourceWGSL source{};
    source.code = std::string_view(wgsl);
    wgpu::ShaderModuleDescriptor description{};
    description.nextInChain = &source;
    return device.device.CreateShaderModule(&description);
}

WebGPUPipelineState::WebGPUPipelineState(WebGPUDevice& device, Description description)
    : m_device(device), m_description(std::move(description))
{
    std::vector<WebGPUBinding> bindings = m_description.vertex->bindings;
    const auto& pixel = m_description.pixel->bindings;
    bindings.insert(bindings.end(), pixel.begin(), pixel.end());
    m_material = device.GroupLayout(0, bindings);
    m_draw = device.GroupLayout(1, bindings);
    const wgpu::BindGroupLayout groups[] = { m_material->layout, m_draw->layout, device.constantsLayout };
    wgpu::PipelineLayoutDescriptor layout{};
    layout.bindGroupLayoutCount = std::size(groups);
    layout.bindGroupLayouts = groups;
    Engine::Core::RunOnWindowThread([&] { m_layout = device.device.CreatePipelineLayout(&layout); });
}

WebGPUPipelineState::~WebGPUPipelineState()
{
    Engine::Core::RunLaterOnWindowThread([layout = std::move(m_layout), pipelines = std::move(m_pipelines)]() mutable
        { layout = nullptr; pipelines = {}; });
}

const wgpu::RenderPipeline& WebGPUPipelineState::Pipeline(WebGPUTarget target) const
{
    wgpu::RenderPipeline& pipeline = m_pipelines[size_t(target)];
    if (pipeline) return pipeline;
    const Description& state = m_description;
    std::vector<uint64_t> key{ uint64_t(target), state.vertex->identity, state.pixel->identity,
        m_material->identity, m_draw->identity, uint64_t(state.topology), uint64_t(state.frontFace),
        uint64_t(state.cullBack) | uint64_t(state.depth) << 1 | uint64_t(state.depthWrite) << 2 |
            uint64_t(state.stencil) << 3 | uint64_t(state.blend) << 4,
        uint64_t(state.depthCompare), uint64_t(state.colorWriteMask) };
    if (state.blend)
        for (const wgpu::BlendComponent& part : { state.blendState.color, state.blendState.alpha })
            key.insert(key.end(), { uint64_t(part.operation), uint64_t(part.srcFactor), uint64_t(part.dstFactor) });
    if (state.stencil)
        key.insert(key.end(), { uint64_t(state.stencilFace.compare), uint64_t(state.stencilFace.failOp),
            uint64_t(state.stencilFace.depthFailOp), uint64_t(state.stencilFace.passOp),
            uint64_t(state.stencilReadMask), uint64_t(state.stencilWriteMask) });
    for (const VertexBuffer& buffer : state.vertexBuffers)
    {
        key.insert(key.end(), { uint64_t(buffer.stride), uint64_t(buffer.perInstance), buffer.attributes.size() });
        for (const wgpu::VertexAttribute& attribute : buffer.attributes)
            key.insert(key.end(), { uint64_t(attribute.format), attribute.offset, attribute.shaderLocation });
    }
    pipeline = m_device.FindPipeline(key, [&] { return Make(target); });
    return pipeline;
}

wgpu::RenderPipeline WebGPUPipelineState::Make(WebGPUTarget target) const
{
    const auto start = std::chrono::steady_clock::now();
    const Description& state = m_description;

    std::vector<wgpu::VertexBufferLayout> buffers(state.vertexBuffers.size());
    for (size_t slot = 0; slot < buffers.size(); ++slot)
    {
        const VertexBuffer& from = state.vertexBuffers[slot];
        if (from.attributes.empty()) continue;   // an unused slot
        size_t taken = 0;   // in the order of their locations, see FitWebGPUShader
        while (taken < from.attributes.size() && from.attributes[taken].shaderLocation < m_device.attributeLimit) ++taken;
        buffers[slot].arrayStride = from.stride;
        buffers[slot].stepMode = from.perInstance ? wgpu::VertexStepMode::Instance : wgpu::VertexStepMode::Vertex;
        buffers[slot].attributeCount = taken;
        buffers[slot].attributes = from.attributes.data();
    }
    wgpu::ColorTargetState color{};
    color.format = target == WebGPUTarget::Output ? m_device.surfaceFormat : WebGPUDevice::SceneFormat;
    color.blend = state.blend ? &state.blendState : nullptr;
    color.writeMask = static_cast<wgpu::ColorWriteMask>(state.colorWriteMask & 0xfu);
    wgpu::FragmentState fragment{};
    for (WebGPUProgram* program : { state.vertex.get(), state.pixel.get() })
        if (!program->module) program->module = CreateWebGPUShaderModule(m_device, program->text);
    fragment.module = state.pixel->module;
    fragment.entryPoint = "PSMain";
    // Into a shadow map the pixel shader still runs, to cut out leaves; its colour goes nowhere.
    fragment.targetCount = target == WebGPUTarget::DepthOnly ? 0 : 1;
    fragment.targets = &color;

    wgpu::DepthStencilState depth{};
    depth.format = target == WebGPUTarget::DepthOnly ? wgpu::TextureFormat::Depth32Float : m_device.depthFormat;
    depth.depthWriteEnabled = state.depth && state.depthWrite ? wgpu::OptionalBool::True : wgpu::OptionalBool::False;
    depth.depthCompare = state.depth ? state.depthCompare : wgpu::CompareFunction::Always;
    if (state.stencil && target != WebGPUTarget::DepthOnly)
    {
        depth.stencilFront = depth.stencilBack = state.stencilFace;
        depth.stencilReadMask = state.stencilReadMask;
        depth.stencilWriteMask = state.stencilWriteMask;
    }

    wgpu::RenderPipelineDescriptor description{};
    description.layout = m_layout;
    description.vertex.module = state.vertex->module;
    description.vertex.entryPoint = "VSMain";
    description.vertex.bufferCount = buffers.size();
    description.vertex.buffers = buffers.data();
    description.primitive.topology = state.topology;
    if (state.topology == wgpu::PrimitiveTopology::LineStrip || state.topology == wgpu::PrimitiveTopology::TriangleStrip)
        description.primitive.stripIndexFormat = wgpu::IndexFormat::Uint32;
    description.primitive.frontFace = state.frontFace;
    description.primitive.cullMode = state.cullBack ? wgpu::CullMode::Back : wgpu::CullMode::None;
    description.depthStencil = &depth;
    description.fragment = &fragment;
    wgpu::RenderPipeline pipeline = m_device.device.CreateRenderPipeline(&description);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    if (seconds > 0.5)
    {
        char text[128];
        std::snprintf(text, sizeof(text), "Compiled a pixel shader of %zu KB in %.1f s.", state.pixel->text.size() / 1024, seconds);
        WebGPULog(text);
    }
    return pipeline;
}

WebGPUComputePipeline::WebGPUComputePipeline(WebGPUDevice& device, std::shared_ptr<WebGPUProgram> program)
    : m_device(device), m_program(std::move(program)), m_resources(device.GroupLayout(0, m_program->bindings))
{
}

WebGPUComputePipeline::~WebGPUComputePipeline()
{
    if (m_pipeline)
        Engine::Core::RunLaterOnWindowThread([held = std::move(m_pipeline)]() mutable { held = nullptr; });
}

const wgpu::ComputePipeline& WebGPUComputePipeline::Pipeline() const
{
    if (m_pipeline) return m_pipeline;
    if (!m_program->module) m_program->module = CreateWebGPUShaderModule(m_device, m_program->text);
    const wgpu::BindGroupLayout groups[] = { m_resources->layout, m_device.GroupLayout(1, {})->layout, m_device.constantsLayout };
    wgpu::PipelineLayoutDescriptor layout{};
    layout.bindGroupLayoutCount = std::size(groups);
    layout.bindGroupLayouts = groups;
    wgpu::ComputePipelineDescriptor description{};
    description.layout = m_device.device.CreatePipelineLayout(&layout);
    description.compute.module = m_program->module;
    description.compute.entryPoint = "main";
    return m_pipeline = m_device.device.CreateComputePipeline(&description);
}

std::unique_ptr<Engine::Graphics::IPipelineState> WebGPUPipelineStateFactory::CreateComputePipeline(
    const Engine::Graphics::IShader* shader)
{
    if (!shader || !shader->GetBytecodeSize()) return nullptr;
    return std::make_unique<WebGPUComputePipeline>(m_device, m_device.Program(
        { static_cast<const char*>(shader->GetBytecode()), shader->GetBytecodeSize() }, wgpu::ShaderStage::Compute));
}

WebGPUPipelineStateBuilder::WebGPUPipelineStateBuilder(WebGPUDevice& device) : m_device(device)
{
    m_state.blendState.color = m_state.blendState.alpha =
        { wgpu::BlendOperation::Add, wgpu::BlendFactor::One, wgpu::BlendFactor::Zero };
    m_state.stencilFace.compare = wgpu::CompareFunction::Always;
    m_state.stencilFace.failOp = m_state.stencilFace.depthFailOp = m_state.stencilFace.passOp = wgpu::StencilOperation::Keep;
}

IPipelineStateBuilder& WebGPUPipelineStateBuilder::SetVertexShader(const Engine::Graphics::IShader* shader)
{
    m_state.vertex = shader && shader->GetBytecodeSize() ? m_device.Program({ static_cast<const char*>(shader->GetBytecode()),
        shader->GetBytecodeSize() }, wgpu::ShaderStage::Vertex) : nullptr;
    return *this;
}
IPipelineStateBuilder& WebGPUPipelineStateBuilder::SetPixelShader(const Engine::Graphics::IShader* shader)
{
    m_state.pixel = shader && shader->GetBytecodeSize() ? m_device.Program({ static_cast<const char*>(shader->GetBytecode()),
        shader->GetBytecodeSize() }, wgpu::ShaderStage::Fragment) : nullptr;
    return *this;
}
IPipelineStateBuilder& WebGPUPipelineStateBuilder::SetSrcBlend(int mode) { m_state.blendState.color.srcFactor = Blend(mode); return *this; }
IPipelineStateBuilder& WebGPUPipelineStateBuilder::SetDestBlend(int mode) { m_state.blendState.color.dstFactor = Blend(mode); return *this; }
IPipelineStateBuilder& WebGPUPipelineStateBuilder::SetBlendOp(int op) { m_state.blendState.color.operation = BlendOp(op); return *this; }
IPipelineStateBuilder& WebGPUPipelineStateBuilder::SetSrcBlendAlpha(int mode) { m_state.blendState.alpha.srcFactor = Blend(mode); return *this; }
IPipelineStateBuilder& WebGPUPipelineStateBuilder::SetDestBlendAlpha(int mode) { m_state.blendState.alpha.dstFactor = Blend(mode); return *this; }
IPipelineStateBuilder& WebGPUPipelineStateBuilder::SetBlendOpAlpha(int op) { m_state.blendState.alpha.operation = BlendOp(op); return *this; }
IPipelineStateBuilder& WebGPUPipelineStateBuilder::SetDepthFunc(int function) { m_state.depthCompare = Compare(function); return *this; }
IPipelineStateBuilder& WebGPUPipelineStateBuilder::SetStencilFunc(int function) { m_state.stencilFace.compare = Compare(function); return *this; }
IPipelineStateBuilder& WebGPUPipelineStateBuilder::SetStencilFailOp(int op) { m_state.stencilFace.failOp = StencilOp(op); return *this; }
IPipelineStateBuilder& WebGPUPipelineStateBuilder::SetStencilDepthFailOp(int op) { m_state.stencilFace.depthFailOp = StencilOp(op); return *this; }
IPipelineStateBuilder& WebGPUPipelineStateBuilder::SetStencilPassOp(int op) { m_state.stencilFace.passOp = StencilOp(op); return *this; }

IPipelineStateBuilder& WebGPUPipelineStateBuilder::SetInputLayout(const VertexElement* elements, uint32_t count)
{
    m_state.vertexBuffers.clear();
    for (uint32_t index = 0; elements && index < count; ++index)
    {
        const VertexElement& element = elements[index];
        if (m_state.vertexBuffers.size() <= element.inputSlot) m_state.vertexBuffers.resize(size_t(element.inputSlot) + 1);
        auto& buffer = m_state.vertexBuffers[element.inputSlot];
        wgpu::VertexAttribute attribute{};
        uint32_t bytes = 0;
        switch (element.format)
        {
        case 2: attribute.format = wgpu::VertexFormat::Float32x4; bytes = 16; break;
        case 6: attribute.format = wgpu::VertexFormat::Float32x3; bytes = 12; break;
        case 16: attribute.format = wgpu::VertexFormat::Float32x2; bytes = 8; break;
        default: throw std::runtime_error("Unsupported cross-API vertex format " + std::to_string(element.format));
        }
        attribute.shaderLocation = index;
        attribute.offset = element.alignedByteOffset;
        buffer.attributes.push_back(attribute);
        buffer.perInstance = element.perInstance;
        buffer.stride = std::max(buffer.stride, element.alignedByteOffset + bytes);
    }
    return *this;
}

IPipelineStateBuilder& WebGPUPipelineStateBuilder::SetPrimitiveTopology(PrimitiveTopology topology)
{
    switch (topology)
    {
    case PrimitiveTopology::PointList: m_state.topology = wgpu::PrimitiveTopology::PointList; break;
    case PrimitiveTopology::LineList: m_state.topology = wgpu::PrimitiveTopology::LineList; break;
    case PrimitiveTopology::LineStrip: m_state.topology = wgpu::PrimitiveTopology::LineStrip; break;
    case PrimitiveTopology::TriangleList: m_state.topology = wgpu::PrimitiveTopology::TriangleList; break;
    case PrimitiveTopology::TriangleStrip: m_state.topology = wgpu::PrimitiveTopology::TriangleStrip; break;
    }
    return *this;
}

std::unique_ptr<Engine::Graphics::IPipelineState> WebGPUPipelineStateBuilder::Build()
{
    m_lastError.clear();
    if (!m_state.vertex || !m_state.pixel)
    {
        m_lastError = "A WebGPU pipeline needs a vertex and a pixel shader";
        return nullptr;
    }
    // With the least and the most of two colours the factors must be one.
    for (wgpu::BlendComponent* part : { &m_state.blendState.color, &m_state.blendState.alpha })
        if (part->operation == wgpu::BlendOperation::Min || part->operation == wgpu::BlendOperation::Max)
            part->srcFactor = part->dstFactor = wgpu::BlendFactor::One;
    return std::make_unique<WebGPUPipelineState>(m_device, m_state);
}
}
#endif
