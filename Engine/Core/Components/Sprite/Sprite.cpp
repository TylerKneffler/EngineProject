#include "Core/Components/Sprite/Sprite.h"
#include "Core/Components/Sprite/SpriteWarp.h"
#include "Core/Components/Sprite/SpriteAnimationManager.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Scene/Object.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Diagnostics/EngineLog.h"
#include "Core/Rendering/Sprites/SortingLayers.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <iterator>
#include <vector>

namespace Engine::Components
{
namespace
{
constexpr const char* Filters[] = { "Smooth", "Nearest" };
static_assert(std::size(Sprite::BlendNames) == static_cast<size_t>(Sprite::BlendMode::Count));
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

int Sprite::BlendIndex(const std::string& name) { return ChoiceIndex(name, BlendNames); }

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
    RegisterField("sortingLayerName", sortingLayerName);
    RegisterFieldTooltip("sortingLayerName", "A named sorting layer of the project (Preferences > Layers).");
    RegisterField("lit", lit);
    RegisterFieldTooltip("lit", "Lit by 2D lights (Light2D) once the scene has one. Off: drawn as it is.");
    RegisterField("normalMap", normalMap);
    RegisterFieldTooltip("normalMap", "A normal map laid out like the image (+X right, +Y up), shading it by 2D lights.");
    RegisterField("pixelsPerUnit", pixelsPerUnit);
    RegisterField("filter", filter);
    RegisterFieldTooltip("filter", "Smooth, or Nearest: hard pixels, for pixel art.");
    RegisterField("blend", blend);
    RegisterFieldTooltip("blend", "How it goes over the picture below, as in drawing programs. Premultiplied: the image's colour is "
        "already multiplied by its alpha. Screen and those after it copy the picture for each sprite, so use them for few; with multisampling they are drawn as Alpha.");
    RegisterField("clipTo", clipTo);
    RegisterFieldTooltip("clipTo", "Shown only inside this object: where its sprites and those below it are. "
        "Their Alpha does not count, so a mask can be invisible.");
    RegisterField("clipInverted", clipInverted);
    RegisterFieldTooltip("clipInverted", "Shown only outside of it instead.");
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
    changed = Engine::Rendering::DrawSortingLayerField(ui, sortingLayerName, sortingLayer) || changed;
    changed = ui.DragFloat("Pixels Per Unit", &pixelsPerUnit, 0.5f, 0.01f, 10000.f) || changed;
    changed = DrawChoice(ui, "Filter", filter, Filters) || changed;
    changed = DrawChoice(ui, "Blend", blend, BlendNames) || changed;
    changed = ui.ColorEdit3("Tint", &tint.x) || changed;
    changed = ui.DragFloat("Alpha", &alpha, 0.01f, 0.f, 1.f) || changed;
    changed = ui.Checkbox("Lit", &lit) || changed;
    if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("lit"));
    if (lit) changed = DrawAssetPathPicker(ui, this, "normalMap", "Normal Map", "texture", normalMap) || changed;
    changed = DrawReferenceProperty(ui, "clipTo", "Clip To", clipTo) || changed;
    if (clipTo.IsAssigned())
    {
        changed = ui.Checkbox("Invert Clip", &clipInverted) || changed;
        if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("clipInverted"));
    }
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

int Sprite::GetSortingOrder() const
{
    return Engine::Rendering::SortingLayers::Get().Resolve(sortingLayerName, sortingLayer);
}

void Sprite::SetClip(const Engine::Core::Object* mask, bool inverted)
{
    clipTo = mask ? Engine::Core::CaptureComponentReference(&mask->transform, "Transform") : Engine::Core::ComponentReference { "Transform" };
    clipInverted = mask && inverted;
    MarkConfigurationDirty();
}

void Sprite::SetAnimationManager(SpriteAnimationManager* manager)
{
    m_animationManager = manager;
    // The usual manager is this object's own: kept as "this object's" (unassigned), not by name and hierarchy
    // position, which went stale when the object was renamed (presets name it after creating it) and an earlier
    // object was deleted.
    animationManagerReference = manager && manager->Owner == Owner ? Engine::Core::ComponentReference { "SpriteAnimationManager" }
        : Engine::Core::CaptureComponentReference(manager, "SpriteAnimationManager");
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
    auto* own = Owner->GetComponent<SpriteAnimationManager>();
    m_animationManager = animationManagerReference.IsAssigned()
        ? Engine::Core::ResolveComponentReference<SpriteAnimationManager>(Owner, animationManagerReference) : own;
    // Scenes saved with such a stale reference: one that only its old hierarchy position finds, on an object of
    // another name, while this object has a manager of its own, meant this object's.
    if (own && m_animationManager != own && animationManagerReference.IsAssigned() &&
        (!m_animationManager || (m_animationManager->Owner && m_animationManager->Owner->name != animationManagerReference.objectName)))
        m_animationManager = own;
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
    if (!m_generatedTexture && image != m_loadedImage) LoadImageSource();
    if (m_generatedTexture)
    {
        // Small and already in memory: uploaded at once, not through the streaming queue.
        if (!m_generatedTexture->PrepareImmediate(graphicsProvider)) return false;
    }
    else if (!image.empty())
    {
        // The sheet's frames may be in several images.
        const auto* selected = SelectedSheetFrame();
        // Resolved once per image path, not per frame (thousands of sprites).
        if (m_resolvedImageFor != image)
        {
            m_resolvedImageFor = image;
            m_resolvedImage = Mesh::ResolveFilePath(image);
        }
        static const std::string none;
        const std::string& texturePath = selected ? selected->image
            : m_sheet.GetPath().empty() ? m_resolvedImage : none;
        if (texturePath != m_loadedTexturePath)
        {
            m_loadedTexturePath = texturePath;
            m_imageTexture = nullptr;
            if (!texturePath.empty() && !std::filesystem::exists(texturePath))
                ReportSpriteLoadFailure(*this, "the image", texturePath);
            else if (!texturePath.empty())
                m_imageTexture = Texture::Acquire(texturePath, true);
        }
        if (!m_imageTexture || !CheckSpriteTexture(*this, m_imageTexture.get(), "the image") ||
            !m_imageTexture->Prepare(graphicsProvider))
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
    if (auto* warp = Owner ? Owner->GetComponent<SpriteWarp>() : nullptr; warp && warp->Bends())
    {
        if (!m_warpedBuffers[m_warpedBuffer] || m_warp != warp || m_warpForm != warp->FormRevision())
        {
            const auto vertices = warp->BuildVertices();
            m_warpedBuffer = (m_warpedBuffer + 1) % m_warpedBuffers.size();
            m_warpedBuffers[m_warpedBuffer] = graphicsProvider->GetBufferFactory()->CreateBuffer(IGraphicsBuffer::Usage::VertexBuffer,
                IGraphicsBuffer::AccessMode::Upload, vertices.size() * sizeof(Vertex), vertices.data());
            m_warpedVertices = static_cast<uint32_t>(vertices.size());
            m_warp = warp;
            m_warpForm = warp->FormRevision();
        }
        if (m_warpedBuffers[m_warpedBuffer]) { data.vertexBuffer = m_warpedBuffers[m_warpedBuffer].get(); data.vertexCount = m_warpedVertices; }
    }
    data.texture = source.texture;
    data.uvRect = GetUvRect();
    data.worldSize = WorldSize(source);
    data.pivotOffset = GetPivotOffset();
    data.blend = BlendIndex(blend);
    data.lit = lit;
    if (normalMap != m_loadedNormalMap)
    {
        m_loadedNormalMap = normalMap;
        m_normalTexture = nullptr;
        const std::string path = normalMap.empty() ? std::string{} : Mesh::ResolveFilePath(normalMap);
        if (!path.empty() && !std::filesystem::exists(path))
            ReportSpriteLoadFailure(*this, "the normal map", path);
        else if (!path.empty())
            m_normalTexture = Texture::Acquire(path, false);
    }
    if (lit && m_normalTexture && m_normalTexture->Prepare(graphicsProvider) && m_normalTexture->GetGraphicsTexture())
        data.normalTexture = m_normalTexture.get();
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

void Sprite::SetGeneratedTexture(std::shared_ptr<Texture> texture)
{
    if (m_generatedTexture == texture) return;
    m_generatedTexture = std::move(texture);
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
    const std::string resolved = Mesh::ResolveFilePath(image);
    if (!m_sheet.Load(resolved))
        ReportSpriteLoadFailure(*this, "the sprite sheet", resolved);
    else if (!sheetAnimation.empty() && !m_sheet.FindAnimation(sheetAnimation))
        Engine::Core::EngineLogOnce(Engine::Core::EngineLogLevel::Warning, "sprite-anim:" + resolved + "#" + sheetAnimation,
            "[Sprite] " + (Owner ? Owner->name : std::string("?")) + ": " + resolved + " has no animation '" +
            sheetAnimation + "'; its first is shown");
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
    if (m_generatedTexture) return { m_generatedTexture.get(), nullptr };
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
