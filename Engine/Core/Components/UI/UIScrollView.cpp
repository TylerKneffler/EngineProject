#include "Core/Components/UI/UIScrollView.h"
#include <algorithm>
#include <cstdio>

namespace Engine::Components
{
UIScrollView::UIScrollView()
{
    SetTypeName(COMPONENT_TYPE_NAME(UIScrollView));
    singlecomponent = true;
    RegisterField("scroll", scroll);
    RegisterFieldTooltip("scroll", "How far the children are moved (canvas units, x right, y down); clamped to their extent.");
    RegisterField("vertical", vertical);
    RegisterField("horizontal", horizontal);
    RegisterField("wheelStep", wheelStep);
    RegisterFieldTooltip("wheelStep", "Canvas units per mouse wheel notch.");
    RegisterField("dragToScroll", dragToScroll);
    RegisterFieldTooltip("dragToScroll", "A mouse or touch drag that does not start on a button scrolls it.");
}

glm::vec2 UIScrollView::MaximumScroll() const
{
    return glm::max(m_content - m_view, glm::vec2(0.f));
}

void UIScrollView::SetExtent(const glm::vec2& content, const glm::vec2& view)
{
    m_content = content;
    m_view = view;
    const glm::vec2 maximum = MaximumScroll();
    scroll.x = horizontal ? std::clamp(scroll.x, 0.f, maximum.x) : 0.f;
    scroll.y = vertical ? std::clamp(scroll.y, 0.f, maximum.y) : 0.f;
}

void UIScrollView::ScrollBy(const glm::vec2& delta)
{
    const glm::vec2 maximum = MaximumScroll();
    if (horizontal) scroll.x = std::clamp(scroll.x + delta.x, 0.f, maximum.x);
    if (vertical) scroll.y = std::clamp(scroll.y + delta.y, 0.f, maximum.y);
}

std::string UIScrollView::Describe() const
{
    char text[160];
    const glm::vec2 maximum = MaximumScroll();
    std::snprintf(text, sizeof(text), "scroll view at %g,%g of %g,%g (content %gx%g in %gx%g)", scroll.x, scroll.y,
        maximum.x, maximum.y, m_content.x, m_content.y, m_view.x, m_view.y);
    return text;
}
}
