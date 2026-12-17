#pragma once

#include "Core/Scene/Object.h"

#include <string>

namespace Engine::Editor
{
// Why a change to the objects at `object` would be lost, or empty. A scene
// stores a linked prefab instance as values that differ from the prefab: objects
// added, moved or bound inside it are gone when the scene loads.
inline std::string LinkedInstanceProblem(const Engine::Core::Object* object)
{
    const Engine::Core::Object* root = object ? object->GetPrefabInstanceRoot() : nullptr;
    if (!root) return {};
    return (object == root ? "'" + object->name + "' is a prefab instance"
        : "'" + object->name + "' is part of the prefab instance '" + root->name + "'") +
        ", which would not keep this. Open the prefab, or unpack the instance, first.";
}
}
