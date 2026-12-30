#pragma once

#include "Core/UI/Kit/Types.h"
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Engine::UiKit
{
enum class FontFace : uint8_t { Regular, Semibold, Mono, Icons, Count };

struct Glyph
{
    float offsetX = 0.f, offsetY = 0.f;     // from the pen (whole pixel) and the baseline
    float advance = 0.f;
    uint16_t atlasX = 0, atlasY = 0, width = 0, height = 0;
};

// Reads one code point and moves `offset` past it; invalid bytes give U+FFFD.
uint32_t DecodeUtf8(std::string_view text, size_t& offset);
void AppendUtf8(std::string& text, uint32_t codepoint);

// Rasterizes glyphs when they are first drawn, so every character of the fonts is available without a list of
// ranges. The image is one byte per texel and only grows; a change raises Version and the renderer uploads it.
class FontAtlas
{
public:
    FontAtlas();
    ~FontAtlas();
    FontAtlas(const FontAtlas&) = delete;
    FontAtlas& operator=(const FontAtlas&) = delete;

    bool Load(FontFace face, const std::string& path);
    // Searched in the order they were added, for characters a face lacks.
    bool AddFallback(const std::string& path);
    // Segoe UI, Cascadia Mono or Consolas, the Windows icon font, and Japanese, Korean, Chinese and symbol fallbacks.
    bool LoadSystemFonts();
    bool HasFace(FontFace face) const;

    bool Contains(FontFace face, uint32_t codepoint) const;
    // `fraction`: the pen's position inside its pixel, 0..1.
    const Glyph& GetGlyph(FontFace face, float size, uint32_t codepoint, float fraction = 0.f);
    float Kerning(FontFace face, float size, uint32_t left, uint32_t right);
    float Ascent(FontFace face, float size) const;
    float LineHeight(FontFace face, float size) const;
    float Measure(FontFace face, float size, std::string_view text);
    // The byte offset of the character boundary nearest to `x` pixels from the start.
    size_t OffsetAt(FontFace face, float size, std::string_view text, float x);

    // Between frames: starts over when the image is nearly full.
    void BeginFrame();
    const std::vector<uint8_t>& Pixels() const { return m_pixels; }
    uint32_t Width() const { return m_width; }
    uint32_t Height() const { return m_height; }
    uint32_t Version() const { return m_version; }

private:
    struct Font;
    const Font* FindFont(FontFace face, uint32_t codepoint, int& glyphIndex) const;
    static std::unique_ptr<Font> Open(const std::string& path);
    bool Place(uint32_t width, uint32_t height, uint32_t& x, uint32_t& y);

    std::unique_ptr<Font> m_faces[static_cast<size_t>(FontFace::Count)];
    std::vector<std::unique_ptr<Font>> m_fallbacks;
    std::unordered_map<uint64_t, Glyph> m_glyphs;
    std::unordered_map<uint64_t, float> m_kerning;
    std::vector<uint8_t> m_pixels;
    uint32_t m_width = 0, m_height = 0, m_version = 0;
    uint32_t m_shelfX = 0, m_shelfY = 0, m_shelfHeight = 0;
    bool m_full = false;
};
}
