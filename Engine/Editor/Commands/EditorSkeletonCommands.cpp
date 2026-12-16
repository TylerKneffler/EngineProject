#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/Components/Animation/AnimationBone.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Components/Animation/SkinnedMesh.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Transform.h"
#include "Core/Renderers/IEditorRenderer.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/Paint/SurfaceTextureStroke.h"
#include "Editor/Core/View/Templates/EditModes/Skeleton/SkinBindingWeights.h"
#include "Editor/Core/View/Templates/EditModes/Skeleton/WeightPaintBucket.h"
#include "Editor/Core/View/Templates/EditModes/Skeleton/WeightPaintStroke.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/GameBuildManager.h"
#include "Editor/State/EditorState.h"
#include "Editor/State/EditorViewState.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>

// Skeleton mode: the bones of a rig, the weights that tie a mesh to them, and
// binding a mesh to a skeleton. Bones are named by number (their place in the
// skeleton) or name; positions on a mesh are in its own space.
namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Components::Mesh;
using Engine::Components::Skeleton;
using Engine::Components::SkinnedMesh;
using Engine::Core::Object;

// Skeleton mode of the document with focus. A friend of EditorState, whose
// skeleton sessions are private to its panels.
struct SkeletonEditing
{
    EditorCommandContext& context;
    EditorState& state;
    Engine::Scene::Scene* scene = nullptr;
    EditorState::SkeletonEditSession* session = nullptr;
    std::string error;

    enum Submode { Bones, Weights, Binding };
    enum BoneAction { AddChild, Remove, BindPose, Duplicate, Rename, Reparent, Mirror };
    enum BindingAction { KeepWeights, Generate, Repair, Assign };

    // Enters Skeleton mode on the named object's rig when there is one; else
    // the skeleton that is being edited.
    SkeletonEditing(EditorCommandContext& commandContext, const CommandArguments& arguments)
        : context(commandContext), state(commandContext.state)
    {
        const PlayState play = context.build.GetPlayState();
        if (play != PlayState::Stopped && play != PlayState::BuildFailed) { error = "Stop Play mode first."; return; }
        if (state.m_activeAnimationDocument) { error = "An animation editor has focus. Close it with 'engine animation close', or click the scene."; return; }
        scene = CommandScene(context, error);
        if (!scene) return;
        session = state.ActiveSkeletonEditSession();
        if (arguments.Has("object"))
        {
            Object* object = FindObject(*scene, arguments.String("object"), error);
            if (object) object = RigObject(*object);
            if (!object) return;
            state.SelectObject(object);
            auto* mesh = state.ActiveMeshEditSession();
            if (mesh && mesh->enabled) state.SetMeshEditMode(scene, *mesh, false);
            if (!session->enabled) state.SetSkeletonEditMode(scene, *session, *mesh, true);
        }
        if (!session->enabled) { error = "No skeleton is being edited. 'engine skeleton edit <object>' starts."; return; }
        state.SyncSkeletonEditSelection(scene, *session);
        if (!session->skeleton) error = "The scene has no skeleton. Name an object with one: 'engine skeleton edit <object>'.";
    }
    bool Ok() const { return error.empty(); }

    // What to select for an object's rig: itself when it is a bone or a skinned
    // mesh, else the object with the skeleton below or above it.
    Object* RigObject(Object& object)
    {
        for (const auto& other : scene->GetObjects())
            if (other)
                for (auto* component : other->Components)
                    if (auto* skeleton = dynamic_cast<Skeleton*>(component))
                        for (const Object* joint : skeleton->ResolveJoints()) if (joint == &object) return &object;
        std::vector<Object*> pending{ &object };
        for (size_t index = 0; index < pending.size(); ++index)
        {
            for (auto* component : pending[index]->Components)
            {
                if (dynamic_cast<Skeleton*>(component)) return pending[index];
                if (auto* skin = dynamic_cast<SkinnedMesh*>(component); skin && skin->ResolveSkeleton()) return pending[index];
            }
            pending.insert(pending.end(), pending[index]->Children.begin(), pending[index]->Children.end());
        }
        for (Object* parent = object.Parent; parent; parent = parent->Parent)
            if (parent->GetComponent<Skeleton>()) return parent;
        error = ObjectPath(object) + " has no skeleton, and neither has anything below or above it.";
        return nullptr;
    }

    const std::vector<Object*>& Joints() const { return session->skeleton->ResolveJoints(); }
    std::string BoneName(int bone) const
    {
        const auto& joints = Joints();
        return bone >= 0 && bone < static_cast<int>(joints.size()) && joints[static_cast<size_t>(bone)]
            ? joints[static_cast<size_t>(bone)]->name : "bone " + std::to_string(bone);
    }
    // A linked prefab instance keeps no changes to its bones or bindings: the
    // scene stores none of them.
    bool CanChange(const Object& object)
    {
        const Object* root = object.GetPrefabInstanceRoot();
        if (root) error = ObjectPath(object) + " is part of the prefab instance " + ObjectPath(*root) +
            ", which would not keep this. Open the prefab ('engine prefab open') or unpack the instance ('engine prefab unpack') first.";
        return !root;
    }
    bool CanChangeBones() { return Ok() && CanChange(*session->skeleton->Owner); }
    // A bone by number, name or object. False with the reason in error.
    bool FindBone(const std::string& text, int& bone)
    {
        const auto& joints = Joints();
        char* end = nullptr;
        const long number = std::strtol(text.c_str(), &end, 10);
        if (!text.empty() && !*end)
        {
            if (number < 0 || number >= static_cast<long>(joints.size()))
            { error = "There is no bone " + text + "; the skeleton has " + std::to_string(joints.size()) + ", numbered from 0."; return false; }
            bone = static_cast<int>(number);
            return true;
        }
        std::vector<std::string> names;
        std::vector<int> found;
        for (size_t index = 0; index < joints.size(); ++index)
        {
            if (!joints[index]) continue;
            names.push_back(joints[index]->name);
            if (Lower(joints[index]->name) == Lower(text)) found.push_back(static_cast<int>(index));
        }
        if (found.size() == 1) { bone = found.front(); return true; }
        if (found.size() > 1)
        {
            error = "Several bones are named '" + text + "'. Use a number:";
            for (const int index : found) error += " " + std::to_string(index);
            return false;
        }
        std::string ignored;
        if (!text.empty() && (text.find('/') != std::string::npos || text.front() == '#'))
            if (const Object* object = FindObject(*scene, text, ignored))
                for (size_t index = 0; index < joints.size(); ++index)
                    if (joints[index] == object) { bone = static_cast<int>(index); return true; }
        error = "The skeleton has no bone '" + text + "'. 'engine skeleton list' shows them." + Similar(names, text);
        return false;
    }
    // The named bone, or the one being edited.
    bool ReadBone(const CommandArguments& arguments, const char* name, int& bone)
    {
        if (arguments.Has(name)) return FindBone(arguments.String(name), bone);
        bone = session->boneIndex;
        if (bone >= 0) return true;
        error = "The skeleton has no bones yet. 'engine skeleton add' makes one.";
        return false;
    }

    void SetSubmode(Submode submode) { if (session->submode != submode) state.SetSkeletonSubmode(scene, *session, submode); }
    // As its Bone list: the bone's object is selected with it.
    void SelectBone(int bone)
    {
        const auto& joints = Joints();
        if (bone >= 0 && joints[static_cast<size_t>(bone)]) state.SelectObject(joints[static_cast<size_t>(bone)]);
        state.SyncSkeletonEditSelection(scene, *session);
        session->boneIndex = bone;
    }
    bool ApplyBone(BoneAction action)
    {
        session->error.clear();
        if (state.ApplySkeletonBoneAction(scene, *session, action)) return true;
        error = session->error.empty() ? "The skeleton could not be changed." : session->error;
        return false;
    }
    bool ApplyBinding(BindingAction action)
    {
        const bool done = state.ApplySkinBindingAction(scene, *session, action);
        if (!done) error = session->bindingStatus;
        return done;
    }
    // Runs changes that are one undo step, also when one of them fails.
    bool AsOneStep(const std::function<bool()>& changes)
    {
        state.m_holdSkeletonCommit = true;
        const bool done = changes();
        state.m_holdSkeletonCommit = false;
        state.CommitSkeletonEdit(scene);
        return done;
    }
    void CommitTransform(Object& joint, uint8_t channels)
    {
        joint.transform.NotifyEditorTransformChanged(channels);
        state.RefreshSkeletonBindPose(*session);
        state.CommitSkeletonEdit(scene);
    }

    // The meshes this skeleton moves.
    std::vector<Mesh*> Meshes() const
    {
        std::vector<Mesh*> meshes;
        for (const auto& object : scene->GetObjects())
            if (object)
                if (auto* skin = object->GetComponent<SkinnedMesh>(); skin && skin->ResolveSkeleton() == session->skeleton)
                    if (auto* mesh = object->GetComponent<Mesh>(); mesh && !mesh->GetVertices().empty()) meshes.push_back(mesh);
        return meshes;
    }
    // The --mesh, with its skeleton; or the one being painted.
    bool ReadMesh(const CommandArguments& arguments)
    {
        if (arguments.Has("mesh"))
        {
            Object* object = FindObject(*scene, arguments.String("mesh"), error);
            if (!object) return false;
            auto* skin = object->GetComponent<SkinnedMesh>();
            auto* mesh = object->GetComponent<Mesh>();
            if (!skin || !skin->ResolveSkeleton() || !mesh || mesh->GetVertices().empty())
            { error = ObjectPath(*object) + " is not a skinned mesh. 'engine skeleton bind' binds one."; return false; }
            state.SelectObject(object);
            state.SyncSkeletonEditSelection(scene, *session);
            if (session->mesh != mesh) { error = "Skeleton mode did not take " + ObjectPath(*object) + "."; return false; }
        }
        if (session->mesh) return true;
        error = "No mesh is bound to this skeleton. 'engine skeleton bind <mesh>' binds one.";
        return false;
    }

    // Paints `vertices` in, as one stroke.
    bool CommitWeights(std::vector<Mesh::Vertex>&& vertices)
    {
        if (!session->mesh->UpdateAuthoredVertices(std::move(vertices)))
        {
            session->painting = false;
            error = "The mesh did not take the weights.";
            return false;
        }
        session->strokeChanged = true;
        state.FinishSkeletonPaintStroke(*session);
        if (auto* renderer = state.GetRenderer()) renderer->MarkDirty();
        return true;
    }
    void BeginStroke() const { state.BeginSkeletonPaintStroke(*session); }
    void CancelStroke() const { session->strokeChanged = false; state.FinishSkeletonPaintStroke(*session); }
    void ShowWeights(int bone) const
    {
        session->boneIndex = bone;
        EditorViewState::For(*scene).SetWeightPaint(session->mesh, bone);
    }
    EditorState::MeshEditSession* MeshSession() const { return state.ActiveMeshEditSession(); }
    bool UnsavedWeights() const { const auto* mesh = MeshSession(); return mesh && mesh->dirty; }
    bool SaveWeights() const { return state.SaveMeshEditSession(*MeshSession()); }
    void Leave() const { state.SetSkeletonEditMode(scene, *session, *MeshSession(), false); }
};

namespace
{
const std::vector<std::string> Operations{ "add", "subtract", "replace", "smooth", "normalize", "erase" };
const std::vector<std::string> Falloffs{ "hard", "linear", "smooth" };
const std::vector<std::string> Submodes{ "bones", "weights", "binding" };

int IndexOf(const std::vector<std::string>& names, const std::string& name, int fallback)
{
    const auto found = std::find(names.begin(), names.end(), name);
    return found == names.end() ? fallback : static_cast<int>(found - names.begin());
}

JsonValue Rounded(const glm::dvec3& value) { return Vector(glm::round(value * 1e4) / 1e4); }
std::string WeightText(float weight) { return NumberText(std::round(weight * 1e3f) / 1e3); }
glm::vec3 Position(const Mesh::Vertex& vertex) { return { vertex.pos[0], vertex.pos[1], vertex.pos[2] }; }

void Log(const SkeletonEditing& target, const std::string& text)
{
    if (auto* console = target.state.GetConsole()) console->AddLog(ConsoleView::Level::Info, "[Skeleton] " + text);
}

JsonValue Describe(const SkeletonEditing& target)
{
    const auto& session = *target.session;
    JsonValue data = JsonValue::MakeObject();
    data.Set("object", JsonValue(session.skeleton->Owner ? ObjectPath(*session.skeleton->Owner) : std::string()));
    data.Set("bones", JsonValue(static_cast<int>(target.Joints().size())));
    data.Set("bone", JsonValue(session.boneIndex >= 0 ? target.BoneName(session.boneIndex) : std::string()));
    data.Set("boneNumber", JsonValue(session.boneIndex));
    data.Set("tool", JsonValue(Submodes[static_cast<size_t>(std::clamp(session.submode, 0, 2))]));
    JsonValue meshes = JsonValue::MakeArray();
    for (const Mesh* mesh : target.Meshes()) meshes.Push(JsonValue(ObjectPath(*mesh->Owner)));
    data.Set("meshes", std::move(meshes));
    data.Set("mesh", JsonValue(session.mesh && session.mesh->Owner ? ObjectPath(*session.mesh->Owner) : std::string()));
    data.Set("unsavedWeights", JsonValue(target.UnsavedWeights()));
    data.Set("undoSteps", JsonValue(static_cast<int>(session.undoOrder.size())));
    return data;
}

// Ends an edit: logged, and answered once it is an undo step.
CommandOutcome Finish(SkeletonEditing& target, const std::string& text, bool weights = false)
{
    Log(target, text);
    return FinishEdit(target.context, text + (weights && target.UnsavedWeights() ? " The weights are not saved yet: 'engine skeleton save'." : ""),
        Describe(target));
}

CommandOutcome Edit(EditorCommandContext& context, const CommandArguments& arguments)
{
    SkeletonEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    if (arguments.Has("tool")) target.SetSubmode(static_cast<SkeletonEditing::Submode>(IndexOf(Submodes, arguments.String("tool"), 0)));
    if (arguments.Has("bone"))
    {
        int bone = -1;
        if (!target.FindBone(arguments.String("bone"), bone)) return CommandResult::Failure(target.error);
        target.SelectBone(bone);
    }
    const JsonValue data = Describe(target);
    const std::string mesh = data["mesh"].AsString();
    return CommandResult::Success(data["object"].AsString() + ": " + Counted(target.Joints().size(), "bone") + ", " +
        Counted(data["meshes"].ArraySize(), "mesh") + (mesh.empty() ? "" : "\nWeights of  " + mesh + (target.UnsavedWeights() ? " (unsaved)" : "")) +
        (target.session->boneIndex >= 0 ? "\nBone        " + std::to_string(target.session->boneIndex) + " " + data["bone"].AsString() : "") +
        "\nTool        " + data["tool"].AsString(), data);
}

CommandOutcome Save(EditorCommandContext& context, const CommandArguments& arguments)
{
    const SkeletonEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    if (!target.UnsavedWeights()) return CommandResult::Success("No unsaved weights. Bones and bindings are saved with the scene: 'engine scene save'.");
    if (!target.SaveWeights()) return CommandResult::Failure("The weights could not be saved. 'engine problems' may say why.");
    const std::string text = "Saved the weights in " + target.MeshSession()->savePath + ".";
    Log(target, text);
    return CommandResult::Success(text + " Bones and bindings are saved with the scene: 'engine scene save'.");
}

CommandOutcome Close(EditorCommandContext& context, const CommandArguments& arguments)
{
    const SkeletonEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    if (arguments.Flag("save") && target.UnsavedWeights() && !target.SaveWeights())
        return CommandResult::Failure("The weights could not be saved. 'engine problems' may say why.");
    const bool unsaved = target.UnsavedWeights();
    target.Leave();
    return CommandResult::Success(std::string("Left Skeleton mode.") + (unsaved ? " The weights are unsaved; saving the scene saves them." : ""));
}

// ---- Bones ------------------------------------------------------------------------

int ParentBone(const std::vector<Object*>& joints, const Object& joint)
{
    for (const Object* parent = joint.Parent; parent; parent = parent->Parent)
        for (size_t index = 0; index < joints.size(); ++index)
            if (joints[index] == parent) return static_cast<int>(index);
    return -1;
}

size_t Weighted(const std::vector<Mesh*>& meshes, int bone)
{
    size_t count = 0;
    for (const Mesh* mesh : meshes)
        for (const auto& vertex : mesh->GetVertices()) count += WeightInfluence::Get(vertex, bone) > 0.f;
    return count;
}

bool IsLocked(const SkeletonEditing& target, int bone)
{
    const auto& locked = target.session->lockedBones;
    return static_cast<size_t>(bone) < locked.size() && locked[static_cast<size_t>(bone)];
}

JsonValue BoneJson(const SkeletonEditing& target, int bone, const std::vector<Mesh*>& meshes)
{
    const auto& joints = target.Joints();
    JsonValue item = JsonValue::MakeObject();
    item.Set("number", JsonValue(bone));
    const Object* joint = joints[static_cast<size_t>(bone)];
    item.Set("name", JsonValue(joint ? joint->name : std::string()));
    if (!joint) { item.Set("missing", JsonValue(true)); return item; }
    item.Set("parent", JsonValue(ParentBone(joints, *joint)));
    item.Set("object", JsonValue(ObjectPath(*joint)));
    item.Set("locked", JsonValue(IsLocked(target, bone)));
    item.Set("vertices", JsonValue(static_cast<int>(Weighted(meshes, bone))));
    return item;
}

CommandOutcome List(EditorCommandContext& context, const CommandArguments& arguments)
{
    SkeletonEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const auto& joints = target.Joints();
    const auto meshes = target.Meshes();
    const std::string filter = Lower(arguments.String("filter"));
    std::string text;
    JsonValue bones = JsonValue::MakeArray();
    for (size_t index = 0; index < joints.size(); ++index)
    {
        if (!filter.empty() && (!joints[index] || Lower(joints[index]->name).find(filter) == std::string::npos)) continue;
        JsonValue item = BoneJson(target, static_cast<int>(index), meshes);
        int depth = 0;
        if (joints[index])
            for (int parent = ParentBone(joints, *joints[index]); parent >= 0 && depth < 64; ++depth)
                parent = ParentBone(joints, *joints[static_cast<size_t>(parent)]);
        const std::string number = std::to_string(index);
        text += (text.empty() ? "" : "\n") + std::string(number.size() < 4 ? 4 - number.size() : 0, ' ') + number + "  " +
            std::string(static_cast<size_t>(filter.empty() ? depth * 2 : 0), ' ') + (joints[index] ? joints[index]->name : "(missing)") +
            "  " + Counted(static_cast<size_t>(item["vertices"].AsInt()), "weight") + (item["locked"].AsBool() ? "  locked" : "");
        bones.Push(std::move(item));
    }
    if (text.empty()) text = filter.empty() ? "The skeleton has no bones. 'engine skeleton add' makes one." : "No bone's name contains '" + filter + "'.";
    JsonValue data = Describe(target);
    data.Set("list", std::move(bones));
    return CommandResult::Success(text, std::move(data));
}

CommandOutcome Get(EditorCommandContext& context, const CommandArguments& arguments)
{
    SkeletonEditing target(context, arguments);
    int bone = -1;
    if (!target.Ok() || !target.ReadBone(arguments, "bone", bone)) return CommandResult::Failure(target.error);
    const auto& joints = target.Joints();
    Object* joint = joints[static_cast<size_t>(bone)];
    if (!joint) return CommandResult::Failure("Bone " + std::to_string(bone) + " has no object: the rig lost it.");
    const auto meshes = target.Meshes();
    JsonValue data = BoneJson(target, bone, meshes);
    const int parent = data["parent"].AsInt();
    JsonValue children = JsonValue::MakeArray();
    std::vector<std::string> names;
    for (size_t index = 0; index < joints.size(); ++index)
        if (joints[index] && joints[index] != joint && ParentBone(joints, *joints[index]) == bone)
        { children.Push(JsonValue(joints[index]->name)); names.push_back(joints[index]->name); }
    data.Set("children", std::move(children));
    data.Set("position", Rounded(joint->transform.position));
    data.Set("rotation", Degrees(joint->transform.rotation));
    data.Set("scale", Rounded(glm::dvec3(joint->transform.scale)));
    data.Set("worldPosition", Rounded(glm::dvec3(joint->transform.GetWorldMatrixD()[3])));
    std::string text = std::to_string(bone) + "  " + data["object"].AsString() + "\nparent    " + (parent >= 0 ? target.BoneName(parent) : "(root)") +
        "\nchildren  " + (names.empty() ? "(none)" : Joined(names)) + "\nposition  " + ValueText(data["position"]) + " (world " +
        ValueText(data["worldPosition"]) + ")\nrotation  " + ValueText(data["rotation"]) + " degrees" +
        "\nweights   " + (data["locked"].AsBool() ? "locked; " : "") + Counted(static_cast<size_t>(data["vertices"].AsInt()), "weight");
    JsonValue parts = JsonValue::MakeArray();
    for (const Mesh* mesh : meshes)
    {
        glm::vec3 low(INFINITY), high(-INFINITY);
        float strongest = 0.f;
        size_t count = 0;
        for (const auto& vertex : mesh->GetVertices())
            if (const float weight = WeightInfluence::Get(vertex, bone); weight > 0.f)
            {
                ++count;
                strongest = std::max(strongest, weight);
                low = glm::min(low, Position(vertex));
                high = glm::max(high, Position(vertex));
            }
        if (!count) continue;
        JsonValue part = JsonValue::MakeObject();
        part.Set("mesh", JsonValue(ObjectPath(*mesh->Owner)));
        part.Set("vertices", JsonValue(static_cast<int>(count)));
        part.Set("strongest", JsonValue(strongest));
        part.Set("low", Rounded(low));
        part.Set("high", Rounded(high));
        text += "\n  " + part["mesh"].AsString() + ": " + std::to_string(count) + " of " + std::to_string(mesh->GetVertices().size()) +
            " vertices, up to " + WeightText(strongest) + ", from " + ValueText(part["low"]) + " to " + ValueText(part["high"]);
        parts.Push(std::move(part));
    }
    data.Set("meshes", std::move(parts));
    return CommandResult::Success(text, std::move(data));
}

// Reads what a bone command acts on and selects it.
bool TakeBone(SkeletonEditing& target, const CommandArguments& arguments, int& bone)
{
    if (!target.CanChangeBones() || !target.ReadBone(arguments, "bone", bone)) return false;
    if (!target.Joints()[static_cast<size_t>(bone)]) { target.error = "Bone " + std::to_string(bone) + " has no object: the rig lost it."; return false; }
    target.SetSubmode(SkeletonEditing::Bones);
    target.SelectBone(bone);
    return true;
}

bool SetBoneName(SkeletonEditing& target, const std::string& name)
{
    auto& stored = target.session->boneName;
    if (name.empty() || name.size() >= sizeof(stored)) { target.error = "A bone's name has 1 to " + std::to_string(sizeof(stored) - 1) + " characters."; return false; }
    std::memcpy(stored, name.c_str(), name.size() + 1);
    return true;
}

// --position or --by, and --rotation, as the panel's Joint fields set them.
bool MoveBone(SkeletonEditing& target, const CommandArguments& arguments)
{
    auto& joint = *target.Joints()[static_cast<size_t>(target.session->boneIndex)];
    auto& transform = joint.transform;
    glm::dvec3 position = transform.position, by(0.), rotation = glm::degrees(glm::dvec3(transform.rotation));
    for (const auto& [name, value] : { std::pair<const char*, glm::dvec3*>{ "position", &position }, { "by", &by }, { "rotation", &rotation } })
        if (arguments.Has(name) && !ParseVector(arguments.String(name), *value))
        { target.error = "--" + std::string(name) + " needs three numbers: 0,0.2,0."; return false; }
    uint8_t channels = 0;
    if (arguments.Has("position") || arguments.Has("by"))
    {
        transform.position = position + by;
        channels |= Engine::Components::Transform::EditorPosition;
    }
    if (arguments.Has("rotation"))
    {
        transform.rotation = glm::radians(glm::vec3(rotation));
        channels |= Engine::Components::Transform::EditorRotation;
    }
    if (channels) target.CommitTransform(joint, channels);
    return true;
}

CommandOutcome AddBone(EditorCommandContext& context, const CommandArguments& arguments)
{
    SkeletonEditing target(context, arguments);
    if (!target.CanChangeBones()) return CommandResult::Failure(target.error);
    target.SetSubmode(SkeletonEditing::Bones);
    int parent = -1;
    if (arguments.String("parent") != "root" && !target.Joints().empty() && !target.ReadBone(arguments, "parent", parent))
        return CommandResult::Failure(target.error);
    const std::string parentName = parent >= 0 ? target.BoneName(parent) : "the model";
    target.SelectBone(parent);
    bool added = false;
    if (!target.AsOneStep([&]
        {
            added = target.ApplyBone(SkeletonEditing::AddChild);
            return added && (!arguments.Has("name") || (SetBoneName(target, arguments.String("name")) && target.ApplyBone(SkeletonEditing::Rename))) &&
                MoveBone(target, arguments);
        }))
        return CommandResult::Failure(added ? "The bone was added as " + target.BoneName(target.session->boneIndex) + ", but: " + target.error : target.error);
    return Finish(target, "Added bone " + std::to_string(target.session->boneIndex) + " " + target.BoneName(target.session->boneIndex) + " to " + parentName + ".");
}

CommandOutcome Move(EditorCommandContext& context, const CommandArguments& arguments)
{
    SkeletonEditing target(context, arguments);
    int bone = -1;
    if (!TakeBone(target, arguments, bone)) return CommandResult::Failure(target.error);
    if (!arguments.Has("position") && !arguments.Has("by") && !arguments.Has("rotation"))
        return CommandResult::Failure("Say how: --position, --by or --rotation.", UsageError);
    if (!MoveBone(target, arguments)) return CommandResult::Failure(target.error, UsageError);
    const auto& transform = target.Joints()[static_cast<size_t>(bone)]->transform;
    return Finish(target, "Moved " + target.BoneName(bone) + " to " + ValueText(Rounded(transform.position)) + ", rotation " +
        ValueText(Degrees(transform.rotation)) + ". Bones below it moved along; the bind pose follows.");
}

CommandOutcome RemoveBone(EditorCommandContext& context, const CommandArguments& arguments)
{
    SkeletonEditing target(context, arguments);
    int bone = -1;
    if (!TakeBone(target, arguments, bone)) return CommandResult::Failure(target.error);
    const std::string name = target.BoneName(bone);
    if (!target.ApplyBone(SkeletonEditing::Remove)) return CommandResult::Failure(target.error);
    return Finish(target, "Removed " + name + ". The bones after it have new numbers.");
}

CommandOutcome DuplicateBone(EditorCommandContext& context, const CommandArguments& arguments)
{
    SkeletonEditing target(context, arguments);
    int bone = -1;
    if (!TakeBone(target, arguments, bone)) return CommandResult::Failure(target.error);
    const std::string name = target.BoneName(bone);
    if (!target.ApplyBone(SkeletonEditing::Duplicate)) return CommandResult::Failure(target.error);
    return Finish(target, "Duplicated " + name + " as bone " + std::to_string(target.session->boneIndex) + " " + target.BoneName(target.session->boneIndex) + ".");
}

CommandOutcome RenameBone(EditorCommandContext& context, const CommandArguments& arguments)
{
    SkeletonEditing target(context, arguments);
    int bone = -1;
    if (!TakeBone(target, arguments, bone)) return CommandResult::Failure(target.error);
    const std::string name = target.BoneName(bone);
    if (!SetBoneName(target, arguments.String("name")) || !target.ApplyBone(SkeletonEditing::Rename)) return CommandResult::Failure(target.error);
    return Finish(target, "Renamed " + name + " to " + target.BoneName(bone) + ".");
}

CommandOutcome ReparentBone(EditorCommandContext& context, const CommandArguments& arguments)
{
    SkeletonEditing target(context, arguments);
    int bone = -1, parent = -1;
    if (!target.Ok() || (arguments.String("parent") != "root" && !target.ReadBone(arguments, "parent", parent)) || !TakeBone(target, arguments, bone))
        return CommandResult::Failure(target.error);
    target.session->reparentBoneIndex = parent;
    const std::string name = target.BoneName(bone), parentName = parent >= 0 ? target.BoneName(parent) : "the model root";
    if (!target.ApplyBone(SkeletonEditing::Reparent)) return CommandResult::Failure(target.error);
    return Finish(target, "Moved " + name + " below " + parentName + ".");
}

CommandOutcome MirrorBone(EditorCommandContext& context, const CommandArguments& arguments)
{
    SkeletonEditing target(context, arguments);
    int bone = -1;
    if (!TakeBone(target, arguments, bone)) return CommandResult::Failure(target.error);
    const std::string name = target.BoneName(bone);
    if (!target.ApplyBone(SkeletonEditing::Mirror)) return CommandResult::Failure(target.error);
    return Finish(target, "Mirrored " + name + " and what is below it to the model's other side (X).");
}

CommandOutcome SetBindPose(EditorCommandContext& context, const CommandArguments& arguments)
{
    SkeletonEditing target(context, arguments);
    if (!target.CanChangeBones()) return CommandResult::Failure(target.error);
    target.SetSubmode(SkeletonEditing::Bones);
    if (!target.ApplyBone(SkeletonEditing::BindPose)) return CommandResult::Failure(target.error);
    return Finish(target, "The bones as they stand are the bind pose now.");
}

// ---- Weights ----------------------------------------------------------------------

CommandOutcome Lock(EditorCommandContext& context, const CommandArguments& arguments)
{
    SkeletonEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    auto& locked = target.session->lockedBones;
    const bool lock = !arguments.Flag("off");
    std::vector<int> bones;
    for (const auto& text : arguments.Strings("bones"))
    {
        int bone = -1;
        if (!target.FindBone(text, bone)) return CommandResult::Failure(target.error);
        bones.push_back(bone);
    }
    locked.resize(target.Joints().size());
    if (arguments.Flag("all")) locked.assign(locked.size(), lock);
    for (const int bone : bones) locked[static_cast<size_t>(bone)] = lock;
    std::vector<std::string> names;
    JsonValue list = JsonValue::MakeArray();
    for (size_t index = 0; index < locked.size(); ++index)
        if (locked[index]) { names.push_back(target.BoneName(static_cast<int>(index))); list.Push(JsonValue(names.back())); }
    JsonValue data = JsonValue::MakeObject();
    data.Set("locked", std::move(list));
    return CommandResult::Success(names.empty() ? "No bone's weights are locked." : "Locked: " + Joined(names) + ". Painting leaves their weights.", std::move(data));
}

CommandOutcome ListWeights(EditorCommandContext& context, const CommandArguments& arguments)
{
    SkeletonEditing target(context, arguments);
    if (!target.Ok() || !target.ReadMesh(arguments)) return CommandResult::Failure(target.error);
    const auto& vertices = target.session->mesh->GetVertices();
    const size_t limit = static_cast<size_t>(std::max(1, arguments.Integer("limit", 30)));
    std::string error;
    std::vector<uint32_t> ids;
    if (!ReadRanges(arguments.Strings("ids"), vertices.size(), ids, error)) return CommandResult::Failure(error, UsageError);
    int bone = -1;
    if (arguments.Has("bone") && !target.FindBone(arguments.String("bone"), bone)) return CommandResult::Failure(target.error);
    if (arguments.Has("near"))
    {
        glm::dvec3 point;
        if (!ParseVector(arguments.String("near"), point)) return CommandResult::Failure("--near needs three numbers: 0,1,0.", UsageError);
        std::vector<std::pair<float, uint32_t>> nearest;
        for (uint32_t id = 0; id < vertices.size(); ++id) nearest.push_back({ glm::distance(Position(vertices[id]), glm::vec3(point)), id });
        std::sort(nearest.begin(), nearest.end());
        for (size_t index = 0; index < std::min(limit, nearest.size()); ++index) ids.push_back(nearest[index].second);
    }
    const std::string mesh = ObjectPath(*target.session->mesh->Owner);
    JsonValue data = JsonValue::MakeObject();
    data.Set("mesh", JsonValue(mesh));
    if (ids.empty() && bone < 0)
    {
        std::vector<bool> resolved;
        for (const Object* joint : target.Joints()) resolved.push_back(joint != nullptr);
        const auto found = SkinBindingWeights::Inspect(vertices, resolved);
        data.Set("vertices", JsonValue(static_cast<int>(vertices.size())));
        data.Set("unweighted", JsonValue(static_cast<int>(found.unweighted)));
        data.Set("missingJoints", JsonValue(static_cast<int>(found.missingJoints)));
        data.Set("unnormalized", JsonValue(static_cast<int>(found.unnormalized)));
        return CommandResult::Success(mesh + ": " + std::to_string(vertices.size()) + " vertices, " + std::to_string(found.unweighted) + " unweighted, " +
            std::to_string(found.missingJoints) + " with missing joints, " + std::to_string(found.unnormalized) + " not adding up to 1.\n"
            "Give vertex numbers, --near or --bone for weights; 'engine skeleton list' counts them by bone.", std::move(data));
    }
    if (ids.empty())
        for (uint32_t id = 0; id < vertices.size(); ++id) if (WeightInfluence::Get(vertices[id], bone) > 0.f) ids.push_back(id);
    std::string text = mesh + (bone >= 0 ? ", " + target.BoneName(bone) + ": " + std::to_string(ids.size()) + " vertices" : "");
    JsonValue list = JsonValue::MakeArray();
    for (const uint32_t id : ids)
    {
        if (list.ArraySize() >= limit) { text += "\n(more; raise --limit)"; break; }
        std::vector<std::pair<float, int>> weights;
        for (int slot = 0; slot < 8; ++slot)
            if (const float weight = SkinBindingWeights::Weight(vertices[id], slot); weight > 0.f)
                weights.push_back({ weight, static_cast<int>(SkinBindingWeights::Joint(vertices[id], slot)) });
        std::sort(weights.rbegin(), weights.rend());
        JsonValue item = JsonValue::MakeObject(), influences = JsonValue::MakeArray();
        item.Set("id", JsonValue(static_cast<int>(id)));
        item.Set("position", Rounded(Position(vertices[id])));
        text += "\n" + std::to_string(id) + "  " + ValueText(item["position"]) + " ";
        for (const auto& [weight, joint] : weights)
        {
            text += " " + target.BoneName(joint) + " " + WeightText(weight);
            JsonValue influence = JsonValue::MakeObject();
            influence.Set("bone", JsonValue(target.BoneName(joint)));
            influence.Set("number", JsonValue(joint));
            influence.Set("weight", JsonValue(weight));
            influences.Push(std::move(influence));
        }
        if (weights.empty()) text += " (none)";
        item.Set("weights", std::move(influences));
        list.Push(std::move(item));
    }
    data.Set("list", std::move(list));
    return CommandResult::Success(text, std::move(data));
}

CommandOutcome PaintWeights(EditorCommandContext& context, const CommandArguments& arguments)
{
    SkeletonEditing target(context, arguments);
    int bone = -1, mirror = -1;
    if (!target.Ok() || !target.ReadMesh(arguments) || !target.ReadBone(arguments, "bone", bone) ||
        (arguments.Has("mirror") && !target.FindBone(arguments.String("mirror"), mirror)))
        return CommandResult::Failure(target.error);
    auto& session = *target.session;
    if (IsLocked(target, bone)) return CommandResult::Failure(target.BoneName(bone) + "'s weights are locked: 'engine skeleton lock " + std::to_string(bone) + " --off'.");
    if (mirror >= 0 && (mirror == bone || IsLocked(target, mirror))) return CommandResult::Failure("--mirror needs a different, unlocked bone.");

    WeightPaintStroke::Brush brush;
    brush.operation = IndexOf(Operations, arguments.String("operation"), WeightPaintStroke::Add);
    brush.weight = static_cast<float>(std::clamp(arguments.Number("weight", 1.), 0., 1.));
    brush.strength = static_cast<float>(std::clamp(arguments.Number("strength", 1.), 0., 1.));
    brush.hardness = static_cast<float>(std::clamp(arguments.Number("hardness", .5), 0., 1.));
    brush.falloff = IndexOf(Falloffs, arguments.String("falloff"), 2);
    const float radius = static_cast<float>(arguments.Number("radius", .1));
    if (!(radius > 0.f)) return CommandResult::Failure("--radius is above 0.", UsageError);
    std::string error;
    std::vector<glm::vec3> points;
    if (!ParsePoints(arguments.Strings("points"), points, error)) return CommandResult::Failure(error, UsageError);
    const bool all = arguments.Flag("all"), fill = arguments.Flag("fill");
    if (points.empty() != all) return CommandResult::Failure("Give the stroke's points, or --all for the whole mesh.", UsageError);
    if (mirror >= 0 && (all || fill)) return CommandResult::Failure("--mirror works with a stroke only.", UsageError);

    target.SetSubmode(SkeletonEditing::Weights);
    target.ShowWeights(bone);
    target.BeginStroke();       // brings back unsaved weights of this mesh
    const auto refuse = [&](const std::string& why) { target.CancelStroke(); return CommandResult::Failure(why); };
    const auto& source = session.mesh->GetVertices();
    const auto& indices = session.mesh->GetIndices();
    std::vector<glm::vec3> positions(source.size());
    std::vector<float> before(source.size());
    for (size_t index = 0; index < source.size(); ++index)
    {
        positions[index] = Position(source[index]);
        before[index] = WeightInfluence::Get(source[index], bone);
    }
    // Vertices that share a place get the same weight, so that no seam opens.
    const auto weld = WeightPaintSurface::WeldByPosition(positions);
    const auto topology = WeightPaintSurface::BuildTopology(indices, source.size(), weld);
    WeightPaintStroke::Neighbors neighbors;
    if (brush.operation == WeightPaintStroke::Smooth) neighbors = WeightPaintStroke::BuildNeighbors(indices, source.size(), weld);
    std::vector<Mesh::Vertex> vertices(source);
    std::vector<char> painted(source.size(), 0);
    const auto apply = [&](int onBone, std::vector<float> coverage, const std::vector<float>& initial)
    {
        for (size_t index = 0; index < coverage.size(); ++index)
            coverage[weld[index]] = std::max(coverage[weld[index]], coverage[index]);
        for (size_t index = 0; index < coverage.size(); ++index) coverage[index] = coverage[weld[index]];
        for (size_t index = 0; index < coverage.size(); ++index)
            if (WeightPaintStroke::PaintVertex(vertices, index, onBone, coverage[index], initial, brush, &neighbors, session.lockedBones))
                painted[index] = 1;
    };
    if (all) apply(bone, std::vector<float>(source.size(), 1.f), before);
    else if (fill)
    {
        const float tolerance = static_cast<float>(std::clamp(arguments.Number("tolerance", .05), 0., 1.));
        std::vector<float> coverage(source.size(), 0.f);
        for (const glm::vec3& point : points)
            if (const size_t face = WeightPaintStroke::NearestFace(topology, positions, point, radius); face != SIZE_MAX)
                for (const uint32_t id : WeightPaintBucket::ConnectedVertices(topology, before, face, tolerance)) coverage[id] = 1.f;
        if (!arguments.Has("operation")) brush.operation = WeightPaintStroke::Replace;  // as the bucket
        apply(bone, coverage, before);
    }
    else
    {
        points = Paint::SpacedPoints(points, radius * .2f);
        const auto coverage = WeightPaintStroke::StrokeCoverage(topology, positions, points, radius, brush);
        if (coverage.empty()) return refuse("No point is within --radius of the mesh. Points are in its own space; 'engine skeleton get' shows where a bone's weights are.");
        apply(bone, coverage, before);
        if (mirror >= 0)
        {
            const auto& joints = target.Joints();
            MirrorWeightPaint::BoneFrame from, to;
            const auto frame = [&](int index, MirrorWeightPaint::BoneFrame& result)
            {
                const Object* joint = joints[static_cast<size_t>(index)];
                return joint && joint->Parent && MirrorWeightPaint::BuildFrame(joint->Parent->transform.GetWorldMatrix(), joint->transform.GetWorldMatrix(), result);
            };
            if (!frame(bone, from) || !frame(mirror, to)) return refuse("Both mirror bones need a nonzero parent-to-joint length.");
            const glm::mat4 world = session.mesh->Owner->transform.GetWorldMatrix();
            const float scale = std::cbrt(std::abs(glm::determinant(glm::mat3(world))));
            std::vector<glm::vec3> worldPositions(positions.size());
            std::vector<float> mirrorBefore(positions.size()), mirrored(positions.size(), 0.f);
            for (size_t index = 0; index < positions.size(); ++index)
            {
                worldPositions[index] = glm::vec3(world * glm::vec4(positions[index], 1.f));
                mirrorBefore[index] = WeightInfluence::Get(source[index], mirror);
            }
            bool reached = false;
            std::string problem;
            for (const glm::vec3& point : points)
            {
                const auto dab = WeightPaintStroke::MirrorCoverage(topology, worldPositions, mirrorBefore, from, to,
                    glm::vec3(world * glm::vec4(point, 1.f)), radius * scale, false, brush, {}, problem);
                reached = reached || !dab.empty();
                for (size_t index = 0; index < dab.size(); ++index) mirrored[index] = std::max(mirrored[index], dab[index]);
            }
            if (!reached) return refuse(problem);
            apply(mirror, mirrored, mirrorBefore);
        }
    }
    const size_t changed = static_cast<size_t>(std::count(painted.begin(), painted.end(), 1));
    if (!changed) return refuse("Nothing changed: the weights are like that already, or what is there is locked.");
    if (!target.CommitWeights(std::move(vertices))) return CommandResult::Failure(target.error);
    return Finish(target, "Painted the weights of " + target.BoneName(bone) + (mirror >= 0 ? " and " + target.BoneName(mirror) : "") + " on " +
        std::to_string(changed) + " of " + std::to_string(positions.size()) + " vertices of " + ObjectPath(*session.mesh->Owner) + ".", true);
}

// ---- Binding ----------------------------------------------------------------------

CommandOutcome Bind(EditorCommandContext& context, const CommandArguments& arguments)
{
    SkeletonEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    std::string error;
    Object* object = FindObject(*target.scene, arguments.String("mesh"), error);
    if (!object) return CommandResult::Failure(error);
    auto* mesh = object->GetComponent<Mesh>();
    if (!mesh || mesh->GetVertices().empty()) return CommandResult::Failure(ObjectPath(*object) + " has no mesh of its own.");
    if (!target.CanChange(*object)) return CommandResult::Failure(target.error);
    target.SetSubmode(SkeletonEditing::Binding);
    target.session->bindingMesh = mesh;
    const int how = IndexOf({ "keep", "generate", "repair" }, arguments.String("weights"), 0);
    if (!target.ApplyBinding(static_cast<SkeletonEditing::BindingAction>(how))) return CommandResult::Failure(target.error);
    return Finish(target, ObjectPath(*object) + " and " + ObjectPath(*target.session->skeleton->Owner) + ": " + target.session->bindingStatus, true);
}

CommandOutcome AssignVertices(EditorCommandContext& context, const CommandArguments& arguments)
{
    SkeletonEditing target(context, arguments);
    int bone = -1;
    if (!target.Ok() || !target.ReadMesh(arguments) || !target.ReadBone(arguments, "bone", bone)) return CommandResult::Failure(target.error);
    auto& session = *target.session;
    std::string error;
    std::vector<uint32_t> ids;
    if (!ReadRanges(arguments.Strings("ids"), session.mesh->GetVertices().size(), ids, error)) return CommandResult::Failure(error, UsageError);
    const std::string list = Joined(arguments.Strings("ids"));
    if (list.size() >= sizeof(session.bindingVertexIds)) return CommandResult::Failure("Too many numbers at once: use ranges like 4-9, or several commands.", UsageError);
    std::memcpy(session.bindingVertexIds, list.c_str(), list.size() + 1);
    target.SetSubmode(SkeletonEditing::Binding);
    session.bindingMesh = session.mesh;
    session.boneIndex = bone;
    if (!target.ApplyBinding(SkeletonEditing::Assign)) return CommandResult::Failure(target.error);
    return Finish(target, "Gave " + std::to_string(ids.size()) + (ids.size() == 1 ? " vertex" : " vertices") + " of " + ObjectPath(*session.mesh->Owner) +
        " wholly to " + target.BoneName(bone) + ".", true);
}

void Add(const char* name, const char* help, std::vector<CommandArgument> arguments, EditorCommandHandler handler, std::vector<std::string> examples, bool changes)
{
    arguments.push_back({ "object", ArgumentType::String, "the rig: an object with a skeleton below or above it, or a bone (the one being edited)" });
    Command command;
    command.name = name;
    command.help = help;
    command.arguments = std::move(arguments);
    command.examples = std::move(examples);
    command.changesData = changes;
    RegisterEditorCommand(std::move(command), std::move(handler));
}
}

void RegisterSkeletonCommands()
{
    Command edit;
    edit.name = "skeleton.edit";
    edit.help = "Starts Skeleton mode on a rig; without one, shows the skeleton being edited.";
    edit.arguments = { { "object", ArgumentType::String, "an object with a skeleton below or above it, or a bone", false, true },
        { "bone", ArgumentType::String, "select this bone: its number or name" },
        { "tool", ArgumentType::String, "what the panel shows", false, false, false, Submodes } };
    edit.examples = { "skeleton edit Fox", "skeleton edit Fox --tool weights --bone b_Head_05" };
    RegisterEditorCommand(edit, Edit);

    const CommandArgument bone{ "bone", ArgumentType::String, "its number or name (the one being edited)", false, true };
    const CommandArgument boneOption{ "bone", ArgumentType::String, "its number or name (the one being edited)" };
    const CommandArgument mesh{ "mesh", ArgumentType::String, "the skinned mesh (the one being painted)" };
    const CommandArgument position{ "position", ArgumentType::String, "where it is from its parent: x,y,z" };
    const CommandArgument rotation{ "rotation", ArgumentType::String, "how it is turned from its parent: x,y,z in degrees" };
    Add("skeleton.save", "Saves painted weights in the mesh's file.", {}, Save, {}, true);
    Add("skeleton.close", "Leaves Skeleton mode. Undo then steps through scene edits again.",
        { { "save", ArgumentType::Boolean, "save the weights first" } }, Close, {}, false);
    Add("skeleton.list", "Lists the bones as a tree, with how many vertices each one moves.",
        { { "filter", ArgumentType::String, "only names that contain this", false, true } }, List, { "skeleton list", "skeleton list arm" }, false);
    Add("skeleton.get", "Shows a bone: its place, parent, children and where its weights are.", { bone }, Get, { "skeleton get b_Head_05" }, false);
    Add("skeleton.add", "Adds a bone below another one.",
        { { "parent", ArgumentType::String, "a bone, or root (the one being edited)", false, true }, { "name", ArgumentType::String, "its name" }, position, rotation },
        AddBone, { "skeleton add b_Head_05 --name b_Hat --position 0,0.1,0" }, true);
    Add("skeleton.move", "Moves or turns a bone in the bind pose; those below it follow.",
        { bone, position, { "by", ArgumentType::String, "a step instead: x,y,z" }, rotation }, Move, { "skeleton move b_Hat --by 0,0.05,0" }, true);
    Add("skeleton.remove", "Removes a bone that has no bones below it and no weights.", { bone }, RemoveBone, {}, true);
    Add("skeleton.duplicate", "Copies a bone, next to it.", { bone }, DuplicateBone, {}, true);
    Add("skeleton.rename", "Renames a bone. Undo brings the name back.",
        { { "name", ArgumentType::String, "the new name", true, true }, boneOption }, RenameBone, { "skeleton rename Hat --bone b_Hat" }, true);
    Add("skeleton.reparent", "Moves a bone with what is below it to another parent; it stays where it is.",
        { { "parent", ArgumentType::String, "a bone, or root", true, true }, boneOption }, ReparentBone, { "skeleton reparent b_Neck_04 --bone b_Hat" }, true);
    Add("skeleton.mirror", "Mirrors a bone and what is below it across the model's X.", { bone }, MirrorBone, {}, true);
    Add("skeleton.bind-pose", "Makes the bones as they stand the bind pose.", {}, SetBindPose, {}, true);

    Add("skeleton.lock", "Keeps bones' weights as they are while others are painted; without bones, lists those that are.",
        { { "bones", ArgumentType::String, "their numbers or names", false, true, true }, { "all", ArgumentType::Boolean, "every bone" },
            { "off", ArgumentType::Boolean, "unlock them" } }, Lock, { "skeleton lock b_Hip_01 b_Spine01_02", "skeleton lock --all --off" }, false);
    Add("skeleton.weights", "Shows vertices' weights, or how many vertices have none.",
        { { "ids", ArgumentType::String, "vertex numbers from 0, or ranges like 4-9", false, true, true },
            { "near", ArgumentType::String, "those nearest to x,y,z in the mesh's space" }, { "bone", ArgumentType::String, "those that this bone moves" }, mesh,
            { "limit", ArgumentType::Integer, "how many (30)" } }, ListWeights, { "skeleton weights", "skeleton weights --bone b_Head_05 --limit 5" }, false);
    Add("skeleton.paint", "Paints a bone's weights along points in the mesh's own space, as the weight brush does.",
        { { "points", ArgumentType::String, "the stroke: x,y,z ...", false, true, true }, boneOption, mesh,
            { "operation", ArgumentType::String, "what the brush does (add); erase gives the weight to the other bones", false, false, false, Operations },
            { "weight", ArgumentType::Number, "the weight to paint, 0 to 1 (1)" }, { "radius", ArgumentType::Number, "the brush's, in mesh units (0.1)" },
            { "strength", ArgumentType::Number, "0 to 1 (1)" }, { "hardness", ArgumentType::Number, "the part of the radius at full strength (0.5)" },
            { "falloff", ArgumentType::String, "its edge (smooth)", false, false, false, Falloffs },
            { "mirror", ArgumentType::String, "paint this bone on the other side too" },
            { "fill", ArgumentType::Boolean, "fill the connected region with a like weight at each point" },
            { "tolerance", ArgumentType::Number, "fill: how alike, 0 to 1 (0.05)" }, { "all", ArgumentType::Boolean, "the whole mesh instead of a stroke" } }, PaintWeights,
        { "skeleton paint 0,50,40 0,55,45 --bone b_Head_05 --radius 8", "skeleton paint 10,20,0 --bone b_LeftLeg --mirror b_RightLeg --radius 5",
            "skeleton paint --all --operation normalize" }, true);
    Add("skeleton.bind", "Binds a mesh to the skeleton, with its weights or new ones.",
        { { "mesh", ArgumentType::String, "the object with the mesh", true, true },
            { "weights", ArgumentType::String, "keep what it has; generate from the nearest bones; repair missing ones (keep)", false, false, false,
                { "keep", "generate", "repair" } } }, Bind, { "skeleton bind Jacket --weights generate --object Fox" }, true);
    Add("skeleton.assign", "Gives vertices wholly to one bone.",
        { { "ids", ArgumentType::String, "vertex numbers from 0, or ranges like 4-9", true, true, true }, boneOption, mesh }, AssignVertices,
        { "skeleton assign 0-24 --bone b_Head_05" }, true);
}
}
