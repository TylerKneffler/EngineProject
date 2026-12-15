#pragma once
#include "Core/Renderers/IRenderer.h"
#include "Core/Renderers/IEditorRenderer.h"
#include "Core/Renderers/IGameRenderer.h"
#include "Core/Model/RendererData.h"
#include "Core/Model/Settings/ProjectSettings.h"
#include <memory>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// RendererFactory — Creates renderer instances based on project settings.
//
// The application specifies the desired renderer API (e.g., "DirectX12")
// in ProjectSettings::renderingAPI. The factory instantiates the
// corresponding renderer implementation, decoupling the rest of the application
// from graphics API selection.
//
// Usage:
//   ProjectSettings settings = ...;
//   auto editorRenderer = RendererFactory::CreateEditorRenderer(settings);
//   auto gameRenderer   = RendererFactory::CreateGameRenderer(settings);
//
// Supported renderers are registered in the factory; adding a new API requires
// implementing the IEditorRenderer / IGameRenderer interfaces and registering
// a creation function in the factory.
// ---------------------------------------------------------------------------


namespace Engine::Renderers
{
class RendererFactory
{
public:
    using ProjectSettings = Engine::Model::ProjectSettings;
    using RendererOption = Engine::Model::RendererOption;

    // Create an editor renderer based on ProjectSettings::renderingAPI.
    // Returns nullptr if the API is unsupported or initialization fails.
    static std::unique_ptr<IEditorRenderer> CreateEditorRenderer(
        const ProjectSettings& settings);

    // Create a game renderer based on ProjectSettings::renderingAPI.
    // Returns nullptr if the API is unsupported or initialization fails.
    static std::unique_ptr<IGameRenderer> CreateGameRenderer(
        const ProjectSettings& settings);

    // Get a human-readable list of supported renderer APIs.
    // Used for error messages, logging, UI dropdowns, etc.
    static std::string GetSupportedRenderers();

    // Runtime availability includes the Windows graphics runtime, a compatible
    // hardware adapter, and a driver exposing the feature level used by us.
    static const std::vector<RendererOption>& GetRendererOptions();
    static bool IsRendererAvailable(const std::string& api, std::string* reason = nullptr);

    // Adapter names exposed in project rendering preferences. "Auto" is
    // always the first option and is also the fallback for unavailable names.
    static std::vector<std::string> GetGraphicsDevices();

private:
    RendererFactory() = delete;  // static factory, no instances
};
}
