#pragma once
#include "Core/Component.h"
#include "Core/Components/PropertyMacros.h"
#include <glm/glm.hpp>

namespace Engine::Components
{
// Makes its object something the pointer can hover, press, drag and drop on (Engine::Input::Pointer).
// The area is a rectangle in the object's own XY plane, turned and scaled with it: the object's Sprite
// when Width and Height are 0, else Width x Height, centred at Offset. Of the targets under the pointer the one in front
// is taken: the higher Priority first, then as sprites are drawn (2D: the sorting layer, the lower Z,
// the later object; 3D: the nearer one).
class PointerTarget : public Engine::Core::Component
{
public:
    PointerTarget();
    bool RequiresUpdate() const override { return false; }

    // Off: the pointer passes through it.
    PROPERTY(Inspector, EditAnywhere, Category = "Pointer")
    bool interactable = true;
    // Width and height in the object's units; 0: the object's Sprite as drawn.
    PROPERTY(Inspector, EditAnywhere, Category = "Pointer", ClampMin = "0")
    float width = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Pointer", ClampMin = "0")
    float height = 0.f;
    // The area's centre from the object's position (without Width and Height: added to the Sprite's).
    PROPERTY(Inspector, EditAnywhere, Category = "Pointer")
    float offsetX = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Pointer")
    float offsetY = 0.f;
    // A higher priority is in front of every lower one, whatever the drawing order.
    PROPERTY(Inspector, EditAnywhere, Category = "Pointer")
    int priority = 0;

    // The area in the object's XY plane: its centre and its size. False when it has none (no Sprite, no Width and Height).
    bool GetArea(glm::vec2& center, glm::vec2& areaSize) const;
};
}
