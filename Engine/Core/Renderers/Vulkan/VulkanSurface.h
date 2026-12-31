#pragma once
#if defined(ENGINE_VULKAN_ENABLED)
#include "Core/Renderers/Vulkan/VulkanCommon.h"
#include <vector>

namespace Engine::Renderers
{
// What a window needs to be drawn to: its HWND on Windows, elsewhere the
// SDL_Window (IGameWindow::GetNativeHandle).
std::vector<const char*> VulkanWindowExtensions();
// Throws std::runtime_error.
VkSurfaceKHR VulkanCreateWindowSurface(VkInstance instance, void* window);
}
#endif
