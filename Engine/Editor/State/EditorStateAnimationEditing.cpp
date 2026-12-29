#include "pch.h"
#include "Editor/State/EditorState.h"
#include "Editor/Core/Animation/AnimationClipEditing.h"
#include "Editor/Core/Animation/AnimationClipMapping.h"
#include "Editor/Core/Animation/AnimationDocumentAccess.h"
#include "Editor/Core/Animation/AnimationTimelineVisuals.h"
#include "Core/Components/Animation/AnimationManager.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Animation/RigConstraints.h"
#include "Editor/Core/Animation/ControlRigOffsets.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Components/Transform.h"
#include "Core/Model/Animation/AnimationControlSpace.h"
#include "Core/Model/Animation/AnimationPackAsset.h"
#include "Core/Scene/Object.h"
#include "Editor/State/EditorStateDocuments.h"
#include "Core/Renderers/IEditorRenderer.h"
#include <filesystem>

// Edits of an animation document that its panels and the terminal's animation
// commands (Editor/Commands/EditorAnimation*Commands.cpp) share.
namespace Engine::Editor
{
using namespace AnimationDocumentAccess;
using namespace AnimationTimelineVisuals;

bool EditorState::MoveAnimationKeys(AnimationDocument& document, float delta)
{
    if (document.selectedKeys.empty()) return false;
    const size_t rig = document.selectedKeys.front().rigIndex;
    auto track = std::find_if(document.tracks.begin(),
        document.tracks.end(), [&](const auto& candidate)
        { return candidate.index == rig; });
    if (track == document.tracks.end()) return false;
    auto before = track->sourceManager->clips;
    auto moved = before;
    for (size_t clipIndex = 0; clipIndex < moved.size(); ++clipIndex)
    {
        std::vector<AnimationClipEditing::KeyRef> keys;
        for (const auto& key : document.selectedKeys)
            if (key.rigIndex == rig &&
                key.clipIndex == static_cast<int>(clipIndex))
                keys.push_back({ key.nodeIndex, key.time });
        if (!keys.empty() && !AnimationClipEditing::MoveKeys(
                moved[clipIndex], keys, delta)) return false;
    }
    track->sourceManager->clips = std::move(moved);
    if (document.rigIndex != rig) FocusAnimationRig(document, rig);
    for (auto& key : document.selectedKeys) key.time += delta;
    document.playheadSeconds = std::max(0.f,
        document.playheadSeconds + delta);
    RecordAnimationEdit(document, std::move(before));
    return true;
}

bool EditorState::DeleteAnimationKeys(AnimationDocument& document)
{
    if (document.selectedKeys.empty()) return false;
    const size_t rig = document.selectedKeys.front().rigIndex;
    auto track = std::find_if(document.tracks.begin(),
        document.tracks.end(), [&](const auto& candidate)
        { return candidate.index == rig; });
    if (track == document.tracks.end()) return false;
    auto before = track->sourceManager->clips;
    bool removed = false;
    for (const auto& key : document.selectedKeys)
        if (key.rigIndex == rig && key.clipIndex >= 0 &&
            key.clipIndex < static_cast<int>(
                track->sourceManager->clips.size()))
            removed |= AnimationClipEditing::DeleteBoneKey(
                track->sourceManager->clips[key.clipIndex],
                key.nodeIndex, key.time);
    if (!removed) return false;
    if (document.rigIndex != rig) FocusAnimationRig(document, rig);
    document.selectedKeys.clear();
    RecordAnimationEdit(document, std::move(before));
    return true;
}

void EditorState::SetPrimaryAnimation(AnimationDocument& document,
    size_t rigIndex, int clipIndex)
{
    for (auto& track : document.tracks)
        if (track.index == rigIndex)
        {
            AnimationTimelineEditing::Remove(track,
                clipIndex < 0 ? track.clipIndex : clipIndex);
            if (clipIndex >= 0)
            {
                track.clipIndex = clipIndex;
                track.startSeconds = 0.f;
                document.selectedKeys.clear();
                document.selectedRows.clear();
            }
            FocusAnimationRig(document, rigIndex);
            document.clipIndex = track.clipIndex;
            AnimationPlaybackChanged(document);
            return;
        }
}

void EditorState::SetAnimationOnTimeline(AnimationDocument& document,
    size_t rigIndex, int clipIndex, bool onTimeline)
{
    for (auto& track : document.tracks)
        if (track.index == rigIndex)
        {
            if (AnimationTimelineEditing::Contains(track, clipIndex) == onTimeline) return;
            if (!onTimeline) AnimationTimelineEditing::Remove(track, clipIndex);
            else if (track.clipIndex < 0) track.clipIndex = clipIndex;
            else track.stackedClips.push_back({clipIndex, 1.f});
            FocusAnimationRig(document, rigIndex);
            document.clipIndex = track.clipIndex;
            document.selectedKeys.clear();
            document.selectedRows.clear();
            AnimationPlaybackChanged(document);
            return;
        }
}

bool EditorState::SaveAnimationRigs(AnimationDocument& document)
{
    const size_t focused = document.rigIndex;
    const int clip = document.clipIndex;
    const std::string previousSnapshot = document.savedSnapshot;
    bool saved = true;
    for (const auto& track : document.tracks)
        if (track.selected)
        {
            FocusAnimationRig(document, track.index);
            if (!SaveAnimationDocument(document))
            { saved = false; break; }
        }
    FocusAnimationRig(document, focused);
    document.clipIndex = clip; // focusing a rig picks its primary clip
    if (!saved)
    {
        document.savedSnapshot = previousSnapshot;
        document.dirty = true;
        RefreshAnimationDocumentTitle(document);
    }
    return saved;
}

bool EditorState::SaveAnimationPack(AnimationDocument& document,
    const std::string& path)
{
    if (std::filesystem::path(path).extension() != ".animpack")
    {
        document.error = "Enter an .animpack file path.";
        return false;
    }
    for (const auto& track : document.tracks)
        if (track.index == document.rigIndex)
            AnimationTimelineEditing::Write(track, *document.sourceManager);
    auto pack = Engine::Model::AnimationPackAsset::Capture(*document.sourceManager);
    std::string ignored;
    if (auto previous = Engine::Model::AnimationPackAsset::Load(path, ignored))
        pack.sourceTracks = std::move(previous->sourceTracks);
    if (!pack.Save(path, document.error)) return false;
    document.error.clear();
    return true;
}

Engine::Model::RigAsset::Pose EditorState::CaptureAnimationPose(
    const AnimationDocument& document, const std::string& name,
    const std::unordered_set<unsigned>* nodes) const
{
    Engine::Model::RigAsset::Pose pose;
    pose.name = name;
    const ControlOffsetsRemoved offsets(document);
    const auto& palette = document.poseSkeleton->jointNodes;
    const auto& joints = document.poseSkeleton->ResolveJoints();
    for (size_t i = 0; i < palette.size() && i < joints.size(); ++i)
    {
        if (!joints[i] || (nodes && !nodes->count(palette[i]))) continue;
        const auto& transform = joints[i]->transform;
        pose.joints.push_back({palette[i], transform.position,
            glm::normalize(glm::quat(transform.rotation)), transform.scale});
    }
    return pose;
}

bool EditorState::ApplyAnimationPose(AnimationDocument& document,
    const Engine::Model::RigAsset::Pose& pose)
{
    const auto track = std::find_if(document.tracks.begin(), document.tracks.end(),
        [&](const auto& item) { return item.index == document.rigIndex; });
    if (track == document.tracks.end()) return false;
    const auto& palette = document.poseSkeleton->jointNodes;
    const auto& joints = document.poseSkeleton->ResolveJoints();
    const auto& restJoints = track->sourceSkeleton->ResolveJoints();
    const auto paletteIndex = [&](unsigned node) -> int
    {
        const auto found = std::find(palette.begin(), palette.end(), node);
        return found == palette.end() ? -1 : static_cast<int>(found - palette.begin());
    };
    auto* model = document.poseSkeleton->ResolveModel();
    const bool validClip = document.sourceManager && document.clipIndex >= 0 &&
        document.clipIndex < static_cast<int>(document.sourceManager->clips.size());
    if (document.poseKeyResult && (!validClip || !model))
    {
        document.error = "Choose an animation clip before keying a pose.";
        return false;
    }
    if (document.poseKeyResult &&
        !AnimationClipMapping::Inspect(document.sourceManager->clips[document.clipIndex],
            AnimationClipMapping::RigNodes(*document.poseSkeleton),
            AnimationClipMapping::ModelBones(*model)).issues.empty())
    {
        document.error = "Repair unresolved bone mappings before keying this clip.";
        return false;
    }
    const auto mirrorNode = [&](unsigned node)
    {
        if (!document.poseMirror) return node;
        for (const auto& pair : track->symmetryPairs)
        {
            if (pair.left == node) return pair.right;
            if (pair.right == node) return pair.left;
        }
        return node;
    };
    const auto mirrorVector = [](glm::vec3 value)
    { value.x = -value.x; return value; };
    const auto mirrorRotation = [](glm::quat value)
    { return glm::normalize(glm::quat(value.w, value.x, -value.y, -value.z)); };
    std::vector<unsigned> affected;
    const ControlOffsetsRemoved offsets(document);
    for (const auto& stored : pose.joints)
    {
        const int source = paletteIndex(stored.nodeIndex);
        const unsigned destinationNode = mirrorNode(stored.nodeIndex);
        const int destination = paletteIndex(destinationNode);
        if (source < 0 || destination < 0 ||
            source >= static_cast<int>(restJoints.size()) ||
            destination >= static_cast<int>(restJoints.size()) ||
            !restJoints[source] || !restJoints[destination] ||
            !joints[destination]) continue;
        glm::vec3 position = stored.position;
        glm::quat rotation = stored.rotation;
        glm::vec3 scale = stored.scale;
        if (document.poseMirror)
        {
            const auto& sourceRest = restJoints[source]->transform;
            const auto& targetRest = restJoints[destination]->transform;
            position = glm::vec3(targetRest.position) + mirrorVector(
                position - glm::vec3(sourceRest.position));
            rotation = mirrorRotation(rotation *
                glm::inverse(glm::quat(sourceRest.rotation))) *
                glm::quat(targetRest.rotation);
            for (int axis = 0; axis < 3; ++axis)
                scale[axis] = targetRest.scale[axis] *
                    (std::abs(sourceRest.scale[axis]) > 1e-6f
                        ? scale[axis] / sourceRest.scale[axis] : 1.f);
        }
        auto& transform = joints[destination]->transform;
        transform.position = glm::mix(glm::vec3(transform.position), position,
            document.poseBlend);
        transform.rotation = glm::eulerAngles(glm::normalize(glm::slerp(
            glm::quat(transform.rotation), rotation, document.poseBlend)));
        transform.scale = glm::mix(transform.scale, scale,
            document.poseBlend);
        affected.push_back(destinationNode);
    }
    if (document.poseKeyResult && !affected.empty())
    {
        auto before = document.sourceManager->clips;
        auto& clip = document.sourceManager->clips[document.clipIndex];
        bool keyed = false;
        for (unsigned node : affected)
        {
            const auto& transform = joints[paletteIndex(node)]->transform;
            keyed = AnimationClipEditing::UpsertBonePose(clip, node,
                AnimationLocalTime(document, document.rigIndex,
                    document.clipIndex), transform.position,
                glm::quat(transform.rotation), transform.scale) || keyed;
            const std::string path = AnimationClipMapping::NodePath(*model, node);
            for (auto& channel : clip.channels)
                if (channel.nodeIndex == node && channel.targetPath.empty())
                    channel.targetPath = path;
        }
        if (keyed)
        {
            clip.duration = std::max(clip.duration,
                AnimationLocalTime(document, document.rigIndex,
                    document.clipIndex));
            RecordAnimationEdit(document, std::move(before));
        }
    }
    document.error.clear();
    if (m_renderer) m_renderer->MarkDirty();
    return !affected.empty();
}

void EditorState::AnimationRigChanged(AnimationDocument& document)
{
    for (auto& track : document.tracks)
        if (track.index == document.rigIndex) track.controlsDirty = true;
    document.dirty = true;
    RefreshAnimationDocumentTitle(document);
}

void EditorState::ReadAnimationLimbControls(AnimationDocument& document,
    Engine::Core::Object& upper, Engine::Core::Object& lower,
    Engine::Core::Object& tip, unsigned tipNode)
{
    document.ikControlTip = document.selectedBone;
    document.ikControlTime = document.playheadSeconds;
    document.ikTarget = tip.transform.GetWorldPosition();
    glm::mat3 tipBasis(tip.transform.GetWorldMatrix());
    for (int axis = 0; axis < 3; ++axis)
        if (glm::length(tipBasis[axis]) > 1e-6f)
            tipBasis[axis] = glm::normalize(tipBasis[axis]);
    document.ikTargetRotation = glm::eulerAngles(
        glm::normalize(glm::quat_cast(tipBasis)));
    const glm::vec3 root = upper.transform.GetWorldPosition();
    const glm::vec3 mid = lower.transform.GetWorldPosition();
    const glm::vec3 end = document.ikTarget;
    document.ikPole = mid + (mid - (root + end) * .5f);
    document.ikBlend = 0.f;
    document.ikSpace = Engine::Model::AnimationClip::LimbKey::Space::Body;
    document.ikSpaceNode = -1;
    document.ikPropReference.Clear();
    if (document.clipIndex >= 0 && document.clipIndex <
        static_cast<int>(document.sourceManager->clips.size()))
    {
        const auto& clip = document.sourceManager->clips[document.clipIndex];
        const auto found = std::find_if(clip.limbs.begin(), clip.limbs.end(),
            [&](const auto& limb) { return limb.tip == tipNode; });
        if (found != clip.limbs.end() && !found->keys.empty())
        {
            const auto key = Engine::Model::AnimationClip::SampleLimb(
                *found, AnimationLocalTime(document,
                    document.rigIndex, document.clipIndex));
            auto* model = document.poseSkeleton->ResolveModel();
            if (model && model->Owner)
            {
                const glm::mat4 world = Engine::Model::LimbSpaceMatrix(
                    key, model->Owner->transform.GetWorldMatrix(),
                    upper, model->ResolveNodes());
                document.ikTarget = Engine::Model::LimbWorldPoint(world, key.target);
                document.ikPole = Engine::Model::LimbWorldPoint(world, key.pole);
                document.ikTargetRotation = glm::eulerAngles(
                    glm::normalize(Engine::Model::LimbSpaceRotation(world) * key.rotation));
            }
            document.ikBlend = key.blend;
            document.ikSpace = key.space;
            document.ikSpaceNode = key.spaceNode;
            document.ikPropReference = key.propReference;
        }
    }
    document.ikControlEditPending = false;
}

bool EditorState::ConfirmAnimationMappings(AnimationDocument& document)
{
    auto* model = document.poseSkeleton ? document.poseSkeleton->ResolveModel() : nullptr;
    if (!model || !document.sourceManager || document.clipIndex < 0 ||
        document.clipIndex >= static_cast<int>(document.sourceManager->clips.size())) return false;
    auto& clips = document.sourceManager->clips;
    auto& clip = clips[document.clipIndex];
    const auto rigBones = AnimationClipMapping::RigNodes(*document.poseSkeleton);
    const auto mapping = AnimationClipMapping::Inspect(clip, rigBones,
        AnimationClipMapping::ModelBones(*model));
    auto before = clips;
    bool repaired = false;
    for (const auto& issue : mapping.issues)
        if (issue.kind == AnimationClipMapping::IssueKind::Unidentified)
            for (const auto& bone : rigBones)
                if (bone.nodeIndex == issue.nodeIndex)
                    repaired |= AnimationClipMapping::Repair(clip,
                        issue.channelIndex, bone);
    if (!repaired) return false;
    document.error.clear();
    RecordAnimationEdit(document, std::move(before));
    return true;
}

void EditorState::AnimationRigConstraintsChanged(AnimationDocument& document)
{
    auto track = std::find_if(document.tracks.begin(), document.tracks.end(),
        [&](const auto& item) { return item.index == document.rigIndex; });
    if (track == document.tracks.end() || !track->sourceSkeleton) return;
    auto* model = document.poseSkeleton ? document.poseSkeleton->ResolveModel() : nullptr;
    auto* sourceModel = track->sourceSkeleton->ResolveModel();
    auto* constraints = model && model->Owner
        ? model->Owner->GetComponent<Engine::Components::RigConstraints>() : nullptr;
    if (!constraints || !sourceModel || !sourceModel->Owner) return;
    auto* source = sourceModel->Owner->GetComponent<Engine::Components::RigConstraints>();
    if (!source) source = sourceModel->Owner->AddComponent<Engine::Components::RigConstraints>();
    source->Deserialize(constraints->Serialize());
    track->rigConstraintsDirty = true;
    document.dirty = true;
    RefreshAnimationDocumentTitle(document);
    SampleAnimationDocument(document);
}
}
