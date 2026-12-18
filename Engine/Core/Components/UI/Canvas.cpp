#include "Core/Components/UI/Canvas.h"
#include <algorithm>

namespace Engine::Components
{
Canvas::Canvas()
{
    SetTypeName(COMPONENT_TYPE_NAME(Canvas));
    singlecomponent = true;
    RegisterField("referenceResolution", referenceResolution, "Scaling");
    RegisterField("scaleMode", scaleMode, "Scaling");
    RegisterField("matchWidthOrHeight", matchWidthOrHeight, "Scaling");
    RegisterField("sortingOrder", sortingOrder, "Ordering");
    RegisterField("renderMode", renderMode, "World");
    RegisterFieldTooltip("renderMode", "Screen: over the view. World: a panel at the object, seen by the game camera.");
    RegisterField("worldScale", worldScale, "World");
    RegisterField("focusColor", focusColor, "Focus");
    RegisterFieldTooltip("focusColor", "The frame round the widget the keyboard or gamepad has focused.");
    RegisterFieldTooltip("worldScale", "World: world units per canvas unit (0.01: a 1920-wide canvas is 19.2 units).");
}

glm::vec2 Canvas::GetLogicalSize(float viewportAspect) const
{
    const float width = std::max(1.f, referenceResolution.x);
    const float height = std::max(1.f, referenceResolution.y);
    if (scaleMode == "Constant" || IsWorld()) return { width, height };
    const float aspect = std::max(0.01f, viewportAspect);
    const glm::vec2 matchHeight(height * aspect, height);
    const glm::vec2 matchWidth(width, width / aspect);
    return glm::mix(matchHeight, matchWidth,
        std::clamp(matchWidthOrHeight, 0.f, 1.f));
}
}
