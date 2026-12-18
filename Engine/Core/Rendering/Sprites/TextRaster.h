#pragma once
#include <memory>
#include <string>

namespace Engine::Components { class Texture; }

namespace Engine::Rendering
{
// Text drawn once into an image: white letters, their coverage in the alpha channel, with a
// one-pixel empty edge and a full mip chain. SpriteText shows it with a Sprite, so text in a scene
// sorts, tints and filters as any sprite. Images are shared: the same request gives the same
// texture for as long as something holds it.
struct TextRasterRequest
{
    std::string text;            // UTF-8; '\n' starts a line
    std::string font;            // a .ttf or .otf (project, then engine assets); empty: the system font
    int pixelHeight = 32;        // the font's height in image pixels
    float wrapPixels = 0.f;      // lines break at word ends past this width; 0: only at '\n'
    int maxLines = 0;            // lines past this are dropped and the last ends in "..."; 0: no limit
    float lineSpacing = 1.f;     // of the font's own line height
    int alignment = 0;           // lines in the image: 0 left, 1 centre, 2 right
    // Above 1 fills partly covered edge pixels further, so thin strokes of dark text on a light ground keep
    // their weight (blending in linear light thins them); 1 draws the plain coverage.
    float strength = 1.f;
};

struct TextRasterResult
{
    std::shared_ptr<Engine::Components::Texture> texture;   // null: no font, or nothing to draw
    int width = 0, height = 0;   // the image, in pixels
    float linePixels = 0.f;      // one line's height in image pixels (with lineSpacing)
    int lines = 0;
    bool truncated = false;      // maxLines cut the text
    int padding = 1;             // the empty edge round the text
};

TextRasterResult RasterizeText(const TextRasterRequest& request);

// The file a font name resolves to (the request's font, else Segoe UI or Arial); empty when none.
std::string ResolveTextFont(const std::string& font);
}
