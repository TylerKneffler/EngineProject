#pragma once
#if defined(ENGINE_WEBGPU_ENABLED)
#include <memory>
#include <string>

namespace Engine::Renderers
{
class IGameRenderer;
// Apart from the renderer's own headers, which need C++20 (cmake/WebGPU.cmake).
std::unique_ptr<IGameRenderer> CreateWebGPUGameRenderer(const std::string& graphicsDevice);
}
#endif
