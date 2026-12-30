#include "Core/Components/Animation/ControlRigBones.h"
#include "Core/Components/Animation/AnimationBone.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Scene/Object.h"
#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <unordered_map>

namespace Engine::Components
{
namespace
{
using Object = Engine::Core::Object;
using Engine::Model::AnglesToMatrix;
using Engine::Model::BoneRig;
using Engine::Model::BoneRigPose;
using Engine::Model::MatrixToAngles;
using glm::dmat3;
using glm::dmat4;
using glm::dvec3;

dmat4 Compose(const dvec3& position, const dmat3& turn, const dvec3& scale)
{
    return dmat4(glm::dvec4(turn[0] * scale.x, 0.), glm::dvec4(turn[1] * scale.y, 0.), glm::dvec4(turn[2] * scale.z, 0.), glm::dvec4(position, 1.));
}
dmat4 ToMatrix(const dvec3& position, const glm::vec3& rotation, const glm::vec3& scale)
{ return Compose(position, AnglesToMatrix(dvec3(rotation), BoneRig::RotationMode::XYZ), dvec3(scale)); }
dvec3 Sizes(const dmat3& matrix) { return { glm::length(matrix[0]), glm::length(matrix[1]), glm::length(matrix[2]) }; }
// The turn alone. A bone's length matters most, so what is skewed keeps Y.
dmat3 TurnOf(const dmat3& matrix)
{
    dmat3 turn(1.);
    if (glm::length(matrix[1]) < 1e-12) return turn;
    turn[1] = glm::normalize(matrix[1]);
    const dvec3 side = matrix[0] - turn[1] * glm::dot(matrix[0], turn[1]);
    turn[0] = glm::length(side) > 1e-12 ? glm::normalize(side) :
        glm::normalize(glm::cross(turn[1], std::abs(turn[1].z) < .9 ? dvec3(0., 0., 1.) : dvec3(1., 0., 0.)));
    turn[2] = glm::cross(turn[0], turn[1]);
    return turn;
}
bool Same(const dvec3& a, const dvec3& b) { return glm::distance(a, b) < 1e-7; }

std::unordered_map<std::string, Object*> Named(Object& root, const Model* model)
{
    std::unordered_map<std::string, Object*> found;
    const auto visit = [&](auto&& self, Object& object, bool bones) -> void
    {
        if (!bones || object.GetComponent<AnimationBone>()) found.emplace(object.name, &object);
        for (auto* child : object.Children) if (child) self(self, *child, bones);
    };
    // A mesh may be named like a bone: bones first.
    visit(visit, root, true);
    if (model) for (auto* node : model->ResolveNodes()) if (node) found.emplace(node->name, node);
    visit(visit, root, false);
    return found;
}
dmat4 Rest(const BoneRig& rig, int bone)
{
    const auto& own = rig.bones[bone];
    return own.parent >= 0 ? glm::affineInverse(rig.bones[own.parent].rest) * own.rest : own.rest;
}
}

ControlRigBones::ControlRigBones(std::shared_ptr<const BoneRig> rig, const Space& space) : m_pose(std::move(rig))
{
    m_space = Compose(space.position, glm::mat3_cast(space.rotation), dvec3(space.scale));
    m_fromSpace = glm::affineInverse(m_space);
    const auto& bones = Rig().bones;
    m_bones.resize(bones.size());
    std::vector<char> done(bones.size());
    const auto add = [&](auto&& self, int bone) -> void
    {
        if (done[bone]) return;
        done[bone] = 1;
        if (bones[bone].parent >= 0) self(self, bones[bone].parent);
        m_order.push_back(bone);
    };
    // In a rig without shapes any bone is a control.
    m_shaped = std::any_of(bones.begin(), bones.end(), [](const auto& bone) { return bone.isControl; });
    for (size_t bone = 0; bone < bones.size(); ++bone)
    {
        add(add, static_cast<int>(bone));
        m_bones[bone].takesInput = bones[bone].segment < 0 && (!m_shaped || bones[bone].isControl || bones[bone].keyed);
        m_bones[bone].rest = (bones[bone].parent < 0 ? m_space : dmat4(1.)) * Rest(Rig(), static_cast<int>(bone));
        m_bones[bone].toRest = glm::affineInverse(m_bones[bone].rest);
    }
}

void ControlRigBones::Bind(Object& root, const Model* model, std::vector<std::string>* problems)
{
    const auto named = Named(root, model);
    const auto& bones = Rig().bones;
    size_t missing = 0, elsewhere = 0;
    std::string firstMissing, firstElsewhere;
    for (const int bone : m_order)
    {
        const auto found = named.find(bones[bone].name);
        Object* object = found == named.end() ? nullptr : found->second;
        const Object* parent = bones[bone].parent >= 0 ? m_bones[bones[bone].parent].object : nullptr;
        if (!object) { if (!missing++) firstMissing = bones[bone].name; }
        else if (bones[bone].parent >= 0 && object->Parent != parent)
        {
            if (!elsewhere++) firstElsewhere = bones[bone].name;
            object = nullptr; // it would be put in a wrong place
        }
        if (m_bones[bone].object == object) continue;
        m_bones[bone].object = object;
        m_bones[bone].known = false;
        m_applied = m_evaluated = false;
    }
    FindSkins(root);
    if (!problems) return;
    if (missing) problems->push_back("The model lacks " + std::to_string(missing) + " of the rig's bones, such as '" + firstMissing +
        "'. Export it with all bones, not only those that deform.");
    if (elsewhere) problems->push_back(std::to_string(elsewhere) + " bones hang on another bone than in the rig, such as '" + firstElsewhere + "'.");
}

void ControlRigBones::FindSkins(Object& root)
{
    m_skins.clear();
    std::unordered_map<const Object*, int> indices;
    for (size_t bone = 0; bone < m_bones.size(); ++bone) if (m_bones[bone].object) indices.emplace(m_bones[bone].object, static_cast<int>(bone));
    const auto visit = [&](auto&& self, Object& object) -> void
    {
        if (auto* skeleton = object.GetComponent<Skeleton>())
        {
            Skin skin { &object, {} };
            for (const Object* joint : skeleton->ResolveJoints())
            {
                const auto found = indices.find(joint);
                skin.bones.push_back(found == indices.end() ? -1 : found->second);
            }
            m_skins.push_back(std::move(skin));
        }
        for (auto* child : object.Children) if (child) self(self, *child);
    };
    visit(visit, root);
}

// The skin gets what the bones' objects cannot hold, so that it moves as in Blender.
void ControlRigBones::WriteSkews(bool any)
{
    for (const auto& skin : m_skins)
    {
        auto* skeleton = skin.object->GetComponent<Skeleton>();
        if (!skeleton) continue;
        auto& skews = skeleton->jointSkews;
        if (!any || !m_skewed) { skews.clear(); continue; }
        skews.resize(skin.bones.size(), glm::mat4(1.f));
        for (size_t joint = 0; joint < skin.bones.size(); ++joint) if (skin.bones[joint] >= 0) skews[joint] = m_bones[skin.bones[joint]].skew;
    }
}

void ControlRigBones::Forget()
{
    m_skins.clear();
    for (auto& bone : m_bones) { bone.object = nullptr; bone.known = false; }
    m_applied = m_evaluated = false;
}

int ControlRigBones::FindBone(const Object* object) const
{
    if (object) for (size_t bone = 0; bone < m_bones.size(); ++bone) if (m_bones[bone].object == object) return static_cast<int>(bone);
    return -1;
}

ControlRigBones::Local ControlRigBones::Read(const Object& object)
{ return { object.transform.position, object.transform.rotation, object.transform.scale }; }
void ControlRigBones::Write(Object& object, const Local& local)
{
    object.transform.position = local.position;
    object.transform.rotation = local.rotation;
    object.transform.scale = local.scale;
}

ControlRigBones::Local ControlRigBones::LocalOf(int bone, const BoneRigPose::Moved& moved) const
{
    const dmat4 local = m_bones[bone].rest * Compose(moved.location, glm::mat3_cast(moved.rotation), moved.scale);
    return { dvec3(local[3]), glm::vec3(MatrixToAngles(TurnOf(dmat3(local)), BoneRig::RotationMode::XYZ)), glm::vec3(Sizes(dmat3(local))) };
}

// Bones somebody moved while the rig's pose was on them.
void ControlRigBones::TakeEdits()
{
    const auto& bones = Rig().bones;
    for (const int index : m_order)
    {
        auto& bone = m_bones[index];
        if (!bone.object || !bone.takesInput) continue;
        const Local is = Read(*bone.object);
        if (is == bone.output || is == bone.final) continue;
        // The same step for the bone before its constraints, which move it on from there.
        const dmat4 parent = bones[index].parent >= 0 ? m_pose.Matrix(bones[index].parent) : m_fromSpace;
        const auto matrix = [](const Local& local) { return ToMatrix(local.position, local.rotation, local.scale); };
        auto wanted = m_pose.MoveTo(index, parent * matrix(is) * glm::affineInverse(parent * matrix(bone.final)) * m_pose.Unconstrained(index));
        // What did not change by hand stays exactly as it was, and what is locked stays too.
        const auto before = m_pose.moved[index];
        const auto& control = bones[index].control;
        const auto mode = bones[index].rotationMode;
        const bool turned = !Same(dvec3(is.rotation), dvec3(bone.output.rotation)) && !Same(dvec3(is.rotation), dvec3(bone.final.rotation));
        const bool shifted = !Same(is.position, bone.output.position) && !Same(is.position, bone.final.position);
        const bool sized = !Same(dvec3(is.scale), dvec3(bone.output.scale));
        if (!turned) wanted.rotation = before.rotation;
        else if (control.lockRotation[0] || control.lockRotation[1] || control.lockRotation[2])
        {
            const auto order = mode == BoneRig::RotationMode::Quaternion || mode == BoneRig::RotationMode::AxisAngle ? BoneRig::RotationMode::XYZ : mode;
            const dvec3 were = MatrixToAngles(glm::mat3_cast(before.rotation), order);
            dvec3 angles = MatrixToAngles(glm::mat3_cast(wanted.rotation), order, &were);
            for (int axis = 0; axis < 3; ++axis) if (control.lockRotation[axis]) angles[axis] = were[axis];
            wanted.rotation = glm::quat_cast(AnglesToMatrix(angles, order));
        }
        for (int axis = 0; axis < 3; ++axis)
        {
            if (!shifted || control.lockLocation[axis] || bones[index].connected) wanted.location[axis] = before.location[axis];
            if (!sized || control.lockScale[axis]) wanted.scale[axis] = before.scale[axis];
        }
        bone.input = LocalOf(index, wanted);
    }
}

void ControlRigBones::Restore(bool edited)
{
    if (!m_applied) return;
    if (edited) TakeEdits();
    for (auto& bone : m_bones)
    {
        if (!bone.object) continue;
        const Local is = Read(*bone.object);
        // Written by something else since: that is the new input.
        if (!edited && !(is == bone.output) && !(is == bone.final)) continue;
        Write(*bone.object, bone.input);
    }
    WriteSkews(false);
    m_applied = false;
}

bool ControlRigBones::HasEdits() const
{
    return m_applied && std::any_of(m_bones.begin(), m_bones.end(), [](const auto& bone)
    {
        if (!bone.object || !bone.takesInput) return false;
        const Local is = Read(*bone.object);
        return !(is == bone.output) && !(is == bone.final);
    });
}

void ControlRigBones::RefreshFinal()
{
    if (m_applied) for (auto& bone : m_bones) if (bone.object) bone.final = Read(*bone.object);
}

void ControlRigBones::Apply(float weight, bool edited)
{
    Restore(edited);
    if (weight <= 0.f && m_evaluated) return;
    for (size_t bone = 0; bone < m_bones.size(); ++bone)
        if (m_bones[bone].object) SetInput(static_cast<int>(bone), Read(*m_bones[bone].object));
    Evaluate(weight);
    if (weight <= 0.f) return;
    for (auto& bone : m_bones) if (bone.object) { Write(*bone.object, bone.output); bone.final = bone.output; }
    WriteSkews(true);
    m_applied = true;
}

void ControlRigBones::SetInput(int index, const Local& local)
{
    auto& bone = m_bones[index];
    bone.input = local;
    if (bone.known && bone.input == bone.moved) return;
    bone.moved = bone.input;
    bone.known = m_changed = true;
    if (!bone.takesInput) return;
    const dmat4 own = bone.toRest * ToMatrix(bone.input.position, bone.input.rotation, bone.input.scale);
    auto& moved = m_pose.moved[index];
    // Numbers from a file are rounded: what is this near to the rest is at rest.
    moved.location = dvec3(own[3]);
    if (glm::length(moved.location) < 1e-7) moved.location = dvec3(0.);
    moved.scale = Sizes(dmat3(own));
    for (int axis = 0; axis < 3; ++axis) if (std::abs(moved.scale[axis] - 1.) < 1e-6) moved.scale[axis] = 1.;
    moved.rotation = glm::normalize(glm::quat_cast(TurnOf(dmat3(own))));
    if (moved.rotation.w < 0.) moved.rotation = -moved.rotation;
    if (1. - moved.rotation.w < 1e-13) moved.rotation = { 1., 0., 0., 0. };
}

void ControlRigBones::Evaluate(float weight)
{
    if (m_evaluated && !m_changed && m_lastProperties == m_pose.properties && weight == m_lastWeight) return;
    m_pose.Evaluate();
    m_evaluated = true;
    m_changed = false;
    m_lastProperties = m_pose.properties;
    m_lastWeight = weight;
    // Each below where its parent really is, so what an object cannot hold (skew) does not add up.
    const auto& bones = Rig().bones;
    static thread_local std::vector<dmat4> placed;
    placed.assign(m_bones.size(), dmat4(1.));
    m_skewed = false;
    for (const int index : m_order)
    {
        auto& bone = m_bones[index];
        const int parent = bones[index].parent;
        const dmat4 wanted = m_space * m_pose.Matrix(index);
        const dmat4 local = parent < 0 ? wanted : glm::affineInverse(placed[parent]) * wanted;
        const dmat3 turn = TurnOf(dmat3(local));
        dvec3 position(local[3]), size = Sizes(dmat3(local));
        const dvec3 before(bone.input.rotation);
        dvec3 angles = MatrixToAngles(turn, BoneRig::RotationMode::XYZ, &before);
        if (weight < 1.f && bone.known)
        {
            position = glm::mix(bone.input.position, position, static_cast<double>(weight));
            size = glm::mix(dvec3(bone.input.scale), size, static_cast<double>(weight));
            angles = MatrixToAngles(glm::mat3_cast(glm::slerp(glm::quat_cast(AnglesToMatrix(before, BoneRig::RotationMode::XYZ)),
                glm::quat_cast(turn), static_cast<double>(weight))), BoneRig::RotationMode::XYZ, &before);
        }
        bone.output = { position, glm::vec3(angles), glm::vec3(size) };
        // A bone the model lacks stands where it should for those below it.
        placed[index] = (parent < 0 ? dmat4(1.) : placed[parent]) * ToMatrix(bone.output.position, bone.output.rotation, bone.output.scale);
        bone.skew = glm::mat4(1.f);
        if (std::abs(glm::determinant(dmat3(placed[index]))) < 1e-12) continue;
        const dmat3 skew = glm::inverse(dmat3(placed[index])) * dmat3(wanted);
        double most = 0.;
        for (int column = 0; column < 3; ++column) for (int row = 0; row < 3; ++row) most = std::max(most, std::abs(skew[column][row] - (column == row ? 1. : 0.)));
        if (most < 1e-5) continue;
        m_skewed = true;
        bone.skew = glm::mat4(glm::mat3(static_cast<double>(weight) * (skew - dmat3(1.)) + dmat3(1.)));
    }
}

bool ControlRigBones::FindSpace(const BoneRig& rig, Object& root, const Model* model, Space& space, std::string& error)
{
    const auto named = Named(root, model);
    bool found = false;
    size_t fits = 0, misses = 0;
    std::string first;
    for (size_t index = 0; index < rig.bones.size(); ++index)
    {
        const auto& bone = rig.bones[index];
        const auto object = named.find(bone.name);
        if (object == named.end()) continue;
        const Local local = Read(*object->second);
        const dmat4 is = ToMatrix(local.position, local.rotation, local.scale), rest = Rest(rig, static_cast<int>(index));
        if (bone.parent < 0 && !found)
        {
            const dmat4 between = is * glm::affineInverse(rest);
            space.scale = glm::length(dvec3(between[1]));
            if (space.scale < 1e-9) { error = "The bone '" + bone.name + "' has no size."; return false; }
            space.rotation = glm::normalize(glm::quat_cast(TurnOf(dmat3(between))));
            space.position = dvec3(between[3]);
            found = true;
        }
        const dmat4 wanted = bone.parent < 0 ? Compose(space.position, glm::mat3_cast(space.rotation), dvec3(space.scale)) * rest : rest;
        double off = 0.;
        for (int axis = 0; axis < 3; ++axis) off = std::max(off, glm::length(dvec3(is[axis] - wanted[axis])));
        off = std::max(off, glm::length(dvec3(is[3] - wanted[3])) / std::max(bone.length, 1e-3));
        if (off < .02) ++fits;
        else if (!misses++) first = bone.name;
    }
    if (!found) { error = "The model has none of the rig's first bones."; return false; }
    if (misses > fits / 50)
    {
        error = std::to_string(misses) + " bones have another rest pose or other axes than in the rig, such as '" + first +
            "'. Export the model with tools/blender/export_control_rig.py, or as FBX without changed bone axes.";
        return false;
    }
    return true;
}
}
