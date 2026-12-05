#pragma once

#include <functional>
#include <mutex>
#include <utility>
#include <vector>

namespace Engine::Renderers
{
// Texture uploads can submit from the simulation owner while the render owner
// submits a frame. Vulkan queues require external synchronization.
inline std::mutex& VulkanQueueMutex()
{
    static std::mutex mutex;
    return mutex;
}

// Work that must reach the queue before a frame does (batched static buffer copies,
// VulkanUploadBatcher): run with VulkanQueueMutex held, right before a frame's submit and a
// device-wide wait. Lock order: the queue mutex, then the hooks', then the hook's own.
struct VulkanSubmitHooks
{
    std::mutex mutex;
    std::vector<std::pair<const void*, std::function<void()>>> hooks;
};
inline VulkanSubmitHooks& VulkanBeforeSubmitHooks()
{
    static VulkanSubmitHooks hooks;
    return hooks;
}
inline void VulkanAddSubmitHook(const void* owner, std::function<void()> hook)
{
    auto& hooks = VulkanBeforeSubmitHooks();
    std::lock_guard lock(hooks.mutex);
    hooks.hooks.emplace_back(owner, std::move(hook));
}
inline void VulkanRemoveSubmitHook(const void* owner)
{
    auto& hooks = VulkanBeforeSubmitHooks();
    std::lock_guard lock(hooks.mutex);
    for (auto it = hooks.hooks.begin(); it != hooks.hooks.end();)
        it = it->first == owner ? hooks.hooks.erase(it) : it + 1;
}
// Call with VulkanQueueMutex held.
inline void VulkanRunSubmitHooks()
{
    auto& hooks = VulkanBeforeSubmitHooks();
    std::lock_guard lock(hooks.mutex);
    for (auto& [owner, hook] : hooks.hooks) hook();
}
}
