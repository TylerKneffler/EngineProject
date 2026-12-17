#include "Core/Components/Sprite/Sprite.h"
#include "Core/Components/Sprite/SpriteAnimationManager.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Scene/Object.h"
#include "Core/Inspection/IInspectorUi.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <iterator>
#include <vector>

namespace Engine::Components
{
namespace
{
constexpr const char* Filters[] = { "Smooth", "Nearest" };
constexpr const char* Blends[] = { "Alpha", "Additive", "Multiply", "Premultiplied" };
static_assert(std::size(Blends) == static_cast<size_t>(Sprite::BlendMode::Count));
constexpr const char* DrawModes[] = { "Simple", "Sliced", "Tiled" };

// The value's place in the list; the first for one it does not have.
template<size_t Count> int ChoiceIndex(const std::string& value, const char* const (&choices)[Count])
{
    for (size_t index = 0; index < Count; ++index)
        if (value == choices[index]) return static_cast<int>(index);
    return 0;
}

template<size_t Count> bool DrawChoice(Engine::Core::IInspectorUi& ui, const char* label,
    std::string& value, const char* const (&choices)[Count])
{
    int selected = ChoiceIndex(value, choices);
    if (!ui.Combo(label, &selected, choices, static_cast<int>(Count))) return false;
    value = choices[selected];
    return true;
}

// The smallest mip whose texels never average a frame with its neighbours: the frame's
// edges still fall between texels there.
float LastMipInsideFrame(const Engine::Model::SpriteSheetFrame* frame, glm::vec2 size, glm::vec2 texture)
{
    if (!frame || (frame->x <= 0.f && frame->y <= 0.f && size.x >= texture.x && size.y >= texture.y))
        return 16.f;
    const uint32_t edges = static_cast<uint32_t>(std::max(frame->x, 0.f)) | static_cast<uint32_t>(std::max(frame->y, 0.f)) |
        static_cast<uint32_t>(size.x) | static_cast<uint32_t>(size.y);
    float level = 0.f;
    for (uint32_t bits = edges; bits && !(bits & 1u); bits >>= 1u) ++level;
    return level;
}
}

Sprite::Sprite()
{
    SetTypeName(COMPONENT_TYPE_NAME(Sprite));
    singlecomponent = true;
    RegisterField("image", image);
    RegisterFieldTooltip("image", "An image, or a .spritesheet of which one frame is shown. "
        "Empty: the frame the Sprite Animation Manager plays.");
    RegisterField("sheetAnimation", sheetAnimation);
    RegisterFieldTooltip("sheetAnimation", "Which animation of the sheet the frame is from. Empty: its first.");
    RegisterField("sheetFrame", sheetFrame);
    RegisterField("animationManager", animationManager);
    RegisterField("animationManagerReference", animationManagerReference);
    RegisterField("sortingLayer", sortingLayer);
    RegisterField("pixelsPerUnit", pixelsPerUnit);
    RegisterField("filter", filter);
    RegisterFieldTooltip("filter", "Smooth, or Nearest: hard pixels, for pixel art.");
    RegisterField("blend", blend);
    RegisterFieldTooltip("blend", "Alpha, Additive, Multiply or Premultiplied (the image's colour "
        "already multiplied by its alpha).");
    RegisterField("flipX", flipX);
    RegisterField("flipY", flipY);
    RegisterField("pivotX", pivotX);
    RegisterFieldTooltip("pivotX", "The point of the image at the object's position: 0 left, 1 right.");
    RegisterField("pivotY", pivotY);
    RegisterFieldTooltip("pivotY", "The point of the image at the object's position: 0 bottom, 1 top.");
    RegisterField("drawMode", drawMode);
    RegisterFieldTooltip("drawMode", "Simple: the image's own size. Sliced: Width x Height, the borders keep "
        "their size and the rest stretches. Tiled: the same, but the rest repeats.");
    RegisterField("width", width);
    RegisterField("height", height);
    RegisterField("borderLeft", borderLeft);
    RegisterField("borderTop", borderTop);
    RegisterField("borderRight", borderRight);
    RegisterField("borderBottom", borderBottom);
    RegisterField("tint", tint);
    RegisterField("alpha", alpha);
}

void Sprite::Deserialize(const JsonValue& value)
{
    Component::Deserialize(value);
    pixelsPerUnit = std::max(pixelsPerUnit, 0.01f);
    alpha = std::clamp(alpha, 0.f, 1.f);
    m_animationManager = nullptr;
}

void Sprite::OnAfterDeserialize(IGraphicsProvider* graphicsProvider)
{
    if (graphicsProvider && !DeferGraphicsPreparation(graphicsProvider))
        PrepareGraphicsResources(graphicsProvider);
}

void Sprite::PrepareGraphicsResources(IGraphicsProvider* graphicsProvider)
{
    Prepare(graphicsProvider);
}

bool Sprite::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed = DrawAssetPathPicker(ui, this, "image", "Image", "sprite", image);
    if (image != m_loadedImage) LoadImageSource();
    if (!m_sheet.GetAnimations().empty())
    {
        std::vector<const char*> names;
        int selected = 0;
        for (const auto& animation : m_sheet.GetAnimations())
        {
            if (animation.name == sheetAnimation) selected = static_cast<int>(names.size());
            names.push_back(animation.name.c_str());
        }
        if (ui.Combo("Sheet Animation", &selected, names.data(), static_cast<int>(names.size())))
        {
            sheetAnimation = names[selected];
            changed = true;
        }
        const int last = static_cast<int>(m_sheet.GetAnimations()[selected].frames.size()) - 1;
        if (last > 0) changed = ui.SliderInt("Sheet Frame", &sheetFrame, 0, last) || changed;
    }
    if (image.empty() && DrawReferenceProperty(ui, "animationManagerReference",
        "Animation Manager", animationManagerReference))
    {
        m_animationManager = nullptr;
        SpriteAnimationManager* manager = ResolveAnimationManager();
        animationManager = manager ? manager->GetTypeName() : std::string{};
        changed = true;
    }
    changed = ui.SliderInt("Sorting Layer", &sortingLayer, -1000, 1000) || changed;
    changed = ui.DragFloat("Pixels Per Unit", &pixelsPerUnit, 0.5f, 0.01f, 10000.f) || changed;
    changed = DrawChoice(ui, "Filter", filter, Filters) || changed;
    changed = DrawChoice(ui, "Blend", blend, Blends) || changed;
    changed = ui.ColorEdit3("Tint", &tint.x) || changed;
    changed = ui.DragFloat("Alpha", &alpha, 0.01f, 0.f, 1.f) || changed;
    changed = ui.Checkbox("Flip X", &flipX) || changed;
    changed = ui.Checkbox("Flip Y", &flipY) || changed;
    changed = ui.DragFloat("Pivot X", &pivotX, 0.01f, -10.f, 10.f) || changed;
    changed = ui.DragFloat("Pivot Y", &pivotY, 0.01f, -10.f, 10.f) || changed;
    changed = DrawChoice(ui, "Draw Mode", drawMode, DrawModes) || changed;
    if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("drawMode"));
    if (DrawsOwnSize())
    {
        changed = ui.DragFloat("Width", &width, 0.01f, 0.f, 10000.f) || changed;
        changed = ui.DragFloat("Height", &height, 0.01f, 0.f, 10000.f) || changed;
        changed = ui.DragFloat("Border Left", &borderLeft, 0.25f, 0.f, 4096.f) || changed;
        changed = ui.DragFloat("Border Top", &borderTop, 0.25f, 0.f, 4096.f) || changed;
        changed = ui.DragFloat("Border Right", &borderRight, 0.25f, 0.f, 4096.f) || changed;
        changed = ui.DragFloat("Border Bottom", &borderBottom, 0.25f, 0.f, 4096.f) || changed;
    }
    pixelsPerUnit = std::max(pixelsPerUnit, 0.01f);
    alpha = std::clamp(alpha, 0.f, 1.f);
    return changed;
}

void Sprite::SetAnimationManager(SpriteAnimationManager* manager)
{
    m_animationManager = manager;
    animationManagerReference = Engine::Core::CaptureComponentReference(
        manager, "SpriteAnimationManager");
    animationManager = m_animationManager ? m_animationManager->GetTypeName() : std::string{};
}

SpriteAnimationManager* Sprite::ResolveAnimationManager() const
{
    if (!Owner)
    {
        m_animationManager = nullptr;
        return nullptr;
    }
    // Resolve on demand so deleting or replacing the single manager component
    // cannot leave the renderer holding a stale pointer.
    m_animationManager = animationManagerReference.IsAssigned()
        ? Engine::Core::ResolveComponentReference<SpriteAnimationManager>(Owner, animationManagerReference)
        : Owner->GetComponent<SpriteAnimationManager>();
    return m_animationManager;
}

bool Sprite::Prepare(IGraphicsProvider* graphicsProvider)
{
    RenderData data;
    return PrepareRenderData(graphicsProvider, data);
}

bool Sprite::PrepareRenderData(IGraphicsProvider* graphicsProvider, RenderData& data)
{
    data = {};
    if (!graphicsProvider)
        return false;
    if (image != m_loadedImage) LoadImageSource();
    if (!image.empty())
    {
        // The sheet's frames may be in several images.
        const auto* selected = SelectedSheetFrame();
        const std::string texturePath = selected ? selected->image
            : m_sheet.GetPath().empty() ? Mesh::ResolveFilePath(image) : std::string{};
        if (texturePath != m_loadedTexturePath)
        {
            m_loadedTexturePath = texturePath;
            m_imageTexture = texturePath.empty() ? nullptr : Texture::Acquire(texturePath, true);
        }
        if (!m_imageTexture || !m_imageTexture->Prepare(graphicsProvider))
            return false;
    }
    else
    {
        SpriteAnimationManager* manager = ResolveAnimationManager();
        if (!manager || !manager->Prepare(graphicsProvider))
            return false;
    }
    if (!m_vertexBuffer)
    {
        // Named fields: AnimationVertex derives from two structs, so in a flat braced
        // list only the position lands where it belongs.
        const auto corner = [](float x, float y, float u, float v)
        {
            Vertex vertex{};
            vertex.pos[0] = x;
            vertex.pos[1] = y;
            vertex.normal[2] = -1.f;
            vertex.uv[0] = u;
            vertex.uv[1] = v;
            vertex.tangent[0] = vertex.tangent[3] = 1.f;
            return vertex;
        };
        const Vertex vertices[6] = {
            corner(-.5f, -.5f, 0.f, 1.f), corner(.5f, .5f, 1.f, 0.f), corner(-.5f, .5f, 0.f, 0.f),
            corner(-.5f, -.5f, 0.f, 1.f), corner(.5f, -.5f, 1.f, 1.f), corner(.5f, .5f, 1.f, 0.f)
        };
        m_vertexBuffer = graphicsProvider->GetBufferFactory()->CreateBuffer(
            IGraphicsBuffer::Usage::VertexBuffer, IGraphicsBuffer::AccessMode::Upload,
            sizeof(vertices), vertices);
    }
    const Source source = ResolveSource();
    if (!m_vertexBuffer || !source.texture || !source.texture->GetGraphicsTexture())
        return false;

    data.vertexBuffer = m_vertexBuffer.get();
    data.texture = source.texture;
    data.uvRect = GetUvRect();
    data.worldSize = WorldSize(source);
    data.pivotOffset = GetPivotOffset();
    data.blend = ChoiceIndex(blend, Blends);
    const glm::vec2 frameSize = source.FrameSize();
    const glm::vec2 textureSize(source.texture->GetWidth(), source.texture->GetHeight());
    const uint32_t flags = (filter == "Nearest" ? NearestFilter : 0) | (flipX ? FlippedX : 0) |
        (flipY ? FlippedY : 0) | (drawMode == "Tiled" ? TiledMiddle : 0);
    data.parameters = { static_cast<float>(flags), LastMipInsideFrame(source.frame, frameSize, textureSize), 0.f, 0.f };
    data.pixels = { data.worldSize * std::max(pixelsPerUnit, 0.01f), frameSize };
    if (DrawsOwnSize())
        data.border = glm::max(glm::vec4(borderLeft, borderTop, borderRight, borderBottom), glm::vec4(0.f));
    return true;
}

void Sprite::SetImage(const std::string& path)
{
    image = path;
    sheetAnimation.clear();
    sheetFrame = 0;
    MarkConfigurationDirty();
}

void Sprite::LoadImageSource()
{
    m_loadedImage = image;
    m_loadedTexturePath.clear();
    m_imageTexture.reset();
    m_sheet = {};
    std::string extension = std::filesystem::path(image).extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
        [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
    if (extension != ".spritesheet") return;
    // Once for each path: it is not read again until `image` changes.
    if (!m_sheet.Load(Mesh::ResolveFilePath(image)))
        std::fprintf(stderr, "[Sprite] %s: could not read the sprite sheet %s\n",
            Owner ? Owner->name.c_str() : "?", image.c_str());
    else if (!sheetAnimation.empty() && !m_sheet.FindAnimation(sheetAnimation))
        std::fprintf(stderr, "[Sprite] %s: %s has no animation '%s'; its first is shown\n",
            Owner ? Owner->name.c_str() : "?", image.c_str(), sheetAnimation.c_str());
}

const Engine::Model::SpriteSheetFrame* Sprite::SelectedSheetFrame() const
{
    const auto* animation = m_sheet.FindAnimation(sheetAnimation);
    if (!animation) animation = m_sheet.GetDefaultAnimation();
    if (!animation || animation->frames.empty()) return nullptr;
    const int last = static_cast<int>(animation->frames.size()) - 1;
    return &animation->frames[static_cast<size_t>(std::clamp(sheetFrame, 0, last))];
}

Sprite::Source Sprite::ResolveSource() const
{
    if (!image.empty())
        return { m_imageTexture.get(), SelectedSheetFrame() };
    const SpriteAnimationManager* manager = ResolveAnimationManager();
    return manager ? Source{ manager->GetTexture(), manager->GetCurrentFrame() } : Source{};
}

glm::vec2 Sprite::Source::FrameSize() const
{
    if (!texture) return { 1.f, 1.f };
    return { frame && frame->width > 0.f ? frame->width : static_cast<float>(texture->GetWidth()),
        frame && frame->height > 0.f ? frame->height : static_cast<float>(texture->GetHeight()) };
}

glm::vec2 Sprite::WorldSize(const Source& source) const
{
    if (DrawsOwnSize()) return glm::max(glm::vec2(width, height), glm::vec2(0.f));
    if (!source.texture) return { 1.f, 1.f };
    return source.FrameSize() / std::max(pixelsPerUnit, 0.01f);
}

bool Sprite::IsReady() const
{
    const Texture* texture = ResolveSource().texture;
    return m_vertexBuffer && texture && texture->GetGraphicsTexture();
}

glm::vec4 Sprite::GetUvRect() const
{
    const Source source = ResolveSource();
    if (!source.texture || source.texture->GetWidth() == 0 || source.texture->GetHeight() == 0)
        return { 0.f, 0.f, 1.f, 1.f };
    const glm::vec2 texture(source.texture->GetWidth(), source.texture->GetHeight());
    const glm::vec2 first = source.frame ? glm::vec2(source.frame->x, source.frame->y) : glm::vec2(0.f);
    return { first / texture, source.FrameSize() / texture };
}

glm::vec2 Sprite::GetWorldSize() const
{
    return WorldSize(ResolveSource());
}

glm::vec2 Sprite::GetPivotOffset() const
{
    const glm::vec2 pivot(flipX ? 1.f - pivotX : pivotX, flipY ? 1.f - pivotY : pivotY);
    return (glm::vec2(0.5f) - pivot) * GetWorldSize();
}

const Texture* Sprite::GetTexture() const
{
    return ResolveSource().texture;
}
}
