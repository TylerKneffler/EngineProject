#pragma once

#include "Core/Serialization/Json.h"

#include <string>
#include <vector>

// How commands print and compare values. Standard library and Json only.
namespace Engine::Editor
{
std::string Lower(std::string text);
// The shortest text that reads back as the same float: 0.3, not 0.300000012.
std::string NumberText(double number);
// Numbers as NumberText writes them, arrays included.
Engine::Serialization::JsonValue Tidy(const Engine::Serialization::JsonValue& value);
// As it can be typed: 0.1,0.2,0.3 for an array of numbers.
std::string ValueText(const Engine::Serialization::JsonValue& value);
std::string Joined(const std::vector<std::string>& values);
// "1 object", "3 objects"
std::string Counted(size_t count, const std::string& noun);
// Values that contain the wanted text without case, as "\nSimilar:" lines; empty when none do.
std::string Similar(const std::vector<std::string>& values, const std::string& wanted);
}
