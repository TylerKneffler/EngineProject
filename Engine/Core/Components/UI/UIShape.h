#pragma once

#include "Core/Component.h"
#include "Core/Components/PropertyMacros.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <string>

namespace Engine::Components
{
// Round corners, a border and a shadow for the UIImage, UIButton, UISlider or UILineGraph on the same object, which keeps
// its colours. Sizes are canvas units. Without this component they are plain rectangles.
class UIShape final : public Engine::Core::Component
{
public:
    UIShape();

    // At most half the box's shorter side: a large value makes a pill or a circle.
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Shape", ClampMin = "0")
    float cornerRadius = 12.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Shape")
    std::string corners = "All";    // All, Top, Bottom, Left, Right
    // The colour is multiplied by this towards the lower edge; white: none.
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Shape")
    glm::vec3 bottomTint { 1.f };
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Shape | Border", ClampMin = "0")
    float borderWidth = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Shape | Border")
    glm::vec3 borderColor { 1.f };
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Shape | Border", Range = "0, 1")
    float borderAlpha = 1.f;
    // How far the shadow fades to each side of its edge; 0: no shadow.
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Shape | Shadow", ClampMin = "0")
    float shadowSize = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Shape | Shadow")
    glm::vec3 shadowOffset { 0.f, 6.f, 0.f };
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Shape | Shadow")
    glm::vec3 shadowColor { 0.f };
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Shape | Shadow", Range = "0, 1")
    float shadowAlpha = 0.5f;

    // Bits: top left 1, top right 2, bottom right 4, bottom left 8.
    uint32_t CornerBits() const;
};
}
