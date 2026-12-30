#pragma once
#include "Core/Component.h"
#include "Core/Components/PropertyMacros.h"
#include <glm/glm.hpp>
#include <memory>
#include <string>

namespace Engine::Components
{
class Texture;
class Sprite;

// Text in a scene, drawn by the Sprite on the same object: the letters are made into an image
// (Rendering::RasterizeText) which the sprite shows, so text sorts, tints, filters and batches as
// a sprite and is hidden by sprites in front of it. Colour, alpha, sorting layer, filter and blend
// are the Sprite's own (Tint, Alpha...). This component sets the sprite's Pixels Per Unit and
// pivot from Line Height and the alignments.
//
// A script that changes the fields below directly calls Refresh(), or uses SetText.
class SpriteText : public Engine::Core::Component
{
public:
    SpriteText();

    PROPERTY(Inspector, EditAnywhere, Category = "Text")
    std::string text = "Text";
    // A .ttf or .otf file; empty: the system font.
    PROPERTY(Inspector, EditAnywhere, Category = "Text")
    std::string font;
    // The letters' height in image pixels. A pixel font is sharp at its own size (and the Sprite's
    // Filter Nearest); other fonts want enough pixels for the largest size they are seen at.
    PROPERTY(Inspector, EditAnywhere, Category = "Text", ClampMin = "4", ClampMax = "512")
    int fontSize = 48;
    // The height of the letters (Font Size) in world units.
    PROPERTY(Inspector, EditAnywhere, Category = "Text", ClampMin = "0.001")
    float lineHeight = 0.5f;
    // Lines break at word ends past this width, in world units; 0: only at line breaks in the text.
    PROPERTY(Inspector, EditAnywhere, Category = "Text", ClampMin = "0")
    float wrapWidth = 0.f;
    // Lines past this are dropped and the last one ends in "..."; 0: no limit.
    PROPERTY(Inspector, EditAnywhere, Category = "Text", ClampMin = "0")
    int maxLines = 0;
    PROPERTY(Inspector, EditAnywhere, Category = "Text", ClampMin = "0.25")
    float lineSpacing = 1.f;
    // Where the text is from the object's position, and how its lines line up.
    PROPERTY(Inspector, EditAnywhere, Category = "Text", ClampMin = "0.25", ClampMax = "4")
    float strength = 1.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Text")
    std::string horizontalAlignment = "Center"; // Left, Center, Right
    PROPERTY(Inspector, EditAnywhere, Category = "Text")
    std::string verticalAlignment = "Center";   // Top, Center, Bottom

    bool RequiresUpdate() const override { return true; }
    void Update() override { RefreshIfChanged(); }
    void Start() override { Refresh(); }
    void Deserialize(const JsonValue& value) override;
    void OnAfterDeserialize(Engine::Graphics::IGraphicsProvider* graphicsProvider) override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;

    void SetText(const std::string& value);
    // Makes the image again from the fields and hands it to the Sprite.
    void Refresh();
    // The text as drawn: its size in world units, its number of lines, and whether Max Lines cut it.
    glm::vec2 GetSize() const { return m_size; }
    int GetLineCount() const { return m_lines; }
    bool IsTruncated() const { return m_truncated; }

private:
    void RefreshIfChanged();

    // The fields the sprite's image was made from.
    struct Built
    {
        std::string text, font, horizontal, vertical;
        int fontSize = 0, maxLines = 0;
        float lineHeight = 0.f, wrapWidth = 0.f, lineSpacing = 0.f, strength = 0.f;
    } m_built;
    bool m_hasBuilt = false;
    std::shared_ptr<Texture> m_texture;
    Sprite* m_sprite = nullptr;          // the sprite m_texture was given to
    glm::vec2 m_size{ 0.f };
    int m_lines = 0;
    bool m_truncated = false;
};
}
