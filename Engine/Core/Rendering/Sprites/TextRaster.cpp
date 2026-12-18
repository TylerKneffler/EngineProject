#include "Core/Rendering/Sprites/TextRaster.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Diagnostics/EngineLog.h"
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include <imstb_truetype.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace Engine::Rendering
{
namespace
{
struct FontFile
{
    std::vector<unsigned char> bytes;
    stbtt_fontinfo info{};
    bool valid = false;
};

struct CachedText
{
    std::weak_ptr<Engine::Components::Texture> texture;
    TextRasterResult result;
};

std::mutex g_mutex;
// Never destroyed: a component may ask at exit.
auto& g_fonts = *new std::unordered_map<std::string, std::unique_ptr<FontFile>>;
auto& g_texts = *new std::unordered_map<std::string, CachedText>;

FontFile* LoadFont(const std::string& path)
{
    auto found = g_fonts.find(path);
    if (found != g_fonts.end()) return found->second->valid ? found->second.get() : nullptr;
    auto font = std::make_unique<FontFile>();
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (input)
    {
        const std::streamsize size = input.tellg();
        input.seekg(0);
        font->bytes.resize(static_cast<size_t>(std::max<std::streamsize>(size, 0)));
        if (size > 0) input.read(reinterpret_cast<char*>(font->bytes.data()), size);
        const int offset = font->bytes.empty() ? -1 : stbtt_GetFontOffsetForIndex(font->bytes.data(), 0);
        font->valid = offset >= 0 && stbtt_InitFont(&font->info, font->bytes.data(), offset) != 0;
    }
    FontFile* result = font->valid ? font.get() : nullptr;
    g_fonts.emplace(path, std::move(font));
    return result;
}

std::vector<int> DecodeUtf8(const std::string& text)
{
    std::vector<int> codes;
    for (size_t index = 0; index < text.size();)
    {
        const unsigned char lead = static_cast<unsigned char>(text[index]);
        int code = lead, extra = 0;
        if (lead >= 0xF0) { code = lead & 0x07; extra = 3; }
        else if (lead >= 0xE0) { code = lead & 0x0F; extra = 2; }
        else if (lead >= 0xC0) { code = lead & 0x1F; extra = 1; }
        ++index;
        for (; extra > 0 && index < text.size(); --extra, ++index)
            code = (code << 6) | (static_cast<unsigned char>(text[index]) & 0x3F);
        if (code == '\r') continue;
        codes.push_back(code == '\t' ? ' ' : code);
    }
    return codes;
}

struct Line { std::vector<int> codes; float width = 0.f; };

// A run's width with whole-pixel advances, as it is drawn.
float Measure(const FontFile& font, float scale, const std::vector<int>& codes, size_t first, size_t last)
{
    float width = 0.f;
    for (size_t index = first; index < last; ++index)
    {
        int advance = 0, bearing = 0;
        stbtt_GetCodepointHMetrics(&font.info, codes[index], &advance, &bearing);
        width += std::round(advance * scale);
        if (index + 1 < last)
            width += std::round(stbtt_GetCodepointKernAdvance(&font.info, codes[index], codes[index + 1]) * scale);
    }
    return width;
}

std::vector<Line> BreakLines(const FontFile& font, float scale, const std::vector<int>& codes, float wrapPixels)
{
    std::vector<Line> lines;
    size_t start = 0;
    const auto addLine = [&](size_t first, size_t last)
    {
        while (last > first && codes[last - 1] == ' ') --last;
        Line line;
        line.codes.assign(codes.begin() + static_cast<std::ptrdiff_t>(first), codes.begin() + static_cast<std::ptrdiff_t>(last));
        line.width = Measure(font, scale, line.codes, 0, line.codes.size());
        lines.push_back(std::move(line));
    };
    while (start <= codes.size())
    {
        size_t end = start;
        while (end < codes.size() && codes[end] != '\n') ++end;
        // One paragraph: start..end.
        size_t lineStart = start;
        while (wrapPixels > 0.f && lineStart < end)
        {
            // The longest run of whole words that fits; a single word too long stands alone.
            size_t fit = lineStart, cursor = lineStart;
            while (cursor < end)
            {
                size_t wordEnd = cursor;
                while (wordEnd < end && codes[wordEnd] == ' ') ++wordEnd;
                while (wordEnd < end && codes[wordEnd] != ' ') ++wordEnd;
                if (Measure(font, scale, codes, lineStart, wordEnd) > wrapPixels && fit > lineStart) break;
                fit = wordEnd;
                cursor = wordEnd;
            }
            if (fit >= end) break;
            addLine(lineStart, fit);
            lineStart = fit;
            while (lineStart < end && codes[lineStart] == ' ') ++lineStart;
        }
        addLine(lineStart, end);
        if (end >= codes.size()) break;
        start = end + 1;
    }
    return lines;
}
}

std::string ResolveTextFont(const std::string& font)
{
    std::error_code error;
    if (!font.empty())
    {
        const std::string resolved = Engine::Components::Mesh::ResolveFilePath(font);
        if (std::filesystem::is_regular_file(resolved, error)) return resolved;
        Engine::Core::EngineLogOnce(Engine::Core::EngineLogLevel::Warning, "text-font:" + font,
            "[Text] the font could not be found, the system font is used: " + font);
    }
#ifdef _WIN32
    for (const char* fallback : { "C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/arial.ttf" })
        if (std::filesystem::is_regular_file(fallback, error)) return fallback;
#endif
    return {};
}

TextRasterResult RasterizeText(const TextRasterRequest& request)
{
    const int pixelHeight = std::clamp(request.pixelHeight, 4, 512);
    const float lineSpacing = std::clamp(request.lineSpacing, 0.25f, 8.f);
    const int alignment = std::clamp(request.alignment, 0, 2);
    const float strength = std::clamp(request.strength, 0.25f, 4.f);
    const int wrap = request.wrapPixels > 0.f ? std::max(1, static_cast<int>(std::lround(request.wrapPixels))) : 0;
    const std::string fontPath = ResolveTextFont(request.font);
    if (fontPath.empty() || request.text.empty()) return {};
    const std::string key = fontPath + '\x1f' + std::to_string(pixelHeight) + '\x1f' + std::to_string(wrap) + '\x1f' +
        std::to_string(request.maxLines) + '\x1f' + std::to_string(static_cast<int>(std::lround(lineSpacing * 1000.f))) +
        '\x1f' + std::to_string(alignment) + '\x1f' + std::to_string(static_cast<int>(std::lround(strength * 100.f))) + '\x1f' + request.text;

    std::lock_guard lock(g_mutex);
    if (const auto cached = g_texts.find(key); cached != g_texts.end())
    {
        if (auto texture = cached->second.texture.lock())
        {
            TextRasterResult result = cached->second.result;
            result.texture = std::move(texture);
            return result;
        }
        g_texts.erase(cached);
    }
    // Forget texts nobody shows any more, now and then.
    if (g_texts.size() > 4096)
        for (auto entry = g_texts.begin(); entry != g_texts.end();)
            entry = entry->second.texture.expired() ? g_texts.erase(entry) : std::next(entry);

    FontFile* font = LoadFont(fontPath);
    if (!font)
    {
        Engine::Core::EngineLogOnce(Engine::Core::EngineLogLevel::Warning, "text-font-read:" + fontPath,
            "[Text] the font could not be read: " + fontPath);
        return {};
    }
    const float scale = stbtt_ScaleForPixelHeight(&font->info, static_cast<float>(pixelHeight));
    int ascent = 0, descent = 0, lineGap = 0;
    stbtt_GetFontVMetrics(&font->info, &ascent, &descent, &lineGap);
    const int baseline = static_cast<int>(std::ceil(ascent * scale));
    const int glyphRows = baseline + static_cast<int>(std::ceil(-descent * scale));
    const int linePixels = std::max(1, static_cast<int>(std::lround((ascent - descent + lineGap) * scale * lineSpacing)));

    std::vector<Line> lines = BreakLines(*font, scale, DecodeUtf8(request.text), static_cast<float>(wrap));
    TextRasterResult result;
    if (request.maxLines > 0 && static_cast<int>(lines.size()) > request.maxLines)
    {
        lines.resize(static_cast<size_t>(request.maxLines));
        result.truncated = true;
        // The last line ends in "...", shortened until that fits.
        Line& last = lines.back();
        const std::vector<int> dots{ '.', '.', '.' };
        const float limit = wrap > 0 ? static_cast<float>(wrap) : 1.e9f;
        for (;;)
        {
            std::vector<int> withDots = last.codes;
            withDots.insert(withDots.end(), dots.begin(), dots.end());
            const float width = Measure(*font, scale, withDots, 0, withDots.size());
            if (width <= limit || last.codes.empty()) { last.codes = std::move(withDots); last.width = width; break; }
            last.codes.pop_back();
            while (!last.codes.empty() && last.codes.back() == ' ') last.codes.pop_back();
        }
    }
    float widest = 0.f;
    for (const Line& line : lines) widest = std::max(widest, line.width);
    const int padding = result.padding;
    // A slanted or wide glyph may reach past its advance: two more pixels at each side.
    const int width = static_cast<int>(std::ceil(widest)) + 2 * padding + 4;
    const int height = (static_cast<int>(lines.size()) - 1) * linePixels + glyphRows + 2 * padding;
    if (widest <= 0.f || width > 8192 || height > 8192) return {};

    std::vector<uint8_t> coverage(static_cast<size_t>(width) * static_cast<size_t>(height), 0);
    std::vector<unsigned char> glyph;
    for (size_t lineIndex = 0; lineIndex < lines.size(); ++lineIndex)
    {
        const Line& line = lines[lineIndex];
        float pen = static_cast<float>(padding + 2);
        if (alignment == 1) pen += std::floor((widest - line.width) * 0.5f);
        else if (alignment == 2) pen += widest - line.width;
        const int top = padding + static_cast<int>(lineIndex) * linePixels + baseline;
        for (size_t index = 0; index < line.codes.size(); ++index)
        {
            const int code = line.codes[index];
            int advance = 0, bearing = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            stbtt_GetCodepointHMetrics(&font->info, code, &advance, &bearing);
            stbtt_GetCodepointBitmapBox(&font->info, code, scale, scale, &x0, &y0, &x1, &y1);
            const int glyphWidth = x1 - x0, glyphHeight = y1 - y0;
            if (glyphWidth > 0 && glyphHeight > 0)
            {
                glyph.assign(static_cast<size_t>(glyphWidth) * static_cast<size_t>(glyphHeight), 0);
                stbtt_MakeCodepointBitmap(&font->info, glyph.data(), glyphWidth, glyphHeight, glyphWidth, scale, scale, code);
                const int left = static_cast<int>(pen) + x0, upper = top + y0;
                for (int y = 0; y < glyphHeight; ++y)
                {
                    const int row = upper + y;
                    if (row < 0 || row >= height) continue;
                    for (int x = 0; x < glyphWidth; ++x)
                    {
                        const int column = left + x;
                        if (column < 0 || column >= width) continue;
                        uint8_t& target = coverage[static_cast<size_t>(row) * static_cast<size_t>(width) + static_cast<size_t>(column)];
                        target = std::max(target, glyph[static_cast<size_t>(y) * static_cast<size_t>(glyphWidth) + static_cast<size_t>(x)]);
                    }
                }
            }
            pen += std::round(advance * scale);
            if (index + 1 < line.codes.size())
                pen += std::round(stbtt_GetCodepointKernAdvance(&font->info, code, line.codes[index + 1]) * scale);
        }
    }

    if (std::abs(strength - 1.f) > 0.005f)
    {
        uint8_t curve[256];
        for (int value = 0; value < 256; ++value)
            curve[value] = static_cast<uint8_t>(std::lround(std::pow(static_cast<float>(value) / 255.f, 1.f / strength) * 255.f));
        for (uint8_t& value : coverage) value = curve[value];
    }

    // White with the coverage as alpha, then each smaller level as the mean of four pixels.
    uint32_t levels = 1;
    for (int w = width, h = height; w > 1 || h > 1; w = std::max(1, w / 2), h = std::max(1, h / 2)) ++levels;
    std::vector<uint8_t> pixels;
    pixels.reserve(static_cast<size_t>(width) * static_cast<size_t>(height) * 4 * 4 / 3 + 16);
    std::vector<uint8_t> level = std::move(coverage);
    for (int w = width, h = height;;)
    {
        for (uint8_t alpha : level) { pixels.push_back(255); pixels.push_back(255); pixels.push_back(255); pixels.push_back(alpha); }
        if (w == 1 && h == 1) break;
        const int nextW = std::max(1, w / 2), nextH = std::max(1, h / 2);
        std::vector<uint8_t> next(static_cast<size_t>(nextW) * static_cast<size_t>(nextH));
        for (int y = 0; y < nextH; ++y)
            for (int x = 0; x < nextW; ++x)
            {
                const int x0 = std::min(x * 2, w - 1), x1 = std::min(x * 2 + 1, w - 1);
                const int y0 = std::min(y * 2, h - 1), y1 = std::min(y * 2 + 1, h - 1);
                const auto at = [&](int px, int py) { return static_cast<int>(level[static_cast<size_t>(py) * static_cast<size_t>(w) + static_cast<size_t>(px)]); };
                next[static_cast<size_t>(y) * static_cast<size_t>(nextW) + static_cast<size_t>(x)] =
                    static_cast<uint8_t>((at(x0, y0) + at(x1, y0) + at(x0, y1) + at(x1, y1) + 2) / 4);
            }
        level = std::move(next);
        w = nextW;
        h = nextH;
    }

    result.width = width;
    result.height = height;
    result.linePixels = static_cast<float>(linePixels);
    result.lines = static_cast<int>(lines.size());
    result.texture = Engine::Components::Texture::CreateFromPixels("Text:" + key, static_cast<uint32_t>(width),
        static_cast<uint32_t>(height), levels, Engine::Graphics::GraphicsTextureFormat::Rgba8, std::move(pixels), true);
    if (!result.texture) return {};
    CachedText cached;
    cached.texture = result.texture;
    cached.result = result;
    cached.result.texture.reset();
    g_texts[key] = std::move(cached);
    return result;
}
}
