#include "Core/Components/Physics2D/Collider2D.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Physics2D/Physics2D.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace Engine::Components
{
namespace
{
constexpr const char* Shapes[] = { "Box", "Circle", "Capsule", "Polygon", "Edge", "Tilemap" };
constexpr int ShapeCount = 6;
}

Collider2D::Collider2D()
{
    SetTypeName(COMPONENT_TYPE_NAME(Collider2D));
    RegisterField("shape", shape);
    RegisterFieldTooltip("shape", "Box, Circle, Capsule, Polygon (convex, at most 8 points), Edge (segments, no area) or "
        "Tilemap (the outline of the painted cells of the Tilemap on this object).");
    RegisterField("offset", offset);
    RegisterField("size", size);
    RegisterFieldTooltip("size", "Box: width and height. Capsule: width (the diameter) and height, end to end.");
    RegisterField("radius", radius);
    RegisterField("horizontal", horizontal);
    RegisterField("points", points);
    RegisterFieldTooltip("points", "x,y pairs separated by ';', in the object's local units.");
    RegisterField("loop", loop);
    RegisterField("solidTiles", solidTiles);
    RegisterFieldTooltip("solidTiles", "For Tilemap: the tiles that collide, as numbers and ranges (0-3, 7). Empty: every tile.");
    RegisterField("density", density);
    RegisterFieldTooltip("density", "Mass per square unit. A body whose colliders all have 0 weighs 1.");
    RegisterField("friction", friction);
    RegisterField("restitution", restitution);
    RegisterFieldTooltip("restitution", "Bounce: 0 none, 1 all of it.");
    RegisterField("isTrigger", isTrigger);
    RegisterFieldTooltip("isTrigger", "Reports overlaps and pushes nothing.");
    RegisterField("oneWay", oneWay);
    RegisterFieldTooltip("oneWay", "A platform: bodies pass through it from below and the sides and land on top (its local up).");
    RegisterField("layer", layer);
    RegisterField("collidesWith", collidesWith);
    RegisterFieldTooltip("collidesWith", "The layers it collides with, a bit mask: -1 all, 1 layer 0, 2 layer 1, 3 both...");
}

Collider2D::Shape Collider2D::GetShape() const
{
    for (int index = 0; index < ShapeCount; ++index)
        if (shape == Shapes[index]) return static_cast<Shape>(index);
    return Shape::Box;
}

const char* Collider2D::ShapeName(Shape value)
{
    return Shapes[static_cast<int>(value)];
}

bool Collider2D::GetPoints(std::vector<glm::vec2>& out, std::string* error) const
{
    out.clear();
    std::stringstream entries(points);
    std::string entry;
    while (std::getline(entries, entry, ';'))
    {
        if (entry.find_first_not_of(" \t\r\n") == std::string::npos) continue;
        float x = 0.f, y = 0.f;
        char rest = 0;
        if (sscanf_s(entry.c_str(), " %f , %f %c", &x, &y, &rest, 1) != 2)
        {
            if (error) *error = "'" + entry + "' is not x,y";
            out.clear();
            return false;
        }
        out.push_back({ x, y });
    }
    return true;
}

bool Collider2D::ParseSolidTiles(std::vector<std::pair<int, int>>& ranges, std::string* error) const
{
    ranges.clear();
    std::string text = solidTiles;
    std::replace(text.begin(), text.end(), ',', ' ');
    std::stringstream entries(text);
    std::string entry;
    while (entries >> entry)
    {
        int first = 0, last = 0;
        char dash = 0, rest = 0;
        const int read = sscanf_s(entry.c_str(), "%d%c%d%c", &first, &dash, 1, &last, &rest, 1);
        if (read == 1) last = first;
        else if (read != 3 || dash != '-')
        {
            if (error) *error = "'" + entry + "' is not a tile or a range (3, 0-7)";
            ranges.clear();
            return false;
        }
        ranges.push_back({ std::min(first, last), std::max(first, last) });
    }
    return true;
}

void Collider2D::Deserialize(const JsonValue& value)
{
    Component::Deserialize(value);
    shape = ShapeName(GetShape());
    radius = std::max(radius, 0.f);
    density = std::max(density, 0.f);
    friction = std::max(friction, 0.f);
    restitution = std::max(restitution, 0.f);
    layer = std::clamp(layer, 0, 31);
}

bool Collider2D::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    int selected = static_cast<int>(GetShape());
    bool changed = false;
    if (ui.Combo("Shape", &selected, Shapes, ShapeCount)) { shape = Shapes[selected]; changed = true; }
    if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("shape"));
    const auto pair = [&](const char* label, glm::vec3& value, float minimum, float maximum)
    {
        float values[3] = { value.x, value.y, 0.f };
        if (!ui.DragFloat3(label, values, 0.01f, minimum, maximum)) return false;
        value = { values[0], values[1], 0.f };
        return true;
    };
    changed = pair("Offset", offset, 0.f, 0.f) || changed;
    const Shape kind = GetShape();
    if (kind == Shape::Box || kind == Shape::Capsule)
    {
        changed = pair("Size", size, 0.f, 10000.f) || changed;
        if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("size"));
    }
    if (kind == Shape::Circle) changed = ui.DragFloat("Radius", &radius, 0.01f, 0.f, 10000.f) || changed;
    if (kind == Shape::Capsule) changed = ui.Checkbox("Horizontal", &horizontal) || changed;
    if (kind == Shape::Polygon || kind == Shape::Edge)
    {
        char buffer[1024]{};
        strncpy_s(buffer, sizeof(buffer), points.c_str(), _TRUNCATE);
        if (ui.InputText("Points", buffer, sizeof(buffer))) { points = buffer; changed = true; }
        if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("points"));
        std::string error;
        std::vector<glm::vec2> parsed;
        if (!GetPoints(parsed, &error)) ui.DisabledLabel(error.c_str());
        if (kind == Shape::Edge) changed = ui.Checkbox("Loop", &loop) || changed;
    }
    if (kind == Shape::Tilemap)
    {
        char buffer[256]{};
        strncpy_s(buffer, sizeof(buffer), solidTiles.c_str(), _TRUNCATE);
        if (ui.InputText("Solid Tiles", buffer, sizeof(buffer))) { solidTiles = buffer; changed = true; }
        if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("solidTiles"));
        std::string error;
        std::vector<std::pair<int, int>> ranges;
        if (!ParseSolidTiles(ranges, &error)) ui.DisabledLabel(error.c_str());
    }
    if (kind != Shape::Edge && kind != Shape::Tilemap)
        changed = ui.DragFloat("Density", &density, 0.01f, 0.f, 10000.f) || changed;
    changed = ui.DragFloat("Friction", &friction, 0.01f, 0.f, 10.f) || changed;
    changed = ui.DragFloat("Restitution", &restitution, 0.01f, 0.f, 1.f) || changed;
    if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("restitution"));
    changed = ui.Checkbox("Is Trigger", &isTrigger) || changed;
    if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("isTrigger"));
    if (!isTrigger)
    {
        changed = ui.Checkbox("One Way", &oneWay) || changed;
        if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("oneWay"));
    }
    changed = ui.SliderInt("Layer", &layer, 0, 31) || changed;
    uint32_t bits = static_cast<uint32_t>(collidesWith);
    if (ui.InputUInt("Collides With", &bits)) { collidesWith = static_cast<int>(bits); changed = true; }
    if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("collidesWith"));
    if (Owner && Owner->GetScene())
    {
        const auto& world = Owner->GetScene()->GetPhysics2D();
        if (const std::string note = world.ColliderNote(*this); !note.empty())
            ui.DisabledLabel(("This collider " + note + ".").c_str());
    }
    return changed;
}
}
