#pragma once
#include <memory>
#include <vector>
#include <cstdint>
#include "Core/Graphics/IShader.h"

namespace Engine::Graphics
{

// ---------------------------------------------------------------------------
// IPipelineState — Graphics pipeline state object
// 
// Encapsulates:
// - Shader programs (VS, PS, etc.)
// - Rasterizer state (fill mode, cull mode)
// - Blend state
// - Depth/stencil state
// - Root signature / descriptor layout
// - Render target formats
// ---------------------------------------------------------------------------
class IPipelineState
{
public:
    virtual ~IPipelineState() = default;
    virtual void* GetNativeHandle() const = 0;
};

// ---------------------------------------------------------------------------
// IPipelineStateBuilder — Fluent builder for pipeline state
// 
// Allows API-neutral pipeline construction:
//   builder->SetVertexShader(vs)
//           ->SetPixelShader(ps)
//           ->SetBlendEnable(true)
//           ->Build();
// ---------------------------------------------------------------------------
class IPipelineStateBuilder
{
public:
    virtual ~IPipelineStateBuilder() = default;

    // Shader stages
    virtual IPipelineStateBuilder& SetVertexShader(const IShader* shader) = 0;
    virtual IPipelineStateBuilder& SetPixelShader(const IShader* shader) = 0;

    // Rasterizer state
    virtual IPipelineStateBuilder& SetFillMode(bool wireframe) = 0;
    virtual IPipelineStateBuilder& SetCullMode(bool cullBackFaces) = 0;
    virtual IPipelineStateBuilder& SetFrontCounterClockwise(bool ccw) = 0;
    virtual IPipelineStateBuilder& SetDepthClipEnable(bool enable) = 0;

    // Blend state
    virtual IPipelineStateBuilder& SetBlendEnable(bool enable) = 0;
    virtual IPipelineStateBuilder& SetSrcBlend(int mode) = 0;  // D3D12_BLEND enum
    virtual IPipelineStateBuilder& SetDestBlend(int mode) = 0;
    virtual IPipelineStateBuilder& SetBlendOp(int op) = 0;     // D3D12_BLEND_OP enum
    virtual IPipelineStateBuilder& SetSrcBlendAlpha(int mode) = 0;
    virtual IPipelineStateBuilder& SetDestBlendAlpha(int mode) = 0;
    virtual IPipelineStateBuilder& SetBlendOpAlpha(int op) = 0;

    // Depth/stencil state
    virtual IPipelineStateBuilder& SetDepthEnable(bool enable) = 0;
    virtual IPipelineStateBuilder& SetDepthWriteEnable(bool enable) = 0;
    virtual IPipelineStateBuilder& SetDepthFunc(int func) = 0;  // VkCompareOp order; reverse-Z, see Graphics/DepthConvention.h (default CompareNearer)
    virtual IPipelineStateBuilder& SetStencilEnable(bool) { return *this; }
    virtual IPipelineStateBuilder& SetStencilReadMask(uint8_t) { return *this; }
    virtual IPipelineStateBuilder& SetStencilWriteMask(uint8_t) { return *this; }
    virtual IPipelineStateBuilder& SetStencilFunc(int) { return *this; }
    virtual IPipelineStateBuilder& SetStencilFailOp(int) { return *this; }
    virtual IPipelineStateBuilder& SetStencilDepthFailOp(int) { return *this; }
    virtual IPipelineStateBuilder& SetStencilPassOp(int) { return *this; }
    virtual IPipelineStateBuilder& SetStencilRef(uint32_t) { return *this; }
    virtual IPipelineStateBuilder& SetColorWriteMask(uint8_t) { return *this; }

    // Input layout (vertex format)
    struct VertexElement
    {
        const char* semanticName;
        uint32_t semanticIndex;
        int format;              // DXGI_FORMAT enum
        uint32_t inputSlot;
        uint32_t alignedByteOffset;
        bool perInstance;
    };
    virtual IPipelineStateBuilder& SetInputLayout(
        const VertexElement* elements, uint32_t elementCount) = 0;

    // Primitive topology
    enum class PrimitiveTopology
    {
        PointList,
        LineList,
        LineStrip,
        TriangleList,
        TriangleStrip,
    };
    virtual IPipelineStateBuilder& SetPrimitiveTopology(PrimitiveTopology topology) = 0;

    // Render target formats
    virtual IPipelineStateBuilder& SetRenderTargetFormat(int format, int depthFormat = -1) = 0;
    // Several colour targets (BeginColorPass), DXGI format values. Backends
    // without multiple render targets keep the first.
    virtual IPipelineStateBuilder& SetRenderTargetFormats(const int* formats, uint32_t count, int depthFormat = -1)
    { return SetRenderTargetFormat(count ? formats[0] : 28, depthFormat); }
    // Draws on the presented image after post-processing (IGameRenderer::
    // SetOverlayCommands): the 8-bit output, one sample, no depth.
    virtual IPipelineStateBuilder& SetPresentationTarget()
    { return SetRenderTargetFormat(28 /* R8G8B8A8_UNORM */, 0 /* none */); }

    // Build the final pipeline state
    // Returns nullptr on error (call GetLastError)
    virtual std::unique_ptr<IPipelineState> Build() = 0;
    virtual std::string GetLastError() const = 0;
};

// ---------------------------------------------------------------------------
// IPipelineStateFactory — Creates pipeline state builders
// ---------------------------------------------------------------------------
class IPipelineStateFactory
{
public:
    virtual ~IPipelineStateFactory() = default;
    virtual std::unique_ptr<IPipelineStateBuilder> CreateBuilder() = 0;
    // Compute pipelines use their own fixed binding contract: b0 constants,
    // t0 read-only structured input, u0 writable structured output.
    virtual std::unique_ptr<IPipelineState> CreateComputePipeline(const IShader*)
    { return nullptr; }
};
}
