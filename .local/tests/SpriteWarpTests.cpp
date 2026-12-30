// SpriteWarp: grids, shapes, weights, saving; and SpriteRigBuilder: a character made of drawn layers.
#include "Core/Components/Animation/AnimationManager.h"
#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/LayeredCharacter.h"
#include "Core/Components/Animation/LipSync.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Components/Animation/SpriteRigBuilder.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Components/Sprite/SpriteClip.h"
#include "Core/Components/Sprite/SpriteWarp.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace Engine::Components;
using Engine::Core::Object;

namespace
{
int failures = 0;
void Check(bool condition, int line)
{
    if (!condition) { std::fprintf(stderr, "FAILED line %d\n", line); ++failures; }
}
#define CHECK(condition) Check((condition), __LINE__)
bool Near(float a, float b, float tolerance = 1e-3f) { return std::abs(a - b) <= tolerance; }
bool Near(const glm::vec2& a, const glm::vec2& b, float tolerance = 1e-3f) { return glm::distance(a, b) <= tolerance; }

void Grids()
{
    Engine::Scene::Scene scene;
    auto* warp = scene.AddObject("Cape")->AddComponent<SpriteWarp>();
    CHECK(warp->PointCount() == 25 && !warp->Bends());
    CHECK(Near(warp->PointPlace(0), { 0.f, 0.f }) && Near(warp->PointPlace(24), { 1.f, 1.f }) && Near(warp->PointPlace(6), { .25f, .25f }));
    std::vector<glm::vec2> lean(25);
    for (size_t i = 0; i < 25; ++i) lean[i] = { warp->PointPlace(i).y * .4f, 0.f };
    auto& shape = warp->SetShape("Lean", lean);
    CHECK(!warp->Bends());
    shape.weight = .5f;
    CHECK(warp->Bends());
    const auto form = warp->FormRevision();
    CHECK(warp->Bends() && warp->FormRevision() == form);
    // Straight lines stay straight between the points, up to the edge.
    const auto offsets = warp->PointOffsets();
    for (const float y : { 0.f, .1f, .37f, .5f, .93f, 1.f }) CHECK(Near(SpriteWarp::Sample(offsets, 4, 4, { .3f, y }), { y * .2f, 0.f }));
    const auto vertices = warp->BuildVertices();
    CHECK(vertices.size() == 12u * 12u * 6u);
    float right = -9.f, left = 9.f;
    for (const auto& vertex : vertices)
    {
        right = std::max(right, vertex.pos[0]);
        left = std::min(left, vertex.pos[0]);
        CHECK(Near(vertex.pos[0], vertex.uv[0] - .5f + (1.f - vertex.uv[1]) * .2f));
    }
    CHECK(Near(right, .7f) && Near(left, -.5f));
    // More of the image to the right and below: what was there leans as before.
    auto* wider = scene.AddObject("Wider")->AddComponent<SpriteWarp>();
    wider->SetShape("Lean", lean).weight = 1.f;
    wider->SetFrame({ 0.f, -.5f }, { 2.f, 1.5f });
    for (const float y : { 0.f, .25f, .5f, 1.f }) CHECK(Near(SpriteWarp::Sample(wider->PointOffsets(), 4, 4, { .2f, (y + .5f) / 1.5f }), { y * .4f / 2.f, 0.f }, .02f));
    warp->SetGrid(7, 3);
    CHECK(warp->shapes[0].offsets.size() == 32 && Near(warp->shapes[0].offsets[31], { .4f, 0.f }) && Near(warp->shapes[0].offsets[8], { .4f / 3.f, 0.f }));
    // Clips replace the own weight, a control rig adds to either.
    warp->SetAnimatedMorphWeights({ { "Lean", .2f } });
    warp->SetDrivenMorphWeights({ { "Lean", .3f } });
    CHECK(Near(warp->WeightOf(warp->shapes[0]), .5f));
    warp->SetAnimatedMorphWeights({});
    CHECK(Near(warp->WeightOf(warp->shapes[0]), .8f));
    warp->SetEditedShape("Other");
    CHECK(warp->WeightOf(warp->shapes[0]) == 0.f);
    warp->SetEditedShape({});
    // Saving.
    Engine::Scene::Scene second;
    auto* copy = second.AddObject("Copy")->AddComponent<SpriteWarp>();
    copy->Deserialize(warp->Serialize());
    CHECK(copy->columns == 7 && copy->rows == 3 && copy->shapes.size() == 1 && copy->shapes[0].name == "Lean" && Near(copy->shapes[0].weight, .5f));
    CHECK(copy->shapes[0].offsets.size() == 32 && Near(copy->shapes[0].offsets[31], { .4f, 0.f }));
}

struct Character
{
    Engine::Scene::Scene scene;
    Object* root = scene.AddObject("Hero");
    Object* head = nullptr;
    ControlRig* rig = root->AddComponent<ControlRig>();
    Object* Group(const char* name, Object* parent, glm::vec3 place)
    {
        auto* object = scene.AddObject(name);
        scene.SetParentLocal(object, parent);
        object->transform.position = place;
        return object;
    }
    Object* Layer(const char* name, Object* parent, glm::vec3 place, glm::vec2 size)
    {
        auto* object = Group(name, parent, place);
        auto* sprite = object->AddComponent<Sprite>();
        sprite->drawMode = "Sliced";
        sprite->width = size.x;
        sprite->height = size.y;
        return object;
    }
    Character()
    {
        head = Group("Head", root, { 0.f, 2.f, 0.f });
        Layer("Hair Back", head, { 0.f, 0.f, .1f }, { 2.4f, 2.6f });
        Layer("Body", root, { 0.f, 0.f, .05f }, { 2.f, 2.4f });
        Layer("Face", head, { 0.f, 0.f, 0.f }, { 2.f, 2.f });
        for (const float side : { 1.f, -1.f })
        {
            Layer(side > 0.f ? "Eye White L" : "Eye White R", head, { side * .4f, .1f, -.01f }, { .4f, .3f });
            Layer(side > 0.f ? "Pupil L" : "Pupil R", head, { side * .4f, .1f, -.02f }, { .15f, .2f });
            Layer(side > 0.f ? "Eyebrow_L" : "Eyebrow_R", head, { side * .4f, .4f, -.02f }, { .4f, .08f });
        }
        Layer("Mouth", head, { 0.f, -.5f, -.01f }, { .5f, .1f });
        Layer("Hair Front", head, { 0.f, .6f, -.03f }, { 2.1f, 1.f });
    }
    SpriteWarp* Warp(const char* name) { return scene.FindObjectByName(name)->GetComponent<SpriteWarp>(); }
    void Set(const char* name, float value)
    {
        CHECK(rig->FindParameter(name) != nullptr);
        if (auto* parameter = rig->FindParameter(name)) parameter->value = value;
        rig->MarkConfigurationDirty();
        rig->Apply();
        rig->RefreshPoseOutputs();
    }
    // Where the middle of a part has gone, in fractions of its size.
    glm::vec2 Middle(const char* name)
    { const auto* warp = Warp(name); return SpriteWarp::Sample(warp->PointOffsets(), warp->columns, warp->rows, { .5f, .5f }); }
};

void Layers()
{
    Character c;
    const auto built = SpriteRigBuilder::Build(*c.rig);
    std::printf("%s\n", built.message.c_str());
    for (const auto& problem : c.rig->Problems()) std::fprintf(stderr, "problem: %s\n", problem.c_str());
    CHECK(built.found && built.added && c.rig->Problems().empty());
    CHECK(c.root->GetComponent<Model>() && c.root->GetComponent<Skeleton>());
    CHECK(c.root->GetComponent<Skeleton>()->ResolveJoints().size() == 12);
    for (const char* name : { "Angle X", "Angle Y", "Angle Z", "Look X", "Look Y", "Blink L", "Blink R", "Brow L", "Brow R", "Jaw", "Mouth Width", "Smile", "Hair", "Breath" })
        CHECK(c.rig->FindParameter(name) != nullptr);
    CHECK(SpriteRigBuilder::Build(*c.rig).added == 0);

    // Turned, what stands in front goes further than what is behind.
    c.Set("Angle X", 30.f);
    const float face = c.Middle("Face").x * 2.f, mouth = c.Middle("Mouth").x * .5f, front = c.Middle("Hair Front").x * 2.1f, back = c.Middle("Hair Back").x * 2.4f;
    CHECK(face > .1f && mouth > 0.f && front > 0.f && back < 0.f);
    c.Set("Angle X", -30.f);
    CHECK(Near(c.Middle("Face").x * 2.f, -face));
    // The far side of the face narrows, the near one does not grow past it.
    c.Set("Angle X", 0.f);
    CHECK(Near(c.Middle("Face"), { 0.f, 0.f }));
    c.Set("Angle Y", 30.f);
    CHECK(c.Middle("Face").y > .05f && Near(c.Middle("Face").x, 0.f));
    c.Set("Angle Y", 0.f);

    auto* pupil = c.scene.FindObjectByName("Pupil L");
    const double rest = pupil->transform.position.x;
    c.Set("Look X", 1.f);
    CHECK(pupil->transform.position.x > rest + .05 && pupil->transform.position.x < rest + .125);
    c.Set("Look X", 0.f);
    CHECK(std::abs(pupil->transform.position.x - rest) < 1e-6);
    c.Set("Angle Z", 30.f);
    CHECK(c.head->transform.rotation.z < -.5f);
    c.Set("Angle Z", 0.f);

    // Lids: only their side, and nearly shut.
    c.Set("Blink L", 1.f);
    const auto shut = c.Warp("Eye White L")->PointOffsets();
    CHECK(Near(1.f + shut.back().y - shut.front().y, .06f, .01f));
    CHECK(Near(c.Warp("Eye White R")->PointOffsets().back(), { 0.f, 0.f }));
    c.Set("Blink L", 0.f);
    c.Set("Brow R", 1.f);
    CHECK(c.Middle("Eyebrow_R").y > .5f && Near(c.Middle("Eyebrow_L"), { 0.f, 0.f }));
    c.Set("Brow R", 0.f);
    c.Set("Jaw", 1.f);
    const auto open = c.Warp("Mouth")->PointOffsets();
    CHECK(open.front().y < -1.f && Near(open.back().y, 0.f));
    c.rig->RemoveOffsets();
    CHECK(Near(c.Warp("Mouth")->PointOffsets().front(), { 0.f, 0.f }));

    // Speech finds the mouth.
    const auto channels = LipSync::Map(*c.rig);
    CHECK(std::any_of(channels.begin(), channels.end(), [](const auto& channel) { return channel.parameter == "Jaw"; }));
    CHECK(std::any_of(channels.begin(), channels.end(), [](const auto& channel) { return channel.parameter == "Mouth Width"; }));

    // A part's own depth, and its turn made again.
    c.rig->FindParameter("Jaw")->value = 0.f;
    c.Set("Angle X", 30.f);
    auto* look = c.root->GetComponent<LayeredCharacter>();
    CHECK(look && look->FindPart("Mouth") && Near(look->FindPart("Mouth")->depth, .03f) && !look->FindPart("Mouth")->behind);
    look->FindPart("Mouth")->depth = 1.f;
    LayeredCharacter copy;
    copy.Deserialize(look->Serialize());
    CHECK(copy.parts.size() == look->parts.size() && Near(copy.FindPart("Mouth")->depth, 1.f) && Near(copy.turnDegrees, 30.f));
    c.rig->RemoveOffsets();
    CHECK(SpriteRigBuilder::RebuildTurn(*c.rig).found);
    c.Set("Angle X", 30.f);
    CHECK(c.Middle("Mouth").x * .5f > mouth + .3f);

    Character empty;
    for (auto* child : std::vector<Object*>(empty.root->Children)) empty.scene.RemoveObject(child);
    CHECK(!SpriteRigBuilder::Build(*empty.rig).found);
}

// What shows only inside something else.
void Masks()
{
    Character c;
    auto* pupil = c.scene.FindObjectByName("Pupil L")->GetComponent<Sprite>();
    CHECK(!SpriteClip::Of(*pupil));
    CHECK(SpriteRigBuilder::Build(*c.rig).added);
    const auto* white = c.scene.FindObjectByName("Eye White L");
    auto clip = SpriteClip::Of(*pupil);
    CHECK(clip && clip->target == white && !clip->inverted && clip->masks.size() == 1 && clip->masks[0].size() == 1);
    CHECK(SpriteClip::Of(*c.scene.FindObjectByName("Pupil R")->GetComponent<Sprite>())->target == c.scene.FindObjectByName("Eye White R"));
    // A mask in a mask: the outer one first. A circle ends.
    const_cast<Object*>(white)->GetComponent<Sprite>()->SetClip(c.head);
    clip = SpriteClip::Of(*pupil);
    CHECK(clip->masks.size() == 2 && clip->masks[1].size() == 1 && clip->masks[0].size() > 5);
    // Of the head, the pupils are in the whites already.
    CHECK(std::none_of(clip->masks[0].begin(), clip->masks[0].end(), [](const Sprite* part) { return part->Owner->name == "Pupil R"; }));
    pupil->SetClip(white, true);
    CHECK(SpriteClip::Of(*pupil)->inverted && !SpriteClip::Same(SpriteClip::Of(*pupil).get(), clip.get()));
    const_cast<Object*>(white)->GetComponent<Sprite>()->SetClip(pupil->Owner);
    pupil->SetClip(white);
    CHECK(SpriteClip::Of(*pupil)->masks.size() <= 8);
    // Saved and loaded; the copy is clipped to its own eye.
    const_cast<Object*>(white)->GetComponent<Sprite>()->SetClip(nullptr);
    auto* copy = Engine::Serialization::SceneSerializer::InstantiateObjectFromString(c.scene, Engine::Serialization::SceneSerializer::SaveObjectToString(*c.root));
    CHECK(copy != nullptr);
    for (auto* sprite : copy->GetComponentsInChildren<Sprite>())
        if (sprite->Owner->name == "Pupil L") { const auto own = SpriteClip::Of(*sprite); CHECK(own && own->target->name == "Eye White L" && own->target != white); }
    pupil->clipTo.objectName = "Nobody";
    pupil->clipTo.objectPath.clear();
    CHECK(!SpriteClip::Of(*pupil));
}

// Lips drawn apart, with the inside of the mouth behind them, switched off as many drawings have it.
void Mouths()
{
    Character c;
    c.scene.RemoveObject(c.scene.FindObjectByName("Mouth"));
    auto* mouth = c.Group("Mouth", c.head, { 0.f, -.5f, 0.f });
    auto* inside = c.Group("Mouth_Interior", mouth, { 0.f, 0.f, 0.f });
    c.Layer("Mouth_Back", inside, { 0.f, -.1f, -.01f }, { .5f, .5f });
    c.Layer("Bottom Teeth", inside, { 0.f, 0.f, -.02f }, { .4f, .1f });
    c.Layer("Top Teeth", inside, { 0.f, .03f, -.03f }, { .4f, .1f });
    c.Layer("Bottom Lip", mouth, { 0.f, -.05f, -.04f }, { .5f, .14f });
    c.Layer("Top Lip", mouth, { 0.f, .05f, -.05f }, { .5f, .14f });
    inside->enabled = false;
    const auto built = SpriteRigBuilder::Build(*c.rig);
    std::printf("%s\n", built.message.c_str());
    CHECK(c.rig->Problems().empty() && inside->enabled);
    auto* opening = c.scene.FindObjectByName("Mouth Opening");
    CHECK(opening && opening->GetComponent<Sprite>()->alpha == 0.f && c.scene.FindObjectByName("Mouth Back") == nullptr);
    for (const char* name : { "Mouth_Back", "Bottom Teeth", "Top Teeth" })
        CHECK(c.scene.FindObjectByName(name)->GetComponent<Sprite>()->clipTo.objectName == "Mouth Opening");
    CHECK(!c.scene.FindObjectByName("Bottom Lip")->GetComponent<Sprite>()->clipTo.IsAssigned());
    CHECK(SpriteRigBuilder::Build(*c.rig).added == 0);

    // How far a point of a part has gone, in the character's units.
    const auto moved = [&](const char* name, glm::vec2 place, float height) { const auto* warp = c.Warp(name); return SpriteWarp::Sample(warp->PointOffsets(), warp->columns, warp->rows, place).y * height; };
    c.Set("Jaw", 1.f);
    const float lower = moved("Bottom Lip", { .5f, .5f }, .14f), upper = moved("Top Lip", { .5f, .5f }, .14f);
    CHECK(lower < -.2f && upper > 0.f && upper < .1f);
    CHECK(Near(moved("Bottom Lip", { .5f, 0.f }, .14f), lower)); // the lip keeps its form
    CHECK(Near(moved("Bottom Lip", { 0.f, .5f }, .14f), 0.f) && Near(moved("Top Lip", { 1.f, .5f }, .14f), 0.f));
    CHECK(moved("Bottom Teeth", { .5f, .5f }, .1f) < -.05f && Near(moved("Top Teeth", { .5f, .5f }, .1f), 0.f) && Near(moved("Mouth_Back", { .5f, .5f }, .5f), 0.f));
    // The opening ends behind both lips.
    const float height = opening->transform.scale.y * .04f;
    const float low = -height * .5f + moved("Mouth Opening", { .5f, 0.f }, height), high = height * .5f + moved("Mouth Opening", { .5f, 1.f }, height);
    CHECK(low < lower + .02f && low > lower - .12f && high > upper - .02f && high < upper + .12f);
    c.Set("Jaw", 0.f);
    CHECK(Near(moved("Mouth Opening", { .5f, 0.f }, height), 0.f) && height < .02f);
}

void Heads()
{
    Character c;
    for (auto* child : std::vector<Object*>(c.head->Children)) c.scene.MoveObject(child, c.root, Engine::Scene::Scene::ObjectPlacement::AsChild);
    c.scene.RemoveObject(c.head);
    c.Layer("Paper", c.root, { 0.f, 0.f, 1.f }, { 9.f, 9.f });
    c.scene.FindObjectByName("Hair Front")->transform.position.z = -.02; // as deep as the pupils: the later one is in front
    const auto place = [&](const char* name) { return glm::vec3(c.scene.FindObjectByName(name)->transform.GetWorldMatrix()[3]); };
    const glm::vec3 face = place("Face"), hair = place("Hair Back");
    const auto grouped = SpriteRigBuilder::GroupHead(*c.rig);
    std::printf("%s\n", grouped.message.c_str());
    auto* head = c.scene.FindObjectByName("Head");
    CHECK(grouped.found && grouped.added == 10 && head && head->Parent == c.root && head->Children.size() == 10);
    CHECK(Near(glm::vec2(place("Face")), glm::vec2(face)) && Near(glm::vec2(place("Hair Back")), glm::vec2(hair)));
    CHECK(place("Head").y < face.y - .5f && place("Head").y > face.y - 1.f);
    CHECK(c.scene.FindObjectByName("Body")->Parent == c.root && c.scene.FindObjectByName("Paper")->Parent == c.root);
    CHECK(place("Paper").z > place("Hair Back").z && place("Hair Back").z > place("Body").z && place("Body").z > place("Face").z && place("Pupil L").z > place("Hair Front").z);
    CHECK(SpriteRigBuilder::GroupHead(*c.rig).added == 0);
    CHECK(SpriteRigBuilder::Build(*c.rig).found && c.rig->FindParameter("Angle Z") && !c.Warp("Paper"));
    CHECK(!SpriteRigBuilder::GroupHead(*c.rig).found);
}

void Clips()
{
    Character c;
    CHECK(SpriteRigBuilder::Build(*c.rig).found);
    // A clip's morph track plays a warp's shape without the control rig too.
    CHECK(c.rig->MorphNames().size() > 10);
    const auto names = c.rig->MorphNames();
    CHECK(std::find(names.begin(), names.end(), "Turn Left") != names.end());
}
}

int main()
{
    Grids(); Layers(); Masks(); Mouths(); Heads(); Clips();
    if (failures) { std::fprintf(stderr, "%d checks failed\n", failures); return 1; }
    std::puts("Sprite warp tests passed");
    return 0;
}
