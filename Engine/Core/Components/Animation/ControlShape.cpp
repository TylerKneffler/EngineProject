#include "Core/Components/Animation/ControlShape.h"
#include <array>
#include <cmath>

namespace Engine::Components
{
namespace
{
constexpr float Tau = 6.2831853f;
using Stroke = std::vector<glm::vec3>;

Stroke Ellipse(float width, float height, int axis = 2, int points = 32)
{
    Stroke stroke;
    for (int i = 0; i <= points; ++i)
    {
        const float angle = Tau * static_cast<float>(i % points) / static_cast<float>(points);
        const float a = std::cos(angle) * width, b = std::sin(angle) * height;
        stroke.push_back(axis == 2 ? glm::vec3(a, b, 0.f) : axis == 1 ? glm::vec3(a, 0.f, b) : glm::vec3(0.f, a, b));
    }
    return stroke;
}

Stroke Closed(std::initializer_list<glm::vec2> points)
{
    Stroke stroke;
    for (const auto& point : points) stroke.emplace_back(point, 0.f);
    stroke.push_back(stroke.front());
    return stroke;
}

// Two arcs that meet in corners at the left and right.
Stroke Lens(float upper, float lower, float cornerDrop)
{
    Stroke stroke;
    constexpr int Points = 14;
    for (int i = 0; i <= Points; ++i)
    {
        const float x = -1.f + 2.f * static_cast<float>(i) / Points;
        stroke.emplace_back(x, (1.f - x * x) * upper - x * x * cornerDrop, 0.f);
    }
    for (int i = Points - 1; i >= 0; --i)
    {
        const float x = -1.f + 2.f * static_cast<float>(i) / Points;
        stroke.emplace_back(x, -(1.f - x * x) * lower - x * x * cornerDrop, 0.f);
    }
    return stroke;
}

// An arrow from the middle to 1 along a direction, open at the middle.
Stroke Arrow(glm::vec2 direction)
{
    const glm::vec2 side(-direction.y, direction.x);
    const auto at = [&](float along, float across) { return glm::vec3(direction * along + side * across, 0.f); };
    return { at(.16f, .16f), at(.6f, .16f), at(.6f, .36f), at(1.f, 0.f), at(.6f, -.36f), at(.6f, -.16f), at(.16f, -.16f) };
}

std::array<ControlStrokes, static_cast<size_t>(ControlShape::Count)> Build()
{
    std::array<ControlStrokes, static_cast<size_t>(ControlShape::Count)> shapes;
    const auto shape = [&](ControlShape name) -> ControlStrokes& { return shapes[static_cast<size_t>(name)]; };
    shape(ControlShape::Circle) = { Ellipse(1.f, 1.f) };
    shape(ControlShape::Square) = { Closed({ {-.9f, -.9f}, {.9f, -.9f}, {.9f, .9f}, {-.9f, .9f} }) };
    shape(ControlShape::Diamond) = { Closed({ {0.f, -1.f}, {1.f, 0.f}, {0.f, 1.f}, {-1.f, 0.f} }) };
    shape(ControlShape::Triangle) = { Closed({ {-.95f, -.75f}, {.95f, -.75f}, {0.f, .95f} }) };
    shape(ControlShape::Cross) = { Closed({ {-.33f, -1.f}, {.33f, -1.f}, {.33f, -.33f}, {1.f, -.33f}, {1.f, .33f}, {.33f, .33f},
        {.33f, 1.f}, {-.33f, 1.f}, {-.33f, .33f}, {-1.f, .33f}, {-1.f, -.33f}, {-.33f, -.33f} }) };
    shape(ControlShape::ArrowsX) = { Arrow({ 1.f, 0.f }), Arrow({ -1.f, 0.f }) };
    shape(ControlShape::ArrowsY) = { Arrow({ 0.f, 1.f }), Arrow({ 0.f, -1.f }) };
    shape(ControlShape::Arrows) = { Arrow({ 1.f, 0.f }), Arrow({ -1.f, 0.f }), Arrow({ 0.f, 1.f }), Arrow({ 0.f, -1.f }) };
    shape(ControlShape::Eye) = { Lens(.62f, .5f, 0.f), Ellipse(.36f, .36f) };
    shape(ControlShape::Mouth) = { Lens(.4f, .55f, -.12f), Lens(.04f, .1f, -.12f) };
    // The skull above, the jaw to a chin below.
    Stroke head;
    for (int i = 0; i <= 16; ++i)
    {
        const float angle = Tau * .5f * static_cast<float>(i) / 16.f;
        head.emplace_back(std::cos(angle) * .78f, .22f + std::sin(angle) * .78f, 0.f);
    }
    for (const glm::vec2 point : { glm::vec2(-.7f, -.3f), { -.45f, -.72f }, { -.17f, -1.f }, { .17f, -1.f }, { .45f, -.72f }, { .7f, -.3f }, { .78f, .22f } })
        head.emplace_back(point, 0.f);
    shape(ControlShape::Head) = { head };
    shape(ControlShape::Sphere) = { Ellipse(1.f, 1.f, 2), Ellipse(1.f, 1.f, 1), Ellipse(1.f, 1.f, 0) };
    const auto face = [](float z) { return Stroke{ {-.8f, -.8f, z}, {.8f, -.8f, z}, {.8f, .8f, z}, {-.8f, .8f, z}, {-.8f, -.8f, z} }; };
    auto& cube = shape(ControlShape::Cube);
    cube = { face(-.8f), face(.8f) };
    for (const float x : { -.8f, .8f }) for (const float y : { -.8f, .8f }) cube.push_back({ { x, y, -.8f }, { x, y, .8f } });
    // Custom without points of its own.
    shape(ControlShape::Custom) = shape(ControlShape::Circle);
    return shapes;
}
}

const std::vector<const char*>& ControlShapeNames()
{
    static const std::vector<const char*> names{ "Circle", "Square", "Diamond", "Triangle", "Cross", "Arrows", "ArrowsX", "ArrowsY",
        "Eye", "Mouth", "Head", "Sphere", "Cube", "Custom" };
    return names;
}

ControlShape ControlShapeFromName(const std::string& name)
{
    const auto& names = ControlShapeNames();
    for (size_t i = 0; i < names.size(); ++i)
        if (name == names[i]) return static_cast<ControlShape>(i);
    return ControlShape::Circle;
}

const char* ControlShapeName(ControlShape shape)
{
    const auto index = static_cast<size_t>(shape);
    return index < ControlShapeNames().size() ? ControlShapeNames()[index] : "Circle";
}

const ControlStrokes& ControlShapeStrokes(ControlShape shape)
{
    static const auto shapes = Build();
    const auto index = static_cast<size_t>(shape);
    return shapes[index < shapes.size() ? index : 0];
}
}
