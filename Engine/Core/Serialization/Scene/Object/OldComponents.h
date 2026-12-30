#pragma once
#include "Core/Serialization/Json.h"
#include <string>
#include <vector>

// What scenes and prefabs of older versions hold, as today's components.
namespace Engine::Serialization::OldComponents
{
// Today's name of a type that was renamed; the same text for all others.
std::string Name(const std::string& type);
// Whether the data of a renamed component has another form too, and that data as it is now.
bool Changed(const std::string& type);
JsonValue Current(const JsonValue& component);
// No component any more: what it did is in those of Split.
bool Gone(const std::string& type);
// Components that others were split into, to load after an object's own ones.
std::vector<JsonValue> Split(const JsonValue& components);
}
