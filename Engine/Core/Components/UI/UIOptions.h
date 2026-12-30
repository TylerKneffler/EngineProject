#pragma once

#include "Core/Component.h"
#include "Core/Components/PropertyMacros.h"
#include "Core/Model/UIData.h"
#include <glm/glm.hpp>
#include <functional>
#include <string>
#include <vector>

namespace Engine::Components
{
// What a UIList and a UIDropdown share: rows of text, one of them chosen. On an object with a UIObject and a UIButton (the
// box, which takes the pointer and the focus). The UIText on the object gives the rows their font, size, colour and
// alignment. Sizes are canvas units.
class UIOptions : public Engine::Core::Component
{
public:
    using SelectionEvent = std::function<void(UIOptions&, int)>;

    // Separated by |.
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Options")
    std::string items = "One|Two|Three";
    // From 0; -1: none.
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Options", ClampMin = "-1")
    int selected = 0;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Options | Rows", ClampMin = "1")
    float rowHeight = 44.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Options | Rows", ClampMin = "0")
    float rowPadding = 16.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Options | Rows")
    glm::vec3 selectedColor { 0.18f, 0.48f, 0.90f };
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Options | Rows", Range = "0, 1")
    float selectedAlpha = 1.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Options | Rows")
    glm::vec3 selectedTextColor { 1.f };
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Options | Rows")
    glm::vec3 hoverColor { 1.f };
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Options | Rows", Range = "0, 1")
    float hoverAlpha = 0.12f;

    const std::vector<std::string>& Items() const;
    void SetItems(const std::vector<std::string>& texts);
    // Empty when none is chosen.
    const std::string& SelectedText() const;
    // Chooses a row (-1: none) and tells the listeners when it is another one.
    void Select(int index);
    void AddOnSelectionChanged(SelectionEvent listener);

    // ---- The rows in `area`, which shows a part of them ----
    float Scroll() const { return m_scroll; }
    // False when it is at that end already.
    bool ScrollBy(float amount, float areaHeight);
    void ScrollTo(int index, float areaHeight);
    bool Scrolls(float areaHeight) const { return MaximumScroll(areaHeight) > 0.f; }
    // Before the rows are drawn: a row chosen since the last time is scrolled to, and the scroll stays inside the rows.
    void SettleScroll(float areaHeight);
    int RowAt(float yInArea, float areaHeight) const;       // -1: none
    int HoveredRow() const { return m_hovered; }
    void SetHoveredRow(int index) { m_hovered = index; }

protected:
    void RegisterOptionFields();
    std::string DescribeOptions() const;

private:
    float MaximumScroll(float areaHeight) const;

    mutable std::string m_parsed;
    mutable std::vector<std::string> m_items;
    std::vector<SelectionEvent> m_onSelectionChanged;
    float m_scroll = 0.f;
    int m_hovered = -1;
    bool m_showSelected = true;
};
}
