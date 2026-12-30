#pragma once

#include "Core/Component.h"
#include "Core/Model/Animation/AnimationData.h"
#include "Core/Model/Animation/AnimationClip.h"
#include "Core/Model/Animation/RigAsset.h"
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Engine::Components
{
class Model;
class Mesh;
class MaterialPropertyMorph;
class SpriteWarp;
class Skeleton;
struct AnimationManagerScratch;
class AnimationManager : public Engine::Core::Component
{
public:
    using Layer = Engine::Model::AnimationLayer;

    AnimationManager();
    ~AnimationManager() override;
    ComponentReference modelReference { "Model" };
    std::string clip;
    bool baseAnimationEnabled = true;
    // Timeline clips use a shared clock and per-layer start/repeat settings.
    bool timelinePlayback = false;
    float timelineTime = 0.f;
    bool playing = true;
    // Keep the current skeletal transforms when playback stops, including
    // an IK-blended pose authored by another component.
    bool holdCurrentPoseWhenStopped = false;
    bool looping = true;
    float speed = 1.f;
    float time = 0.f;
    std::vector<Engine::Model::AnimationClip> clips;
    std::vector<std::string> rigPaths;
    std::vector<std::string> animationPaths;
    bool AddAnimationAsset(const std::string& path, std::string& error);
    std::vector<Engine::Model::RigAsset> LoadRigAssets() const;
    void RefreshRigClips(bool remap = true);
    void InstallEmbeddedClips(std::vector<Engine::Model::AnimationClip> imported);
    std::vector<Layer> layers;
    // Editor-only export state; the pack itself contains the saved playback data.
    std::string packExportPath;
    std::string packExportStatus;
    void UseDefaultPackPath();
    const Engine::Model::AnimationClip* FindClip(const std::string& name = {}) const;
    std::vector<const Engine::Model::AnimationClip*> GetAvailableClips() const;
    void Start() override;
    void Update() override;
    void Tick(float deltaSeconds);
    void Play(const std::string& clipName, float fadeSeconds = 0.2f);
    void BeginEditorPreview();
    void EndEditorPreview() { m_editorPreviewRunning = false; }
    bool IsEditorPreviewRunning() const { return m_editorPreviewRunning && playing; }
    JsonValue Serialize() const override;
    void Deserialize(const JsonValue& value) override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;
    std::vector<Action> GetActions() override;
    // Consumed by PropertiesView after drawing; opening an editor does not
    // change component playback or mark the scene edited.
    std::string editAnimationRequest;

private:
    Model* ResolveModel() const;
    void RefreshSceneBindings(Model* model);
    void WriteSkews();
    struct RestTransform
    {
        glm::vec3 translation{};
        glm::quat rotation { 1.f, 0.f, 0.f, 0.f };
        glm::vec3 scale { 1.f };
    };
    std::unordered_map<unsigned, RestTransform> m_restPose;
    std::unordered_map<unsigned, std::vector<float>> m_restMorphs;
    std::unordered_map<std::string, std::vector<float>> m_restMorphsByMesh;
    std::string m_previousClip;
    float m_previousTime = 0.f;
    float m_fadeDuration = 0.f;
    float m_fadeElapsed = 0.f;
    mutable Model* m_cachedModel = nullptr;
    mutable uint64_t m_cachedStructureRevision = 0;
    mutable uint64_t m_cachedConfigurationRevision = 0;
    mutable bool m_modelCacheValid = false;
    Engine::Core::Object* m_cachedBindingRoot = nullptr;
    uint64_t m_cachedBindingStructureRevision = 0;
    std::unordered_map<std::string, Mesh*> m_meshesByPath;
    std::vector<std::pair<std::string, Mesh*>> m_morphMeshes;
    std::vector<Mesh*> m_visibleMeshes;
    std::vector<MaterialPropertyMorph*> m_materialMorphs;
    std::vector<SpriteWarp*> m_spriteWarps;
    std::vector<Skeleton*> m_skeletons;
    bool m_wroteSkews = false;
    std::unique_ptr<AnimationManagerScratch> m_scratch;
    std::unordered_set<std::string> m_externalClipNames;
    bool m_editorPreviewRunning = false;
};
}
