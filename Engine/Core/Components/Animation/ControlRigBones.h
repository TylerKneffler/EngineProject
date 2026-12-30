#pragma once
#include "Core/Model/Animation/BoneRigPose.h"
#include <glm/glm.hpp>
#include <memory>
#include <string>
#include <vector>

namespace Engine::Core { class Object; }
namespace Engine::Components
{
class ControlRig;
class Model;
// Runs a character's own rig (a .controlrig file) on its bones. A bone's own
// position, rotation and scale say how it was moved from its rest, by a clip, a
// person or a script. Apply works out where the constraints and drivers put all
// bones and writes that; Restore gives each bone back what it had. On the scene's thread.
class ControlRigBones
{
public:
    using Object = Engine::Core::Object;
    using BoneRig = Engine::Model::BoneRig;
    using BoneRigPose = Engine::Model::BoneRigPose;
    // How the rig's own space lies in the object above its first bone: glTF turns Z up into Y up.
    struct Space { glm::dvec3 position { 0. }; glm::dquat rotation { 1., 0., 0., 0. }; double scale = 1.; };

    ControlRigBones(std::shared_ptr<const BoneRig> rig, const Space& space);
    // Finds the bones by name. What does not fit goes to problems.
    void Bind(Object& root, const Model* model, std::vector<std::string>* problems = nullptr);
    void Forget();                      // the objects are gone, or hold a new pose
    // Weight: how much of the rig's pose, over the bones' own. Edited: a bone somebody
    // moved since the last time is taken to its new place, not only by its own numbers.
    void Apply(float weight, bool edited);
    void Restore(bool edited);
    // After every constraint, so that what they changed is not taken for an edit.
    void RefreshFinal();
    bool IsApplied() const { return m_applied; }
    // Somebody moved a control since: the rig has to follow.
    bool HasEdits() const;

    const BoneRig& Rig() const { return m_pose.Rig(); }
    const BoneRigPose& Pose() const { return m_pose; }
    std::vector<double>& Properties() { return m_pose.properties; }
    Object* BoneObject(int bone) const { return m_bones[bone].object; }
    int FindBone(const Object* object) const;

    // ---- A pose without the objects, for baking. ----
    struct Local
    {
        glm::dvec3 position { 0. };
        glm::vec3 rotation { 0.f }, scale { 1.f };
        bool operator==(const Local& other) const { return position == other.position && rotation == other.rotation && scale == other.scale; }
    };
    static Local Read(const Object& object);
    // The bone's own numbers in the model for how Blender says it was moved.
    Local LocalOf(int bone, const BoneRigPose::Moved& moved) const;
    // A person or a clip moves this bone. The others follow the rig, whatever a clip has for them.
    bool TakesInput(int bone) const { return m_bones[bone].takesInput; }
    // Without any, every bone is a control.
    bool HasShapes() const { return m_shaped; }
    void SetInput(int bone, const Local& local);
    void Evaluate(float weight = 1.f);  // when something changed
    const Local& Output(int bone) const { return m_bones[bone].output; }
    // Of the pose, what the output cannot hold; identity mostly.
    const glm::mat4& Skew(int bone) const { return m_bones[bone].skew; }
    // Where the rig has the bone, in the space of the object above the first ones.
    glm::dmat4 Wanted(int bone) const { return m_space * m_pose.Matrix(bone); }

    // Works out the way the rig lies in the model from the bones' rest, as imported.
    // False with the reason: the bones do not fit the rig.
    static bool FindSpace(const BoneRig& rig, Object& root, const Model* model, Space& space, std::string& error);

private:
    struct Bone
    {
        Object* object = nullptr;
        Local input, output, final, moved; // moved: the input that the solver has now
        glm::dmat4 rest { 1. }, toRest { 1. }; // below its parent
        glm::mat4 skew { 1.f };        // of the pose, that output cannot hold
        bool known = false;             // the solver has `moved`
        bool takesInput = true;
    };
    // An object of the character with a skeleton, and the rig's bone for each of its joints, or -1.
    struct Skin { Object* object = nullptr; std::vector<int> bones; };
    static void Write(Object& object, const Local& local);
    void FindSkins(Object& root);
    void WriteSkews(bool any);
    void TakeEdits();
    BoneRigPose m_pose;
    glm::dmat4 m_space { 1. }, m_fromSpace { 1. };
    std::vector<Bone> m_bones;          // as in the rig
    std::vector<int> m_order;           // parents first
    std::vector<Skin> m_skins;
    std::vector<double> m_lastProperties;
    float m_lastWeight = -1.f;
    bool m_skewed = false, m_shaped = false, m_applied = false, m_evaluated = false, m_changed = true;
};
}
