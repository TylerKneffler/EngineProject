#pragma once

#include "Core/Component.h"
#include "Core/Rendering/Sprites/SpriteAnimationAsset.h"
#include "Core/Rendering/Sprites/SpriteSheetAsset.h"
#include <deque>
#include <memory>
#include <vector>

namespace Engine::Components
{
class Texture;

// Says once in the Console (for each path) that a sprite's file could not be loaded:
// "[Sprite] <object>: <what> could not be loaded: <path>".
void ReportSpriteLoadFailure(const Engine::Core::Component& component, const char* what, const std::string& path);
// A texture that cannot be read: reported once. True while it may still load.
bool CheckSpriteTexture(const Engine::Core::Component& component, const Texture* texture, const char* what);

class SpriteAnimationManager : public Engine::Core::Component
{
public:
    using SpriteSheetFrame = Engine::Model::SpriteSheetFrame;
    using SpriteSheetAnimation = Engine::Model::SpriteSheetAnimation;
    using SpriteAnimationAsset = Engine::Rendering::SpriteAnimationAsset;
    using SpriteSheetAsset = Engine::Rendering::SpriteSheetAsset;

    SpriteAnimationManager();

    PROPERTY(Inspector, EditAnywhere, Category = "Sprite Animation")
    std::string animationFile;
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite Animation")
    bool playing = true;
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite Animation")
    int frame = 0;
    // The sheet animation this object plays; empty: the .spriteanim's. Changing it starts at frame 0.
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite Animation")
    std::string clip;
    // This object's speed, times the .spriteanim's.
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite Animation", ClampMin = "0")
    float speed = 1.f;
    // Default: loops when both the sheet animation and the .spriteanim loop. Loop, Once: this object's own choice.
    PROPERTY(Inspector, EditAnywhere, Category = "Sprite Animation")
    std::string loopMode = "Default";

    bool LoadFromFile(const std::string& path);
    void Start() override;
    void Update() override;
    // Without an animation there is nothing to advance: thousands of plain sprites skip the update list.
    bool RequiresUpdate() const override { return !animationFile.empty(); }
    CallbackPolicy GetCallbackPolicy() const override
    { return { UpdateThreadAffinity::Worker, UpdateParallelSafety::DeclaredAccess }; }
    std::optional<UpdateAccess> GetUpdateAccess() const override
    { return UpdateAccess{{"scene.deltaTime"}, {}, {}}; }
    void PublishUpdateOnOwner() override;
    void RefreshUpdateNeed();
    void Deserialize(const JsonValue& value) override;
    void OnAfterDeserialize(IGraphicsProvider* graphicsProvider) override;
    void PrepareGraphicsResources(IGraphicsProvider* graphicsProvider) override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;
    bool Prepare(IGraphicsProvider* graphicsProvider);
    bool IsReady() const;
    const SpriteSheetFrame* GetCurrentFrame() const;
    const Texture* GetTexture() const;

    // Plays a sheet animation from its first frame (empty: the current clip again). False, with a warning, when the
    // sheet has no such animation.
    bool Play(const std::string& clipName = std::string());
    void Stop() { playing = false; }
    bool IsFinished() const { return m_finished; }
    std::string GetClipName() const;
    int GetFrameCount() const;
    bool Loops() const;
    std::vector<std::string> GetClipNames() const;
    // The last events (frame events, finishes), newest last, for `sprite status`.
    const std::deque<std::string>& RecentEvents() const { return m_recent; }

private:
    const SpriteSheetAnimation* CurrentAnimation() const;
    void Restart(const SpriteSheetAnimation& animation);
    void Announce(const SpriteSheetAnimation& animation);
    void DispatchEvents();
    struct PendingEvent { bool finished = false; std::string name, clip; int frame = 0; };
    void SelectTexture();
    bool SaveEditedAsset();

    SpriteAnimationAsset m_asset;
    SpriteSheetAsset m_sheet;
    std::shared_ptr<Texture> m_texture;
    std::string m_loadedAnimationPath;
    std::string m_loadedImagePath;
    float m_frameElapsed = 0.f;
    bool m_pendingSelection = false;
    std::string m_activeClip;
    int m_announcedFrame = -1;
    bool m_finished = false;
    std::vector<PendingEvent> m_events;
    std::deque<std::string> m_recent;
};
}
