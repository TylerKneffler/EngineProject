#include "Editor/Startup/EditorCommandLine.h"

#include "Core/Renderers/RendererFactory.h"
#include "Editor/ProjectHub.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include "Core/Platform/WinApi.h"
#include <shellapi.h>

#ifndef PROJECT_FILE
#define PROJECT_FILE ""
#endif

namespace Engine::Editor
{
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

    std::string EditorCommandLine::UiOverride() const
    {
        for (size_t index = 1; index + 1 < arguments_.size(); ++index)
            if (arguments_[index] == L"--editor-ui")
                return std::filesystem::path(arguments_[index + 1]).string();
        return {};
    }

    std::string EditorCommandLine::DeviceOverride() const
    {
        const auto lower = [](std::string text)
        {
            std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return text;
        };
        for (size_t index = 1; index + 1 < arguments_.size(); ++index)
            if (arguments_[index] == L"--editor-device")
            {
                const std::string wanted = std::filesystem::path(arguments_[index + 1]).string();
                for (const auto& device : Engine::Renderers::RendererFactory::GetGraphicsDevices())
                    if (lower(device).find(lower(wanted)) != std::string::npos) return device;
                return wanted;
            }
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
