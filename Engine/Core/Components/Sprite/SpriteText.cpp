#include "Core/Components/Sprite/SpriteText.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Diagnostics/EngineLog.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Rendering/Sprites/TextRaster.h"
#include "Core/Scene/Object.h"
#include <algorithm>

namespace Engine::Components
{
namespace
{
int Choice(const std::string& value, const char* first, const char* second, const char* third)
{
    return value == first ? 0 : value == second ? 1 : value == third ? 2 : 1;
}
}

SpriteText::SpriteText()
{
    SetTypeName(COMPONENT_TYPE_NAME(SpriteText));
    singlecomponent = true;
    RegisterField("text", text);
    RegisterField("font", font);
    RegisterFieldTooltip("font", "A .ttf or .otf file. Empty: the system font.");
    RegisterField("fontSize", fontSize);
    RegisterFieldTooltip("fontSize", "The letters' height in image pixels. A pixel font is sharp at its own size with the Sprite's Filter set to Nearest.");
    RegisterField("lineHeight", lineHeight);
    RegisterFieldTooltip("lineHeight", "The height of the letters in world units.");
    RegisterField("wrapWidth", wrapWidth);
    RegisterFieldTooltip("wrapWidth", "Lines break at word ends past this width, in world units. 0: only at line breaks in the text.");
    RegisterField("maxLines", maxLines);
    RegisterFieldTooltip("maxLines", "Lines past this are dropped and the last one ends in \"...\". 0: no limit.");
    RegisterField("lineSpacing", lineSpacing);
    RegisterField("strength", strength);
    RegisterFieldTooltip("strength", "Above 1 thickens the letters' soft edges: for small dark text on a light ground, which otherwise looks thin. 1: as the font draws.");
    RegisterField("horizontalAlignment", horizontalAlignment);
    RegisterFieldTooltip("horizontalAlignment", "Left, Center or Right: where the text is from the object's position, and how its lines line up.");
    RegisterField("verticalAlignment", verticalAlignment);
    RegisterFieldTooltip("verticalAlignment", "Top, Center or Bottom: where the text is from the object's position.");
}

// A command or script that sets a field shows at once, outside Play too.
void SpriteText::Deserialize(const JsonValue& value)
{
    Component::Deserialize(value);
    if (m_hasBuilt) RefreshIfChanged();
}

void SpriteText::OnAfterDeserialize(Engine::Graphics::IGraphicsProvider*)
{
    Refresh();
}

bool SpriteText::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    const bool changed = Component::DrawProperties(ui);
    if (changed) Refresh();
    return changed;
}

void SpriteText::SetText(const std::string& value)
{
    if (text == value) return;
    text = value;
    Refresh();
}

void SpriteText::RefreshIfChanged()
{
    Sprite* sprite = Owner ? Owner->GetComponent<Sprite>() : nullptr;
    if (sprite != m_sprite || !m_hasBuilt || fontSize != m_built.fontSize || maxLines != m_built.maxLines ||
        lineHeight != m_built.lineHeight || wrapWidth != m_built.wrapWidth || lineSpacing != m_built.lineSpacing ||
        strength != m_built.strength || text != m_built.text || font != m_built.font || horizontalAlignment != m_built.horizontal ||
        verticalAlignment != m_built.vertical)
        Refresh();
}

void SpriteText::Refresh()
{
    fontSize = std::clamp(fontSize, 4, 512);
    lineHeight = std::max(lineHeight, 0.001f);
    wrapWidth = std::max(wrapWidth, 0.f);
    maxLines = std::max(maxLines, 0);
    lineSpacing = std::max(lineSpacing, 0.25f);
    strength = std::clamp(strength, 0.25f, 4.f);
    Sprite* sprite = Owner ? Owner->GetComponent<Sprite>() : nullptr;
    m_built = { text, font, horizontalAlignment, verticalAlignment, fontSize, maxLines, lineHeight, wrapWidth, lineSpacing, strength };
    m_hasBuilt = true;
    if (m_sprite && m_sprite != sprite) m_sprite = nullptr;
    if (!sprite)
    {
        if (Owner)
            Engine::Core::EngineLogOnce(Engine::Core::EngineLogLevel::Warning, "sprite-text-no-sprite:" + Owner->name,
                "[SpriteText] " + Owner->name + ": needs a Sprite on the same object to draw its text");
        return;
    }
    m_sprite = sprite;
    // Image pixels per world unit: Font Size pixels are Line Height units.
    const float pixelsPerUnit = static_cast<float>(fontSize) / lineHeight;
    Engine::Rendering::TextRasterRequest request;
    request.text = text;
    request.font = font;
    request.pixelHeight = fontSize;
    request.wrapPixels = wrapWidth * pixelsPerUnit;
    request.maxLines = maxLines;
    request.lineSpacing = lineSpacing;
    request.strength = strength;
    request.alignment = Choice(horizontalAlignment, "Left", "Center", "Right");
    const Engine::Rendering::TextRasterResult result = Engine::Rendering::RasterizeText(request);
    m_texture = result.texture;
    m_lines = result.lines;
    m_truncated = result.truncated;
    m_size = result.texture ? glm::vec2(result.width, result.height) / pixelsPerUnit : glm::vec2(0.f);
    sprite->SetGeneratedTexture(m_texture);
    if (!m_texture) return;
    sprite->drawMode = "Simple";
    sprite->pixelsPerUnit = pixelsPerUnit;
    sprite->pivotX = 0.5f * static_cast<float>(request.alignment);
    sprite->pivotY = 1.f - 0.5f * static_cast<float>(Choice(verticalAlignment, "Top", "Center", "Bottom"));
    sprite->MarkConfigurationDirty();
}
}
