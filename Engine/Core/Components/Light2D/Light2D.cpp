#include "Core/Components/Light2D/Light2D.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Scene/Object.h"
#include <algorithm>
#include <cstdio>

namespace Engine::Components
{
namespace
{
constexpr const char* Types[] = { "Global", "Point", "Spot" };
}

Light2D::Light2D()
{
    SetTypeName(COMPONENT_TYPE_NAME(Light2D));
    RegisterField("lightType", lightType);
    RegisterFieldTooltip("lightType", "0 Global (lights every lit sprite evenly), 1 Point, 2 Spot (a cone round the object's +X).");
    RegisterField("color", color);
    RegisterField("intensity", intensity);
    RegisterField("radius", radius);
    RegisterFieldTooltip("radius", "Point and Spot: where the light reaches 0, in world units.");
    RegisterField("innerRadius", innerRadius);
    RegisterFieldTooltip("innerRadius", "Full strength inside this distance.");
    RegisterField("falloff", falloff);
    RegisterFieldTooltip("falloff", "The curve between the radii: 1 linear, 2 quadratic.");
    RegisterField("angle", angle);
    RegisterFieldTooltip("angle", "Spot: the cone's full angle in degrees round the object's +X.");
    RegisterField("innerAngle", innerAngle);
    RegisterFieldTooltip("innerAngle", "Spot: full strength inside this angle.");
    RegisterField("height", height);
    RegisterFieldTooltip("height", "Normal-mapped sprites: how far in front of them the light sits.");
    RegisterField("castsShadows", castsShadows);
    RegisterFieldTooltip("castsShadows", "Point and Spot: ShadowCaster2D outlines block it.");
    RegisterField("shadowStrength", shadowStrength);
    RegisterFieldTooltip("shadowStrength", "1: a shadow has none of this light; 0.5: half.");
}

Light2D::Type Light2D::GetType() const
{
    return static_cast<Type>(std::clamp(lightType, 0, 2));
}

bool Light2D::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed = false;
    int selected = static_cast<int>(GetType());
    if (ui.Combo("Type", &selected, Types, 3)) { lightType = selected; changed = true; }
    changed = ui.ColorEdit3("Color", &color.x) || changed;
    changed = ui.DragFloat("Intensity", &intensity, 0.01f, 0.f, 100.f) || changed;
    if (GetType() != Type::Global)
    {
        changed = ui.DragFloat("Radius", &radius, 0.05f, 0.f, 10000.f) || changed;
        changed = ui.DragFloat("Inner Radius", &innerRadius, 0.05f, 0.f, 10000.f) || changed;
        changed = ui.DragFloat("Falloff", &falloff, 0.05f, 0.1f, 16.f) || changed;
        if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("falloff"));
        if (GetType() == Type::Spot)
        {
            changed = ui.DragFloat("Angle", &angle, 0.5f, 0.f, 360.f) || changed;
            changed = ui.DragFloat("Inner Angle", &innerAngle, 0.5f, 0.f, 360.f) || changed;
        }
        changed = ui.DragFloat("Height", &height, 0.01f, 0.01f, 100.f) || changed;
        if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("height"));
        changed = ui.Checkbox("Casts Shadows", &castsShadows) || changed;
        if (castsShadows)
            changed = ui.DragFloat("Shadow Strength", &shadowStrength, 0.01f, 0.f, 1.f) || changed;
    }
    if (changed) MarkConfigurationDirty();
    return changed;
}

std::string Light2D::Describe() const
{
    char text[256];
    const char* name = Owner ? Owner->name.c_str() : "?";
    if (GetType() == Type::Global)
        std::snprintf(text, sizeof(text), "%s: Global %g,%g,%g x %g", name, color.x, color.y, color.z, intensity);
    else
        std::snprintf(text, sizeof(text), "%s: %s %g,%g,%g x %g, radius %g (inner %g)%s%s", name, Types[static_cast<int>(GetType())],
            color.x, color.y, color.z, intensity, radius, innerRadius,
            GetType() == Type::Spot ? ", cone" : "", castsShadows ? ", casts shadows" : "");
    return text;
}
}
