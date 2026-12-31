#include "Game/Startup/RendererStartup.h"

#include "Core/ProjectLoader.h"
#include "Core/Renderers/RendererFactory.h"
#include "Core/Serialization/Json.h"
#include "Core/Platform/Process.h"
#ifdef _WIN32
#include "Core/Platform/WinApi.h"
#include <commctrl.h>
#endif
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <optional>

#if defined(_MSC_VER)
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#endif

namespace Engine::Game
{
namespace
{
std::filesystem::path PreferencePath()
{
    const std::filesystem::path path = Engine::Core::ExecutablePath();
    if (path.empty()) return std::filesystem::current_path() / "Game.renderer.json";
    return path.parent_path() / (path.stem().wstring() + L".renderer.json");
}

std::optional<std::string> LoadPreference(const std::filesystem::path& path,
    const Engine::Model::BuildTargetSettings* target)
{
    try
    {
        if (!std::filesystem::is_regular_file(path))
            return std::nullopt;
        const Engine::Serialization::JsonValue root =
            Engine::Serialization::JsonParseFile(path.string());
        if (!root.Has("always") || !root["always"].AsBool() ||
            !root.Has("renderer") || !root["renderer"].IsString())
            return std::nullopt;
        const std::string renderer = root["renderer"].AsString();
        return (!target || target->HasRenderer(renderer)) &&
            ::Engine::Renderers::RendererFactory::IsRendererAvailable(renderer)
            ? std::optional<std::string>(renderer) : std::nullopt;
    }
    catch (...)
    {
        return std::nullopt;
    }
}

#ifdef _WIN32
constexpr int RendererButtonBase = 2000;

bool SavePreference(const std::filesystem::path& path, const std::string& renderer)
{
    Engine::Serialization::JsonValue root =
        Engine::Serialization::JsonValue::MakeObject();
    root.Set("version", Engine::Serialization::JsonValue(1));
    root.Set("renderer", Engine::Serialization::JsonValue(renderer));
    root.Set("always", Engine::Serialization::JsonValue(true));
    std::ofstream output(path, std::ios::trunc);
    if (!output)
        return false;
    output << Engine::Serialization::JsonWrite(root);
    return output.good();
}
#endif
}

bool SelectStartupRenderer(Engine::Model::ProjectSettings& settings)
{
    // Only what the project's build target allows (Preferences > Build Targets).
    const auto* target = Engine::Model::FindBuildTarget(settings.buildTargets, Engine::Model::CurrentBuildTarget());
    const std::filesystem::path preferencePath = PreferencePath();
    if (const std::optional<std::string> saved = LoadPreference(preferencePath, target))
    {
        settings.gameRenderingAPI = *saved;
        return true;
    }

    std::vector<std::string> available;
    std::vector<std::wstring> buttonLabels;
    std::wstring unavailableDetails;
    for (const Engine::Model::RendererOption& option :
        ::Engine::Renderers::RendererFactory::GetRendererOptions())
    {
        if (target && !target->HasRenderer(option.name)) continue;
        if (option.available)
        {
            available.push_back(option.name);
            buttonLabels.emplace_back(option.name.begin(), option.name.end());
        }
        else
        {
            unavailableDetails += std::wstring(option.name.begin(), option.name.end()) +
                L": " + std::wstring(option.unavailableReason.begin(),
                    option.unavailableReason.end()) + L"\n";
        }
    }
    if (available.empty())
    {
        Engine::Core::ShowErrorMessage("Renderer Selection", "No supported graphics renderer is available.\n\n" +
            std::filesystem::path(unavailableDetails).string());
        return false;
    }

    if (available.size() == 1)      // nothing to choose
    {
        settings.gameRenderingAPI = available.front();
        return true;
    }

#ifndef _WIN32
    // No dialog to ask with: the project's own renderer, else the first there is.
    if (std::find(available.begin(), available.end(), settings.gameRenderingAPI) == available.end())
        settings.gameRenderingAPI = available.front();
    return true;
#else
    std::vector<TASKDIALOG_BUTTON> buttons;
    buttons.reserve(available.size());
    int defaultButton = RendererButtonBase;
    for (std::size_t index = 0; index < available.size(); ++index)
    {
        const int id = RendererButtonBase + static_cast<int>(index);
        buttons.push_back({ id, buttonLabels[index].c_str() });
        if (available[index] == settings.gameRenderingAPI)
            defaultButton = id;
    }

    const std::wstring title = settings.name.empty()
        ? L"Renderer Selection"
        : std::wstring(settings.name.begin(), settings.name.end()) + L" - Renderer";
    TASKDIALOGCONFIG dialog{};
    dialog.cbSize = sizeof(dialog);
    dialog.dwFlags = TDF_USE_COMMAND_LINKS | TDF_SIZE_TO_CONTENT |
        TDF_ALLOW_DIALOG_CANCELLATION;
    dialog.pszWindowTitle = title.c_str();
    dialog.pszMainInstruction = L"Choose a graphics renderer";
    dialog.pszContent = L"Select the renderer to use for this game session.";
    dialog.cButtons = static_cast<UINT>(buttons.size());
    dialog.pButtons = buttons.data();
    dialog.nDefaultButton = defaultButton;
    dialog.pszVerificationText = L"Always use this renderer";
    if (!unavailableDetails.empty())
    {
        dialog.pszExpandedInformation = unavailableDetails.c_str();
        dialog.pszExpandedControlText = L"Show unavailable renderers";
        dialog.pszCollapsedControlText = L"Hide unavailable renderers";
    }

    int selectedButton = 0;
    BOOL always = FALSE;
    const HRESULT result = TaskDialogIndirect(
        &dialog, &selectedButton, nullptr, &always);
    if (FAILED(result))
    {
        MessageBoxW(nullptr, L"The renderer selection dialog could not be displayed.",
            L"Renderer Selection", MB_OK | MB_ICONERROR);
        return false;
    }
    const int selectedIndex = selectedButton - RendererButtonBase;
    if (selectedIndex < 0 || selectedIndex >= static_cast<int>(available.size()))
        return false;

    settings.gameRenderingAPI = available[static_cast<std::size_t>(selectedIndex)];
    if (always && !SavePreference(preferencePath, settings.gameRenderingAPI))
    {
        const std::wstring message = L"The renderer was selected, but the preference "
            L"could not be saved to:\n\n" + preferencePath.wstring();
        MessageBoxW(nullptr, message.c_str(), L"Renderer Preference",
            MB_OK | MB_ICONWARNING);
    }
    return true;
#endif
}
}
