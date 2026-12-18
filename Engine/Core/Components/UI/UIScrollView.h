#pragma once

#include "Core/Component.h"
#include "Core/Components/PropertyMacros.h"
#include <glm/glm.hpp>
#include <string>

namespace Engine::Components
{
// On a UIObject: its children move by Scroll and are clipped to its rect. The mouse wheel scrolls it while the
// pointer is over it, a drag (mouse or touch) not started on a button moves it, and gamepad focus scrolls to the
// focused child. Scroll is clamped to the children's extent.
class UIScrollView final : public Engine::Core::Component
{
public:
    UIScrollView();

    // How far the content is moved (canvas units, x right, y down).
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Scroll View")
    glm::vec3 scroll { 0.f };
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Scroll View")
    bool vertical = true;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Scroll View")
    bool horizontal = false;
    // Canvas units per wheel notch.
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Scroll View", ClampMin = "0")
    float wheelStep = 60.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Scroll View")
    bool dragToScroll = true;

    // UILayout reports the children's extent and the view's size, and the scroll is clamped to them.
    void SetExtent(const glm::vec2& content, const glm::vec2& view);
    glm::vec2 MaximumScroll() const;
    void ScrollBy(const glm::vec2& delta);
    std::string Describe() const;

private:
    glm::vec2 m_content { 0.f }, m_view { 0.f };
};
}
