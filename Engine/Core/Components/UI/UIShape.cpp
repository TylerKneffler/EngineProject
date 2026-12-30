#include "Core/Components/UI/UIShape.h"

namespace Engine::Components
{
UIShape::UIShape()
{
    SetTypeName(COMPONENT_TYPE_NAME(UIShape));
    singlecomponent = true;
    RegisterField("cornerRadius", cornerRadius);
    RegisterFieldTooltip("cornerRadius", "Canvas units; at most half the shorter side, so a large value makes a pill or a circle. "
        "Rounds the UIImage, UIButton, UISlider or UILineGraph on this object.");
    RegisterField("corners", corners);
    RegisterFieldTooltip("corners", "All, Top, Bottom, Left or Right: which corners are round.");
    RegisterField("bottomTint", bottomTint);
    RegisterFieldTooltip("bottomTint", "The colour is multiplied by this towards the lower edge (white: no gradient).");
    RegisterField("borderWidth", borderWidth);
    RegisterField("borderColor", borderColor);
    RegisterField("borderAlpha", borderAlpha);
    RegisterField("shadowSize", shadowSize);
    RegisterFieldTooltip("shadowSize", "How far the shadow fades, in canvas units; 0 draws none.");
    RegisterField("shadowOffset", shadowOffset);
    RegisterField("shadowColor", shadowColor);
    RegisterField("shadowAlpha", shadowAlpha);
}

uint32_t UIShape::CornerBits() const
{
    if (corners == "Top") return 1u | 2u;
    if (corners == "Bottom") return 4u | 8u;
    if (corners == "Left") return 1u | 8u;
    if (corners == "Right") return 2u | 4u;
    return 15u;
}
}
