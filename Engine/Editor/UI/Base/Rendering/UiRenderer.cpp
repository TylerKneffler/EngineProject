#include "pch.h"
#include "Editor/UI/Base/Rendering/UiRendererShared.h"

#include "Core/Renderers/DX11/DX11EditorRenderer.h"
#include "Core/Renderers/DX12/DX12EditorRenderer.h"
#if defined(ENGINE_VULKAN_ENABLED)
#include "Core/Renderers/Vulkan/VulkanEditorRenderer.h"
#endif

namespace Engine::Editor
{
std::unique_ptr<IUiRenderer> CreateUiRenderer(::Engine::Renderers::IEditorRenderer& renderer, std::string& error)
{
    if (auto* dx11 = dynamic_cast<::Engine::Renderers::DX11EditorRenderer*>(&renderer)) return CreateUiRendererDX11(*dx11, error);
    if (auto* dx12 = dynamic_cast<::Engine::Renderers::DX12EditorRenderer*>(&renderer)) return CreateUiRendererDX12(*dx12, error);
#if defined(ENGINE_VULKAN_ENABLED)
    if (auto* vulkan = dynamic_cast<::Engine::Renderers::VulkanEditorRenderer*>(&renderer)) return CreateUiRendererVulkan(*vulkan, error);
#endif
    error = "The UI cannot draw with this renderer.";
    return nullptr;
}
}
