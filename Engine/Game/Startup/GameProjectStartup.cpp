#include "Game/Startup/GameProjectStartup.h"

#include <filesystem>
#include <exception>
#include <system_error>
#include <vector>

#ifndef PROJECT_FILE
#define PROJECT_FILE ""
#endif
#ifndef ENGINE_ASSETS_PATH
#define ENGINE_ASSETS_PATH "Engine/Core/Assets/"
#endif

namespace Engine::Game
{
std::string GetFallbackScenePath()
{
    return std::string(ENGINE_ASSETS_PATH) + "Scenes/Basics/default.scene";
}

std::string DescribeMissingExportParts()
{
    std::error_code ignored;
    std::vector<std::filesystem::path> projects;
    for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::current_path(), ignored))
        if (entry.is_regular_file(ignored) && entry.path().extension() == ".proj") projects.push_back(entry.path());
    if (projects.empty()) return "the project file (.proj) beside the program";
    if (projects.size() > 1) return "a single project file: there are " + std::to_string(projects.size()) + " .proj files beside the program";
    Engine::Model::ProjectSettings settings;
    try { settings = Engine::Core::ProjectLoader{}.LoadProject(projects.front().string()); }
    catch (const std::exception& error)
    { return "a readable project file: " + projects.front().filename().string() + " (" + error.what() + ")"; }

    std::string missing;
    const auto need = [&](const std::filesystem::path& path, const char* what)
    {
        if (path.empty() || std::filesystem::exists(path, ignored)) return;
        missing += (missing.empty() ? "" : "\n") + std::string(what) + " " + path.generic_string();
    };
    need(settings.assetsDirectory, "the folder");
    need(settings.defaultScene, "the first scene");
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__)
    need("Engine/Shaders", "the folder");
#endif
    return missing;
}

Engine::Model::ProjectSettings LoadGameProjectSettings()
{
    std::string projectFile = PROJECT_FILE;
    std::vector<std::string> localProjects;
    for (const auto& entry : std::filesystem::directory_iterator(
        std::filesystem::current_path()))
        if (entry.is_regular_file() && entry.path().extension() == ".proj")
            localProjects.push_back(entry.path().string());
    if (localProjects.size() == 1)
        projectFile = localProjects.front();

    try
    {
        return Engine::Core::ProjectLoader{}.LoadProject(projectFile);
    }
    catch (const std::exception&)
    {
        Engine::Model::ProjectSettings settings;
        settings.assetsDirectory = ENGINE_ASSETS_PATH;
        settings.defaultScene = GetFallbackScenePath();
        settings.viewportWidth = 1280;
        settings.viewportHeight = 720;
        settings.renderingAPI = "DirectX12";
        settings.editorRenderingAPI = "DirectX12";
        settings.gameRenderingAPI = "DirectX12";
        settings.clearColor = { 0.1f, 0.1f, 0.1f, 1.f };
        return settings;
    }
}
}
