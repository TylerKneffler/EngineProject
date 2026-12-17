#include "Core/Components/Sprite/SpriteAnimationManager.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Scene/Scene.h"
#include "Core/Inspection/IInspectorUi.h"
#include <algorithm>
#include <cstring>

namespace Engine::Components
{
SpriteAnimationManager::SpriteAnimationManager()
{
    SetTypeName(COMPONENT_TYPE_NAME(SpriteAnimationManager));
    singlecomponent = true;
    RegisterField("animationFile", animationFile);
    RegisterField("playing", playing);
    RegisterField("frame", frame);
}

bool SpriteAnimationManager::LoadFromFile(const std::string& path)
{
    SpriteAnimationAsset loaded;
    // As meshes and materials: without a project, Assets/... is the engine's own.
    // The sheet and its images resolve beside the file found.
    if (!loaded.Load(Mesh::ResolveFilePath(path)))
        return false;
    animationFile = path;
    m_asset = std::move(loaded);
    m_loadedAnimationPath = path;
    frame = std::max(frame, 0);
    playing = m_asset.autoplay;
    m_loadedImagePath.clear();
    m_texture.reset();
    if (!m_sheet.Load(m_asset.ResolveSpriteSheet()))
        return false;
    SelectTexture();
    return true;
}

void SpriteAnimationManager::Start()
{
    m_frameElapsed = 0.f;
}

void SpriteAnimationManager::Update()
{
    const SpriteSheetAnimation* current = CurrentAnimation();
    if (!playing || m_asset.speed <= 0.f || !current || current->frames.size() < 2)
    {
        m_frameElapsed = 0.f;
        return;
    }
    m_frameElapsed += Owner && Owner->GetScene()
        ? Owner->GetScene()->GetDeltaTime() : 0.f;
    uint32_t advances = 0;
    while (playing && advances++ < 100000u)
    {
        const SpriteSheetFrame* currentFrame = GetCurrentFrame();
        const float duration = std::max(0.000001f,
            (currentFrame ? currentFrame->duration : 0.1f) / m_asset.speed);
        if (m_frameElapsed < duration)
            break;
        m_frameElapsed -= duration;
        ++frame;
        if (frame >= static_cast<int>(current->frames.size()))
        {
            frame = m_asset.loop ? 0 : static_cast<int>(current->frames.size()) - 1;
            if (!m_asset.loop)
            {
                playing = false;
                m_frameElapsed = 0.f;
            }
        }
    }
    // Direct and serial calls retain their original texture-selection timing.
    // Worker calls publish the cache change after their segment has joined.
    if (!Owner || !Owner->GetScene() || Owner->GetScene()->IsOwnerThread())
        SelectTexture();
    else
        m_pendingSelection = true;
}

void SpriteAnimationManager::PublishUpdateOnOwner()
{
    if (!m_pendingSelection) return;
    if (Owner) Owner->AssertSceneOwner();
    m_pendingSelection = false;
    SelectTexture();
}

void SpriteAnimationManager::Deserialize(const JsonValue& value)
{
    Component::Deserialize(value);
    frame = std::max(frame, 0);
    m_loadedAnimationPath.clear();
}

void SpriteAnimationManager::OnAfterDeserialize(IGraphicsProvider* graphicsProvider)
{
    (void)graphicsProvider;
    if (!animationFile.empty())
    {
        const bool serializedPlaying = playing;
        LoadFromFile(animationFile);
        playing = serializedPlaying;
    }
    if (graphicsProvider && !DeferGraphicsPreparation(graphicsProvider))
        PrepareGraphicsResources(graphicsProvider);
}

void SpriteAnimationManager::PrepareGraphicsResources(IGraphicsProvider* graphicsProvider)
{
    Prepare(graphicsProvider);
}

bool SpriteAnimationManager::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    const std::string previousFile = animationFile;
    bool changed = Component::DrawProperties(ui);
    if (animationFile != previousFile)
        LoadFromFile(animationFile);
    if (m_loadedAnimationPath != animationFile && !animationFile.empty())
        LoadFromFile(animationFile);
    if (m_loadedAnimationPath.empty())
        return changed;

    ui.Separator();
    ui.Label("Sprite Animation Asset");
    char sheet[512]{};
    strncpy_s(sheet, sizeof(sheet), m_asset.spriteSheetFile.c_str(), _TRUNCATE);
    if (ui.InputText("Sprite Sheet", sheet, sizeof(sheet)))
    {
        m_asset.spriteSheetFile = sheet;
        SaveEditedAsset();
        changed = true;
    }
    char animationName[256]{};
    strncpy_s(animationName, sizeof(animationName), m_asset.animation.c_str(), _TRUNCATE);
    if (ui.InputText("Animation", animationName, sizeof(animationName)))
    {
        m_asset.animation = animationName;
        SaveEditedAsset();
        changed = true;
    }
    float speed = m_asset.speed;
    if (ui.DragFloat("Speed", &speed, 0.05f, 0.f, 20.f))
    {
        m_asset.speed = std::max(speed, 0.f);
        SaveEditedAsset();
        changed = true;
    }
    bool loop = m_asset.loop;
    if (ui.Checkbox("Loop", &loop))
    {
        m_asset.loop = loop;
        SaveEditedAsset();
        changed = true;
    }
    bool autoplay = m_asset.autoplay;
    if (ui.Checkbox("Autoplay", &autoplay))
    {
        m_asset.autoplay = autoplay;
        SaveEditedAsset();
        changed = true;
    }
    return changed;
}

bool SpriteAnimationManager::SaveEditedAsset()
{
    if (!m_asset.Save())
        return false;
    m_sheet.Load(m_asset.ResolveSpriteSheet());
    frame = 0;
    m_loadedImagePath.clear();
    SelectTexture();
    return true;
}

bool SpriteAnimationManager::Prepare(IGraphicsProvider* graphicsProvider)
{
    if (!graphicsProvider || animationFile.empty())
        return false;
    if (m_loadedAnimationPath != animationFile)
    {
        // Scene/prefab state is authoritative after deserialization. Loading
        // the asset initializes autoplay only for a newly assigned clip.
        const bool serializedPlaying = playing;
        if (!LoadFromFile(animationFile))
            return false;
        playing = serializedPlaying;
    }
    SelectTexture();
    return m_texture && m_texture->Prepare(graphicsProvider);
}

const SpriteAnimationManager::SpriteSheetAnimation* SpriteAnimationManager::CurrentAnimation() const
{
    const SpriteSheetAnimation* selected = m_sheet.FindAnimation(m_asset.animation);
    return selected ? selected : m_sheet.GetDefaultAnimation();
}

const SpriteAnimationManager::SpriteSheetFrame* SpriteAnimationManager::GetCurrentFrame() const
{
    const SpriteSheetAnimation* selected = CurrentAnimation();
    if (!selected || selected->frames.empty())
        return nullptr;
    const int index = std::clamp(frame, 0, static_cast<int>(selected->frames.size()) - 1);
    return &selected->frames[static_cast<size_t>(index)];
}

void SpriteAnimationManager::SelectTexture()
{
    if (Owner) Owner->AssertSceneOwner();
    const SpriteSheetFrame* selected = GetCurrentFrame();
    const std::string image = selected ? selected->image : std::string{};
    if (image == m_loadedImagePath)
        return;
    m_loadedImagePath = image;
    m_texture = image.empty() ? nullptr : Texture::Acquire(image, true);
}

bool SpriteAnimationManager::IsReady() const
{
    return m_texture && m_texture->GetGraphicsTexture();
}

const Texture* SpriteAnimationManager::GetTexture() const
{
    return m_texture.get();
}
}
