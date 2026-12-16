#pragma once
#include "pch.h"
#include "Core/Model/Settings/ProjectSettings.h"
#include <pugixml.hpp>

// ---------------------------------------------------------------------------
// ProjectLoader
//
// Loads and parses project configuration from .proj XML files.
// Provides settings to configure the engine and editor at startup.
//
// Usage:
//   ProjectLoader loader;
//   ProjectSettings settings = loader.LoadProject("MyGame.proj");
//   renderer.SetClearColor(settings.clearColor);
//   assetsExplorer.Init(settings.assetsDirectory);
// ---------------------------------------------------------------------------
namespace Engine::Core
{
class ProjectLoader
{
public:
    using ProjectSettings = Engine::Model::ProjectSettings;

    ProjectLoader()  = default;
    ~ProjectLoader() = default;

    // Loads and parses the project configuration file
    // Throws std::runtime_error if file cannot be read or parsed
    ProjectSettings LoadProject(const std::string& projFilePath);
    // Reads the sections edited in Project Preferences over existing settings;
    // what the node does not name is left as it is. Throws on invalid numbers.
    void ReadPreferences(const pugi::xml_node& projectNode, ProjectSettings& settings);

private:
    // Helper methods for parsing XML elements
    void ParseMetadata(const pugi::xml_node& projectNode, ProjectSettings& settings);
    void ParsePaths(const pugi::xml_node& projectNode, ProjectSettings& settings);
    void ParseBuild(const pugi::xml_node& projectNode, ProjectSettings& settings);
    void ParseEditor(const pugi::xml_node& projectNode, ProjectSettings& settings);
    void ParseRendering(const pugi::xml_node& projectNode, ProjectSettings& settings);
    void ParseAspectRatio(const pugi::xml_node& projectNode, ProjectSettings& settings);
    void ParseDependencies(const pugi::xml_node& projectNode,
        ProjectSettings& settings, const std::string& projectFilePath);
    void ParseComponents(const pugi::xml_node& projectNode, ProjectSettings& settings);
};
}
