#include "Core/Renderers/DX12/DX12PipelineStateBuilder.h"
#include "Core/Graphics/IShader.h"
#include "Core/Renderers/DX12/DX12ShaderCompiler.h"
#include <stdexcept>
#include <sstream>
#include <d3d12sdklayers.h>

// ---------------------------------------------------------------------------
// D3D12PipelineStateBuilder Implementation
// ---------------------------------------------------------------------------

namespace Engine::Renderers
{
std::unique_ptr<Engine::Graphics::IPipelineState>
D3D12PipelineStateFactory::CreateComputePipeline(
    const Engine::Graphics::IShader* shader)
{
    if (!m_device || !shader || !shader->GetBytecode() ||
        !shader->GetBytecodeSize()) return nullptr;
    D3D12_ROOT_PARAMETER parameters[7]{};
    parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[0].Constants = { 0, 0, 32 };
    parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    parameters[1].Descriptor = { 0, 0 };
    parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
    parameters[2].Descriptor = { 0, 0 };
    for (auto& parameter : parameters)
        parameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    D3D12_ROOT_SIGNATURE_DESC signatureDesc{};
    parameters[3].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
    parameters[3].Descriptor={1,0};
    // t2: optional third read buffer (the instance cull's occlusion pyramid).
    parameters[4].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
    parameters[4].Descriptor={2,0};
    parameters[4].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
    // u1: optional second read-write buffer (the instance cull's occlusion
    // history, SetComputeWriteBuffer1).
    parameters[5].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;
    parameters[5].Descriptor={1,0};
    parameters[5].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
    // t3: optional fourth read buffer (the instance cull jobs' table).
    parameters[6].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
    parameters[6].Descriptor={3,0};
    parameters[6].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
    signatureDesc.NumParameters = 7;
    signatureDesc.pParameters = parameters;
    Microsoft::WRL::ComPtr<ID3DBlob> signatureBytes;
    Microsoft::WRL::ComPtr<ID3DBlob> errors;
    if (FAILED(D3D12SerializeRootSignature(&signatureDesc,
        D3D_ROOT_SIGNATURE_VERSION_1, &signatureBytes, &errors)))
        return nullptr;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> signature;
    if (FAILED(m_device->CreateRootSignature(0, signatureBytes->GetBufferPointer(),
        signatureBytes->GetBufferSize(), IID_PPV_ARGS(&signature)))) return nullptr;
    D3D12_COMPUTE_PIPELINE_STATE_DESC desc{};
    desc.pRootSignature = signature.Get();
    desc.CS = { shader->GetBytecode(), shader->GetBytecodeSize() };
    Microsoft::WRL::ComPtr<ID3D12PipelineState> state;
    if (FAILED(m_device->CreateComputePipelineState(&desc,
        IID_PPV_ARGS(&state)))) return nullptr;
    return std::make_unique<D3D12ComputePipeline>(
        std::move(state), std::move(signature));
}
D3D12PipelineStateBuilder::D3D12PipelineStateBuilder(ID3D12Device* device, ID3D12RootSignature* rootSig)
    : m_device(device), m_rootSig(rootSig)
{
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetVertexShader(const Engine::Graphics::IShader* shader)
{
    if (shader)
    {
        auto vsbytes = shader->GetBytecode();
        auto vssize = shader->GetBytecodeSize();
        D3DCreateBlob(vssize, &m_vsBytecode);
        memcpy(m_vsBytecode->GetBufferPointer(), vsbytes, vssize);
    }
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetPixelShader(const Engine::Graphics::IShader* shader)
{
    if (shader)
    {
        auto psbytes = shader->GetBytecode();
        auto pssize = shader->GetBytecodeSize();
        D3DCreateBlob(pssize, &m_psBytecode);
        memcpy(m_psBytecode->GetBufferPointer(), psbytes, pssize);
    }
    return *this;
}



Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetFillMode(bool wireframe)
{
    m_fillMode = wireframe ? D3D12_FILL_MODE_WIREFRAME : D3D12_FILL_MODE_SOLID;
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetCullMode(bool cullBackFaces)
{
    m_cullMode = cullBackFaces ? D3D12_CULL_MODE_BACK : D3D12_CULL_MODE_NONE;
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetFrontCounterClockwise(bool ccw)
{
    m_frontCCW = ccw ? TRUE : FALSE;
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetDepthClipEnable(bool enable)
{
    m_depthClip = enable ? TRUE : FALSE;
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetBlendEnable(bool enable)
{
    m_blendEnable = enable ? TRUE : FALSE;
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetSrcBlend(int mode)
{
    m_srcBlend = ConvertBlendMode(mode);
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetDestBlend(int mode)
{
    m_destBlend = ConvertBlendMode(mode);
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetBlendOp(int op)
{
    m_blendOp = ConvertBlendOp(op);
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetSrcBlendAlpha(int mode)
{
    m_srcBlendAlpha = ConvertBlendMode(mode);
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetDestBlendAlpha(int mode)
{
    m_destBlendAlpha = ConvertBlendMode(mode);
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetBlendOpAlpha(int op)
{
    m_blendOpAlpha = ConvertBlendOp(op);
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetDepthEnable(bool enable)
{
    m_depthEnable = enable ? TRUE : FALSE;
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetDepthWriteEnable(bool enable)
{
    m_depthWriteEnable = enable ? TRUE : FALSE;
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetDepthFunc(int func)
{
    m_depthFunc = ConvertComparisonFunc(func);
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetStencilEnable(bool enable)
{
    m_stencilEnable = enable ? TRUE : FALSE;
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetStencilReadMask(uint8_t mask)
{
    m_stencilReadMask = mask;
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetStencilWriteMask(uint8_t mask)
{
    m_stencilWriteMask = mask;
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetStencilFunc(int func)
{
    m_stencilFunc = ConvertComparisonFunc(func);
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetStencilFailOp(int op)
{
    m_stencilFailOp = ConvertStencilOp(op);
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetStencilDepthFailOp(int op)
{
    m_stencilDepthFailOp = ConvertStencilOp(op);
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetStencilPassOp(int op)
{
    m_stencilPassOp = ConvertStencilOp(op);
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetStencilRef(uint32_t ref)
{
    m_stencilRef = ref;
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetColorWriteMask(uint8_t mask)
{
    m_colorWriteMask = mask;
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetInputLayout(const VertexElement* elements, uint32_t elementCount)
{
    m_inputLayout.clear();
    for (uint32_t i = 0; i < elementCount; ++i)
    {
        const auto& elem = elements[i];
        D3D12_INPUT_ELEMENT_DESC desc{};
        desc.SemanticName = elem.semanticName;
        desc.SemanticIndex = elem.semanticIndex;
        desc.Format = static_cast<DXGI_FORMAT>(elem.format);
        desc.InputSlot = elem.inputSlot;
        desc.AlignedByteOffset = elem.alignedByteOffset;
        desc.InputSlotClass = elem.perInstance ? D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA : D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
        desc.InstanceDataStepRate = elem.perInstance ? 1 : 0;
        m_inputLayout.push_back(desc);
    }
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetPrimitiveTopology(PrimitiveTopology topology)
{
    switch (topology)
    {
        case PrimitiveTopology::PointList:
            m_primitiveTopology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
            break;
        case PrimitiveTopology::LineList:
            m_primitiveTopology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
            break;
        case PrimitiveTopology::LineStrip:
            m_primitiveTopology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
            break;
        case PrimitiveTopology::TriangleList:
            m_primitiveTopology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            break;
        case PrimitiveTopology::TriangleStrip:
            m_primitiveTopology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            break;
    }
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetRenderTargetFormat(int format, int depthFormat)
{
    m_rtFormat = static_cast<DXGI_FORMAT>(format);
    m_dsFormat = depthFormat >= 0
        ? static_cast<DXGI_FORMAT>(depthFormat)
        : DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& D3D12PipelineStateBuilder::SetRenderTargetFormats(
    const int* formats, uint32_t count, int depthFormat)
{
    SetRenderTargetFormat(count ? formats[0] : DXGI_FORMAT_R8G8B8A8_UNORM, depthFormat);
    m_rtCount = std::min<uint32_t>(count, 4u);
    for (uint32_t i = 0; i < m_rtCount; ++i) m_rtFormats[i] = static_cast<DXGI_FORMAT>(formats[i]);
    return *this;
}

std::unique_ptr<Engine::Graphics::IPipelineState> D3D12PipelineStateBuilder::Build()
{
    if (!m_device || !m_rootSig)
    {
        m_lastError = "Device or root signature is null";
        return nullptr;
    }

    if (!m_vsBytecode || !m_psBytecode)
    {
        m_lastError = "Vertex and pixel shaders must be set";
        return nullptr;
    }

    D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
    psoDesc.pRootSignature = m_rootSig;

    // Shaders
    psoDesc.VS = {
        m_vsBytecode->GetBufferPointer(),
        m_vsBytecode->GetBufferSize()
    };
    psoDesc.PS = {
        m_psBytecode->GetBufferPointer(),
        m_psBytecode->GetBufferSize()
    };

    // Rasterizer
    psoDesc.RasterizerState.FillMode = m_fillMode;
    psoDesc.RasterizerState.CullMode = m_cullMode;
    psoDesc.RasterizerState.FrontCounterClockwise = m_frontCCW;
    psoDesc.RasterizerState.DepthClipEnable = m_depthClip;
    psoDesc.RasterizerState.AntialiasedLineEnable = FALSE;
    psoDesc.RasterizerState.ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;

    // Blend
    psoDesc.BlendState.AlphaToCoverageEnable = FALSE;
    psoDesc.BlendState.IndependentBlendEnable = FALSE;
    psoDesc.BlendState.RenderTarget[0].BlendEnable = m_blendEnable;
    psoDesc.BlendState.RenderTarget[0].LogicOpEnable = FALSE;
    psoDesc.BlendState.RenderTarget[0].SrcBlend = m_srcBlend;
    psoDesc.BlendState.RenderTarget[0].DestBlend = m_destBlend;
    psoDesc.BlendState.RenderTarget[0].BlendOp = m_blendOp;
    psoDesc.BlendState.RenderTarget[0].SrcBlendAlpha = m_srcBlendAlpha;
    psoDesc.BlendState.RenderTarget[0].DestBlendAlpha = m_destBlendAlpha;
    psoDesc.BlendState.RenderTarget[0].BlendOpAlpha = m_blendOpAlpha;
    psoDesc.BlendState.RenderTarget[0].LogicOp = D3D12_LOGIC_OP_NOOP;
    psoDesc.BlendState.RenderTarget[0].RenderTargetWriteMask = m_colorWriteMask;

    // Depth
    psoDesc.DepthStencilState.DepthEnable = m_depthEnable;
    psoDesc.DepthStencilState.DepthWriteMask = m_depthWriteEnable ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
    psoDesc.DepthStencilState.DepthFunc = m_depthFunc;
    psoDesc.DepthStencilState.StencilEnable = m_stencilEnable;
    psoDesc.DepthStencilState.StencilReadMask = m_stencilReadMask;
    psoDesc.DepthStencilState.StencilWriteMask = m_stencilWriteMask;
    psoDesc.DepthStencilState.FrontFace.StencilFunc = m_stencilFunc;
    psoDesc.DepthStencilState.FrontFace.StencilPassOp = m_stencilPassOp;
    psoDesc.DepthStencilState.FrontFace.StencilFailOp = m_stencilFailOp;
    psoDesc.DepthStencilState.FrontFace.StencilDepthFailOp = m_stencilDepthFailOp;
    psoDesc.DepthStencilState.BackFace = psoDesc.DepthStencilState.FrontFace;

    // Input layout
    if (!m_inputLayout.empty())
    {
        psoDesc.InputLayout.pInputElementDescs = m_inputLayout.data();
        psoDesc.InputLayout.NumElements = static_cast<UINT>(m_inputLayout.size());
    }

    // Topology
    psoDesc.PrimitiveTopologyType = m_primitiveTopology;

    // Render targets
    psoDesc.NumRenderTargets = m_colorWriteMask == 0 ? 0 : (m_rtCount > 1 ? m_rtCount : 1);
    if (psoDesc.NumRenderTargets == 1)
        psoDesc.RTVFormats[0] = m_rtFormat;
    else
        for (uint32_t i = 0; i < psoDesc.NumRenderTargets; ++i)
        {
            psoDesc.RTVFormats[i] = m_rtFormats[i];
            psoDesc.BlendState.RenderTarget[i] = psoDesc.BlendState.RenderTarget[0];
        }
    psoDesc.DSVFormat = m_dsFormat;

    psoDesc.SampleDesc.Count = 1;
    psoDesc.SampleMask = UINT_MAX;

    Microsoft::WRL::ComPtr<ID3D12PipelineState> pso;
    HRESULT hr = m_device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&pso));

    if (FAILED(hr))
    {
        std::ostringstream oss;
        oss << "CreateGraphicsPipelineState failed with HRESULT 0x" << std::hex << hr;
        Microsoft::WRL::ComPtr<ID3D12InfoQueue> infoQueue;
        if (SUCCEEDED(m_device->QueryInterface(IID_PPV_ARGS(&infoQueue))))
        {
            const UINT64 count = infoQueue->GetNumStoredMessages();
            if (count)
            {
                SIZE_T bytes = 0;
                if (SUCCEEDED(infoQueue->GetMessage(count - 1, nullptr, &bytes)) && bytes)
                {
                    std::vector<unsigned char> message(bytes);
                    if (SUCCEEDED(infoQueue->GetMessage(count - 1,
                        reinterpret_cast<D3D12_MESSAGE*>(message.data()), &bytes)))
                        oss << ": " << reinterpret_cast<D3D12_MESSAGE*>(
                            message.data())->pDescription;
                }
            }
        }
        m_lastError = oss.str();
        return nullptr;
    }

    auto state = std::make_unique<D3D12PipelineState>(pso);
    state->EnableSampleVariants(m_device, psoDesc, m_vsBytecode, m_psBytecode, m_inputLayout);
    return std::unique_ptr<Engine::Graphics::IPipelineState>(std::move(state));
}

void D3D12PipelineState::EnableSampleVariants(ID3D12Device* device,
    const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc, Microsoft::WRL::ComPtr<ID3DBlob> vs,
    Microsoft::WRL::ComPtr<ID3DBlob> ps, const std::vector<D3D12_INPUT_ELEMENT_DESC>& layout)
{
    m_device = device;
    m_desc = desc;
    m_vs = std::move(vs);
    m_ps = std::move(ps);
    // Own everything the description points at: the builder may be gone
    // by the time a variant is first needed.
    m_layout = layout;
    m_semanticNames.clear();
    m_semanticNames.reserve(m_layout.size());
    for (const auto& element : m_layout)
        m_semanticNames.emplace_back(element.SemanticName ? element.SemanticName : "");
    for (size_t i = 0; i < m_layout.size(); ++i)
        m_layout[i].SemanticName = m_semanticNames[i].c_str();
}

ID3D12PipelineState* D3D12PipelineState::ForSamples(uint32_t samples) const
{
    if (samples <= 1u || !m_device || !m_vs || !m_ps) return m_pso.Get();
    const size_t index = samples >= 8u ? 2u : samples >= 4u ? 1u : 0u;
    std::lock_guard lock(m_variantMutex);
    if (!m_variants[index] && !m_variantFailed[index])
    {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = m_desc;
        desc.VS = { m_vs->GetBufferPointer(), m_vs->GetBufferSize() };
        desc.PS = { m_ps->GetBufferPointer(), m_ps->GetBufferSize() };
        desc.InputLayout.pInputElementDescs = m_layout.empty() ? nullptr : m_layout.data();
        desc.InputLayout.NumElements = static_cast<UINT>(m_layout.size());
        desc.SampleDesc.Count = 2u << index;
        desc.SampleDesc.Quality = 0;
        if (FAILED(m_device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&m_variants[index]))))
            m_variantFailed[index] = true;
    }
    return m_variants[index] ? m_variants[index].Get() : m_pso.Get();
}

D3D12_BLEND D3D12PipelineStateBuilder::ConvertBlendMode(int mode) const
{
    switch (mode)
    {
        case 0: return D3D12_BLEND_ZERO;
        case 1: return D3D12_BLEND_ONE;
        case 2: return D3D12_BLEND_SRC_COLOR;
        case 3: return D3D12_BLEND_INV_SRC_COLOR;
        case 4: return D3D12_BLEND_SRC_ALPHA;
        case 5: return D3D12_BLEND_INV_SRC_ALPHA;
        case 6: return D3D12_BLEND_DEST_ALPHA;
        case 7: return D3D12_BLEND_INV_DEST_ALPHA;
        case 8: return D3D12_BLEND_DEST_COLOR;
        case 9: return D3D12_BLEND_INV_DEST_COLOR;
        default: return D3D12_BLEND_ONE;
    }
}

D3D12_BLEND_OP D3D12PipelineStateBuilder::ConvertBlendOp(int op) const
{
    switch (op)
    {
        case 0: return D3D12_BLEND_OP_ADD;
        case 1: return D3D12_BLEND_OP_SUBTRACT;
        case 2: return D3D12_BLEND_OP_REV_SUBTRACT;
        case 3: return D3D12_BLEND_OP_MIN;
        case 4: return D3D12_BLEND_OP_MAX;
        default: return D3D12_BLEND_OP_ADD;
    }
}

D3D12_COMPARISON_FUNC D3D12PipelineStateBuilder::ConvertComparisonFunc(int func) const
{
    switch (func)
    {
        case 0: return D3D12_COMPARISON_FUNC_NEVER;
        case 1: return D3D12_COMPARISON_FUNC_LESS;
        case 2: return D3D12_COMPARISON_FUNC_EQUAL;
        case 3: return D3D12_COMPARISON_FUNC_LESS_EQUAL;
        case 4: return D3D12_COMPARISON_FUNC_GREATER;
        case 5: return D3D12_COMPARISON_FUNC_NOT_EQUAL;
        case 6: return D3D12_COMPARISON_FUNC_GREATER_EQUAL;
        case 7: return D3D12_COMPARISON_FUNC_ALWAYS;
        default: return D3D12_COMPARISON_FUNC_LESS;
    }
}

D3D12_STENCIL_OP D3D12PipelineStateBuilder::ConvertStencilOp(int op) const
{
    switch (op)
    {
        case 0: return D3D12_STENCIL_OP_KEEP;
        case 1: return D3D12_STENCIL_OP_ZERO;
        case 2: return D3D12_STENCIL_OP_REPLACE;
        case 3: return D3D12_STENCIL_OP_INCR_SAT;
        case 4: return D3D12_STENCIL_OP_DECR_SAT;
        case 5: return D3D12_STENCIL_OP_INVERT;
        case 6: return D3D12_STENCIL_OP_INCR;
        case 7: return D3D12_STENCIL_OP_DECR;
        default: return D3D12_STENCIL_OP_KEEP;
    }
}

// ---------------------------------------------------------------------------
// D3D12PipelineStateFactory Implementation
// ---------------------------------------------------------------------------

std::unique_ptr<Engine::Graphics::IPipelineStateBuilder> D3D12PipelineStateFactory::CreateBuilder()
{
    return std::make_unique<D3D12PipelineStateBuilder>(m_device, m_rootSig);
}
}
