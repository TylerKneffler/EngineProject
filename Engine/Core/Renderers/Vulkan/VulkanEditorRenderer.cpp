#include "pch.h"
#if defined(ENGINE_VULKAN_ENABLED)
#include "Core/Renderers/Vulkan/VulkanEditorRenderer.h"
#include "Core/Renderers/Vulkan/VulkanPipelineCompiler.h"
#include "Core/Platform/DebugOutput.h"
#include "Core/Renderers/Vulkan/VulkanView.h"
#include "Core/Renderers/Vulkan/VulkanGraphicsTexture.h"


namespace Engine::Renderers
{
VulkanEditorRenderer::~VulkanEditorRenderer()
{
    if (m_core.GetDevice()) VulkanStopCompiling(m_core.GetDevice());
    m_core.WaitIdle();
    // Textures kept alive for UI frames die while their device still lives.
    VulkanUiTextures::SetHooks({}, {});
}

bool VulkanEditorRenderer::Init(void* hwnd, uint32_t width, uint32_t height)
{
    try
    {
        m_width = width; m_height = height;
        if (!m_core.Init(hwnd, width, height, false, m_graphicsDevice)) return false;
        m_viewContext = { m_core.GetPhysicalDevice(), m_core.GetDevice(),
            m_core.GetOffscreenRenderPass(), m_core.GetCompositionRenderPass() };
        m_provider = std::make_unique<VulkanGraphicsProvider>(
            m_core.GetPhysicalDevice(), m_core.GetDevice(), m_core.GetOffscreenRenderPass(),
            m_core.GetQueue(), m_core.GetQueueFamily(), m_core.PipelineStatisticsEnabled());
        // Game view UI draws in the views' composition pass (VulkanView).
        m_provider->SetPresentationRenderPass(m_core.GetCompositionRenderPass());
        for (uint32_t i = MAX_SRV_SLOTS - 1; i > 0; --i) m_freeSlots.push_back(i);
        return true;
    }
    catch (const std::exception& error)
    {
        Engine::Core::DebugOutput((std::string("[VulkanEditorRenderer] ") + error.what() + "\n").c_str());
        return false;
    }
}

void VulkanEditorRenderer::Resize(uint32_t width, uint32_t height)
{ if (width && height) { m_width = width; m_height = height; m_core.Resize(width, height); m_dirty = true; } }
void VulkanEditorRenderer::Clear(float r, float g, float b, float a)
{ m_clearColor[0] = r; m_clearColor[1] = g; m_clearColor[2] = b; m_clearColor[3] = a; }

void VulkanEditorRenderer::RenderIfNeeded(std::function<void()> drawFn)
{
    m_lastPresentationMilliseconds = 0.0;
    m_lastQueueSubmissionMilliseconds = 0.0;
    try
    {
    if (!m_dirty) return;
    m_dirty = false; m_commandBuffer = m_core.BeginFrame();
    if (!m_commandBuffer) { m_dirty = true; return; }
    if (m_provider)
    {
        auto* factory = m_provider->GetContextFactory();
        factory->SetCommandBuffer(reinterpret_cast<void*>(m_commandBuffer));
        factory->PrepareFrame(m_core.GetFrameIndex());
    }
    // Frees UI images of textures released since (VulkanUiTextures), once no frame uses them.
    VulkanUiTextures::Collect([this](uint64_t token) { return m_core.IsFrameComplete(token); });
    if (m_uiHooks.beginFrame) m_uiHooks.beginFrame();
    if (drawFn) drawFn();
    VkClearValue clear{}; clear.color = { { m_clearColor[0], m_clearColor[1], m_clearColor[2], m_clearColor[3] } };
    VkRenderPassBeginInfo begin{ VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
    begin.renderPass = m_core.GetMainRenderPass(); begin.framebuffer = m_core.GetCurrentFramebuffer();
    begin.renderArea.extent = m_core.GetExtent(); begin.clearValueCount = 1; begin.pClearValues = &clear;
    vkCmdBeginRenderPass(m_commandBuffer, &begin, VK_SUBPASS_CONTENTS_INLINE);
    if (m_uiHooks.render) m_uiHooks.render(reinterpret_cast<void*>(m_commandBuffer));
    vkCmdEndRenderPass(m_commandBuffer);
    m_core.Picture().Record(m_core.GetPhysicalDevice(), m_core.GetDevice(), m_commandBuffer, m_core.GetWindow(),
        m_core.GetCurrentImage(), m_core.GetExtent(), m_core.GetSwapchainFormat());
    if (m_uiHooks.endFrame) m_uiHooks.endFrame();
    m_core.EndFrame(); m_commandBuffer = VK_NULL_HANDLE;
    if (m_uiHooks.presented) m_uiHooks.presented();
    VulkanUiTextures::FrameSubmitted(m_core.GetSubmittedFrameToken());
    m_lastPresentationMilliseconds = m_core.GetLastPresentationMilliseconds();
    m_lastQueueSubmissionMilliseconds = m_core.GetLastQueueSubmissionMilliseconds();
    }
    catch (const std::exception& error)
    {
        Engine::Core::DebugOutput((std::string("[VulkanEditorRenderer] Frame failed: ") +
            error.what() + "\n").c_str());
        m_commandBuffer = VK_NULL_HANDLE;
        m_dirty = false;
    }
}

bool VulkanEditorRenderer::TakeWindowPicture(std::vector<uint8_t>& rgba, uint32_t& width, uint32_t& height)
{
    if (!m_core.Picture().IsRecorded()) { m_dirty = true; return false; }
    m_core.WaitIdle();
    return m_core.Picture().Take(m_core.GetDevice(), rgba, width, height);
}

std::pair<std::pair<void*, void*>, uint32_t> VulkanEditorRenderer::AllocateSrvSlot()
{
    if (m_freeSlots.empty()) throw std::runtime_error("No available Vulkan editor view slots");
    uint32_t slot = m_freeSlots.back(); m_freeSlots.pop_back(); return { { nullptr, nullptr }, slot };
}
void VulkanEditorRenderer::FreeSrvSlot(uint32_t slot)
{
    if (slot && slot < MAX_SRV_SLOTS && std::find(m_freeSlots.begin(), m_freeSlots.end(), slot) == m_freeSlots.end())
        m_freeSlots.push_back(slot);
}
std::unique_ptr<IView> VulkanEditorRenderer::CreateViewBackend() { return std::make_unique<VulkanView>(); }

void VulkanEditorRenderer::SetUiTextureHooks(EditorUiTextureHooks hooks)
{
    const bool active = hooks.registerTexture && hooks.unregisterTexture;
    m_viewContext.registerUiTexture = [registerTexture = std::move(hooks.registerTexture)](
        VkSampler sampler, VkImageView view, VkImageLayout layout) -> void*
    {
        return registerTexture
            ? registerTexture(reinterpret_cast<void*>(sampler), reinterpret_cast<void*>(view),
                              static_cast<uint32_t>(layout))
            : nullptr;
    };
    m_viewContext.unregisterUiTexture = hooks.unregisterTexture;
    // Engine textures shown as UI images (IGraphicsTexture::GetUiHandle).
    if (active)
        VulkanUiTextures::SetHooks(m_viewContext.registerUiTexture, std::move(hooks.unregisterTexture));
    else
        VulkanUiTextures::SetHooks({}, {});
}
}
#endif
