#pragma once
#include "Core/UI/Gui/Gui.h"

namespace Engine::Editor
{
// The look of a button that is switched on, in the theme's accent colour: lives around the Button call and what is drawn on it.
class SwitchedOnButton
{
public:
    explicit SwitchedOnButton(bool on) : m_on(on)
    {
        if (!on) return;
        const GuiVec4 accent = Gui::GetStyleColorVec4(GuiCol_CheckMark), behind = Gui::GetStyleColorVec4(GuiCol_WindowBg);
        const auto mix = [&](float amount)
        {
            return GuiVec4(behind.x + (accent.x - behind.x) * amount, behind.y + (accent.y - behind.y) * amount,
                behind.z + (accent.z - behind.z) * amount, 1.f);
        };
        const GuiVec4 fill = mix(.7f);
        const bool dark = fill.x * .3f + fill.y * .59f + fill.z * .11f < .6f;
        Gui::PushStyleColor(GuiCol_Button, fill);
        Gui::PushStyleColor(GuiCol_ButtonHovered, mix(.85f));
        Gui::PushStyleColor(GuiCol_ButtonActive, mix(.6f));
        Gui::PushStyleColor(GuiCol_Text, dark ? GuiVec4(1.f, 1.f, 1.f, 1.f) : GuiVec4(.08f, .09f, .11f, 1.f));
    }
    ~SwitchedOnButton() { End(); }
    SwitchedOnButton(const SwitchedOnButton&) = delete;
    SwitchedOnButton& operator=(const SwitchedOnButton&) = delete;

    // Before the tooltip, which has the usual colours.
    void End()
    {
        if (m_on) Gui::PopStyleColor(4);
        m_on = false;
    }

private:
    bool m_on = false;
};
}
