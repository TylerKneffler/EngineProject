#include "Core/UI/Kit/FontAtlas.h"

// The public domain rasterizer the game's text uses too (UIRenderer.cpp).
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4505)
#endif
#include <stb_truetype.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <cstring>
#include <fstream>
#include <initializer_list>

namespace Engine::UiKit
{
namespace
{
constexpr uint32_t AtlasWidth = 2048;
constexpr uint32_t FirstAtlasHeight = 512;
constexpr uint32_t MaxAtlasHeight = 4096;
constexpr int Phases = 4;

int PixelSize(float size) { return std::clamp(static_cast<int>(std::lround(size)), 6, 160); }
}

uint32_t DecodeUtf8(std::string_view text, size_t& offset)
{
    const auto byte = [&](size_t index) { return static_cast<uint8_t>(text[index]); };
    const uint8_t lead = byte(offset++);
    if (lead < 0x80) return lead;
    const int extra = lead >= 0xF0 && lead < 0xF8 ? 3 : lead >= 0xE0 && lead < 0xF0 ? 2 : lead >= 0xC2 && lead < 0xE0 ? 1 : 0;
    if (!extra || offset + extra > text.size()) return 0xFFFD;
    uint32_t codepoint = lead & (0x3Fu >> extra);
    for (int i = 0; i < extra; ++i)
    {
        if ((byte(offset + i) & 0xC0) != 0x80) return 0xFFFD;
        codepoint = codepoint << 6 | (byte(offset + i) & 0x3Fu);
    }
    offset += extra;
    return codepoint;
}

void AppendUtf8(std::string& text, uint32_t codepoint)
{
    if (codepoint < 0x80) text += static_cast<char>(codepoint);
    else if (codepoint < 0x800)
    {
        text += static_cast<char>(0xC0 | codepoint >> 6);
        text += static_cast<char>(0x80 | (codepoint & 0x3F));
    }
    else if (codepoint < 0x10000)
    {
        text += static_cast<char>(0xE0 | codepoint >> 12);
        text += static_cast<char>(0x80 | (codepoint >> 6 & 0x3F));
        text += static_cast<char>(0x80 | (codepoint & 0x3F));
    }
    else
    {
        text += static_cast<char>(0xF0 | codepoint >> 18);
        text += static_cast<char>(0x80 | (codepoint >> 12 & 0x3F));
        text += static_cast<char>(0x80 | (codepoint >> 6 & 0x3F));
        text += static_cast<char>(0x80 | (codepoint & 0x3F));
    }
}

struct FontAtlas::Font
{
    std::vector<uint8_t> data;
    stbtt_fontinfo info{};
    int ascent = 0, descent = 0, lineGap = 0, xHeight = 0;

    float Scale(int size) const { return stbtt_ScaleForMappingEmToPixels(&info, static_cast<float>(size)); }
    // Stretched by a few percent so that small letters end on a pixel edge: sharp tops without hinting.
    float ScaleY(int size) const
    {
        const float scale = Scale(size), height = xHeight * scale;
        return height >= 4.f && size <= 32 ? scale * std::round(height) / height : scale;
    }
};

FontAtlas::FontAtlas()
    : m_pixels(static_cast<size_t>(AtlasWidth) * FirstAtlasHeight), m_width(AtlasWidth), m_height(FirstAtlasHeight), m_version(1)
{
}

FontAtlas::~FontAtlas() = default;

std::unique_ptr<FontAtlas::Font> FontAtlas::Open(const std::string& path)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) return nullptr;
    const std::streamsize size = file.tellg();
    if (size <= 0) return nullptr;
    auto font = std::make_unique<Font>();
    font->data.resize(static_cast<size_t>(size));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(font->data.data()), size)) return nullptr;
    const int offset = stbtt_GetFontOffsetForIndex(font->data.data(), 0);
    if (offset < 0 || !stbtt_InitFont(&font->info, font->data.data(), offset)) return nullptr;
    stbtt_GetFontVMetrics(&font->info, &font->ascent, &font->descent, &font->lineGap);
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    if (stbtt_GetCodepointBox(&font->info, 'x', &x0, &y0, &x1, &y1)) font->xHeight = y1;
    return font;
}

bool FontAtlas::Load(FontFace face, const std::string& path)
{
    auto font = Open(path);
    if (!font) return false;
    m_faces[static_cast<size_t>(face)] = std::move(font);
    return true;
}

bool FontAtlas::AddFallback(const std::string& path)
{
    auto font = Open(path);
    if (!font) return false;
    m_fallbacks.push_back(std::move(font));
    return true;
}

bool FontAtlas::LoadSystemFonts()
{
    const auto first = [this](FontFace face, std::initializer_list<const char*> names)
    {
        for (const char* name : names)
            if (Load(face, std::string("C:/Windows/Fonts/") + name)) return true;
        return false;
    };
    const bool text = first(FontFace::Regular, { "segoeui.ttf", "arial.ttf" });
    first(FontFace::Semibold, { "seguisb.ttf", "segoeuib.ttf", "arialbd.ttf" });
    first(FontFace::Mono, { "CascadiaMono.ttf", "consola.ttf" });
    first(FontFace::Icons, { "SegoeIcons.ttf", "segmdl2.ttf" });
    // Imported names (bones, morphs) are often Japanese. A fallback's file stays in memory, so one per script.
    for (const auto& names : { std::initializer_list<const char*>{ "YuGothR.ttc", "msgothic.ttc" },
        std::initializer_list<const char*>{ "seguisym.ttf" }, std::initializer_list<const char*>{ "malgun.ttf" },
        std::initializer_list<const char*>{ "msyh.ttc" } })
        for (const char* name : names)
            if (AddFallback(std::string("C:/Windows/Fonts/") + name)) break;
    return text;
}

bool FontAtlas::HasFace(FontFace face) const { return m_faces[static_cast<size_t>(face)] != nullptr; }

const FontAtlas::Font* FontAtlas::FindFont(FontFace face, uint32_t codepoint, int& glyphIndex) const
{
    const Font* own = m_faces[static_cast<size_t>(face)].get();
    const Font* regular = m_faces[static_cast<size_t>(FontFace::Regular)].get();
    const Font* icons = m_faces[static_cast<size_t>(FontFace::Icons)].get();
    const bool isIcon = codepoint >= 0xE700 && codepoint <= 0xF8FF;     // the private range of the Windows icon fonts
    for (const Font* font : { isIcon ? icons : own, own, regular })
        if (font && (glyphIndex = stbtt_FindGlyphIndex(&font->info, static_cast<int>(codepoint))) != 0) return font;
    for (const auto& font : m_fallbacks)
        if ((glyphIndex = stbtt_FindGlyphIndex(&font->info, static_cast<int>(codepoint))) != 0) return font.get();
    glyphIndex = 0;
    return own ? own : regular;
}

bool FontAtlas::Place(uint32_t width, uint32_t height, uint32_t& x, uint32_t& y)
{
    // Shelves, a texel apart from each other.
    if (m_shelfX + width + 1 > m_width)
    {
        m_shelfY += m_shelfHeight + 1;
        m_shelfX = m_shelfHeight = 0;
    }
    while (m_shelfY + height + 1 > m_height)
    {
        if (m_height >= MaxAtlasHeight) { m_full = true; return false; }
        m_height *= 2;
        m_pixels.resize(static_cast<size_t>(m_width) * m_height);
    }
    x = m_shelfX;
    y = m_shelfY;
    m_shelfX += width + 1;
    m_shelfHeight = std::max(m_shelfHeight, height);
    return true;
}

bool FontAtlas::Contains(FontFace face, uint32_t codepoint) const
{
    int glyph = 0;
    FindFont(face, codepoint, glyph);
    return glyph != 0;
}

const Glyph& FontAtlas::GetGlyph(FontFace face, float size, uint32_t codepoint, float fraction)
{
    const int pixels = PixelSize(size);
    const int phase = face == FontFace::Icons ? 0 : std::clamp(static_cast<int>(fraction * Phases), 0, Phases - 1);
    const uint64_t key = static_cast<uint64_t>(codepoint) | static_cast<uint64_t>(pixels) << 24 |
        static_cast<uint64_t>(phase) << 34 | static_cast<uint64_t>(face) << 38;
    if (const auto found = m_glyphs.find(key); found != m_glyphs.end()) return found->second;

    Glyph glyph;
    int index = 0;
    if (const Font* font = FindFont(face, codepoint, index))
    {
        const float scaleX = font->Scale(pixels), scaleY = font->ScaleY(pixels);
        const float shift = static_cast<float>(phase) / Phases;
        int advance = 0, bearing = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        stbtt_GetGlyphHMetrics(&font->info, index, &advance, &bearing);
        glyph.advance = advance * scaleX;
        stbtt_GetGlyphBitmapBoxSubpixel(&font->info, index, scaleX, scaleY, shift, 0.f, &x0, &y0, &x1, &y1);
        uint32_t x = 0, y = 0;
        const uint32_t width = static_cast<uint32_t>(std::max(x1 - x0, 0)), height = static_cast<uint32_t>(std::max(y1 - y0, 0));
        if (width && height && Place(width, height, x, y))
        {
            stbtt_MakeGlyphBitmapSubpixel(&font->info, m_pixels.data() + static_cast<size_t>(y) * m_width + x,
                static_cast<int>(width), static_cast<int>(height), static_cast<int>(m_width), scaleX, scaleY, shift, 0.f, index);
            glyph.offsetX = static_cast<float>(x0);
            glyph.offsetY = static_cast<float>(y0);
            // Icons fill their em from the baseline up; lowered, their middle is that of the letters beside them.
            if (font == m_faces[static_cast<size_t>(FontFace::Icons)].get()) glyph.offsetY += std::round(static_cast<float>(pixels) * .12f);
            glyph.atlasX = static_cast<uint16_t>(x);
            glyph.atlasY = static_cast<uint16_t>(y);
            glyph.width = static_cast<uint16_t>(width);
            glyph.height = static_cast<uint16_t>(height);
            ++m_version;
        }
    }
    return m_glyphs.emplace(key, glyph).first->second;
}

float FontAtlas::Kerning(FontFace face, float size, uint32_t left, uint32_t right)
{
    if (!left || face == FontFace::Mono || face == FontFace::Icons || left > 0x24F || right > 0x24F) return 0.f;
    const Font* font = m_faces[static_cast<size_t>(face)].get();
    if (!font) return 0.f;
    const uint64_t key = static_cast<uint64_t>(left) | static_cast<uint64_t>(right) << 24 | static_cast<uint64_t>(face) << 48;
    auto found = m_kerning.find(key);
    if (found == m_kerning.end())
        found = m_kerning.emplace(key, static_cast<float>(stbtt_GetCodepointKernAdvance(
            &font->info, static_cast<int>(left), static_cast<int>(right)))).first;
    return found->second != 0.f ? found->second * font->Scale(PixelSize(size)) : 0.f;
}

float FontAtlas::Ascent(FontFace face, float size) const
{
    const Font* font = m_faces[static_cast<size_t>(face)].get();
    if (!font) font = m_faces[0].get();
    return font ? std::round(font->ascent * font->Scale(PixelSize(size))) : std::round(size);
}

float FontAtlas::LineHeight(FontFace face, float size) const
{
    const Font* font = m_faces[static_cast<size_t>(face)].get();
    if (!font) font = m_faces[0].get();
    return font ? std::ceil((font->ascent - font->descent) * font->Scale(PixelSize(size))) : std::ceil(size * 1.3f);
}

float FontAtlas::Measure(FontFace face, float size, std::string_view text)
{
    float width = 0.f;
    uint32_t previous = 0;
    size_t offset = 0;
    while (offset < text.size())
    {
        const uint32_t codepoint = DecodeUtf8(text, offset);
        width += Kerning(face, size, previous, codepoint) + GetGlyph(face, size, codepoint).advance;
        previous = codepoint;
    }
    return width;
}

size_t FontAtlas::OffsetAt(FontFace face, float size, std::string_view text, float x)
{
    float pen = 0.f;
    uint32_t previous = 0;
    size_t offset = 0;
    while (offset < text.size())
    {
        const size_t start = offset;
        const uint32_t codepoint = DecodeUtf8(text, offset);
        const float advance = Kerning(face, size, previous, codepoint) + GetGlyph(face, size, codepoint).advance;
        if (x < pen + advance * .5f) return start;
        pen += advance;
        previous = codepoint;
    }
    return text.size();
}

void FontAtlas::BeginFrame()
{
    if (!m_full) return;
    m_full = false;
    m_glyphs.clear();
    std::fill(m_pixels.begin(), m_pixels.end(), uint8_t{ 0 });
    m_shelfX = m_shelfY = m_shelfHeight = 0;
    ++m_version;
}
}
