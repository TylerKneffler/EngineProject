#pragma once
#if defined(ENGINE_WEBGPU_ENABLED)
#include "Core/Graphics/IPipelineState.h"
#include "Core/Graphics/IShader.h"
#include "Core/Renderers/WebGPU/WebGPUDevice.h"
#include <array>

namespace Engine::Renderers
{
// WGSL made at build time from the engine's HLSL (cmake/CompileWgsl.cmake).
class WebGPUShader final : public Engine::Graphics::IShader
{
public:
    explicit WebGPUShader(std::string text) : m_text(std::move(text)) {}
    const void* GetBytecode() const override { return m_text.data(); }
    size_t GetBytecodeSize() const override { return m_text.size(); }
private:
    std::string m_text;
};

class WebGPUShaderCompiler final : public Engine::Graphics::IShaderCompiler
{
public:
    std::unique_ptr<Engine::Graphics::IShader> CompileFromFile(const std::string& filePath, const char* entryPoint,
        CompileProfile profile) override;
    std::unique_ptr<IShaderCompiler> CreateWorkerCompiler() const override { return std::make_unique<WebGPUShaderCompiler>(); }
    std::string GetLastError() const override { return m_lastError; }
private:
    std::string m_lastError;
};

// What a pipeline draws into; WebGPU makes one pipeline for each.
enum class WebGPUTarget : uint8_t { Scene, DepthOnly, Output };

class WebGPUPipelineState final : public Engine::Graphics::IPipelineState
{
public:
    struct VertexBuffer { uint32_t stride = 0; bool perInstance = false; std::vector<wgpu::VertexAttribute> attributes; };
    struct Description
    {
        std::shared_ptr<WebGPUProgram> vertex, pixel;
        std::vector<VertexBuffer> vertexBuffers;
        wgpu::PrimitiveTopology topology = wgpu::PrimitiveTopology::TriangleList;
        wgpu::FrontFace frontFace = wgpu::FrontFace::CCW;
        bool cullBack = true, blend = false, depth = true, depthWrite = true, stencil = false, output = false;
        wgpu::BlendState blendState{};
        wgpu::CompareFunction depthCompare = wgpu::CompareFunction::Greater;   // reverse-Z
        wgpu::StencilFaceState stencilFace{};
        uint8_t stencilReadMask = 0xff, stencilWriteMask = 0xff, colorWriteMask = 0xf;
    };
    WebGPUPipelineState(WebGPUDevice& device, Description description);
    ~WebGPUPipelineState() override;
    void* GetNativeHandle() const override { return const_cast<WebGPUPipelineState*>(this); }

    const wgpu::RenderPipeline& Pipeline(WebGPUTarget target) const;
    const WebGPUGroupLayout& Material() const { return *m_material; }
    const WebGPUGroupLayout& Draw() const { return *m_draw; }
    const Description& State() const { return m_description; }

private:
    wgpu::RenderPipeline Make(WebGPUTarget target) const;
    WebGPUDevice& m_device;
    Description m_description;
    std::shared_ptr<const WebGPUGroupLayout> m_material, m_draw;
    wgpu::PipelineLayout m_layout;
    mutable std::array<wgpu::RenderPipeline, 3> m_pipelines;
};

class WebGPUComputePipeline final : public Engine::Graphics::IPipelineState
{
public:
    WebGPUComputePipeline(WebGPUDevice& device, std::shared_ptr<WebGPUProgram> program);
    ~WebGPUComputePipeline() override;
    void* GetNativeHandle() const override { return const_cast<WebGPUComputePipeline*>(this); }
    const wgpu::ComputePipeline& Pipeline() const;   // made when first dispatched
    const WebGPUGroupLayout& Resources() const { return *m_resources; }

private:
    WebGPUDevice& m_device;
    std::shared_ptr<WebGPUProgram> m_program;
    std::shared_ptr<const WebGPUGroupLayout> m_resources;
    mutable wgpu::ComputePipeline m_pipeline;
};

class WebGPUPipelineStateBuilder final : public Engine::Graphics::IPipelineStateBuilder
{
public:
    explicit WebGPUPipelineStateBuilder(WebGPUDevice& device);
    IPipelineStateBuilder& SetVertexShader(const Engine::Graphics::IShader* shader) override;
    IPipelineStateBuilder& SetPixelShader(const Engine::Graphics::IShader* shader) override;
    IPipelineStateBuilder& SetFillMode(bool) override { return *this; }   // WebGPU has no wireframe
    IPipelineStateBuilder& SetCullMode(bool back) override { m_state.cullBack = back; return *this; }
    IPipelineStateBuilder& SetFrontCounterClockwise(bool ccw) override
    { m_state.frontFace = ccw ? wgpu::FrontFace::CCW : wgpu::FrontFace::CW; return *this; }
    IPipelineStateBuilder& SetDepthClipEnable(bool) override { return *this; }
    IPipelineStateBuilder& SetBlendEnable(bool enable) override { m_state.blend = enable; return *this; }
    IPipelineStateBuilder& SetSrcBlend(int mode) override;
    IPipelineStateBuilder& SetDestBlend(int mode) override;
    IPipelineStateBuilder& SetBlendOp(int op) override;
    IPipelineStateBuilder& SetSrcBlendAlpha(int mode) override;
    IPipelineStateBuilder& SetDestBlendAlpha(int mode) override;
    IPipelineStateBuilder& SetBlendOpAlpha(int op) override;
    IPipelineStateBuilder& SetDepthEnable(bool enable) override { m_state.depth = enable; return *this; }
    IPipelineStateBuilder& SetDepthWriteEnable(bool enable) override { m_state.depthWrite = enable; return *this; }
    IPipelineStateBuilder& SetDepthFunc(int func) override;
    IPipelineStateBuilder& SetStencilEnable(bool enable) override { m_state.stencil = enable; return *this; }
    IPipelineStateBuilder& SetStencilReadMask(uint8_t mask) override { m_state.stencilReadMask = mask; return *this; }
    IPipelineStateBuilder& SetStencilWriteMask(uint8_t mask) override { m_state.stencilWriteMask = mask; return *this; }
    IPipelineStateBuilder& SetStencilFunc(int func) override;
    IPipelineStateBuilder& SetStencilFailOp(int op) override;
    IPipelineStateBuilder& SetStencilDepthFailOp(int op) override;
    IPipelineStateBuilder& SetStencilPassOp(int op) override;
    IPipelineStateBuilder& SetStencilRef(uint32_t) override { return *this; }   // SetStencilReference
    IPipelineStateBuilder& SetColorWriteMask(uint8_t mask) override { m_state.colorWriteMask = mask; return *this; }
    IPipelineStateBuilder& SetInputLayout(const VertexElement* elements, uint32_t count) override;
    IPipelineStateBuilder& SetPrimitiveTopology(PrimitiveTopology topology) override;
    IPipelineStateBuilder& SetRenderTargetFormat(int, int = -1) override { return *this; }
    IPipelineStateBuilder& SetPresentationTarget() override { m_state.output = true; return *this; }
    std::unique_ptr<Engine::Graphics::IPipelineState> Build() override;
    std::string GetLastError() const override { return m_lastError; }
private:
    WebGPUDevice& m_device;
    WebGPUPipelineState::Description m_state;
    std::string m_lastError;
};

class WebGPUPipelineStateFactory final : public Engine::Graphics::IPipelineStateFactory
{
public:
    explicit WebGPUPipelineStateFactory(WebGPUDevice& device) : m_device(device) {}
    std::unique_ptr<Engine::Graphics::IPipelineStateBuilder> CreateBuilder() override
    { return std::make_unique<WebGPUPipelineStateBuilder>(m_device); }
    std::unique_ptr<Engine::Graphics::IPipelineState> CreateComputePipeline(const Engine::Graphics::IShader* shader) override;
private:
    WebGPUDevice& m_device;
};

wgpu::ShaderModule CreateWebGPUShaderModule(const WebGPUDevice& device, const std::string& wgsl);
}
#endif
