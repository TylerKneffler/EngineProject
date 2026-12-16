#pragma once

#include "Core/Components/Terrain/Editing/LandscapeGenerator.h"
#include "Editor/Commands/ProjectCommandContext.h"

#include <string>
#include <vector>

// The landscape generator's settings as command options, the same for
// `landscape generate`, `settings` and `regenerate`.
namespace Engine::Editor
{
std::vector<Engine::Commands::CommandArgument> LandscapeArguments();
// Changes what was given. False with the reason in error.
bool ReadLandscapeSettings(const ProjectCommandContext& context, const Engine::Commands::CommandArguments& arguments,
    Engine::Components::LandscapeGeneratorSettings& settings, std::string& error);
}
