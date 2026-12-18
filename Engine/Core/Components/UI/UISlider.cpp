#include "Core/Components/UI/UISlider.h"
#include "Core/Components/UI/UIButton.h"
#include "Core/Scene/Object.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Engine::Components
{
UISlider::UISlider()
{
    SetTypeName(COMPONENT_TYPE_NAME(UISlider));
    singlecomponent = true;
    RegisterField("value", value);
    RegisterField("minValue", minValue);
    RegisterField("maxValue", maxValue);
    RegisterField("step", step);
    RegisterFieldTooltip("step", "Above 0: the value snaps to steps of this size; a focused slider moves one step a press.");
    RegisterField("direction", direction);
    RegisterFieldTooltip("direction", "LeftToRight, RightToLeft, BottomToTop or TopToBottom.");
    RegisterField("fillColor", fillColor);
    RegisterField("handleColor", handleColor);
    RegisterField("handleSize", handleSize);
    RegisterFieldTooltip("handleSize", "The handle's size along the track, in canvas units; 0 draws none. "
        "The track is the UIButton on this object (needed).");
}

float UISlider::Normalized() const
{
    const float range = maxValue - minValue;
    return std::abs(range) > 1e-9f ? std::clamp((value - minValue) / range, 0.f, 1.f) : 0.f;
}

void UISlider::SetValue(float newValue)
{
    const float low = std::min(minValue, maxValue), high = std::max(minValue, maxValue);
    newValue = std::clamp(newValue, low, high);
    if (step > 0.f) newValue = std::clamp(minValue + std::round((newValue - minValue) / step) * step, low, high);
    if (newValue == value) return;
    value = newValue;
    for (const auto& listener : m_onValueChanged) if (listener) listener(*this, value);
}

void UISlider::StepBy(int steps)
{
    const float size = step > 0.f ? step : (maxValue - minValue) * 0.1f;
    SetValue(value + size * static_cast<float>(steps));
}

void UISlider::Update()
{
    // While its button is held, the value follows the pointer along the track.
    auto* button = Owner ? Owner->GetComponent<UIButton>() : nullptr;
    if (!button || !button->IsPressed()) return;
    const glm::vec2 pointer = button->PointerPosition();
    float along = 0.f;
    if (direction == "RightToLeft") along = 1.f - pointer.x;
    else if (direction == "BottomToTop") along = 1.f - pointer.y;
    else if (direction == "TopToBottom") along = pointer.y;
    else along = pointer.x;
    SetValue(minValue + std::clamp(along, 0.f, 1.f) * (maxValue - minValue));
}

void UISlider::AddOnValueChanged(ValueEvent listener)
{
    if (listener) m_onValueChanged.push_back(std::move(listener));
}

std::string UISlider::Describe() const
{
    char text[160];
    std::snprintf(text, sizeof(text), "slider %g (%g..%g%s)%s", value, minValue, maxValue,
        step > 0.f ? (", step " + std::to_string(step)).c_str() : "",
        Owner && !Owner->GetComponent<UIButton>() ? " - needs a UIButton on its object" : "");
    return text;
}
}
