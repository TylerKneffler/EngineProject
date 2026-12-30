#include "Core/Components/Animation/AnimationManager.h"
#include "Core/Model/Animation/AnimationCurve.h"
#include "Core/Rendering/RenderSystem.h"
#include "Core/Rendering/SceneRenderer.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Animation/TwoBoneIK.h"
#include "Core/Components/Animation/RigConstraints.h"
#include "Core/Components/Animation/RigMorphControls.h"
#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Materials/MaterialPropertyMorph.h"
#include "Core/Components/Sprite/SpriteWarp.h"
#include "Core/Model/Animation/AnimationClipAsset.h"
#include "Core/Model/Animation/AnimationRigMapping.h"
#include "Core/Model/Animation/AnimationPackAsset.h"
#include "Core/Model/Animation/AnimationControlSpace.h"
#include "Core/AssetRecord.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Threading/JobScheduler.h"
#include "Core/Inspection/IInspectorUi.h"
#include <algorithm>
#include <cstdint>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <sstream>
#include <glm/gtc/type_ptr.hpp>

namespace Engine::Components
{
namespace
{
Engine::Model::RigAsset ReferencedTargetRig(Model& model)
{
    return Engine::Model::RigAsset::ForModel(model);
}

bool SameBindHierarchy(const Engine::Model::AnimationClipAsset& asset,
    const Engine::Model::RigAsset& target)
{
    if (asset.bindSkeleton.empty()) return false;
    for (const auto& source : asset.bindSkeleton)
    {
        const auto found = std::find_if(target.bindNodes.begin(), target.bindNodes.end(),
            [&](const auto& node) { return node.path == source.path; });
        if (found == target.bindNodes.end() || source.parent != found->parent ||
            glm::length(source.position - found->position) > 1e-5f ||
            glm::length(source.rotation - found->rotation) > 1e-5f ||
            glm::length(source.scale - found->scale) > 1e-5f) return false;
    }
    return true;
}

glm::vec3 QuaternionEuler(const glm::quat& q)
{
    const float sinX = 2.f * (q.w * q.x + q.y * q.z);
    const float cosX = 1.f - 2.f * (q.x * q.x + q.y * q.y);
    const float sinY = std::clamp(2.f * (q.w * q.y - q.z * q.x), -1.f, 1.f);
    const float sinZ = 2.f * (q.w * q.z + q.x * q.y);
    const float cosZ = 1.f - 2.f * (q.y * q.y + q.z * q.z);
    return { std::atan2(sinX, cosX), std::asin(sinY), std::atan2(sinZ, cosZ) };
}

glm::quat EulerQuaternion(const glm::vec3& euler)
{
    return glm::normalize(glm::angleAxis(euler.z, glm::vec3(0.f, 0.f, 1.f)) *
        glm::angleAxis(euler.y, glm::vec3(0.f, 1.f, 0.f)) *
        glm::angleAxis(euler.x, glm::vec3(1.f, 0.f, 0.f)));
}

using Engine::Model::AnimationCurve::Sample;

struct NodePose
{
    bool active = false;
    bool hasTranslation = false;
    bool hasRotation = false;
    bool hasScale = false;
    bool hasWeights = false;
    bool hasSkew = false;
    glm::vec3 translation{};
    glm::quat rotation { 1.f, 0.f, 0.f, 0.f };
    glm::vec3 scale { 1.f };
    glm::mat3 skew { 1.f };             // identity without hasSkew
    std::vector<float> weights;
};
struct ReusablePose
{
    std::vector<NodePose> nodes;
    std::vector<unsigned> activeNodes;

    void Reset()
    {
        for (const unsigned index : activeNodes)
        {
            NodePose& node = nodes[index];
            node.active = false;
            node.hasTranslation = false;
            node.hasRotation = false;
            node.hasScale = false;
            node.hasWeights = false;
            node.hasSkew = false;
            node.skew = glm::mat3(1.f);
        }
        activeNodes.clear();
    }

    NodePose& Get(unsigned index)
    {
        if (nodes.size() <= index)
            nodes.resize(static_cast<size_t>(index) + 1u);
        NodePose& node = nodes[index];
        if (!node.active)
        {
            node.active = true;
            activeNodes.push_back(index);
        }
        return node;
    }

    const NodePose* Find(unsigned index) const
    {
        if (index >= nodes.size()) return nullptr;
        const NodePose& node = nodes[index];
        return node.active ? &node : nullptr;
    }
};

void SampleAnimation(const Engine::Model::AnimationClip* animation, float time,
    size_t nodeCount, ReusablePose& pose, std::vector<float>& channelValues)
{
    pose.Reset();
    if (!animation) return;
    const auto appliesToNode = [nodeCount](const auto& channel)
    {
        return channel.nodeIndex < nodeCount &&
            (channel.path != Engine::Model::AnimationChannel::Path::Weights ||
                channel.targetMesh.empty());
    };
    const auto applySample = [&](const auto& channel, const std::vector<float>& sampled)
    {
        NodePose& node = pose.Get(channel.nodeIndex);
        switch (channel.path)
        {
        case Engine::Model::AnimationChannel::Path::Translation:
            if (sampled.size() >= 3) { node.hasTranslation = true; node.translation = { sampled[0], sampled[1], sampled[2] }; }
            break;
        case Engine::Model::AnimationChannel::Path::Rotation:
            if (sampled.size() >= 4) { node.hasRotation = true; node.rotation = glm::normalize(glm::quat(sampled[3], sampled[0], sampled[1], sampled[2])); }
            break;
        case Engine::Model::AnimationChannel::Path::Scale:
            if (sampled.size() >= 3) { node.hasScale = true; node.scale = { sampled[0], sampled[1], sampled[2] }; }
            break;
        case Engine::Model::AnimationChannel::Path::Weights:
            node.weights = sampled; node.hasWeights = true; break;
        case Engine::Model::AnimationChannel::Path::Skew:
            if (sampled.size() >= 9) { node.hasSkew = true; node.skew = glm::make_mat3(sampled.data()); }
            break;
        }
    };
    // Sampling channels is independent, but duplicate channels must still be
    // applied in clip order so the final pose retains last-channel precedence.
    if (animation->channels.size() >= 64)
    {
        std::vector<std::vector<float>> sampled(animation->channels.size());
        Engine::Threading::JobScheduler::Get().For(sampled.size(), 32,
            [&](size_t index)
            {
                const auto& channel = animation->channels[index];
                if (appliesToNode(channel)) Sample(channel, time, sampled[index]);
            });
        for (size_t index = 0; index < sampled.size(); ++index)
            if (appliesToNode(animation->channels[index]))
                applySample(animation->channels[index], sampled[index]);
        return;
    }
    for (const auto& channel : animation->channels)
    {
        if (!appliesToNode(channel)) continue;
        Sample(channel, time, channelValues);
        applySample(channel, channelValues);
    }
}

glm::mat3 Mixed(const glm::mat3& from, const glm::mat3& to, float amount) { return from * (1.f - amount) + to * amount; }

float AdvanceTime(float value, float delta, float speed, bool looping,
    const Engine::Model::AnimationClip* animation)
{
    value += delta * speed;
    if (!animation || animation->duration <= 0.f) return value;
    return looping ? std::fmod(std::max(value, 0.f), animation->duration)
        : std::clamp(value, 0.f, animation->duration);
}

bool SampleVisibility(const Engine::Model::AnimationClip& clip, float time)
{
    const auto& keys = clip.visibility;
    const auto next = std::upper_bound(keys.begin(), keys.end(), time,
        [](float value, const Engine::Model::AnimationClip::VisibilityKey& key)
        { return value < key.time; });
    return next == keys.begin() ? true : (next - 1)->visible;
}

}

struct AnimationManagerScratch
{
    struct LayerMaskCache
    {
        size_t nodeCount = 0;
        std::vector<unsigned> source;
        std::vector<uint64_t> words;
        bool includesAll = true;

        bool Matches(const AnimationManager::Layer& layer,
            size_t targetNodeCount) const
        {
            return nodeCount == targetNodeCount && source == layer.nodeMask;
        }

        void Rebuild(const AnimationManager::Layer& layer,
            size_t targetNodeCount)
        {
            nodeCount = targetNodeCount;
            source = layer.nodeMask;
            includesAll = source.empty();
            words.assign((targetNodeCount + 63u) / 64u, 0u);
            if (includesAll)
                return;
            for (const unsigned node : source)
                if (node < targetNodeCount)
                    words[node / 64u] |= 1ull << (node % 64u);
        }

        bool Includes(unsigned node) const
        {
            if (includesAll)
                return true;
            return node < nodeCount &&
                (words[node / 64u] & (1ull << (node % 64u))) != 0u;
        }
    };

    struct SampleCacheEntry
    {
        const Engine::Model::AnimationClip* animation = nullptr;
        float time = 0.f;
        size_t nodeCount = 0;
        ReusablePose pose;
    };

    ReusablePose basePose;
    ReusablePose finalPose;
    std::vector<float> channelValues;
    std::unordered_map<Mesh*, std::vector<float>> morphWeights;
    std::vector<LayerMaskCache> layerMasks;
    std::vector<SampleCacheEntry> sampleCache;
    size_t sampleCacheUsed = 0;
};

namespace
{
const ReusablePose& CachedSample(AnimationManagerScratch& scratch,
    const Engine::Model::AnimationClip* animation, float time, size_t nodeCount)
{
    for (size_t index = 0; index < scratch.sampleCacheUsed; ++index)
    {
        AnimationManagerScratch::SampleCacheEntry& entry =
            scratch.sampleCache[index];
        if (entry.animation == animation && entry.nodeCount == nodeCount &&
            std::memcmp(&entry.time, &time, sizeof(time)) == 0)
            return entry.pose;
    }

    if (scratch.sampleCache.size() <= scratch.sampleCacheUsed)
        scratch.sampleCache.emplace_back();
    AnimationManagerScratch::SampleCacheEntry& entry =
        scratch.sampleCache[scratch.sampleCacheUsed++];
    entry.animation = animation;
    entry.time = time;
    entry.nodeCount = nodeCount;
    entry.pose.nodes.resize(nodeCount);
    entry.pose.activeNodes.reserve(nodeCount);
    SampleAnimation(animation, time, nodeCount, entry.pose,
        scratch.channelValues);
    return entry.pose;
}
}

AnimationManager::AnimationManager()
    : m_scratch(std::make_unique<AnimationManagerScratch>())
{
    SetTypeName(COMPONENT_TYPE_NAME(AnimationManager));
    singlecomponent = true;
    RegisterField("modelReference", modelReference);
    RegisterField("playing", playing);
    RegisterField("holdCurrentPoseWhenStopped", holdCurrentPoseWhenStopped);
    RegisterField("looping", looping);
    RegisterField("speed", speed);
    RegisterField("time", time);
}

AnimationManager::~AnimationManager() = default;

const Engine::Model::AnimationClip* AnimationManager::FindClip(
    const std::string& name) const
{
    for (const auto& candidate : clips)
        if (name.empty() || candidate.clipName == name)
            return &candidate;
    return nullptr;
}

std::vector<const Engine::Model::AnimationClip*>
AnimationManager::GetAvailableClips() const
{
    std::vector<const Engine::Model::AnimationClip*> result;
    result.reserve(clips.size());
    for (const auto& candidate : clips) result.push_back(&candidate);
    return result;
}

std::vector<Engine::Model::RigAsset> AnimationManager::LoadRigAssets() const
{
    std::vector<Engine::Model::RigAsset> result;
    for (const auto& path : rigPaths)
        for (auto& rig : Engine::Model::RigAsset::LoadAll(path))
            result.push_back(std::move(rig));
    return result;
}

void AnimationManager::InstallEmbeddedClips(
    std::vector<Engine::Model::AnimationClip> imported)
{
    EndEditorPreview();
    rigPaths.clear();
    animationPaths.clear();
    m_externalClipNames.clear();
    clips = std::move(imported);
}

void AnimationManager::RefreshRigClips(bool remap)
{
    clips.erase(std::remove_if(clips.begin(), clips.end(),
        [&](const auto& item)
        { return m_externalClipNames.count(item.clipName) != 0; }), clips.end());
    m_externalClipNames.clear();
    Model* model = remap && Owner ? ResolveModel() : nullptr;
    std::unordered_set<std::string> loadedPaths;
    for (const auto& rig : LoadRigAssets())
        for (const auto& path : rig.animationPaths)
            if (loadedPaths.insert(path).second)
            if (auto asset = Engine::Model::AnimationClipAsset::Load(path))
            {
                if (model)
                    asset->clip = Engine::Model::AnimationRigMapping::Map(
                        *asset, *model, rig).clip;
                auto found = std::find_if(clips.begin(), clips.end(),
                    [&](const auto& item)
                    { return item.clipName == asset->clip.clipName; });
                const std::string name = asset->clip.clipName;
                if (found == clips.end()) clips.push_back(std::move(asset->clip));
                else *found = std::move(asset->clip);
                m_externalClipNames.insert(name);
            }
    const auto target = model && !animationPaths.empty()
        ? ReferencedTargetRig(*model) : Engine::Model::RigAsset();
    for (const auto& path : animationPaths)
        if (loadedPaths.insert(path).second)
            if (auto asset = Engine::Model::AnimationClipAsset::Load(path))
            {
                if (model)
                    asset->clip = Engine::Model::AnimationRigMapping::Map(*asset, *model, target,
                        SameBindHierarchy(*asset, target)).clip;
                const std::string name = asset->clip.clipName;
                auto found = std::find_if(clips.begin(), clips.end(),
                    [&](const auto& item) { return item.clipName == name; });
                if (found == clips.end()) clips.push_back(std::move(asset->clip));
                else *found = std::move(asset->clip);
                m_externalClipNames.insert(name);
            }
}

bool AnimationManager::AddAnimationAsset(const std::string& path, std::string& error)
{
    const auto asset = Engine::Model::AnimationClipAsset::Load(path);
    if (!asset) { error = "Could not load animation asset: " + path; return false; }
    auto* model = ResolveModel();
    if (!model) { error = "Assign a Model or skeleton hierarchy before attaching an animation."; return false; }
    const auto target = ReferencedTargetRig(*model);
    const auto mapped = Engine::Model::AnimationRigMapping::Map(*asset, *model, target,
        SameBindHierarchy(*asset, target));
    if (mapped.clip.channels.empty() && mapped.clip.visibility.empty() &&
        mapped.clip.ikSwitches.empty() && mapped.clip.componentMorphs.empty() && mapped.clip.rigParameters.empty() &&
        mapped.clip.limbs.empty() && mapped.clip.controllers.empty())
    { error = "Animation has no compatible channels for the selected model."; return false; }
    if (std::find(animationPaths.begin(), animationPaths.end(), path) == animationPaths.end())
        animationPaths.push_back(path);
    RefreshRigClips();
    clip = asset->clip.clipName;
    baseAnimationEnabled = true;
    timelinePlayback = false;
    time = 0.f;
    MarkConfigurationDirty();
    error.clear();
    return true;
}

Model* AnimationManager::ResolveModel() const
{
    const uint64_t structureRevision = Owner && Owner->GetScene()
        ? Owner->GetScene()->GetStructureRevision() : 0;
    const uint64_t configurationRevision = GetConfigurationRevision();
    if (m_modelCacheValid &&
        m_cachedStructureRevision == structureRevision &&
        m_cachedConfigurationRevision == configurationRevision)
        return m_cachedModel;

    Model* model = modelReference.IsAssigned()
        ? Engine::Core::ResolveComponentReference<Model>(Owner, modelReference) : nullptr;
    if (!modelReference.IsAssigned())
        for (Engine::Core::Object* current = Owner; current && !model;
            current = current->Parent)
            model = current->GetComponent<Model>();
    m_cachedModel = model;
    m_cachedStructureRevision = structureRevision;
    m_cachedConfigurationRevision = configurationRevision;
    m_modelCacheValid = true;
    return m_cachedModel;
}

void AnimationManager::RefreshSceneBindings(Model* model)
{
    Engine::Core::Object* root = model ? model->Owner : nullptr;
    const uint64_t revision = root && root->GetScene()
        ? root->GetScene()->GetStructureRevision() : 0;
    if (root == m_cachedBindingRoot &&
        revision == m_cachedBindingStructureRevision)
        return;
    m_cachedBindingRoot = root;
    m_cachedBindingStructureRevision = revision;
    m_scratch->morphWeights.clear();
    m_meshesByPath.clear();
    m_morphMeshes.clear();
    m_visibleMeshes.clear();
    m_materialMorphs.clear();
    m_spriteWarps.clear();
    m_skeletons.clear();
    const auto collect = [&](auto&& self, Engine::Core::Object* object,
        const std::string& path) -> void
    {
        if (!object) return;
        if (auto* mesh = object->GetComponent<Mesh>())
        {
            m_meshesByPath.emplace(path, mesh);
            m_visibleMeshes.push_back(mesh);
            if (mesh->HasMorphTargets())
                m_morphMeshes.emplace_back(path, mesh);
        }
        if (auto* material = object->GetComponent<MaterialPropertyMorph>())
            m_materialMorphs.push_back(material);
        if (auto* warp = object->GetComponent<SpriteWarp>()) m_spriteWarps.push_back(warp);
        if (auto* skeleton = object->GetComponent<Skeleton>()) m_skeletons.push_back(skeleton);
        for (auto* child : object->Children)
            self(self, child, path.empty() ? child->name :
                path + "/" + child->name);
    };
    collect(collect, root, "");
}

// The skeletons get what the bones' objects cannot hold. A control rig that poses the bones after
// this writes its own.
void AnimationManager::WriteSkews()
{
    const auto& pose = m_scratch->finalPose;
    const bool any = std::any_of(pose.activeNodes.begin(), pose.activeNodes.end(), [&](unsigned node) { return pose.nodes[node].hasSkew; });
    if (!any && !m_wroteSkews) return;
    m_wroteSkews = any;
    for (auto* skeleton : m_skeletons)
    {
        skeleton->jointSkews.assign(any ? skeleton->jointNodes.size() : 0, glm::mat4(1.f));
        for (size_t joint = 0; joint < skeleton->jointSkews.size(); ++joint)
            if (const auto* node = pose.Find(skeleton->jointNodes[joint]); node && node->hasSkew) skeleton->jointSkews[joint] = glm::mat4(node->skew);
    }
}

void AnimationManager::Start()
{
    RefreshRigClips();
    m_cachedBindingRoot = nullptr;
    m_meshesByPath.clear();
    m_morphMeshes.clear();
    m_visibleMeshes.clear();
    m_materialMorphs.clear();
    m_spriteWarps.clear();
    m_skeletons.clear();
    m_restPose.clear();
    m_restMorphs.clear();
    m_restMorphsByMesh.clear();
    Model* model = ResolveModel();
    if (!model) return;
    // The rest pose must not contain what a control rig adds.
    if (auto* controls = model->Owner ? model->Owner->GetComponent<ControlRig>() : nullptr)
        controls->RemoveOffsets();
    RefreshSceneBindings(model);
    const std::vector<Engine::Core::Object*>& nodes = model->ResolveNodes();
    for (ReusablePose* pose : { &m_scratch->basePose,
        &m_scratch->finalPose })
    {
        pose->nodes.resize(nodes.size());
        pose->activeNodes.reserve(nodes.size());
    }
    for (unsigned index = 0; index < nodes.size(); ++index)
        if (Engine::Core::Object* object = nodes[index])
            m_restPose[index] = { object->transform.position,
                EulerQuaternion(object->transform.rotation), object->transform.scale };
    const auto captureMorphs = [&](auto&& self, Engine::Core::Object* object,
        const std::string& path) -> void
    {
        if (!object) return;
        if (const auto* mesh = object->GetComponent<Mesh>();
            mesh && mesh->HasMorphTargets())
        {
            m_restMorphs.emplace(mesh->GetMorphNodeIndex(), mesh->GetMorphWeights());
            m_restMorphsByMesh.emplace(path, mesh->GetMorphWeights());
        }
        for (Engine::Core::Object* child : object->Children)
            self(self, child, path.empty() ? child->name :
                path + "/" + child->name);
    };
    captureMorphs(captureMorphs, model->Owner, "");
    for (const auto& [nodeIndex, weights] : m_restMorphs)
        if (nodeIndex < nodes.size())
            for (ReusablePose* pose : { &m_scratch->basePose,
                &m_scratch->finalPose })
                pose->nodes[nodeIndex].weights.reserve(weights.size());
    if (clip.empty() && baseAnimationEnabled && !timelinePlayback)
    {
        const auto* first = FindClip();
        if (first) clip = first->clipName;
    }
}

void AnimationManager::Play(const std::string& clipName, float fadeSeconds)
{
    if (clipName.empty() || (baseAnimationEnabled && clipName == clip)) return;
    baseAnimationEnabled = true;
    timelinePlayback = false;
    if (!clip.empty() && fadeSeconds > 0.f)
    {
        m_previousClip = clip;
        m_previousTime = time;
        m_fadeDuration = fadeSeconds;
        m_fadeElapsed = 0.f;
    }
    else
    {
        m_previousClip.clear();
        m_fadeDuration = m_fadeElapsed = 0.f;
    }
    clip = clipName;
    time = 0.f;
    playing = true;
}

void AnimationManager::BeginEditorPreview()
{
    m_editorPreviewRunning = true;
    playing = true;
    // Capture the current bind pose before the first edit-mode sample.
    if (m_restPose.empty()) Start();
    Tick(0.f);
}

void AnimationManager::Update()
{
    Tick(Owner && Owner->GetScene()
        ? Owner->GetScene()->GetDeltaTime() : 0.f);
}

void AnimationManager::Tick(float frameDelta)
{
    // The editor's mesh-edit pose overlay freezes animation playback.
    if (Owner && Owner->GetScene())
        if (const auto* renderer = Engine::Rendering::RenderSystem::Find(*Owner->GetScene());
            renderer && renderer->GetViewOverlays().meshEditPose) return;
    if (!playing && holdCurrentPoseWhenStopped)
        return;
    if (m_restPose.empty()) Start();
    frameDelta = std::max(frameDelta, 0.f);
    const float delta = playing ? frameDelta : 0.f;
    if (timelinePlayback) timelineTime = std::max(0.f, timelineTime + delta * speed);
    const auto layerActive = [&](const Layer& layer)
    {
        if (!layer.enabled) return false;
        if (!timelinePlayback) return true;
        const auto* animation = FindClip(layer.clip);
        if (!animation) return false;
        const float elapsed = (timelineTime - layer.startSeconds) * std::abs(layer.speed);
        return timelineTime >= layer.startSeconds &&
            ((layer.looping && layer.repeatCount == 0) ||
             elapsed <= std::max(.01f, animation->duration) *
                (layer.looping ? std::max(1, layer.repeatCount) : 1));
    };
    const auto resolveAnimation = [this](const std::string& clipName)
    { return FindClip(clipName); };
    static const Engine::Model::AnimationClip restAnimation;
    const Engine::Model::AnimationClip* animation = baseAnimationEnabled
        ? resolveAnimation(clip) : &restAnimation;
    if (!animation)
    {
        if (Model* currentModel = ResolveModel())
            if (currentModel->Owner)
            {
                if (auto* constraints = currentModel->Owner->GetComponent<RigConstraints>())
                    constraints->SetAnimatedIkSwitches({});
                if (auto* morphs = currentModel->Owner->GetComponent<RigMorphControls>())
                    morphs->SetAnimatedMorphWeights({});
                if (auto* controls = currentModel->Owner->GetComponent<ControlRig>())
                    controls->SetAnimatedValues({}, controls->RigWeight());
                const auto clearMorphs = [&](auto&& self, Engine::Core::Object* object) -> void
                {
                    if (auto* warp = object->GetComponent<SpriteWarp>()) warp->SetAnimatedMorphWeights({});
                    if (auto* material = object->GetComponent<MaterialPropertyMorph>())
                        material->SetAnimatedMorphWeights({});
                    for (auto* child : object->Children) self(self, child);
                };
                clearMorphs(clearMorphs, currentModel->Owner);
            }
        return;
    }
    Model* model = ResolveModel();
    if (!model) return;
    RefreshSceneBindings(model);
    const size_t nodeCount = model->GetNodeCount();
    time = AdvanceTime(time, delta, speed,
        looping && animation->looping, animation);
    ReusablePose& basePose = m_scratch->basePose;
    ReusablePose& finalPose = m_scratch->finalPose;
    m_scratch->sampleCacheUsed = 0;
    SampleAnimation(animation, time, nodeCount, basePose,
        m_scratch->channelValues);

    if (!m_previousClip.empty() && m_fadeDuration > 0.f)
    {
        const Engine::Model::AnimationClip* previousAnimation =
            resolveAnimation(m_previousClip);
        m_previousTime = AdvanceTime(m_previousTime, delta, speed,
            looping && (!previousAnimation || previousAnimation->looping),
            previousAnimation);
        m_fadeElapsed += delta;
        const float blend = std::clamp(m_fadeElapsed / m_fadeDuration, 0.f, 1.f);
        const ReusablePose& previousPose = CachedSample(*m_scratch,
            previousAnimation, m_previousTime, nodeCount);
        for (const auto& [nodeIndex, rest] : m_restPose)
        {
            NodePose& output = basePose.Get(nodeIndex);
            const NodePose* old = previousPose.Find(nodeIndex);
            output.translation = glm::mix(old && old->hasTranslation ? old->translation : rest.translation,
                output.hasTranslation ? output.translation : rest.translation, blend);
            output.rotation = glm::normalize(glm::slerp(
                old && old->hasRotation ? old->rotation : rest.rotation,
                output.hasRotation ? output.rotation : rest.rotation, blend));
            output.scale = glm::mix(old && old->hasScale ? old->scale : rest.scale,
                output.hasScale ? output.scale : rest.scale, blend);
            output.hasTranslation = output.hasRotation = output.hasScale = true;
            if (output.hasSkew || (old && old->hasSkew))
            {
                output.skew = Mixed(old ? old->skew : glm::mat3(1.f), output.skew, blend);
                output.hasSkew = true;
            }
        }
        for (const auto& [nodeIndex, restWeights] : m_restMorphs)
        {
            NodePose& output = basePose.Get(nodeIndex);
            const NodePose* old = previousPose.Find(nodeIndex);
            const std::vector<float>& oldWeights = old && old->hasWeights
                ? old->weights : restWeights;
            const bool useOutputWeights = output.hasWeights;
            const size_t newWeightCount = useOutputWeights
                ? output.weights.size() : restWeights.size();
            output.weights.resize(std::max(oldWeights.size(), newWeightCount), 0.f);
            for (size_t i = 0; i < output.weights.size(); ++i)
            {
                const float oldValue = i < oldWeights.size() ? oldWeights[i] : 0.f;
                const float newValue = useOutputWeights && i < newWeightCount
                    ? output.weights[i]
                    : (i < restWeights.size() ? restWeights[i] : 0.f);
                output.weights[i] = oldValue + (newValue - oldValue) * blend;
            }
            output.hasWeights = true;
        }
        if (blend >= 1.f)
        {
            m_previousClip.clear();
            m_fadeDuration = m_fadeElapsed = 0.f;
        }
    }

    finalPose.Reset();
    for (const auto& [nodeIndex, rest] : m_restPose)
    {
        NodePose& result = finalPose.Get(nodeIndex);
        result.hasTranslation = result.hasRotation = result.hasScale = true;
        result.translation = rest.translation;
        result.rotation = rest.rotation;
        result.scale = rest.scale;
        if (const NodePose* found = basePose.Find(nodeIndex))
        {
            if (found->hasTranslation) result.translation = found->translation;
            if (found->hasRotation) result.rotation = found->rotation;
            if (found->hasScale) result.scale = found->scale;
            result.hasSkew = found->hasSkew;
            result.skew = found->skew;
        }
    }
    for (const auto& [nodeIndex, restWeights] : m_restMorphs)
    {
        NodePose& result = finalPose.Get(nodeIndex);
        result.hasWeights = true;
        result.weights = restWeights;
        if (const NodePose* found = basePose.Find(nodeIndex);
            found && found->hasWeights)
            result.weights = found->weights;
    }

    m_scratch->layerMasks.resize(layers.size());
    for (size_t layerIndex = 0; layerIndex < layers.size(); ++layerIndex)
    {
        Layer& layer = layers[layerIndex];
        if (!layerActive(layer) || layer.weight <= 0.f) continue;
        const Engine::Model::AnimationClip* layerAnimation =
            resolveAnimation(layer.clip);
        if (!layerAnimation) continue;
        if (timelinePlayback)
        {
            const float length = std::max(.01f, layerAnimation->duration);
            const float elapsed = std::max(0.f, (timelineTime - layer.startSeconds) * std::abs(layer.speed));
            layer.time = layer.looping ? std::fmod(elapsed, length) : std::min(elapsed, length);
            if (layer.speed < 0.f) layer.time = length - layer.time;
        }
        else
            layer.time = AdvanceTime(layer.time, delta, layer.speed,
                layer.looping && layerAnimation->looping, layerAnimation);
        AnimationManagerScratch::LayerMaskCache& mask =
            m_scratch->layerMasks[layerIndex];
        if (!mask.Matches(layer, nodeCount))
            mask.Rebuild(layer, nodeCount);
        const ReusablePose& layerPose =
            layerAnimation == animation &&
            std::memcmp(&layer.time, &time, sizeof(time)) == 0
                ? basePose
                : CachedSample(*m_scratch, layerAnimation, layer.time,
                    nodeCount);
        const float layerWeight = std::clamp(layer.weight, 0.f, 1.f);
        for (const unsigned nodeIndex : layerPose.activeNodes)
        {
            const NodePose& sampled = layerPose.nodes[nodeIndex];
            if (!mask.Includes(nodeIndex)) continue;
            NodePose& result = finalPose.Get(nodeIndex);
            if (const auto restFound = m_restPose.find(nodeIndex); restFound != m_restPose.end())
            {
                const RestTransform& rest = restFound->second;
                if (sampled.hasTranslation)
                    result.translation = layer.additive
                        ? result.translation + (sampled.translation - rest.translation) * layerWeight
                        : glm::mix(result.translation, sampled.translation, layerWeight);
                if (sampled.hasRotation)
                    result.rotation = layer.additive
                        ? glm::normalize(result.rotation * glm::slerp(
                            glm::quat(1.f, 0.f, 0.f, 0.f),
                            sampled.rotation * glm::inverse(rest.rotation), layerWeight))
                        : glm::normalize(glm::slerp(result.rotation, sampled.rotation, layerWeight));
                if (sampled.hasScale)
                    result.scale = layer.additive
                        ? result.scale * glm::mix(glm::vec3(1.f), sampled.scale /
                            glm::max(glm::abs(rest.scale), glm::vec3(0.00001f)), layerWeight)
                        : glm::mix(result.scale, sampled.scale, layerWeight);
                // A layer that poses a bone takes away what the one below it could not hold.
                if (sampled.hasSkew || (result.hasSkew && !layer.additive && (sampled.hasRotation || sampled.hasScale)))
                {
                    result.skew = layer.additive ? result.skew * Mixed(glm::mat3(1.f), sampled.skew, layerWeight) : Mixed(result.skew, sampled.skew, layerWeight);
                    result.hasSkew = true;
                }
            }
            if (sampled.hasWeights)
            {
                const auto restWeights = m_restMorphs.find(nodeIndex);
                result.weights.resize(std::max(result.weights.size(), sampled.weights.size()), 0.f);
                for (size_t i = 0; i < result.weights.size(); ++i)
                {
                    const float sampledValue = i < sampled.weights.size() ? sampled.weights[i] : 0.f;
                    const float restValue = restWeights != m_restMorphs.end() &&
                        i < restWeights->second.size() ? restWeights->second[i] : 0.f;
                    result.weights[i] = layer.additive
                        ? result.weights[i] + (sampledValue - restValue) * layerWeight
                        : result.weights[i] + (sampledValue - result.weights[i]) * layerWeight;
                }
                result.hasWeights = true;
            }
        }
    }

    const std::vector<Engine::Core::Object*>& nodes = model->ResolveNodes();
    for (const unsigned nodeIndex : finalPose.activeNodes)
    {
        const NodePose& pose = finalPose.nodes[nodeIndex];
        if (Engine::Core::Object* target = nodeIndex < nodes.size()
            ? nodes[nodeIndex] : nullptr)
        {
            using Transform = Engine::Components::Transform;
            if (pose.hasTranslation &&
                !target->transform.HasEditorOverride(Transform::EditorPosition))
                target->transform.position = pose.translation;
            if (pose.hasRotation &&
                !target->transform.HasEditorOverride(Transform::EditorRotation))
                target->transform.rotation = QuaternionEuler(pose.rotation);
            if (pose.hasScale &&
                !target->transform.HasEditorOverride(Transform::EditorScale))
                target->transform.scale = pose.scale;
        }
    }
    WriteSkews();
    // Limb controls are evaluated after ordinary FK channels have populated the
    // transforms. Their result can therefore be baked to those same channels.
    if (model->Owner)
    {
        const glm::mat4 modelWorld = model->Owner->transform.GetWorldMatrix();
        const auto applyLimbs = [&](const Engine::Model::AnimationClip& source,
            float sampleTime, float layerWeight)
        {
            for (const auto& limb : source.limbs)
            {
                if (limb.upper >= nodes.size() || limb.lower >= nodes.size() ||
                    limb.tip >= nodes.size()) continue;
                auto* upper = nodes[limb.upper];
                auto* lower = nodes[limb.lower];
                auto* tip = nodes[limb.tip];
                if (!upper || !lower || !tip ||
                    lower->Parent != upper || tip->Parent != lower) continue;
                const auto key = Engine::Model::AnimationClip::SampleLimb(limb, sampleTime);
                const glm::mat4 space = Engine::Model::LimbSpaceMatrix(
                    key, modelWorld, *upper, nodes);
                const glm::vec3 target = Engine::Model::LimbWorldPoint(space, key.target);
                const glm::vec3 pole = Engine::Model::LimbWorldPoint(space, key.pole);
                TwoBoneIK::Blend(*upper, *lower, *tip, target, pole,
                    Engine::Model::LimbSpaceRotation(space) * key.rotation,
                    key.blend * layerWeight);
            }
        };
        applyLimbs(*animation, time, 1.f);
        for (const Layer& layer : layers)
            if (layerActive(layer) && layer.weight > 0.f)
                if (const auto* layerClip = resolveAnimation(layer.clip))
                    applyLimbs(*layerClip, layer.time,
                        std::clamp(layer.weight, 0.f, 1.f));
    }
    std::unordered_set<unsigned> legacyMorphNodes;
    const auto includeLegacyMorphs = [&](const Engine::Model::AnimationClip* source)
    {
        if (!source) return;
        for (const auto& channel : source->channels)
            if (channel.path == Engine::Model::AnimationChannel::Path::Weights &&
                channel.targetMesh.empty())
                legacyMorphNodes.insert(channel.nodeIndex);
    };
    includeLegacyMorphs(animation);
    for (const Layer& layer : layers)
        if (layerActive(layer) && layer.weight > 0.f)
            includeLegacyMorphs(resolveAnimation(layer.clip));
    for (const auto& [path, mesh] : m_morphMeshes)
    {
        auto& weights = m_scratch->morphWeights[mesh];
        weights = mesh->GetMorphWeights();
        if (legacyMorphNodes.count(mesh->GetMorphNodeIndex()))
        {
            if (const NodePose* found = finalPose.Find(
                    mesh->GetMorphNodeIndex()); found && found->hasWeights)
                weights = found->weights;
        }
        else if (const auto rest = m_restMorphsByMesh.find(path);
            rest != m_restMorphsByMesh.end())
            weights = rest->second;
    }
    // Named mesh channels can coexist on separate primitive objects even when
    // those primitives share a model node and an ordinary node-index channel.
    std::unordered_set<std::string> targetedMeshes;
    const auto resetTargeted = [&](const Engine::Model::AnimationClip* source)
    {
        if (!source) return;
        for (const auto& channel : source->channels)
            if (channel.path == Engine::Model::AnimationChannel::Path::Weights &&
                !channel.targetMesh.empty() &&
                targetedMeshes.insert(channel.targetMesh).second)
                if (const auto mesh = m_meshesByPath.find(channel.targetMesh);
                    mesh != m_meshesByPath.end())
                    if (const auto rest = m_restMorphsByMesh.find(channel.targetMesh);
                        rest != m_restMorphsByMesh.end())
                        m_scratch->morphWeights[mesh->second] = rest->second;
    };
    resetTargeted(animation);
    for (const Layer& layer : layers)
        if (layerActive(layer) && layer.weight > 0.f)
            resetTargeted(resolveAnimation(layer.clip));
    const auto applyTargeted = [&](const Engine::Model::AnimationClip* source,
        float sampleTime, float weight)
    {
        if (!source) return;
        for (const auto& channel : source->channels)
        {
            if (channel.path != Engine::Model::AnimationChannel::Path::Weights ||
                channel.targetMesh.empty()) continue;
            const auto target = m_meshesByPath.find(channel.targetMesh);
            if (target == m_meshesByPath.end() ||
                target->second->GetMorphTargets().size() != channel.valueWidth)
                continue;
            auto& sampled = m_scratch->channelValues;
            Sample(channel, sampleTime, sampled);
            if (sampled.size() != channel.valueWidth) continue;
            if (weight < 1.f)
            {
                const auto& current = m_scratch->morphWeights[target->second];
                for (size_t i = 0; i < sampled.size(); ++i)
                    sampled[i] = glm::mix(i < current.size() ? current[i] :
                        0.f, sampled[i], weight);
            }
            m_scratch->morphWeights[target->second] = sampled;
        }
    };
    applyTargeted(animation, time, 1.f);
    for (const Layer& layer : layers)
        if (layerActive(layer) && layer.weight > 0.f)
            applyTargeted(resolveAnimation(layer.clip), layer.time,
                std::clamp(layer.weight, 0.f, 1.f));
    // Publish the final blend once. Resetting GPU weights to rest and then
    // uploading each layer caused redundant uploads and collider revisions.
    auto* controls = model->Owner ? model->Owner->GetComponent<ControlRig>() : nullptr;
    if (controls)
    {
        std::unordered_map<std::string, float> values;
        const auto sampleParameters = [&](const Engine::Model::AnimationClip* source,
            float sampleTime, float layerWeight)
        {
            if (!source) return;
            for (const auto& track : source->rigParameters)
            {
                const auto* parameter = controls->FindParameter(track.name);
                if (!parameter || track.times.empty() || track.times.size() != track.weights.size()) continue;
                // A toggle or choice switches at its key.
                const float sampled = ControlRig::Sample(*parameter, track, sampleTime);
                float weight = layerWeight;
                if (parameter->kind != ControlRig::ParameterKind::Slider)
                {
                    if (weight < .5f) continue;
                    weight = 1.f;
                }
                const auto below = values.find(track.name);
                values[track.name] = weight >= 1.f ? sampled : glm::mix(
                    below == values.end() ? parameter->value : below->second, sampled, weight);
            }
        };
        sampleParameters(animation, time, 1.f);
        for (const Layer& layer : layers)
            if (layerActive(layer) && layer.weight > 0.f)
                sampleParameters(resolveAnimation(layer.clip), layer.time, std::clamp(layer.weight, 0.f, 1.f));
        // Clips that move the controls of the character's own rig, and clips that move its bones.
        float rigWeight = baseAnimationEnabled && !animation->LeavesBonesToRig() ? 0.f : 1.f;
        for (const Layer& layer : layers)
            if (layerActive(layer) && layer.weight > 0.f)
                if (const auto* source = resolveAnimation(layer.clip))
                    rigWeight = glm::mix(rigWeight, source->LeavesBonesToRig() ? 1.f : 0.f, std::clamp(layer.weight, 0.f, 1.f));
        controls->SetAnimatedValues(std::move(values), rigWeight);
    }
    for (auto& [mesh, weights] : m_scratch->morphWeights)
    {
        if (controls) controls->DriveMorphs(*mesh, weights);
        mesh->SetMorphWeights(weights);
    }
    bool visible = SampleVisibility(*animation, time);
    for (const Layer& layer : layers)
        if (layerActive(layer) && layer.weight >= 0.5f)
            if (const auto* layerClip = resolveAnimation(layer.clip);
                layerClip && !layerClip->visibility.empty())
                visible = SampleVisibility(*layerClip, layer.time);
    for (auto* mesh : m_visibleMeshes)
        mesh->SetAnimationVisible(visible);
    std::unordered_map<std::string, float> componentWeights;
    const auto sampleComponentMorphs = [&](const Engine::Model::AnimationClip* source,
        float sampleTime, float layerWeight)
    {
        if (!source) return;
        for (const auto& track : source->componentMorphs)
        {
            const float sampled = Engine::Model::AnimationCurve::Sample(track, sampleTime);
            const auto existing = componentWeights.find(track.name);
            componentWeights[track.name] = layerWeight >= 1.f ? sampled :
                glm::mix(existing == componentWeights.end() ? 0.f : existing->second,
                    sampled, layerWeight);
        }
    };
    sampleComponentMorphs(animation, time, 1.f);
    for (const Layer& layer : layers)
        if (layerActive(layer) && layer.weight > 0.f)
            sampleComponentMorphs(resolveAnimation(layer.clip), layer.time,
                std::clamp(layer.weight, 0.f, 1.f));
    for (auto* material : m_materialMorphs)
        material->SetAnimatedMorphWeights(componentWeights);
    for (auto* warp : m_spriteWarps) warp->SetAnimatedMorphWeights(componentWeights);
    if (auto* morphs = model->Owner->GetComponent<RigMorphControls>())
        morphs->SetAnimatedMorphWeights(componentWeights);
    std::unordered_map<std::string, bool> switches;
    using RigIkOverride = Engine::Model::AnimationClip::RigIkOverride;
    RigIkOverride rigIkOverride = RigIkOverride::UseModel;
    const auto sampleSwitches = [&](const Engine::Model::AnimationClip* source,
        float sampleTime)
    {
        if (!source) return;
        if (source->rigIkOverride != RigIkOverride::UseModel)
            rigIkOverride = source->rigIkOverride;
        for (const auto& key : source->ikSwitches)
        {
            if (key.time > sampleTime) break;
            switches[key.name] = key.enabled;
        }
    };
    sampleSwitches(animation, time);
    for (const Layer& layer : layers)
        if (layerActive(layer) && layer.weight >= 0.5f)
            sampleSwitches(resolveAnimation(layer.clip), layer.time);
    if (rigIkOverride != RigIkOverride::UseModel)
    {
        const auto overrideChains = [&](const auto& chains)
        {
            for (const auto& chain : chains)
                if (const auto* controller = model->ResolveNode(chain.controllerNodeIndex))
                    switches[controller->name] = rigIkOverride == RigIkOverride::Enabled;
        };
        if (const auto* constraints = model->Owner->GetComponent<RigConstraints>())
            overrideChains(constraints->ikChains);
    }
    if (auto* constraints = model->Owner->GetComponent<RigConstraints>())
        constraints->SetAnimatedIkSwitches(switches);
}

AnimationManager::JsonValue AnimationManager::Serialize() const
{
    JsonValue result = Component::Serialize();
    result.Set("clip", JsonValue(clip));
    result.Set("baseAnimationEnabled", JsonValue(baseAnimationEnabled));
    result.Set("timelinePlayback", JsonValue(timelinePlayback));
    result.Set("timelineTime", JsonValue(timelineTime));
    JsonValue serializedClips = JsonValue::MakeArray();
    for (const auto& item : clips)
        if (!m_externalClipNames.count(item.clipName))
            serializedClips.Push(item.Serialize());
    result.Set("clips", std::move(serializedClips));
    JsonValue serializedRigs = JsonValue::MakeArray();
    for (const auto& path : rigPaths)
        serializedRigs.Push(JsonValue(path));
    result.Set("rigPaths", std::move(serializedRigs));
    JsonValue serializedAnimations = JsonValue::MakeArray();
    for (const auto& path : animationPaths) serializedAnimations.Push(JsonValue(path));
    result.Set("animationPaths", std::move(serializedAnimations));
    JsonValue serializedLayers = JsonValue::MakeArray();
    for (const Layer& layer : layers)
    {
        JsonValue mask = JsonValue::MakeArray();
        for (unsigned node : layer.nodeMask)
            mask.Push(JsonValue(static_cast<int>(node)));
        serializedLayers.Push(JsonValue::MakeObject().Set("clip", JsonValue(layer.clip))
            .Set("weight", JsonValue(layer.weight)).Set("speed", JsonValue(layer.speed))
            .Set("time", JsonValue(layer.time)).Set("enabled", JsonValue(layer.enabled))
            .Set("looping", JsonValue(layer.looping)).Set("additive", JsonValue(layer.additive))
            .Set("nodeMask", std::move(mask))
            .Set("startSeconds", JsonValue(layer.startSeconds))
            .Set("repeatCount", JsonValue(layer.repeatCount)));
    }
    result.Set("layers", std::move(serializedLayers));
    return result;
}

void AnimationManager::Deserialize(const JsonValue& value)
{
    EndEditorPreview();
    Component::Deserialize(value);
    clip = value["clip"].AsString();
    baseAnimationEnabled = !value.Has("baseAnimationEnabled") ||
        value["baseAnimationEnabled"].AsBool();
    timelinePlayback = value.Has("timelinePlayback") && value["timelinePlayback"].AsBool();
    timelineTime = value["timelineTime"].AsFloat();
    clips.clear();
    m_externalClipNames.clear();
    rigPaths.clear();
    for (size_t i = 0; i < value["rigPaths"].ArraySize(); ++i)
        rigPaths.push_back(value["rigPaths"].ArrayAt(i).AsString());
    animationPaths.clear();
    for (size_t i = 0; i < value["animationPaths"].ArraySize(); ++i)
        animationPaths.push_back(value["animationPaths"].ArrayAt(i).AsString());
    const JsonValue& serializedClips = value["clips"];
    clips.reserve(serializedClips.ArraySize());
    for (size_t i = 0; i < serializedClips.ArraySize(); ++i)
    {
        Engine::Model::AnimationClip item;
        item.Deserialize(serializedClips.ArrayAt(i));
        clips.push_back(std::move(item));
    }
    RefreshRigClips(false);
    layers.clear();
    const JsonValue& serializedLayers = value["layers"];
    for (size_t i = 0; i < serializedLayers.ArraySize(); ++i)
    {
        const JsonValue& item = serializedLayers.ArrayAt(i);
        Layer layer;
        layer.clip = item["clip"].AsString();
        layer.startSeconds = item["startSeconds"].AsFloat();
        layer.repeatCount = item["repeatCount"].AsInt();
        layer.weight = item["weight"].AsFloat();
        layer.speed = item["speed"].AsFloat();
        layer.time = item["time"].AsFloat();
        layer.enabled = !item.Has("enabled") || item["enabled"].AsBool();
        layer.looping = !item.Has("looping") || item["looping"].AsBool();
        layer.additive = item.Has("additive") && item["additive"].AsBool();
        for (size_t node = 0; node < item["nodeMask"].ArraySize(); ++node)
            layer.nodeMask.push_back(static_cast<unsigned>(item["nodeMask"].ArrayAt(node).AsInt()));
        layers.push_back(std::move(layer));
    }
}

void AnimationManager::UseDefaultPackPath()
{
    if (!packExportPath.empty()) return;
    const std::filesystem::path directory = rigPaths.empty()
        ? std::filesystem::path("Assets/Animations")
        : std::filesystem::path(rigPaths.front()).parent_path();
    packExportPath = (directory /
        ((Owner && !Owner->name.empty() ? Owner->name : "Animations") +
            ".animpack")).string();
}

std::vector<Engine::Core::Component::Action> AnimationManager::GetActions()
{
    return {
        { "Play Editor Preview", "Play the active clip in Edit mode", [this] {
            BeginEditorPreview();
            return ActionResult{ false, false, "Playing " + (clip.empty() ? std::string("the first clip") : clip) }; } },
        { "Stop Editor Preview", "Stop the clip that plays in Edit mode", [this] {
            EndEditorPreview();
            return ActionResult{ false, false, "Stopped" }; } },
        { "Export Animation Pack", "Save the clips and playback data to Pack Path", [this] {
            UseDefaultPackPath();
            std::string error;
            const auto pack = Engine::Model::AnimationPackAsset::Capture(*this);
            const bool saved = pack.Save(packExportPath, error);
            if (saved)
                Engine::Core::AssetRecord::Ensure(packExportPath, packExportPath,
                    { { "importer", std::string("animation-pack") } });
            packExportStatus = saved ? "Saved " + packExportPath : error;
            return ActionResult{ false, !saved, packExportStatus }; } },
        { "Import Animation Pack", "Add the clips and playback data of Pack Path", [this] {
            UseDefaultPackPath();
            std::string error;
            const auto pack = Engine::Model::AnimationPackAsset::Load(
                packExportPath, error);
            const bool applied = pack && pack->Apply(*this, error);
            packExportStatus = applied ? "Applied " + packExportPath : error;
            return ActionResult{ applied, !applied, packExportStatus }; } } };
}

bool AnimationManager::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    // The generic inspector calls virtual Serialize(), which builds a JSON
    // tree for every embedded key. Keep routine UI work independent of keys.
    bool changed = DrawReferenceProperty(ui, "modelReference", "Model Reference", modelReference);
    changed = ui.Checkbox("Playing", &playing) || changed;
    changed = ui.Checkbox("Hold Current Pose When Stopped", &holdCurrentPoseWhenStopped) || changed;
    changed = ui.Checkbox("Looping", &looping) || changed;
    changed = ui.DragFloat("Speed", &speed, .05f) || changed;
    changed = ui.DragFloat("Time", &time, .01f, 0.f) || changed;
    if (changed) MarkConfigurationDirty();
    DrawAction(ui, IsEditorPreviewRunning() ? "Stop Editor Preview" : "Play Editor Preview");
    const auto available = GetAvailableClips();
    if (!available.empty())
    {
        std::vector<const char*> names;
        names.reserve(available.size());
        int selected = 0;
        for (size_t index = 0; index < available.size(); ++index)
        {
            names.push_back(available[index]->clipName.c_str());
            if (available[index]->clipName == clip)
                selected = static_cast<int>(index);
        }
        if (ui.Combo("Active Animation", &selected, names.data(),
            static_cast<int>(names.size())))
        {
            Play(available[static_cast<size_t>(selected)]->clipName, 0.f);
            changed = true;
        }
    }
    const std::string clipCount = std::to_string(available.size()) +
        (available.size() == 1 ? " clip" : " clips");
    ui.ValueLabel("Clips", clipCount.c_str());
    ui.Indent(12.f);
    if (available.empty())
        ui.DisabledLabel("Drop a .anim asset on this object to add a clip.");
    for (const auto* item : available)
    {
        const std::string summary = std::to_string(item->channels.size()) +
            " channels  |  " + std::to_string(item->duration).substr(0, 5) +
            " s";
        ui.ValueLabel(item->clipName.c_str(), summary.c_str());
        ui.PushId(item);
        if (ui.Button("Edit Animation")) editAnimationRequest = item->clipName;
        ui.PopId();
    }
    ui.Unindent(12.f);
    for (const auto& path : animationPaths)
    {
        ui.PushId(&path);
        ui.ValueLabel("Clip Asset", path.c_str());
        ui.PopId();
    }
    if (ui.PropertyGroupHeader("Animation Pack", false))
    {
        UseDefaultPackPath();
        char destination[1024]{};
        strncpy_s(destination, sizeof(destination), packExportPath.c_str(), _TRUNCATE);
        if (ui.InputText("Pack Path", destination, sizeof(destination)))
            packExportPath = destination;
        changed = DrawAction(ui, "Export Animation Pack") || changed;
        changed = DrawAction(ui, "Import Animation Pack") || changed;
        if (!packExportStatus.empty())
            ui.ValueLabel("Pack", packExportStatus.c_str());
    }
    const std::string layersLabel = "Layers (" +
        std::to_string(layers.size()) + ")";
    if (!ui.PropertyGroupHeader(layersLabel.c_str(), false))
        return changed;
    size_t removeIndex = layers.size();
    for (size_t index = 0; index < layers.size(); ++index)
    {
        Layer& layer = layers[index];
        ui.PushId(&layer);
        const std::string title = layer.clip.empty()
            ? "Layer " + std::to_string(index + 1) : layer.clip;
        ui.PropertyGroupHeader(title.c_str(), true);
        ui.Indent(12.f);
        {
            char clipName[256]{};
            strncpy_s(clipName, sizeof(clipName), layer.clip.c_str(), _TRUNCATE);
            if (ui.InputText("Clip", clipName, sizeof(clipName)))
            {
                layer.clip = clipName;
                changed = true;
            }
            changed |= ui.Checkbox("Enabled", &layer.enabled);
            changed |= ui.Checkbox("Looping", &layer.looping);
            changed |= ui.Checkbox("Additive", &layer.additive);
            changed |= ui.DragFloat("Weight", &layer.weight, 0.01f, 0.f, 1.f);
            changed |= ui.DragFloat("Speed", &layer.speed, 0.05f, -10.f, 10.f);
            changed |= ui.DragFloat("Time", &layer.time, 0.01f, 0.f, 0.f);
            std::ostringstream maskText;
            for (size_t maskIndex = 0; maskIndex < layer.nodeMask.size(); ++maskIndex)
            {
                if (maskIndex) maskText << ',';
                maskText << layer.nodeMask[maskIndex];
            }
            char mask[512]{};
            strncpy_s(mask, sizeof(mask), maskText.str().c_str(), _TRUNCATE);
            if (ui.InputText("Node Mask", mask, sizeof(mask)))
            {
                layer.nodeMask.clear();
                std::istringstream input(mask);
                std::string token;
                while (std::getline(input, token, ','))
                    try { layer.nodeMask.push_back(static_cast<unsigned>(std::stoul(token))); }
                    catch (...) {}
                changed = true;
            }
            if (ui.Button("Remove Layer")) removeIndex = index;
        }
        ui.Unindent(12.f);
        ui.PopId();
    }
    if (removeIndex < layers.size())
    {
        layers.erase(layers.begin() + removeIndex);
        changed = true;
    }
    if (ui.Button("Add Layer"))
    {
        Layer layer;
        if (const auto* animation = FindClip())
            layer.clip = animation->clipName;
        layers.push_back(std::move(layer));
        changed = true;
    }
    return changed;
}
}
