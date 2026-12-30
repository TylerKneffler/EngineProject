#pragma once

#include "Editor/Commands/EditorCommandScene.h"
#include "Editor/State/EditorStateDocuments.h"

#include <string>
#include <unordered_set>
#include <vector>

// What the animation commands share. They act on an Animation Editor document
// (a prefab, an object's copy or a .anim), never on the scene: its undo history
// and its save are the document's own.
namespace Engine::Editor
{
// The document a command acts on, and one of its rigs: the animation editor
// focused last, its focused rig or --rig. A friend of EditorState, whose
// document functions are private to its panels; the functions below are those.
struct AnimationEditing
{
    using Document = EditorState::AnimationDocument;
    using Track = EditorState::AnimationDocument::RigTrack;
    using Pose = Engine::Model::RigAsset::Pose;

    EditorState& state;
    Document* document = nullptr;
    Track* track = nullptr;
    std::string error;

    AnimationEditing(const EditorCommandContext& context, const Engine::Commands::CommandArguments& arguments);
    bool Ok() const { return error.empty(); }

    // ---- Names ----
    const std::vector<Engine::Model::AnimationClip>& Clips() const;
    // By name, or by number from 1. Without a text: the clip being edited.
    // -1 with the reason in error.
    int FindClip(const std::string& text);
    struct Bone
    {
        size_t index = 0;       // in the skeleton's joints
        unsigned node = 0;      // in the model
        Engine::Core::Object* joint = nullptr;
    };
    // By name, by the end of its path below the model ("Arm/Hand") or by node
    // ("#12"). joint is null with the reason in error.
    Bone FindBone(const std::string& text);
    std::string BoneName(unsigned node) const;
    // A clip's place on the timeline; false when it is only in the library.
    struct Placement { bool onTimeline = false, primary = false; float start = 0.f; };
    Placement PlacementOf(int clip) const;
    Engine::Commands::JsonValue Describe() const;
    static std::string Title(const Document& document);

    // ---- Documents ----
    static const std::vector<std::unique_ptr<Document>>& Documents(const EditorState& state)
    { return state.m_animationDocuments; }
    static Document* Focused(const EditorState& state)
    { return state.m_activeAnimationDocument ? state.m_activeAnimationDocument : state.m_timelineAnimationDocument; }
    static bool IsOpening(const EditorState& state) { return !state.m_pendingAnimationDocuments.empty(); }
    static std::string& OpenError(EditorState& state) { return state.m_animationDocumentOpenError; }
    static void Focus(EditorState& state, Document& document);

    // ---- Edits ----
    // Before an edit: shows the document, the rig and the clip being edited.
    void Begin(int clip = -1);
    // A clip that takes keys: its bone mappings are whole.
    bool CanKey(int clip);
    // Puts the playhead at a clip's own time, and shows the pose there. False
    // with the reason in error: a clip that repeats wraps past its end.
    bool SetTime(int clip, float clipTime);
    void SetPlayhead(float seconds);

    void Record(std::vector<Engine::Model::AnimationClip> before) { state.RecordAnimationEdit(*document, std::move(before)); }
    void PlaybackChanged() { state.AnimationPlaybackChanged(*document); }
    bool Create(const std::string& name) { return state.CreateAnimationClip(name); }
    bool AddFile(const std::string& path) { return state.AddAnimationToDocument(*document, path); }
    void RemoveClip(int clip) { state.RemoveAnimationFromDocument(*document, track->index, clip); }
    void SetPrimary(int clip) { state.SetPrimaryAnimation(*document, track->index, clip); }
    void SetOnTimeline(int clip, bool on) { state.SetAnimationOnTimeline(*document, track->index, clip, on); }
    bool MoveKeys(float delta) { return state.MoveAnimationKeys(*document, delta); }
    bool DeleteKeys() { return state.DeleteAnimationKeys(*document); }
    bool CopyKeys() { return state.CopyAnimationKeys(*document); }
    bool PasteKeys(bool mirrored = false) { return state.PasteAnimationKeys(*document, mirrored); }
    bool EaseKeys(Engine::Model::KeyEase ease, std::optional<glm::vec2> slopes) { return state.EaseAnimationKeys(*document, ease, slopes); }
    bool KeyPose(const std::vector<Engine::Core::Object*>& joints) { return state.AddAnimationPoseKeys(*document, joints); }
    Pose CapturePose(const std::string& name, const std::unordered_set<unsigned>* nodes) const
    { return state.CaptureAnimationPose(*document, name, nodes); }
    bool ApplyPose(const Pose& pose) { return state.ApplyAnimationPose(*document, pose); }
    void RigChanged() { state.AnimationRigChanged(*document); }
    Engine::Components::ControlRig* Controls() const { return EditorState::AnimationControls(*document); }
    void SetControls(const std::vector<std::pair<std::string, float>>& values) { state.SetAnimationControls(*document, values); }
    bool KeyControls(const std::vector<std::string>& names) { return state.KeyAnimationControls(*document, names); }
    bool DeleteControlKeys(const std::vector<std::string>& names) { return state.DeleteAnimationControlKeys(*document, names); }
    bool BuildControls(const std::vector<std::string>& sets, std::string& message, const std::string& rigFile = {})
    { return state.BuildAnimationControls(*document, sets, message, rigFile); }
    auto FittingSets() const { return state.FittingControlSets(*document); }
    bool IsHumanoid() const { return state.IsAnimationRigHumanoid(*document); }
    const Engine::Model::RigTypes::Body* Body() const { return state.AnimationRigBody(*document); }
    void SetRigType(const std::string& type) { state.SetAnimationRigType(*document, type); }
    bool BakeControls(std::string& message) { return state.BakeAnimationControls(*document, message); }
    bool LipSync(const std::string& path, std::string& message) { return state.LipSyncAnimation(*document, path, message); }
    bool ImportFace(const std::string& path, std::string& message) { return state.ImportFaceCapture(*document, path, message); }
    bool StartFace(std::string& message) { return state.StartFaceCapture(*document, message); }
    bool RecordFace(std::string& message) { return state.RecordFaceCapture(*document, message); }
    bool StopFace(std::string& message) { return state.StopFaceCapture(*document, message); }
    bool AddCorrective(const std::string& bone, const std::string& morph, std::optional<int> axis, std::optional<float> degrees, std::string& message)
    { return state.AddAnimationCorrective(*document, bone, morph, axis, degrees, message); }
    bool FocusControls(const std::string& panel) { return state.FocusAnimationControls(*document, panel); }
    bool SaveExpression(const std::string& name) { return state.SaveAnimationExpression(*document, name); }
    bool MirrorExpression(const std::string& name, const std::string& mirrored) { return state.MirrorAnimationExpression(*document, name, mirrored); }
    bool RenameExpression(const std::string& name, const std::string& renamed) { return state.RenameAnimationExpression(*document, name, renamed); }
    bool RemoveExpression(const std::string& name) { return state.RemoveAnimationExpression(*document, name); }
    bool SetExpression(const std::string& name, float amount) { return state.SetAnimationExpression(*document, name, amount); }
    bool KeyExpression(const std::string& name) { return state.KeyAnimationExpression(*document, name); }
    void ControlsChanged() { state.AnimationControlsChanged(*document); }
    void ConstraintsChanged() { state.AnimationRigConstraintsChanged(*document); }
    void ReadLimb(Engine::Core::Object& upper, Engine::Core::Object& lower, Engine::Core::Object& tip, unsigned node)
    { state.ReadAnimationLimbControls(*document, upper, lower, tip, node); }
    bool KeyLimb(Engine::Core::Object& upper, Engine::Core::Object& lower, Engine::Core::Object& tip, bool match)
    { return state.AddAnimationLimbKey(*document, upper, lower, tip, match); }
    bool Bake() { return state.BakeAnimationLimbs(*document); }
    bool ReduceKeys(const Engine::Model::AnimationKeyReduction& reduction, bool apply, Engine::Model::AnimationKeyReduction::Count& count)
    { return state.ReduceAnimationKeys(*document, reduction, apply, count); }
    bool AssignChannel(int clip, size_t channel, size_t rigNode)
    { return state.AssignAnimationChannels(*document, track->index, clip, channel, rigNode); }
    bool ConfirmMappings() { return state.ConfirmAnimationMappings(*document); }
    bool Save() { return state.SaveAnimationRigs(*document); }
    bool SavePack(const std::string& path) { return state.SaveAnimationPack(*document, path); }

    // The document's last error, else the fallback.
    std::string Reason(const std::string& fallback) const { return document->error.empty() ? fallback : document->error; }
    // Logs the edit and answers with what there is now. The edit is an undo
    // step of the document already.
    Engine::Commands::CommandResult Finish(const std::string& text,
        Engine::Commands::JsonValue data = Engine::Commands::JsonValue::MakeObject()) const;
};

// --rig and --clip, as AnimationEditing reads them.
Engine::Commands::CommandArgument RigArgument();
Engine::Commands::CommandArgument ClipArgument();
}
