#pragma once

#include "Core/Serialization/Json.h"

#include <string>
#include <vector>

namespace Engine::Editor
{
// What differs between two scene documents (SceneSerializer::ParseSceneText), one
// line each: "Lamp: Light.intensity 1 -> 3", "Added Crate", "Scene: gridColor ...".
// Objects are matched by name and order among their siblings. Standard library
// and Json only, so tests compile it without the Engine library.
std::vector<std::string> DescribeSceneChanges(const Engine::Serialization::JsonValue& before,
    const Engine::Serialization::JsonValue& after);
}
