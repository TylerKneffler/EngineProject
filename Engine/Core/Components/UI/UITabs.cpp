#include "Core/Components/UI/UITabs.h"
#include "Core/Components/UI/UIButton.h"
#include "Core/Scene/Object.h"

#include <algorithm>

namespace Engine::Components
{
UITabs::UITabs()
{
    SetTypeName(COMPONENT_TYPE_NAME(UITabs));
    singlecomponent = true;
    RegisterField("selected", selected);
    RegisterFieldTooltip("selected", "The chosen tab, from 0: the children of this object that have a UIButton, in order.");
    RegisterField("pages", pages);
    RegisterFieldTooltip("pages", "The name of an object beside this one or below it. Its children are the tabs' pages, in order: while the "
        "game plays, only the chosen one is enabled.");
    RegisterField("selectedColor", selectedColor);
}

std::vector<UIButton*> UITabs::Tabs() const
{
    std::vector<UIButton*> tabs;
    if (Owner)
        for (Engine::Core::Object* child : Owner->Children)
            if (UIButton* button = child ? child->GetComponent<UIButton>() : nullptr) tabs.push_back(button);
    return tabs;
}

Engine::Core::Object* UITabs::FindPages() const
{
    if (!Owner || pages.empty()) return nullptr;
    for (const Engine::Core::Object* parent : { static_cast<const Engine::Core::Object*>(Owner), static_cast<const Engine::Core::Object*>(Owner->Parent) })
        if (parent)
            for (Engine::Core::Object* child : parent->Children)
                if (child && child != Owner && child->name == pages) return child;
    return nullptr;
}

void UITabs::Update()
{
    Engine::Core::Object* container = FindPages();
    if (!container) return;
    int index = 0;
    for (Engine::Core::Object* page : container->Children)
        if (page)
            if (const bool shown = index++ == selected; page->enabled != shown) page->enabled = shown;
}

void UITabs::Select(int index)
{
    index = std::clamp(index, 0, std::max(static_cast<int>(Tabs().size()) - 1, 0));
    if (index == selected) return;
    selected = index;
    for (const auto& listener : m_onSelectionChanged) listener(*this, selected);
}

void UITabs::SelectTab(const UIButton* tab)
{
    const auto tabs = Tabs();
    if (const auto found = std::find(tabs.begin(), tabs.end(), tab); found != tabs.end())
        Select(static_cast<int>(found - tabs.begin()));
}

void UITabs::AddOnSelectionChanged(SelectionEvent listener)
{
    if (listener) m_onSelectionChanged.push_back(std::move(listener));
}

std::string UITabs::Describe() const
{
    const auto tabs = Tabs();
    std::string text = "tabs, " + std::to_string(selected) + " of " + std::to_string(tabs.size()) + " chosen";
    if (tabs.empty()) text += " - needs children with a UIButton";
    if (!pages.empty()) text += FindPages() ? ", pages in '" + pages + "'" : ", no object '" + pages + "' beside it for the pages";
    return text;
}
}
