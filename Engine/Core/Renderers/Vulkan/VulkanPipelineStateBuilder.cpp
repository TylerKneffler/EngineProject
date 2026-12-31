#include "pch.h"
#if defined(ENGINE_VULKAN_ENABLED)
#include "Core/Renderers/Vulkan/VulkanPipelineCompiler.h"
#include "Core/Renderers/Vulkan/VulkanPipelineStateBuilder.h"
#include "Core/Components/Mesh/Mesh.h"
#include <iterator>


namespace Engine::Renderers
{
VulkanComputePipeline::~VulkanComputePipeline()
{
    if (m_pipeline) vkDestroyPipeline(m_device, m_pipeline, nullptr);
    if (m_layout) vkDestroyPipelineLayout(m_device, m_layout, nullptr);
    if (m_setLayout) vkDestroyDescriptorSetLayout(m_device, m_setLayout, nullptr);
}

std::unique_ptr<Engine::Graphics::IPipelineState>
VulkanPipelineStateFactory::CreateComputePipeline(
    const Engine::Graphics::IShader* shader)
{
    if (!m_device || !shader || !shader->GetBytecode() ||
        !shader->GetBytecodeSize()) return nullptr;
    // 0 read, 1 write, 2 placement pool, 3 optional extra read buffer, 4 job table (InstanceCullJobs.hlsl).
    VkDescriptorSetLayoutBinding bindings[5]{};
    for (uint32_t index = 0; index < 5; ++index)
    {
        bindings[index].binding = index;
        bindings[index].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[index].descriptorCount = 1;
        bindings[index].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    VkDescriptorSetLayoutCreateInfo setInfo{
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    setInfo.bindingCount = 5;
    setInfo.pBindings = bindings;
    // Pushed per dispatch (VulkanGraphicsContext::DispatchCompute) when the device allows it.
    if (VulkanPushDescriptorsEnabled())
        setInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    if (vkCreateDescriptorSetLayout(m_device, &setInfo, nullptr,
        &setLayout) != VK_SUCCESS) return nullptr;
    VkPushConstantRange push{};
    push.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    push.size = 128;
    VkPipelineLayoutCreateInfo layoutInfo{
        VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &setLayout;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &push;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    if (vkCreatePipelineLayout(m_device, &layoutInfo, nullptr,
        &layout) != VK_SUCCESS)
    {
        vkDestroyDescriptorSetLayout(m_device, setLayout, nullptr);
        return nullptr;
    }
    VkShaderModuleCreateInfo moduleInfo{
        VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    moduleInfo.codeSize = shader->GetBytecodeSize();
    moduleInfo.pCode = static_cast<const uint32_t*>(shader->GetBytecode());
    VkShaderModule module = VK_NULL_HANDLE;
    if (vkCreateShaderModule(m_device, &moduleInfo, nullptr,
        &module) != VK_SUCCESS)
    {
        vkDestroyPipelineLayout(m_device, layout, nullptr);
        vkDestroyDescriptorSetLayout(m_device, setLayout, nullptr);
        return nullptr;
    }
    VkComputePipelineCreateInfo pipelineInfo{
        VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    pipelineInfo.layout = layout;
    pipelineInfo.stage = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO };
    pipelineInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    pipelineInfo.stage.module = module;
    pipelineInfo.stage.pName = "main";
    VkPipeline pipeline = VK_NULL_HANDLE;
    const VkResult result = vkCreateComputePipelines(m_device, VulkanPipelineCacheOf(m_device),
        1, &pipelineInfo, nullptr, &pipeline);
    vkDestroyShaderModule(m_device, module, nullptr);
    if (result != VK_SUCCESS)
    {
        vkDestroyPipelineLayout(m_device, layout, nullptr);
        vkDestroyDescriptorSetLayout(m_device, setLayout, nullptr);
        return nullptr;
    }
    return std::make_unique<VulkanComputePipeline>(m_device, pipeline,
        layout, setLayout);
}
VulkanPipelineState::VulkanPipelineState(VkDevice device, std::shared_ptr<const VulkanPipelineStateBuilder> source,
    VkPipelineLayout layout, VkDescriptorSetLayout materialLayout)
    : m_device(device), m_pipeline(VK_NULL_HANDLE), m_deferred(std::move(source)), m_layout(layout), m_materialLayout(materialLayout)
{
    VulkanCompileLater(this);
}

VkPipeline VulkanPipelineState::Compile() const
{
    std::lock_guard lock(m_compileMutex);
    if (!m_pipeline.load() && m_deferred) m_pipeline.store(m_deferred->CreatePipeline(m_layout, false), std::memory_order_release);
    return m_pipeline.load();
}

VulkanPipelineState::~VulkanPipelineState()
{
    if (m_deferred) VulkanForgetCompile(this);
    if (m_depthOnly) vkDestroyPipeline(m_device, m_depthOnly, nullptr);
    if (m_pipeline) vkDestroyPipeline(m_device, m_pipeline, nullptr);
    if (m_layout) vkDestroyPipelineLayout(m_device, m_layout, nullptr);
}

VkPipeline VulkanPipelineState::GetDepthOnlyPipeline() const
{
    std::lock_guard lock(m_depthOnlyMutex);
    if (!m_depthOnlyTried)
    {
        m_depthOnlyTried = true;
        if (m_source)
        {
            try { m_depthOnly = m_source->CreatePipeline(m_layout, true); }
            catch (const std::exception& error)
            {
                std::fprintf(stderr, "[Vulkan] depth-only pipeline: %s (the scene pass's is used)%s", error.what(), "\n");
            }
        }
    }
    return m_depthOnly ? m_depthOnly : GetPipeline();
}

static void CopyShader(std::vector<uint8_t>& target, const Engine::Graphics::IShader* shader)
{
    target.clear();
    if (!shader || !shader->GetBytecode()) return;
    const auto* bytes = static_cast<const uint8_t*>(shader->GetBytecode());
    target.assign(bytes, bytes + shader->GetBytecodeSize());
}

Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetVertexShader(const Engine::Graphics::IShader* s) { CopyShader(m_vs, s); return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetPixelShader(const Engine::Graphics::IShader* s) { CopyShader(m_ps, s); return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetFillMode(bool w) { m_polygonMode = w && VulkanWireframeEnabled() ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL; return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetCullMode(bool b) { m_cullMode = b ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE; return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetFrontCounterClockwise(bool c) { m_frontFace = c ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE; return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetDepthClipEnable(bool) { return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetBlendEnable(bool b) { m_blend = b; return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetSrcBlend(int v) { m_srcBlend = Blend(v); return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetDestBlend(int v) { m_dstBlend = Blend(v); return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetBlendOp(int v) { m_blendOp = BlendOp(v); return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetSrcBlendAlpha(int v) { m_srcBlendAlpha = Blend(v); return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetDestBlendAlpha(int v) { m_dstBlendAlpha = Blend(v); return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetBlendOpAlpha(int v) { m_blendOpAlpha = BlendOp(v); return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetDepthEnable(bool b) { m_depth = b; return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetDepthWriteEnable(bool b) { m_depthWrite = b; return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetDepthFunc(int v) { m_depthCompare = Compare(v); return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetStencilEnable(bool b) { m_stencilEnable = b; return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetStencilReadMask(uint8_t v) { m_stencilReadMask = v; return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetStencilWriteMask(uint8_t v) { m_stencilWriteMask = v; return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetStencilFunc(int v) { m_stencilCompare = Compare(v); return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetStencilFailOp(int v) { m_stencilFailOp = StencilOp(v); return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetStencilDepthFailOp(int v) { m_stencilDepthFailOp = StencilOp(v); return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetStencilPassOp(int v) { m_stencilPassOp = StencilOp(v); return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetStencilRef(uint32_t v) { m_stencilRef = v; return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetColorWriteMask(uint8_t v) { m_colorWriteMask = v; return *this; }
Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetRenderTargetFormat(int, int) { return *this; }

Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetInputLayout(const VertexElement* elements, uint32_t count)
{
    m_bindings.clear(); m_attributes.clear();
    for (uint32_t i = 0; elements && i < count; ++i)
    {
        auto binding = std::find_if(m_bindings.begin(), m_bindings.end(), [&](const auto& b) { return b.binding == elements[i].inputSlot; });
        if (binding == m_bindings.end())
        {
            VkVertexInputBindingDescription desc{};
            desc.binding = elements[i].inputSlot;
            desc.inputRate = elements[i].perInstance ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX;
            m_bindings.push_back(desc);
        }
        VkVertexInputAttributeDescription attribute{};
        attribute.location = i;
        attribute.binding = elements[i].inputSlot;
        uint32_t formatSize = 0;
        switch (elements[i].format)
        {
        case 2:  attribute.format = VK_FORMAT_R32G32B32A32_SFLOAT; formatSize = 16; break;
        case 6:  attribute.format = VK_FORMAT_R32G32B32_SFLOAT; formatSize = 12; break;
        case 16: attribute.format = VK_FORMAT_R32G32_SFLOAT; formatSize = 8; break;
        default:
            throw std::runtime_error(
                "Unsupported cross-API vertex format " +
                std::to_string(elements[i].format));
        }
        attribute.offset = elements[i].alignedByteOffset;
        m_attributes.push_back(attribute);
        auto stride = std::find_if(m_bindings.begin(), m_bindings.end(),
            [&](const auto& binding) { return binding.binding == elements[i].inputSlot; });
        stride->stride = std::max(stride->stride,
            elements[i].alignedByteOffset + formatSize);
    }
    return *this;
}

Engine::Graphics::IPipelineStateBuilder& VulkanPipelineStateBuilder::SetPrimitiveTopology(PrimitiveTopology t)
{
    switch (t)
    {
        case PrimitiveTopology::PointList: m_topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST; break;
        case PrimitiveTopology::LineList: m_topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST; break;
        case PrimitiveTopology::LineStrip: m_topology = VK_PRIMITIVE_TOPOLOGY_LINE_STRIP; break;
        case PrimitiveTopology::TriangleList: m_topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST; break;
        case PrimitiveTopology::TriangleStrip: m_topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP; break;
    }
    return *this;
}

VkPipeline VulkanPipelineStateBuilder::CreatePipeline(VkPipelineLayout layout, bool depthOnly) const
{
    {
        if (m_vs.empty() || m_ps.empty()) throw std::runtime_error("Vulkan pipeline requires vertex and pixel shaders");
        VkShaderModuleCreateInfo moduleInfo{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
        VkShaderModule vs = VK_NULL_HANDLE, ps = VK_NULL_HANDLE;
        moduleInfo.codeSize = m_vs.size(); moduleInfo.pCode = reinterpret_cast<const uint32_t*>(m_vs.data());
        VkCheck(vkCreateShaderModule(m_device, &moduleInfo, nullptr, &vs), "vkCreateShaderModule(VS)");
        moduleInfo.codeSize = m_ps.size(); moduleInfo.pCode = reinterpret_cast<const uint32_t*>(m_ps.data());
        VkCheck(vkCreateShaderModule(m_device, &moduleInfo, nullptr, &ps), "vkCreateShaderModule(PS)");
        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0] = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO };
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT; stages[0].module = vs; stages[0].pName = "VSMain";
        stages[1] = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO };
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; stages[1].module = ps; stages[1].pName = "PSMain";
        VkPipelineVertexInputStateCreateInfo vertex{ VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
        vertex.vertexBindingDescriptionCount = static_cast<uint32_t>(m_bindings.size()); vertex.pVertexBindingDescriptions = m_bindings.data();
        vertex.vertexAttributeDescriptionCount = static_cast<uint32_t>(m_attributes.size()); vertex.pVertexAttributeDescriptions = m_attributes.data();
        VkPipelineInputAssemblyStateCreateInfo assembly{ VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
        assembly.topology = m_topology;
        VkPipelineViewportStateCreateInfo viewport{ VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
        viewport.viewportCount = 1; viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{ VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
        raster.polygonMode = m_polygonMode; raster.cullMode = m_cullMode; raster.frontFace = m_frontFace; raster.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo multisample{ VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
        multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState colorBlend{};
        colorBlend.blendEnable = m_blend; colorBlend.srcColorBlendFactor = m_srcBlend; colorBlend.dstColorBlendFactor = m_dstBlend;
        colorBlend.colorBlendOp = m_blendOp; colorBlend.srcAlphaBlendFactor = m_srcBlendAlpha; colorBlend.dstAlphaBlendFactor = m_dstBlendAlpha;
        colorBlend.alphaBlendOp = m_blendOpAlpha; colorBlend.colorWriteMask = m_colorWriteMask;
        VkPipelineColorBlendStateCreateInfo blend{ VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
        // Depth only: no colour attachment (the fragment shader's outputs go nowhere).
        blend.attachmentCount = depthOnly ? 0u : 1u; blend.pAttachments = depthOnly ? nullptr : &colorBlend;
        VkPipelineDepthStencilStateCreateInfo depth{ VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
        depth.depthTestEnable = m_depth; depth.depthWriteEnable = m_depthWrite; depth.depthCompareOp = m_depthCompare;
        depth.stencilTestEnable = m_stencilEnable && !depthOnly;   // the depth-only target has no stencil
        depth.front.compareOp = m_stencilCompare;
        depth.front.failOp = m_stencilFailOp;
        depth.front.depthFailOp = m_stencilDepthFailOp;
        depth.front.passOp = m_stencilPassOp;
        depth.front.compareMask = m_stencilReadMask;
        depth.front.writeMask = m_stencilWriteMask;
        depth.front.reference = m_stencilRef;
        depth.back = depth.front;
        VkDynamicState states[] = { VK_DYNAMIC_STATE_VIEWPORT,
            VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_STENCIL_REFERENCE };
        VkPipelineDynamicStateCreateInfo dynamic{ VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
        dynamic.dynamicStateCount = static_cast<uint32_t>(std::size(states)); dynamic.pDynamicStates = states;
        VkGraphicsPipelineCreateInfo pipelineInfo{ VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
        pipelineInfo.stageCount = 2; pipelineInfo.pStages = stages; pipelineInfo.pVertexInputState = &vertex;
        pipelineInfo.pInputAssemblyState = &assembly; pipelineInfo.pViewportState = &viewport;
        pipelineInfo.pRasterizationState = &raster; pipelineInfo.pMultisampleState = &multisample;
        pipelineInfo.pColorBlendState = &blend; pipelineInfo.pDepthStencilState = &depth;
        pipelineInfo.pDynamicState = &dynamic; pipelineInfo.layout = layout; pipelineInfo.renderPass = depthOnly ? m_depthOnlyPass : m_renderPass;
        VkPipeline pipeline = VK_NULL_HANDLE;
        VkResult result = vkCreateGraphicsPipelines(m_device, VulkanPipelineCacheOf(m_device), 1, &pipelineInfo, nullptr, &pipeline);
        vkDestroyShaderModule(m_device, vs, nullptr); vkDestroyShaderModule(m_device, ps, nullptr);
        VkCheck(result, depthOnly ? "vkCreateGraphicsPipelines(depth only)" : "vkCreateGraphicsPipelines");
        return pipeline;
    }
}

std::unique_ptr<Engine::Graphics::IPipelineState> VulkanPipelineStateBuilder::Build()
{
    VkPipelineLayout layout = VK_NULL_HANDLE;
    try
    {
        VkPushConstantRange push{}; push.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT; push.size = 128;
        VkPipelineLayoutCreateInfo layoutInfo{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        const VkDescriptorSetLayout setLayouts[] = { m_materialLayout, m_drawLayout };
        layoutInfo.setLayoutCount = !m_materialLayout ? 0u : m_drawLayout ? 2u : 1u;
        layoutInfo.pSetLayouts = m_materialLayout ? setLayouts : nullptr;
        layoutInfo.pushConstantRangeCount = 1; layoutInfo.pPushConstantRanges = &push;
        VkCheck(vkCreatePipelineLayout(m_device, &layoutInfo, nullptr, &layout), "vkCreatePipelineLayout");
        const bool defers = VulkanDefersPipelines() && !m_vs.empty() && !m_ps.empty();
        const bool depthOnly = m_depthOnlyPass && m_renderPass != m_presentationPass;
        const auto source = defers || depthOnly ? std::make_shared<VulkanPipelineStateBuilder>(*this) : nullptr;
        auto state = defers ? std::make_unique<VulkanPipelineState>(m_device, source, layout, m_materialLayout)
            : std::make_unique<VulkanPipelineState>(m_device, CreatePipeline(layout, false), layout, m_materialLayout);
        // Scene-pass pipelines can draw into shadow maps: their twin is made from this state.
        if (depthOnly) state->SetDepthOnlySource(source);
        return state;
    }
    catch (const std::exception& error)
    {
        if (layout) vkDestroyPipelineLayout(m_device, layout, nullptr);
        m_lastError = error.what();
        return nullptr;
    }
}

VkBlendFactor VulkanPipelineStateBuilder::Blend(int v)
{
    switch (v) { case 0:return VK_BLEND_FACTOR_ZERO; case 1:return VK_BLEND_FACTOR_ONE; case 2:return VK_BLEND_FACTOR_SRC_COLOR;
    case 3:return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR; case 4:return VK_BLEND_FACTOR_SRC_ALPHA; case 5:return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case 6:return VK_BLEND_FACTOR_DST_ALPHA; case 7:return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA; case 8:return VK_BLEND_FACTOR_DST_COLOR;
    case 9:return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR; default:return VK_BLEND_FACTOR_ONE; }
}
VkBlendOp VulkanPipelineStateBuilder::BlendOp(int v) { return static_cast<VkBlendOp>(std::clamp(v, 0, 4)); }
VkCompareOp VulkanPipelineStateBuilder::Compare(int v) { return static_cast<VkCompareOp>(std::clamp(v, 0, 7)); }
VkStencilOp VulkanPipelineStateBuilder::StencilOp(int v)
{
    switch (v)
    {
        case 0: return VK_STENCIL_OP_KEEP;
        case 1: return VK_STENCIL_OP_ZERO;
        case 2: return VK_STENCIL_OP_REPLACE;
        case 3: return VK_STENCIL_OP_INCREMENT_AND_CLAMP;
        case 4: return VK_STENCIL_OP_DECREMENT_AND_CLAMP;
        case 5: return VK_STENCIL_OP_INVERT;
        case 6: return VK_STENCIL_OP_INCREMENT_AND_WRAP;
        case 7: return VK_STENCIL_OP_DECREMENT_AND_WRAP;
        default: return VK_STENCIL_OP_KEEP;
    }
}
}
#endif
