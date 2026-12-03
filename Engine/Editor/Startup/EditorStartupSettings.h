#pragma once

#include "Core/Model/Settings/ProjectSettings.h"

namespace Engine::Editor
{
    bool IsEngineDevelopmentDirectory();
    Model::ProjectSettings CreateEngineDevelopmentSettings();
}
