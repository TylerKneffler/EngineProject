#include "Editor/Startup/EditorCommandLine.h"

#include "Editor/Core/Importers/ModelImporter.h"
#include "Editor/Core/Importers/ImportExtensions.h"
#include "Editor/ProjectHub.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <shellapi.h>

#ifndef PROJECT_FILE
#define PROJECT_FILE ""
#endif

namespace Engine::Editor
{
    namespace
    {
        void LogImportResult(const std::string& message)
        {
            std::ofstream log("editor-startup.log", std::ios::app);
            if (log) log << message << '\n';
        }
    }

    EditorCommandLine::EditorCommandLine()
    {
        int count = 0;
        LPWSTR* values = CommandLineToArgvW(GetCommandLineW(), &count);
        if (!values) return;
        arguments_.assign(values, values + count);
        LocalFree(values);

        const auto headless = std::find(arguments_.begin(), arguments_.end(), L"--headless");
        if (headless == arguments_.end()) return;
        headless_ = true;
        for (auto word = headless + 1; word != arguments_.end(); ++word)
            words_.push_back(std::filesystem::path(*word).u8string());
        arguments_.erase(headless, arguments_.end());
    }

    std::optional<int> EditorCommandLine::RunImportCommand() const
    {
        if (arguments_.size() < 4) return std::nullopt;

        // --bind-motion <prefab> <motion> (--bind-vmd kept for older scripts): bind a motion
        // file through its registered format.
        if (arguments_[1] == L"--bind-motion" || arguments_[1] == L"--bind-vmd")
        {
            const std::string motion = std::filesystem::path(arguments_[3]).string();
            const auto* format = ImportExtensions::FindFormat(std::filesystem::path(motion).extension().string());
            std::string error = "no registered motion format for " + motion;
            const bool bound = format && format->bindToPrefab &&
                format->bindToPrefab(std::filesystem::path(arguments_[2]).string(), motion, error, {});
            LogImportResult(bound ? "Motion bound to imported prefab" :
                "Motion binding failed: " + error);
            return bound ? 0 : 1;
        }
        if (arguments_[1] != L"--import-model" && arguments_[1] != L"--import-gltf")
            return std::nullopt;

        // Format options (e.g. --pmx-physics-high) go to the source format's parser.
        const std::string source = std::filesystem::path(arguments_[2]).string();
        const auto* format = ImportExtensions::FindFormat(std::filesystem::path(source).extension().string());
        Engine::Model::AssetImportSettings settings =
            format && format->defaultSettings ? format->defaultSettings() : Engine::Model::AssetImportSettings{};
        for (size_t index = 4; index < arguments_.size(); ++index)
            if (format && format->parseArgument) format->parseArgument(arguments_[index], settings);
        const Model::ModelImportResult result = ModelImporter::Import(
            source, std::filesystem::path(arguments_[3]).string(), settings);
        LogImportResult(result.success
            ? "Asset imported: " + (result.primaryAssetPath.empty()
                ? result.prefabPath : result.primaryAssetPath)
            : "Model import failed: " + result.message);
        return result.success ? 0 : 1;
    }

    std::string EditorCommandLine::ResolveProject() const
    {
        if (arguments_.size() > 1 && std::filesystem::exists(arguments_[1]))
            return std::filesystem::absolute(arguments_[1]).string();
        if (std::string(PROJECT_FILE).size() > 0 && std::filesystem::exists(PROJECT_FILE))
            return std::filesystem::absolute(PROJECT_FILE).string();

        std::vector<std::string> projects;
        for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::current_path()))
            if (entry.is_regular_file() && entry.path().extension() == ".proj")
                projects.push_back(std::filesystem::absolute(entry.path()).string());
        if (projects.size() == 1)
            return projects.front();
        for (const auto& project : projects)
            RememberProject(project);
        return {};
    }

    bool EditorCommandLine::HasArgument(const wchar_t* argument) const
    {
        if (arguments_.size() <= 1) return false;
        return std::find(arguments_.begin() + 1, arguments_.end(), argument) !=
            arguments_.end();
    }

    std::string EditorCommandLine::RendererOverride() const
    {
        for (size_t index = 1; index + 1 < arguments_.size(); ++index)
            if (arguments_[index] == L"--editor-renderer")
                return std::filesystem::path(arguments_[index + 1]).string();
        return {};
    }

    std::string EditorCommandLine::SceneOverride() const
    {
        for (size_t index = 1; index + 1 < arguments_.size(); ++index)
            if (arguments_[index] == L"--scene")
                return std::filesystem::path(arguments_[index + 1]).string();
        return {};
    }
}
