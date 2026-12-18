#pragma once

#include "Core/Component.h"
#include "Core/Components/PropertyMacros.h"
#include <glm/glm.hpp>
#include <string>

namespace Engine::Components
{
// Root of a screen-space retained UI hierarchy. Child Objects with UIObject
// components are laid out inside this logical resolution.
class Canvas final : public Engine::Core::Component
{
public:
    Canvas();

    PROPERTY(Inspector, EditAnywhere, Category = "Canvas")
    glm::vec3 referenceResolution { 1920.f, 1080.f, 0.f };
    PROPERTY(Inspector, EditAnywhere, Category = "Canvas")
    std::string scaleMode = "ScaleWithScreen"; // ScaleWithScreen, Constant
    PROPERTY(Inspector, EditAnywhere, Category = "Canvas", Range = "0, 1")
    float matchWidthOrHeight = 0.5f;
    PROPERTY(Inspector, EditAnywhere, Category = "Canvas")
    int sortingOrder = 0;
    // Screen: over the whole view. World: a panel of Reference Resolution canvas units at the object (centred on
    // it, turned and scaled with it), World Scale world units per canvas unit, seen by the game camera (drawn over
    // the scene, not hidden by it). Pointer and focus work on both.
    PROPERTY(Inspector, EditAnywhere, Category = "Canvas")
    std::string renderMode = "Screen";   // Screen, World
    PROPERTY(Inspector, EditAnywhere, Category = "Canvas", ClampMin = "0")
    float worldScale = 0.01f;
    bool IsWorld() const { return renderMode == "World"; }
    // The frame round the widget the keyboard or gamepad has focused.
    PROPERTY(Inspector, EditAnywhere, Category = "Canvas")
    glm::vec3 focusColor { 1.f, 0.85f, 0.3f };

    glm::vec2 GetLogicalSize(float viewportAspect) const;
};
}
