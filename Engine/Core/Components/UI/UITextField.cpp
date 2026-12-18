#include "Core/Components/UI/UITextField.h"
#include "Core/Components/UI/UIButton.h"
#include "Core/Components/UI/UIText.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include <cmath>
#include <cstdio>

namespace Engine::Components
{
UITextField::UITextField()
{
    SetTypeName(COMPONENT_TYPE_NAME(UITextField));
    singlecomponent = true;
    RegisterField("text", text);
    RegisterField("placeholder", placeholder);
    RegisterFieldTooltip("placeholder", "Shown in Placeholder Color while the text is empty.");
    RegisterField("textColor", textColor);
    RegisterField("placeholderColor", placeholderColor);
    RegisterField("maxLength", maxLength);
    RegisterFieldTooltip("maxLength", "The most characters; 0 for no limit. The field needs a UIButton (its box) and a "
        "UIText (its text) on the same object.");
}

void UITextField::BeginEditing()
{
    if (m_editing) return;
    m_editing = true;
    m_before = text;
    m_blink = 0.0;
}

void UITextField::EndEditing(bool keep)
{
    if (!m_editing) return;
    m_editing = false;
    if (!keep) text = m_before;
    else for (const auto& listener : m_onSubmit) if (listener) listener(*this, text);
    Show();
}

void UITextField::Type(const std::string& characters)
{
    for (const char character : characters)
    {
        if (static_cast<unsigned char>(character) < 32 || static_cast<unsigned char>(character) > 126) continue;
        if (maxLength > 0 && static_cast<int>(text.size()) >= maxLength) break;
        text += character;
    }
    m_blink = 0.0;
}

void UITextField::Backspace()
{
    if (!text.empty()) text.pop_back();
    m_blink = 0.0;
}

void UITextField::Show()
{
    auto* label = Owner ? Owner->GetComponent<UIText>() : nullptr;
    if (!label) return;
    // A caret that blinks twice a second while editing.
    const bool caret = m_editing && std::fmod(m_blink, 1.0) < 0.5;
    if (text.empty() && !m_editing)
    {
        label->text = placeholder;
        label->color = placeholderColor;
    }
    else
    {
        label->text = text + (caret ? "|" : m_editing ? " " : "");
        label->color = textColor;
    }
}

void UITextField::Update()
{
    auto* button = Owner ? Owner->GetComponent<UIButton>() : nullptr;
    if (button && button->IsPressed()) BeginEditing();
    if (Owner && Owner->GetScene()) m_blink += Owner->GetScene()->GetDeltaTime();
    Show();
}

void UITextField::AddOnSubmit(TextEvent listener)
{
    if (listener) m_onSubmit.push_back(std::move(listener));
}

std::string UITextField::Describe() const
{
    std::string result = "text field \"" + text + "\"" + (m_editing ? " (editing)" : "");
    if (Owner && !Owner->GetComponent<UIButton>()) result += " - needs a UIButton on its object";
    if (Owner && !Owner->GetComponent<UIText>()) result += " - needs a UIText on its object";
    return result;
}
}
