#pragma once

#include "Core/ProjectLoader.h"
#include <string>

namespace Engine::Game
{
Engine::Model::ProjectSettings LoadGameProjectSettings();
std::string GetFallbackScenePath();
// An exported game, started in its own folder: what it needs and does not find, for the player to read; empty when complete.
std::string DescribeMissingExportParts();
}
