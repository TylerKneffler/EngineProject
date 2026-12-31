#include "pch.h"
#if defined(ENGINE_VULKAN_ENABLED)
#include "Core/Renderers/Vulkan/VulkanGameRenderer.h"
#include "Core/Renderers/Vulkan/VulkanPipelineCompiler.h"
#include "Core/Graphics/GraphicsCommandPacket.h"
#include "Core/Rendering/Lod/DetailBudget.h"

namespace Engine::Renderers
{
VulkanGameRenderer::~VulkanGameRenderer()
{
    // Provider-owned query pools, textures and buffers are destroyed before
    // VulkanRenderCore because of member order. Finish their GPU use first.
    if (m_core.GetDevice()) VulkanStopCompiling(m_core.GetDevice());
    m_core.WaitIdle();
    DestroySceneCapture();
    for (auto pool : m_workerCommandPools)
        if (pool) vkDestroyCommandPool(m_core.GetDevice(), pool, nullptr);
}

bool VulkanGameRenderer::Init(void* hwnd, uint32_t width, uint32_t height)
{
    m_width = width; m_height = height;
    UpdateRenderExtent();
    if (!m_core.Init(hwnd, width, height, true, m_graphicsDevice)) return false;
    m_provider = std::make_unique<VulkanGraphicsProvider>(
        m_core.GetPhysicalDevice(), m_core.GetDevice(), m_core.GetOffscreenRenderPass(),
        m_core.GetQueue(), m_core.GetQueueFamily(), m_core.PipelineStatisticsEnabled());
    m_postProcess.Init(m_core.GetPhysicalDevice(), m_core.GetDevice(),
        m_core.GetOffscreenRenderPass(), m_core.GetMainRenderPass(), m_renderWidth, m_renderHeight);
    // The UI overlay draws inside the composition pass (EndFrame).
    m_provider->SetPresentationRenderPass(m_core.GetMainRenderPass());
    // The composition resolves TAA (VulkanPostProcess::RenderTemporal), so the
    // scene renderer may jitter the camera.
    if (auto* native = dynamic_cast<VulkanGraphicsContextFactory*>(m_provider->GetContextFactory()))
        native->SetTemporalAntiAliasingSupported(true);
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        VkCommandPoolCreateInfo pool{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
        pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pool.queueFamilyIndex = m_core.GetQueueFamily();
        VkCheck(vkCreateCommandPool(m_core.GetDevice(), &pool, nullptr,
            &m_workerCommandPools[slot]), "vkCreateCommandPool(worker)");
        VkCommandBufferAllocateInfo allocate{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
        allocate.commandPool = m_workerCommandPools[slot];
        allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocate.commandBufferCount = 1;
        VkCheck(vkAllocateCommandBuffers(m_core.GetDevice(), &allocate,
            &m_workerCommandBuffers[slot]), "vkAllocateCommandBuffers(worker)");
    }
    return true;
}

void VulkanGameRenderer::Resize(uint32_t width, uint32_t height)
{
    if (width && height)
    {
        m_core.WaitIdle();
        m_width = width; m_height = height;
        UpdateRenderExtent();
        m_core.Resize(width, height);
        m_postProcess.Resize(m_renderWidth, m_renderHeight);
        DestroySceneCapture();
    }
}

// The scene (its colour, depth, TAA history and bloom images) at the output size times the
// render scale; the composition samples it over the whole output, upscaling it (as DX12's
// UpdateRenderExtent). Vulkan drew full size whatever the preset said (D2, 2026-12-07).
void VulkanGameRenderer::UpdateRenderExtent()
{
    const auto scaled = [scale = m_renderScale](uint32_t extent) {
        return std::clamp(static_cast<uint32_t>(std::lround(static_cast<double>(extent) * scale)),
            1u, std::max(1u, extent));
    };
    m_renderWidth = scaled(m_width);
    m_renderHeight = scaled(m_height);
}

void VulkanGameRenderer::ApplyRenderScale(float scale)
{
    const float previous = m_renderScale;
    SetRenderScale(scale);
    if (m_renderScale == previous || !m_core.GetDevice()) return;
    // Frames in flight still use the current images.
    m_core.WaitIdle();
    UpdateRenderExtent();
    m_postProcess.Resize(m_renderWidth, m_renderHeight);
}

// Recording side of a pipelined frame: hand out the other recording slot,
// once the GPU has finished the frame that last recorded into it (its
// upload rings and readbacks are then free), while the render thread may
// still be replaying the previous frame.
void VulkanGameRenderer::BeginRecording()
{
    m_pipelined.store(true);
    const uint32_t slot = (m_recordSlot + 1u) % m_recordSlotCount;
    m_recordSlot = slot;
    m_core.WaitForSerial(m_recordSlotToken[slot].load());
    if (m_provider)
        if (auto* native = dynamic_cast<VulkanGraphicsContextFactory*>(m_provider->GetContextFactory()))
            native->PrepareRecordingFrame(slot);
    std::lock_guard lock(m_recordQueueMutex);
    m_recordQueue.push_back(slot);
}

void VulkanGameRenderer::BeginFrame()
{
    m_commandBuffer = m_core.BeginFrame();
    m_workerCommandsReady = false;
    m_renderPassActive = false;
    const bool pipelined = m_pipelined.load();
    if (pipelined)
    {
        std::lock_guard lock(m_recordQueueMutex);
        m_replayRecordSlot = UINT32_MAX;
        if (!m_recordQueue.empty())
        {
            m_replayRecordSlot = m_recordQueue.front();
            m_recordQueue.pop_front();
        }
    }
    if (m_commandBuffer && m_provider)
    {
        auto* factory = m_provider->GetContextFactory();
        factory->SetCommandBuffer(reinterpret_cast<void*>(m_commandBuffer));
        // The post-process scene pass registers its depth for copies.
        auto* native = dynamic_cast<VulkanGraphicsContextFactory*>(factory);
        if (native)
            native->SetSceneDepthCopySupported(true);
        if (pipelined && native)
            native->PrepareReplayFrame(m_core.GetFrameIndex(), m_commandBuffer);
        else if (!m_workerRecordingEnabled)
            factory->PrepareFrame(m_core.GetFrameIndex());
    }
}

void VulkanGameRenderer::BeginMainRenderPass(const float color[4])
{
    if (!m_commandBuffer || m_renderPassActive) return;
    memcpy(m_clearColor, color, sizeof(m_clearColor));
    m_postProcess.BeginScene(m_commandBuffer, m_clearColor);
    m_renderPassActive = true;
}

void VulkanGameRenderer::Clear(float r, float g, float b, float a)
{ const float color[] = { r, g, b, a }; BeginMainRenderPass(color); }

void VulkanGameRenderer::EndFrame()
{
    if (!m_commandBuffer) return;
    if (!m_renderPassActive) { const float color[] = { 0.1f, 0.1f, 0.1f, 1.0f }; BeginMainRenderPass(color); }
    if (m_provider && m_provider->GetContextFactory())
    {
        auto* factory = m_provider->GetContextFactory();
        factory->FinalizeFrame();
        m_frameTelemetry = factory->GetFrameTimingTelemetry();
    }
    m_postProcess.EndScene(m_commandBuffer);
    const auto extent = m_core.GetExtent();
    m_postProcess.BeginComposition(m_commandBuffer,
        m_core.GetCurrentFramebuffer(), extent.width, extent.height, m_clearColor);
    // Screen-space UI on the composed output, in the same render pass
    // (IGameRenderer::SetOverlayCommands).
    if (const auto overlay = TakeOverlayCommands(); overlay && m_provider)
    {
        auto* factory = m_provider->GetContextFactory();
        factory->SetCommandBuffer(reinterpret_cast<void*>(m_commandBuffer));
        if (auto context = factory->CreateContext()) overlay->Replay(*context);
    }
    m_postProcess.EndComposition(m_commandBuffer);
    if (m_captureRequested) RecordSceneCapture();
    m_core.EndFrame();
    // The recording slot this frame used is free again once this submission
    // completes (BeginRecording waits for it).
    if (m_replayRecordSlot < MaxRecordSlots)
        m_recordSlotToken[m_replayRecordSlot].store(m_core.GetSubmittedFrameToken());
    m_replayRecordSlot = UINT32_MAX;
    m_frameTelemetry.cpuPresentationMilliseconds =
        m_core.GetLastPresentationMilliseconds();
    m_frameTelemetry.cpuSubmissionMilliseconds =
        m_core.GetLastQueueSubmissionMilliseconds();
    // DXGI's flip-model designation does not apply to Vulkan swap chains.
    m_frameTelemetry.flipModelSwapChain = false;
    m_commandBuffer = VK_NULL_HANDLE; m_renderPassActive = false;
}

void VulkanGameRenderer::DestroySceneCapture()
{
    const VkDevice device = m_core.GetDevice();
    if (device && m_captureBuffer) vkDestroyBuffer(device, m_captureBuffer, nullptr);
    if (device && m_captureMemory) vkFreeMemory(device, m_captureMemory, nullptr);
    m_captureBuffer = VK_NULL_HANDLE;
    m_captureMemory = VK_NULL_HANDLE;
}

// Copies the composed swap-chain image (bloom, tone mapping, grading, output
// encoding: what the window shows), as DX11 does. It used to copy the HDR
// scene color before post-processing, so Vulkan/DX12 captures lacked bloom
// and grading and looked unlike DX11's. Runs after the composition pass,
// whose render pass leaves the image in PRESENT_SRC_KHR.
void VulkanGameRenderer::RecordSceneCapture()
{
    const VkDevice device = m_core.GetDevice();
    const VkExtent2D extent = m_core.GetExtent();
    const VkDeviceSize bytes = static_cast<VkDeviceSize>(extent.width) * extent.height * 4;
    // A resize since the last capture needs a buffer of the new size.
    if (m_captureBuffer && (m_captureWidth != extent.width || m_captureHeight != extent.height))
    {
        vkDeviceWaitIdle(device);
        vkDestroyBuffer(device, m_captureBuffer, nullptr);
        vkFreeMemory(device, m_captureMemory, nullptr);
        m_captureBuffer = VK_NULL_HANDLE;
        m_captureMemory = VK_NULL_HANDLE;
    }
    m_captureWidth = extent.width;
    m_captureHeight = extent.height;
    m_captureFormat = m_core.GetSwapchainFormat();
    if (!m_captureBuffer)
    {
        VkBufferCreateInfo info{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
        info.size = bytes;
        info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VkCheck(vkCreateBuffer(device, &info, nullptr, &m_captureBuffer),
            "vkCreateBuffer(scene capture)");
        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device, m_captureBuffer, &requirements);
        VkMemoryAllocateInfo allocation{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        allocation.allocationSize = requirements.size;
        // Every host-visible, coherent type the buffer allows, cached ones first (the CPU reads
        // it back). The allocation comes at the end of a run, under the most memory pressure: a
        // Low-preset Midtown run failed it intermittently with OUT_OF_DEVICE_MEMORY (2026-12-07).
        VkPhysicalDeviceMemoryProperties properties{};
        vkGetPhysicalDeviceMemoryProperties(m_core.GetPhysicalDevice(), &properties);
        constexpr VkMemoryPropertyFlags readable =
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        VkResult result = VK_ERROR_OUT_OF_DEVICE_MEMORY;
        for (const bool cached : { true, false })
            for (uint32_t index = 0; index < properties.memoryTypeCount && result != VK_SUCCESS; ++index)
            {
                const VkMemoryPropertyFlags flags = properties.memoryTypes[index].propertyFlags;
                if (!(requirements.memoryTypeBits & (1u << index)) || (flags & readable) != readable ||
                    ((flags & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) != 0) != cached)
                    continue;
                allocation.memoryTypeIndex = index;
                result = vkAllocateMemory(device, &allocation, nullptr, &m_captureMemory);
            }
        if (result != VK_SUCCESS)
        {
            const auto video = Engine::Rendering::DetailBudget::SampleVideoMemory();
            std::fprintf(stderr, "[Vulkan] scene capture: %llu bytes failed in every host-visible type;"
                " video memory %llu of %llu MB\n",
                static_cast<unsigned long long>(allocation.allocationSize),
                static_cast<unsigned long long>(video.usageBytes >> 20),
                static_cast<unsigned long long>(video.budgetBytes >> 20));
            VkCheck(result, "vkAllocateMemory(scene capture)");
        }
        VkCheck(vkBindBufferMemory(device, m_captureBuffer,
            m_captureMemory, 0), "vkBindBufferMemory(scene capture)");
    }
    VkImageMemoryBarrier before{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    before.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    before.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    before.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    before.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    before.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    before.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    before.image = m_core.GetCurrentImage();
    before.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    before.subresourceRange.levelCount = 1;
    before.subresourceRange.layerCount = 1;
    vkCmdPipelineBarrier(m_commandBuffer,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr,
        1, &before);
    VkBufferImageCopy region{};
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent = {extent.width, extent.height, 1};
    vkCmdCopyImageToBuffer(m_commandBuffer, before.image,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, m_captureBuffer, 1, &region);
    VkImageMemoryBarrier after = before;
    after.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    after.dstAccessMask = 0;
    after.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    after.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    vkCmdPipelineBarrier(m_commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr,
        1, &after);
    VkBufferMemoryBarrier host{ VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER };
    host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    host.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    host.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    host.buffer = m_captureBuffer;
    host.size = bytes;
    vkCmdPipelineBarrier(m_commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1, &host, 0, nullptr);
    m_captureRequested = false;
}

bool VulkanGameRenderer::ReadSceneCaptureRGBA(std::vector<uint8_t>& pixels,
    uint32_t& width, uint32_t& height)
{
    if (!m_captureMemory || !m_captureWidth || !m_captureHeight) return false;
    // 8-bit swap-chain formats only (the core prefers B8G8R8A8_UNORM).
    bool swapRedBlue = false;
    switch (m_captureFormat)
    {
    case VK_FORMAT_B8G8R8A8_UNORM: case VK_FORMAT_B8G8R8A8_SRGB: swapRedBlue = true; break;
    case VK_FORMAT_R8G8B8A8_UNORM: case VK_FORMAT_R8G8B8A8_SRGB: break;
    default: return false;
    }
    void* mapped = nullptr;
    if (vkMapMemory(m_core.GetDevice(), m_captureMemory, 0,
        VK_WHOLE_SIZE, 0, &mapped) != VK_SUCCESS || !mapped) return false;
    const auto* source = static_cast<const uint8_t*>(mapped);
    pixels.assign(source, source + static_cast<size_t>(m_captureWidth) * m_captureHeight * 4);
    vkUnmapMemory(m_core.GetDevice(), m_captureMemory);
    if (swapRedBlue)
        for (size_t index = 0; index < pixels.size(); index += 4)
            std::swap(pixels[index], pixels[index + 2]);
    width = m_captureWidth;
    height = m_captureHeight;
    return true;
}

std::unique_ptr<Engine::Graphics::IGraphicsContext> VulkanGameRenderer::CreateFrameGraphicsContext()
{
    if (!m_commandBuffer || !m_provider)
        return nullptr;
    auto* factory = m_provider->GetContextFactory();
    factory->SetCommandBuffer(reinterpret_cast<void*>(m_commandBuffer));
    return factory->CreateContext();
}

bool VulkanGameRenderer::RecordWorkerCommands(const Engine::Graphics::GraphicsCommandPacket& packet)
{
    if (!m_commandBuffer) return false;
    const auto slot = m_core.GetFrameIndex();
    VkCheck(vkResetCommandPool(m_core.GetDevice(), m_workerCommandPools[slot], 0),
        "vkResetCommandPool(worker)");
    VkCommandBuffer command = m_workerCommandBuffers[slot];
    VkCommandBufferBeginInfo begin{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VkCheck(vkBeginCommandBuffer(command, &begin), "vkBeginCommandBuffer(worker)");
    auto* factory = static_cast<VulkanGraphicsContextFactory*>(
        m_provider->GetContextFactory());
    factory->PrepareFrameForCommandBuffer(slot, command);
    auto context = factory->CreateContextForCommandBuffer(
        reinterpret_cast<void*>(command));
    if (!context) return false;
    packet.Replay(*context);
    VkCheck(vkEndCommandBuffer(command), "vkEndCommandBuffer(worker)");
    m_workerCommandsReady = true;
    return true;
}

void VulkanGameRenderer::SubmitWorkerCommands()
{
    if (!m_workerCommandsReady) return;
    m_core.SetPreFrameCommandBuffer(m_workerCommandBuffers[m_core.GetFrameIndex()]);
    m_workerCommandsReady = false;
}
}
#endif
