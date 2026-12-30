#pragma once

#include "Core/Component.h"
#include "Core/Components/PropertyMacros.h"
#include <glm/glm.hpp>
#include <functional>
#include <string>
#include <vector>

namespace Engine::Components
{
class UIButton;

// On the parent of a row of UIButtons, the tabs: one is chosen by a click, A or Enter, and has the selected colour. With
// the name of an object in Pages, its children are the tabs' pages in the same order and only the chosen one is enabled.
class UITabs final : public Engine::Core::Component
{
public:
    using SelectionEvent = std::function<void(UITabs&, int)>;
    UITabs();

    // From 0.
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Tabs", ClampMin = "0")
    int selected = 0;
    // Beside this object or below it.
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Tabs")
    std::string pages = "Pages";
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Tabs")
    glm::vec3 selectedColor { 0.18f, 0.48f, 0.90f };

    void Update() override;
    void Select(int index);
    void SelectTab(const UIButton* tab);
    void AddOnSelectionChanged(SelectionEvent listener);
    // The buttons below it, in order.
    std::vector<UIButton*> Tabs() const;
    std::string Describe() const;

private:
    Engine::Core::Object* FindPages() const;

    std::vector<SelectionEvent> m_onSelectionChanged;
};
}
