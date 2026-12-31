#include "pch.h"
#if defined(ENGINE_WEBGPU_ENABLED)
#include "Core/Renderers/WebGPU/WebGPUDevice.h"
#ifdef _WIN32
#include "Core/Platform/WinApi.h"
#endif
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_video.h>
#if defined(__APPLE__)
#include <SDL3/SDL_metal.h>
#endif
#endif

namespace Engine::Renderers
{
wgpu::Surface CreateWebGPUSurface(const wgpu::Instance& instance, void* window)
{
    wgpu::SurfaceDescriptor description{};
#if defined(_WIN32)
    wgpu::SurfaceSourceWindowsHWND source{};
    source.hinstance = GetModuleHandleW(nullptr);
    source.hwnd = window;
    description.nextInChain = &source;
    return instance.CreateSurface(&description);
#elif defined(__EMSCRIPTEN__)
    (void)window;
    wgpu::EmscriptenSurfaceSourceCanvasHTMLSelector source{};
    source.selector = "#canvas";
    description.nextInChain = &source;
    return instance.CreateSurface(&description);
#elif defined(__APPLE__)
    wgpu::SurfaceSourceMetalLayer source{};
    const SDL_MetalView view = SDL_Metal_CreateView(static_cast<SDL_Window*>(window));
    source.layer = view ? SDL_Metal_GetLayer(view) : nullptr;
    if (!source.layer) return nullptr;
    description.nextInChain = &source;
    return instance.CreateSurface(&description);
#else
    const SDL_PropertiesID properties = SDL_GetWindowProperties(static_cast<SDL_Window*>(window));
#if defined(__ANDROID__)
    wgpu::SurfaceSourceAndroidNativeWindow source{};
    source.window = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr);
    if (!source.window) return nullptr;
    description.nextInChain = &source;
    return instance.CreateSurface(&description);
#else
    if (void* display = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr))
    {
        wgpu::SurfaceSourceWaylandSurface source{};
        source.display = display;
        source.surface = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr);
        description.nextInChain = &source;
        return instance.CreateSurface(&description);
    }
    wgpu::SurfaceSourceXlibWindow source{};
    source.display = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
    source.window = static_cast<uint64_t>(SDL_GetNumberProperty(properties, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
    if (!source.display || !source.window) return nullptr;
    description.nextInChain = &source;
    return instance.CreateSurface(&description);
#endif
#endif
}
}
#endif
