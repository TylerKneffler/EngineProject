#include "Core/Components/UI/UIDropdown.h"
#include "Core/Components/UI/UIButton.h"
#include "Core/Scene/Object.h"

#include <algorithm>

namespace Engine::Components
{
namespace
{
constexpr float ListGap = 4.f;      // between the box and its list, canvas units
}

UIDropdown::UIDropdown()
{
    SetTypeName(COMPONENT_TYPE_NAME(UIDropdown));
    singlecomponent = true;
    RegisterOptionFields();
    RegisterField("placeholder", placeholder, "Content");
    RegisterFieldTooltip("placeholder", "Shown while no row is chosen (selected -1).");
    RegisterField("visibleRows", visibleRows, "List");
    RegisterFieldTooltip("visibleRows", "The open list's height in rows; more of them scroll.");
    RegisterField("listColor", listColor, "List");
    RegisterField("listAlpha", listAlpha, "List");
    RegisterField("arrowColor", arrowColor, "Rows");
}

void UIDropdown::SetOpen(bool open)
{
    if (m_open == open) return;
    m_open = open && !Items().empty();
    SetHoveredRow(m_open ? selected : -1);
    if (m_open) ScrollTo(selected, ListHeight());
}

float UIDropdown::ListHeight() const
{
    return static_cast<float>(std::clamp(static_cast<int>(Items().size()), 1, std::max(visibleRows, 1))) * std::max(rowHeight, 1.f);
}

Engine::Model::UIRect UIDropdown::ListRect(const Engine::Model::UIRect& box, const glm::vec2& canvasSize) const
{
    const float height = ListHeight(), below = box.y + box.height + ListGap, above = box.y - ListGap - height;
    const bool up = below + height > canvasSize.y && above >= 0.f;
    return { box.x, up ? above : below, box.width, height };
}

void UIDropdown::MoveHover(int rows)
{
    const int last = static_cast<int>(Items().size()) - 1;
    SetHoveredRow(std::clamp(HoveredRow() + rows, 0, std::max(last, 0)));
    ScrollTo(HoveredRow(), ListHeight());
}

std::string UIDropdown::Describe() const
{
    return "drop-down, " + DescribeOptions() + (m_open ? ", open" : "") +
        (Owner && !Owner->GetComponent<UIButton>() ? " - needs a UIButton on its object" : "");
}
}
