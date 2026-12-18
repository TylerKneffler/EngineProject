#pragma once

#include "Core/Component.h"
#include "Core/Components/PropertyMacros.h"
#include <glm/glm.hpp>
#include <functional>
#include <string>
#include <vector>

namespace Engine::Components
{
// A value between Min and Max, dragged with the pointer or stepped with the gamepad or arrow keys when focused.
// Needs a UIButton on the same object: the button's colours draw the track and its pointer drives the value.
class UISlider final : public Engine::Core::Component
{
public:
    using ValueEvent = std::function<void(UISlider&, float)>;

    UISlider();

    PROPERTY(Inspector, EditAnywhere, Category = "UI | Slider")
    float value = 0.5f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Slider")
    float minValue = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Slider")
    float maxValue = 1.f;
    // Above 0: the value snaps to steps of this size, and a focused slider moves by one step a press.
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Slider", ClampMin = "0")
    float step = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Slider")
    std::string direction = "LeftToRight";   // LeftToRight, RightToLeft, BottomToTop, TopToBottom
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Slider")
    glm::vec3 fillColor { 0.95f, 0.75f, 0.25f };
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Slider")
    glm::vec3 handleColor { 1.f, 1.f, 1.f };
    // The handle's size across the track's length (canvas units); 0 draws no handle.
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Slider", ClampMin = "0")
    float handleSize = 16.f;

    void Update() override;
    // Sets the value (clamped, snapped) and tells the listeners when it changed.
    void SetValue(float newValue);
    // 0..1 along the track.
    float Normalized() const;
    // A focused slider's step (Step, or a tenth of the range without one); sign = direction.
    void StepBy(int steps);
    bool Vertical() const { return direction == "BottomToTop" || direction == "TopToBottom"; }
    void AddOnValueChanged(ValueEvent listener);
    std::string Describe() const;

private:
    std::vector<ValueEvent> m_onValueChanged;
};
}
