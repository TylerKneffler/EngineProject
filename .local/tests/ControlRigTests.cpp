// ControlRig: parameters, drivers on morphs and bones, clip tracks, saving, and the face and body builders.
#include "Core/Components/Animation/AnimationManager.h"
#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/ControlRigBake.h"
#include "Core/Components/Animation/ControlRigBuilder.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Animation/RigConstraints.h"
#include "Core/Components/Materials/MaterialPropertyMorph.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Scene/Object.h"
#include "Core/Serialization/SceneSerializer.h"
#include "Core/Scene/Scene.h"
#include "Core/Model/Animation/AnimationCurve.h"
#include "Editor/Core/Animation/AnimationClipEditing.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <glm/gtc/quaternion.hpp>

using namespace Engine::Components;
using Engine::Core::Object;
using Engine::Model::AnimationClip;
using Engine::Serialization::JsonWrite;
namespace Editing = Engine::Editor::AnimationClipEditing;

namespace
{
int failures = 0;
void Check(bool condition, int line)
{
    if (!condition) { std::fprintf(stderr, "FAILED line %d\n", line); ++failures; }
}
#define CHECK(condition) Check((condition), __LINE__)
bool Near(float a, float b, float tolerance = 1e-3f) { return std::abs(a - b) <= tolerance; }
bool Near(const glm::vec3& a, const glm::vec3& b, float tolerance = 1e-3f) { return glm::distance(a, b) <= tolerance; }

struct Character
{
    Engine::Scene::Scene scene;
    Object* root = nullptr;
    Model* model = nullptr;
    Mesh* mesh = nullptr;
    ControlRig* rig = nullptr;
    unsigned nodes = 0;

    explicit Character(const std::vector<const char*>& morphs = { "Open", "Wide", "Both" })
    {
        root = scene.AddObject("Character");
        model = root->AddComponent<Model>();
        auto* body = scene.AddObject("Body Mesh");
        scene.SetParentLocal(body, root);
        mesh = body->AddComponent<Mesh>();
        std::vector<Mesh::MorphTarget> targets;
        for (const char* name : morphs) { targets.emplace_back(); targets.back().name = name; }
        mesh->SetMorphData(0, targets, std::vector<float>(targets.size(), 0.f));
        rig = root->AddComponent<ControlRig>();
    }
    Object* Bone(const char* name, Object* parent, glm::vec3 place)
    {
        auto* bone = scene.AddObject(name);
        scene.SetParentLocal(bone, parent ? parent : root);
        bone->transform.position = place;
        model->BindNode(nodes++, bone);
        return bone;
    }
    void Parameter(const char* name, float minimum = 0.f, float maximum = 1.f)
    {
        ControlRig::Parameter parameter;
        parameter.name = name; parameter.minimum = minimum; parameter.maximum = maximum;
        rig->parameters.push_back(parameter);
        rig->MarkConfigurationDirty();
    }
    ControlRig::Driver& Driver(const char* parameter, const char* target, ControlRig::DriverTarget kind = ControlRig::DriverTarget::Morph)
    {
        auto& driver = rig->drivers.emplace_back();
        driver.parameter = parameter; driver.target = target; driver.kind = kind;
        rig->MarkConfigurationDirty();
        return driver;
    }
    float Weight(size_t index) const { return mesh->GetMorphWeights()[index]; }
};

void Morphs()
{
    Character c;
    c.Parameter("Jaw");
    c.Parameter("Width", -1.f, 1.f);
    c.Driver("Jaw", "Open");
    c.Driver("Width", "Wide").keys = { { -1.f, 1.f }, { 0.f, 0.f } };
    c.Driver("Jaw", "Both").gate = "Width";
    c.mesh->SetMorphWeights({ .25f, 0.f, 0.f });
    CHECK(c.rig->SetValue("Jaw", .5f));
    CHECK(!c.rig->SetValue("Nothing", 1.f));
    for (int i = 0; i < 5; ++i) c.scene.ApplyPoseConstraints();
    CHECK(Near(c.Weight(0), .75f)); // on top of the mesh's own weight, once
    CHECK(Near(c.Weight(2), 0.f));
    c.rig->SetValue("Width", .5f);
    c.scene.ApplyPoseConstraints();
    CHECK(Near(c.Weight(2), .25f)); // Jaw .5 times the gate's .5
    CHECK(Near(c.Weight(1), 0.f));
    c.rig->SetValue("Width", -4.f); // clamped to the range
    c.scene.ApplyPoseConstraints();
    CHECK(Near(c.Weight(1), 1.f));
    CHECK(Near(c.Weight(2), 0.f));
    c.rig->SetValue("Jaw", 1.f);
    c.scene.ApplyPoseConstraints();
    CHECK(Near(c.Weight(0), 1.f)); // clamped
    c.rig->ClearValues();
    c.scene.ApplyPoseConstraints();
    CHECK(Near(c.Weight(0), .25f) && Near(c.Weight(1), 0.f));
    c.rig->SetValue("Jaw", .5f);
    c.scene.ApplyPoseConstraints();
    c.rig->RemoveParameter("Jaw");
    c.scene.ApplyPoseConstraints();
    CHECK(Near(c.Weight(0), .25f)); // the driver went, and its weight with it
    CHECK(c.rig->drivers.size() == 1);
}

void MaterialMorphs()
{
    Character c;
    auto* material = c.mesh->Owner->AddComponent<MaterialPropertyMorph>();
    Engine::Model::ImportedMaterialMorph blush;
    blush.name = "Blush";
    material->morphs.push_back(blush);
    c.scene.ApplyPoseConstraints();
    const auto names = c.rig->MorphNames();
    CHECK(names.size() == 4 && names.back() == "Blush");
}

void Bones()
{
    Character c;
    auto* jaw = c.Bone("Jaw", nullptr, { 0.f, 1.f, 0.f });
    jaw->transform.rotation = { 0.f, .3f, 0.f };
    c.Parameter("Open");
    auto& driver = c.Driver("Open", "Jaw", ControlRig::DriverTarget::Bone);
    driver.rotation = { 40.f, 0.f, 0.f };
    driver.position = { 0.f, 0.f, 1.f };
    driver.scale = { 2.f, 1.f, 1.f };
    c.rig->SetValue("Open", .5f);
    for (int i = 0; i < 4; ++i) c.scene.ApplyPoseConstraints();
    const glm::quat expected = glm::quat(glm::vec3(0.f, .3f, 0.f)) * glm::angleAxis(glm::radians(20.f), glm::vec3(1.f, 0.f, 0.f));
    CHECK(std::abs(glm::dot(glm::quat(jaw->transform.rotation), expected)) > .99999f);
    CHECK(Near(glm::vec3(jaw->transform.position), glm::vec3(0.f, 1.f, 0.f) + glm::quat(glm::vec3(0.f, .3f, 0.f)) * glm::vec3(0.f, 0.f, .5f)));
    CHECK(Near(jaw->transform.scale.x, 1.5f));
    // Somebody moves the posed bone in the editor: it stays there, with the offset still in it.
    c.rig->keepEdits = true;
    jaw->transform.position.y = 2.;
    c.scene.ApplyPoseConstraints();
    c.scene.ApplyPoseConstraints();
    CHECK(Near(static_cast<float>(jaw->transform.position.y), 2.f));
    c.rig->RemoveOffsets();
    CHECK(Near(glm::vec3(jaw->transform.position), { 0.f, 2.f, 0.f }));
    CHECK(Near(jaw->transform.rotation, { 0.f, .3f, 0.f }));
    CHECK(Near(jaw->transform.scale.x, 1.f));
    c.rig->ClearValues();
    c.scene.ApplyPoseConstraints();
    CHECK(Near(jaw->transform.rotation, { 0.f, .3f, 0.f }));
    // Capturing an offset gives that pose back.
    ControlRig::Driver captured;
    const ControlRig::BoneTransform from { { 1.f, 0.f, 0.f }, { .2f, .4f, 0.f }, { 1.f, 1.f, 1.f } }, to { { 1.f, 2.f, 0.f }, { .5f, .1f, .3f }, { 1.f, 3.f, 1.f } };
    ControlRig::SetOffset(captured, from, to);
    const glm::quat rest(from.rotation);
    CHECK(Near(from.position + rest * captured.position, to.position));
    CHECK(std::abs(glm::dot(rest * glm::quat(glm::radians(captured.rotation)), glm::quat(to.rotation))) > .99999f);
    CHECK(Near(captured.scale.y, 3.f));
}

// A constraint above a driven bone must not add the driver again on every pass.
void BelowConstraints()
{
    Character c;
    auto* both = c.Bone("Both Eyes", nullptr, { 0.f, 1.f, 0.f });
    auto* eye = c.Bone("Left Eye", nullptr, { .1f, 1.f, 0.f });
    auto* constraints = c.root->AddComponent<RigConstraints>();
    constraints->appendRules.emplace_back();
    auto& rule = constraints->appendRules.back();
    rule.nodeIndex = 1; rule.sourceNodeIndex = 0; rule.influence = 1.f; rule.rotation = true;
    c.Parameter("Look", -1.f, 1.f);
    c.Driver("Look", "Both Eyes", ControlRig::DriverTarget::Bone).rotation = { 0.f, 20.f, 0.f };
    c.Driver("Look", "Left Eye", ControlRig::DriverTarget::Bone).rotation = { 0.f, 5.f, 0.f };
    for (auto& driver : c.rig->drivers) driver.keys = { { -1.f, -1.f }, { 1.f, 1.f } };
    c.scene.ApplyPoseConstraints();
    for (const float look : { 1.f, 1.f, 1.f, -.5f, -.5f })
    {
        c.rig->SetValue("Look", look);
        c.scene.ApplyPoseConstraints();
        CHECK(Near(glm::degrees(both->transform.rotation.y), 20.f * look, .05f));
        CHECK(Near(glm::degrees(eye->transform.rotation.y), 25.f * look, .05f));
    }
    c.rig->ClearValues();
    c.scene.ApplyPoseConstraints();
    CHECK(Near(eye->transform.rotation, glm::vec3(0.f)) && Near(both->transform.rotation, glm::vec3(0.f)));
}

void Values()
{
    ControlRig::Parameter both, one;
    both.minimum = -2.f; both.maximum = 1.f;
    CHECK(Near(ControlRig::ToHandle(both, 0.f), 0.f) && Near(ControlRig::ToHandle(both, -1.f), -.5f) && Near(ControlRig::ToHandle(both, 1.f), 1.f));
    CHECK(Near(ControlRig::FromHandle(both, -.5f), -1.f) && Near(ControlRig::FromHandle(both, 5.f), 1.f));
    CHECK(Near(ControlRig::ToHandle(one, 0.f), -1.f) && Near(ControlRig::FromHandle(one, 0.f), .5f));
    ControlRig::Driver driver;
    driver.keys = { { 0.f, 0.f }, { .5f, 1.f }, { 1.f, .2f } };
    CHECK(Near(ControlRig::Evaluate(driver, .25f), .5f) && Near(ControlRig::Evaluate(driver, .75f), .6f) && Near(ControlRig::Evaluate(driver, 9.f), .2f));
}

void Places()
{
    Character c;
    c.root->transform.position = { 5., 0., 0. };
    c.root->transform.scale = glm::vec3(2.f);
    auto* head = c.Bone("Head", nullptr, { 0.f, 1.5f, 0.f });
    ControlRig::Panel panel;
    panel.name = "Face"; panel.floating = true; panel.size = .5f; panel.anchor.offset = { 1.f, 0.f, 0.f };
    c.rig->Attach(panel.anchor, "Head");
    c.rig->panels.push_back(panel);
    c.Parameter("X", -1.f, 1.f);
    ControlRig::Control control;
    control.name = "Pad"; control.panel = "Face"; control.xParameter = "X"; control.anchor.offset = { 0.f, .5f, 0.f }; control.travel = { .4f, .4f, 0.f };
    c.rig->controls.push_back(control);
    CHECK(Near(glm::vec3(c.rig->ControlMatrix(control)[3]), { 7.f, 3.5f, 0.f }));
    c.rig->SetValue("X", .5f);
    CHECK(Near(c.rig->HandlePlace(control).x, .2f));
    head->transform.rotation.y = glm::radians(90.f);
    CHECK(Near(glm::vec3(c.rig->ControlMatrix(control)[3]), { 7.f, 3.5f, 0.f })); // a side board stays
    c.rig->panels[0].anchor.followRotation = true;
    CHECK(Near(glm::vec3(c.rig->ControlMatrix(control)[3]), { 5.f, 3.5f, -2.f }));
    c.rig->panels[0].visible = false;
    CHECK(!c.rig->IsShown(control));
    for (size_t i = 0; i < static_cast<size_t>(ControlShape::Count); ++i)
    {
        const auto shape = static_cast<ControlShape>(i);
        CHECK(!ControlShapeStrokes(shape).empty() && ControlShapeFromName(ControlShapeName(shape)) == shape);
    }
}

void Saving()
{
    Character c;
    c.Bone("Head", nullptr, { 0.f, 1.f, 0.f });
    c.Parameter("1", -2.f, 3.f);
    c.rig->parameters[0].kind = ControlRig::ParameterKind::Choice;
    c.rig->parameters[0].choices = { "Open", "Shut" };
    auto& driver = c.Driver("1", "Head", ControlRig::DriverTarget::Bone);
    driver.keys = { { -2.f, 0.f }, { 0.f, .5f }, { 3.f, 1.f } };
    driver.rotation = { 1.f, 2.f, 3.f };
    ControlRig::Panel panel; panel.name = "Board"; panel.floating = true; panel.visible = false; panel.anchor.followRotation = true;
    c.rig->Attach(panel.anchor, "Head");
    c.rig->panels.push_back(panel);
    ControlRig::Control control; control.name = "Pad"; control.panel = "Board"; control.shape = ControlShape::Custom; control.points = { { -1.f, 0.f, 0.f }, { 1.f, .5f, 0.f } }; control.yParameter = "1"; control.invertY = true;
    c.rig->controls.push_back(control);
    c.rig->SetValue("1", 2.f);
    const auto saved = c.rig->Serialize();
    ControlRig loaded;
    loaded.Deserialize(saved);
    CHECK(JsonWrite(loaded.Serialize()) == JsonWrite(saved));
    CHECK(loaded.parameters.size() == 1 && loaded.parameters[0].choices.size() == 2 && loaded.controls.size() == 1 && loaded.controls[0].points.size() == 2);
    CHECK(!loaded.IsSet("1")); // what play sets is not saved
    // Scene XML turns the text "1" into a number.
    Engine::Scene::Scene again;
    CHECK(Engine::Serialization::SceneSerializer::LoadFromString(again, Engine::Serialization::SceneSerializer::SaveToString(c.scene)));
    auto* object = again.FindObjectByName("Character");
    auto* second = object ? object->GetComponent<ControlRig>() : nullptr;
    CHECK(second && JsonWrite(second->Serialize()) == JsonWrite(saved));
    CHECK(c.rig->RenameParameter("1", "Mood") && c.rig->drivers[0].parameter == "Mood" && c.rig->controls[0].yParameter == "Mood");
    CHECK(c.rig->Problems().empty());
    c.rig->drivers[0].target = "Tail";
    c.rig->controls[0].panel = "Gone";
    CHECK(c.rig->Problems().size() == 2);
}

void Clips()
{
    AnimationClip clip;
    clip.clipName = "Talk"; clip.duration = 2.f;
    CHECK(Editing::UpsertParameterKey(clip, "Jaw", 0.f, 0.f) && Editing::UpsertParameterKey(clip, "Jaw", 1.f, 1.f) && Editing::UpsertParameterKey(clip, "Mouth", 1.f, 2.f));
    CHECK(Editing::UpsertParameterKey(clip, "Jaw", 1.f, .8f) && clip.rigParameters[0].times.size() == 2);
    const unsigned jaw = Editing::ParameterNode(0), mouth = Editing::ParameterNode(1);
    CHECK(Editing::KeyTimes(clip, jaw).size() == 2 && Editing::IsKeyed(clip, mouth, 1.f) && !Editing::IsKeyed(clip, 0, 1.f));
    CHECK(!Editing::MoveKeys(clip, { { jaw, 0.f } }, 1.f)); // onto another key
    CHECK(Editing::MoveKeys(clip, { { jaw, 1.f }, { mouth, 1.f } }, .5f) && Near(clip.rigParameters[1].times[0], 1.5f));
    AnimationClip loaded;
    loaded.Deserialize(clip.Serialize());
    CHECK(loaded.rigParameters.size() == 2 && Near(loaded.rigParameters[0].weights[1], .8f));
    CHECK(Editing::DeleteBoneKey(clip, jaw, 0.f) && Editing::DeleteBoneKey(clip, jaw, 1.5f) && clip.rigParameters[0].times.empty());
    CHECK(Editing::KeyTimes(clip, mouth).size() == 1); // the other track keeps its number

    Character c;
    c.Bone("Head", nullptr, { 0.f, 1.f, 0.f });
    c.Parameter("Jaw");
    c.Parameter("Mouth");
    c.rig->parameters[1].kind = ControlRig::ParameterKind::Toggle;
    c.Driver("Jaw", "Open");
    auto* manager = c.root->AddComponent<AnimationManager>();
    AnimationClip talk = loaded, wide;
    talk.rigParameters[1] = { "Mouth", { .5f, 1.f }, { 0.f, 1.f } };
    wide.clipName = "Wide"; wide.duration = 2.f;
    wide.rigParameters = { { "Jaw", { 0.f }, { 0.f } } };
    manager->InstallEmbeddedClips({ talk, wide });
    manager->clip = "Talk";
    manager->looping = false;
    manager->playing = false;
    const auto at = [&](float time) { manager->time = time; for (int i = 0; i < 3; ++i) { manager->Tick(0.f); c.scene.ApplyPoseConstraints(); } };
    at(.75f);
    CHECK(Near(c.rig->GetValue("Jaw"), .4f) && Near(c.Weight(0), .4f));
    CHECK(Near(c.rig->GetValue("Mouth"), 0.f)); // a toggle switches at its key
    at(1.f);
    CHECK(Near(c.rig->GetValue("Mouth"), 1.f));
    at(1.5f);
    CHECK(Near(c.Weight(0), .8f));
    AnimationManager::Layer layer;
    layer.clip = "Wide"; layer.weight = .5f;
    manager->layers.push_back(layer);
    at(1.5f);
    CHECK(Near(c.Weight(0), .4f));
    c.rig->SetValue("Jaw", 1.f); // game code beats the clip
    at(1.5f);
    CHECK(Near(c.Weight(0), 1.f));
    c.rig->ClearValue("Jaw");
    manager->Start(); // the rest pose must not take the driven weight in
    manager->layers.clear();
    at(0.f);
    CHECK(Near(c.Weight(0), 0.f));
}

void Eases()
{
    namespace Curve = Engine::Model::AnimationCurve;
    using Engine::Model::KeyEase;
    AnimationClip clip;
    for (const auto& [time, value] : { std::pair{ 0.f, 0.f }, { 1.f, 1.f }, { 2.f, 1.f }, { 3.f, 0.f } }) Editing::UpsertParameterKey(clip, "Jaw", time, value);
    // Edits may replace the lists.
    const auto track = [&]() -> auto& { return clip.rigParameters[0]; };
    CHECK(track().eases.empty() && Near(Curve::Sample(track(), .25f), .25f));
    for (size_t i = 0; i < 4; ++i) Curve::SetEase(track(), i, { KeyEase::Smooth });
    for (float time = 0.f; time <= 3.f; time += .01f) { const float value = Curve::Sample(track(), time); CHECK(value >= -1e-5f && value <= 1.f + 1e-5f); }
    CHECK(Near(Curve::Sample(track(), 1.5f), 1.f) && Near(Curve::Sample(track(), .5f), .5f) && Curve::Sample(track(), .1f) < .05f);
    Curve::SetEase(track(), 0, { KeyEase::Hold });
    CHECK(Near(Curve::Sample(track(), .99f), 0.f) && Near(Curve::Sample(track(), 1.f), 1.f));
    Curve::SetEase(track(), 0, { KeyEase::Free, 0.f, 4.f });
    CHECK(Curve::Sample(track(), .25f) > .45f);
    // The eases go with their keys: moved, added, deleted, saved.
    const unsigned jaw = Editing::ParameterNode(0);
    CHECK(Editing::MoveKeys(clip, { { jaw, 0.f } }, 1.5f) && track().eases[1].ease == KeyEase::Free && Near(track().times[1], 1.5f));
    Editing::UpsertParameterKey(clip, "Jaw", 1.75f, .5f);
    CHECK(track().eases.size() == 5 && track().eases[2].ease == KeyEase::Smooth);
    AnimationClip loaded;
    loaded.Deserialize(clip.Serialize());
    CHECK(loaded.rigParameters[0].eases.size() == 5 && Near(loaded.rigParameters[0].eases[1].out, 4.f) && loaded.rigParameters[0].eases[1].ease == KeyEase::Free);
    Editing::DeleteBoneKey(clip, jaw, 1.5f);
    CHECK(track().eases.size() == 4 && track().eases[1].ease == KeyEase::Smooth);
    const auto copied = Editing::CopyParameterKey(clip, jaw, 2.f, .5f);
    CHECK(copied && copied->name == "Jaw" && Near(copied->value, 1.f) && copied->ease.ease == KeyEase::Smooth && !Editing::CopyParameterKey(clip, jaw, 9.f, 0.f));
    for (size_t i = 0; i < 4; ++i) Curve::SetEase(track(), i, {});
    CHECK(track().eases.empty());

    // Bones: an eased channel is a spline that plays through the same keys.
    using Channel = Engine::Model::AnimationChannel;
    AnimationClip turns;
    const auto key = [&](float time, float degrees)
    {
        glm::quat turn = glm::angleAxis(glm::radians(degrees), glm::vec3(0.f, 1.f, 0.f));
        if (time == 1.f) turn = -turn; // the same turn, written the other way
        const float values[]{ turn.x, turn.y, turn.z, turn.w };
        Editing::UpsertChannel(turns, 0, Channel::Path::Rotation, time, values, 4);
    };
    key(0.f, 0.f); key(1.f, 80.f); key(2.f, 100.f);
    const auto channel = [&]() -> auto& { return turns.channels[0]; };
    const auto yaw = [&](float time)
    {
        std::vector<float> value;
        Curve::Sample(channel(), time, value);
        return glm::degrees(2.f * std::atan2(std::abs(value[1]), std::abs(value[3])));
    };
    CHECK(Near(yaw(.5f), 40.f, .01f));
    CHECK(Curve::SetEase(channel(), 1, KeyEase::Linear) && channel().interpolation == Channel::Interpolation::Linear); // nothing to curve
    CHECK(Curve::SetEase(channel(), 0, KeyEase::Flat) && channel().interpolation == Channel::Interpolation::CubicSpline);
    CHECK(Near(yaw(0.f), 0.f, .01f) && Near(yaw(1.f), 80.f, .01f) && yaw(.1f) < 4.f && Near(yaw(1.5f), 90.f, .01f));
    key(1.5f, 85.f);
    CHECK(channel().eases.size() == 4 && channel().values.size() == 4 * 12 && Near(yaw(1.5f), 85.f, .01f) && Near(yaw(1.f), 80.f, .01f));
    turns.channels[0].targetPath = "Bone";
    loaded.Deserialize(turns.Serialize());
    CHECK(loaded.channels.size() == 1 && loaded.channels[0].eases == channel().eases);
    CHECK(Editing::MoveKeys(turns, { { 0, 0.f } }, .5f) && channel().eases[0] == KeyEase::Flat && yaw(.55f) < 4.f);
    CHECK(Curve::SetEase(channel(), 0, KeyEase::Hold) && Near(yaw(.9f), 0.f, .01f) && Near(yaw(1.f), 80.f, .01f));
    AnimationClip pasted;
    CHECK(Editing::PasteKeyBlocks(pasted, Editing::CopyKeyBlocks(turns, 0, .5f, 0.f), 0.f) && Curve::EaseOf(pasted.channels[0], 0) == KeyEase::Hold);
    CHECK(Curve::SetEase(channel(), 0, KeyEase::Linear) && channel().interpolation == Channel::Interpolation::Linear && channel().values.size() == 16 && Near(yaw(.75f), 40.f, .01f));
    CHECK(Curve::EaseFromName("smooth") == KeyEase::Smooth && !Curve::EaseFromName("bouncy"));
}

void Expressions()
{
    Character c;
    c.Parameter("Smile L"); c.Parameter("Smile R"); c.Parameter("Look", -1.f, 1.f);
    c.rig->parameters[0].mirror = "Smile R"; c.rig->parameters[1].mirror = "Smile L"; c.rig->parameters[2].mirrorFlips = true;
    c.rig->parameters[1].value = .2f;
    c.Driver("Smile L", "Open");
    CHECK(!c.rig->SaveExpression("Nothing"));
    c.rig->SetValue("Smile L", .8f); c.rig->SetValue("Look", -.5f);
    CHECK(c.rig->SaveExpression("Smirk") && c.rig->expressions[0].values.size() == 2);
    c.rig->ClearValues();
    c.rig->SetValue("Smile R", 1.f); c.rig->SetValue("Smile L", .6f);
    CHECK(c.rig->SaveExpression("Grin"));
    c.rig->ClearValues();
    CHECK(c.rig->SetExpression("Smirk", .5f) && Near(c.rig->GetValue("Smile L"), .4f) && Near(c.rig->GetValue("Look"), -.25f) && !c.rig->IsSet("Smile R"));
    c.scene.ApplyPoseConstraints();
    CHECK(Near(c.Weight(0), .4f));
    CHECK(c.rig->SetExpression("Grin", .5f) && Near(c.rig->GetValue("Smile L"), .7f) && Near(c.rig->GetValue("Smile R"), .6f)); // from its rest of .2
    CHECK(c.rig->SetExpression("Grin", 1.f) && Near(c.rig->GetValue("Smile L"), 1.f)); // held to the range
    CHECK(c.rig->SetExpression("Grin", 0.f) && Near(c.rig->GetValue("Smile L"), .4f) && !c.rig->IsSet("Smile R"));
    CHECK(c.rig->SetExpression("Smirk", 0.f) && c.rig->SetValues().empty() && !c.rig->SetExpression("Frown", 1.f));
    CHECK(c.rig->Mirrored("Smile L", .3f) == std::make_pair(std::string("Smile R"), .3f) && c.rig->Mirrored("Look", .3f) == std::make_pair(std::string("Look"), -.3f));
    const auto saved = c.rig->Serialize();
    ControlRig loaded;
    loaded.Deserialize(saved);
    CHECK(JsonWrite(loaded.Serialize()) == JsonWrite(saved) && loaded.expressions.size() == 2 && loaded.parameters[2].mirrorFlips);
    CHECK(c.rig->RenameParameter("Look", "Gaze") && c.rig->expressions[0].values[1].first == "Gaze" && c.rig->Problems().empty());
    c.rig->RemoveParameter("Gaze");
    CHECK(c.rig->expressions[0].values.size() == 1);
}

// Drivers that watch a bone: after the constraints, and never on top of themselves.
void Correctives()
{
    Character c;
    auto* source = c.Bone("Source", nullptr, { 1.f, 0.f, 0.f });
    auto* elbow = c.Bone("Elbow", nullptr, { 0.f, 1.f, 0.f });
    auto* helper = c.Bone("Helper", elbow, { 0.f, .5f, 0.f });
    elbow->transform.rotation = { glm::radians(10.f), 0.f, 0.f };
    auto& shape = c.Driver("", "Open");
    c.rig->Watch(shape, "Elbow"); // its pose now is the angle of 0
    shape.sourceAxis = ControlRig::AngleAxis::X;
    shape.keys = { { 0.f, 0.f }, { 90.f, 1.f } };
    auto& bulge = c.Driver("", "Helper", ControlRig::DriverTarget::Bone);
    c.rig->Watch(bulge, "Elbow");
    bulge.keys = { { 0.f, 0.f }, { 90.f, 1.f } };
    bulge.position = { 0.f, 0.f, 2.f };
    c.rig->MarkConfigurationDirty();
    CHECK(c.rig->Problems().empty());
    for (int i = 0; i < 3; ++i) c.scene.ApplyPoseConstraints();
    CHECK(Near(c.Weight(0), 0.f) && Near(static_cast<float>(helper->transform.position.z), 0.f));
    elbow->transform.rotation = { glm::radians(55.f), 0.f, 0.f };
    for (int i = 0; i < 4; ++i) c.scene.ApplyPoseConstraints();
    CHECK(Near(c.Weight(0), .5f) && Near(static_cast<float>(helper->transform.position.z), 1.f));
    c.rig->RefreshPoseOutputs(); // as after physics
    CHECK(Near(static_cast<float>(helper->transform.position.z), 1.f));
    // A constraint bends the elbow: the shape follows what comes out, in the same pass.
    auto* constraints = c.root->AddComponent<RigConstraints>();
    constraints->appendRules.emplace_back();
    auto& rule = constraints->appendRules.back();
    rule.nodeIndex = 1; rule.sourceNodeIndex = 0; rule.influence = 1.f; rule.rotation = true;
    for (int i = 0; i < 2; ++i) c.scene.ApplyPoseConstraints();
    source->transform.rotation = { glm::radians(18.f), 0.f, 0.f };
    for (int i = 0; i < 3; ++i)
    {
        c.scene.ApplyPoseConstraints();
        CHECK(Near(c.Weight(0), .7f, .002f) && Near(static_cast<float>(helper->transform.position.z), 1.4f, .004f));
    }
    // The angle about one axis does not see a turn about another.
    const glm::quat rest(1.f, 0.f, 0.f, 0.f), turned = glm::angleAxis(glm::radians(-70.f), glm::vec3(0.f, 1.f, 0.f));
    CHECK(Near(ControlRig::Angle(turned, rest, ControlRig::AngleAxis::Y), -70.f, .01f) && Near(ControlRig::Angle(turned, rest, ControlRig::AngleAxis::X), 0.f, .01f) &&
        Near(ControlRig::Angle(-turned, rest, ControlRig::AngleAxis::Bend), 70.f, .01f));
    const auto saved = c.rig->Serialize();
    ControlRig loaded;
    loaded.Deserialize(saved);
    CHECK(JsonWrite(loaded.Serialize()) == JsonWrite(saved) && loaded.drivers[0].source == ControlRig::DriverSource::BoneAngle && loaded.drivers[0].sourceAxis == ControlRig::AngleAxis::X);
    c.rig->influence = 0.f;
    for (int i = 0; i < 2; ++i) c.scene.ApplyPoseConstraints();
    CHECK(Near(c.Weight(0), 0.f) && Near(static_cast<float>(helper->transform.position.z), 0.f));
    c.rig->drivers[1].target = "Elbow";
    CHECK(c.rig->Problems().size() == 1); // it would move what it watches
}

void Baking()
{
    Character c;
    auto* jaw = c.Bone("Jaw", nullptr, { 0.f, 1.f, 0.f });
    auto* foot = c.Bone("Foot IK", nullptr, { 0.f, 0.f, 0.f });
    (void)foot;
    auto* material = c.mesh->Owner->AddComponent<MaterialPropertyMorph>();
    Engine::Model::ImportedMaterialMorph blush;
    blush.name = "Blush";
    material->morphs.push_back(blush);
    c.root->AddComponent<RigConstraints>();
    c.Parameter("Open"); c.Parameter("Width", -1.f, 1.f); c.Parameter("Warm"); c.Parameter("Pin"); c.Parameter("Idle");
    c.rig->parameters[1].value = .25f; // adds something at rest already
    c.rig->parameters[3].kind = ControlRig::ParameterKind::Toggle;
    c.Driver("Open", "Open");
    c.Driver("Width", "Wide").keys = { { -1.f, 0.f }, { 1.f, 1.f } };
    c.Driver("Warm", "Blush");
    c.Driver("Idle", "Both");
    c.Driver("Pin", "Foot IK", ControlRig::DriverTarget::IkSwitch);
    c.Driver("Open", "Jaw", ControlRig::DriverTarget::Bone).rotation = { 40.f, 0.f, 0.f };
    {
        auto& slide = c.Driver("Width", "Jaw", ControlRig::DriverTarget::Bone);
        slide.position = { .2f, 0.f, 0.f }; slide.rotation = { 0.f, 0.f, 15.f }; slide.scale = { 1.f, 1.5f, 1.f };
        slide.keys = { { -1.f, -1.f }, { 1.f, 1.f } };
    }
    AnimationClip clip;
    clip.clipName = "Talk"; clip.duration = 2.f;
    Editing::UpsertParameterKey(clip, "Open", 0.f, 0.f, { { Engine::Model::KeyEase::Smooth } }); Editing::UpsertParameterKey(clip, "Open", .7f, 1.f); Editing::UpsertParameterKey(clip, "Open", 2.f, .3f);
    Editing::UpsertParameterKey(clip, "Width", 0.f, -1.f); Editing::UpsertParameterKey(clip, "Width", 1.f, .8f);
    Editing::UpsertParameterKey(clip, "Warm", .5f, 0.f); Editing::UpsertParameterKey(clip, "Warm", 1.5f, 1.f);
    Editing::UpsertParameterKey(clip, "Pin", 0.f, 0.f); Editing::UpsertParameterKey(clip, "Pin", 1.234f, 1.f);
    Editing::UpsertParameterKey(clip, "Stranger", 0.f, 1.f);
    for (const auto& [time, turn] : { std::pair{ 0.f, 0.f }, { 2.f, 1.f } })
    {
        const glm::quat rotation = glm::angleAxis(turn, glm::vec3(0.f, 1.f, 0.f));
        const float values[]{ rotation.x, rotation.y, rotation.z, rotation.w };
        Editing::UpsertChannel(clip, 0, Engine::Model::AnimationChannel::Path::Rotation, time, values, 4);
    }
    AnimationClip baked = clip;
    baked.clipName = "Baked";
    const auto result = ControlRigBake::Bake(*c.rig, baked, 60.f);
    if (!result.done) std::fprintf(stderr, "%s\n", result.message.c_str());
    CHECK(result.done && result.parameters == 4 && result.bones == 1 && result.morphs == 3 && result.switches == 1);
    CHECK(baked.rigParameters.size() == 1 && baked.rigParameters[0].name == "Stranger");
    CHECK(baked.ikSwitches.size() == 2 && !baked.ikSwitches[0].enabled && baked.ikSwitches[1].enabled && Near(baked.ikSwitches[1].time, 1.234f));
    size_t keys = 0;
    for (const auto& channel : baked.channels) keys += channel.times.size();
    CHECK(keys < 4 * 121);
    // Both play the same, with the rig still on the model.
    auto* manager = c.root->AddComponent<AnimationManager>();
    manager->InstallEmbeddedClips({ clip, baked });
    manager->looping = false; manager->playing = false;
    struct Pose { glm::vec3 position, scale; glm::quat rotation; std::vector<float> weights; };
    const auto pose = [&](const char* name, float time)
    {
        manager->clip = name; manager->time = time;
        for (int i = 0; i < 2; ++i) { manager->Tick(0.f); c.scene.ApplyPoseConstraints(); }
        return Pose{ glm::vec3(jaw->transform.position), jaw->transform.scale, glm::quat(jaw->transform.rotation), c.mesh->GetMorphWeights() };
    };
    for (const float time : { 0.f, .11f, .35f, .7f, .93f, 1.3f, 1.77f, 2.f })
    {
        const Pose live = pose("Talk", time), plain = pose("Baked", time);
        const bool same = Near(live.position, plain.position, .002f) && Near(live.scale, plain.scale, .002f) &&
            std::abs(glm::dot(live.rotation, plain.rotation)) > .999995f && Near(live.weights[0], plain.weights[0], .003f) && Near(live.weights[1], plain.weights[1], .003f);
        if (!same) std::fprintf(stderr, "at %.2f: %.4f %.4f, %.4f %.4f, %.6f\n", time, live.weights[0], plain.weights[0], live.weights[1], plain.weights[1], std::abs(glm::dot(live.rotation, plain.rotation)));
        CHECK(same);
    }
    CHECK(!ControlRigBake::Bake(*c.rig, baked, 30.f).done); // nothing left
}

void Hands()
{
    // A T pose in both kinds of model: the left hand on +X or on -X, fingers with
    // the thumb ahead. A fist brings the fingertips below the hand, to the palm.
    for (const float side : { 1.f, -1.f })
    {
        Character c;
        auto* leftHand = c.Bone("Left Hand", nullptr, { .6f * side, 1.4f, 0.f });
        auto* rightHand = c.Bone("Right Hand", nullptr, { -.6f * side, 1.4f, 0.f });
        const float ahead = -1.f;
        struct Tip { Object* bones[3]; };
        Tip tips[2][5];
        const char* names[]{ "Thumb", "Index Finger", "Middle Finger", "Ring Finger", "Pinky" };
        for (int hand = 0; hand < 2; ++hand)
            for (int finger = 0; finger < 5; ++finger)
            {
                const float out = hand ? -side : side;
                Object* parent = hand ? rightHand : leftHand;
                glm::vec3 place = finger ? glm::vec3(.09f * out, 0.f, ahead * (.03f - .02f * static_cast<float>(finger - 1))) : glm::vec3(.03f * out, 0.f, ahead * .04f);
                for (int joint = 0; joint < 3; ++joint)
                {
                    const std::string name = std::string(hand ? "Right " : "Left ") + names[finger] + " " + std::to_string(joint + 1);
                    parent = tips[hand][finger].bones[joint] = c.Bone(name.c_str(), parent, place);
                    place = finger ? glm::vec3(.03f * out, 0.f, 0.f) : glm::vec3(.02f * out, 0.f, ahead * .02f);
                }
            }
        // Toes say where the front is.
        auto* foot = c.Bone("Left Foot", nullptr, { .1f * side, .1f, 0.f });
        auto* toe = c.Bone("Left Toe", foot, { 0.f, -.05f, ahead * .1f });
        Engine::Model::HumanoidRig::Mapping mapping;
        const auto& nodes = c.model->ResolveNodes();
        const auto index = [&](const Object* bone) { return static_cast<int>(std::find(nodes.begin(), nodes.end(), bone) - nodes.begin()); };
        mapping.bones[Engine::Model::HumanoidRig::LeftHand] = index(leftHand);
        mapping.bones[Engine::Model::HumanoidRig::RightHand] = index(rightHand);
        mapping.leftPositive = side > 0.f;
        mapping.bones[Engine::Model::HumanoidRig::LeftFoot] = index(foot);
        mapping.bones[Engine::Model::HumanoidRig::LeftToe] = index(toe);
        const auto built = ControlRigBuilder::BuildHands(*c.rig, &mapping);
        if (!built.found) std::fprintf(stderr, "%s\n", built.message.c_str());
        CHECK(built.found && c.rig->Problems().empty() && c.rig->FindParameter("Index L") && c.rig->FindParameter("Index L")->mirror == "Index R" && c.rig->FindPanel("Right Hand"));
        const auto at = [](const Object* bone) { return glm::vec3(bone->transform.GetWorldMatrix()[3]); };
        for (const char* suffix : { " L", " R" }) c.rig->SetValue(std::string("Curl") + suffix, 1.f);
        c.scene.ApplyPoseConstraints();
        for (int hand = 0; hand < 2; ++hand)
        {
            const float out = hand ? -side : side;
            for (int finger = 1; finger < 5; ++finger)
            {
                const auto& bones = tips[hand][finger].bones;
                CHECK(at(bones[1]).y < at(bones[0]).y - .025f); // the first joint bends down
                CHECK((at(bones[2]).x - at(bones[1]).x) * out < 0.f); // and the second goes back
                CHECK(Near(at(bones[2]).z, at(bones[0]).z, .002f)); // without going sideways
            }
            CHECK((at(tips[hand][0].bones[2]).z - at(tips[hand][0].bones[0]).z) * ahead < .04f); // the thumb came in
        }
        c.rig->ClearValues();
        c.rig->SetValue("Spread L", 1.f); c.rig->SetValue("Spread R", 1.f);
        c.scene.ApplyPoseConstraints();
        for (int hand = 0; hand < 2; ++hand)
        {
            const auto sideways = [&](int finger) { return (at(tips[hand][finger].bones[2]).z - at(tips[hand][finger].bones[0]).z) * ahead; };
            CHECK(sideways(1) > .008f && Near(sideways(2), 0.f) && sideways(3) < -.008f && sideways(4) < sideways(3));
        }
        CHECK(ControlRigBuilder::BuildHands(*c.rig, &mapping).added == 0);
    }
}

void Splitting()
{
    using ControlRigBuilder::Side;
    using ControlRigBuilder::Split;
    const auto is = [](const char* name, const char* base, Side side)
    {
        const auto split = Split(name);
        if (split.base != base || split.side != side) std::fprintf(stderr, "'%s' gave '%s' %d\n", name, split.base.c_str(), static_cast<int>(split.side));
        return split.base == base && split.side == side;
    };
    CHECK(is("eyeBlinkLeft", "eyeblink", Side::Left));
    CHECK(is("eyeBlink_R", "eyeblink", Side::Right));
    CHECK(is("blendShape1.mouthSmile_L", "mouthsmile", Side::Left));
    CHECK(is("Blink.L", "blink", Side::Left));
    CHECK(is("Fcl_EYE_Close_R", "fcleyeclose", Side::Right));
    CHECK(is("vrc.v_aa", "vaa", Side::None));
    CHECK(is("viseme_PP", "visemepp", Side::None));
    CHECK(is("mixamorig:LeftEye", "eye", Side::Left));
    CHECK(is("J_Adj_L_FaceEye", "jadjfaceeye", Side::Left));
    CHECK(is(u8"ウィンク右", u8"ウィンク", Side::Right));
    CHECK(is(u8"左目", u8"目", Side::Left));
    CHECK(is("mouthLeft", "mouth", Side::Left));
}

const ControlRig::Driver* Driving(const ControlRig& rig, const char* target)
{
    for (const auto& driver : rig.drivers) if (driver.target == target) return &driver;
    return nullptr;
}

void Faces()
{
    {
        Character c({ "browOuterUpLeft", "browOuterUpRight", "browDownLeft", "browDownRight", "eyeBlinkLeft", "eyeBlinkRight", "eyeWideLeft", "eyeWideRight",
            "eyeLookUpLeft", "eyeLookUpRight", "eyeLookDownLeft", "eyeLookDownRight", "eyeLookInLeft", "eyeLookInRight", "eyeLookOutLeft", "eyeLookOutRight",
            "jawOpen", "mouthLeft", "mouthRight", "mouthSmileLeft", "mouthSmileRight", "mouthFrownLeft", "mouthFrownRight", "viseme_aa", "noseSneerLeft" });
        c.Bone("Head", nullptr, { 0.f, 1.6f, 0.f });
        const auto built = ControlRigBuilder::BuildFace(*c.rig);
        CHECK(built.found && built.added);
        CHECK(c.rig->Problems().empty());
        for (const auto& problem : c.rig->Problems()) std::fprintf(stderr, "%s\n", problem.c_str());
        CHECK(c.rig->drivers.size() == 25); // each morph once
        const auto* blink = c.rig->FindParameter("Blink L");
        CHECK(blink && Near(blink->minimum, -1.f) && blink->mirror == "Blink R");
        c.rig->SetValue("Blink L", -1.f);
        c.rig->SetValue("Look X", 1.f);
        c.scene.ApplyPoseConstraints();
        const auto weight = [&](const char* name)
        {
            const auto& targets = c.mesh->GetMorphTargets();
            for (size_t i = 0; i < targets.size(); ++i) if (targets[i].name == name) return c.Weight(i);
            return -1.f;
        };
        CHECK(Near(weight("eyeWideLeft"), 1.f) && Near(weight("eyeBlinkLeft"), 0.f) && Near(weight("eyeWideRight"), 0.f));
        CHECK(Near(weight("eyeLookOutLeft"), 1.f) && Near(weight("eyeLookInRight"), 1.f) && Near(weight("eyeLookInLeft"), 0.f));
        CHECK(c.rig->FindParameter("noseSneerLeft") && c.rig->FindParameter("noseSneerLeft")->panel == "More Morphs");
        CHECK(ControlRigBuilder::BuildFace(*c.rig).added == 0 && c.rig->drivers.size() == 25);
    }
    {
        // An MMD model, which faces -Z, with eyes turned by bones.
        Character c({ u8"まばたき", u8"ウィンク", u8"ウィンク右", u8"あ", u8"い", u8"上左", u8"上右", u8"下左", u8"下右", u8"はぅ" });
        auto* head = c.Bone("Head", nullptr, { 0.f, 1.5f, 0.f });
        auto* left = c.Bone("Left Eye", head, { -.04f, .06f, -.05f });
        c.Bone("Right Eye", head, { .04f, .06f, -.05f });
        CHECK(ControlRigBuilder::BuildFace(*c.rig).found && c.rig->Problems().empty());
        CHECK(Driving(*c.rig, u8"ウィンク") && Driving(*c.rig, u8"ウィンク")->parameter == "Blink L");
        CHECK(Driving(*c.rig, u8"ウィンク右")->parameter == "Blink R");
        CHECK(Driving(*c.rig, u8"あ")->parameter == "Mouth A");
        CHECK(Driving(*c.rig, u8"下右")->parameter == "Brow R");
        CHECK(Driving(*c.rig, u8"まばたき")->parameter == u8"まばたき");
        c.rig->SetValue("Look X", 1.f);
        c.scene.ApplyPoseConstraints();
        const glm::vec3 ahead = glm::mat3(left->transform.GetWorldMatrix()) * glm::vec3(0.f, 0.f, -1.f);
        CHECK(ahead.x < -.3f); // towards its own left
        c.rig->SetValue("Look X", 0.f);
        c.rig->SetValue("Look Y", 1.f);
        c.scene.ApplyPoseConstraints();
        CHECK((glm::mat3(left->transform.GetWorldMatrix()) * glm::vec3(0.f, 0.f, -1.f)).y > .2f);
        const auto board = c.rig->PanelMatrix(*c.rig->FindPanel("Face"));
        // On the right of whoever stands before it, and facing them.
        CHECK(board[3].x > 0.f && glm::normalize(glm::vec3(board[2])).z > .99f && glm::normalize(glm::vec3(board[0])).x > .99f);
    }
    // Both kinds of model: the left hand on the viewer's left (made for a
    // right-handed world) or right. The controls lie and move where the eyes do.
    for (const float side : { -1.f, 1.f })
    {
        Character c({ "browUpLeft", "browUpRight" });
        auto* head = c.Bone("Head", nullptr, { 0.f, 1.5f, 0.f });
        auto* left = c.Bone("Left Eye", head, { .04f * side, .06f, -.05f });
        c.Bone("Right Eye", head, { -.04f * side, .06f, -.05f });
        CHECK(ControlRigBuilder::BuildFace(*c.rig).found && c.rig->Problems().empty());
        const auto place = [&](const char* name)
        {
            for (const auto& control : c.rig->controls)
                if (control.name == name) return glm::vec3(c.rig->ControlMatrix(control) * glm::vec4(c.rig->HandlePlace(control), 0.f, 1.f));
            CHECK(!"control");
            return glm::vec3(0.f);
        };
        CHECK((place("Brow L").x - place("Brow R").x) * side > 0.f);
        const glm::vec3 look = place("Look"), gaze = place("Gaze");
        CHECK(gaze.z < -.1f); // before the face
        c.rig->SetValue("Look X", 1.f);
        c.rig->SetValue("Look Y", 1.f);
        c.scene.ApplyPoseConstraints();
        const glm::vec3 ahead = glm::mat3(left->transform.GetWorldMatrix()) * glm::vec3(0.f, 0.f, -1.f);
        CHECK(ahead.x * side > .3f && ahead.y > .2f);
        CHECK((place("Look").x - look.x) * side > 0.f && place("Look").y > look.y);
        CHECK((place("Gaze").x - gaze.x) * side > 0.f && place("Gaze").y > gaze.y);
    }
    {
        Character c({});
        CHECK(!ControlRigBuilder::BuildFace(*c.rig).found);
    }
    {
        // Rigify: controls and helpers have the names of eyes and head but move nothing, unless something hangs from them.
        Character c({ "browUp" });
        auto* spine = c.Bone("DEF-spine", nullptr, { 0.f, 1.f, 0.f });
        c.Bone("DEF-spine.001", spine, { 0.f, .5f, 0.f });
        auto* head = c.Bone("head", nullptr, { 0.f, 1.5f, 0.f });
        auto* left = c.Bone("eye.L", head, { .04f, .06f, .05f });
        auto* right = c.Bone("eye.R", head, { -.04f, .06f, .05f });
        CHECK(ControlRigBuilder::BuildFace(*c.rig).found && !c.rig->FindParameter("Look X"));
        for (auto* eye : { left, right })
        {
            auto* ball = c.scene.AddObject("Ball");
            c.scene.SetParentLocal(ball, eye);
            ball->AddComponent<Mesh>();
        }
        CHECK(ControlRigBuilder::BuildFace(*c.rig).found && c.rig->FindParameter("Look X"));
    }
}

void Bodies()
{
    Character c({});
    using namespace Engine::Model::HumanoidRig;
    Mapping mapping;
    const auto bone = [&](Role role, const char* name, Object* parent, glm::vec3 place)
    { mapping.bones[role] = static_cast<int>(c.nodes); return c.Bone(name, parent, place); };
    auto* hips = bone(Pelvis, "Hips", nullptr, { 0.f, 1.f, 0.f });
    auto* spine = bone(Spine, "Spine", hips, { 0.f, .2f, 0.f });
    bone(Head, "Head", spine, { 0.f, .4f, 0.f });
    auto* arm = bone(LeftUpperArm, "Arm", spine, { .2f, .2f, 0.f });
    auto* elbow = bone(LeftLowerArm, "Elbow", arm, { .3f, 0.f, 0.f });
    bone(LeftHand, "Hand", elbow, { .3f, 0.f, 0.f });
    auto* leg = bone(LeftThigh, "Leg", hips, { .1f, 0.f, 0.f });
    auto* knee = bone(LeftCalf, "Knee", leg, { 0.f, -.5f, 0.f });
    bone(LeftFoot, "Foot", knee, { 0.f, -.45f, 0.f });
    const auto built = ControlRigBuilder::BuildBody(*c.rig, &mapping);
    CHECK(built.found && built.added == 9 && c.rig->Problems().empty());
    for (const auto& control : c.rig->controls)
        if (control.name == "Elbow L") // the ring faces along the arm
            CHECK(std::abs(glm::normalize(glm::vec3(c.rig->ControlMatrix(control)[2])).x) > .99f);
    CHECK(ControlRigBuilder::BuildBody(*c.rig, &mapping).added == 0);
}
}

int main()
{
    Values(); Morphs(); MaterialMorphs(); Bones(); BelowConstraints(); Places(); Saving(); Clips(); Eases(); Expressions(); Correctives(); Baking(); Hands(); Splitting(); Faces(); Bodies();
    if (failures) { std::fprintf(stderr, "%d checks failed\n", failures); return 1; }
    std::puts("Control rig tests passed");
    return 0;
}
