#pragma once
#if defined(ENGINE_VULKAN_ENABLED)
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Renderers/Vulkan/VulkanShaderCompiler.h"
#include "Core/Renderers/Vulkan/VulkanGraphicsBuffer.h"
#include "Core/Renderers/Vulkan/VulkanPipelineStateBuilder.h"
#include "Core/Renderers/Vulkan/VulkanGraphicsContext.h"
#include "Core/Renderers/Vulkan/VulkanGraphicsTexture.h"

namespace Engine::Renderers
{
class VulkanGraphicsProvider : public Engine::Graphics::IGraphicsProvider
{
public:
    VulkanGraphicsProvider(
        VkPhysicalDevice physicalDevice,
        VkDevice device,
        VkRenderPass renderPass,
        VkQueue queue,
        uint32_t queueFamily, bool pipelineStatisticsEnabled);
    ~VulkanGraphicsProvider() override;
    Engine::Graphics::IShaderCompiler* GetShaderCompiler() override { return &m_shaderCompiler; }
    Engine::Graphics::IGraphicsBufferFactory* GetBufferFactory() override { return m_bufferFactory.get(); }
    Engine::Graphics::IPipelineStateFactory* GetPipelineStateFactory() override { return m_pipelineFactory.get(); }
    void SetPresentationRenderPass(VkRenderPass pass) { if (m_pipelineFactory) m_pipelineFactory->SetPresentationRenderPass(pass); }
    Engine::Graphics::IGraphicsContextFactory* GetContextFactory() override { return &m_contextFactory; }
    Engine::Graphics::IGraphicsTextureFactory* GetTextureFactory() override { return m_textureFactory.get(); }
private:
    VulkanShaderCompiler m_shaderCompiler;
    std::unique_ptr<VulkanBufferFactory> m_bufferFactory;
    std::unique_ptr<VulkanPipelineStateFactory> m_pipelineFactory;
    VulkanGraphicsContextFactory m_contextFactory;
    std::shared_ptr<VulkanTextureSystem> m_textureSystem;
    std::unique_ptr<VulkanTextureFactory> m_textureFactory;
};
}
#endif
