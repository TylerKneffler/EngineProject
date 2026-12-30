#include "Core/Renderers/UIRenderer.h"
#include "Core/Rendering/SceneRenderer.h"
#include "Core/Graphics/GraphicsCommandPacket.h"

#include "Core/UI/UILayout.h"
#include "Core/Components/UI/Canvas.h"
#include "Core/Components/UI/UIButton.h"
#include "Core/Components/UI/UIDropdown.h"
#include "Core/Components/UI/UIImage.h"
#include "Core/Components/UI/UILineGraph.h"
#include "Core/Components/UI/UIList.h"
#include "Core/Components/UI/UIObject.h"
#include "Core/Components/UI/UIShape.h"
#include "Core/Components/UI/UIText.h"
#include "Core/Components/UI/UISlider.h"
#include "Core/Components/UI/UITabs.h"
#include "Core/Components/UI/UITextField.h"
#include "Core/Components/UI/UIScrollView.h"
#include "Core/Diagnostics/EngineLog.h"
#include "Core/UI/Kit/FontAtlas.h"
#include "Core/UI/UIInteraction.h"
#include "Core/UI/UITextFlow.h"
#include <unordered_map>
#include "Core/Components/Materials/Texture.h"
#include <limits>
#include "Core/Graphics/IGraphicsBuffer.h"
#include "Core/Graphics/IGraphicsContext.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Graphics/IGraphicsTexture.h"
#include "Core/Graphics/IPipelineState.h"
#include "Core/Graphics/IShader.h"
#include "Core/Scene/Scene.h"
#include "Core/Input/NativeInputSnapshot.h"
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include <stb_truetype.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>
#ifdef _WIN32
#include <Windows.h>
#endif

#ifndef ENGINE_SHADERS_PATH
#define ENGINE_SHADERS_PATH "Engine/Core/Shaders/"
#endif

#ifndef ENGINE_ASSETS_PATH
#define ENGINE_ASSETS_PATH "Engine/Core/Assets/"
#endif


namespace Engine::Renderers
{
namespace
{
constexpr int kFirstGlyph = 32;
constexpr int kLastGlyph = 126;
constexpr int kGlyphCount = kLastGlyph - kFirstGlyph + 1;
// Largest atlas side; each atlas starts at the smallest power of two its
// glyphs fit (a 2048 side per size cost 16 MB, and sizes now follow the
// window: the atlas is rasterized in output pixels).
constexpr int kMaxAtlasSize = 4096;
constexpr unsigned int kFontOversampling = 2;

struct Glyph
{
    float u0 = 0.f, v0 = 0.f, u1 = 0.f, v1 = 0.f;
    float xOffset = 0.f, yOffset = 0.f;
    float width = 0.f, height = 0.f;
    float advance = 0.f;
};

struct FontAtlas
{
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> texture;
    std::array<Glyph, kGlyphCount> glyphs{};
    std::array<float, kGlyphCount * kGlyphCount> kerning{};
    // Characters past ASCII that a text asked for (Impl::AddGlyphs), in the same texture. One no font has shows as '?'.
    std::unordered_map<uint32_t, Glyph> more;
    float ascent = 0.f;
    float lineHeight = 16.f;
    float pixelHeight = 16.f;

    float Kerning(int first, int second) const
    {
        if (first < kFirstGlyph || first > kLastGlyph ||
            second < kFirstGlyph || second > kLastGlyph)
            return 0.f;
        return kerning[(first - kFirstGlyph) * kGlyphCount +
            (second - kFirstGlyph)];
    }
    // The character drawn for `codepoint`, and its glyph.
    const Glyph& Find(uint32_t& codepoint) const
    {
        if (codepoint > kLastGlyph)
            if (const auto found = more.find(codepoint); found != more.end() && found->second.advance > 0.f) return found->second;
        if (codepoint < kFirstGlyph || codepoint > kLastGlyph) codepoint = '?';
        return glyphs[codepoint - kFirstGlyph];
    }
};

using UIVertex = Engine::UI::UIDrawVertex;
static_assert(sizeof(UIVertex) == 32, "UI vertex layout (Initialize's input layout)");
using UIShapeVertex = Engine::UI::UIShapeVertex;
static_assert(sizeof(UIShapeVertex) == 112, "UI shape vertex layout (Initialize's input layout)");

// The layer (UIObject::GetComputedLayer) of the widget whose quads are being added.
thread_local int t_layer = 0;

// Appends a run of vertices to the list's segments, merged with the last one
// when it continues it with the same texture and pipeline.
void AppendSegment(std::vector<Engine::UI::UIDrawSegment>& segments,
    const std::shared_ptr<Engine::Graphics::IGraphicsTexture>& texture, uint32_t first, uint32_t count, bool font,
    bool shape = false)
{
    if (!count) return;
    if (!segments.empty() && segments.back().layer == t_layer && segments.back().font == font && segments.back().shape == shape &&
        segments.back().texture.get() == texture.get() &&
        segments.back().firstVertex + segments.back().vertexCount == first)
        segments.back().vertexCount += count;
    else
        segments.push_back({ texture, first, count, font, shape, t_layer });
}

Engine::Model::UIRect Intersect(const Engine::Model::UIRect& first,
    const Engine::Model::UIRect& second)
{
    const float left = std::max(first.x, second.x);
    const float top = std::max(first.y, second.y);
    const float right = std::min(first.x + first.width, second.x + second.width);
    const float bottom = std::min(first.y + first.height, second.y + second.height);
    return { left, top, std::max(0.f, right - left), std::max(0.f, bottom - top) };
}

std::filesystem::path ResolveFontPath(const std::string& requested)
{
    if (!requested.empty())
    {
        std::filesystem::path path(requested);
        std::string extension = path.extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(),
            [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
        if (extension == ".ttf" || extension == ".otf")
        {
            std::error_code error;
            if (std::filesystem::is_regular_file(path, error)) return path;

            const std::filesystem::path relative =
                path.lexically_relative(std::filesystem::path("Assets"));
            if (!relative.empty() && *relative.begin() != "..")
            {
                const auto bundled =
                    std::filesystem::path(ENGINE_ASSETS_PATH) / relative;
                if (std::filesystem::is_regular_file(bundled, error))
                    return bundled;
            }

            const auto enginePath = std::filesystem::path(ENGINE_ASSETS_PATH) / path;
            if (std::filesystem::is_regular_file(enginePath, error)) return enginePath;
        }
    }
#ifdef _WIN32
    const std::filesystem::path segoe("C:/Windows/Fonts/segoeui.ttf");
    if (std::filesystem::is_regular_file(segoe)) return segoe;
    const std::filesystem::path arial("C:/Windows/Fonts/arial.ttf");
    if (std::filesystem::is_regular_file(arial)) return arial;
#endif
    return {};
}

std::vector<unsigned char> ReadBinary(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) return {};
    const std::streamsize size = input.tellg();
    if (size <= 0) return {};
    std::vector<unsigned char> data(static_cast<std::size_t>(size));
    input.seekg(0);
    input.read(reinterpret_cast<char*>(data.data()), size);
    return input ? data : std::vector<unsigned char>{};
}

float Measure(const std::string& value, const FontAtlas& atlas, float scale)
{
    float width = 0.f;
    int previous = -1;
    for (size_t offset = 0; offset < value.size();)
    {
        uint32_t codepoint = Engine::UiKit::DecodeUtf8(value, offset);
        const Glyph& glyph = atlas.Find(codepoint);
        if (previous >= 0)
            width += atlas.Kerning(previous, static_cast<int>(codepoint)) * scale;
        width += glyph.advance * scale;
        previous = static_cast<int>(codepoint);
    }
    return width;
}

bool ClipQuad(float& x0, float& y0, float& x1, float& y1,
    float& u0, float& v0, float& u1, float& v1, const Engine::Model::UIRect& clip)
{
    if (x1 <= clip.x || y1 <= clip.y || x0 >= clip.x + clip.width ||
        y0 >= clip.y + clip.height) return false;
    const float originalX0 = x0, originalY0 = y0;
    const float originalX1 = x1, originalY1 = y1;
    const float originalU0 = u0, originalV0 = v0;
    const float originalU1 = u1, originalV1 = v1;
    const float originalWidth = originalX1 - originalX0;
    const float originalHeight = originalY1 - originalY0;
    if (originalWidth <= 0.f || originalHeight <= 0.f) return false;
    x0 = std::max(originalX0, clip.x);
    y0 = std::max(originalY0, clip.y);
    x1 = std::min(originalX1, clip.x + clip.width);
    y1 = std::min(originalY1, clip.y + clip.height);
    u0 = originalU0 + (originalU1 - originalU0) * ((x0 - originalX0) / originalWidth);
    u1 = originalU0 + (originalU1 - originalU0) * ((x1 - originalX0) / originalWidth);
    v0 = originalV0 + (originalV1 - originalV0) * ((y0 - originalY0) / originalHeight);
    v1 = originalV0 + (originalV1 - originalV0) * ((y1 - originalY0) / originalHeight);
    return x1 > x0 && y1 > y0;
}

// The canvas the quads being added belong to (BuildDrawList sets it per widget): a World canvas maps its
// units through the game camera; null or a screen canvas fills the view.
thread_local const Engine::UI::CanvasMapping* t_mapping = nullptr;

glm::vec2 ToNdc(float x, float y, const glm::vec2& canvas)
{
    if (t_mapping && t_mapping->world) return t_mapping->ToNdc(x, y);
    return { x / canvas.x * 2.f - 1.f, 1.f - y / canvas.y * 2.f };
}

// A rect's outline, `width` canvas units inside it.
void AddFrame(std::vector<UIVertex>& vertices, const Engine::Model::UIRect& rect, float width, const glm::vec4& color,
    const glm::vec2& canvas);

void AddQuad(std::vector<UIVertex>& vertices, float x0, float y0, float x1, float y1,
    float u0, float v0, float u1, float v1, const glm::vec4& color,
    const glm::vec2& canvas)
{
    const glm::vec2 topLeft = ToNdc(x0, y0, canvas);
    const glm::vec2 topRight = ToNdc(x1, y0, canvas);
    const glm::vec2 bottomLeft = ToNdc(x0, y1, canvas);
    const glm::vec2 bottomRight = ToNdc(x1, y1, canvas);
    vertices.insert(vertices.end(), {
        { topLeft, {u0,v0}, color }, { topRight, {u1,v0}, color },
        { bottomRight, {u1,v1}, color }, { topLeft, {u0,v0}, color },
        { bottomRight, {u1,v1}, color }, { bottomLeft, {u0,v1}, color }
    });
}

// A quad from four corners in canvas units (line segments at any angle).
void AddCorners(std::vector<UIVertex>& vertices, const glm::vec2& a, const glm::vec2& b,
    const glm::vec2& c, const glm::vec2& d, const glm::vec4& color, const glm::vec2& canvas)
{
    const glm::vec2 pa = ToNdc(a.x, a.y, canvas), pb = ToNdc(b.x, b.y, canvas);
    const glm::vec2 pc = ToNdc(c.x, c.y, canvas), pd = ToNdc(d.x, d.y, canvas);
    vertices.insert(vertices.end(), {
        { pa, {0.f,0.f}, color }, { pb, {1.f,0.f}, color }, { pc, {1.f,1.f}, color },
        { pa, {0.f,0.f}, color }, { pc, {1.f,1.f}, color }, { pd, {0.f,1.f}, color }
    });
}

void AddLine(std::vector<UIVertex>& vertices, glm::vec2 from, glm::vec2 to, float width,
    const glm::vec4& color, const glm::vec2& canvas)
{
    glm::vec2 direction = to - from;
    const float length = glm::length(direction);
    if (length < 1e-4f) return;
    const glm::vec2 side = glm::vec2(-direction.y, direction.x) / length * (width * .5f);
    AddCorners(vertices, from + side, to + side, to - side, from - side, color, canvas);
}

void AddFrame(std::vector<UIVertex>& vertices, const Engine::Model::UIRect& rect, float width, const glm::vec4& color,
    const glm::vec2& canvas)
{
    const float x0 = rect.x, y0 = rect.y, x1 = rect.x + rect.width, y1 = rect.y + rect.height;
    width = std::min({ width, rect.width * 0.5f, rect.height * 0.5f });
    AddQuad(vertices, x0, y0, x1, y0 + width, 0.f, 0.f, 1.f, 1.f, color, canvas);
    AddQuad(vertices, x0, y1 - width, x1, y1, 0.f, 0.f, 1.f, 1.f, color, canvas);
    AddQuad(vertices, x0, y0 + width, x0 + width, y1 - width, 0.f, 0.f, 1.f, 1.f, color, canvas);
    AddQuad(vertices, x1 - width, y0 + width, x1, y1 - width, 0.f, 0.f, 1.f, 1.f, color, canvas);
}

// A box of canvas units with the corners of its UIShape.
struct ShapeBox
{
    Engine::Model::UIRect rect;
    float radius = 0.f;
    float corners = 15.f;
    glm::vec3 bottomTint{ 1.f };

    explicit ShapeBox(const Engine::Model::UIRect& box) : rect(box) {}
    ShapeBox(const Engine::Model::UIRect& box, const Engine::Components::UIShape& shape)
        : rect(box), radius(std::clamp(shape.cornerRadius, 0.f, std::min(box.width, box.height) * 0.5f)),
          corners(static_cast<float>(shape.CornerBits())), bottomTint(shape.bottomTint) {}
    void Grow(float amount)
    {
        rect = { rect.x - amount, rect.y - amount, rect.width + 2.f * amount, rect.height + 2.f * amount };
        radius += amount;
    }
};

// The round box that clips what is drawn now (a parent with a UIShape that clips its children); null: none.
thread_local const ShapeBox* t_roundClip = nullptr;

// The part x0..y1 of a box.
void AddShape(std::vector<UIShapeVertex>& vertices, const ShapeBox& box, float x0, float y0, float x1, float y1,
    float u0, float v0, float u1, float v1, const glm::vec4& color, float border, float softness, const glm::vec2& canvas,
    const glm::vec4& hole = { 0.f, 0.f, -1.f, 0.f })
{
    const glm::vec2 half(box.rect.width * 0.5f, box.rect.height * 0.5f);
    const glm::vec2 middle(box.rect.x + half.x, box.rect.y + half.y);
    glm::vec4 clipBox(0.f);
    if (t_roundClip)
    {
        const Engine::Model::UIRect& rect = t_roundClip->rect;
        clipBox = { rect.x + rect.width * 0.5f, rect.y + rect.height * 0.5f, rect.width * 0.5f, rect.height * 0.5f };
    }
    const glm::vec2 clipRound = t_roundClip ? glm::vec2(t_roundClip->radius, t_roundClip->corners) : glm::vec2(0.f);
    const auto corner = [&](float x, float y, float u, float v)
    {
        const float down = std::clamp((y - box.rect.y) / std::max(box.rect.height, 1e-4f), 0.f, 1.f);
        const glm::vec3 tint = glm::mix(glm::vec3(1.f), box.bottomTint, down);
        return UIShapeVertex{ ToNdc(x, y, canvas), { u, v }, color * glm::vec4(tint, 1.f), glm::vec2(x, y) - middle, half,
            { box.radius, border, softness, box.corners }, clipBox, { x, y, clipRound }, hole };
    };
    const UIShapeVertex topLeft = corner(x0, y0, u0, v0), topRight = corner(x1, y0, u1, v0);
    const UIShapeVertex bottomRight = corner(x1, y1, u1, v1), bottomLeft = corner(x0, y1, u0, v1);
    vertices.insert(vertices.end(), { topLeft, topRight, bottomRight, topLeft, bottomRight, bottomLeft });
}
}

struct UIRenderer::Impl
{
    Engine::Graphics::IGraphicsProvider* provider = nullptr;
    std::unique_ptr<Engine::Graphics::IPipelineState> imagePipeline;
    std::unique_ptr<Engine::Graphics::IPipelineState> fontPipeline;
    // Presented-image variants (8-bit output after post-processing, colours
    // sRGB-encoded in the shader): the game's UI overlay.
    std::unique_ptr<Engine::Graphics::IPipelineState> outputImagePipeline;
    std::unique_ptr<Engine::Graphics::IPipelineState> outputFontPipeline;
    // Boxes with a UIShape; without these pipelines they are plain rectangles.
    std::unique_ptr<Engine::Graphics::IPipelineState> shapePipeline;
    std::unique_ptr<Engine::Graphics::IPipelineState> outputShapePipeline;
    std::unique_ptr<Engine::Graphics::IGraphicsBuffer> vertexBuffer;
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> whiteTexture;
    std::size_t vertexCapacity = 0;     // bytes
    // BuildDrawList's canvases this frame (owner thread).
    std::unordered_map<Engine::Components::Canvas*, Engine::UI::CanvasMapping> mappings;
    // Last built list's sizes: the next list reserves them (the overlay's graphs
    // are thousands of vertices, grown one line at a time otherwise).
    std::size_t lastListVertices = 0;
    std::size_t lastListShapeVertices = 0;
    std::size_t lastListSegments = 0;
    // Command-packet path: vertex buffers reused once no packet holds them
    // (a new upload buffer every frame cost ~0.5 ms of recording).
    // Replay may run on a recording thread: the pool and the immediate
    // buffer are its own (building never touches them).
    std::mutex bufferMutex;
    std::vector<std::shared_ptr<Engine::Graphics::IGraphicsBuffer>> packetVertexBuffers;
    std::unordered_map<std::string, std::unique_ptr<FontAtlas>> atlases;
    glm::vec2 pointerPosition{};
    glm::vec2 pointerViewportSize{ 1.f };
    bool hasExternalPointerInput = false;
    bool externalPointerHovered = false;
    bool externalPointerDown = false;

    // Resolved font paths per requested name: resolving touches the file
    // system (several stat calls) and ran for every text every frame.
    struct ResolvedFont
    {
        std::filesystem::path path;
        std::string normalized; // atlas key prefix
        std::unordered_map<int, FontAtlas*> bySize;
    };
    std::unordered_map<std::string, ResolvedFont> resolvedFonts;
    // Font files of texts with characters past ASCII stay in memory: more characters may follow.
    struct FontFile
    {
        std::vector<unsigned char> data;
        stbtt_fontinfo info{};
        bool valid = false;
    };
    std::unordered_map<std::string, std::unique_ptr<FontFile>> fontFiles;
    const FontFile* OpenFont(const std::string& path)
    {
        auto& file = fontFiles[path];
        if (!file)
        {
            file = std::make_unique<FontFile>();
            file->data = ReadBinary(path);
            const int offset = file->data.empty() ? -1 : stbtt_GetFontOffsetForIndex(file->data.data(), 0);
            file->valid = offset >= 0 && stbtt_InitFont(&file->info, file->data.data(), offset) != 0;
        }
        return file->valid ? file.get() : nullptr;
    }
    // The font's own glyph if it has one, else a system font's for the script (as the editor's UI, UI/Kit/FontAtlas.cpp).
    const FontFile* FindFont(const std::string& own, uint32_t codepoint)
    {
        for (const char* path : { own.c_str(), "C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/YuGothR.ttc",
            "C:/Windows/Fonts/msgothic.ttc", "C:/Windows/Fonts/seguisym.ttf", "C:/Windows/Fonts/malgun.ttf",
            "C:/Windows/Fonts/msyh.ttc" })
            if (const FontFile* file = OpenFont(path); file && stbtt_FindGlyphIndex(&file->info, static_cast<int>(codepoint)))
                return file;
        return nullptr;
    }
    // Makes the atlas again with these characters too. Lists already built keep the old texture and its places.
    void AddGlyphs(const std::string& requested, FontAtlas& atlas, const std::vector<uint32_t>& characters)
    {
        const std::string own = resolvedFonts[requested].path.generic_string();
        const FontFile* ownFile = OpenFont(own);
        for (const uint32_t character : characters) atlas.more.emplace(character, Glyph{});
        if (!ownFile) return;
        std::unordered_map<const FontFile*, std::vector<int>> byFont;
        std::string missing;
        for (const auto& [character, glyph] : atlas.more)
        {
            if (const FontFile* file = FindFont(own, character)) byFont[file].push_back(static_cast<int>(character));
            else if (glyph.advance <= 0.f && missing.size() < 60) Engine::UiKit::AppendUtf8(missing, character);
        }
        if (!missing.empty())
            Engine::Core::EngineLogOnce(Engine::Core::EngineLogLevel::Warning, "ui-glyphs:" + own + missing,
                "[Game UI] No font has these characters, they are drawn as '?': " + missing);

        const auto pixelHeight = static_cast<float>(atlas.pixelHeight);
        std::vector<uint8_t> coverage;
        std::array<stbtt_packedchar, kGlyphCount> packed{};
        std::unordered_map<const FontFile*, std::vector<stbtt_packedchar>> packedMore;
        // Many large characters: with less oversampling before giving up.
        for (unsigned int oversampling = kFontOversampling; oversampling > 0; --oversampling)
            for (int side = 256; side <= kMaxAtlasSize; side *= 2)
            {
                const double cell = pixelHeight * double(oversampling) * 0.6;
                if (double(side) * side < cell * cell * double(kGlyphCount + atlas.more.size())) continue;
                coverage.assign(size_t(side) * side, 0);
                stbtt_pack_context packing{};
                if (!stbtt_PackBegin(&packing, coverage.data(), side, side, 0, 2, nullptr)) return;
                stbtt_PackSetOversampling(&packing, oversampling, oversampling);
                bool fits = stbtt_PackFontRange(&packing, ownFile->data.data(), 0, pixelHeight, kFirstGlyph, kGlyphCount,
                    packed.data()) != 0;
                for (auto& [file, codes] : byFont)
                {
                    auto& places = packedMore[file];
                    places.assign(codes.size(), {});
                    stbtt_pack_range range{};
                    range.font_size = pixelHeight;
                    range.array_of_unicode_codepoints = codes.data();
                    range.num_chars = static_cast<int>(codes.size());
                    range.chardata_for_range = places.data();
                    fits = fits && stbtt_PackFontRanges(&packing, file->data.data(), 0, &range, 1) != 0;
                }
                stbtt_PackEnd(&packing);
                if (!fits) continue;
                auto texture = CreateFontTexture(coverage, side);
                if (!texture) return;
                atlas.texture = std::move(texture);
                for (int index = 0; index < kGlyphCount; ++index)
                    atlas.glyphs[index] = PackedGlyph(packed[index], static_cast<float>(side));
                for (const auto& [file, codes] : byFont)
                    for (size_t index = 0; index < codes.size(); ++index)
                        atlas.more[static_cast<uint32_t>(codes[index])] =
                            PackedGlyph(packedMore[file][index], static_cast<float>(side));
                return;
            }
        Engine::Core::EngineLogOnce(Engine::Core::EngineLogLevel::Warning, "ui-atlas-full:" + own + std::to_string(pixelHeight),
            "[Game UI] Too many different characters for one font size (" + std::to_string(static_cast<int>(pixelHeight)) +
            " pixels): the new ones are drawn as '?'. Use a smaller size, or fewer sizes.");
    }
    static Glyph PackedGlyph(const stbtt_packedchar& source, float atlasSide)
    {
        Glyph glyph;
        glyph.u0 = static_cast<float>(source.x0) / atlasSide;
        glyph.v0 = static_cast<float>(source.y0) / atlasSide;
        glyph.u1 = static_cast<float>(source.x1) / atlasSide;
        glyph.v1 = static_cast<float>(source.y1) / atlasSide;
        glyph.xOffset = source.xoff;
        glyph.yOffset = source.yoff;
        glyph.width = source.xoff2 - source.xoff;
        glyph.height = source.yoff2 - source.yoff;
        glyph.advance = source.xadvance;
        return glyph;
    }
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> CreateFontTexture(const std::vector<uint8_t>& coverage, int side)
    {
        std::vector<uint8_t> pixels(coverage.size() * 4, 255);
        for (std::size_t index = 0; index < coverage.size(); ++index)
            pixels[index * 4 + 3] = coverage[index];
        return provider->GetTextureFactory()->CreateTexture2D(
            side, side, pixels.data(), 1, Engine::Graphics::GraphicsTextureFormat::Rgba8, false);
    }
    FontAtlas* GetAtlas(const std::string& requested, float requestedPixelHeight)
    {
        auto resolved = resolvedFonts.find(requested);
        if (resolved == resolvedFonts.end())
        {
            ResolvedFont font;
            font.path = ResolveFontPath(requested);
            font.normalized = font.path.lexically_normal().generic_string();
            resolved = resolvedFonts.emplace(requested, std::move(font)).first;
        }
        ResolvedFont& resolvedFont = resolved->second;
        const std::filesystem::path& fontPath = resolvedFont.path;
        if (fontPath.empty() || !provider || !provider->GetTextureFactory()) return nullptr;
        const int pixelHeight = std::clamp(
            static_cast<int>(std::lround(requestedPixelHeight)), 6, 256);
        if (const auto known = resolvedFont.bySize.find(pixelHeight); known != resolvedFont.bySize.end())
            return known->second;
        const std::string key = resolvedFont.normalized + "#" + std::to_string(pixelHeight);
        if (auto found = atlases.find(key); found != atlases.end())
            return resolvedFont.bySize[pixelHeight] = found->second.get();

        const std::vector<unsigned char> fontData = ReadBinary(fontPath);
        if (fontData.empty()) return nullptr;
        stbtt_fontinfo font{};
        const int offset = stbtt_GetFontOffsetForIndex(fontData.data(), 0);
        if (offset < 0 || !stbtt_InitFont(&font, fontData.data(), offset)) return nullptr;

        auto atlas = std::make_unique<FontAtlas>();
        atlas->pixelHeight = static_cast<float>(pixelHeight);
        // Smallest power-of-two side that packs every glyph (estimate from
        // the oversampled cell area, then grow until the pack succeeds).
        int atlasSize = 64;
        {
            const double cell = (pixelHeight * double(kFontOversampling) + 2.0) *
                (pixelHeight * double(kFontOversampling) * 0.7 + 2.0);
            while (atlasSize < kMaxAtlasSize && double(atlasSize) * atlasSize < cell * kGlyphCount * 1.2)
                atlasSize *= 2;
        }
        std::vector<uint8_t> coverage;
        std::array<stbtt_packedchar, kGlyphCount> packed{};
        for (;; atlasSize *= 2)
        {
            if (atlasSize > kMaxAtlasSize) return nullptr;
            coverage.assign(size_t(atlasSize) * atlasSize, 0);
            stbtt_pack_context packing{};
            if (!stbtt_PackBegin(&packing, coverage.data(), atlasSize,
                atlasSize, 0, 2, nullptr))
                return nullptr;
            stbtt_PackSetOversampling(&packing,
                kFontOversampling, kFontOversampling);
            const int packedSuccessfully = stbtt_PackFontRange(&packing,
                fontData.data(), 0, static_cast<float>(pixelHeight),
                kFirstGlyph, kGlyphCount, packed.data());
            stbtt_PackEnd(&packing);
            if (packedSuccessfully) break;
        }
        const float atlasSide = static_cast<float>(atlasSize);

        const float fontScale = stbtt_ScaleForPixelHeight(
            &font, static_cast<float>(pixelHeight));
        int ascent = 0, descent = 0, lineGap = 0;
        stbtt_GetFontVMetrics(&font, &ascent, &descent, &lineGap);
        atlas->ascent = ascent * fontScale;
        atlas->lineHeight = (ascent - descent + lineGap) * fontScale;

        for (int index = 0; index < kGlyphCount; ++index)
            atlas->glyphs[index] = PackedGlyph(packed[index], atlasSide);

        for (int first = kFirstGlyph; first <= kLastGlyph; ++first)
            for (int second = kFirstGlyph; second <= kLastGlyph; ++second)
                atlas->kerning[(first - kFirstGlyph) * kGlyphCount +
                    (second - kFirstGlyph)] = fontScale *
                        stbtt_GetCodepointKernAdvance(&font, first, second);

        atlas->texture = CreateFontTexture(coverage, atlasSize);
        if (!atlas->texture) return nullptr;
        FontAtlas* result = atlas.get();
        atlases.emplace(key, std::move(atlas));
        resolvedFont.bySize[pixelHeight] = result;
        return result;
    }
};

UIRenderer::UIRenderer() : m_impl(new Impl()) {}
UIRenderer::~UIRenderer() { delete m_impl; }

void UIRenderer::Initialize(Engine::Graphics::IGraphicsProvider* graphicsProvider)
{
    if (!m_impl || !graphicsProvider) return;
    m_impl->provider = graphicsProvider;
    auto* compiler = graphicsProvider->GetShaderCompiler();
    auto* factory = graphicsProvider->GetPipelineStateFactory();
    if (!compiler || !factory) return;
    const std::filesystem::path shader = std::filesystem::path(ENGINE_SHADERS_PATH) / "UI" / "UI.hlsl";
    const std::filesystem::path fontShader =
        std::filesystem::path(ENGINE_SHADERS_PATH) / "UIFont" / "UIFont.hlsl";
    auto vertexShader = compiler->CompileFromFile(shader.string().c_str(), "VSMain",
        Engine::Graphics::IShaderCompiler::CompileProfile::VS_5_0);
    auto imagePixelShader = compiler->CompileFromFile(shader.string().c_str(), "PSMain",
        Engine::Graphics::IShaderCompiler::CompileProfile::PS_5_0);
    auto fontPixelShader = compiler->CompileFromFile(fontShader.string().c_str(), "PSMain",
        Engine::Graphics::IShaderCompiler::CompileProfile::PS_5_0);
    if (!vertexShader || !imagePixelShader || !fontPixelShader) return;
    Engine::Graphics::IPipelineStateBuilder::VertexElement layout[] = {
        { "POSITION", 0, 16, 0, 0, false },
        { "TEXCOORD", 0, 16, 0, 8, false },
        { "COLOR", 0, 2, 0, 16, false }
    };
    Engine::Graphics::IPipelineStateBuilder::VertexElement shapeLayout[] = {
        { "POSITION", 0, 16, 0, 0, false },
        { "TEXCOORD", 0, 16, 0, 8, false },
        { "COLOR", 0, 2, 0, 16, false },
        { "TEXCOORD", 1, 16, 0, 32, false },
        { "TEXCOORD", 2, 16, 0, 40, false },
        { "TEXCOORD", 3, 2, 0, 48, false },
        { "TEXCOORD", 4, 2, 0, 64, false },
        { "TEXCOORD", 5, 2, 0, 80, false },
        { "TEXCOORD", 6, 2, 0, 96, false }
    };
    constexpr int shapeElements = static_cast<int>(std::size(shapeLayout));

    const std::filesystem::path shapeShader =
        std::filesystem::path(ENGINE_SHADERS_PATH) / "UIShape" / "UIShape.hlsl";
    auto shapeVertexShader = compiler->CompileFromFile(shapeShader.string().c_str(), "VSMain",
        Engine::Graphics::IShaderCompiler::CompileProfile::VS_5_0);
    const auto buildPipeline = [&](const Engine::Graphics::IShader* pixelShader, bool shape = false)
    {
        auto builder = factory->CreateBuilder();
        if (!builder) return std::unique_ptr<Engine::Graphics::IPipelineState>{};
        return builder->SetVertexShader(shape ? shapeVertexShader.get() : vertexShader.get())
            .SetPixelShader(pixelShader).SetFillMode(false).SetCullMode(false)
            .SetFrontCounterClockwise(false).SetDepthClipEnable(false).SetBlendEnable(true)
            .SetSrcBlend(4).SetDestBlend(5).SetBlendOp(0)
            .SetSrcBlendAlpha(1).SetDestBlendAlpha(0).SetBlendOpAlpha(0)
            .SetDepthEnable(false).SetDepthWriteEnable(false).SetDepthFunc(7)
            .SetInputLayout(shape ? shapeLayout : layout, shape ? shapeElements : 3)
            .SetPrimitiveTopology(Engine::Graphics::IPipelineStateBuilder::PrimitiveTopology::TriangleList)
            .SetRenderTargetFormat(10, 20).Build();
    };
    m_impl->imagePipeline = buildPipeline(imagePixelShader.get());
    m_impl->fontPipeline = buildPipeline(fontPixelShader.get());
    if (auto shapePixelShader = compiler->CompileFromFile(shapeShader.string().c_str(), "PSMain",
        Engine::Graphics::IShaderCompiler::CompileProfile::PS_5_0); shapePixelShader && shapeVertexShader)
        m_impl->shapePipeline = buildPipeline(shapePixelShader.get(), true);
    {
        auto outputImageShader = compiler->CompileFromFile(shader.string().c_str(), "PSOutput",
            Engine::Graphics::IShaderCompiler::CompileProfile::PS_5_0);
        auto outputFontShader = compiler->CompileFromFile(fontShader.string().c_str(), "PSOutput",
            Engine::Graphics::IShaderCompiler::CompileProfile::PS_5_0);
        auto outputShapeShader = compiler->CompileFromFile(shapeShader.string().c_str(), "PSOutput",
            Engine::Graphics::IShaderCompiler::CompileProfile::PS_5_0);
        const auto buildOutputPipeline = [&](const Engine::Graphics::IShader* pixelShader, bool shape = false)
        {
            auto builder = factory->CreateBuilder();
            if (!builder || !pixelShader) return std::unique_ptr<Engine::Graphics::IPipelineState>{};
            // Colour blends over the output; its alpha is left alone.
            return builder->SetVertexShader(shape ? shapeVertexShader.get() : vertexShader.get())
                .SetPixelShader(pixelShader).SetFillMode(false).SetCullMode(false)
                .SetFrontCounterClockwise(false).SetDepthClipEnable(false).SetBlendEnable(true)
                .SetSrcBlend(4).SetDestBlend(5).SetBlendOp(0)
                .SetSrcBlendAlpha(0).SetDestBlendAlpha(1).SetBlendOpAlpha(0)
                .SetDepthEnable(false).SetDepthWriteEnable(false).SetDepthFunc(7)
                .SetInputLayout(shape ? shapeLayout : layout, shape ? shapeElements : 3)
                .SetPrimitiveTopology(Engine::Graphics::IPipelineStateBuilder::PrimitiveTopology::TriangleList)
                .SetPresentationTarget().Build();
        };
        m_impl->outputImagePipeline = buildOutputPipeline(outputImageShader.get());
        m_impl->outputFontPipeline = buildOutputPipeline(outputFontShader.get());
        if (shapeVertexShader && outputShapeShader)
            m_impl->outputShapePipeline = buildOutputPipeline(outputShapeShader.get(), true);
    }

    auto* textureFactory = graphicsProvider->GetTextureFactory();
    if (textureFactory)
    {
        const uint8_t whitePixel[4] = { 255, 255, 255, 255 };
        m_impl->whiteTexture = textureFactory->CreateTexture2D(
            1, 1, whitePixel, 1,
            Engine::Graphics::GraphicsTextureFormat::Rgba8, false);
    }
}

bool UIRenderer::IsReady() const
{
    return m_impl && m_impl->imagePipeline && m_impl->fontPipeline;
}

bool UIRenderer::SupportsPresentationTarget() const
{
    return m_impl && m_impl->outputImagePipeline && m_impl->outputFontPipeline;
}

void UIRenderer::SetPointerInput(float x, float y, float viewportWidth,
    float viewportHeight, bool hovered, bool mouseDown)
{
    if (!m_impl) return;
    m_impl->pointerPosition = { x, y };
    m_impl->pointerViewportSize = {
        std::max(1.f, viewportWidth), std::max(1.f, viewportHeight) };
    m_impl->hasExternalPointerInput = true;
    m_impl->externalPointerHovered = hovered;
    m_impl->externalPointerDown = mouseDown;
}

void UIRenderer::UpdateNativeInteraction(Engine::Scene::Scene& scene,
    const Engine::Core::NativeInputSnapshot& input)
{
    scene.AssertOwnerThread();
    if (!input.clientWidth || !input.clientHeight) return;
    const auto& buttons = scene.GetComponents<Engine::Components::UIButton>();
    if (buttons.empty() && scene.GetComponents<Engine::Components::UIScrollView>().empty()) return;
    const float aspect = static_cast<float>(input.clientWidth) /
        static_cast<float>(input.clientHeight);
    Engine::UI::UILayout::Resolve(scene, aspect);
    const bool mouseDown = (input.keys[VK_LBUTTON] & 0x8000) != 0;
    // The pointer in each canvas's units (World canvases through the game camera).
    std::unordered_map<Engine::Components::Canvas*, Engine::UI::CanvasMapping> mappings;
    const glm::vec2 client(float(input.clientCursor.x) / float(input.clientWidth),
        float(input.clientCursor.y) / float(input.clientHeight));
    // A panel with Blocks Pointer under the pointer covers the buttons drawn before it.
    const Engine::UI::PointerWidgets widgets = Engine::UI::FindPointerWidgets(scene, client, aspect);
    for (auto* button : buttons)
    {
        auto* object = button ? button->Owner : nullptr;
        if (!object || !object->IsEnabledInHierarchy()) continue;
        auto* layout = object->GetComponent<Engine::Components::UIObject>();
        if (!layout || !Engine::UI::IsShown(object)) continue;
        Engine::Components::Canvas* canvas = Engine::UI::FindCanvas(object);
        if (!canvas) continue;
        auto found = mappings.find(canvas);
        if (found == mappings.end())
            found = mappings.emplace(canvas, Engine::UI::MapCanvas(scene, *canvas, aspect, 0.f)).first;
        const auto& rect = layout->GetComputedRect();
        const auto& clip = layout->GetComputedClipRect();
        glm::vec2 point(-1e9f);
        found->second.PointerToCanvas(client, point);
        const float x = point.x, y = point.y;
        if (rect.width > 0.f && rect.height > 0.f)
            button->SetPointerPosition({(x - rect.x) / rect.width, (y - rect.y) / rect.height});
        const bool hovered = input.cursorInWindow && !widgets.Covers(layout->GetComputedOrder()) &&
            x >= rect.x && x <= rect.x + rect.width &&
            y >= rect.y && y <= rect.y + rect.height &&
            x >= clip.x && x <= clip.x + clip.width &&
            y >= clip.y && y <= clip.y + clip.height;
        button->UpdateInteraction(hovered, mouseDown);
    }
    // Focus, keyboard and gamepad, typing and scrolling (after the buttons know the pointer).
    Engine::UI::UIFocus::For(scene).Update(scene, input, aspect);
}

bool UIRenderer::CaptureEmbeddedPointer(Engine::Core::NativeInputSnapshot& input) const
{
    if (!m_impl || !m_impl->hasExternalPointerInput) return false;
    input.clientWidth = static_cast<uint32_t>(m_impl->pointerViewportSize.x);
    input.clientHeight = static_cast<uint32_t>(m_impl->pointerViewportSize.y);
    input.clientCursor = {static_cast<LONG>(m_impl->pointerPosition.x),
        static_cast<LONG>(m_impl->pointerPosition.y)};
    input.cursorInWindow = input.focused && m_impl->externalPointerHovered;
    input.keys[VK_LBUTTON] = input.focused && m_impl->externalPointerDown ? SHORT(0x8000) : 0;
    return true;
}

std::shared_ptr<const Engine::UI::UIDrawList> UIRenderer::BuildDrawList(
    Engine::Rendering::SceneRenderer& renderer, float viewportAspect, float viewportPixelHeight,
    bool updateInteraction)
{
    Engine::Scene::Scene& scene = renderer.GetScene();
    if (!IsReady() || !m_impl->provider) return nullptr;
    scene.AssertOwnerThread();
    if(scene.GetComponents<Engine::Components::Canvas>().empty() &&
        scene.GetComponents<Engine::Components::UIText>().empty() &&
        scene.GetComponents<Engine::Components::UIImage>().empty() &&
        scene.GetComponents<Engine::Components::UIButton>().empty() &&
        scene.GetComponents<Engine::Components::UILineGraph>().empty()) return nullptr;
    t_mapping = nullptr;
    const std::vector<Engine::Model::UITextLayout> items =
        Engine::UI::UILayout::Resolve(scene, viewportAspect);

    glm::vec2 mouseClientPosition = m_impl->pointerPosition;
    glm::vec2 mouseClientSize = m_impl->pointerViewportSize;
    bool hasMousePosition = false;
    bool mouseDown = m_impl->externalPointerDown;
    if (m_impl->hasExternalPointerInput)
        hasMousePosition = m_impl->externalPointerHovered;
#ifdef _WIN32
    if (!m_impl->hasExternalPointerInput)
    {
        if (HWND hwnd = GetForegroundWindow())
        {
            POINT cursor{};
            if (GetCursorPos(&cursor) && ScreenToClient(hwnd, &cursor))
            {
                RECT client{};
                if (GetClientRect(hwnd, &client))
                {
                    const float width = static_cast<float>(std::max(1L, client.right - client.left));
                    const float height = static_cast<float>(std::max(1L, client.bottom - client.top));
                    mouseClientPosition.x = static_cast<float>(cursor.x);
                    mouseClientPosition.y = static_cast<float>(cursor.y);
                    mouseClientSize = { width, height };
                    hasMousePosition = true;
                }
            }
        }
        mouseDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    }
#endif

    auto list = std::make_shared<Engine::UI::UIDrawList>();
    list->viewportAspect = viewportAspect;
    list->viewportPixelHeight = viewportPixelHeight;
    std::vector<UIVertex>& vertices = list->vertices;
    std::vector<Engine::UI::UIDrawSegment>& segments = list->segments;
    vertices.reserve(m_impl->lastListVertices + m_impl->lastListVertices / 8);
    std::vector<UIShapeVertex>& shapeVertices = list->shapeVertices;
    shapeVertices.reserve(m_impl->lastListShapeVertices);
    segments.reserve(m_impl->lastListSegments + 4);

    const auto& whiteTexture = m_impl->whiteTexture;
    std::vector<std::pair<Engine::Components::Canvas*, glm::vec2>> canvasSizes;
    std::unordered_map<Engine::Components::Canvas*, Engine::UI::CanvasMapping>& mappings = m_impl->mappings;
    mappings.clear();
    for (auto* canvas : scene.GetComponents<Engine::Components::Canvas>())
    {
        auto* object=canvas->Owner;
        if (!object || !object->IsEnabledInHierarchy())
            continue;
        bool isNestedCanvas = false;
        for (Engine::Core::Object* ancestor = object->Parent; ancestor; ancestor = ancestor->Parent)
        {
            if (ancestor->GetComponent<Engine::Components::Canvas>())
            {
                isNestedCanvas = true;
                break;
            }
        }
        if (!isNestedCanvas)
        {
            canvasSizes.emplace_back(canvas, canvas->GetLogicalSize(viewportAspect));
            mappings[canvas] = Engine::UI::MapCanvas(scene, *canvas, viewportAspect, viewportPixelHeight);
        }
    }
    // The canvas a widget is drawn in: its size, and its mapping for the quads that follow.
    const auto useCanvas = [&](Engine::Components::Canvas* canvas)
    {
        auto found = mappings.find(canvas);
        if (found == mappings.end() && canvas) found = mappings.find(Engine::UI::FindCanvas(canvas->Owner));
        t_mapping = found == mappings.end() ? nullptr : &found->second;
        return t_mapping ? t_mapping->size : glm::vec2(1.f);
    };

    const bool hasShapes = whiteTexture && m_impl->shapePipeline && m_impl->outputShapePipeline &&
        !scene.GetComponents<Engine::Components::UIShape>().empty();
    const auto shapeOf = [hasShapes](const Engine::Core::Object* object)
    { return hasShapes ? object->GetComponent<Engine::Components::UIShape>() : nullptr; };
    const auto boxOf = [](const Engine::Model::UIRect& rect, const Engine::Components::UIShape* shape)
    { return shape ? ShapeBox(rect, *shape) : ShapeBox(rect); };
    // For the boxes and texts of an object that follow: the nearest parent that clips its children to round corners. True
    // when there is one; then they are drawn as shapes, also without a UIShape of their own.
    ShapeBox roundClip{ Engine::Model::UIRect{} };
    const auto useRoundClip = [&](const Engine::Core::Object* object)
    {
        t_roundClip = nullptr;
        for (const Engine::Core::Object* parent = hasShapes && object ? object->Parent : nullptr; parent; parent = parent->Parent)
        {
            const auto* shape = parent->GetComponent<Engine::Components::UIShape>();
            const auto* layout = shape && shape->cornerRadius > 0.f ? parent->GetComponent<Engine::Components::UIObject>() : nullptr;
            if (!layout || !(layout->clipChildren || parent->GetComponent<Engine::Components::UIScrollView>())) continue;
            roundClip = ShapeBox(layout->GetComputedRect(), *shape);
            t_roundClip = &roundClip;
            return true;
        }
        return false;
    };
    const auto addShape = [&](const ShapeBox& box, Engine::Model::UIRect part, const Engine::Model::UIRect& clip,
        const glm::vec4& color, float border, float softness, const glm::vec2& canvasSize,
        const glm::vec4& hole = { 0.f, 0.f, -1.f, 0.f })
    {
        float x0 = part.x, y0 = part.y, x1 = part.x + part.width, y1 = part.y + part.height;
        float u0 = 0.f, v0 = 0.f, u1 = 1.f, v1 = 1.f;
        if (color.a <= 0.f || !ClipQuad(x0, y0, x1, y1, u0, v0, u1, v1, clip)) return;
        const uint32_t first = static_cast<uint32_t>(shapeVertices.size());
        AddShape(shapeVertices, box, x0, y0, x1, y1, 0.f, 0.f, 1.f, 1.f, color, border, softness, canvasSize, hole);
        AppendSegment(segments, whiteTexture, first, 6, false, true);
    };
    // An object with two boxes (a UIImage under a UIButton) has one shadow, under the first, and one border, on the last.
    const auto addBoxShadow = [&](const Engine::Components::UIShape& shape, const ShapeBox& caster,
        const Engine::Model::UIRect& clip, const glm::vec2& canvasSize)
    {
        if (shape.shadowSize <= 0.f) return;
        ShapeBox box = caster;
        box.bottomTint = glm::vec3(1.f);
        box.rect.x += shape.shadowOffset.x;
        box.rect.y += shape.shadowOffset.y;
        const float size = shape.shadowSize;
        const Engine::Model::UIRect part{ box.rect.x - size, box.rect.y - size, box.rect.width + 2.f * size,
            box.rect.height + 2.f * size };
        // A soft shadow's corners are rounder than its box's.
        box.radius = std::min(box.radius + size * 0.5f, std::min(box.rect.width, box.rect.height) * 0.5f);
        box.corners = 15.f;
        addShape(box, part, clip, glm::vec4(shape.shadowColor, std::clamp(shape.shadowAlpha, 0.f, 1.f)), 0.f, size, canvasSize,
            { -shape.shadowOffset.x, -shape.shadowOffset.y, caster.radius, caster.corners });
    };
    const auto addShadow = [&](const Engine::Components::UIShape& shape, const Engine::Model::UIRect& rect,
        const Engine::Model::UIRect& clip, const glm::vec2& canvasSize)
    { addBoxShadow(shape, ShapeBox(rect, shape), clip, canvasSize); };
    const auto addBoxBorder = [&](const Engine::Components::UIShape& shape, ShapeBox box,
        const Engine::Model::UIRect& clip, const glm::vec2& canvasSize)
    {
        if (shape.borderWidth <= 0.f) return;
        box.bottomTint = glm::vec3(1.f);
        addShape(box, box.rect, clip, glm::vec4(shape.borderColor, std::clamp(shape.borderAlpha, 0.f, 1.f)), shape.borderWidth,
            0.f, canvasSize);
    };
    const auto addBorder = [&](const Engine::Components::UIShape& shape, const Engine::Model::UIRect& rect,
        const Engine::Model::UIRect& clip, const glm::vec2& canvasSize)
    { addBoxBorder(shape, ShapeBox(rect, shape), clip, canvasSize); };
    constexpr Engine::Model::UIRect everywhere{ -1e6f, -1e6f, 2e6f, 2e6f };
    const bool hasOptions = whiteTexture && (!scene.GetComponents<Engine::Components::UIList>().empty() ||
        !scene.GetComponents<Engine::Components::UIDropdown>().empty());

    if (m_impl->whiteTexture)
    {
        // Images are backgrounds in the retained UI stack: they render before
        // button state overlays and text while respecting the computed rect
        // and parent clip from UIObject.
        for (auto* image : scene.GetComponents<Engine::Components::UIImage>())
        {
            auto* object=image->Owner;
            if (!object || !object->IsEnabledInHierarchy()) continue;
            auto* layout = object->GetComponent<Engine::Components::UIObject>();
            const bool solidColorImage = image && image->sourcePath.empty();
            if (!layout || !image || !Engine::UI::IsShown(object) ||
                image->fillAmount <= 0.f ||
                (!solidColorImage && !image->Prepare(m_impl->provider)))
                continue;
            const Engine::Components::Texture* texture = image->GetTexture();
            if (!solidColorImage && (!texture || !texture->GetGraphicsTexture() ||
                texture->GetWidth() == 0 || texture->GetHeight() == 0))
                continue;

            Engine::Components::Canvas* canvas = nullptr;
            for (Engine::Core::Object* current = object; current; current = current->Parent)
            {
                canvas = current->GetComponent<Engine::Components::Canvas>();
                if (canvas) break;
            }
            if (!canvas) continue;
            const glm::vec2 canvasSize = useCanvas(canvas);
            t_layer = layout->GetComputedLayer();

            const Engine::Model::UIRect& rect = layout->GetComputedRect();
            if (rect.width <= 0.f || rect.height <= 0.f) continue;
            float x0 = rect.x, y0 = rect.y;
            float x1 = rect.x + rect.width, y1 = rect.y + rect.height;
            float u0 = 0.f, v0 = 0.f, u1 = 1.f, v1 = 1.f;
            std::string fit = image->fitMode;
            std::transform(fit.begin(), fit.end(), fit.begin(),
                [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
            // Atlas: the part of the image drawn (UIImage source rect), in pixels and in the texture's 0..1.
            const glm::vec2 imageSize = solidColorImage ? glm::vec2(1.f)
                : glm::vec2(static_cast<float>(texture->GetWidth()), static_cast<float>(texture->GetHeight()));
            glm::vec4 source(0.f, 0.f, imageSize);
            if (!solidColorImage && image->sourceWidth > 0.f && image->sourceHeight > 0.f)
                source = glm::vec4(image->sourceX, image->sourceY,
                    std::min(image->sourceWidth, imageSize.x), std::min(image->sourceHeight, imageSize.y));
            const float sourceAspect = source.z / std::max(source.w, 1e-4f);
            const float targetAspect = rect.height > 0.f ? rect.width / rect.height : sourceAspect;
            if (fit == "contain")
            {
                if (sourceAspect > targetAspect)
                {
                    const float height = rect.width / sourceAspect;
                    y0 += (rect.height - height) * 0.5f;
                    y1 = y0 + height;
                }
                else
                {
                    const float width = rect.height * sourceAspect;
                    x0 += (rect.width - width) * 0.5f;
                    x1 = x0 + width;
                }
            }
            else if (fit == "cover")
            {
                if (sourceAspect > targetAspect)
                {
                    const float visible = targetAspect / sourceAspect;
                    u0 = (1.f - visible) * 0.5f;
                    u1 = u0 + visible;
                }
                else
                {
                    const float visible = sourceAspect / targetAspect;
                    v0 = (1.f - visible) * 0.5f;
                    v1 = v0 + visible;
                }
            }
            else if (fit == "native" || fit == "none")
            {
                const float width = source.z;
                const float height = source.w;
                x0 += (rect.width - width) * 0.5f;
                y0 += (rect.height - height) * 0.5f;
                x1 = x0 + width;
                y1 = y0 + height;
            }

            const glm::vec2 uvStart = glm::vec2(source.x, source.y) / imageSize;
            const glm::vec2 uvSize = glm::vec2(source.z, source.w) / imageSize;
            const glm::vec4 imageColor(image->color, std::clamp(image->alpha, 0.f, 1.f));
            const Engine::Components::UIShape* shape = shapeOf(object);
            const bool shaped = useRoundClip(object) || shape;
            const Engine::Model::UIRect box{ x0, y0, x1 - x0, y1 - y0 };
            const bool ownBorder = shape && !object->GetComponent<Engine::Components::UIButton>() &&
                !object->GetComponent<Engine::Components::UILineGraph>();
            if (shape) addShadow(*shape, box, layout->GetComputedClipRect(), canvasSize);
            const float nearest = !solidColorImage && image->filter == "Nearest" ? Engine::UI::NearestUvOffset : 0.f;
            // 9-slice: borders keep their size (shrinking together when they do not fit), the middle stretches.
            if (!solidColorImage && image->Sliced())
            {
                const glm::vec4 border = glm::vec4(image->sliceLeft, image->sliceTop, image->sliceRight, image->sliceBottom);
                glm::vec4 drawn = border * std::max(image->sliceScale, 0.f);
                const float shrinkX = std::min(1.f, (x1 - x0) / std::max(drawn.x + drawn.z, 1e-4f));
                const float shrinkY = std::min(1.f, (y1 - y0) / std::max(drawn.y + drawn.w, 1e-4f));
                drawn *= glm::vec4(shrinkX, shrinkY, shrinkX, shrinkY);
                const float xs[4] = { x0, x0 + drawn.x, x1 - drawn.z, x1 };
                const float ys[4] = { y0, y0 + drawn.y, y1 - drawn.w, y1 };
                const float us[4] = { uvStart.x, uvStart.x + border.x / imageSize.x,
                    uvStart.x + uvSize.x - border.z / imageSize.x, uvStart.x + uvSize.x };
                const float vs[4] = { uvStart.y, uvStart.y + border.y / imageSize.y,
                    uvStart.y + uvSize.y - border.w / imageSize.y, uvStart.y + uvSize.y };
                const uint32_t first = static_cast<uint32_t>(shaped ? shapeVertices.size() : vertices.size());
                for (int row = 0; row < 3; ++row)
                    for (int column = 0; column < 3; ++column)
                    {
                        float qx0 = xs[column], qy0 = ys[row], qx1 = xs[column + 1], qy1 = ys[row + 1];
                        float qu0 = us[column], qv0 = vs[row], qu1 = us[column + 1], qv1 = vs[row + 1];
                        if (qx1 - qx0 <= 0.f || qy1 - qy0 <= 0.f) continue;
                        if (!ClipQuad(qx0, qy0, qx1, qy1, qu0, qv0, qu1, qv1, layout->GetComputedClipRect())) continue;
                        qu0 += nearest; qv0 += nearest; qu1 += nearest; qv1 += nearest;
                        if (shaped) AddShape(shapeVertices, boxOf(box, shape), qx0, qy0, qx1, qy1, qu0, qv0, qu1, qv1,
                            imageColor, 0.f, 0.f, canvasSize);
                        else AddQuad(vertices, qx0, qy0, qx1, qy1, qu0, qv0, qu1, qv1, imageColor, canvasSize);
                    }
                const uint32_t count = static_cast<uint32_t>(shaped ? shapeVertices.size() : vertices.size()) - first;
                if (texture) Engine::Components::Texture::RequestGraphicsFootprint(texture->GetGraphicsTexture(),
                    std::numeric_limits<float>::infinity());
                AppendSegment(segments, texture->GetGraphicsTextureOwner(), first, count, false, shaped);
                if (ownBorder) addBorder(*shape, box, layout->GetComputedClipRect(), canvasSize);
                continue;
            }
            const float amount = std::clamp(image->fillAmount, 0.f, 1.f);
            std::string direction = image->fillDirection;
            std::transform(direction.begin(), direction.end(), direction.begin(),
                [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
            if (direction == "righttoleft")
            {
                x0 = x1 - (x1 - x0) * amount;
                u0 = u1 - (u1 - u0) * amount;
            }
            else if (direction == "toptobottom")
            {
                y1 = y0 + (y1 - y0) * amount;
                v1 = v0 + (v1 - v0) * amount;
            }
            else if (direction == "bottomtotop")
            {
                y0 = y1 - (y1 - y0) * amount;
                v0 = v1 - (v1 - v0) * amount;
            }
            else
            {
                x1 = x0 + (x1 - x0) * amount;
                u1 = u0 + (u1 - u0) * amount;
            }
            // Into the source rect (the fit and fill above work in 0..1 of it).
            u0 = uvStart.x + u0 * uvSize.x; u1 = uvStart.x + u1 * uvSize.x;
            v0 = uvStart.y + v0 * uvSize.y; v1 = uvStart.y + v1 * uvSize.y;
            if (image->flipX) std::swap(u0, u1);
            if (image->flipY) std::swap(v0, v1);
            if (!ClipQuad(x0, y0, x1, y1, u0, v0, u1, v1,
                layout->GetComputedClipRect()))
            {
                // Its filled part is scrolled out of view; the border may not be.
                if (ownBorder) addBorder(*shape, box, layout->GetComputedClipRect(), canvasSize);
                continue;
            }

            const uint32_t first = static_cast<uint32_t>(shaped ? shapeVertices.size() : vertices.size());
            // Retained canvases may have nested transforms and external target
            // scaling. Preserve UI detail until that mapping supplies derivatives.
            if(texture) Engine::Components::Texture::RequestGraphicsFootprint(texture->GetGraphicsTexture(),
                std::numeric_limits<float>::infinity());
            u0 += nearest; v0 += nearest; u1 += nearest; v1 += nearest;
            if (shaped) AddShape(shapeVertices, boxOf(box, shape), x0, y0, x1, y1, u0, v0, u1, v1, imageColor, 0.f, 0.f,
                canvasSize);
            else AddQuad(vertices, x0, y0, x1, y1, u0, v0, u1, v1, imageColor, canvasSize);
            // The list holds the texture: a streaming swap or an unload
            // before the replay leaves the recorded one alive.
            AppendSegment(segments, solidColorImage ? whiteTexture : texture->GetGraphicsTextureOwner(),
                first, 6, false, shaped);
            if (ownBorder) addBorder(*shape, box, layout->GetComputedClipRect(), canvasSize);
        }

        // Line graphs: background, guides and one polyline per series, all
        // solid colour (white texture), drawn over images, under buttons/text.
        t_roundClip = nullptr;      // graphs are not clipped
        for (auto* graph : scene.GetComponents<Engine::Components::UILineGraph>())
        {
            auto* object = graph ? graph->Owner : nullptr;
            if (!object || !object->IsEnabledInHierarchy()) continue;
            auto* layout = object->GetComponent<Engine::Components::UIObject>();
            if (!layout || !Engine::UI::IsShown(object)) continue;
            Engine::Components::Canvas* canvas = nullptr;
            for (Engine::Core::Object* current = object; current; current = current->Parent)
                if ((canvas = current->GetComponent<Engine::Components::Canvas>())) break;
            if (!canvas) continue;
            const glm::vec2 canvasSize = useCanvas(canvas);
            t_layer = layout->GetComputedLayer();
            const Engine::Model::UIRect& rect = layout->GetComputedRect();
            if (rect.width <= 2.f || rect.height <= 2.f) continue;
            const auto view = graph->Snapshot();
            const uint32_t first = static_cast<uint32_t>(vertices.size());
            const Engine::Components::UIShape* shape = shapeOf(object);
            const glm::vec4 background(graph->backgroundColor, graph->backgroundAlpha);
            if (shape)
            {
                if (!object->GetComponent<Engine::Components::UIImage>()) addShadow(*shape, rect, everywhere, canvasSize);
                addShape(ShapeBox(rect, *shape), rect, everywhere, background, 0.f, 0.f, canvasSize);
            }
            else AddQuad(vertices, rect.x, rect.y, rect.x + rect.width, rect.y + rect.height, 0.f, 0.f, 1.f, 1.f,
                background, canvasSize);
            const float range = std::max(view.maximum - view.minimum, 1e-3f);
            const auto toY = [&](float value) {
                return rect.y + rect.height * (1.f - std::clamp((value - view.minimum) / range, 0.f, 1.f));
            };
            for (const float guide : view.guides)
                if (guide > view.minimum && guide < view.maximum)
                    AddLine(vertices, {rect.x, toY(guide)}, {rect.x + rect.width, toY(guide)}, 1.f,
                        glm::vec4(graph->guideColor, graph->guideAlpha), canvasSize);
            for (const auto& series : view.series)
            {
                const size_t count = series.values.size();
                if (count < 2) continue;
                const float step = rect.width / float(count - 1);
                const glm::vec4 color(series.color, 1.f);
                for (size_t i = 1; i < count; ++i)
                {
                    const float a = series.values[i - 1], b = series.values[i];
                    if (!std::isfinite(a) || !std::isfinite(b)) continue;
                    AddLine(vertices, {rect.x + step * float(i - 1), toY(a)}, {rect.x + step * float(i), toY(b)},
                        graph->lineWidth, color, canvasSize);
                }
            }
            AppendSegment(segments, whiteTexture, first, static_cast<uint32_t>(vertices.size()) - first, false);
            if (shape) addBorder(*shape, rect, everywhere, canvasSize);
        }

        // Of the buttons and sliders, a run at a time: a box with a UIShape comes between.
        uint32_t firstButtonVertex = static_cast<uint32_t>(vertices.size());
        const auto endRun = [&]()
        {
            const uint32_t end = static_cast<uint32_t>(vertices.size());
            AppendSegment(segments, whiteTexture, firstButtonVertex, end - firstButtonVertex, false);
            firstButtonVertex = end;
        };
        const auto useLayer = [&](const Engine::Components::UIObject& layout)
        {
            if (layout.GetComputedLayer() == t_layer) return;
            endRun();
            t_layer = layout.GetComputedLayer();
        };
        Engine::UI::UIFocus& focus = Engine::UI::UIFocus::For(scene);
        std::unordered_map<const Engine::Components::UIButton*, glm::vec3> chosenTabs;
        for (const auto* tabs : scene.GetComponents<Engine::Components::UITabs>())
        {
            const auto all = tabs->Tabs();
            if (tabs->selected >= 0 && tabs->selected < static_cast<int>(all.size()))
                chosenTabs[all[static_cast<size_t>(tabs->selected)]] = tabs->selectedColor;
        }
        for (auto* button : scene.GetComponents<Engine::Components::UIButton>())
        {
            auto* object=button->Owner;
            if (!object || !object->IsEnabledInHierarchy())
                continue;
            auto* layout = object->GetComponent<Engine::Components::UIObject>();
            if (!layout || !button || !Engine::UI::IsShown(object))
                continue;

            Engine::Components::Canvas* canvas = nullptr;
            for (Engine::Core::Object* current = object; current; current = current->Parent)
            {
                canvas = current->GetComponent<Engine::Components::Canvas>();
                if (canvas)
                    break;
            }
            if (!canvas)
                continue;

            const glm::vec2 canvasSize = useCanvas(canvas);
            useLayer(*layout);

            const Engine::Model::UIRect& rect = layout->GetComputedRect();
            const Engine::Model::UIRect& clip = layout->GetComputedClipRect();
            bool hovered = false;
            glm::vec2 mousePosition(-1e9f);
            if (hasMousePosition && t_mapping && t_mapping->PointerToCanvas(
                mouseClientPosition / glm::max(mouseClientSize, glm::vec2(1.f)), mousePosition))
            {
                if (updateInteraction && rect.width > 0.f && rect.height > 0.f)
                    button->SetPointerPosition({(mousePosition.x - rect.x) / rect.width,
                        (mousePosition.y - rect.y) / rect.height});
                hovered = mousePosition.x >= rect.x && mousePosition.x <= rect.x + rect.width &&
                    mousePosition.y >= rect.y && mousePosition.y <= rect.y + rect.height &&
                    mousePosition.x >= clip.x && mousePosition.x <= clip.x + clip.width &&
                    mousePosition.y >= clip.y && mousePosition.y <= clip.y + clip.height;
            }
            if (updateInteraction)
                button->UpdateInteraction(hovered, mouseDown);

            const bool focused = focus.OutlineVisible() && focus.Focused() == object;
            // A list's rows show the pointer, not its box.
            const bool isList = hasOptions && object->GetComponent<Engine::Components::UIList>();
            glm::vec3 rgb = !button->interactable
                ? button->disabledColor
                : isList ? button->normalColor
                : (button->IsPressed()
                    ? button->pressedColor
                    : (button->IsHovered() || focused ? button->hoverColor : button->normalColor));
            if (const auto chosen = chosenTabs.find(button); chosen != chosenTabs.end() && button->interactable) rgb = chosen->second;
            const glm::vec4 color(rgb, std::clamp(button->alpha, 0.f, 1.f));
            const Engine::Components::UIShape* shape = shapeOf(object);
            if (useRoundClip(object) || shape)
            {
                endRun();
                if (shape && !object->GetComponent<Engine::Components::UIImage>()) addShadow(*shape, rect, clip, canvasSize);
                addShape(boxOf(rect, shape), rect, clip, color, 0.f, 0.f, canvasSize);
                // Over a slider's fill and a list's rows instead.
                if (shape && !isList && !object->GetComponent<Engine::Components::UISlider>()) addBorder(*shape, rect, clip, canvasSize);
                continue;
            }

            float x0 = rect.x;
            float y0 = rect.y;
            float x1 = rect.x + rect.width;
            float y1 = rect.y + rect.height;
            float u0 = 0.f;
            float v0 = 0.f;
            float u1 = 1.f;
            float v1 = 1.f;
            if (!ClipQuad(x0, y0, x1, y1, u0, v0, u1, v1, clip))
                continue;
            AddQuad(vertices, x0, y0, x1, y1, u0, v0, u1, v1, color, canvasSize);
        }

        // Sliders over their button (the track): the filled part and the handle.
        for (auto* slider : scene.GetComponents<Engine::Components::UISlider>())
        {
            auto* object = slider ? slider->Owner : nullptr;
            if (!object || !object->IsEnabledInHierarchy()) continue;
            auto* layout = object->GetComponent<Engine::Components::UIObject>();
            auto* button = object->GetComponent<Engine::Components::UIButton>();
            if (!layout || !Engine::UI::IsShown(object) || !button) continue;
            const glm::vec2 canvasSize = useCanvas(Engine::UI::FindCanvas(object));
            useLayer(*layout);
            const Engine::Model::UIRect& rect = layout->GetComputedRect();
            const Engine::Model::UIRect& clip = layout->GetComputedClipRect();
            const float amount = slider->Normalized();
            const float alpha = std::clamp(button->alpha, 0.f, 1.f);
            float x0 = rect.x, y0 = rect.y, x1 = rect.x + rect.width, y1 = rect.y + rect.height;
            float hx0 = x0, hy0 = y0, hx1 = x1, hy1 = y1;
            const float handle = std::max(slider->handleSize, 0.f);
            if (slider->direction == "RightToLeft")
            { x0 = x1 - rect.width * amount; hx0 = x0 - handle * .5f; hx1 = x0 + handle * .5f; }
            else if (slider->direction == "BottomToTop")
            { y0 = y1 - rect.height * amount; hy0 = y0 - handle * .5f; hy1 = y0 + handle * .5f; }
            else if (slider->direction == "TopToBottom")
            { y1 = y0 + rect.height * amount; hy0 = y1 - handle * .5f; hy1 = y1 + handle * .5f; }
            else
            { x1 = x0 + rect.width * amount; hx0 = x1 - handle * .5f; hx1 = x1 + handle * .5f; }
            const Engine::Components::UIShape* shape = shapeOf(object);
            if (useRoundClip(object) || shape)
            {
                endRun();
                // The filled part of the track's own shape, and a handle as round as the track.
                addShape(boxOf(rect, shape), { x0, y0, x1 - x0, y1 - y0 }, clip, glm::vec4(slider->fillColor, alpha), 0.f,
                    0.f, canvasSize);
                if (shape) addBorder(*shape, rect, clip, canvasSize);
                const Engine::Model::UIRect handleRect{ hx0, hy0, hx1 - hx0, hy1 - hy0 };
                ShapeBox handleBox = boxOf(handleRect, shape);
                handleBox.corners = 15.f;
                if (handle > 0.f) addShape(handleBox, handleRect, clip, glm::vec4(slider->handleColor, alpha), 0.f, 0.f, canvasSize);
                continue;
            }
            float u0 = 0.f, v0 = 0.f, u1 = 1.f, v1 = 1.f;
            if (amount > 0.f && ClipQuad(x0, y0, x1, y1, u0, v0, u1, v1, clip))
                AddQuad(vertices, x0, y0, x1, y1, u0, v0, u1, v1, glm::vec4(slider->fillColor, alpha), canvasSize);
            u0 = 0.f; v0 = 0.f; u1 = 1.f; v1 = 1.f;
            if (handle > 0.f && ClipQuad(hx0, hy0, hx1, hy1, u0, v0, u1, v1, clip))
                AddQuad(vertices, hx0, hy0, hx1, hy1, u0, v0, u1, v1, glm::vec4(slider->handleColor, alpha), canvasSize);
        }
        t_roundClip = nullptr;
        // The keyboard/gamepad focus: a frame round the focused widget, in its canvas's Focus Color.
        if (focus.OutlineVisible())
            if (auto* layout = focus.Focused()->GetComponent<Engine::Components::UIObject>())
                if (Engine::Components::Canvas* canvas = Engine::UI::FindCanvas(focus.Focused()))
                {
                    const glm::vec2 canvasSize = useCanvas(canvas);
                    useLayer(*layout);
                    const auto& rect = layout->GetComputedRect();
                    if (const Engine::Components::UIShape* shape = shapeOf(focus.Focused()))
                    {
                        endRun();
                        ShapeBox box(rect, *shape);
                        box.bottomTint = glm::vec3(1.f);
                        box.Grow(3.f);
                        addShape(box, box.rect, everywhere, glm::vec4(canvas->focusColor, 1.f), 3.f, 0.f, canvasSize);
                    }
                    else AddFrame(vertices, { rect.x - 3.f, rect.y - 3.f, rect.width + 6.f, rect.height + 6.f }, 3.f,
                        glm::vec4(canvas->focusColor, 1.f), canvasSize);
                }

        endRun();
    }

    const auto textScale = [&](const Engine::Model::UITextLayout& item)
    {
        const auto mapping = m_impl->mappings.find(Engine::UI::FindCanvas(item.layout ? item.layout->Owner : nullptr));
        t_mapping = mapping == m_impl->mappings.end() ? nullptr : &mapping->second;
        return t_mapping && t_mapping->world ? t_mapping->pixelsPerUnit
            : viewportPixelHeight > 0.f && item.canvasSize.y > 0.f ? viewportPixelHeight / item.canvasSize.y : 1.f;
    };
    // Characters past ASCII that no atlas has yet: all texts of a font size at once, so its atlas is made again only once.
    std::unordered_map<FontAtlas*, std::pair<const std::string*, std::vector<uint32_t>>> newCharacters;
    const auto collectCharacters = [&](const Engine::Model::UITextLayout& item, const std::string& text)
    {
        if (std::none_of(text.begin(), text.end(), [](char value) { return static_cast<unsigned char>(value) >= 0x80; })) return;
        FontAtlas* atlas = m_impl->GetAtlas(item.text->fontPath, std::max(1.f, item.text->fontSize) * textScale(item));
        if (!atlas) return;
        for (size_t offset = 0; offset < text.size();)
            if (const uint32_t character = Engine::UiKit::DecodeUtf8(text, offset);
                character > kLastGlyph && !atlas->more.count(character))
            {
                auto& [font, characters] = newCharacters[atlas];
                font = &item.text->fontPath;
                characters.push_back(character);
            }
    };
    // A list's or drop-down's rows are in the font of the text on the same object.
    struct Options
    {
        Engine::Components::UIList* list = nullptr;
        Engine::Components::UIDropdown* dropdown = nullptr;
    };
    const auto optionsOf = [&](const Engine::Model::UITextLayout& item)
    {
        Options found;
        if (!hasOptions || !item.layout->Owner) return found;
        found.list = item.layout->Owner->GetComponent<Engine::Components::UIList>();
        if (!found.list) found.dropdown = item.layout->Owner->GetComponent<Engine::Components::UIDropdown>();
        return found;
    };
    for (const Engine::Model::UITextLayout& item : items)
    {
        if (!item.layout || !item.text) continue;
        collectCharacters(item, item.text->text);
        const Options options = optionsOf(item);
        if (options.list) collectCharacters(item, options.list->items);
        if (options.dropdown) collectCharacters(item, options.dropdown->items + options.dropdown->placeholder);
    }
    for (const auto& [atlas, wanted] : newCharacters) m_impl->AddGlyphs(*wanted.first, *atlas, wanted.second);

    // `row`: one line in the middle of `rect`, cut off with "..." where it is too long.
    const auto drawText = [&](const Engine::Model::UITextLayout& item, const std::string& text, const Engine::Model::UIRect& rect,
        Engine::Model::UIRect clip, const glm::vec3& textColor, bool row)
    {
        if (text.empty()) return;
        // Rasterize at the size the text covers in target pixels, not in
        // canvas units: a 1080-unit canvas atlas was stretched by bilinear
        // filtering on larger targets and squeezed on smaller ones (blurry
        // text). Glyph origins snap to the pixel grid below.
        const float pixelsPerUnit = textScale(item);
        const auto snap = [pixelsPerUnit](float value)
        { return std::round(value * pixelsPerUnit) / pixelsPerUnit; };
        FontAtlas* atlas = m_impl->GetAtlas(
            item.text->fontPath, std::max(1.f, item.text->fontSize) * pixelsPerUnit);
        if (!atlas) return;
        // Canvas units per atlas pixel.
        const float scale = std::max(1.f, item.text->fontSize) /
            atlas->pixelHeight;
        const std::string& overflow = item.text->overflow;
        const bool cut = row || overflow != "Visible";
        if (cut) clip = Intersect(clip, rect);
        std::vector<std::string> lines = Engine::UI::WrapText(text, item.text->wordWrap && !row, rect.width,
            [&](const std::string& value) { return Measure(value, *atlas, scale); });
        const float lineHeight = atlas->lineHeight * scale * std::max(0.1f, item.text->lineSpacing);
        const auto shorten = [&](std::string& line)
        {
            while (!line.empty() && Measure(line + "...", *atlas, scale) > rect.width) Engine::UI::RemoveLastCharacter(line);
            line += "...";
        };
        if (row)
        {
            lines.resize(1);
            if (Measure(lines[0], *atlas, scale) > rect.width) shorten(lines[0]);
        }
        else if (cut)
        {
            const std::size_t maximumLines = static_cast<std::size_t>(
                std::max(0.f, std::floor(rect.height / std::max(1.f, lineHeight))));
            if (lines.size() > maximumLines)
            {
                lines.resize(maximumLines);
                if (overflow == "Ellipsis" && !lines.empty()) shorten(lines.back());
            }
        }
        const float blockHeight = lines.size() * lineHeight;
        float top = rect.y;
        if (row || item.text->verticalAlignment == "Center") top += (rect.height - blockHeight) * 0.5f;
        else if (item.text->verticalAlignment == "Bottom") top += rect.height - blockHeight;
        const glm::vec4 color(textColor, std::clamp(item.text->alpha, 0.f, 1.f));
        // In a parent with round corners as shapes, which can be clipped to them.
        const bool shaped = t_roundClip != nullptr;
        ShapeBox glyphBox(rect);
        glyphBox.radius = -1.f;
        const uint32_t firstVertex = static_cast<uint32_t>(shaped ? shapeVertices.size() : vertices.size());
        for (std::size_t lineIndex = 0; lineIndex < lines.size(); ++lineIndex)
        {
            const float lineWidth = Measure(lines[lineIndex], *atlas, scale);
            float cursor = rect.x;
            if (item.text->horizontalAlignment == "Center") cursor += (rect.width - lineWidth) * 0.5f;
            else if (item.text->horizontalAlignment == "Right") cursor += rect.width - lineWidth;
            const float baseline = snap(top + lineIndex * lineHeight + atlas->ascent * scale);
            int previous = -1;
            for (size_t offset = 0; offset < lines[lineIndex].size();)
            {
                uint32_t codepoint = Engine::UiKit::DecodeUtf8(lines[lineIndex], offset);
                const Glyph& glyph = atlas->Find(codepoint);
                if (previous >= 0)
                    cursor += atlas->Kerning(previous, static_cast<int>(codepoint)) * scale;
                float x0 = snap(cursor + glyph.xOffset * scale);
                float y0 = snap(baseline + glyph.yOffset * scale);
                float x1 = x0 + glyph.width * scale;
                float y1 = y0 + glyph.height * scale;
                float u0 = glyph.u0, v0 = glyph.v0, u1 = glyph.u1, v1 = glyph.v1;
                if (!cut || ClipQuad(x0, y0, x1, y1, u0, v0, u1, v1, clip))
                {
                    if (shaped) AddShape(shapeVertices, glyphBox, x0, y0, x1, y1, u0, v0, u1, v1, color, 0.f, 0.f, item.canvasSize);
                    else AddQuad(vertices, x0, y0, x1, y1, u0, v0, u1, v1, color, item.canvasSize);
                }
                cursor += glyph.advance * scale;
                previous = static_cast<int>(codepoint);
            }
        }
        const uint32_t count = static_cast<uint32_t>(shaped ? shapeVertices.size() : vertices.size()) - firstVertex;
        if (count) AppendSegment(segments, atlas->texture, firstVertex, count, !shaped, shaped);
    };

    const auto fill = [&](const Engine::Model::UIRect& rect, const Engine::Model::UIRect& clip, const glm::vec4& color,
        const glm::vec2& canvasSize)
    {
        if (hasShapes) { addShape(ShapeBox(rect), rect, clip, color, 0.f, 0.f, canvasSize); return; }
        float x0 = rect.x, y0 = rect.y, x1 = rect.x + rect.width, y1 = rect.y + rect.height;
        float u0 = 0.f, v0 = 0.f, u1 = 1.f, v1 = 1.f;
        if (color.a <= 0.f || !ClipQuad(x0, y0, x1, y1, u0, v0, u1, v1, clip)) return;
        const uint32_t first = static_cast<uint32_t>(vertices.size());
        AddQuad(vertices, x0, y0, x1, y1, u0, v0, u1, v1, color, canvasSize);
        AppendSegment(segments, whiteTexture, first, 6, false);
    };
    // The rows of a list, or of an open drop-down list, in `area`.
    const auto drawRows = [&](Engine::Components::UIOptions& options, const Engine::Model::UITextLayout& item,
        const Engine::Model::UIRect& area, Engine::Model::UIRect clip)
    {
        options.SettleScroll(area.height);
        clip = Intersect(clip, area);
        const auto& texts = options.Items();
        const float height = std::max(options.rowHeight, 1.f);
        const int first = std::max(static_cast<int>(options.Scroll() / height), 0);
        const int last = std::min(static_cast<int>((options.Scroll() + area.height) / height), static_cast<int>(texts.size()) - 1);
        const auto rowRect = [&](int row)
        { return Engine::Model::UIRect{ area.x, area.y + static_cast<float>(row) * height - options.Scroll(), area.width, height }; };
        for (int row = first; row <= last; ++row)
        {
            if (row == options.selected) fill(rowRect(row), clip, glm::vec4(options.selectedColor, options.selectedAlpha), item.canvasSize);
            if (row == options.HoveredRow()) fill(rowRect(row), clip, glm::vec4(options.hoverColor, options.hoverAlpha), item.canvasSize);
        }
        for (int row = first; row <= last; ++row)
        {
            Engine::Model::UIRect rect = rowRect(row);
            rect.x += options.rowPadding;
            rect.width = std::max(0.f, rect.width - 2.f * options.rowPadding);
            drawText(item, texts[static_cast<size_t>(row)], rect, clip,
                row == options.selected ? options.selectedTextColor : item.text->color, true);
        }
        // How much of it shows, and where.
        const float all = height * static_cast<float>(texts.size());
        if (all <= area.height + 0.5f) return;
        const float bar = std::max(area.height * area.height / all, 12.f);
        const float barTop = area.y + (area.height - bar) * options.Scroll() / (all - area.height);
        fill({ area.x + area.width - 7.f, barTop + 3.f, 4.f, bar - 6.f }, clip, glm::vec4(item.text->color, 0.4f), item.canvasSize);
    };

    const Engine::Model::UITextLayout* openDropdown = nullptr;
    for (const Engine::Model::UITextLayout& item : items)
    {
        if (!item.layout || !item.text) continue;
        textScale(item);                // the canvas it is in, for the boxes
        t_layer = item.layout->GetComputedLayer();
        useRoundClip(item.layout->Owner);
        const Engine::Model::UIRect& clip = item.layout->GetComputedClipRect();
        const Options options = optionsOf(item);
        if (options.list)
        {
            const Engine::Model::UIRect& rect = item.layout->GetComputedRect();
            const Engine::Components::UIShape* shape = shapeOf(item.layout->Owner);
            const ShapeBox box = boxOf(rect, shape);
            const ShapeBox* outer = t_roundClip;
            if (shape) t_roundClip = &box;
            drawRows(*options.list, item, rect, clip);
            t_roundClip = outer;
            if (shape) addBorder(*shape, rect, clip, item.canvasSize);
            continue;
        }
        Engine::Model::UIRect rect = item.layout->GetComputedRect();
        // A text field's text keeps the padding of its box.
        const Engine::Components::UIObject& box = *item.layout;
        if ((box.paddingLeft != 0.f || box.paddingRight != 0.f || box.paddingTop != 0.f || box.paddingBottom != 0.f) &&
            box.Owner && box.Owner->GetComponent<Engine::Components::UITextField>())
            rect = { rect.x + box.paddingLeft, rect.y + box.paddingTop, std::max(0.f, rect.width - box.paddingLeft - box.paddingRight),
                std::max(0.f, rect.height - box.paddingTop - box.paddingBottom) };
        if (options.dropdown)
        {
            const float arrow = std::min(rect.height * 0.16f, 9.f), padding = options.dropdown->rowPadding;
            const glm::vec2 middle(rect.x + rect.width - padding - arrow, rect.y + rect.height * 0.5f);
            const float tip = options.dropdown->IsOpen() ? -arrow * 0.5f : arrow * 0.5f;
            const glm::vec4 color(options.dropdown->arrowColor, 1.f);
            const uint32_t first = static_cast<uint32_t>(vertices.size());
            if (middle.y >= clip.y && middle.y <= clip.y + clip.height)
            {
                AddLine(vertices, { middle.x - arrow, middle.y - tip }, { middle.x, middle.y + tip }, 2.5f, color, item.canvasSize);
                AddLine(vertices, { middle.x, middle.y + tip }, { middle.x + arrow, middle.y - tip }, 2.5f, color, item.canvasSize);
            }
            AppendSegment(segments, whiteTexture, first, static_cast<uint32_t>(vertices.size()) - first, false);
            rect.x += padding;
            rect.width = std::max(0.f, rect.width - 3.f * padding - 2.f * arrow);
            drawText(item, options.dropdown->ShownText(), rect, clip, item.text->color, true);
            if (options.dropdown->IsOpen()) openDropdown = &item;
            continue;
        }
        drawText(item, item.text->text, rect, clip, item.text->color, false);
    }

    // An open drop-down list is over everything.
    if (openDropdown)
    {
        const Engine::Model::UITextLayout& item = *openDropdown;
        textScale(item);
        t_layer = std::numeric_limits<int>::max();
        t_roundClip = nullptr;
        auto& dropdown = *item.layout->Owner->GetComponent<Engine::Components::UIDropdown>();
        const Engine::Model::UIRect area = dropdown.ListRect(item.layout->GetComputedRect(), item.canvasSize);
        const glm::vec4 color(dropdown.listColor, std::clamp(dropdown.listAlpha, 0.f, 1.f));
        if (const Engine::Components::UIShape* shape = shapeOf(item.layout->Owner))
        {
            // Not rounder than half a row: a pill's list is no pill.
            ShapeBox box(area);
            box.radius = std::min({ shape->cornerRadius, dropdown.rowHeight * 0.5f, area.width * 0.5f });
            addBoxShadow(*shape, box, everywhere, item.canvasSize);
            addShape(box, area, everywhere, color, 0.f, 0.f, item.canvasSize);
            t_roundClip = &box;
            drawRows(dropdown, item, area, everywhere);
            t_roundClip = nullptr;
            addBoxBorder(*shape, box, everywhere, item.canvasSize);
        }
        else
        {
            fill(area, everywhere, color, item.canvasSize);
            drawRows(dropdown, item, area, everywhere);
        }
    }
    t_roundClip = nullptr;
    t_mapping = nullptr;
    t_layer = 0;
    if (list->Empty()) return nullptr;
    // One kind of widget after the other so far. Without a Z Order all are in one layer and stay as they are.
    const auto lower = [](const Engine::UI::UIDrawSegment& first, const Engine::UI::UIDrawSegment& second)
    { return first.layer < second.layer; };
    if (!std::is_sorted(segments.begin(), segments.end(), lower)) std::stable_sort(segments.begin(), segments.end(), lower);
    m_impl->lastListVertices = vertices.size();
    m_impl->lastListShapeVertices = shapeVertices.size();
    m_impl->lastListSegments = segments.size();
    return list;
}

void UIRenderer::Replay(Engine::Graphics::IGraphicsContext* context, const Engine::UI::UIDrawList& list,
    bool presentationTarget)
{
    if (!IsReady() || !context || !m_impl->provider || list.Empty()) return;
    if (presentationTarget && !SupportsPresentationTarget()) return;
    // One buffer: the vertices, then those of the shapes.
    const std::size_t vertexBytes = list.vertices.size() * sizeof(UIVertex);
    const std::size_t shapeBytes = list.shapeVertices.size() * sizeof(UIShapeVertex);
    const std::size_t bytes = vertexBytes + shapeBytes;

    std::lock_guard bufferLock(m_impl->bufferMutex);
    auto* commandPacket = dynamic_cast<Engine::Graphics::GraphicsCommandPacket*>(context);
    std::shared_ptr<Engine::Graphics::IGraphicsBuffer> packetVertexBuffer;
    if (commandPacket)
    {
        auto& pool = m_impl->packetVertexBuffers;
        // Free: only this pool holds it (its packet was released after the
        // frame's fence).
        std::shared_ptr<Engine::Graphics::IGraphicsBuffer>* smallFree = nullptr;
        for (auto& candidate : pool)
        {
            if (!candidate || candidate.use_count() != 1) continue;
            if (candidate->GetSize() >= bytes) { packetVertexBuffer = candidate; break; }
            if (!smallFree) smallFree = &candidate;
        }
        if (!packetVertexBuffer)
        {
            std::size_t capacity = 64 * 1024;
            while (capacity < bytes) capacity *= 2;
            packetVertexBuffer = std::shared_ptr<Engine::Graphics::IGraphicsBuffer>(
                m_impl->provider->GetBufferFactory()->CreateBuffer(
                    Engine::Graphics::IGraphicsBuffer::Usage::VertexBuffer,
                    Engine::Graphics::IGraphicsBuffer::AccessMode::Upload, capacity));
            // A free buffer too small for this UI gives its pool slot to the
            // new one: with the pool full of small ones every frame created a
            // buffer nothing reused (~0.8 % of the simulation thread with the
            // performance overlay, 2026-11-28).
            if (packetVertexBuffer && smallFree) *smallFree = packetVertexBuffer;
            else if (packetVertexBuffer && pool.size() < 16) pool.push_back(packetVertexBuffer);
        }
    }
    else if (!m_impl->vertexBuffer || m_impl->vertexCapacity < bytes)
    {
        m_impl->vertexCapacity = std::max<std::size_t>(bytes,
            std::max<std::size_t>(32 * 1024, m_impl->vertexCapacity * 2));
        m_impl->vertexBuffer = m_impl->provider->GetBufferFactory()->CreateBuffer(
            Engine::Graphics::IGraphicsBuffer::Usage::VertexBuffer, Engine::Graphics::IGraphicsBuffer::AccessMode::Upload,
            m_impl->vertexCapacity);
    }
    auto* vertexBuffer = commandPacket ? packetVertexBuffer.get() : m_impl->vertexBuffer.get();
    if (!vertexBuffer) return;
    // Upload memory stays mapped (Map caches the pointer until Unmap).
    if (void* mapped = vertexBuffer->Map())
    {
        if (vertexBytes) std::memcpy(mapped, list.vertices.data(), vertexBytes);
        if (shapeBytes) std::memcpy(static_cast<uint8_t*>(mapped) + vertexBytes, list.shapeVertices.data(), shapeBytes);
        vertexBuffer->FlushMappedWrites(0, bytes);
    }
    else return;

    if (commandPacket)
        commandPacket->RetainBuffer(std::move(packetVertexBuffer));
    const Engine::Graphics::IPipelineState* activePipeline = nullptr;
    int activeShape = -1;
    for (const Engine::UI::UIDrawSegment& segment : list.segments)
    {
        if (activeShape != static_cast<int>(segment.shape))
        {
            activeShape = segment.shape;
            if (segment.shape) context->SetVertexBuffer(0, vertexBuffer, sizeof(UIShapeVertex), vertexBytes);
            else context->SetVertexBuffer(0, vertexBuffer, sizeof(UIVertex));
        }
        const auto& pipeline = segment.shape ? (presentationTarget ? m_impl->outputShapePipeline : m_impl->shapePipeline)
            : segment.font ? (presentationTarget ? m_impl->outputFontPipeline : m_impl->fontPipeline)
            : (presentationTarget ? m_impl->outputImagePipeline : m_impl->imagePipeline);
        if (activePipeline != pipeline.get())
        {
            activePipeline = pipeline.get();
            context->SetPipeline(pipeline.get());
        }
        context->SetTexture(0, segment.texture.get());
        context->DrawInstanced(segment.vertexCount, 1, segment.firstVertex, 0);
    }
}

void UIRenderer::Render(Engine::Rendering::SceneRenderer& renderer,
    Engine::Graphics::IGraphicsContext* context, float viewportAspect, float viewportPixelHeight,
    bool presentationTarget, bool updateInteraction)
{
    if (!IsReady() || !context || !m_impl->provider) return;
    if (presentationTarget && !SupportsPresentationTarget()) return;
    if (const auto list = BuildDrawList(renderer, viewportAspect, viewportPixelHeight, updateInteraction))
        Replay(context, *list, presentationTarget);
}
}
