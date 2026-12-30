#include "Core/UI/Kit/Theme.h"

namespace Engine::UiKit
{
namespace
{
Theme Graphite()
{
    Theme theme;
    theme.name = "Graphite";
    theme.backdrop = Color::Hex(0x111316);
    theme.panel = Color::Hex(0x1B1E23);
    theme.panelRaised = Color::Hex(0x22262C);
    theme.header = Color::Hex(0x16181C);
    theme.field = Color::Hex(0x121417);
    theme.fieldHover = Color::Hex(0x171A1E);
    theme.button = Color::Hex(0x2C3138);
    theme.buttonHover = Color::Hex(0x373D46);
    theme.buttonHeld = Color::Hex(0x262A30);
    theme.border = Color::Hex(0x2B3037);
    theme.borderStrong = Color::Hex(0x3A414B);
    theme.text = Color::Hex(0xDDE1E8);
    theme.textDim = Color::Hex(0x8B94A3);
    theme.textOnAccent = Color::Hex(0xFFFFFF);
    theme.accent = Color::Hex(0x3D7EF0);
    theme.accentHover = Color::Hex(0x5490F7);
    theme.selection = Color::Hex(0x3D7EF0, .30f);
    theme.hover = Color::Hex(0xFFFFFF, .055f);
    theme.stripe = Color::Hex(0xFFFFFF, .022f);
    theme.shadow = Color::Hex(0x000000, .50f);
    theme.success = Color::Hex(0x4CB782);
    theme.warning = Color::Hex(0xE0A33E);
    theme.danger = Color::Hex(0xE5565B);
    theme.axis[0] = Color::Hex(0xE0525C);
    theme.axis[1] = Color::Hex(0x6BB544);
    theme.axis[2] = Color::Hex(0x4384EC);
    theme.axis[3] = Color::Hex(0x9AA1AD);
    return theme;
}

Theme Midnight()
{
    Theme theme = Graphite();
    theme.name = "Midnight";
    theme.backdrop = Color::Hex(0x0A0C14);
    theme.panel = Color::Hex(0x131722);
    theme.panelRaised = Color::Hex(0x1A1F2E);
    theme.header = Color::Hex(0x0E111A);
    theme.field = Color::Hex(0x0C0F17);
    theme.fieldHover = Color::Hex(0x10141E);
    theme.button = Color::Hex(0x232A3D);
    theme.buttonHover = Color::Hex(0x2D3650);
    theme.buttonHeld = Color::Hex(0x1D2333);
    theme.border = Color::Hex(0x222A3C);
    theme.borderStrong = Color::Hex(0x33405C);
    theme.text = Color::Hex(0xD8DEEE);
    theme.textDim = Color::Hex(0x7F8AA6);
    theme.accent = Color::Hex(0x7A5CF0);
    theme.accentHover = Color::Hex(0x8F75F7);
    theme.selection = Color::Hex(0x7A5CF0, .32f);
    return theme;
}

Theme Paper()
{
    Theme theme = Graphite();
    theme.name = "Paper";
    theme.backdrop = Color::Hex(0xD5D9DF);
    theme.panel = Color::Hex(0xF6F7F9);
    theme.panelRaised = Color::Hex(0xFFFFFF);
    theme.header = Color::Hex(0xE4E7EC);
    theme.field = Color::Hex(0xFFFFFF);
    theme.fieldHover = Color::Hex(0xFAFBFC);
    theme.button = Color::Hex(0xE3E7EC);
    theme.buttonHover = Color::Hex(0xD7DCE3);
    theme.buttonHeld = Color::Hex(0xCBD1DA);
    theme.border = Color::Hex(0xCDD3DB);
    theme.borderStrong = Color::Hex(0xB4BCC7);
    theme.text = Color::Hex(0x20242B);
    theme.textDim = Color::Hex(0x646E7D);
    theme.accent = Color::Hex(0x2B69DB);
    theme.accentHover = Color::Hex(0x3F7BEA);
    theme.selection = Color::Hex(0x2B69DB, .20f);
    theme.hover = Color::Hex(0x000000, .05f);
    theme.stripe = Color::Hex(0x000000, .025f);
    theme.shadow = Color::Hex(0x1A2230, .28f);
    theme.success = Color::Hex(0x2B8F5E);
    theme.warning = Color::Hex(0xB1730F);
    theme.danger = Color::Hex(0xC9353B);
    return theme;
}
}

Theme Theme::Scaled(float scale) const
{
    Theme result = *this;
    for (float* value : { &result.textSize, &result.smallSize, &result.headingSize, &result.rowHeight, &result.listRowHeight,
        &result.titleHeight, &result.padding, &result.fieldPadding, &result.spacing, &result.itemSpacing, &result.indent,
        &result.radius, &result.panelRadius, &result.scrollbar, &result.dockGap, &result.labelMaximum })
        *value = std::round(*value * scale);
    return result;
}

const std::vector<Theme>& BuiltInThemes()
{
    static const std::vector<Theme> themes{ Graphite(), Midnight(), Paper() };
    return themes;
}

const Theme& FindTheme(const std::string& name)
{
    for (const Theme& theme : BuiltInThemes())
        if (theme.name == name) return theme;
    return BuiltInThemes().front();
}
}
