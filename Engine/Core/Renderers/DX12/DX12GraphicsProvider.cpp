#include "Core/Renderers/DX12/DX12GraphicsProvider.h"
#include "Core/Model/Settings/GraphicsQualitySettings.h"


namespace Engine::Renderers
{

Microsoft::WRL::ComPtr<ID3D12RootSignature>
CreateD3D12MaterialRootSignature(ID3D12Device* device)
{
    D3D12_DESCRIPTOR_RANGE ranges[38]{};
    D3D12_ROOT_PARAMETER parameters[49]{};
    parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    parameters[0].Descriptor.ShaderRegister = 0;
    parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    for (UINT index = 0; index < 6; ++index)
    {
        ranges[index].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        ranges[index].NumDescriptors = 1;
        ranges[index].BaseShaderRegister = index;
        ranges[index].OffsetInDescriptorsFromTableStart = 0;
        parameters[index + 1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[index + 1].DescriptorTable.NumDescriptorRanges = 1;
        parameters[index + 1].DescriptorTable.pDescriptorRanges = &ranges[index];
        parameters[index + 1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    }
    for (UINT index = 0; index < 3; ++index)
    {
        parameters[index + 7].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        parameters[index + 7].Descriptor.ShaderRegister = index + 6;
        parameters[index + 7].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    }
    ranges[6].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    ranges[6].NumDescriptors = 1;
    ranges[6].BaseShaderRegister = 9;
    ranges[6].OffsetInDescriptorsFromTableStart = 0;
    parameters[10].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[10].DescriptorTable.NumDescriptorRanges = 1;
    parameters[10].DescriptorTable.pDescriptorRanges = &ranges[6];
    parameters[10].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    for (UINT index = 0; index < 2; ++index)
    {
        parameters[index + 11].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        parameters[index + 11].Descriptor.ShaderRegister = index + 10;
        parameters[index + 11].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
    }
    ranges[7].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    ranges[7].NumDescriptors = 1;
    ranges[7].BaseShaderRegister = 12;
    ranges[7].OffsetInDescriptorsFromTableStart = 0;
    parameters[13].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[13].DescriptorTable.NumDescriptorRanges = 1;
    parameters[13].DescriptorTable.pDescriptorRanges = &ranges[7];
    parameters[13].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    ranges[8].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    ranges[8].NumDescriptors = 1;
    ranges[8].BaseShaderRegister = 13;
    ranges[8].OffsetInDescriptorsFromTableStart = 0;
    parameters[14].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[14].DescriptorTable.NumDescriptorRanges = 1;
    parameters[14].DescriptorTable.pDescriptorRanges = &ranges[8];
    parameters[14].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    for (UINT index = 0; index < 2; ++index)
    {
        parameters[index + 15].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        parameters[index + 15].Descriptor.ShaderRegister = index + 14;
        parameters[index + 15].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    }
    ranges[9].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    ranges[9].NumDescriptors = 1;
    ranges[9].BaseShaderRegister = 24;
    ranges[9].OffsetInDescriptorsFromTableStart = 0;
    parameters[17].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[17].DescriptorTable.NumDescriptorRanges = 1;
    parameters[17].DescriptorTable.pDescriptorRanges = &ranges[9];
    parameters[17].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    for (UINT index = 0; index < 8; ++index)
    {
        ranges[10 + index].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        ranges[10 + index].NumDescriptors = 1;
        ranges[10 + index].BaseShaderRegister = 16 + index;
        ranges[10 + index].OffsetInDescriptorsFromTableStart = 0;
        parameters[18 + index].ParameterType =
            D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[18 + index].DescriptorTable.NumDescriptorRanges = 1;
        parameters[18 + index].DescriptorTable.pDescriptorRanges =
            &ranges[10 + index];
        parameters[18 + index].ShaderVisibility =
            D3D12_SHADER_VISIBILITY_PIXEL;
    }
    for (UINT index = 0; index < 2; ++index)
    {
        ranges[18 + index].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        ranges[18 + index].NumDescriptors = 1;
        ranges[18 + index].BaseShaderRegister = 25 + index;
        parameters[26 + index].ParameterType =
            D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[26 + index].DescriptorTable.NumDescriptorRanges = 1;
        parameters[26 + index].DescriptorTable.pDescriptorRanges =
            &ranges[18 + index];
        parameters[26 + index].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    }

    // Object.hlsl's material contract includes six terrain normals, six
    // roughness maps and six height maps, even for ordinary mesh pipelines.
    // Their dynamic shader branches require these registers in the signature.
    for (UINT index = 0; index < 18; ++index)
    {
        auto& range = ranges[20 + index];
        range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        range.NumDescriptors = 1;
        range.BaseShaderRegister = 27 + index;
        auto& parameter = parameters[28 + index];
        parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameter.DescriptorTable.NumDescriptorRanges = 1;
        parameter.DescriptorTable.pDescriptorRanges = &range;
        parameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    }

    parameters[46].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    parameters[46].Descriptor.ShaderRegister = 45;
    parameters[46].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;

    parameters[47].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
    parameters[47].Descriptor.ShaderRegister=46;
    parameters[47].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;

    // t47: screen-space ambient occlusion (structured slot 47).
    parameters[48].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    parameters[48].Descriptor.ShaderRegister = 47;
    parameters[48].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_STATIC_SAMPLER_DESC sampler{};
    // Anisotropic filtering keeps grazing-angle ground and wall materials sharp.
    // Level from the graphics profile (1 = trilinear only).
    const int anisotropy = std::clamp(Engine::Model::SharedGraphicsProfile().anisotropy.load(), 1, 16);
    sampler.Filter = anisotropy > 1 ? D3D12_FILTER_ANISOTROPIC : D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.MaxAnisotropy = static_cast<UINT>(anisotropy);
    sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.ShaderRegister = 0;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    sampler.MaxLOD = D3D12_FLOAT32_MAX;

    D3D12_ROOT_SIGNATURE_DESC desc{};
    desc.NumParameters = ARRAYSIZE(parameters);
    desc.pParameters = parameters;
    desc.NumStaticSamplers = 1;
    desc.pStaticSamplers = &sampler;
    desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    Microsoft::WRL::ComPtr<ID3DBlob> signature;
    Microsoft::WRL::ComPtr<ID3DBlob> error;
    ThrowIfFailed(D3D12SerializeRootSignature(
        &desc, D3D_ROOT_SIGNATURE_VERSION_1, &signature, &error));
    Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature;
    ThrowIfFailed(device->CreateRootSignature(
        0, signature->GetBufferPointer(), signature->GetBufferSize(),
        IID_PPV_ARGS(&rootSignature)));
    return rootSignature;
}

D3D12GraphicsProvider::D3D12GraphicsProvider(
    ID3D12Device* device,
    ID3D12CommandQueue* commandQueue,
    ID3D12RootSignature* rootSig)
{
    OutputDebugStringA("[D3D12GraphicsProvider] Creating shader compiler...\n");
    m_shaderCompiler = std::make_unique<D3D12ShaderCompiler>();
    OutputDebugStringA("[D3D12GraphicsProvider] Creating buffer factory...\n");
    m_bufferFactory = std::make_unique<D3D12BufferFactory>(device, commandQueue);
    OutputDebugStringA("[D3D12GraphicsProvider] Creating pipeline factory...\n");
    m_pipelineFactory = std::make_unique<D3D12PipelineStateFactory>(device, rootSig);
    OutputDebugStringA("[D3D12GraphicsProvider] Creating context factory...\n");
    m_textureFactory = std::make_unique<D3D12TextureFactory>(device, commandQueue);
    m_contextFactory = std::make_unique<D3D12GraphicsContextFactory>(device, commandQueue, rootSig,
        m_textureFactory->GetNullTexture(), m_textureFactory->GetNullArrayTexture());
    OutputDebugStringA("[D3D12GraphicsProvider] All factories created\n");
}

D3D12GraphicsProvider::D3D12GraphicsProvider(
    ID3D12Device* device,
    ID3D12CommandQueue* commandQueue,
    ID3D12RootSignature* rootSig,
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> sharedTextureHeap,
    uint32_t sharedTextureFirstDescriptor,
    uint32_t sharedTextureDescriptorCount)
{
    OutputDebugStringA("[D3D12GraphicsProvider] Creating shader compiler...\n");
    m_shaderCompiler = std::make_unique<D3D12ShaderCompiler>();
    OutputDebugStringA("[D3D12GraphicsProvider] Creating buffer factory...\n");
    m_bufferFactory = std::make_unique<D3D12BufferFactory>(device, commandQueue);
    OutputDebugStringA("[D3D12GraphicsProvider] Creating pipeline factory...\n");
    m_pipelineFactory = std::make_unique<D3D12PipelineStateFactory>(device, rootSig);
    OutputDebugStringA("[D3D12GraphicsProvider] Creating context factory...\n");
    m_textureFactory = std::make_unique<D3D12TextureFactory>(device, commandQueue,
        std::move(sharedTextureHeap), sharedTextureFirstDescriptor,
        sharedTextureDescriptorCount);
    m_contextFactory = std::make_unique<D3D12GraphicsContextFactory>(device, commandQueue, rootSig,
        m_textureFactory->GetNullTexture(), m_textureFactory->GetNullArrayTexture());
    OutputDebugStringA("[D3D12GraphicsProvider] All factories created (shared texture heap)\n");
}
}
