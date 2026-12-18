#include "Core/Components/Sprite/SpriteAnimationManager.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Scene/Scene.h"
#include "Core/Scene/Object.h"
#include "Core/Diagnostics/EngineLog.h"
#include "Core/Components/Script.h"
#include "Core/Inspection/IInspectorUi.h"
#include <algorithm>
#include <cstring>

namespace Engine::Components
{
void ReportSpriteLoadFailure(const Engine::Core::Component& component, const char* what, const std::string& path)
{
    const std::string owner = component.Owner ? component.Owner->name : std::string("?");
    Engine::Core::EngineLogOnce(Engine::Core::EngineLogLevel::Warning, std::string("sprite-load:") + path,
        "[Sprite] " + owner + ": " + what + " could not be loaded: " + (path.empty() ? "(no path)" : path));
}

bool CheckSpriteTexture(const Engine::Core::Component& component, const Texture* texture, const char* what)
{
    if (!texture || !texture->HasLoadFailed()) return true;
    ReportSpriteLoadFailure(component, what, texture->GetFilePath());
    return false;
}

SpriteAnimationManager::SpriteAnimationManager()
{
    SetTypeName(COMPONENT_TYPE_NAME(SpriteAnimationManager));
    singlecomponent = true;
    RegisterField("animationFile", animationFile);
    RegisterField("playing", playing);
    RegisterField("frame", frame);
    RegisterField("clip", clip);
    RegisterFieldTooltip("clip", "The sheet animation this object plays; empty: the .spriteanim's. Changing it starts at frame 0.");
    RegisterField("speed", speed);
    RegisterFieldTooltip("speed", "This object's playback speed, times the .spriteanim's (which every object using it shares).");
    RegisterField("loopMode", loopMode);
    RegisterFieldTooltip("loopMode", "Default: loops when the sheet animation and the .spriteanim both loop. Loop or Once: "
        "this object's own choice.");
    RegisterFieldTooltip("playing", "Whether this object plays: saved per object, so it is the object's autoplay. "
        "A newly assigned .spriteanim sets it from the file's Autoplay.");
}

bool SpriteAnimationManager::LoadFromFile(const std::string& path)
{
    SpriteAnimationAsset loaded;
    // As meshes and materials: without a project, Assets/... is the engine's own.
    // The sheet and its images resolve beside the file found.
    const std::string resolved = Mesh::ResolveFilePath(path);
    if (!loaded.Load(resolved))
    {
        ReportSpriteLoadFailure(*this, "the animation", resolved);
        return false;
    }
    animationFile = path;
    m_asset = std::move(loaded);
    m_loadedAnimationPath = path;
    frame = std::max(frame, 0);
    playing = m_asset.autoplay;
    RefreshUpdateNeed();
    m_loadedImagePath.clear();
    m_texture.reset();
    if (!m_sheet.Load(m_asset.ResolveSpriteSheet()))
    {
        ReportSpriteLoadFailure(*this, "the sprite sheet", m_asset.ResolveSpriteSheet());
        return false;
    }
    SelectTexture();
    return true;
}

void SpriteAnimationManager::Start()
{
    m_frameElapsed = 0.f;
    m_announcedFrame = -1;
    m_finished = false;
    m_recent.clear();
    // The saved frame stands at the start; only another clip restarts from 0.
    if (const SpriteSheetAnimation* current = CurrentAnimation()) m_activeClip = current->name;
}

void SpriteAnimationManager::Restart(const SpriteSheetAnimation& animation)
{
    m_activeClip = animation.name;
    frame = 0;
    m_frameElapsed = 0.f;
    m_announcedFrame = -1;
    m_finished = false;
}

// Queues the event of the frame just reached, once per time it is reached.
void SpriteAnimationManager::Announce(const SpriteSheetAnimation& animation)
{
    if (frame == m_announcedFrame) return;
    m_announcedFrame = frame;
    if (frame < 0 || frame >= static_cast<int>(animation.frames.size())) return;
    const std::string& name = animation.frames[static_cast<size_t>(frame)].event;
    if (!name.empty()) m_events.push_back({ false, name, animation.name, frame });
}

bool SpriteAnimationManager::Loops() const
{
    if (loopMode == "Loop") return true;
    if (loopMode == "Once") return false;
    const SpriteSheetAnimation* current = CurrentAnimation();
    return m_asset.loop && (!current || current->loop);
}

bool SpriteAnimationManager::Play(const std::string& clipName)
{
    if (!clipName.empty())
    {
        if (!m_sheet.FindAnimation(clipName))
        {
            const std::string owner = Owner ? Owner->name : std::string("?");
            Engine::Core::EngineLogOnce(Engine::Core::EngineLogLevel::Warning, "sprite-clip:" + owner + ":" + clipName,
                "[Sprite] " + owner + ": the sprite sheet has no animation '" + clipName + "' (" +
                std::to_string(m_sheet.GetAnimations().size()) + " there; `spritesheet get` lists them).");
            return false;
        }
        clip = clipName;
    }
    const SpriteSheetAnimation* current = CurrentAnimation();
    if (!current) return false;
    Restart(*current);
    playing = true;
    if (!Owner || !Owner->GetScene() || Owner->GetScene()->IsOwnerThread()) SelectTexture();
    else m_pendingSelection = true;
    return true;
}

std::string SpriteAnimationManager::GetClipName() const
{
    const SpriteSheetAnimation* current = CurrentAnimation();
    return current ? current->name : std::string();
}

int SpriteAnimationManager::GetFrameCount() const
{
    const SpriteSheetAnimation* current = CurrentAnimation();
    return current ? static_cast<int>(current->frames.size()) : 0;
}

std::vector<std::string> SpriteAnimationManager::GetClipNames() const
{
    std::vector<std::string> names;
    for (const auto& animation : m_sheet.GetAnimations()) names.push_back(animation.name);
    return names;
}

void SpriteAnimationManager::DispatchEvents()
{
    if (m_events.empty() || !Owner) return;
    const std::vector<PendingEvent> events = std::move(m_events);
    m_events.clear();
    const std::vector<Engine::Core::Component*> components(Owner->Components.begin(), Owner->Components.end());
    for (const PendingEvent& event : events)
    {
        m_recent.push_back(event.finished ? event.clip + " finished"
            : event.clip + " frame " + std::to_string(event.frame) + ": " + event.name);
        while (m_recent.size() > 32) m_recent.pop_front();
        for (Engine::Core::Component* component : components)
            if (auto* script = dynamic_cast<Engine::Core::Script*>(component))
            {
                if (event.finished) script->OnSpriteAnimationFinished(event.clip);
                else script->OnSpriteEvent(event.name, event.clip, event.frame);
            }
    }
}

void SpriteAnimationManager::Update()
{
    const SpriteSheetAnimation* current = CurrentAnimation();
    if (!current || current->frames.empty())
    {
        m_frameElapsed = 0.f;
        return;
    }
    // Another clip (Play, or the property edited): from its first frame.
    if (current->name != m_activeClip) Restart(*current);
    const int count = static_cast<int>(current->frames.size());
    frame = std::clamp(frame, 0, count - 1);
    const float rate = m_asset.speed * std::max(speed, 0.f);
    if (playing && rate > 0.f)
    {
        Announce(*current);
        m_frameElapsed += Owner && Owner->GetScene() ? Owner->GetScene()->GetDeltaTime() : 0.f;
        const bool loops = Loops();
        uint32_t advances = 0;
        while (playing && advances++ < 100000u)
        {
            const float duration = std::max(0.000001f, current->frames[static_cast<size_t>(frame)].duration / rate);
            if (m_frameElapsed < duration) break;
            m_frameElapsed -= duration;
            if (frame + 1 < count) ++frame;
            else if (loops)
            {
                frame = 0;
                m_announcedFrame = -1;   // a new round sends frame 0's event again
            }
            else
            {
                playing = false;
                m_frameElapsed = 0.f;
                m_finished = true;
                m_events.push_back({ true, std::string(), current->name, frame });
                break;
            }
            Announce(*current);
        }
    }
    else m_frameElapsed = 0.f;
    // Direct and serial calls retain their original texture-selection timing.
    // Worker calls publish the cache change (and the scripts' events) after their segment has joined.
    if (!Owner || !Owner->GetScene() || Owner->GetScene()->IsOwnerThread())
    {
        SelectTexture();
        DispatchEvents();
    }
    else
        m_pendingSelection = true;
}

void SpriteAnimationManager::PublishUpdateOnOwner()
{
    if (!m_pendingSelection) return;
    if (Owner) Owner->AssertSceneOwner();
    m_pendingSelection = false;
    SelectTexture();
    DispatchEvents();
}

void SpriteAnimationManager::Deserialize(const JsonValue& value)
{
    Component::Deserialize(value);
    frame = std::max(frame, 0);
    m_loadedAnimationPath.clear();
    RefreshUpdateNeed();
}

void SpriteAnimationManager::RefreshUpdateNeed()
{
    // RequiresUpdate follows animationFile; the scene's update list is cached.
    if (auto* scene = Owner ? Owner->GetScene() : nullptr)
        if (scene->IsOwnerThread()) scene->RequestUpdateRegistryRefresh(Owner);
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

    // This object's clip, from the sheet's animations.
    const std::vector<std::string> names = GetClipNames();
    if (!names.empty())
    {
        std::vector<std::string> labels { "(the .spriteanim's: " + m_asset.animation + ")" };
        labels.insert(labels.end(), names.begin(), names.end());
        std::vector<const char*> items;
        for (const std::string& label : labels) items.push_back(label.c_str());
        int selected = 0;
        for (size_t index = 0; index < names.size(); ++index)
            if (names[index] == clip) selected = static_cast<int>(index) + 1;
        if (ui.Combo("Pick Clip", &selected, items.data(), static_cast<int>(items.size())))
        {
            clip = selected > 0 ? names[static_cast<size_t>(selected - 1)] : std::string();
            frame = 0;
            changed = true;
        }
        if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("clip"));
    }
    static const char* const LoopModes[] = { "Default", "Loop", "Once" };
    int loopSelected = loopMode == "Loop" ? 1 : loopMode == "Once" ? 2 : 0;
    if (ui.Combo("Pick Loop", &loopSelected, LoopModes, 3)) { loopMode = LoopModes[loopSelected]; changed = true; }
    if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("loopMode"));
    const std::string state = GetClipName() + ", " + std::to_string(GetFrameCount()) + " frames, " +
        (Loops() ? "loops" : "plays once") + (m_finished ? ", finished" : "");
    ui.ValueLabel("Playing", state.c_str());

    ui.Separator();
    ui.Label("Shared .spriteanim (every object that uses it)");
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
    return m_texture && CheckSpriteTexture(*this, m_texture.get(), "the image") && m_texture->Prepare(graphicsProvider);
}

const SpriteAnimationManager::SpriteSheetAnimation* SpriteAnimationManager::CurrentAnimation() const
{
    const SpriteSheetAnimation* selected = m_sheet.FindAnimation(clip.empty() ? m_asset.animation : clip);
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
