#pragma once
#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace Engine::Components
{
// The outline an animation control is drawn with. The numbers are not saved,
// the names are (ControlShapeNames).
enum class ControlShape
{
    Circle, Square, Diamond, Triangle, Cross, Arrows, ArrowsX, ArrowsY,
    Eye, Mouth, Head, Sphere, Cube, Custom, Count
};
const std::vector<const char*>& ControlShapeNames();
ControlShape ControlShapeFromName(const std::string& name);
const char* ControlShapeName(ControlShape shape);

// Lines through points of a shape that fits -1..1. Flat shapes lie in the XY
// plane and face +Z.
using ControlStrokes = std::vector<std::vector<glm::vec3>>;
const ControlStrokes& ControlShapeStrokes(ControlShape shape);
}
