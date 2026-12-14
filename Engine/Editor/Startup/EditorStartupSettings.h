#pragma once

#include "Core/Model/Settings/ProjectSettings.h"

namespace Engine::Editor
{
    bool IsEngineDevelopmentDirectory();
    Model::ProjectSettings CreateEngineDevelopmentSettings();
    // The project's graphics profile and detail budget with the active video profile's quality
    // preset and texture pool over them, as the game player applies them (GameApplication), so
    // the editor renders a scene with the game's settings.
    Model::GraphicsProfileSettings EffectiveGraphicsProfile(const Model::ProjectSettings& settings);
    Model::DetailBudgetSettings EffectiveDetailBudget(const Model::ProjectSettings& settings);
}
