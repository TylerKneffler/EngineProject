// A character's own rig (.controlrig): the solver against poses Blender made of the same rig
// (BoneRigFixture.json: every constraint type with its spaces and ways of mixing, every way to
// inherit, four IK chains; BoneRigFeatures.json: every option of IK and of bending bones, IK of unevenly
// scaled bones, bones that keep to a surface, keys on a bend, bends with short handles), and ControlRig running one on a character's bones.
#include "Core/Components/Animation/AnimationManager.h"
#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/ControlRigBake.h"
#include "Core/Components/Animation/ControlRigBones.h"
#include "Core/Components/Animation/ControlRigBuilder.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Model/Animation/BoneRigMath.h"
#include "Core/Model/Animation/BoneRigPose.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/Json.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <glm/gtc/matrix_transform.hpp>

using namespace Engine::Components;
using Engine::Core::Object;
using Engine::Model::AnglesToMatrix;
using Engine::Model::BoneRig;
using Engine::Model::BoneRigPose;
using Engine::Serialization::JsonValue;

namespace
{
int failures = 0;
void Check(bool condition, int line)
{
    if (!condition) { std::fprintf(stderr, "FAILED line %d\n", line); ++failures; }
}
#define CHECK(condition) Check((condition), __LINE__)

void SetMoved(BoneRigPose& pose, int bone, const JsonValue& value)
{
    const auto at = [&](int i) { return value.ArrayAt(i).AsDouble(); };
    auto& moved = pose.moved[bone];
    moved.location = { at(0), at(1), at(2) };
    int next = 7;
    const auto mode = pose.Rig().bones[bone].rotationMode;
    if (mode == BoneRig::RotationMode::Quaternion) moved.rotation = glm::normalize(glm::dquat(at(3), at(4), at(5), at(6)));
    else if (mode == BoneRig::RotationMode::AxisAngle) moved.rotation = glm::angleAxis(at(3), glm::normalize(glm::dvec3(at(4), at(5), at(6))));
    else { moved.rotation = glm::quat_cast(AnglesToMatrix({ at(3), at(4), at(5) }, mode)); next = 6; }
    moved.scale = { at(next), at(next + 1), at(next + 2) };
}

void SolverMatchesBlender()
{
    const auto file = Engine::Serialization::JsonParseFile(".local/tests/BoneRigFixture.json");
    std::string error;
    const auto rig = BoneRig::Read(file["rig"], error);
    if (!rig) { std::fprintf(stderr, "%s\n", error.c_str()); ++failures; return; }
    CHECK(rig->notes.empty());
    for (size_t p = 0; p < file["poses"].ArraySize(); ++p)
    {
        const auto& pose = file["poses"].ArrayAt(p);
        BoneRigPose solver(rig);
        for (size_t i = 0; i < pose["basis"].ObjectSize(); ++i) SetMoved(solver, rig->FindBone(pose["basis"].ObjectKey(i)), pose["basis"].ObjectValue(i));
        solver.Evaluate();
        double worst = 0.;
        size_t compared = 0;
        for (size_t i = 0; i < pose["pose"].ObjectSize(); ++i)
        {
            const std::string name = pose["pose"].ObjectKey(i);
            const auto& wanted = pose["pose"].ObjectValue(i);
            const int bone = rig->FindBone(name);
            double off = 0.;
            for (int column = 0; column < 4; ++column)
            {
                const glm::dvec3 there(wanted.ArrayAt(column * 3).AsDouble(), wanted.ArrayAt(column * 3 + 1).AsDouble(), wanted.ArrayAt(column * 3 + 2).AsDouble());
                off = std::max(off, glm::distance(there, glm::dvec3(solver.Matrix(bone)[column])) * (column == 3 ? 1. : rig->bones[bone].length));
            }
            worst = std::max(worst, off);
            ++compared;
            if (off > 1e-4) { std::fprintf(stderr, "FAILED '%s', bone %s: %.6f off\n", pose["name"].AsString().c_str(), name.c_str(), off); ++failures; }
        }
        std::printf("pose '%s': %zu bones, at most %.6f off\n", pose["name"].AsString().c_str(), compared, worst);
        CHECK(compared >= 150);
    }
}

// One chain of bones for each way inverse kinematics and bending bones can be set up in Blender.
void FeaturesMatchBlender()
{
    const auto file = Engine::Serialization::JsonParseFile(".local/tests/BoneRigFeatures.json");
    const auto matrix = [](const JsonValue& numbers)
    {
        glm::dmat4 out(1.);
        for (int i = 0; i < 12; ++i) out[i / 3][i % 3] = numbers.ArrayAt(i).AsDouble();
        return out;
    };
    for (const char* part : { "chains", "bends", "more", "floors", "uneven", "wraps", "keys", "ends" })
    {
        std::string error;
        const auto rig = BoneRig::Read(file[part]["rig"], error);
        if (!rig) { std::fprintf(stderr, "%s: %s\n", part, error.c_str()); ++failures; continue; }
        CHECK(rig->notes.empty());
        const auto& poses = file[part]["poses"];
        double worst = 0., worstJoint = 0.;
        size_t joints = 0;
        for (size_t p = 0; p < poses.ArraySize(); ++p)
        {
            const auto& pose = poses.ArrayAt(p);
            BoneRigPose solver(rig);
            for (size_t i = 0; i < pose["basis"].ObjectSize(); ++i) SetMoved(solver, rig->FindBone(pose["basis"].ObjectKey(i)), pose["basis"].ObjectValue(i));
            for (size_t i = 0; i < pose["properties"].ArraySize(); ++i)
            {
                const auto& value = pose["properties"].ArrayAt(i);
                const int property = rig->FindProperty(rig->FindBone(value.ArrayAt(0).AsString()), value.ArrayAt(1).AsString());
                CHECK(property >= 0);
                if (property >= 0) solver.properties[property] = value.ArrayAt(2).AsDouble();
            }
            solver.Evaluate();
            const auto compare = [&](const std::string& name, const glm::dmat4& wanted, const glm::dmat4& is, double length, double& most)
            {
                double off = 0.;
                for (int column = 0; column < 4; ++column) off = std::max(off, glm::distance(glm::dvec3(wanted[column]), glm::dvec3(is[column])) * (column == 3 ? 1. : length));
                most = std::max(most, off);
                if (off > 1e-4) { std::fprintf(stderr, "FAILED %s, pose %s, bone %s: %.6f off\n", part, pose["name"].AsString().c_str(), name.c_str(), off); ++failures; }
            };
            for (size_t i = 0; i < pose["pose"].ObjectSize(); ++i)
            {
                const int bone = rig->FindBone(pose["pose"].ObjectKey(i));
                compare(pose["pose"].ObjectKey(i), matrix(pose["pose"].ObjectValue(i)), solver.Matrix(bone), rig->bones[bone].length, worst);
            }
            for (size_t i = 0; i < pose["segments"].ObjectSize(); ++i)
            {
                const int bone = rig->FindBone(pose["segments"].ObjectKey(i));
                const auto& list = pose["segments"].ObjectValue(i);
                CHECK(solver.Segments(bone).size() == list.ArraySize());
                // The skin beside a segment is as far away as the segment is long, at most.
                for (size_t joint = 0; joint < list.ArraySize() && joint < solver.Segments(bone).size(); ++joint, ++joints)
                    compare(pose["segments"].ObjectKey(i), matrix(list.ArrayAt(joint)), solver.Segments(bone)[joint], rig->bones[bone].length / rig->bones[bone].bend.segments, worstJoint);
            }
        }
        std::printf("%s: %zu poses of %zu bones, at most %.6f off; %zu joints of curves, at most %.6f off\n", part, poses.ArraySize(), rig->bones.size(), worst, joints, worstJoint);
        CHECK(poses.ArraySize() == 3 && (joints > 0) == (std::string(part) == "bends" || std::string(part) == "keys" || std::string(part) == "ends"));
    }
}

// Two bones, the second hanging on the first, which bends; a driver sets how much, at rest too.
void BendingBonesMoveTheirJoints()
{
    const std::string text = R"({ "format": "controlrig", "version": 1, "armature": "Bend", "bones": [
      { "name": "a", "parent": -1, "length": 1, "rest": [1,0,0, 0,1,0, 0,0,1, 0,0,0], "deform": true,
        "bend": { "segments": 4, "rest": [0,0,0,0, 0,0, 1,1, 1,1,1, 1,1,1], "moved": [0,0,0,0, 0,0, 0,0, 1,1,1, 1,1,1], "end": { "kind": "AUTO", "bone": 1 } } },
      { "name": "b", "parent": 0, "length": 1, "rest": [1,0,0, 0,1,0, 0,0,1, 0,1,0], "connected": true },
      { "name": "a.bend.2", "parent": 0, "length": 0.25, "rest": [1,0,0, 0,1,0, 0,0,1, 0,0.5,0], "deform": true, "segment": 2 },
      { "name": "rider", "parent": -1, "length": 1, "rest": [1,0,0, 0,1,0, 0,0,1, 0,0.5,0], "constraints": [
        { "name": "On", "type": "ARMATURE", "influence": 1, "targets": [ { "bone": 0, "weight": 1 } ] } ] } ],
     "shapes": {}, "collections": [], "notes": [],
     "properties": [ { "bone": "b", "name": "ease", "type": "float", "value": 1, "minimum": 0, "maximum": 1 } ],
     "drivers": [ { "set": { "bone": 0, "value": "bendRest", "index": 7 }, "type": "SUM", "variables": [ { "name": "v", "property": ["b", "ease"] } ] } ] })";
    std::string error;
    const auto rig = BoneRig::Read(Engine::Serialization::JsonParse(text), error);
    if (!rig) { std::fprintf(stderr, "%s\n", error.c_str()); ++failures; return; }
    CHECK(rig->notes.empty());
    BoneRigPose pose(rig);
    pose.Evaluate();
    CHECK(glm::distance(glm::dvec3(pose.Matrix(2)[3]), glm::dvec3(0., .5, 0.)) < 1e-9);
    pose.moved[1].rotation = glm::angleAxis(glm::radians(60.), glm::dvec3(0., 0., 1.));
    pose.Evaluate();
    // The end turns toward -X, so the middle swings out to the other side; what rides on it does the same.
    const glm::dvec3 middle(pose.Matrix(2)[3]);
    CHECK(middle.x > .03 && std::abs(middle.z) < 1e-9);
    CHECK(glm::distance(middle, glm::dvec3(pose.Matrix(3)[3])) < 1e-9);
    pose.properties[0] = 0.;                // without ease it stays straight
    pose.Evaluate();
    CHECK(std::abs(pose.Matrix(2)[3].x) < 1e-9);
    pose.properties[0] = 1.;
    pose.Evaluate();
    CHECK(glm::distance(middle, glm::dvec3(pose.Matrix(2)[3])) < 1e-9);
}

// Two bones: "hand" is a control; "arm" copies its place by the property "follow"; "skin" hangs on the arm.
const char* SmallRig = R"({ "format": "controlrig", "version": 1, "armature": "Small",
 "bones": [
  { "name": "root", "parent": -1, "length": 1, "rest": [1,0,0, 0,0,1, 0,-1,0, 0,0,0] },
  { "name": "hand.L", "parent": 0, "length": 0.5, "rest": [1,0,0, 0,0,1, 0,-1,0, 1,0,2], "rotationMode": "XYZ",
    "control": { "shape": "Ring", "size": [1,1,1], "lockRotation": [true,false,false], "collections": ["Hands"] } },
  { "name": "arm", "parent": 0, "length": 1, "rest": [1,0,0, 0,0,1, 0,-1,0, 0,0,1], "constraints": [
    { "name": "Copy", "type": "COPY_LOCATION", "influence": 1, "ownerSpace": "WORLD", "targetSpace": "WORLD", "target": 1 } ] },
  { "name": "skin", "parent": 2, "length": 1, "rest": [1,0,0, 0,0,1, 0,-1,0, 0,0,2], "deform": true } ],
 "shapes": { "Ring": [[-1,0,0, 1,0,0], [0,0,-1, 0,0,1]] }, "collections": [ { "name": "Hands", "visible": true } ],
 "properties": [ { "bone": "hand.L", "name": "follow", "type": "float", "value": 1, "minimum": 0, "maximum": 1 },
  { "bone": "hand.L", "name": "space", "type": "int", "value": 1, "minimum": 0, "maximum": 1, "items": [[0,"World"],[1,"Root"],[2,"Chest"]] } ],
 "drivers": [ { "set": { "bone": 2, "constraint": "Copy", "value": "influence" }, "type": "SUM",
   "variables": [ { "name": "v", "property": ["hand.L", "follow"] } ] } ],
 "notes": [] })";

struct Character
{
    Engine::Scene::Scene scene;
    Object *root = scene.AddObject("Character"), *armature = nullptr, *bones[4] {};
    ControlRig* rig = nullptr;
    explicit Character(const std::string& file)
    {
        auto* model = root->AddComponent<Model>();
        armature = Child("Armature", root, {});
        armature->transform.position = { .5, 0., 0. };
        // Z up to Y up on the first bone, as glTF files have it: its rest there is unturned.
        bones[0] = Child("root", armature, { 0., 0., 0. });
        bones[1] = Child("hand.L", bones[0], { 1., 2., 0. });
        bones[2] = Child("arm", bones[0], { 0., 1., 0. });
        bones[3] = Child("skin", bones[2], { 0., 1., 0. });
        for (unsigned i = 0; i < 4; ++i) model->BindNode(i, bones[i]);
        rig = root->AddComponent<ControlRig>();
        const auto built = ControlRigBuilder::BuildFromFile(*rig, file);
        if (!built.found) std::fprintf(stderr, "%s\n", built.message.c_str());
        CHECK(built.found);
    }
    Object* Child(const char* name, Object* parent, glm::dvec3 place)
    {
        auto* object = scene.AddObject(name);
        scene.SetParentLocal(object, parent);
        object->transform.position = place;
        return object;
    }
    bool At(int bone, glm::dvec3 place, double tolerance = 1e-5) const
    {
        const auto is = bones[bone]->transform.GetWorldPositionD();
        if (glm::distance(is, place) <= tolerance) return true;
        std::fprintf(stderr, "  %s is at %.4f %.4f %.4f, not %.4f %.4f %.4f\n", bones[bone]->name.c_str(), is.x, is.y, is.z, place.x, place.y, place.z);
        return false;
    }
};

void RunsOnACharacter(const std::string& file)
{
    Character character(file);
    auto& rig = *character.rig;
    auto* hand = character.bones[1];
    CHECK(rig.Problems().empty());
    for (const auto& problem : rig.Problems()) std::fprintf(stderr, "  %s\n", problem.c_str());
    CHECK(rig.FindPanel("Hands"));
    const auto* follow = rig.FindParameter("follow (hand.L)");
    const auto* space = rig.FindParameter("space (hand.L)");
    CHECK(follow && follow->value == 1.f && follow->panel == "Hands" && follow->rigProperty == "follow" && follow->rigBone == "hand.L");
    CHECK(space && space->kind == ControlRig::ParameterKind::Choice && space->choices.size() == 3 && space->choices[2] == "Chest" && space->maximum == 2.f);

    // The arm goes to the hand, and the skin with it; taking the pose off leaves what was there.
    character.scene.ApplyPoseConstraints();
    CHECK(rig.HasOffsets());
    CHECK(character.At(1, { 1.5, 2., 0. }) && character.At(2, { 1.5, 2., 0. }) && character.At(3, { 1.5, 3., 0. }));
    rig.RemoveOffsets();
    CHECK(!rig.HasOffsets() && character.At(2, { .5, 1., 0. }) && character.At(3, { .5, 2., 0. }));

    hand->transform.position.x = 2.;
    for (int again = 0; again < 3; ++again) character.scene.ApplyPoseConstraints();
    CHECK(character.At(2, { 2.5, 2., 0. }) && character.At(3, { 2.5, 3., 0. }));

    // Half of the influence, through the parameter and the driver.
    CHECK(rig.SetValue("follow (hand.L)", .5f));
    character.scene.ApplyPoseConstraints();
    CHECK(character.At(2, { 1.5, 1.5, 0. }) && character.At(1, { 2.5, 2., 0. }));
    rig.ClearValues();

    // In the editor's preview: a control moved by hand stays there; what is locked does not turn.
    rig.keepEdits = true;
    character.scene.ApplyPoseConstraints();
    hand->transform.position.y = 3.;
    hand->transform.rotation = { .4f, .3f, 0.f };
    character.scene.ApplyPoseConstraints();
    CHECK(character.At(1, { 2.5, 3., 0. }) && character.At(2, { 2.5, 3., 0. }));
    CHECK(std::abs(hand->transform.rotation.x) < 1e-4f && std::abs(hand->transform.rotation.y) > .2f);
    rig.RemoveOffsets();
    CHECK(character.At(1, { 2.5, 3., 0. }) && character.At(2, { .5, 1., 0. }));
    rig.keepEdits = false;

    // A clip that moves the bones themselves is left alone, half of it when half blended in.
    character.bones[2]->transform.position = { 0., 5., 0. };
    rig.SetAnimatedValues({}, 0.f);
    character.scene.ApplyPoseConstraints();
    CHECK(character.At(2, { .5, 5., 0. }) && !rig.HasOffsets());
    rig.SetAnimatedValues({}, .5f);
    character.scene.ApplyPoseConstraints();
    CHECK(character.At(2, { 1.5, 4., 0. }));
    rig.RemoveOffsets();
    rig.rigUse = ControlRig::RigUse::Never;
    character.scene.ApplyPoseConstraints();
    CHECK(character.At(2, { .5, 5., 0. }));

    // Saved and read again.
    rig.rigUse = ControlRig::RigUse::Always;
    ControlRig copy;
    copy.Deserialize(rig.Serialize());
    CHECK(copy.rigFile == rig.rigFile && copy.rigUse == ControlRig::RigUse::Always && glm::distance(copy.rigRotation, rig.rigRotation) < 1e-4f);
    CHECK(copy.FindParameter("follow (hand.L)") && copy.FindParameter("follow (hand.L)")->rigProperty == "follow");
    // Building again adds nothing.
    const size_t parameters = rig.parameters.size(), panels = rig.panels.size();
    character.bones[2]->transform.position = { 0., 1., 0. };
    hand->transform.position = { 1., 2., 0. };
    hand->transform.rotation = {};
    CHECK(ControlRigBuilder::BuildFromFile(rig, file).found && rig.parameters.size() == parameters && rig.panels.size() == panels);
}

void ClipsSayWhatTheyMove()
{
    Engine::Model::AnimationClip clip, copy;
    copy.movesRigControls = true;
    copy.Deserialize(clip.Serialize());
    CHECK(!copy.movesRigControls);
    clip.movesRigControls = true;
    copy.Deserialize(clip.Serialize());
    CHECK(copy.movesRigControls);
}

// A clip of the controls, baked: the same pose without the rig.
void Bakes(const std::string& file)
{
    using Channel = Engine::Model::AnimationChannel;
    Character character(file);
    Engine::Model::AnimationClip clip;
    clip.clipName = "Wave";
    clip.duration = 1.f;
    clip.movesRigControls = true;
    Channel hand;
    hand.nodeIndex = 1;
    hand.path = Channel::Path::Translation;
    hand.valueWidth = 3;
    hand.times = { 0.f, 1.f };
    hand.values = { 1.f, 2.f, 0.f, 3.f, 4.f, 0.f };
    clip.channels.push_back(hand);
    CHECK(character.rig->KeysOnlyControls(clip));
    // What a clip has for a bone that follows the rig does not count.
    Channel arm = hand;
    arm.nodeIndex = 2;
    arm.values = { 9.f, 9.f, 9.f, 9.f, 9.f, 9.f };
    clip.channels.push_back(arm);
    CHECK(!character.rig->KeysOnlyControls(clip));
    Engine::Model::AnimationClip::ComponentMorphTrack follow;
    follow.name = "follow (hand.L)";
    follow.times = { 0.f, 1.f };
    follow.weights = { 1.f, .5f };
    clip.rigParameters.push_back(follow);
    const auto baked = ControlRigBake::Bake(*character.rig, clip, 30.f);
    if (!baked.done) std::fprintf(stderr, "%s\n", baked.message.c_str());
    CHECK(baked.done && !clip.movesRigControls && clip.rigParameters.empty() && clip.channels.size() == 1 && clip.channels[0].nodeIndex == 2);
    if (clip.channels.empty()) return;
    const auto& keys = clip.channels[0].values;
    // At the end the hand is at 3, 4, and the arm half way there from 0, 1.
    CHECK(keys.size() >= 6 && clip.channels[0].targetPath == "Armature/root/arm");
    CHECK(std::abs(keys[0] - 1.f) < 1e-4f && std::abs(keys[1] - 2.f) < 1e-4f);
    CHECK(std::abs(keys[keys.size() - 3] - 1.5f) < 1e-4f && std::abs(keys[keys.size() - 2] - 2.5f) < 1e-4f);
}

// A turned bone that does not take its parent's uneven scale. Its object cannot leave all of that out, the skin has to.
void SkinIsSkewedToo(const std::string& file)
{
    std::ofstream(file, std::ios::binary) << R"({ "format": "controlrig", "version": 1, "source": "test", "armature": "Rig", "bones": [
  { "name": "wide", "parent": -1, "length": 1, "rest": [1,0,0, 0,1,0, 0,0,1, 0,0,0], "rotationMode": "XYZ" },
  { "name": "turned", "parent": 0, "length": 1, "rest": [1,0,0, 0,1,0, 0,0,1, 0,1,0], "rotationMode": "XYZ", "inheritScale": "NONE", "deform": true } ],
 "shapes": {}, "collections": [], "properties": [], "drivers": [], "notes": [] })";
    Engine::Scene::Scene scene;
    Object* root = scene.AddObject("Character");
    Object* bones[2] { scene.AddObject("wide"), scene.AddObject("turned") };
    scene.SetParentLocal(bones[0], root);
    scene.SetParentLocal(bones[1], bones[0]);
    bones[1]->transform.position = { 0., 1., 0. };
    auto* model = root->AddComponent<Model>();
    auto* skeleton = root->AddComponent<Skeleton>();
    skeleton->jointNodes = { 0, 1 };
    skeleton->inverseBindMatrices = { glm::mat4(1.f), glm::translate(glm::mat4(1.f), { 0.f, -1.f, 0.f }) };
    for (unsigned i = 0; i < 2; ++i) model->BindNode(i, bones[i]);
    auto* rig = root->AddComponent<ControlRig>();
    CHECK(ControlRigBuilder::BuildFromFile(*rig, file).found);
    const auto skin = [&](const glm::vec4& rest) { return glm::vec3(glm::mat4(bones[1]->transform.GetWorldMatrix()) * skeleton->SkinBind(1) * rest); };
    const glm::vec4 rest(1.f, 1.f, 0.f, 1.f);
    scene.ApplyPoseConstraints();
    CHECK(skeleton->jointSkews.empty() && glm::distance(skin(rest), glm::vec3(rest)) < 1e-5f);
    rig->RemoveOffsets();
    bones[0]->transform.scale = { 2.f, 1.f, 1.f };
    bones[1]->transform.rotation = { 0.f, 0.f, glm::radians(45.f) };
    const float side = std::sqrt(.5f);
    scene.ApplyPoseConstraints();
    CHECK(skeleton->jointSkews.size() == 2);
    CHECK(glm::distance(skin(rest), { side, 1.f + side, 0.f }) < 1e-5f);
    CHECK(glm::distance(skin({ 0.f, 2.f, 0.f, 1.f }), { -side, 1.f + side, 0.f }) < 1e-5f);
    rig->RemoveOffsets();
    CHECK(skeleton->jointSkews.empty());

    // ---- The same in a clip that is baked: played without the rig ----
    using Channel = Engine::Model::AnimationChannel;
    bones[0]->transform.scale = { 1.f, 1.f, 1.f };
    bones[1]->transform.rotation = {};
    Engine::Model::AnimationClip clip;
    clip.clipName = "Widen";
    clip.duration = 1.f;
    clip.movesRigControls = true;
    const auto key = [&](unsigned node, Channel::Path path, unsigned width, std::vector<float> values)
    {
        Channel channel;
        channel.nodeIndex = node;
        channel.path = path;
        channel.valueWidth = width;
        channel.times = { 0.f, 1.f };
        channel.values = std::move(values);
        clip.channels.push_back(std::move(channel));
    };
    const float half = glm::radians(22.5f);
    key(0, Channel::Path::Scale, 3, { 1.f, 1.f, 1.f, 2.f, 1.f, 1.f });
    key(1, Channel::Path::Rotation, 4, { 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, std::sin(half), std::cos(half) });
    auto baked = clip;
    CHECK(ControlRigBake::BakeOwnRig(*rig, baked, 30.f).done);
    const auto isSkew = [](const Channel& channel) { return channel.path == Channel::Path::Skew; };
    CHECK(std::count_if(baked.channels.begin(), baked.channels.end(), isSkew) == 1);

    // Another program's bake has no skew: worse than the engine's, unless the motion is another one.
    auto theirs = baked;
    theirs.channels.erase(std::remove_if(theirs.channels.begin(), theirs.channels.end(), [](const Channel& channel) { return channel.nodeIndex == 1; }), theirs.channels.end());
    Channel turn, size;
    turn.nodeIndex = size.nodeIndex = 1;
    turn.path = Channel::Path::Rotation;
    turn.valueWidth = 4;
    size.path = Channel::Path::Scale;
    for (int step = 0; step <= 60; ++step)
    {
        const double at = step / 60.;
        glm::dmat3 axes(glm::rotate(glm::dmat4(1.), glm::radians(45.) * at, glm::dvec3(0., 0., 1.)));
        for (int axis = 0; axis < 3; ++axis) axes[axis].x /= 1. + at;
        const glm::dquat split = Engine::Model::BoneRigMath::Quat(axes); // as Blender does
        for (const double value : { split.x, split.y, split.z, split.w }) turn.values.push_back(static_cast<float>(value));
        for (int axis = 0; axis < 3; ++axis) size.values.push_back(static_cast<float>(glm::length(axes[axis])));
        turn.times.push_back(static_cast<float>(at));
    }
    size.times = turn.times;
    theirs.channels.push_back(turn);
    theirs.channels.push_back(size);
    const auto same = ControlRigBake::Compare(*rig, clip, theirs);
    CHECK(same.lost > .05f && same.differs < 3e-3f && same.IsWorse() && same.bone == "turned");
    std::printf("a clip without skew: %.4f off, %.6f of it not explained\n", same.lost, same.differs);
    auto another = theirs;
    for (auto& channel : another.channels) if (channel.path == Channel::Path::Scale) for (float& value : channel.values) value += 1.f;
    CHECK(!ControlRigBake::Compare(*rig, clip, another).IsWorse());
    Channel morph;
    morph.path = Channel::Path::Weights;
    morph.targetMesh = "face";
    morph.valueWidth = 1;
    morph.times = { 0.f };
    morph.values = { .5f };
    theirs.channels.push_back(morph);
    ControlRigBake::TakeBones(*rig, baked, theirs);
    CHECK(theirs.channels.size() == baked.channels.size() + 1 && theirs.channels.front().targetMesh == "face");

    rig->rigUse = ControlRig::RigUse::Never;
    auto* manager = root->AddComponent<AnimationManager>();
    Engine::Model::AnimationClip loaded, still;
    loaded.Deserialize(theirs.Serialize()); // as saved with the model
    still.clipName = "Still";
    still.duration = 1.f;
    manager->clips = { loaded, still };
    manager->clip = "Widen";
    manager->looping = false;
    manager->playing = false;
    manager->time = 1.f;
    manager->Tick(0.f);
    CHECK(skeleton->jointSkews.size() == 2);
    CHECK(glm::distance(skin(rest), { side, 1.f + side, 0.f }) < 1e-4f);
    CHECK(glm::distance(skin({ 0.f, 2.f, 0.f, 1.f }), { -side, 1.f + side, 0.f }) < 1e-4f);
    // Half faded out it is half there, and then gone.
    const glm::mat4 full = skeleton->jointSkews.empty() ? glm::mat4(1.f) : skeleton->jointSkews[1];
    manager->speed = 0.f;
    manager->Play("Still", 1.f);
    manager->Tick(.5f);
    CHECK(skeleton->jointSkews.size() == 2 && std::abs(skeleton->jointSkews[1][0][1] - full[0][1] * .5f) < 1e-4f && std::abs(full[0][1]) > .01f);
    manager->Tick(1.f);
    manager->Tick(.1f);
    CHECK(skeleton->jointSkews.empty());
}

void MissingBonesAreReported(const std::string& file)
{
    Character character(file);
    character.bones[1]->name = "hand";
    character.rig->MarkConfigurationDirty();
    const auto problems = character.rig->Problems();
    CHECK(std::any_of(problems.begin(), problems.end(), [](const auto& problem) { return problem.find("hand.L") != std::string::npos; }));
    character.rig->rigFile = "nowhere.controlrig";
    character.rig->MarkConfigurationDirty();
    const auto gone = character.rig->Problems();
    CHECK(std::any_of(gone.begin(), gone.end(), [](const auto& problem) { return problem.find("nowhere") != std::string::npos; }));
    character.scene.ApplyPoseConstraints(); // and nothing breaks
}
}

int main()
{
    SolverMatchesBlender();
    FeaturesMatchBlender();
    BendingBonesMoveTheirJoints();
    const auto file = std::filesystem::temp_directory_path() / "BoneRigTests.controlrig";
    { std::ofstream(file, std::ios::binary) << SmallRig; }
    RunsOnACharacter(file.generic_string());
    Bakes(file.generic_string());
    MissingBonesAreReported(file.generic_string());
    ClipsSayWhatTheyMove();
    SkinIsSkewedToo(file.generic_string());
    std::filesystem::remove(file);
    std::printf(failures ? "%d failed\n" : "All bone rig tests passed\n", failures);
    return failures ? 1 : 0;
}
