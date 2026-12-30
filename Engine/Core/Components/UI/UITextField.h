#pragma once

#include "Core/Component.h"
#include "Core/Components/PropertyMacros.h"
#include <glm/glm.hpp>
#include <functional>
#include <string>
#include <vector>

namespace Engine::Components
{
// Text the player types. Click it (or focus it and press A / Enter) to edit; Enter or A ends, Escape or B
// gives back the text it had. Needs a UIButton (the field's box) and shows its text through a UIText on the
// same object, with Placeholder in Placeholder Color while empty. While editing, gameplay keys are off.
class UITextField final : public Engine::Core::Component
{
public:
    using TextEvent = std::function<void(UITextField&, const std::string&)>;

    UITextField();

    PROPERTY(Inspector, EditAnywhere, Category = "UI | Text Field")
    std::string text;
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Text Field")
    std::string placeholder = "Type here";
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Text Field")
    glm::vec3 textColor { 1.f, 1.f, 1.f };
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Text Field")
    glm::vec3 placeholderColor { 0.6f, 0.6f, 0.65f };
    // 0: no limit.
    PROPERTY(Inspector, EditAnywhere, Category = "UI | Text Field", ClampMin = "0")
    int maxLength = 0;

    void Update() override;
    bool IsEditing() const { return m_editing; }
    void BeginEditing();
    // keep: the typed text stays (Enter); otherwise the text from before editing returns (Escape).
    void EndEditing(bool keep);
    // Typed characters (UTF-8; control characters are left out), and Backspace.
    void Type(const std::string& characters);
    void Backspace();
    void AddOnSubmit(TextEvent listener);
    std::string Describe() const;

private:
    void Show();
    bool m_editing = false;
    std::string m_before;
    double m_blink = 0.0;
    std::vector<TextEvent> m_onSubmit;
};
}
