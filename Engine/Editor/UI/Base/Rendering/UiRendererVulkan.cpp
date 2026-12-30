#include "pch.h"
#if defined(ENGINE_VULKAN_ENABLED)
#include "Editor/UI/Base/Rendering/UiRendererShared.h"

#include "Core/Renderers/Vulkan/VulkanEditorRenderer.h"
#include "Core/Renderers/Vulkan/VulkanShaderCompiler.h"
#include "Core/Renderers/Vulkan/VulkanQueueMutex.h"
#include <mutex>
#include <unordered_map>

namespace Engine::Editor
{
namespace
{
using Engine::Renderers::VkCheck;

// Descriptor sets of the images that views and previews show. Shared with the renderer's texture hooks, which may
// outlive the UI.
class ImageSets
{
public:
    explicit ImageSets(VkDevice device) : m_device(device)
    {
        VkDescriptorSetLayoutBinding binding{ 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
        VkDescriptorSetLayoutCreateInfo info{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
        info.bindingCount = 1;
        info.pBindings = &binding;
        VkCheck(vkCreateDescriptorSetLayout(m_device, &info, nullptr, &m_layout), "UI image layout");
    }
    ~ImageSets() { Destroy(); }
    ImageSets(const ImageSets&) = delete;
    ImageSets& operator=(const ImageSets&) = delete;

    VkDescriptorSetLayout Layout() const { return m_layout; }

    void* Add(VkSampler sampler, VkImageView view, VkImageLayout layout)
    {
        std::lock_guard lock(m_mutex);
        if (!m_device) return nullptr;
        VkDescriptorSet set = VK_NULL_HANDLE;
        if (!m_free.empty()) { set = m_free.back(); m_free.pop_back(); }
        else
        {
            if (m_pools.empty() || m_used == SetsPerPool)
            {
                const VkDescriptorPoolSize size{ VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, SetsPerPool };
                VkDescriptorPoolCreateInfo info{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
                info.maxSets = SetsPerPool;
                info.poolSizeCount = 1;
                info.pPoolSizes = &size;
                VkDescriptorPool pool = VK_NULL_HANDLE;
                VkCheck(vkCreateDescriptorPool(m_device, &info, nullptr, &pool), "UI image pool");
                m_pools.push_back(pool);
                m_used = 0;
            }
            VkDescriptorSetAllocateInfo info{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
            info.descriptorPool = m_pools.back();
            info.descriptorSetCount = 1;
            info.pSetLayouts = &m_layout;
            VkCheck(vkAllocateDescriptorSets(m_device, &info, &set), "UI image set");
            ++m_used;
        }
        const VkDescriptorImageInfo image{ sampler, view, layout };
        VkWriteDescriptorSet write{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        write.dstSet = set;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.pImageInfo = &image;
        vkUpdateDescriptorSets(m_device, 1, &write, 0, nullptr);
        return reinterpret_cast<void*>(set);
    }

    // The renderer calls this once no frame in flight shows the image.
    void Remove(void* set)
    {
        std::lock_guard lock(m_mutex);
        if (m_device && set) m_free.push_back(reinterpret_cast<VkDescriptorSet>(set));
    }

    void Destroy()
    {
        std::lock_guard lock(m_mutex);
        if (!m_device) return;
        for (const VkDescriptorPool pool : m_pools) vkDestroyDescriptorPool(m_device, pool, nullptr);
        if (m_layout) vkDestroyDescriptorSetLayout(m_device, m_layout, nullptr);
        m_pools.clear();
        m_free.clear();
        m_layout = VK_NULL_HANDLE;
        m_device = VK_NULL_HANDLE;
    }

private:
    static constexpr uint32_t SetsPerPool = 1024;
    std::mutex m_mutex;
    VkDevice m_device;
    VkDescriptorSetLayout m_layout = VK_NULL_HANDLE;
    std::vector<VkDescriptorPool> m_pools;
    std::vector<VkDescriptorSet> m_free;
    uint32_t m_used = 0;
};

class UiRendererVulkan final : public IUiRenderer
{
public:
    explicit UiRendererVulkan(::Engine::Renderers::VulkanEditorRenderer& renderer)
        : m_core(renderer.GetRenderCore()), m_device(m_core.GetDevice()), m_images(std::make_shared<ImageSets>(m_device)) {}

    // The caller has waited for the GPU (IEditorUiBackend::Shutdown).
    ~UiRendererVulkan() override
    {
        for (auto& [handle, window] : m_windows) Destroy(window);
        if (m_commandPool) vkDestroyCommandPool(m_device, m_commandPool, nullptr);
        for (Slot& slot : m_slots)
            for (HostBuffer* buffer : { &slot.geometry.vertices, &slot.geometry.indices, &slot.font }) buffer->Destroy(m_device);
        if (m_plain) vkDestroyPipeline(m_device, m_plain, nullptr);
        if (m_textured) vkDestroyPipeline(m_device, m_textured, nullptr);
        if (m_pipelineLayout) vkDestroyPipelineLayout(m_device, m_pipelineLayout, nullptr);
        if (m_pool) vkDestroyDescriptorPool(m_device, m_pool, nullptr);
        if (m_fontLayout) vkDestroyDescriptorSetLayout(m_device, m_fontLayout, nullptr);
        m_images->Destroy();
    }

    bool Create(::Engine::Renderers::VulkanEditorRenderer& renderer, std::string& error)
    {
        ::Engine::Renderers::VulkanShaderCompiler compiler;
        const std::string path = std::string(ENGINE_SHADERS_PATH) + UiShaderFile;
        using Profile = ::Engine::Graphics::IShaderCompiler::CompileProfile;
        const auto vertex = compiler.CompileFromFile(path, "VSMain", Profile::VS_5_0);
        const auto plain = vertex ? compiler.CompileFromFile(path, "PSMain", Profile::PS_5_0) : nullptr;
        const auto textured = plain ? compiler.CompileFromFile(path, "PSTextured", Profile::PS_5_0) : nullptr;
        if (!textured) { error = compiler.GetLastError() + " Build the VulkanShaders target."; return false; }
        try
        {
            CreateLayouts();
            const VkShaderModule modules[] = { Module(*vertex), Module(*plain), Module(*textured) };
            const auto pipelines = [&]
            {
                m_plain = CreatePipeline(modules[0], modules[1]);
                m_textured = CreatePipeline(modules[0], modules[2]);
            };
            try { pipelines(); }
            catch (...) { for (const VkShaderModule module : modules) vkDestroyShaderModule(m_device, module, nullptr); throw; }
            for (const VkShaderModule module : modules) vkDestroyShaderModule(m_device, module, nullptr);
        }
        catch (const std::exception& failure) { error = std::string("Could not create the UI's Vulkan pipelines: ") + failure.what(); return false; }
        renderer.SetUiTextureHooks({
            [images = m_images](void* sampler, void* view, uint32_t layout)
            { return images->Add(reinterpret_cast<VkSampler>(sampler), reinterpret_cast<VkImageView>(view), static_cast<VkImageLayout>(layout)); },
            [images = m_images](void* texture) { images->Remove(texture); } });
        return true;
    }

    void Render(const std::vector<const UiKit::DrawList*>& lists, const UiKit::FontAtlas& fonts, UiKit::Vec2 size, void* commandBuffer) override
    {
        const auto commands = reinterpret_cast<VkCommandBuffer>(commandBuffer);
        if (!commands) return;
        // BeginFrame has waited for the frame that used this slot last.
        Slot& slot = m_slots[m_slot = m_frame++ % SlotCount];
        if (slot.fontVersion != fonts.Version() || !slot.font.data)
        {
            if (slot.font.Grow(*this, std::max<size_t>(FontBytes(fonts), 4), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT))
            {
                const VkDescriptorBufferInfo buffer{ slot.font.buffer, 0, VK_WHOLE_SIZE };
                VkWriteDescriptorSet write{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
                write.dstSet = slot.fontSet;
                write.descriptorCount = 1;
                write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                write.pBufferInfo = &buffer;
                vkUpdateDescriptorSets(m_device, 1, &write, 0, nullptr);
            }
            if (!fonts.Pixels().empty()) std::memcpy(slot.font.data, fonts.Pixels().data(), fonts.Pixels().size());
            slot.fontVersion = fonts.Version();
        }

        Draw(commands, lists, slot.geometry, fonts, {}, size, m_core.GetExtent());
    }

    void RenderWindows(const std::vector<UiWindowTarget>& targets, const UiKit::FontAtlas& fonts) override
    {
        // The slot of this frame, whose glyphs the main window has just brought up to date.
        Slot& slot = m_slots[m_slot];
        if (targets.empty() || !slot.font.data || slot.fontVersion != fonts.Version()) return;
        BeginCommands(slot);
        std::vector<VkSemaphore> acquired, finished;
        std::vector<VkPipelineStageFlags> stages;
        std::vector<VkSwapchainKHR> chains;
        std::vector<uint32_t> images;
        std::vector<WindowTarget*> drawn;
        for (const UiWindowTarget& target : targets)
        {
            WindowTarget& window = m_windows[target.window];
            uint32_t image = 0;
            if (!Prepare(window, target) || !Acquire(window, image)) continue;
            VkClearValue clear{};
            clear.color = { { 0.f, 0.f, 0.f, 1.f } };
            VkRenderPassBeginInfo begin{ VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
            begin.renderPass = m_core.GetMainRenderPass();
            begin.framebuffer = window.images[image].framebuffer;
            begin.renderArea.extent = window.extent;
            begin.clearValueCount = 1;
            begin.pClearValues = &clear;
            vkCmdBeginRenderPass(slot.commands, &begin, VK_SUBPASS_CONTENTS_INLINE);
            Draw(slot.commands, *target.lists, window.geometry[m_slot], fonts, target.rect.Min(),
                { static_cast<float>(window.extent.width), static_cast<float>(window.extent.height) }, window.extent);
            vkCmdEndRenderPass(slot.commands);
            if (window.canCopy) m_core.Picture().Record(m_core.GetPhysicalDevice(), m_device, slot.commands, target.window, window.images[image].image,
                window.extent, m_core.GetSwapchainFormat());
            acquired.push_back(window.acquired[m_slot]);
            stages.push_back(VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
            finished.push_back(window.images[image].finished);
            chains.push_back(window.swapchain);
            images.push_back(image);
            drawn.push_back(&window);
        }
        VkCheck(vkEndCommandBuffer(slot.commands), "UI window commands");
        if (drawn.empty()) return;
        // No fence: the main window's next one covers what was submitted before it.
        VkSubmitInfo submit{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
        submit.waitSemaphoreCount = static_cast<uint32_t>(acquired.size());
        submit.pWaitSemaphores = acquired.data();
        submit.pWaitDstStageMask = stages.data();
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &slot.commands;
        submit.signalSemaphoreCount = static_cast<uint32_t>(finished.size());
        submit.pSignalSemaphores = finished.data();
        std::vector<VkResult> results(drawn.size(), VK_SUCCESS);
        VkPresentInfoKHR present{ VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
        present.waitSemaphoreCount = static_cast<uint32_t>(finished.size());
        present.pWaitSemaphores = finished.data();
        present.swapchainCount = static_cast<uint32_t>(chains.size());
        present.pSwapchains = chains.data();
        present.pImageIndices = images.data();
        present.pResults = results.data();
        std::lock_guard queueLock(::Engine::Renderers::VulkanQueueMutex());
        VkCheck(vkQueueSubmit(m_core.GetQueue(), 1, &submit, VK_NULL_HANDLE), "UI window submission");
        vkQueuePresentKHR(m_core.GetQueue(), &present);
        for (size_t index = 0; index < drawn.size(); ++index) drawn[index]->outdated = results[index] != VK_SUCCESS;
    }

    void ForgetWindow(void* window) override
    {
        const auto found = m_windows.find(window);
        if (found == m_windows.end()) return;
        m_core.WaitIdle();
        Destroy(found->second);
        m_windows.erase(found);
    }

private:
    struct HostBuffer
    {
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        void* data = nullptr;
        size_t bytes = 0;

        void Destroy(VkDevice device)
        {
            if (buffer) vkDestroyBuffer(device, buffer, nullptr);
            if (memory) vkFreeMemory(device, memory, nullptr);
            *this = {};
        }

        // True when it is a new buffer.
        bool Grow(UiRendererVulkan& owner, size_t needed, VkBufferUsageFlags usage)
        {
            if (buffer && bytes >= needed) return false;
            Destroy(owner.m_device);
            VkBufferCreateInfo info{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
            info.size = needed + needed / 2 + 4096;
            info.usage = usage;
            VkCheck(vkCreateBuffer(owner.m_device, &info, nullptr, &buffer), "UI buffer");
            VkMemoryRequirements requirements{};
            vkGetBufferMemoryRequirements(owner.m_device, buffer, &requirements);
            VkMemoryAllocateInfo allocation{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
            allocation.allocationSize = requirements.size;
            allocation.memoryTypeIndex = ::Engine::Renderers::VulkanFindMemoryType(owner.m_core.GetPhysicalDevice(), requirements.memoryTypeBits,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            const ::Engine::Renderers::VulkanMemoryTag tag("editor UI");
            VkCheck(vkAllocateMemory(owner.m_device, &allocation, nullptr, &memory), "UI buffer memory");
            VkCheck(vkBindBufferMemory(owner.m_device, buffer, memory, 0), "UI buffer binding");
            VkCheck(vkMapMemory(owner.m_device, memory, 0, VK_WHOLE_SIZE, 0, &data), "UI buffer mapping");
            bytes = static_cast<size_t>(info.size);
            return true;
        }
    };
    static constexpr uint32_t SlotCount = 3;        // the editor has two frames in flight
    struct Geometry { HostBuffer vertices, indices; };
    struct Slot
    {
        Geometry geometry;
        HostBuffer font;
        uint32_t fontVersion = 0;
        VkDescriptorSet fontSet = VK_NULL_HANDLE;
        VkCommandBuffer commands = VK_NULL_HANDLE;      // for the windows beside the main one
    };
    struct WindowTarget
    {
        struct Image { VkImage image = VK_NULL_HANDLE; VkImageView view = VK_NULL_HANDLE; VkFramebuffer framebuffer = VK_NULL_HANDLE; VkSemaphore finished = VK_NULL_HANDLE; };
        bool canCopy = false;
        VkSurfaceKHR surface = VK_NULL_HANDLE;
        VkSwapchainKHR swapchain = VK_NULL_HANDLE;
        std::vector<Image> images;
        VkSemaphore acquired[SlotCount]{};
        Geometry geometry[SlotCount];
        VkExtent2D extent{}, wanted{};
        bool outdated = false;
    };

    void BeginCommands(Slot& slot)
    {
        if (!m_commandPool)
        {
            VkCommandPoolCreateInfo pool{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
            pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
            pool.queueFamilyIndex = m_core.GetQueueFamily();
            VkCheck(vkCreateCommandPool(m_device, &pool, nullptr, &m_commandPool), "UI command pool");
        }
        if (!slot.commands)
        {
            VkCommandBufferAllocateInfo info{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
            info.commandPool = m_commandPool;
            info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            info.commandBufferCount = 1;
            VkCheck(vkAllocateCommandBuffers(m_device, &info, &slot.commands), "UI command buffer");
        }
        VkCheck(vkResetCommandBuffer(slot.commands, 0), "UI command buffer reset");
        VkCommandBufferBeginInfo begin{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VkCheck(vkBeginCommandBuffer(slot.commands, &begin), "UI command buffer begin");
    }

    void DestroyImages(WindowTarget& window)
    {
        for (const WindowTarget::Image& image : window.images)
        {
            if (image.framebuffer) vkDestroyFramebuffer(m_device, image.framebuffer, nullptr);
            if (image.view) vkDestroyImageView(m_device, image.view, nullptr);
            if (image.finished) vkDestroySemaphore(m_device, image.finished, nullptr);
        }
        window.images.clear();
    }

    void Destroy(WindowTarget& window)
    {
        DestroyImages(window);
        for (VkSemaphore& semaphore : window.acquired) if (semaphore) vkDestroySemaphore(m_device, semaphore, nullptr);
        if (window.swapchain) vkDestroySwapchainKHR(m_device, window.swapchain, nullptr);
        if (window.surface) vkDestroySurfaceKHR(m_core.GetInstance(), window.surface, nullptr);
        for (Geometry& geometry : window.geometry) { geometry.vertices.Destroy(m_device); geometry.indices.Destroy(m_device); }
        window = {};
    }

    bool Prepare(WindowTarget& window, const UiWindowTarget& target)
    {
        const VkExtent2D wanted{ static_cast<uint32_t>(std::max(target.rect.Width(), 1.f)), static_cast<uint32_t>(std::max(target.rect.Height(), 1.f)) };
        if (window.swapchain && !window.outdated && window.wanted.width == wanted.width && window.wanted.height == wanted.height) return true;
        if (!window.surface)
        {
            VkWin32SurfaceCreateInfoKHR info{ VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR };
            info.hinstance = GetModuleHandleW(nullptr);
            info.hwnd = static_cast<HWND>(target.window);
            VkCheck(vkCreateWin32SurfaceKHR(m_core.GetInstance(), &info, nullptr, &window.surface), "UI window surface");
            VkBool32 presents = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(m_core.GetPhysicalDevice(), m_core.GetQueueFamily(), window.surface, &presents);
            if (!presents) throw std::runtime_error("The Vulkan queue cannot present to a second window");
            const VkSemaphoreCreateInfo semaphore{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
            for (VkSemaphore& acquired : window.acquired) VkCheck(vkCreateSemaphore(m_device, &semaphore, nullptr, &acquired), "UI window semaphore");
        }
        VkSurfaceCapabilitiesKHR capabilities{};
        if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_core.GetPhysicalDevice(), window.surface, &capabilities) != VK_SUCCESS) return false;
        VkExtent2D extent = capabilities.currentExtent.width != UINT32_MAX ? capabilities.currentExtent : wanted;
        if (!extent.width || !extent.height) return false;
        // The format of the main window, for which the pipelines and the render pass were made.
        uint32_t count = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR(m_core.GetPhysicalDevice(), window.surface, &count, nullptr);
        std::vector<VkSurfaceFormatKHR> formats(count);
        vkGetPhysicalDeviceSurfaceFormatsKHR(m_core.GetPhysicalDevice(), window.surface, &count, formats.data());
        const auto format = std::find_if(formats.begin(), formats.end(), [&](const auto& entry) { return entry.format == m_core.GetSwapchainFormat(); });
        if (format == formats.end()) throw std::runtime_error("A second window has no image format like the main one");
        count = 0;
        vkGetPhysicalDeviceSurfacePresentModesKHR(m_core.GetPhysicalDevice(), window.surface, &count, nullptr);
        std::vector<VkPresentModeKHR> modes(count);
        vkGetPhysicalDeviceSurfacePresentModesKHR(m_core.GetPhysicalDevice(), window.surface, &count, modes.data());
        if (window.swapchain) m_core.WaitIdle();
        DestroyImages(window);
        VkSwapchainCreateInfoKHR info{ VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
        info.surface = window.surface;
        info.minImageCount = std::max(capabilities.minImageCount, 2u) + 1;
        if (capabilities.maxImageCount) info.minImageCount = std::min(info.minImageCount, capabilities.maxImageCount);
        info.imageFormat = format->format;
        info.imageColorSpace = format->colorSpace;
        info.imageExtent = extent;
        info.imageArrayLayers = 1;
        window.canCopy = (capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;     // for `ui screenshot`
        info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | (window.canCopy ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0);
        info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.preTransform = capabilities.currentTransform;
        info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        info.presentMode = VK_PRESENT_MODE_FIFO_KHR;
        // Neither waits for the screen: the main window sets the pace.
        for (const VkPresentModeKHR mode : { VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR })
            if (std::find(modes.begin(), modes.end(), mode) != modes.end()) info.presentMode = mode;
        info.clipped = VK_TRUE;
        info.oldSwapchain = window.swapchain;
        VkSwapchainKHR created = VK_NULL_HANDLE;
        const VkResult result = vkCreateSwapchainKHR(m_device, &info, nullptr, &created);
        if (window.swapchain) vkDestroySwapchainKHR(m_device, window.swapchain, nullptr);
        window.swapchain = created;
        VkCheck(result, "UI window swap chain");
        window.extent = extent;
        window.wanted = wanted;
        window.outdated = false;
        count = 0;
        vkGetSwapchainImagesKHR(m_device, created, &count, nullptr);
        std::vector<VkImage> images(count);
        vkGetSwapchainImagesKHR(m_device, created, &count, images.data());
        window.images.resize(count);
        for (uint32_t index = 0; index < count; ++index)
        {
            WindowTarget::Image& image = window.images[index];
            VkImageViewCreateInfo view{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
            view.image = image.image = images[index];
            view.viewType = VK_IMAGE_VIEW_TYPE_2D;
            view.format = info.imageFormat;
            view.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            VkCheck(vkCreateImageView(m_device, &view, nullptr, &image.view), "UI window image view");
            VkFramebufferCreateInfo framebuffer{ VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
            framebuffer.renderPass = m_core.GetMainRenderPass();
            framebuffer.attachmentCount = 1;
            framebuffer.pAttachments = &image.view;
            framebuffer.width = extent.width;
            framebuffer.height = extent.height;
            framebuffer.layers = 1;
            VkCheck(vkCreateFramebuffer(m_device, &framebuffer, nullptr, &image.framebuffer), "UI window framebuffer");
            const VkSemaphoreCreateInfo semaphore{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
            VkCheck(vkCreateSemaphore(m_device, &semaphore, nullptr, &image.finished), "UI window semaphore");
        }
        return true;
    }

    // Leaves the window as it is for a frame when no image is free soon.
    bool Acquire(WindowTarget& window, uint32_t& image)
    {
        const VkResult result = vkAcquireNextImageKHR(m_device, window.swapchain, 100'000'000ull, window.acquired[m_slot], VK_NULL_HANDLE, &image);
        if (result == VK_ERROR_OUT_OF_DATE_KHR) window.outdated = true;
        return result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR;
    }

    void Draw(VkCommandBuffer commands, const std::vector<const UiKit::DrawList*>& lists, Geometry& buffers, const UiKit::FontAtlas& fonts,
        UiKit::Vec2 origin, UiKit::Vec2 size, VkExtent2D extent)
    {
        const UiGeometrySize geometry = MeasureGeometry(lists);
        if (!geometry.indices) return;
        buffers.vertices.Grow(*this, geometry.vertices * sizeof(UiKit::Vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        buffers.indices.Grow(*this, geometry.indices * sizeof(uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        WriteGeometry(lists, buffers.vertices.data, buffers.indices.data, origin);
        const VkViewport viewport{ 0.f, 0.f, size.x, size.y, 0.f, 1.f };
        vkCmdSetViewport(commands, 0, 1, &viewport);
        const VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(commands, 0, 1, &buffers.vertices.buffer, &offset);
        vkCmdBindIndexBuffer(commands, buffers.indices.buffer, 0, VK_INDEX_TYPE_UINT32);
        vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelineLayout, 0, 1, &m_slots[m_slot].fontSet, 0, nullptr);
        const UiShaderConstants constants{ { size.x, size.y }, { fonts.Width(), fonts.Height() } };
        vkCmdPushConstants(commands, m_pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(constants), &constants);
        VkPipeline bound = VK_NULL_HANDLE;
        // Minimized or resized between the UI's frame and this one: never draw past the image.
        const UiKit::Vec2 visible{ std::min(size.x, static_cast<float>(extent.width)), std::min(size.y, static_cast<float>(extent.height)) };
        ForEachDraw(lists, visible, [&](const UiKit::DrawCommand& command, uint32_t firstIndex, const UiKit::Rect& clip)
        {
            const bool textured = HasOwnTexture(command);
            const VkPipeline pipeline = textured ? m_textured : m_plain;
            if (pipeline != bound) vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, bound = pipeline);
            if (textured)
            {
                const auto set = reinterpret_cast<VkDescriptorSet>(static_cast<uintptr_t>(command.texture));
                vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelineLayout, 1, 1, &set, 0, nullptr);
            }
            const VkRect2D scissor{ { static_cast<int32_t>(clip.x0), static_cast<int32_t>(clip.y0) },
                { static_cast<uint32_t>(clip.Width()), static_cast<uint32_t>(clip.Height()) } };
            vkCmdSetScissor(commands, 0, 1, &scissor);
            vkCmdDrawIndexed(commands, command.indexCount, 1, firstIndex, 0, 0);
        }, origin);
    }

    VkShaderModule Module(const ::Engine::Graphics::IShader& shader) const
    {
        VkShaderModuleCreateInfo info{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
        info.codeSize = shader.GetBytecodeSize();
        info.pCode = static_cast<const uint32_t*>(shader.GetBytecode());
        VkShaderModule module = VK_NULL_HANDLE;
        VkCheck(vkCreateShaderModule(m_device, &info, nullptr, &module), "UI shader");
        return module;
    }

    void CreateLayouts()
    {
        const VkDescriptorSetLayoutBinding binding{ 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
        VkDescriptorSetLayoutCreateInfo layout{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
        layout.bindingCount = 1;
        layout.pBindings = &binding;
        VkCheck(vkCreateDescriptorSetLayout(m_device, &layout, nullptr, &m_fontLayout), "UI font layout");
        const VkDescriptorPoolSize size{ VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, SlotCount };
        VkDescriptorPoolCreateInfo pool{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
        pool.maxSets = SlotCount;
        pool.poolSizeCount = 1;
        pool.pPoolSizes = &size;
        VkCheck(vkCreateDescriptorPool(m_device, &pool, nullptr, &m_pool), "UI font pool");
        for (Slot& slot : m_slots)
        {
            VkDescriptorSetAllocateInfo info{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
            info.descriptorPool = m_pool;
            info.descriptorSetCount = 1;
            info.pSetLayouts = &m_fontLayout;
            VkCheck(vkAllocateDescriptorSets(m_device, &info, &slot.fontSet), "UI font set");
        }
        const VkDescriptorSetLayout sets[] = { m_fontLayout, m_images->Layout() };
        const VkPushConstantRange constants{ VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(UiShaderConstants) };
        VkPipelineLayoutCreateInfo info{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        info.setLayoutCount = 2;
        info.pSetLayouts = sets;
        info.pushConstantRangeCount = 1;
        info.pPushConstantRanges = &constants;
        VkCheck(vkCreatePipelineLayout(m_device, &info, nullptr, &m_pipelineLayout), "UI pipeline layout");
    }

    VkPipeline CreatePipeline(VkShaderModule vertex, VkShaderModule pixel) const
    {
        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0] = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vertex, "VSMain", nullptr };
        stages[1] = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, pixel, "PSMain", nullptr };
        const VkVertexInputBindingDescription binding{ 0, sizeof(UiKit::Vertex), VK_VERTEX_INPUT_RATE_VERTEX };
        const VkVertexInputAttributeDescription attributes[] = {
            { 0, 0, VK_FORMAT_R32G32_SFLOAT, 0 }, { 1, 0, VK_FORMAT_R32G32_SFLOAT, 8 }, { 2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 16 },
            { 3, 0, VK_FORMAT_R32G32_SFLOAT, 32 }, { 4, 0, VK_FORMAT_R32G32_SFLOAT, 40 }, { 5, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 48 } };
        VkPipelineVertexInputStateCreateInfo input{ VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
        input.vertexBindingDescriptionCount = 1;
        input.pVertexBindingDescriptions = &binding;
        input.vertexAttributeDescriptionCount = static_cast<uint32_t>(std::size(attributes));
        input.pVertexAttributeDescriptions = attributes;
        VkPipelineInputAssemblyStateCreateInfo assembly{ VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
        assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{ VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
        viewport.viewportCount = viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{ VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = VK_CULL_MODE_NONE;
        raster.lineWidth = 1.f;
        VkPipelineMultisampleStateCreateInfo samples{ VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
        samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        const VkPipelineDepthStencilStateCreateInfo depth{ VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
        VkPipelineColorBlendAttachmentState blend{};
        blend.blendEnable = VK_TRUE;
        blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        blend.dstColorBlendFactor = blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blend.colorBlendOp = blend.alphaBlendOp = VK_BLEND_OP_ADD;
        blend.colorWriteMask = 15;
        VkPipelineColorBlendStateCreateInfo blending{ VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
        blending.attachmentCount = 1;
        blending.pAttachments = &blend;
        const VkDynamicState states[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
        VkPipelineDynamicStateCreateInfo dynamic{ VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
        dynamic.dynamicStateCount = 2;
        dynamic.pDynamicStates = states;
        VkGraphicsPipelineCreateInfo info{ VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
        info.stageCount = 2;
        info.pStages = stages;
        info.pVertexInputState = &input;
        info.pInputAssemblyState = &assembly;
        info.pViewportState = &viewport;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &samples;
        info.pDepthStencilState = &depth;
        info.pColorBlendState = &blending;
        info.pDynamicState = &dynamic;
        info.layout = m_pipelineLayout;
        info.renderPass = m_core.GetMainRenderPass();
        VkPipeline pipeline = VK_NULL_HANDLE;
        VkCheck(vkCreateGraphicsPipelines(m_device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline), "UI pipeline");
        return pipeline;
    }

    ::Engine::Renderers::VulkanRenderCore& m_core;
    VkDevice m_device;
    std::shared_ptr<ImageSets> m_images;
    VkDescriptorSetLayout m_fontLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_pool = VK_NULL_HANDLE;
    VkPipelineLayout m_pipelineLayout = VK_NULL_HANDLE;
    VkPipeline m_plain = VK_NULL_HANDLE, m_textured = VK_NULL_HANDLE;
    Slot m_slots[SlotCount];
    uint32_t m_frame = 0, m_slot = 0;
    VkCommandPool m_commandPool = VK_NULL_HANDLE;
    std::unordered_map<void*, WindowTarget> m_windows;
};
}

std::unique_ptr<IUiRenderer> CreateUiRendererVulkan(::Engine::Renderers::VulkanEditorRenderer& renderer, std::string& error)
{
    try
    {
        auto result = std::make_unique<UiRendererVulkan>(renderer);
        return result->Create(renderer, error) ? std::move(result) : nullptr;
    }
    catch (const std::exception& failure) { error = failure.what(); return nullptr; }
}
}
#endif
