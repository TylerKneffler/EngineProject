#include "Editor/Core/Importers/ImportExtensions.h"

namespace Engine::Editor
{
// A project adds editor extensions (import formats, motion retargeters) by
// replacing this file in its Engine/ overlay (<project>/Engine/Editor/
// ProjectEditorExtensions.cpp) and registering them here:
//
//   ImportExtensions::RegisterFormat({ ".xyz", "XYZ model", ... });
//
// The engine's own formats are registered before these (ImportExtensions::EnsureRegistered).
void RegisterProjectEditorExtensions()
{
}
}
