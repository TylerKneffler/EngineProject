#if defined(ENGINE_VULKAN_ENABLED)
#include "Core/Renderers/Vulkan/VulkanSurface.h"
#ifndef _WIN32
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_vulkan.h>
#endif

namespace Engine::Renderers
{
#ifdef _WIN32
std::vector<const char*> VulkanWindowExtensions()
{
    return { VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME };
}

VkSurfaceKHR VulkanCreateWindowSurface(VkInstance instance, void* window)
{
    VkWin32SurfaceCreateInfoKHR info{ VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR };
    info.hinstance = GetModuleHandleW(nullptr);
    info.hwnd = static_cast<HWND>(window);
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkCheck(vkCreateWin32SurfaceKHR(instance, &info, nullptr, &surface), "vkCreateWin32SurfaceKHR");
    return surface;
}
#else
std::vector<const char*> VulkanWindowExtensions()
{
    Uint32 count = 0;
    const char* const* names = SDL_Vulkan_GetInstanceExtensions(&count);
    if (!names) throw std::runtime_error(std::string("This window system has no Vulkan: ") + SDL_GetError());
    return { names, names + count };
}

VkSurfaceKHR VulkanCreateWindowSurface(VkInstance instance, void* window)
{
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (!SDL_Vulkan_CreateSurface(static_cast<SDL_Window*>(window), instance, nullptr, &surface))
        throw std::runtime_error(std::string("SDL_Vulkan_CreateSurface: ") + SDL_GetError());
    return surface;
}
#endif
}
#endif
