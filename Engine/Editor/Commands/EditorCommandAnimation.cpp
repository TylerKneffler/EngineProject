#include "pch.h"
#include "Editor/Commands/EditorCommandAnimation.h"

#include "Core/Components/Animation/AnimationManager.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Scene/Object.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/Animation/AnimationClipMapping.h"
#include "Editor/Core/Animation/AnimationTimelineVisuals.h"
#include "Editor/Core/View/Views/AnimationView.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/GameBuildManager.h"
#include "Core/Renderers/IEditorRenderer.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Core::Object;

namespace
{
// A whole number from 1, or 0.
size_t Number(const std::string& text)
{
    char* end = nullptr;
    const long number = std::strtol(text.c_str(), &end, 10);
    return !text.empty() && !*end && number > 0 ? static_cast<size_t>(number) : 0;
}
}

AnimationEditing::AnimationEditing(const EditorCommandContext& context, const CommandArguments& arguments)
    : state(context.state)
{
    const PlayState play = context.build.GetPlayState();
    if (play != PlayState::Stopped && play != PlayState::BuildFailed) { error = "Stop Play mode first."; return; }
    document = Focused(state);
    if (!document || !document->sourceManager)
    {
        error = "No animation is open. 'engine animation open <prefab, .anim or object>' opens one.";
        return;
    }
    const std::string rig = arguments.String("rig");
    std::vector<std::string> names;
    for (size_t index = 0; index < document->tracks.size(); ++index)
    {
        auto& candidate = document->tracks[index];
        names.push_back(std::to_string(index + 1) + " " + candidate.name);
        if (rig.empty() ? candidate.index == document->rigIndex
            : Number(rig) == index + 1 || Lower(candidate.name) == Lower(rig))
            if (!track) track = &candidate;
    }
    if (!track) error = rig.empty() ? "The document has no rig." : "No rig '" + rig + "'. It has " + Joined(names) + ".";
}

const std::vector<Engine::Model::AnimationClip>& AnimationEditing::Clips() const { return track->sourceManager->clips; }

int AnimationEditing::FindClip(const std::string& text)
{
    const auto& clips = Clips();
    if (text.empty())
    {
        const int clip = track->index == document->rigIndex ? document->clipIndex : track->clipIndex;
        if (clip >= 0 && clip < static_cast<int>(clips.size())) return clip;
        error = clips.empty() ? "The rig has no clip. 'engine animation clip-create' makes one."
            : "No clip is being edited. Name one with --clip.";
        return -1;
    }
    std::vector<std::string> names;
    for (size_t index = 0; index < clips.size(); ++index)
    {
        if (clips[index].clipName == text) return static_cast<int>(index);
        names.push_back(clips[index].clipName);
    }
    for (size_t index = 0; index < clips.size(); ++index)
        if (Lower(clips[index].clipName) == Lower(text)) return static_cast<int>(index);
    if (const size_t number = Number(text); number && number <= clips.size()) return static_cast<int>(number - 1);
    const std::string similar = Similar(names, text);
    error = "No clip '" + text + "'." + (!similar.empty() ? similar : names.empty() ? " The rig has none."
        : names.size() <= 24 ? " The rig has " + Joined(names) + "." : " 'engine animation get' lists them.");
    return -1;
}

AnimationEditing::Bone AnimationEditing::FindBone(const std::string& text)
{
    const auto& joints = track->poseSkeleton->ResolveJoints();
    const auto& nodes = track->poseSkeleton->jointNodes;
    const auto* model = track->poseSkeleton->ResolveModel();
    const std::string wanted = Lower(text);
    std::vector<Bone> found;
    std::vector<std::string> names;
    for (size_t index = 0; index < joints.size() && index < nodes.size(); ++index)
    {
        if (!joints[index]) continue;
        const Bone bone{ index, nodes[index], joints[index] };
        if (text == "#" + std::to_string(nodes[index])) return bone;
        names.push_back(joints[index]->name);
        if (Lower(joints[index]->name) == wanted) { found.push_back(bone); continue; }
        if (!model || wanted.find('/') == std::string::npos) continue;
        const std::string path = "/" + Lower(AnimationClipMapping::NodePath(*model, nodes[index]));
        if (path.size() > wanted.size() && path.compare(path.size() - wanted.size() - 1, std::string::npos, "/" + wanted) == 0)
            found.push_back(bone);
    }
    if (found.size() == 1) return found.front();
    if (found.empty())
    {
        const std::string similar = Similar(names, text);
        error = "No bone '" + text + "'." + (similar.empty() ? " 'engine animation pose' lists them." : similar);
        return {};
    }
    error = "'" + text + "' could be several bones:";
    for (const auto& bone : found)
        error += "\n  #" + std::to_string(bone.node) + "  " + (model ? AnimationClipMapping::NodePath(*model, bone.node) : bone.joint->name);
    return {};
}

std::string AnimationEditing::BoneName(unsigned node) const
{
    const auto& joints = track->poseSkeleton->ResolveJoints();
    const auto& nodes = track->poseSkeleton->jointNodes;
    for (size_t index = 0; index < joints.size() && index < nodes.size(); ++index)
        if (nodes[index] == node && joints[index]) return joints[index]->name;
    const auto* model = track->poseSkeleton->ResolveModel();
    const auto* object = model ? model->ResolveNode(node) : nullptr;
    return object ? object->name : "#" + std::to_string(node);
}

AnimationEditing::Placement AnimationEditing::PlacementOf(int clip) const
{
    if (clip >= 0 && track->clipIndex == clip) return { true, true, track->startSeconds };
    for (const auto& layer : track->stackedClips)
        if (layer.clipIndex == clip) return { true, false, layer.startSeconds };
    return {};
}

std::string AnimationEditing::Title(const Document& document)
{
    if (document.sourceObject && document.sourceRoot) return document.sourceRoot->name + " (object)";
    return document.standaloneAssetPath.empty() ? document.path : document.standaloneAssetPath;
}

JsonValue AnimationEditing::Describe() const
{
    JsonValue data = JsonValue::MakeObject();
    data.Set("document", JsonValue(Title(*document)));
    data.Set("rig", JsonValue(track->name));
    JsonValue clips = JsonValue::MakeArray();
    const auto& stored = Clips();
    for (int index = 0; index < static_cast<int>(stored.size()); ++index)
    {
        const auto& clip = stored[static_cast<size_t>(index)];
        const Placement placement = PlacementOf(index);
        JsonValue item = JsonValue::MakeObject();
        item.Set("name", JsonValue(clip.clipName));
        item.Set("length", Tidy(JsonValue(clip.duration)));
        item.Set("loop", JsonValue(clip.looping));
        item.Set("channels", JsonValue(static_cast<int>(clip.channels.size())));
        item.Set("editing", JsonValue(track->index == document->rigIndex && index == document->clipIndex));
        item.Set("timeline", JsonValue(placement.primary ? "primary" : placement.onTimeline ? "layer" : "no"));
        if (placement.onTimeline)
        {
            const auto layer = std::find_if(track->stackedClips.begin(), track->stackedClips.end(),
                [&](const auto& candidate) { return candidate.clipIndex == index; });
            const bool primary = placement.primary;
            const auto& settings = primary ? track->baseSettings : layer->settings;
            item.Set("start", Tidy(JsonValue(placement.start)));
            item.Set("weight", Tidy(JsonValue(primary ? track->weight : layer->weight)));
            item.Set("repeat", JsonValue(primary ? track->repeat : layer->repeat));
            item.Set("plays", JsonValue(primary ? track->repeatCount : layer->repeatCount));
            item.Set("speed", Tidy(JsonValue(settings.speed)));
            item.Set("enabled", JsonValue(settings.enabled));
            item.Set("additive", JsonValue(settings.additive));
            JsonValue mask = JsonValue::MakeArray();
            for (unsigned node : settings.nodeMask) mask.Push(JsonValue(BoneName(node)));
            item.Set("mask", std::move(mask));
        }
        clips.Push(std::move(item));
    }
    data.Set("clips", std::move(clips));
    data.Set("playhead", Tidy(JsonValue(document->playheadSeconds)));
    data.Set("playing", JsonValue(document->playing));
    data.Set("unsaved", JsonValue(document->dirty));
    data.Set("undoSteps", JsonValue(static_cast<int>(document->undo.size())));
    return data;
}

void AnimationEditing::Focus(EditorState& state, Document& document)
{
    if (state.m_activeAnimationDocument == &document) return;
    document.view->SetOpen(true);
    document.view->RequestFocusOnNextDraw();
    state.SetActiveAnimationDocument(&document);
}

void AnimationEditing::Begin(int clip)
{
    Focus(state, *document);
    document->playing = false;
    document->error.clear();
    if (document->rigIndex != track->index) state.FocusAnimationRig(*document, track->index);
    if (clip >= 0) document->clipIndex = clip;
}

bool AnimationEditing::CanKey(int clip)
{
    const auto* model = track->poseSkeleton->ResolveModel();
    const auto& stored = Clips()[static_cast<size_t>(clip)];
    if (!model) { error = "The rig has no model."; return false; }
    const auto issues = AnimationClipMapping::Inspect(stored, AnimationClipMapping::RigNodes(*track->poseSkeleton),
        AnimationClipMapping::ModelBones(*model)).issues.size();
    if (!issues) return true;
    error = stored.clipName + " has " + Counted(issues, "channel") + " without a bone. 'engine animation mapping' shows and repairs them.";
    return false;
}

bool AnimationEditing::SetTime(int clip, float clipTime)
{
    SetPlayhead(PlacementOf(clip).start + clipTime);
    if (std::abs(AnimationTimelineVisuals::AnimationLocalTime(*document, track->index, clip) - clipTime) < 1e-3f) return true;
    const auto& stored = Clips()[static_cast<size_t>(clip)];
    error = stored.clipName + " repeats on the timeline every " + NumberText(stored.duration) + " s: the time is from 0 to below that.";
    return false;
}

void AnimationEditing::SetPlayhead(float seconds)
{
    document->playing = false;
    document->playheadSeconds = std::max(0.f, seconds);
    state.SampleAnimationDocument(*document);
    if (auto* renderer = state.GetRenderer()) renderer->MarkDirty();
}

CommandResult AnimationEditing::Finish(const std::string& text, JsonValue data) const
{
    if (auto* console = state.GetConsole()) console->AddLog(ConsoleView::Level::Info, "[Animation] " + text + " (" + Title(*document) + ")");
    data.Set("document", JsonValue(Title(*document)));
    data.Set("unsaved", JsonValue(document->dirty));
    return CommandResult::Success(text + (document->dirty ? " Not saved yet: 'engine animation save'." : ""), std::move(data));
}

CommandArgument RigArgument() { return { "rig", ArgumentType::String, "the rig by name or number (the focused one)" }; }
CommandArgument ClipArgument() { return { "clip", ArgumentType::String, "the clip by name or number (the one being edited)" }; }
}
