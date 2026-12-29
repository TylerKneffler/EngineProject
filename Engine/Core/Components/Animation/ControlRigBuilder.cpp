#include "Core/Components/Animation/ControlRigBuilder.h"
#include "Core/Components/Animation/AnimationBone.h"
#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/ControlRigParts.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Animation/RigConstraints.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Components/Animation/SkinnedMesh.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Model/Animation/DeformBones.h"
#include "Core/Scene/Object.h"
#include <algorithm>
#include <cctype>
#include <unordered_map>
#include <unordered_set>

namespace Engine::Components::ControlRigBuilder
{
namespace
{
using Engine::Core::Object;
namespace Humanoid = Engine::Model::HumanoidRig;
using Names = std::vector<const char*>;
constexpr const char* Board = "Face";
constexpr const char* Extended = "Gaze";
constexpr const char* More = "More Morphs";
constexpr const char* Body = "Body";
using Parts::Counted;
using Parts::LeftColor;
using Parts::MiddleColor;
using Parts::RightColor;

// Which way the character stands, in the model's axes, and how big its head is.
struct Frame
{
    glm::vec3 up { 0.f, 1.f, 0.f }, left { 1.f, 0.f, 0.f }, forward { 0.f, 0.f, 1.f };
    // Whoever faces the model has this on the right, and there or on the other
    // side the model's left: files made for right-handed worlds come out mirrored.
    glm::vec3 across { -1.f, 0.f, 0.f };
    float leftSide = -1.f;
    // Axes that whoever faces the model sees as right, up and away.
    glm::mat3 Facing() const { return glm::mat3(across, up, -forward); }
    float head = .2f;
    Humanoid::Mapping mapping;
    std::vector<Object*> nodes;
    std::vector<glm::vec3> places;
    Object* headBone = nullptr;
    Object* leftEye = nullptr;
    Object* rightEye = nullptr;
    Object* bothEyes = nullptr;
    Object* jaw = nullptr;

    Object* Bone(Humanoid::Role role) const
    {
        const int index = mapping.bones[role];
        return index >= 0 && index < static_cast<int>(nodes.size()) ? nodes[index] : nullptr;
    }
    glm::vec3 Place(const Object* bone) const
    {
        const auto found = std::find(nodes.begin(), nodes.end(), bone);
        return found == nodes.end() ? glm::vec3(0.f) : places[found - nodes.begin()];
    }
};

glm::vec3 Degrees(const glm::mat3& basis) { return glm::degrees(glm::eulerAngles(glm::normalize(glm::quat_cast(basis)))); }
bool EndsWith(const std::string& text, const char* end)
{
    const std::string wanted(end);
    return text.size() >= wanted.size() && text.compare(text.size() - wanted.size(), wanted.size(), wanted) == 0;
}

// The bones that move something: vertices, or an object that hangs from them.
std::unordered_set<const Object*> MovingBones(const Object& owner, const Model& model)
{
    std::unordered_set<const Object*> moving;
    const auto add = [&](const Object* bone) { for (; bone && bone != &owner && moving.insert(bone).second; bone = bone->Parent) {} };
    const auto visit = [&](auto&& self, const Object& object) -> void
    {
        if (const auto* mesh = object.GetComponent<Mesh>())
        {
            const auto* skin = object.GetComponent<SkinnedMesh>();
            const auto* skeleton = skin ? skin->ResolveSkeleton() : nullptr;
            if (!skeleton) add(&object);
            else
            {
                std::vector<char> used(skeleton->jointNodes.size(), 0);
                const auto weigh = [&](const float* joints, const float* weights)
                {
                    for (int i = 0; i < 4; ++i)
                        if (const auto joint = static_cast<size_t>(std::max(joints[i], 0.f) + .5f); weights[i] > .01f && joint < used.size()) used[joint] = 1;
                };
                for (const auto& vertex : mesh->GetVertices()) { weigh(vertex.joints0, vertex.weights0); weigh(vertex.joints1, vertex.weights1); }
                for (size_t joint = 0; joint < used.size(); ++joint) if (used[joint]) add(model.ResolveNode(skeleton->jointNodes[joint]));
            }
        }
        for (const auto* child : object.Children) if (child) self(self, *child);
    };
    visit(visit, owner);
    return moving;
}

bool Read(const ControlRig& rig, const Humanoid::Mapping* given, Frame& frame)
{
    const auto* model = rig.Owner ? rig.Owner->GetComponent<Model>() : nullptr;
    if (!model) return false;
    frame.nodes = model->ResolveNodes();
    const glm::mat4 toModel = glm::inverse(rig.Owner->transform.GetWorldMatrix());
    const bool marked = std::any_of(frame.nodes.begin(), frame.nodes.end(),
        [](const Object* node) { return node && node->GetComponent<AnimationBone>(); });
    std::vector<Humanoid::Node> nodes;
    glm::vec3 minimum(1e9f), maximum(-1e9f);
    for (auto* object : frame.nodes)
    {
        Humanoid::Node node;
        node.joint = object && (!marked || object->GetComponent<AnimationBone>());
        if (object)
        {
            node.position = glm::vec3(toModel * object->transform.GetWorldMatrix()[3]);
            node.name = object->name;
            const auto parent = std::find(frame.nodes.begin(), frame.nodes.end(), object->Parent);
            if (object->Parent && parent != frame.nodes.end()) node.parent = static_cast<int>(parent - frame.nodes.begin());
            if (node.joint) { minimum = glm::min(minimum, node.position); maximum = glm::max(maximum, node.position); }
        }
        frame.places.push_back(node.position);
        nodes.push_back(std::move(node));
    }
    if (nodes.empty()) return false;
    frame.mapping = given && given->HasAssignments() ? *given : Humanoid::Detect(nodes).mapping;

    // Rigify's rigs have controls and helpers with the names of the bones; what turns
    // them turned the mesh through constraints, which files do not have.
    const bool helpers = std::any_of(frame.nodes.begin(), frame.nodes.end(),
        [](const Object* node) { return node && Engine::Model::DeformBones::IsDeformBone(node->name); });
    const auto moving = helpers ? MovingBones(*rig.Owner, *model) : std::unordered_set<const Object*>();
    for (auto* node : frame.nodes)
    {
        if (!node || (helpers && !Engine::Model::DeformBones::IsDeformBone(node->name) && !moving.count(node))) continue;
        const auto name = Split(node->name);
        const auto has = [&](const char* part) { return name.base.find(part) != std::string::npos; };
        if (!frame.headBone && (name.base == "head" || EndsWith(name.base, "headbone") || name.base == u8"頭")) frame.headBone = node;
        if (!frame.jaw && name.side == Side::None && (EndsWith(name.base, "jaw") || EndsWith(name.base, "jawbone") || name.base == u8"顎" || name.base == u8"あご")) frame.jaw = node;
        if (name.base == "botheyes" || name.base == u8"両目") frame.bothEyes = node;
        if ((EndsWith(name.base, "eye") || EndsWith(name.base, "eyebone") || EndsWith(name.base, "eyeball") || name.base == u8"目") &&
            !has("brow") && !has("lid") && !has("ik") && !has("target"))
        {
            if (name.side == Side::Left && !frame.leftEye) frame.leftEye = node;
            if (name.side == Side::Right && !frame.rightEye) frame.rightEye = node;
        }
    }
    if (auto* head = frame.Bone(Humanoid::Head)) frame.headBone = head;
    if (frame.mapping.HasAssignments())
    {
        const int up = std::clamp(frame.mapping.upAxis, 0, 2), ahead = std::clamp(frame.mapping.forwardAxis, 0, 2);
        frame.up = glm::vec3(0.f);
        frame.up[up] = 1.f;
        if (ahead != up)
        {
            frame.left = glm::vec3(0.f);
            frame.left[3 - up - ahead] = frame.mapping.leftPositive ? 1.f : -1.f;
        }
    }
    else if (frame.leftEye && frame.rightEye && std::abs(frame.Place(frame.leftEye).x - frame.Place(frame.rightEye).x) > 1e-5f)
        frame.left.x = frame.Place(frame.leftEye).x > frame.Place(frame.rightEye).x ? 1.f : -1.f;
    frame.forward = glm::cross(frame.left, frame.up);
    // Toes lie ahead of the foot and eyes ahead of the head, however the model was made.
    float ahead = 0.f;
    for (const auto& [from, to] : { std::pair<Object*, Object*>{ frame.Bone(Humanoid::LeftFoot), frame.Bone(Humanoid::LeftToe) },
        { frame.Bone(Humanoid::RightFoot), frame.Bone(Humanoid::RightToe) }, { frame.headBone, frame.leftEye }, { frame.headBone, frame.rightEye } })
        if (from && to)
        {
            const glm::vec3 step = frame.Place(to) - frame.Place(from);
            if (glm::length(step) > 1e-5f) ahead += glm::dot(glm::normalize(step), frame.forward);
        }
    if (ahead < -.25f) frame.forward = -frame.forward;
    frame.across = glm::cross(frame.forward, frame.up);
    frame.leftSide = glm::dot(frame.left, frame.across) > 0.f ? 1.f : -1.f;
    // People are seven and a half heads tall; the head bone sits a head below the top.
    float tall = glm::dot(maximum - minimum, frame.up) / 7.f;
    const auto* foot = frame.Bone(Humanoid::LeftFoot);
    if (frame.headBone && foot) tall = std::abs(glm::dot(frame.Place(frame.headBone) - frame.Place(foot), frame.up)) / 6.3f;
    // Stylised heads are bigger: eyes sit near the middle.
    if (frame.headBone && frame.leftEye)
        tall = std::max(tall, std::abs(glm::dot(frame.Place(frame.leftEye) - frame.Place(frame.headBone), frame.up)) * 1.8f);
    if (tall > 1e-4f) frame.head = tall;
    return true;
}

struct Morphs
{
    struct Entry { std::string name; MorphName split; bool used = false; };
    std::vector<Entry> entries;
    Entry* Find(const char* base, Side side)
    {
        for (auto& entry : entries) if (!entry.used && entry.split.side == side && entry.split.base == base) return &entry;
        return nullptr;
    }
    // A pair; a lone name beside a right one is the left (MMD's winks).
    std::pair<Entry*, Entry*> Pair(const Names& names)
    {
        for (const char* name : names)
        {
            auto* right = Find(name, Side::Right);
            auto* left = Find(name, Side::Left);
            if (right && !left) left = Find(name, Side::None);
            if (left && right) return { left, right };
        }
        return {};
    }
    Entry* One(const Names& names)
    {
        for (const char* name : names) if (auto* entry = Find(name, Side::None)) return entry;
        return nullptr;
    }
};

struct Builder : Parts::Builder
{
    explicit Builder(ControlRig& rig) : Parts::Builder { rig } {}
    // Up: from 0 to 1. Down: from 0 to -1.
    void Morph(const std::string& parameter, Morphs::Entry* morph, bool up = true)
    {
        if (!morph) return;
        morph->used = true;
        ControlRig::Driver driver;
        driver.parameter = parameter;
        driver.target = morph->name;
        if (!up) driver.keys = { { -1.f, 1.f }, { 0.f, 0.f } };
        rig.drivers.push_back(std::move(driver));
    }
    void OnBoard(const std::string& name, ControlShape shape, glm::vec2 place, glm::vec2 travel, float size,
        const std::string& x, const std::string& y, const glm::vec3& color, bool downward = false, bool mirrored = false, const char* board = Board)
    { Parts::Builder::OnBoard(name, shape, place, travel, size, x, y, color, downward, mirrored, board); }
};

// One row of the board: a pair of sliders when the morphs have sides, else one.
struct Feature
{
    const char* name;
    Names up, down;             // morphs for 0..1 and 0..-1
    ControlShape shape;
    float x, y;                 // for the left, when the viewer sees it on the right; the right mirrors it
    float middle;               // x without sides
    float travel, size;
    bool downward, sideways;
};
const std::vector<Feature>& Features()
{
    static const std::vector<Feature> features
    {
        { "Brow", { "browouterup", "browup", "browsup", "eyebrowup", "eyebrowsup", "browraise", "browraiser", u8"上", u8"眉上", "fclbrwsurprised" },
            { "browdown", "browsdown", "eyebrowdown", "eyebrowsdown", "browlower", "browlowerer", u8"下", u8"眉下" }, ControlShape::Square, .62f, .95f, .3f, .14f, .06f, false, false },
        { "Brow Tilt", { "browinnerup", "browsad", "browssad", "eyebrowsad", u8"困る", "fclbrwsorrow" },
            { "browangry", "browsangry", "eyebrowangry", u8"怒り", "fclbrwangry" }, ControlShape::Diamond, .3f, .95f, -.3f, .14f, .06f, false, false },
        { "Blink", { "eyeblink", "blink", "eyeclose", "eyeclosed", "eyesclosed", "fcleyeclose", u8"まばたき", "wink", u8"ウィンク", u8"ウィンク２" },
            { "eyewide", "eyeswide", u8"びっくり", "fcleyesurprised" }, ControlShape::Eye, .52f, .45f, .52f, .18f, .16f, true, false },
        { "Squint", { "eyesquint", "squint", u8"目を細める", u8"じと目", u8"下瞼上げ" }, {}, ControlShape::Diamond, .85f, .45f, .85f, .18f, .05f, false, false },
        { "Smile", { "mouthsmile", "smile", "mouthcornerup", u8"口角上げ", u8"にっこり", "fclmthjoy" },
            { "mouthfrown", "frown", "mouthcornerdown", u8"口角下げ", u8"Λ", "fclmthsorrow" }, ControlShape::Circle, .52f, -.22f, .52f, .18f, .06f, false, false },
        { "Mouth Width", { "mouthstretch", "mouthwide", u8"口横広げ" }, { "mouthpucker", "pucker", "mouthkiss" }, ControlShape::ArrowsX, .45f, -.62f, 0.f, .3f, .1f, false, true },
        { "Cheeks", { "cheekpuff", "cheekspuff", u8"ぷくー" }, {}, ControlShape::Circle, .85f, -.22f, -.85f, .18f, .05f, false, false },
        { "Tongue", { "tongueout", "tongue", u8"ぺろっ", u8"べー" }, {}, ControlShape::Triangle, 0.f, -.22f, .85f, .18f, .05f, true, false },
        { "Blush", { "blush", u8"照れ" }, {}, ControlShape::Circle, 0.f, .95f, 0.f, .14f, .05f, false, false },
    };
    return features;
}
const std::vector<std::pair<const char*, Names>>& Visemes()
{
    static const std::vector<std::pair<const char*, Names>> visemes
    {
        { "A", { "a", "aa", "ah", u8"あ", "visemeaa", "vaa", "fclmtha", "moutha" } },
        { "I", { "i", "ih", u8"い", "visemei", "visemeih", "vih", "fclmthi", "mouthi" } },
        { "U", { "u", "ou", u8"う", "visemeu", "visemeou", "vou", "fclmthu", "mouthu" } },
        { "E", { "e", "eh", u8"え", "visemee", "ve", "fclmthe", "mouthe" } },
        { "O", { "o", "oh", u8"お", "visemeo", "visemeoh", "voh", "fclmtho", "moutho" } },
    };
    return visemes;
}
}

MorphName Split(const std::string& raw)
{
    MorphName result;
    std::string name = raw;
    const auto single = [](const std::string& text) { return text == "L" || text == "R" || text == "l" || text == "r"; };
    if (const size_t colon = name.rfind(':'); colon != std::string::npos) name.erase(0, colon + 1);
    if (const size_t dot = name.rfind('.'); dot != std::string::npos && dot + 1 < name.size() && !single(name.substr(dot + 1)))
        name.erase(0, dot + 1);
    for (const auto& [mark, side] : { std::pair<std::string, Side>{ u8"左", Side::Left }, { u8"右", Side::Right } })
        if (name.size() > mark.size() && name.compare(0, mark.size(), mark) == 0) { name.erase(0, mark.size()); result.side = side; }
        else if (name.size() > mark.size() && EndsWith(name, mark.c_str())) { name.erase(name.size() - mark.size()); result.side = side; }
    std::vector<std::string> words(1);
    const auto lower = [](char c) { return c >= 'a' && c <= 'z'; };
    const auto upper = [](char c) { return c >= 'A' && c <= 'Z'; };
    for (size_t i = 0; i < name.size(); ++i)
    {
        const char c = name[i];
        const bool plain = static_cast<unsigned char>(c) < 0x80;
        if (plain && !std::isalnum(static_cast<unsigned char>(c))) { words.emplace_back(); continue; }
        if (i && upper(c) && (lower(name[i - 1]) || (upper(name[i - 1]) && i + 1 < name.size() && lower(name[i + 1])))) words.emplace_back();
        words.back() += plain ? static_cast<char>(std::tolower(static_cast<unsigned char>(c))) : c;
    }
    words.erase(std::remove(words.begin(), words.end(), std::string()), words.end());
    const auto sideOf = [](const std::string& word)
    { return word == "left" || word == "l" ? Side::Left : word == "right" || word == "r" ? Side::Right : Side::None; };
    if (result.side == Side::None && words.size() > 1)
        for (const bool last : { true, false })
            if (const Side side = sideOf(last ? words.back() : words.front()); side != Side::None)
            {
                result.side = side;
                words.erase(last ? words.end() - 1 : words.begin());
                break;
            }
    // "J_Adj_L_FaceEye": a side between other words.
    if (result.side == Side::None)
        for (size_t i = 1; i + 1 < words.size(); ++i)
            if (const Side side = sideOf(words[i]); side != Side::None) { result.side = side; words.erase(words.begin() + i); break; }
    for (const auto& word : words) result.base += word;
    return result;
}

Result BuildFace(ControlRig& rig, const Humanoid::Mapping* mapping)
{
    Result result;
    Frame frame;
    if (!Read(rig, mapping, frame)) { result.message = "The object has no model with bones."; return result; }
    Morphs morphs;
    {
        std::unordered_set<std::string> driven;
        for (const auto& driver : rig.drivers) if (driver.kind == ControlRig::DriverTarget::Morph) driven.insert(driver.target);
        for (const auto& name : rig.MorphNames()) morphs.entries.push_back({ name, Split(name), driven.count(name) != 0 });
    }
    if (morphs.entries.empty() && !frame.leftEye && !frame.bothEyes && !frame.jaw)
    { result.message = "The model has no morphs and no eye or jaw bones, so there is no face to control."; return result; }
    result.found = true;
    Builder build { rig };
    const size_t drivers = rig.drivers.size(), controls = rig.controls.size(), parameters = rig.parameters.size();

    ControlRig::Panel board;
    board.name = Board;
    board.floating = true;
    board.extent = glm::vec3(1.05f, 1.32f, 0.f);
    board.size = frame.head * .75f;
    board.anchor.bone = frame.headBone ? frame.headBone->name : std::string();
    // Beside the head, on the right of whoever looks at the face.
    board.anchor.offset = frame.across * (frame.head * 1.9f) + frame.up * (frame.head * .5f);
    board.anchor.rotation = Degrees(frame.Facing());
    build.Panel(board);

    for (const auto& feature : Features())
    {
        const std::string name = feature.name;
        const auto place = [&](const std::string& parameter, float x, const glm::vec3& color)
        {
            build.OnBoard(parameter, feature.shape, { x, feature.y }, glm::vec2(feature.travel), feature.size,
                feature.sideways ? parameter : "", feature.sideways ? "" : parameter, color, feature.downward);
        };
        const auto up = morphs.Pair(feature.up);
        const auto down = morphs.Pair(feature.down);
        if (up.first || down.first)
        {
            for (const bool left : { true, false })
            {
                const std::string parameter = name + (left ? " L" : " R");
                if (!build.Parameter(parameter, Board, down.first ? -1.f : 0.f, up.first ? 1.f : 0.f, name + (left ? " R" : " L"))) continue;
                build.Morph(parameter, left ? up.first : up.second);
                build.Morph(parameter, left ? down.first : down.second, false);
                place(parameter, (left ? feature.x : -feature.x) * frame.leftSide, left ? LeftColor : RightColor);
            }
            continue;
        }
        auto* one = morphs.One(feature.up);
        auto* other = morphs.One(feature.down);
        if (!one && !other) continue;
        if (!build.Parameter(name, Board, other ? -1.f : 0.f, one ? 1.f : 0.f)) continue;
        build.Morph(name, one);
        build.Morph(name, other, false);
        place(name, feature.middle, MiddleColor);
    }

    // The gaze: + is the character's left, on the side where the viewer sees it.
    const auto up = morphs.Pair({ "eyelookup" }), lower = morphs.Pair({ "eyelookdown" }),
        in = morphs.Pair({ "eyelookin" }), out = morphs.Pair({ "eyelookout" });
    std::vector<Object*> eyes;
    if (frame.bothEyes) eyes = { frame.bothEyes };
    else for (auto* eye : { frame.leftEye, frame.rightEye }) if (eye) eyes.push_back(eye);
    // MMD's eyes take only a part of what their common bone turns.
    float passed = 1.f;
    if (const auto* constraints = frame.bothEyes ? rig.Owner->GetComponent<RigConstraints>() : nullptr)
        for (const auto& rule : constraints->appendRules)
            if (rule.rotation && rule.influence > .01f && rule.nodeIndex < frame.nodes.size() && rule.sourceNodeIndex < frame.nodes.size() &&
                frame.nodes[rule.sourceNodeIndex] == frame.bothEyes && (frame.nodes[rule.nodeIndex] == frame.leftEye || frame.nodes[rule.nodeIndex] == frame.rightEye))
                passed = std::min(passed, rule.influence);
    const auto gaze = [&](float degrees) { return std::min(degrees / passed, 80.f); };
    const bool lookMorphs = up.first && lower.first && in.first && out.first;
    if (lookMorphs || !eyes.empty())
    {
        if (build.Parameter("Look X", Board, -1.f, 1.f))
        {
            rig.FindParameter("Look X")->mirrorFlips = true;
            if (lookMorphs)
            {
                build.Morph("Look X", out.first);
                build.Morph("Look X", in.second);
                build.Morph("Look X", in.first, false);
                build.Morph("Look X", out.second, false);
            }
            else for (auto* eye : eyes) build.Turn("Look X", *eye, glm::cross(frame.forward, frame.left), gaze(25.f));
        }
        if (build.Parameter("Look Y", Board, -1.f, 1.f))
        {
            if (lookMorphs)
            {
                build.Morph("Look Y", up.first);
                build.Morph("Look Y", up.second);
                build.Morph("Look Y", lower.first, false);
                build.Morph("Look Y", lower.second, false);
            }
            else for (auto* eye : eyes) build.Turn("Look Y", *eye, glm::cross(frame.forward, frame.up), gaze(18.f));
        }
        build.OnBoard("Look", ControlShape::Circle, { 0.f, .45f }, { .2f, .2f }, .06f, "Look X", "Look Y", MiddleColor, false, frame.leftSide < 0.f);
        if (frame.headBone)
        {
            ControlRig::Panel before;
            before.name = Extended;
            build.Panel(before);
            ControlRig::Control control;
            control.name = "Gaze";
            control.panel = Extended;
            control.shape = ControlShape::Eye;
            control.color = MiddleColor;
            const glm::vec3 middle = frame.leftEye && frame.rightEye
                ? (frame.Place(frame.leftEye) + frame.Place(frame.rightEye)) * .5f - frame.Place(frame.headBone) : frame.up * (frame.head * .45f);
            control.anchor.offset = frame.up * glm::dot(middle, frame.up) + frame.forward * (frame.head * 1.6f);
            control.anchor.rotation = Degrees(frame.Facing());
            control.anchor.followRotation = true;
            rig.Attach(control.anchor, frame.headBone->name);
            control.size = frame.head * .14f;
            control.travel = glm::vec3(frame.head * .35f, frame.head * .25f, 0.f);
            control.xParameter = "Look X";
            control.yParameter = "Look Y";
            control.invertX = frame.leftSide < 0.f;
            build.Control(std::move(control));
        }
    }

    // The mouth: down opens it, sideways slides it.
    auto* open = morphs.One({ "jawopen", "mouthopen", "jawdrop", "mouthlarge", "fclmthlarge", u8"ワ" });
    auto* slideLeft = morphs.Find("mouth", Side::Left);
    auto* slideRight = morphs.Find("mouth", Side::Right);
    if (!slideLeft || !slideRight) { slideLeft = morphs.Find("jaw", Side::Left); slideRight = morphs.Find("jaw", Side::Right); }
    const bool slides = slideLeft && slideRight;
    if (slides && build.Parameter("Mouth X", Board, -1.f, 1.f))
    {
        rig.FindParameter("Mouth X")->mirrorFlips = true;
        build.Morph("Mouth X", slideLeft);
        build.Morph("Mouth X", slideRight, false);
    }
    if ((open || frame.jaw) && build.Parameter("Jaw", Board, 0.f, 1.f))
    {
        if (open) build.Morph("Jaw", open);
        else build.Turn("Jaw", *frame.jaw, glm::cross(frame.up, frame.forward), 20.f);
    }
    if (slides || open || frame.jaw)
        build.OnBoard("Mouth", ControlShape::Mouth, { 0.f, -.22f }, { .22f, .18f }, .13f, slides ? "Mouth X" : "",
            open || frame.jaw ? "Jaw" : "", MiddleColor, true, slides && frame.leftSide < 0.f);
    float x = -.7f;
    for (const auto& [letter, names] : Visemes())
    {
        if (auto* morph = morphs.One(names))
            if (const std::string name = std::string("Mouth ") + letter; build.Parameter(name, Board, 0.f, 1.f))
            {
                build.Morph(name, morph);
                build.OnBoard(name, ControlShape::Square, { x, -.98f }, { 0.f, .15f }, .06f, "", name, MiddleColor);
            }
        x += .35f;
    }

    size_t others = 0;
    for (auto& entry : morphs.entries)
    {
        if (entry.used) continue;
        if (!others++)
        {
            ControlRig::Panel more;
            more.name = More;
            build.Panel(more);
        }
        std::string name = entry.name;
        for (int number = 2; rig.FindParameter(name); ++number) name = entry.name + " " + std::to_string(number);
        build.Parameter(name, More, 0.f, 1.f);
        build.Morph(name, &entry);
    }
    // A mirror that was not made is none.
    for (auto& parameter : rig.parameters) if (!rig.FindParameter(parameter.mirror)) parameter.mirror.clear();
    rig.MarkConfigurationDirty();
    result.added = build.added;
    result.message = !build.added ? "The face controls are already there; nothing was added." :
        "Added " + Counted(rig.parameters.size() - parameters, "parameter") + " (" + std::to_string(others) + " of them plain sliders in '" + More + "'), " +
        Counted(rig.controls.size() - controls, "control") + " and " + Counted(rig.drivers.size() - drivers, "driver") + ".";
    return result;
}

Result BuildHands(ControlRig& rig, const Humanoid::Mapping* mapping)
{
    using namespace Humanoid;
    Result result;
    Frame frame;
    if (!Read(rig, mapping, frame) || !frame.mapping.HasAssignments())
    { result.message = "No humanoid was found in the model's bones. Set the humanoid mapping in the Animation Editor first."; return result; }
    struct Finger { const char* name; Names names; float curl[3]; float spread; };
    // How far each joint turns in a fist, and how far a finger goes to the side.
    static const Finger fingers[]
    {
        { "Thumb", { "thumb", u8"親指" }, { 20.f, 35.f, 55.f }, 14.f },
        { "Index", { "index", u8"人指", u8"人差指" }, { 75.f, 95.f, 60.f }, 12.f },
        { "Middle", { "middle", u8"中指" }, { 80.f, 100.f, 60.f }, 0.f },
        { "Ring", { "ring", u8"薬指" }, { 82.f, 100.f, 60.f }, -10.f },
        { "Little", { "pinky", "little", u8"小指" }, { 85.f, 95.f, 60.f }, -20.f },
    };
    Builder build { rig };
    const size_t drivers = rig.drivers.size(), parameters = rig.parameters.size();
    size_t found = 0;
    // Whether the model's axes are those of a right hand decides where the palm is.
    const float turned = glm::dot(glm::cross(frame.left, frame.forward), frame.up) > 0.f ? 1.f : -1.f;
    for (const bool left : { true, false })
    {
        const std::string side = left ? " L" : " R";
        const auto* hand = frame.Bone(left ? LeftHand : RightHand);
        if (!hand) continue;
        std::vector<Object*> chains[5];
        for (auto* node : frame.nodes)
        {
            bool below = false;
            for (const auto* parent = node ? node->Parent : nullptr; parent && !below; parent = parent->Parent) below = parent == hand;
            if (!below) continue;
            const auto name = Split(node->name);
            const auto has = [&](const char* part) { return name.base.find(part) != std::string::npos; };
            // Bones of the palm, helpers and IK targets are no joints of a finger.
            if (has("meta") || has("carpal") || has("twist") || has("ik") || has("base") || has("helper")) continue;
            for (size_t i = 0; i < 5; ++i)
                if (std::any_of(fingers[i].names.begin(), fingers[i].names.end(), has)) { chains[i].push_back(node); break; }
        }
        const auto depth = [](const Object* node) { int depth = 0; for (; node; node = node->Parent) ++depth; return depth; };
        for (auto& chain : chains)
        {
            std::stable_sort(chain.begin(), chain.end(), [&](const auto* a, const auto* b) { return depth(a) < depth(b); });
            // One bone below the other: a second model's worth of bones is another chain.
            for (size_t i = 1; i < chain.size();) if (chain[i]->Parent == chain[i - 1] || depth(chain[i]) > depth(chain[i - 1])) ++i; else chain.erase(chain.begin() + i);
        }
        const auto* firstFinger = !chains[1].empty() ? &chains[1] : &chains[2];
        const auto* lastFinger = !chains[4].empty() ? &chains[4] : !chains[3].empty() ? &chains[3] : &chains[2];
        if (firstFinger->empty() || lastFinger->empty() || firstFinger == lastFinger) continue;
        const glm::vec3 across = frame.Place(firstFinger->front()) - frame.Place(lastFinger->front());
        const auto& middle = chains[2].empty() ? *firstFinger : chains[2];
        const glm::vec3 along = frame.Place(middle.back()) - frame.Place(hand);
        glm::vec3 palm = glm::cross(along, across) * (left ? -turned : turned);
        if (glm::length(palm) < 1e-8f) continue;
        palm = glm::normalize(palm);
        const glm::vec3 toThumb = glm::normalize(across);
        ++found;

        const std::string panelName = std::string(left ? "Left" : "Right") + " Hand";
        ControlRig::Panel board;
        board.name = panelName;
        board.floating = true;
        board.extent = glm::vec3(1.05f, .72f, 0.f);
        board.size = frame.head * .55f;
        board.anchor.bone = hand->name;
        board.anchor.offset = (left ? frame.left : -frame.left) * (frame.head * 1.1f);
        board.anchor.rotation = Degrees(frame.Facing());
        board.color = left ? LeftColor : RightColor;
        build.Panel(board);
        const glm::vec3 color = left ? LeftColor : RightColor;
        const std::string curl = "Curl" + side, spread = "Spread" + side, other = left ? " R" : " L";
        const bool curls = build.Parameter(curl, panelName.c_str(), -.2f, 1.f, "Curl" + other);
        const bool spreads = build.Parameter(spread, panelName.c_str(), -1.f, 1.f, "Spread" + other);
        // The thumb lies towards the other hand, as when one looks at the backs of both.
        const float inner = (left ? -1.f : 1.f) * frame.leftSide;
        for (size_t i = 0; i < 5; ++i)
        {
            const auto& chain = chains[i];
            if (chain.empty()) continue;
            const std::string name = fingers[i].name + side;
            const bool own = build.Parameter(name, panelName.c_str(), -1.f, 1.f, fingers[i].name + other);
            glm::vec3 direction = along;
            for (size_t joint = 0; joint < std::min<size_t>(chain.size(), 3); ++joint)
            {
                if (joint + 1 < chain.size())
                    if (const glm::vec3 step = frame.Place(chain[joint + 1]) - frame.Place(chain[joint]); glm::length(step) > 1e-6f) direction = step;
                // Fingers close onto the palm, the thumb across it.
                const glm::vec3 towards = i ? palm : palm * .6f - toThumb;
                const glm::vec3 axis = glm::cross(direction, towards);
                if (glm::length(axis) < 1e-8f) continue;
                if (own) build.Turn(name, *chain[joint], glm::normalize(axis), fingers[i].curl[joint]);
                if (curls) build.Turn(curl, *chain[joint], glm::normalize(axis), fingers[i].curl[joint]);
                if (!joint && spreads && fingers[i].spread != 0.f)
                    if (const glm::vec3 around = glm::cross(direction, toThumb); glm::length(around) > 1e-8f)
                        build.Turn(spread, *chain[joint], glm::normalize(around), fingers[i].spread);
            }
            if (own) build.OnBoard(name, ControlShape::Circle, { inner * (.55f - .3f * static_cast<float>(i)), .18f }, { 0.f, .3f }, .07f, "", name, color, true, false, panelName.c_str());
        }
        if (curls) build.OnBoard(curl, ControlShape::Square, { -inner * .88f, .18f }, { 0.f, .3f }, .09f, "", curl, MiddleColor, true, false, panelName.c_str());
        if (spreads) build.OnBoard(spread, ControlShape::ArrowsX, { 0.f, -.42f }, { .5f, 0.f }, .1f, spread, "", MiddleColor, false, false, panelName.c_str());
    }
    if (!found) { result.message = "No finger bones were found below the hands (named like 'Index' or 'Pinky')."; return result; }
    result.found = true;
    for (auto& parameter : rig.parameters) if (!rig.FindParameter(parameter.mirror)) parameter.mirror.clear();
    rig.MarkConfigurationDirty();
    result.added = build.added;
    result.message = !build.added ? "The hand controls are already there; nothing was added." :
        "Added " + Counted(rig.parameters.size() - parameters, "parameter") + " and " + Counted(rig.drivers.size() - drivers, "driver") + " for " + Counted(found, "hand") + ".";
    return result;
}

Result BuildBody(ControlRig& rig, const Humanoid::Mapping* mapping)
{
    using namespace Humanoid;
    Result result;
    Frame frame;
    if (!Read(rig, mapping, frame) || !frame.mapping.HasAssignments())
    { result.message = "No humanoid was found in the model's bones. Set the humanoid mapping in the Animation Editor first."; return result; }
    result.found = true;
    Builder build { rig };
    const glm::mat3 facing = frame.Facing(), flat(frame.across, frame.forward, frame.up);
    ControlRig::Panel panel;
    panel.name = Body;
    build.Panel(panel);
    const auto add = [&](Object* bone, const std::string& name, ControlShape shape, float size, const glm::mat3& basis, const glm::vec3& offset, const glm::vec3& color)
    {
        if (!bone) return;
        ControlRig::Control control;
        control.name = name;
        control.panel = Body;
        control.kind = ControlRig::ControlKind::Bone;
        control.shape = shape;
        control.size = size * frame.head;
        control.color = color;
        control.anchor.offset = offset * frame.head;
        control.anchor.rotation = Degrees(basis);
        control.anchor.followRotation = true;
        rig.Attach(control.anchor, bone->name);
        build.Control(std::move(control));
    };
    // A ring around a limb: its plane faces along the bone.
    const auto around = [&](Role from, Role to)
    {
        const auto* first = frame.Bone(from);
        const auto* second = frame.Bone(to);
        glm::vec3 along = first && second ? frame.Place(second) - frame.Place(first) : frame.up;
        along = glm::length(along) > 1e-6f ? glm::normalize(along) : frame.up;
        const glm::vec3 helper = std::abs(glm::dot(along, frame.forward)) < .9f ? frame.forward : frame.up;
        const glm::vec3 x = glm::normalize(glm::cross(helper, along));
        return glm::mat3(x, glm::cross(along, x), along);
    };
    const glm::vec3 none(0.f);
    add(frame.Bone(Root), "Root", ControlShape::Arrows, 1.6f, flat, none, MiddleColor);
    add(frame.Bone(Pelvis), "Hips", ControlShape::Square, 1.05f, flat, none, MiddleColor);
    add(frame.Bone(Spine), "Spine", ControlShape::Circle, .85f, flat, none, MiddleColor);
    add(frame.Bone(Chest), "Chest", ControlShape::Circle, .95f, flat, none, MiddleColor);
    add(frame.Bone(UpperChest), "Upper Chest", ControlShape::Circle, 1.f, flat, none, MiddleColor);
    add(frame.Bone(Neck), "Neck", ControlShape::Circle, .45f, flat, none, MiddleColor);
    add(frame.headBone, "Head", ControlShape::Head, .8f, facing, frame.up * .5f, MiddleColor);
    for (const bool left : { true, false })
    {
        const std::string side = left ? " L" : " R";
        const glm::vec3 color = left ? LeftColor : RightColor;
        const size_t arm = left ? LeftShoulder : RightShoulder, leg = left ? LeftThigh : RightThigh;
        const auto role = [](size_t index) { return static_cast<Role>(index); };
        add(frame.Bone(role(arm)), "Shoulder" + side, ControlShape::ArrowsY, .25f, facing, frame.up * .45f, color);
        add(frame.Bone(role(arm + 1)), "Upper Arm" + side, ControlShape::Circle, .42f, around(role(arm + 1), role(arm + 2)), none, color);
        add(frame.Bone(role(arm + 2)), "Elbow" + side, ControlShape::Circle, .34f, around(role(arm + 2), role(arm + 3)), none, color);
        add(frame.Bone(role(arm + 3)), "Hand" + side, ControlShape::Cube, .3f, around(role(arm + 2), role(arm + 3)), none, color);
        add(frame.Bone(role(leg)), "Thigh" + side, ControlShape::Circle, .55f, around(role(leg), role(leg + 1)), none, color);
        add(frame.Bone(role(leg + 1)), "Knee" + side, ControlShape::Circle, .42f, around(role(leg + 1), role(leg + 2)), none, color);
        add(frame.Bone(role(leg + 2)), "Foot" + side, ControlShape::Square, .45f, flat, frame.forward * .3f, color);
        add(frame.Bone(role(leg + 3)), "Toes" + side, ControlShape::Square, .28f, flat, frame.forward * .15f, color);
        // In front of the face, where they can be picked.
        add(left ? frame.leftEye : frame.rightEye, "Eye" + side, ControlShape::Circle, .11f, facing, frame.forward * .9f, color);
    }
    rig.MarkConfigurationDirty();
    result.added = build.added;
    result.message = build.added ? "Added " + Counted(build.added, "bone control") + " in the panel '" + Body + "'." :
        "The body controls are already there; nothing was added.";
    return result;
}
}
