#pragma once
#if defined(ENGINE_VULKAN_ENABLED)
#include "Core/Graphics/IPipelineState.h"
#include "Core/Renderers/Vulkan/VulkanCommon.h"
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

namespace Engine::Renderers
{
class VulkanPipelineStateBuilder;

class VulkanPipelineState : public Engine::Graphics::IPipelineState
{
public:
    VulkanPipelineState(VkDevice device, VkPipeline pipeline, VkPipelineLayout layout,
        VkDescriptorSetLayout materialLayout = VK_NULL_HANDLE)
        : m_device(device), m_pipeline(pipeline), m_layout(layout), m_materialLayout(materialLayout) {}
    // Compiled when it is first drawn with, or before that by VulkanPipelineCompiler.h.
    VulkanPipelineState(VkDevice device, std::shared_ptr<const VulkanPipelineStateBuilder> source, VkPipelineLayout layout,
        VkDescriptorSetLayout materialLayout);
    ~VulkanPipelineState() override;
    void* GetNativeHandle() const override { return reinterpret_cast<void*>(GetPipeline()); }
    // Throws when it could not be compiled.
    VkPipeline GetPipeline() const
    {
        const VkPipeline pipeline = m_pipeline.load(std::memory_order_acquire);
        return pipeline ? pipeline : Compile();
    }
    VkDevice GetDevice() const { return m_device; }
    VkPipelineLayout GetLayout() const { return m_layout; }
    // Pipelines built with the same material set layout have identically defined (compatible)
    // pipeline layouts: a set bound for one stays bound for the next (VulkanTextureSystem::IsBound).
    VkDescriptorSetLayout GetMaterialLayout() const { return m_materialLayout; }
    // The same state built against the depth-only render pass (shadow maps have no colour
    // attachment), made from `source` the first time it is bound in one (thread-safe); the
    // pipeline itself when it cannot be made.
    VkPipeline GetDepthOnlyPipeline() const;
    void SetDepthOnlySource(std::shared_ptr<const VulkanPipelineStateBuilder> source) { m_source = std::move(source); }
private:
    VkPipeline Compile() const;
    VkDevice m_device;
    mutable std::atomic<VkPipeline> m_pipeline;
    mutable std::mutex m_compileMutex;
    std::shared_ptr<const VulkanPipelineStateBuilder> m_deferred;
    VkPipelineLayout m_layout;
    VkDescriptorSetLayout m_materialLayout = VK_NULL_HANDLE;
    std::shared_ptr<const VulkanPipelineStateBuilder> m_source;
    mutable std::mutex m_depthOnlyMutex;
    mutable VkPipeline m_depthOnly = VK_NULL_HANDLE;
    mutable bool m_depthOnlyTried = false;
};

class VulkanComputePipeline final : public Engine::Graphics::IPipelineState
{
public:
    VulkanComputePipeline(VkDevice device, VkPipeline pipeline,
        VkPipelineLayout layout, VkDescriptorSetLayout setLayout)
        : m_device(device), m_pipeline(pipeline), m_layout(layout),
          m_setLayout(setLayout) {}
    ~VulkanComputePipeline() override;
    void* GetNativeHandle() const override
    { return reinterpret_cast<void*>(m_pipeline); }
    VkPipeline GetPipeline() const { return m_pipeline; }
    VkPipelineLayout GetLayout() const { return m_layout; }
    VkDescriptorSetLayout GetSetLayout() const { return m_setLayout; }
private:
    VkDevice m_device;
    VkPipeline m_pipeline;
    VkPipelineLayout m_layout;
    VkDescriptorSetLayout m_setLayout;
};

class VulkanPipelineStateBuilder : public Engine::Graphics::IPipelineStateBuilder
{
public:
    VulkanPipelineStateBuilder(
        VkDevice device,
        VkRenderPass renderPass,
        VkDescriptorSetLayout materialLayout, VkRenderPass presentationPass = VK_NULL_HANDLE,
        VkDescriptorSetLayout drawLayout = VK_NULL_HANDLE, VkRenderPass depthOnlyPass = VK_NULL_HANDLE)
        : m_device(device), m_renderPass(renderPass), m_materialLayout(materialLayout),
          m_presentationPass(presentationPass), m_drawLayout(drawLayout), m_depthOnlyPass(depthOnlyPass) {}
    Engine::Graphics::IPipelineStateBuilder& SetVertexShader(const Engine::Graphics::IShader* shader) override;
    Engine::Graphics::IPipelineStateBuilder& SetPixelShader(const Engine::Graphics::IShader* shader) override;
    Engine::Graphics::IPipelineStateBuilder& SetFillMode(bool wireframe) override;
    Engine::Graphics::IPipelineStateBuilder& SetCullMode(bool cullBackFaces) override;
    Engine::Graphics::IPipelineStateBuilder& SetFrontCounterClockwise(bool ccw) override;
    Engine::Graphics::IPipelineStateBuilder& SetDepthClipEnable(bool enable) override;
    Engine::Graphics::IPipelineStateBuilder& SetBlendEnable(bool enable) override;
    Engine::Graphics::IPipelineStateBuilder& SetSrcBlend(int mode) override;
    Engine::Graphics::IPipelineStateBuilder& SetDestBlend(int mode) override;
    Engine::Graphics::IPipelineStateBuilder& SetBlendOp(int op) override;
    Engine::Graphics::IPipelineStateBuilder& SetSrcBlendAlpha(int mode) override;
    Engine::Graphics::IPipelineStateBuilder& SetDestBlendAlpha(int mode) override;
    Engine::Graphics::IPipelineStateBuilder& SetBlendOpAlpha(int op) override;
    Engine::Graphics::IPipelineStateBuilder& SetDepthEnable(bool enable) override;
    Engine::Graphics::IPipelineStateBuilder& SetDepthWriteEnable(bool enable) override;
    Engine::Graphics::IPipelineStateBuilder& SetDepthFunc(int func) override;
    Engine::Graphics::IPipelineStateBuilder& SetStencilEnable(bool enable) override;
    Engine::Graphics::IPipelineStateBuilder& SetStencilReadMask(uint8_t mask) override;
    Engine::Graphics::IPipelineStateBuilder& SetStencilWriteMask(uint8_t mask) override;
    Engine::Graphics::IPipelineStateBuilder& SetStencilFunc(int func) override;
    Engine::Graphics::IPipelineStateBuilder& SetStencilFailOp(int op) override;
    Engine::Graphics::IPipelineStateBuilder& SetStencilDepthFailOp(int op) override;
    Engine::Graphics::IPipelineStateBuilder& SetStencilPassOp(int op) override;
    Engine::Graphics::IPipelineStateBuilder& SetStencilRef(uint32_t ref) override;
    Engine::Graphics::IPipelineStateBuilder& SetColorWriteMask(uint8_t mask) override;
    Engine::Graphics::IPipelineStateBuilder& SetInputLayout(const VertexElement* elements, uint32_t count) override;
    Engine::Graphics::IPipelineStateBuilder& SetPrimitiveTopology(PrimitiveTopology topology) override;
    Engine::Graphics::IPipelineStateBuilder& SetRenderTargetFormat(int format, int depthFormat = -1) override;
    // The swap chain's render pass (the composition pass's), when the
    // renderer registered one.
    Engine::Graphics::IPipelineStateBuilder& SetPresentationTarget() override
    { if (m_presentationPass) m_renderPass = m_presentationPass; return *this; }
    std::unique_ptr<Engine::Graphics::IPipelineState> Build() override;
    std::string GetLastError() const override { return m_lastError; }
    // The pipeline of this state on `layout`, against the builder's render pass or (`depthOnly`)
    // the depth-only one, no colour attachment. Throws on failure.
    VkPipeline CreatePipeline(VkPipelineLayout layout, bool depthOnly) const;
private:
    static VkBlendFactor Blend(int value);
    static VkBlendOp BlendOp(int value);
    static VkCompareOp Compare(int value);
    static VkStencilOp StencilOp(int value);
    VkDevice m_device;
    VkRenderPass m_renderPass;
    VkDescriptorSetLayout m_materialLayout;
    VkRenderPass m_presentationPass = VK_NULL_HANDLE;
    // Set 1, the per-draw buffers (VulkanTextureSystem::GetDrawSetLayout).
    VkDescriptorSetLayout m_drawLayout = VK_NULL_HANDLE;
    // The factory's depth-only render pass (shadow maps): pipelines get a depth-only twin.
    VkRenderPass m_depthOnlyPass = VK_NULL_HANDLE;
    std::vector<uint8_t> m_vs;
    std::vector<uint8_t> m_ps;
    std::vector<VkVertexInputBindingDescription> m_bindings;
    std::vector<VkVertexInputAttributeDescription> m_attributes;
    VkPolygonMode m_polygonMode = VK_POLYGON_MODE_FILL;
    VkCullModeFlags m_cullMode = VK_CULL_MODE_BACK_BIT;
    VkFrontFace m_frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    bool m_blend = false;
    VkBlendFactor m_srcBlend = VK_BLEND_FACTOR_ONE;
    VkBlendFactor m_dstBlend = VK_BLEND_FACTOR_ZERO;
    VkBlendOp m_blendOp = VK_BLEND_OP_ADD;
    VkBlendFactor m_srcBlendAlpha = VK_BLEND_FACTOR_ONE;
    VkBlendFactor m_dstBlendAlpha = VK_BLEND_FACTOR_ZERO;
    VkBlendOp m_blendOpAlpha = VK_BLEND_OP_ADD;
    bool m_depth = true;
    bool m_depthWrite = true;
    VkCompareOp m_depthCompare = VK_COMPARE_OP_GREATER; // reverse-Z (Graphics/DepthConvention.h)
    bool m_stencilEnable = false;
    uint8_t m_stencilReadMask = 0xFF;
    uint8_t m_stencilWriteMask = 0xFF;
    VkCompareOp m_stencilCompare = VK_COMPARE_OP_ALWAYS;
    VkStencilOp m_stencilFailOp = VK_STENCIL_OP_KEEP;
    VkStencilOp m_stencilDepthFailOp = VK_STENCIL_OP_KEEP;
    VkStencilOp m_stencilPassOp = VK_STENCIL_OP_KEEP;
    uint32_t m_stencilRef = 0;
    uint8_t m_colorWriteMask = 0xF;
    VkPrimitiveTopology m_topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    std::string m_lastError;
};

class VulkanPipelineStateFactory : public Engine::Graphics::IPipelineStateFactory
{
public:
    VulkanPipelineStateFactory(
        VkDevice device,
        VkRenderPass renderPass,
        VkDescriptorSetLayout materialLayout, VkDescriptorSetLayout drawLayout = VK_NULL_HANDLE)
        : m_device(device), m_renderPass(renderPass), m_materialLayout(materialLayout),
          m_drawLayout(drawLayout), m_depthOnlyPass(VulkanCreateDepthOnlyRenderPass(device, false)) {}
    ~VulkanPipelineStateFactory() override
    {
        if (m_depthOnlyPass) vkDestroyRenderPass(m_device, m_depthOnlyPass, nullptr);
    }
    std::unique_ptr<Engine::Graphics::IPipelineStateBuilder> CreateBuilder() override
    {
        return std::make_unique<VulkanPipelineStateBuilder>(
            m_device, m_renderPass, m_materialLayout, m_presentationPass, m_drawLayout, m_depthOnlyPass);
    }
    // Render pass of the presented image (game renderer composition pass);
    // SetPresentationTarget builds against it.
    void SetPresentationRenderPass(VkRenderPass pass) { m_presentationPass = pass; }
    std::unique_ptr<Engine::Graphics::IPipelineState> CreateComputePipeline(
        const Engine::Graphics::IShader* shader) override;
private:
    VkDevice m_device;
    VkRenderPass m_renderPass;
    VkDescriptorSetLayout m_materialLayout;
    VkDescriptorSetLayout m_drawLayout = VK_NULL_HANDLE;
    VkRenderPass m_presentationPass = VK_NULL_HANDLE;
    VkRenderPass m_depthOnlyPass = VK_NULL_HANDLE;
};
}
#endif
