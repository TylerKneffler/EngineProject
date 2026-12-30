#include "Core/Components/UI/UIOptions.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Engine::Components
{
void UIOptions::RegisterOptionFields()
{
    RegisterField("items", items, "Content");
    RegisterFieldTooltip("items", "The rows' texts, separated by |.");
    RegisterField("selected", selected, "Content");
    RegisterFieldTooltip("selected", "The chosen row, from 0; -1 for none.");
    RegisterField("rowHeight", rowHeight, "Rows");
    RegisterField("rowPadding", rowPadding, "Rows");
    RegisterFieldTooltip("rowPadding", "Left and right of a row's text. The font, size and colour are those of the UIText on this object.");
    RegisterField("selectedColor", selectedColor, "Rows");
    RegisterField("selectedAlpha", selectedAlpha, "Rows");
    RegisterField("selectedTextColor", selectedTextColor, "Rows");
    RegisterField("hoverColor", hoverColor, "Rows");
    RegisterField("hoverAlpha", hoverAlpha, "Rows");
}

const std::vector<std::string>& UIOptions::Items() const
{
    if (m_parsed == items && (!m_items.empty() || items.empty())) return m_items;
    m_parsed = items;
    m_items.clear();
    if (items.empty()) return m_items;
    for (size_t start = 0; start <= items.size();)
    {
        const size_t end = std::min(items.find('|', start), items.size());
        m_items.push_back(items.substr(start, end - start));
        start = end + 1;
    }
    return m_items;
}

void UIOptions::SetItems(const std::vector<std::string>& texts)
{
    items.clear();
    for (size_t index = 0; index < texts.size(); ++index) items += (index ? "|" : "") + texts[index];
    if (selected >= static_cast<int>(Items().size())) Select(static_cast<int>(Items().size()) - 1);
}

const std::string& UIOptions::SelectedText() const
{
    static const std::string none;
    const auto& texts = Items();
    return selected >= 0 && selected < static_cast<int>(texts.size()) ? texts[static_cast<size_t>(selected)] : none;
}

void UIOptions::Select(int index)
{
    index = std::clamp(index, -1, static_cast<int>(Items().size()) - 1);
    if (index == selected) return;
    selected = index;
    m_showSelected = true;
    for (const auto& listener : m_onSelectionChanged) listener(*this, selected);
}

void UIOptions::AddOnSelectionChanged(SelectionEvent listener)
{
    if (listener) m_onSelectionChanged.push_back(std::move(listener));
}

float UIOptions::MaximumScroll(float areaHeight) const
{
    return std::max(static_cast<float>(Items().size()) * std::max(rowHeight, 1.f) - areaHeight, 0.f);
}

bool UIOptions::ScrollBy(float amount, float areaHeight)
{
    const float before = m_scroll;
    m_scroll = std::clamp(m_scroll + amount, 0.f, MaximumScroll(areaHeight));
    return m_scroll != before;
}

void UIOptions::SettleScroll(float areaHeight)
{
    if (m_showSelected) ScrollTo(selected, areaHeight);
    else ScrollBy(0.f, areaHeight);
    m_showSelected = false;
}

void UIOptions::ScrollTo(int index, float areaHeight)
{
    if (index >= 0)
    {
        const float height = std::max(rowHeight, 1.f), top = static_cast<float>(index) * height;
        m_scroll = std::max(std::min(m_scroll, top), top + height - areaHeight);
    }
    ScrollBy(0.f, areaHeight);
}

int UIOptions::RowAt(float yInArea, float areaHeight) const
{
    if (yInArea < 0.f || yInArea >= areaHeight) return -1;
    const int row = static_cast<int>(std::floor((yInArea + m_scroll) / std::max(rowHeight, 1.f)));
    return row < static_cast<int>(Items().size()) ? row : -1;
}

std::string UIOptions::DescribeOptions() const
{
    char text[96];
    std::snprintf(text, sizeof(text), "row %d of %zu", selected, Items().size());
    return text + (SelectedText().empty() ? std::string() : " '" + SelectedText() + "'");
}
}
