#include "Core/Components/Input/PointerTarget.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Scene/Object.h"

namespace Engine::Components
{
PointerTarget::PointerTarget()
{
    SetTypeName(COMPONENT_TYPE_NAME(PointerTarget));
    singlecomponent = true;
    RegisterField("interactable", interactable);
    RegisterFieldTooltip("interactable", "Off: the pointer passes through it.");
    RegisterField("width", width);
    RegisterField("height", height);
    RegisterFieldTooltip("width", "The area's width in the object's units. 0 (with Height 0): the object's Sprite as drawn.");
    RegisterField("offsetX", offsetX);
    RegisterField("offsetY", offsetY);
    RegisterFieldTooltip("offsetX", "The area's centre from the object's position (without Width and Height: added to the Sprite's).");
    RegisterField("priority", priority);
    RegisterFieldTooltip("priority", "A higher priority is in front of every lower one, whatever the drawing order.");
}

bool PointerTarget::GetArea(glm::vec2& center, glm::vec2& areaSize) const
{
    const glm::vec2 offset(offsetX, offsetY);
    if (width > 0.f && height > 0.f)
    {
        center = offset;
        areaSize = { width, height };
        return true;
    }
    const Sprite* sprite = Owner ? Owner->GetComponent<Sprite>() : nullptr;
    if (!sprite || !sprite->GetTexture()) return false;
    center = sprite->GetPivotOffset() + offset;
    areaSize = sprite->GetWorldSize();
    return areaSize.x > 0.f && areaSize.y > 0.f;
}
}
