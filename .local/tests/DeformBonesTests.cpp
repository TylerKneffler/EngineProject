// DeformBones: Rigify's loose pieces get the same parents with and without helper bones, move as before, and are found as a humanoid.
#include "Core/Model/Animation/AnimationCurve.h"
#include "Core/Model/Animation/DeformBones.h"
#include "Core/Model/Animation/HumanoidRig.h"
#include "Core/Serialization/Json.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

using namespace Engine::Model;
using Path = AnimationChannel::Path;

namespace
{
int failures = 0;
void Check(bool condition, int line)
{
    if (!condition) { std::fprintf(stderr, "FAILED line %d\n", line); ++failures; }
}
#define CHECK(condition) Check((condition), __LINE__)

// Y up, looking along +Z, the left on +X. Places are in the world.
struct Rig
{
    ImportedModel model;
    int Find(const std::string& name) const
    {
        for (size_t i = 0; i < model.nodes.size(); ++i) if (model.nodes[i].name == name) return static_cast<int>(i);
        return -1;
    }
    std::string ParentOf(const std::string& name) const
    {
        const int node = Find(name);
        return node < 0 ? "?" : model.nodes[node].parent < 0 ? "" : model.nodes[model.nodes[node].parent].name;
    }
    glm::mat4 World(int node, float time = -1.f, const ImportedAnimation* animation = nullptr) const
    {
        glm::mat4 result(1.f);
        std::vector<float> values;
        for (; node >= 0; node = model.nodes[node].parent)
        {
            glm::vec3 t = model.nodes[node].translation, s = model.nodes[node].scale;
            glm::quat r = model.nodes[node].rotation;
            if (animation)
                for (const auto& channel : animation->channels)
                    if (static_cast<int>(channel.nodeIndex) == node && channel.path != Path::Weights)
                    {
                        AnimationCurve::Sample(channel, time, values);
                        if (channel.path == Path::Rotation) r = glm::normalize(glm::quat(values[3], values[0], values[1], values[2]));
                        else (channel.path == Path::Scale ? s : t) = { values[0], values[1], values[2] };
                    }
            result = glm::translate(glm::mat4(1.f), t) * glm::mat4_cast(r) * glm::scale(glm::mat4(1.f), s) * result;
        }
        return result;
    }
    void Add(const std::string& name, const std::string& parent, glm::vec3 place, float turn = 0.f)
    {
        ImportedNode node;
        node.name = name;
        node.parent = parent.empty() ? -1 : Find(parent);
        const glm::mat4 world = glm::translate(glm::mat4(1.f), place) * glm::mat4_cast(glm::angleAxis(turn, glm::normalize(glm::vec3(1.f, 2.f, 3.f))));
        const glm::mat4 local = (node.parent < 0 ? glm::mat4(1.f) : glm::inverse(World(node.parent))) * world;
        node.translation = glm::vec3(local[3]);
        node.rotation = glm::normalize(glm::quat_cast(glm::mat3(local)));
        model.nodes.push_back(node);
    }
};

// As in a Rigify character: with its helpers, or only the deform bones.
Rig Character(bool helpers)
{
    Rig rig;
    rig.Add("Armature", "", {});
    if (helpers)
    {
        rig.Add("root", "Armature", {});
        rig.Add("torso", "root", { 0.f, 1.f, 0.f });
        rig.Add("ORG-spine", "torso", { 0.f, 1.f, 0.f }, .2f);
        rig.Add("ORG-spine.003", "torso", { 0.f, 1.3f, 0.f }, .3f);
        rig.Add("ORG-spine.006", "ORG-spine.003", { 0.f, 1.6f, 0.f });
        rig.Add("ORG-face", "ORG-spine.006", { 0.f, 1.6f, 0.f });
        rig.Add("jaw_master", "ORG-face", { 0.f, 1.62f, .02f });
        rig.Add("head", "torso", { 0.f, 1.6f, 0.f });
    }
    const auto under = [&](const char* helper) { return std::string(helpers ? helper : "Armature"); };
    for (const bool left : { true, false })
    {
        const std::string side = left ? ".L" : ".R";
        const float x = left ? 1.f : -1.f;
        if (helpers) rig.Add("ORG-shoulder" + side, "ORG-spine.003", { .02f * x, 1.45f, 0.f }, .4f);
        rig.Add("DEF-shoulder" + side, helpers ? "ORG-shoulder" + side : "Armature", { .02f * x, 1.45f, 0.f }, .4f);
        rig.Add("DEF-upper_arm" + side, helpers ? "ORG-shoulder" + side : "Armature", { .18f * x, 1.45f, 0.f }, .5f);
        rig.Add("DEF-forearm" + side, "DEF-upper_arm" + side, { .43f * x, 1.45f, 0.f });
        rig.Add("DEF-hand" + side, "DEF-forearm" + side, { .68f * x, 1.45f, 0.f });
        rig.Add("DEF-thigh" + side, under("ORG-spine"), { .1f * x, .98f, 0.f }, .1f);
        rig.Add("DEF-shin" + side, "DEF-thigh" + side, { .1f * x, .52f, .01f });
        rig.Add("DEF-foot" + side, "DEF-shin" + side, { .1f * x, .09f, 0.f });
        rig.Add("DEF-toe" + side, "DEF-foot" + side, { .1f * x, .02f, .13f });
        rig.Add("DEF-breast" + side, under("ORG-spine.003"), { .1f * x, 1.35f, .1f });
        rig.Add("DEF-brow.T" + side, under("ORG-face"), { .04f * x, 1.72f, .1f });
    }
    // After the pieces that belong to them, as files may have it.
    rig.Add("DEF-spine", under("root"), { 0.f, 1.f, 0.f });
    rig.Add("DEF-spine.001", "DEF-spine", { 0.f, 1.1f, 0.f });
    rig.Add("DEF-spine.002", "DEF-spine.001", { 0.f, 1.2f, 0.f });
    rig.Add("DEF-spine.003", "DEF-spine.002", { 0.f, 1.3f, 0.f });
    rig.Add("DEF-spine.004", "DEF-spine.003", { 0.f, 1.5f, 0.f });
    rig.Add("DEF-spine.006", "DEF-spine.004", { 0.f, 1.6f, 0.f });
    rig.Add("DEF-jaw", under("jaw_master"), { 0.f, 1.6f, .05f });
    rig.Add("DEF-chin", under("jaw_master"), { 0.f, 1.57f, .1f });
    rig.Add("DEF-lip.T.L", under("ORG-face"), { .01f, 1.63f, .1f });
    return rig;
}

AnimationChannel Keys(int node, Path path, std::vector<float> times, std::vector<float> values)
{
    AnimationChannel channel;
    channel.nodeIndex = static_cast<unsigned>(node);
    channel.path = path;
    channel.valueWidth = path == Path::Rotation ? 4u : 3u;
    channel.times = std::move(times);
    channel.values = std::move(values);
    return channel;
}

void Parents()
{
    for (const bool helpers : { true, false })
    {
        Rig rig = Character(helpers);
        std::vector<std::pair<std::string, glm::mat4>> places;
        for (size_t i = 0; i < rig.model.nodes.size(); ++i) places.push_back({ rig.model.nodes[i].name, rig.World(static_cast<int>(i)) });
        CHECK(DeformBones::Connect(rig.model) == 13 && rig.model.connectedBones == 13);
        for (const std::string side : { ".L", ".R" })
        {
            CHECK(rig.ParentOf("DEF-shoulder" + side) == "DEF-spine.003");
            CHECK(rig.ParentOf("DEF-upper_arm" + side) == "DEF-shoulder" + side);
            CHECK(rig.ParentOf("DEF-thigh" + side) == "DEF-spine");
            CHECK(rig.ParentOf("DEF-breast" + side) == "DEF-spine.003");
            CHECK(rig.ParentOf("DEF-brow.T" + side) == "DEF-spine.006");
            CHECK(rig.ParentOf("DEF-forearm" + side) == "DEF-upper_arm" + side);
        }
        CHECK(rig.ParentOf("DEF-jaw") == "DEF-spine.006" && rig.ParentOf("DEF-chin") == "DEF-jaw" && rig.ParentOf("DEF-lip.T.L") == "DEF-spine.006");
        CHECK(rig.ParentOf("DEF-spine") == (helpers ? "root" : "Armature"));
        for (size_t i = 0; i < rig.model.nodes.size(); ++i) CHECK(rig.model.nodes[i].parent < static_cast<int>(i));
        for (const auto& [name, place] : places)
        {
            const glm::mat4 now = rig.World(rig.Find(name));
            for (int column = 0; column < 4; ++column) CHECK(glm::distance(now[column], place[column]) < 1e-4f);
        }
        CHECK(DeformBones::Connect(rig.model) == 0); // nothing is loose any more
    }
}

void Motions()
{
    Rig rig = Character(true);
    const auto turn = [](float angle, glm::vec3 axis) { const glm::quat q = glm::angleAxis(angle, glm::normalize(axis)); return std::vector<float>{ q.x, q.y, q.z, q.w }; };
    const auto join = [](std::vector<float> a, const std::vector<float>& b) { a.insert(a.end(), b.begin(), b.end()); return a; };
    ImportedAnimation animation;
    // Sparse keys at different times: the helpers, the spine and the arm all move.
    animation.channels.push_back(Keys(rig.Find("ORG-spine.003"), Path::Rotation, { 0.f, 1.f }, join(turn(.3f, { 1, 0, 0 }), turn(1.2f, { 1, 1, 0 }))));
    animation.channels.push_back(Keys(rig.Find("DEF-spine.001"), Path::Rotation, { 0.f, .7f, 1.f }, join(join(turn(0.f, { 0, 1, 0 }), turn(.8f, { 0, 1, 0 })), turn(-.4f, { 0, 0, 1 }))));
    animation.channels.push_back(Keys(rig.Find("DEF-upper_arm.L"), Path::Rotation, { 0.f, .5f, 1.f }, join(join(turn(0.f, { 0, 1, 0 }), turn(1.5f, { 0, 0, 1 })), turn(.2f, { 1, 0, 1 }))));
    animation.channels.push_back(Keys(rig.Find("torso"), Path::Translation, { 0.f, 1.f }, { 0.f, 1.f, 0.f, .5f, .8f, .3f }));
    animation.sourceKeyTimes.assign(animation.channels.size(), { 0.f, 1.f });
    rig.model.animations.push_back(animation);
    const Rig before = rig;
    DeformBones::Connect(rig.model);
    const auto& after = rig.model.animations[0];
    CHECK(after.sourceKeyTimes.size() == after.channels.size());
    float worst = 0.f;
    for (const auto& node : before.model.nodes)
        for (float time = 0.f; time <= 1.f; time += .037f)
        {
            const glm::mat4 was = before.World(before.Find(node.name), time, &before.model.animations[0]);
            const glm::mat4 is = rig.World(rig.Find(node.name), time, &after);
            for (int column = 0; column < 4; ++column) worst = std::max(worst, glm::distance(was[column], is[column]));
        }
    std::printf("moving pieces: at most %.6f off\n", worst);
    CHECK(worst < 5e-4f);

    // Turning the chest takes the hand along; before it stayed behind.
    const auto moved = [](Rig& character)
    {
        const int hand = character.Find("DEF-hand.L");
        const glm::vec3 from(character.World(hand)[3]);
        auto& chest = character.model.nodes[character.Find("DEF-spine.003")];
        chest.rotation = chest.rotation * glm::angleAxis(.5f, glm::vec3(0.f, 1.f, 0.f));
        return glm::distance(from, glm::vec3(character.World(hand)[3]));
    };
    Rig loose = before;
    CHECK(moved(loose) < 1e-5f);
    CHECK(moved(rig) > .3f);
}

void Others()
{
    // A rig whose bones hang together, one without this naming, and two in one file.
    Rig plain;
    plain.Add("Hips", "", { 0.f, 1.f, 0.f });
    plain.Add("Arm", "", { 0.f, 1.f, 0.f });
    CHECK(DeformBones::Connect(plain.model) == 0 && plain.ParentOf("Arm").empty());
    Rig whole;
    whole.Add("DEF-spine", "", { 0.f, 1.f, 0.f });
    whole.Add("DEF-spine.001", "DEF-spine", { 0.f, 1.2f, 0.f });
    whole.Add("DEF-arm.L", "DEF-spine.001", { .2f, 1.2f, 0.f });
    CHECK(DeformBones::Connect(whole.model) == 0);
    Rig twice = Character(false);
    const Rig second = Character(false);
    const int offset = static_cast<int>(twice.model.nodes.size());
    for (auto node : second.model.nodes) { if (node.parent >= 0) node.parent += offset; twice.model.nodes.push_back(node); }
    CHECK(DeformBones::Connect(twice.model) == 0);
    CHECK(DeformBones::IsDeformBone("DEF-hand.L") && !DeformBones::IsDeformBone("DEF-hand.L_end") && !DeformBones::IsDeformBone("ORG-hand.L") && !DeformBones::IsDeformBone("DEFAULT"));
    CHECK(DeformBones::Describe(0).empty());
}

void Humanoid()
{
    for (const bool helpers : { true, false })
        for (const float side : { 1.f, -1.f })
        {
            Rig rig = Character(helpers);
            DeformBones::Connect(rig.model);
            std::vector<HumanoidRig::Node> nodes;
            for (size_t i = 0; i < rig.model.nodes.size(); ++i)
            {
                HumanoidRig::Node node;
                node.name = rig.model.nodes[i].name;
                node.parent = rig.model.nodes[i].parent;
                node.position = glm::vec3(rig.World(static_cast<int>(i))[3]) * glm::vec3(side, 1.f, 1.f);
                nodes.push_back(node);
            }
            const auto found = HumanoidRig::Detect(nodes);
            const auto is = [&](HumanoidRig::Role role, const char* name)
            {
                const int bone = found.mapping.bones[role];
                if (bone >= 0 && nodes[bone].name == name) return true;
                std::fprintf(stderr, "%s is %s\n", HumanoidRig::Labels[role], bone < 0 ? "missing" : nodes[bone].name.c_str());
                return false;
            };
            using namespace HumanoidRig;
            CHECK(is(Pelvis, "DEF-spine") && is(Spine, "DEF-spine.001") && is(Head, "DEF-spine.006") && is(Neck, "DEF-spine.004"));
            CHECK(is(Root, helpers ? "root" : "DEF-spine"));
            CHECK(is(LeftShoulder, "DEF-shoulder.L") && is(LeftUpperArm, "DEF-upper_arm.L") && is(LeftLowerArm, "DEF-forearm.L") && is(LeftHand, "DEF-hand.L"));
            CHECK(is(RightThigh, "DEF-thigh.R") && is(RightCalf, "DEF-shin.R") && is(RightFoot, "DEF-foot.R") && is(RightToe, "DEF-toe.R"));
            CHECK(found.mapping.leftPositive == (side > 0.f));
            CHECK(found.issues.empty());
            // The rig type: by the bones, unless it is set.
            Mapping type;
            CHECK(IsHumanoid(type, nodes) && DetectHuman(nodes, type).mapping.bones == found.mapping.bones);
            type.type = Other;
            CHECK(!IsHumanoid(type, nodes) && !DetectHuman(nodes, type).mapping.HasAssignments());
            for (const auto& issue : found.issues) std::fprintf(stderr, "%s\n", issue.c_str());
        }
}

// A Mixamo walk without a rest pose: the names say what hangs where.
void HumanoidByName()
{
    using namespace HumanoidRig;
    const auto person = [](const char* left, float hands)
    {
        const std::string other = std::string(left) == "Left" ? "Right" : "Left";
        std::vector<Node> nodes { { -1, { 0.f, 0.f, 0.f }, false, "Node 1" }, { 0, { 0.f, 105.f, 2.f }, true, "mixamorig_Hips" }, { 1, { 1.f, 115.f, 2.f }, true, "mixamorig_Spine" },
            { 2, { 2.f, 134.f, 0.f }, true, "mixamorig_Spine2" }, { 3, { 3.f, 151.f, -1.f }, true, "mixamorig_Neck" }, { 4, { 3.f, 161.f, 0.f }, true, "mixamorig_Head" } };
        for (const float side : { 1.f, -1.f })
        {
            const std::string name = "mixamorig_" + (side > 0.f ? std::string(left) : other);
            const int at = static_cast<int>(nodes.size());
            nodes.push_back({ 3, { 15.f * side, 143.f, -4.f }, true, name + "Arm" });
            nodes.push_back({ at, { 22.f * side, 115.f, -2.f }, true, name + "ForeArm" });
            nodes.push_back({ at + 1, { 28.f * side, hands, 6.f }, true, name + "Hand" });
            nodes.push_back({ 1, { 8.f * side, 98.f, 0.f }, true, name + "UpLeg" });
            nodes.push_back({ at + 3, { 4.f * side, 57.f, side > 0.f ? 21.f : 8.f }, true, name + "Leg" });
            nodes.push_back({ at + 4, { 3.f * side, side > 0.f ? 22.f : 13.f, -3.f }, true, name + "Foot" });
        }
        return nodes;
    };
    for (const char* left : { "Left", "Right" })
    {
        const auto nodes = person(left, 92.f);
        const auto found = DetectHuman(nodes);
        CHECK(!HasLimbs(Detect(nodes).mapping) && IsHumanoid({}, nodes) && found.mapping.leftPositive == (std::string(left) == "Left"));
        CHECK(nodes[found.mapping.bones[LeftHand]].name == "mixamorig_LeftHand" && nodes[found.mapping.bones[RightCalf]].name == "mixamorig_RightLeg");
    }
    CHECK(!IsHumanoid({}, person("Left", 20.f))); // an animal with a person's names stands on its hands
    auto bare = person("Left", 92.f);
    for (auto& node : bare) node.name = "bone";
    CHECK(!IsHumanoid({}, bare));
}

// Blender writes the names of Japanese shape keys as escapes.
void Names()
{
    const auto read = [](const char* text) { return Engine::Serialization::JsonParse(text).AsString(); };
    CHECK(read(R"("\u307e\u3070\u305f\u304d")") == u8"まばたき" && read(R"("a\u00e9\u0041")") == u8"aéA");
    CHECK(read(R"("\ud83d\ude00")") == u8"\U0001F600" && read(R"("\ud83dx")") == u8"\uFFFDx");
    CHECK(read(R"("C:\\users\\u12")") == "C:\\users\\u12" && read(R"("\uzz")") == "uzz");
}
}

int main()
{
    Names();
    Parents();
    Motions();
    Others();
    Humanoid();
    HumanoidByName();
    if (failures) std::fprintf(stderr, "%d checks failed\n", failures);
    else std::printf("DeformBones: all checks passed\n");
    return failures ? 1 : 0;
}
