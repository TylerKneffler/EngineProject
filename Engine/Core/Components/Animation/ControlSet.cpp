#include "Core/Components/Animation/ControlSet.h"
#include "Core/Components/Animation/AnimationBone.h"
#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/ControlRigParts.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Animation/RigConstraints.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Components/Animation/SkinnedMesh.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Inspection/ComponentInspector.h"
#include "Core/Model/Animation/DeformBones.h"
#include "Core/Model/Animation/RigAsset.h"
#include "Core/Model/AssetShelf.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <unordered_map>
#include <unordered_set>

namespace Engine::Components::ControlSets
{
namespace
{
using Engine::Core::Object;
using Engine::Serialization::JsonValue;
using ControlRigBuilder::MorphName;
using ControlRigBuilder::Side;
using ControlRigBuilder::Split;
using Engine::Model::RigTypes::Matches;
namespace Parts = ControlRigBuilder::Parts;
namespace Humanoid = Engine::Model::HumanoidRig;
namespace fs = std::filesystem;
using Parts::Counted;

std::string Lower(std::string text)
{
    for (char& c : text) if (static_cast<unsigned char>(c) < 0x80) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}
std::string Suffix(Side side) { return side == Side::Left ? " L" : side == Side::Right ? " R" : ""; }
glm::vec3 SideColor(Side side) { return side == Side::Left ? Parts::LeftColor : side == Side::Right ? Parts::RightColor : Parts::MiddleColor; }
float Number(const JsonValue& value, float otherwise) { return value.IsNumber() ? value.AsFloat() : otherwise; }
glm::vec3 Vector(const JsonValue& value, const glm::vec3& otherwise = glm::vec3(0.f))
{
    glm::vec3 result = otherwise;
    for (size_t i = 0; i < std::min<size_t>(value.ArraySize(), 3); ++i) result[static_cast<int>(i)] = value.ArrayAt(i).AsFloat();
    return result;
}
template<class Visit> void Each(const JsonValue& list, const Visit& visit) { for (size_t i = 0; i < list.ArraySize(); ++i) visit(list.ArrayAt(i)); }
// A text, or a list of them: the first that is there counts.
std::vector<std::string> Texts(const JsonValue& value)
{
    std::vector<std::string> texts;
    if (value.IsString()) texts.push_back(value.AsString());
    Each(value, [&](const JsonValue& item) { if (item.IsString()) texts.push_back(item.AsString()); });
    return texts;
}
std::vector<std::string> SplitAt(const std::string& text, char mark)
{
    std::vector<std::string> parts;
    for (size_t start = 0; start <= text.size();)
    {
        const size_t end = std::min(text.find(mark, start), text.size());
        parts.push_back(text.substr(start, end - start));
        start = end + 1;
    }
    return parts;
}
// "eye.L" is the left one, wherever it is asked for.
std::pair<std::string, Side> Named(const std::string& name, Side side)
{
    if (name.size() > 2 && name[name.size() - 2] == '.' && (name.back() == 'L' || name.back() == 'R'))
        return { name.substr(0, name.size() - 2), name.back() == 'L' ? Side::Left : Side::Right };
    return { name, side };
}
glm::vec3 Degrees(const glm::mat3& basis) { return glm::degrees(glm::eulerAngles(glm::normalize(glm::quat_cast(basis)))); }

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

// ---- The model: its bones by name and role, which way it stands and how big it is. ----
struct Frame
{
    glm::vec3 up { 0.f, 1.f, 0.f }, left { 1.f, 0.f, 0.f }, forward { 0.f, 0.f, 1.f };
    // Whoever faces the model has this on the right, and there or on the other
    // side the model's left: files made for right-handed worlds come out mirrored.
    glm::vec3 across { -1.f, 0.f, 0.f };
    float leftSide = -1.f;
    float unit = .2f;           // a head's height; other bodies have one of their size
    struct Bone { Object* object = nullptr; glm::vec3 place { 0.f }; MorphName name; bool joint = false, usable = false; };
    std::vector<Bone> bones;
    Engine::Model::RigTypes::Body body; // what it is: a human body, or one of a rig type
    Object* head = nullptr;
    Object* leftEye = nullptr;
    Object* rightEye = nullptr;

    // Axes that whoever faces the model sees as right, up and away.
    glm::mat3 Facing() const { return glm::mat3(across, up, -forward); }
    glm::mat3 Flat() const { return glm::mat3(across, forward, up); }
    // A ring around a limb: its plane faces along the bone.
    glm::mat3 Around(glm::vec3 along) const
    {
        along = glm::length(along) > 1e-6f ? glm::normalize(along) : up;
        const glm::vec3 helper = std::abs(glm::dot(along, forward)) < .9f ? forward : up;
        const glm::vec3 x = glm::normalize(glm::cross(helper, along));
        return glm::mat3(x, glm::cross(along, x), along);
    }
    // Written for the left side; the other mirrors it.
    float Sideways(float x, Side side) const { return side == Side::None ? x : (side == Side::Left ? x : -x) * leftSide; }
    glm::vec3 Offset(const glm::vec3& at, Side side) const { return across * Sideways(at.x, side) + up * at.y + forward * at.z; }

    Object* Role(size_t role) const
    {
        return Node(body.mapping.bones[role]);
    }
    Object* Node(int index) const
    {
        return index >= 0 && index < static_cast<int>(bones.size()) ? bones[index].object : nullptr;
    }
    glm::vec3 Place(const Object* bone) const
    {
        const auto found = std::find_if(bones.begin(), bones.end(), [&](const auto& item) { return item.object == bone; });
        return found == bones.end() ? glm::vec3(0.f) : found->place;
    }
    // "@hand" is a part of the body, by its rig type; everything else is a name.
    Object* Find(const std::string& text, Side wanted) const
    {
        const auto [name, side] = Named(text, wanted);
        if (name.empty()) return nullptr;
        if (name[0] != '@')
        {
            for (const auto& bone : bones) if (bone.usable && bone.name.side == side && Matches(bone.name.base, name)) return bone.object;
            return nullptr;
        }
        if (auto* part = Node(body.Find(name.substr(1) + (side == Side::Left ? ".L" : side == Side::Right ? ".R" : "")))) return part;
        if (name == "@head") return head;
        if (name == "@eye") return side == Side::Left ? leftEye : side == Side::Right ? rightEye : nullptr;
        const std::string key = (side == Side::Left ? "l" : side == Side::Right ? "r" : "") + name.substr(1);
        for (size_t role = 0; role < Humanoid::Count; ++role) if (key == Humanoid::Keys[role]) return Role(role);
        return nullptr;
    }
    Object* First(const JsonValue& names, Side side) const
    {
        for (const auto& name : Texts(names)) if (auto* bone = Find(name, side)) return bone;
        return nullptr;
    }
    // "@eye.L+@eye.R": those of them that are there; the first of the list that has one.
    std::vector<Object*> Group(const JsonValue& names, Side side) const
    {
        std::vector<Object*> found;
        for (const auto& together : Texts(names))
        {
            for (const auto& name : SplitAt(together, '+')) if (auto* bone = Find(name, side)) found.push_back(bone);
            if (!found.empty()) break;
        }
        return found;
    }
};

// What the model's saved rig says about its body. Its file is looked at once a second.
Mapping StoredMapping(const Object& owner)
{
    struct Saved { std::chrono::steady_clock::time_point checked {}; fs::file_time_type written {}; Mapping mapping; };
    static std::unordered_map<std::string, Saved> known;
    for (const auto* skeleton : owner.GetComponentsInChildren<Skeleton>(true))
    {
        if (skeleton->rigPath.empty()) continue;
        const std::string path = Mesh::ResolveFilePath(skeleton->rigPath);
        auto& saved = known[path + "#" + std::to_string(skeleton->skinIndex)];
        if (const auto now = std::chrono::steady_clock::now(); now - saved.checked > std::chrono::seconds(1))
        {
            saved.checked = now;
            std::error_code missing;
            if (const auto written = fs::last_write_time(path, missing); !missing && written != saved.written)
            {
                saved.written = written;
                const auto rig = Engine::Model::RigAsset::Load(path, skeleton->skinIndex);
                saved.mapping = rig ? rig->humanoid : Mapping();
            }
        }
        if (saved.mapping.HasAssignments() || !saved.mapping.type.empty()) return saved.mapping;
    }
    return {};
}

// The nodes where the mesh was bound to them: feet on the ground, whatever pose the model is in.
std::vector<Humanoid::Node> BindPose(const Object& owner, std::vector<Humanoid::Node> nodes, const glm::mat4& toModel)
{
    std::vector<char> known(nodes.size(), 0);
    for (const auto* skeleton : owner.GetComponentsInChildren<Skeleton>(true))
    {
        const auto& joints = skeleton->ResolveJoints();
        const auto isJoint = [&](const Object* object) { return object && std::find(joints.begin(), joints.end(), object) != joints.end(); };
        // The joint above all others moves least; where it is says where the bound mesh is.
        size_t top = 0;
        while (top < joints.size() && (!joints[top] || isJoint(joints[top]->Parent))) ++top;
        if (top >= std::min(joints.size(), skeleton->inverseBindMatrices.size())) continue;
        const glm::mat4 placed = toModel * joints[top]->transform.GetWorldMatrix() * skeleton->inverseBindMatrices[top];
        for (size_t i = 0; i < std::min(skeleton->jointNodes.size(), skeleton->inverseBindMatrices.size()); ++i)
        {
            const unsigned node = skeleton->jointNodes[i];
            if (node >= nodes.size() || known[node]) continue;
            const glm::vec3 place(placed * glm::inverse(skeleton->inverseBindMatrices[i])[3]);
            if (!std::isfinite(place.x) || !std::isfinite(place.y) || !std::isfinite(place.z)) continue;
            nodes[node].position = place;
            known[node] = 1;
        }
    }
    return nodes;
}

bool Read(const Object& owner, const Mapping* given, Frame& frame)
{
    const auto* model = owner.GetComponent<Model>();
    if (!model) return false;
    const auto objects = model->ResolveNodes();
    if (objects.empty()) return false;
    const glm::mat4 toModel = glm::inverse(owner.transform.GetWorldMatrix());
    const bool marked = std::any_of(objects.begin(), objects.end(), [](const Object* node) { return node && node->GetComponent<AnimationBone>(); });
    // Rigify's rigs have controls and helpers with the names of the bones; what turns
    // them turned the mesh through constraints, which files do not have.
    const bool helpers = std::any_of(objects.begin(), objects.end(),
        [](const Object* node) { return node && Engine::Model::DeformBones::IsDeformBone(node->name); });
    const auto moving = helpers ? MovingBones(owner, *model) : std::unordered_set<const Object*>();
    std::vector<Humanoid::Node> nodes;
    glm::vec3 minimum(1e9f), maximum(-1e9f);
    for (auto* object : objects)
    {
        Frame::Bone bone;
        Humanoid::Node node;
        bone.object = object;
        bone.joint = node.joint = object && (!marked || object->GetComponent<AnimationBone>());
        if (object)
        {
            bone.place = node.position = glm::vec3(toModel * object->transform.GetWorldMatrix()[3]);
            node.name = object->name;
            bone.name = Split(object->name);
            bone.usable = !helpers || Engine::Model::DeformBones::IsDeformBone(object->name) || moving.count(object) != 0;
            const auto parent = std::find(objects.begin(), objects.end(), object->Parent);
            if (object->Parent && parent != objects.end()) node.parent = static_cast<int>(parent - objects.begin());
            if (bone.joint) { minimum = glm::min(minimum, bone.place); maximum = glm::max(maximum, bone.place); }
        }
        frame.bones.push_back(std::move(bone));
        nodes.push_back(std::move(node));
    }
    using namespace Humanoid;
    const auto rest = BindPose(owner, nodes, toModel);
    const auto& body = frame.body = Engine::Model::RigTypes::Read(nodes, given ? *given : StoredMapping(owner), &rest);
    const auto& mapping = body.mapping;

    for (const auto& bone : frame.bones)
    {
        if (!bone.usable) continue;
        const auto& [base, side] = bone.name;
        const auto has = [&base = base](const char* part) { return base.find(part) != std::string::npos; };
        if (!frame.head && (base == "head" || Matches(base, "*headbone") || base == u8"頭")) frame.head = bone.object;
        if ((Matches(base, "*eye") || Matches(base, "*eyebone") || Matches(base, "*eyeball") || base == u8"目") &&
            !has("brow") && !has("lid") && !has("ik") && !has("target"))
        {
            if (side == Side::Left && !frame.leftEye) frame.leftEye = bone.object;
            if (side == Side::Right && !frame.rightEye) frame.rightEye = bone.object;
        }
    }
    if (auto* head = frame.Role(Head)) frame.head = head;
    if (auto* head = frame.Node(body.Find("head"))) frame.head = head;
    if (body.oriented) { frame.left = body.left; frame.up = body.up; }
    else if (mapping.HasAssignments())
    {
        const int up = std::clamp(mapping.upAxis, 0, 2), ahead = std::clamp(mapping.forwardAxis, 0, 2);
        frame.up = glm::vec3(0.f);
        frame.up[up] = 1.f;
        if (ahead != up)
        {
            frame.left = glm::vec3(0.f);
            frame.left[3 - up - ahead] = mapping.leftPositive ? 1.f : -1.f;
        }
    }
    else if (frame.leftEye && frame.rightEye && std::abs(frame.Place(frame.leftEye).x - frame.Place(frame.rightEye).x) > 1e-5f)
        frame.left.x = frame.Place(frame.leftEye).x > frame.Place(frame.rightEye).x ? 1.f : -1.f;
    frame.forward = glm::cross(frame.left, frame.up);
    // Toes lie ahead of the foot and eyes ahead of the head, however the model was made.
    float ahead = 0.f;
    for (const auto& [from, to] : { std::pair<Object*, Object*>{ frame.Role(LeftFoot), frame.Role(LeftToe) },
        { frame.Role(RightFoot), frame.Role(RightToe) }, { frame.head, frame.leftEye }, { frame.head, frame.rightEye } })
        if (from && to)
        {
            const glm::vec3 step = frame.Place(to) - frame.Place(from);
            if (glm::length(step) > 1e-5f) ahead += glm::dot(glm::normalize(step), frame.forward);
        }
    if (body.oriented) frame.forward = body.forward;
    else if (ahead < -.25f) frame.forward = -frame.forward;
    frame.across = glm::cross(frame.forward, frame.up);
    frame.leftSide = glm::dot(frame.left, frame.across) > 0.f ? 1.f : -1.f;
    // People are seven and a half heads tall; the head bone sits a head below the top.
    // What is longer than tall gets a unit from its length.
    float tall = glm::dot(maximum - minimum, frame.up) / 7.f;
    const auto* foot = frame.Role(LeftFoot);
    if (frame.head && foot) tall = std::abs(glm::dot(frame.Place(frame.head) - frame.Place(foot), frame.up)) / 6.3f;
    else if (!mapping.HasAssignments())
        for (int axis = 0; axis < 3; ++axis) tall = std::max(tall, (maximum[axis] - minimum[axis]) / 14.f);
    // Stylised heads are bigger: eyes sit near the middle.
    if (frame.head && frame.leftEye)
        tall = std::max(tall, std::abs(glm::dot(frame.Place(frame.leftEye) - frame.Place(frame.head), frame.up)) * 1.8f);
    if (tall > 1e-4f) frame.unit = tall;
    return true;
}

struct Morphs
{
    struct Entry { std::string name; MorphName split; bool used = false; };
    std::vector<Entry> entries;
    Entry* Find(const std::string& text, Side wanted)
    {
        const auto [name, side] = Named(text, wanted);
        for (auto& entry : entries) if (!entry.used && entry.split.side == side && Matches(entry.split.base, name)) return &entry;
        return nullptr;
    }
    // A pair; a lone name beside a right one is the left (MMD's winks).
    std::pair<Entry*, Entry*> Pair(const JsonValue& names)
    {
        for (const auto& name : Texts(names))
        {
            auto* right = Find(name, Side::Right);
            auto* left = Find(name, Side::Left);
            if (right && !left) left = Find(name, Side::None);
            if (left && right) return { left, right };
        }
        return {};
    }
    // "eyelookout.L+eyelookin.R": all of them or none.
    std::vector<Entry*> Together(const std::string& names)
    {
        std::vector<Entry*> found;
        for (const auto& name : SplitAt(names, '+'))
        {
            auto* entry = Find(name, Side::None);
            if (!entry) return {};
            found.push_back(entry);
        }
        return found;
    }
    std::vector<Entry*> First(const JsonValue& names)
    {
        for (const auto& name : Texts(names)) if (auto found = Together(name); !found.empty()) return found;
        return {};
    }
};

// ---- A set, worked out for one model. ----
struct Maker
{
    const Set& set;
    const JsonValue& data;
    const Frame& frame;
    ControlRig& rig;
    Parts::Builder build;
    Morphs morphs;
    size_t others = 0;
    // The bones a chain turns for a parameter, by its full name.
    struct Turned { Object* bone; glm::vec3 axis; float degrees; };
    std::unordered_map<std::string, std::vector<Turned>> chained;
    struct Made { bool single = false, sides = false, flips = false; };
    std::unordered_map<std::string, Made> made;

    Maker(const Set& set, const Frame& frame, ControlRig& rig) : set(set), data(set.data), frame(frame), rig(rig), build { rig }
    {
        std::unordered_set<std::string> driven;
        for (const auto& driver : rig.drivers) if (driver.kind == ControlRig::DriverTarget::Morph) driven.insert(driver.target);
        for (const auto& name : rig.MorphNames()) morphs.entries.push_back({ name, Split(name), driven.count(name) != 0 });
    }

    static std::string PanelName(std::string name, Side side)
    {
        if (const size_t at = name.find("{Side}"); at != std::string::npos) name.replace(at, 6, side == Side::Right ? "Right" : "Left");
        return name;
    }
    glm::vec3 Color(const JsonValue& entry, Side side) const
    {
        const auto& color = entry["color"];
        return color.IsArray() ? Vector(color) : SideColor(color.IsString() && color.AsString() == "middle" ? Side::None : side);
    }
    // The panel's name; makes it when it is used first.
    std::string Panel(const std::string& wanted, Side side)
    {
        const std::string name = PanelName(wanted, side);
        if (name.empty() || rig.FindPanel(name)) return name;
        ControlRig::Panel panel;
        panel.name = name;
        Each(data["panels"], [&](const JsonValue& entry)
        {
            if (entry["name"].AsString() != wanted || !entry["board"].AsBool()) return;
            // A board for both sides is made for the first control that lies on it, which can be one of a side.
            const Side own = entry["sides"].AsBool() ? side : Side::None;
            const auto* bone = frame.First(entry["bone"], own);
            panel.floating = true;
            panel.extent = Vector(entry["extent"], glm::vec3(1.f, 1.f, 0.f));
            panel.size = Number(entry["size"], 1.f) * frame.unit;
            panel.anchor.bone = bone ? bone->name : std::string();
            panel.anchor.offset = frame.Offset(Vector(entry["offset"]) * frame.unit, own);
            panel.anchor.rotation = Degrees(frame.Facing());
            if (own != Side::None || entry.Has("color")) panel.color = Color(entry, own);
        });
        build.Panel(std::move(panel));
        return name;
    }

    void Drive(const std::string& parameter, const std::vector<Morphs::Entry*>& targets, bool up)
    {
        for (auto* morph : targets)
        {
            morph->used = true;
            ControlRig::Driver driver;
            driver.parameter = parameter;
            driver.target = morph->name;
            if (!up) driver.keys = { { -1.f, 1.f }, { 0.f, 0.f } };
            rig.drivers.push_back(std::move(driver));
        }
    }
    // A direction of the model, or a mix of some.
    glm::vec3 Direction(const JsonValue& value, Side side, const glm::vec3& palm = glm::vec3(0.f), const glm::vec3& thumb = glm::vec3(0.f)) const
    {
        const auto word = [&](const std::string& name) -> glm::vec3
        {
            return name == "up" ? frame.up : name == "down" ? -frame.up : name == "left" ? frame.left : name == "right" ? -frame.left :
                name == "forward" ? frame.forward : name == "back" ? -frame.forward : name == "palm" ? palm : name == "thumb" ? thumb :
                name == "out" ? (side == Side::Right ? -frame.left : frame.left) : glm::vec3(0.f);
        };
        if (value.IsString()) return word(value.AsString());
        glm::vec3 mixed(0.f);
        for (size_t i = 0; i < value.ObjectSize(); ++i) mixed += word(value.ObjectKey(i)) * value.ObjectValue(i).AsFloat();
        return mixed;
    }

    // ---- Chains: fingers, tails, ears, tentacles. ----
    void Chain(const JsonValue& entry, Side side)
    {
        const auto* below = entry.Has("below") ? frame.First(entry["below"], side) : nullptr;
        if (entry.Has("below") && !below) return;
        const auto skip = Texts(entry["skip"]);
        const auto depth = [](const Object* node) { int depth = 0; for (; node; node = node->Parent) ++depth; return depth; };
        std::vector<std::pair<std::string, std::vector<Object*>>> chains;
        Each(entry["links"], [&](const JsonValue& link) { chains.emplace_back(link["name"].AsString(), std::vector<Object*>()); });
        for (const auto& bone : frame.bones)
        {
            if (!bone.object) continue;
            if (below)
            {
                bool under = false;
                for (const auto* parent = bone.object->Parent; parent && !under; parent = parent->Parent) under = parent == below;
                if (!under) continue;
            }
            else if (!bone.usable || !bone.joint || (side != Side::None && bone.name.side != side)) continue;
            const auto named = [&](const std::string& pattern) { return Matches(bone.name.base, pattern); };
            if (std::any_of(skip.begin(), skip.end(), named)) continue;
            for (size_t i = 0; i < chains.size(); ++i)
                if (const auto names = Texts(entry["links"].ArrayAt(i)["bones"]); std::any_of(names.begin(), names.end(), named)) { chains[i].second.push_back(bone.object); break; }
        }
        for (auto& [name, chain] : chains)
        {
            std::stable_sort(chain.begin(), chain.end(), [&](const auto* a, const auto* b) { return depth(a) < depth(b); });
            // One bone below the other: a second model's worth of bones is another chain.
            for (size_t i = 1; i < chain.size();) if (chain[i]->Parent == chain[i - 1] || depth(chain[i]) > depth(chain[i - 1])) ++i; else chain.erase(chain.begin() + i);
        }
        glm::vec3 palm(0.f), thumb(0.f), along(0.f);
        if (const auto& hand = entry["palm"]; hand.IsObject())
        {
            const auto first = [&](const char* key) -> const std::vector<Object*>*
            {
                for (const auto& name : Texts(hand[key]))
                    for (const auto& [link, chain] : chains) if (link == name && !chain.empty()) return &chain;
                return nullptr;
            };
            const auto* from = first("last");
            const auto* to = first("first");
            const auto* middle = first("along");
            if (!from || !to || !middle || from == to || !below) return;
            const glm::vec3 across = frame.Place(to->front()) - frame.Place(from->front());
            along = frame.Place(middle->back()) - frame.Place(below);
            // Whether the model's axes are those of a right hand decides where the palm is.
            const float turned = glm::dot(glm::cross(frame.left, frame.forward), frame.up) > 0.f ? 1.f : -1.f;
            palm = glm::cross(along, across) * (side == Side::Left ? -turned : turned);
            if (glm::length(palm) < 1e-8f || glm::length(across) < 1e-8f) return;
            palm = glm::normalize(palm);
            thumb = glm::normalize(across);
        }
        for (size_t i = 0; i < chains.size(); ++i)
        {
            const auto& chain = chains[i].second;
            if (chain.empty()) continue;
            glm::vec3 direction = glm::length(along) > 0.f || !chain.front()->Parent ? along : frame.Place(chain.front()) - frame.Place(chain.front()->Parent);
            for (size_t joint = 0; joint < chain.size(); ++joint)
            {
                if (joint + 1 < chain.size())
                    if (const glm::vec3 step = frame.Place(chain[joint + 1]) - frame.Place(chain[joint]); glm::length(step) > 1e-6f) direction = step;
                Each(entry["links"].ArrayAt(i)["turns"], [&](const JsonValue& turn)
                {
                    // A list has the degrees of each joint; one number is shared by all of them.
                    const auto& degrees = turn["degrees"];
                    if (degrees.IsArray() && joint >= degrees.ArraySize()) return;
                    const float amount = degrees.IsArray() ? degrees.ArrayAt(joint).AsFloat() : degrees.AsFloat() / static_cast<float>(chain.size());
                    const glm::vec3 axis = glm::cross(direction, Direction(turn["toward"], side, palm, thumb));
                    if (glm::length(axis) >= 1e-8f) chained[turn["parameter"].AsString() + Suffix(side)].push_back({ chain[joint], glm::normalize(axis), amount });
                });
            }
        }
    }

    // How much of a bone's turn those take that follow it: MMD's eyes only a part of what their common bone turns.
    float Passed(const Object* bone) const
    {
        float passed = 1.f;
        if (const auto* constraints = rig.Owner->GetComponent<RigConstraints>())
            for (const auto& rule : constraints->appendRules)
                if (rule.rotation && rule.influence > .01f && rule.nodeIndex < frame.bones.size() && rule.sourceNodeIndex < frame.bones.size() &&
                    frame.bones[rule.sourceNodeIndex].object == bone)
                    passed = std::min(passed, rule.influence);
        return passed;
    }

    void Parameter(const JsonValue& entry)
    {
        const std::string name = entry["name"].AsString(), panel = entry["panel"].AsString();
        if (name.empty()) return;
        const auto add = [&](Side side, const glm::vec2& otherwise)
        {
            const auto& range = entry["range"];
            const float low = range.ArraySize() > 1 ? range.ArrayAt(0).AsFloat() : otherwise.x, high = range.ArraySize() > 1 ? range.ArrayAt(1).AsFloat() : otherwise.y;
            auto& item = made[name];
            (side == Side::None ? item.single : item.sides) = true;
            item.flips = entry["flips"].AsBool();
            const std::string full = name + Suffix(side);
            const std::string own = Panel(panel, side);
            if (!build.Parameter(full, own.c_str(), low, high, side == Side::None ? "" : name + Suffix(side == Side::Left ? Side::Right : Side::Left))) return false;
            rig.FindParameter(full)->mirrorFlips = item.flips;
            return true;
        };
        if (entry["sides"].AsBool())
        {
            const auto up = morphs.Pair(entry["up"]), down = morphs.Pair(entry["down"]);
            if (up.first || down.first)
            {
                for (const Side side : { Side::Left, Side::Right })
                {
                    const bool left = side == Side::Left;
                    if (!add(side, { down.first ? -1.f : 0.f, up.first ? 1.f : 0.f })) continue;
                    if (up.first) Drive(name + Suffix(side), { left ? up.first : up.second }, true);
                    if (down.first) Drive(name + Suffix(side), { left ? down.first : down.second }, false);
                }
                return;
            }
        }
        auto up = morphs.First(entry["up"]), down = morphs.First(entry["down"]);
        if (up.empty() && down.empty())
            Each(entry["both"], [&](const JsonValue& pair)
            {
                if (!up.empty() || pair.ArraySize() < 2) return;
                auto one = morphs.Together(pair.ArrayAt(0).AsString()), other = morphs.Together(pair.ArrayAt(1).AsString());
                if (!one.empty() && !other.empty()) { up = std::move(one); down = std::move(other); }
            });
        if (!up.empty() || !down.empty())
        {
            if (!add(Side::None, { down.empty() ? 0.f : -1.f, up.empty() ? 0.f : 1.f })) return;
            Drive(name, up, true);
            Drive(name, down, false);
            return;
        }
        for (const Side side : { Side::None, Side::Left, Side::Right })
        {
            if (const auto found = chained.find(name + Suffix(side)); found != chained.end() && add(side, { 0.f, 1.f }))
                for (const auto& turn : found->second) build.Turn(name + Suffix(side), *turn.bone, turn.axis, turn.degrees);
            const auto& turn = entry["turn"];
            if (!turn.IsObject() || (side != Side::None) != entry["sides"].AsBool()) continue;
            const auto bones = frame.Group(turn["bones"], side);
            const glm::vec3 axis = glm::cross(Direction(turn["from"], side), Direction(turn["to"], side));
            const auto& range = turn["range"];
            if (bones.empty() || glm::length(axis) < 1e-6f ||
                !add(side, range.ArraySize() > 1 ? glm::vec2(range.ArrayAt(0).AsFloat(), range.ArrayAt(1).AsFloat()) : glm::vec2(0.f, 1.f))) continue;
            // With a reach, bones that hand on only a part of their turn go farther, up to it.
            const float degrees = Number(turn["degrees"], 0.f), reach = Number(turn["reach"], 0.f);
            for (const auto* bone : bones) build.Turn(name + Suffix(side), *bone, axis, reach > 0.f ? std::min(degrees / Passed(bone), reach) : degrees);
        }
    }

    void Control(const JsonValue& entry)
    {
        const std::string x = entry["x"].IsString() ? entry["x"].AsString() : "", y = entry["y"].IsString() ? entry["y"].AsString() : "";
        const auto of = [&](const std::string& name) { const auto found = made.find(name); return found == made.end() ? Made() : found->second; };
        const Made across = of(x), along = of(y);
        const bool sided = across.sides || along.sides;
        if (!sided && !across.single && !along.single) return;
        for (const Side side : sided ? std::vector<Side>{ Side::Left, Side::Right } : std::vector<Side>{ Side::None })
        {
            const auto parameter = [&](const std::string& name, const Made& item)
            { return item.sides && sided ? name + Suffix(side) : item.single ? name : std::string(); };
            ControlRig::Control control;
            control.name = entry["name"].AsString() + Suffix(side);
            control.shape = ControlShapeFromName(entry["shape"].AsString());
            control.color = Color(entry, side);
            control.xParameter = parameter(x, across);
            control.yParameter = parameter(y, along);
            // A value to the character's left goes to the side where the viewer sees that.
            control.invertX = across.flips && frame.leftSide < 0.f;
            control.invertY = entry["down"].AsBool();
            control.size = Number(entry["size"], .1f);
            control.travel = entry["travel"].IsNumber() ? glm::vec3(glm::vec2(entry["travel"].AsFloat()), 0.f) : Vector(entry["travel"]);
            if (entry.Has("bone"))
            {
                const auto* bone = frame.First(entry["bone"], side);
                if (!bone) continue;
                glm::vec3 offset = Vector(entry["offset"]) * frame.unit;
                // As high as these bones, when all of them are there.
                if (const auto level = entry["level"].IsString() ? SplitAt(entry["level"].AsString(), '+') : std::vector<std::string>(); !level.empty())
                {
                    glm::vec3 middle(0.f);
                    size_t found = 0;
                    for (const auto& name : level) if (const auto* other = frame.Find(name, side)) { middle += frame.Place(other); ++found; }
                    if (found == level.size()) offset.y = glm::dot(middle / static_cast<float>(found) - frame.Place(bone), frame.up);
                }
                control.anchor.offset = frame.Offset(offset, side);
                control.anchor.rotation = Degrees(frame.Facing());
                control.anchor.followRotation = true;
                rig.Attach(control.anchor, bone->name);
                control.size *= frame.unit;
                control.travel *= frame.unit;
            }
            else
            {
                glm::vec3 place = Vector(entry["place"]);
                if (side == Side::None) place.x = Number(entry["middle"], place.x);
                control.anchor.offset = glm::vec3(frame.Sideways(place.x, side), place.y, 0.f);
            }
            control.panel = Panel(entry["panel"].AsString(), side);
            build.Control(std::move(control));
        }
    }

    // A shape on a bone, that picks it.
    void Shape(const JsonValue& entry, Object* bone, const std::string& name, Side side)
    {
        if (!bone) return;
        glm::vec3 along(0.f);
        if (entry.Has("from") && entry.Has("to"))
        {
            const auto* from = frame.Find(entry["from"].AsString(), side);
            const auto* to = frame.Find(entry["to"].AsString(), side);
            if (from && to) along = frame.Place(to) - frame.Place(from);
        }
        else
        {
            // To its longest child, else as its parent lies.
            const auto known = [&](const Object* object) { return std::any_of(frame.bones.begin(), frame.bones.end(), [&](const auto& item) { return item.object == object && item.joint; }); };
            for (const auto* child : bone->Children)
                if (const glm::vec3 step = child && known(child) ? frame.Place(child) - frame.Place(bone) : glm::vec3(0.f); glm::length(step) > glm::length(along)) along = step;
            if (glm::length(along) < 1e-6f && bone->Parent && known(bone->Parent)) along = (frame.Place(bone) - frame.Place(bone->Parent)) * .6f;
        }
        const std::string lies = entry["lies"].IsString() ? entry["lies"].AsString() : "around";
        ControlRig::Control control;
        control.name = name;
        control.panel = Panel(entry["panel"].AsString(), side);
        control.kind = ControlRig::ControlKind::Bone;
        control.shape = ControlShapeFromName(entry["shape"].AsString());
        control.color = Color(entry, side);
        control.size = entry.Has("length") ? std::clamp(entry["length"].AsFloat() * glm::length(along), frame.unit * .06f, frame.unit * 1.5f) : Number(entry["size"], .5f) * frame.unit;
        control.anchor.offset = frame.Offset(Vector(entry["offset"]) * frame.unit, side);
        control.anchor.rotation = Degrees(lies == "flat" ? frame.Flat() : lies == "facing" ? frame.Facing() : frame.Around(along));
        control.anchor.followRotation = true;
        rig.Attach(control.anchor, bone->name);
        build.Control(std::move(control));
    }
    void Bone(const JsonValue& entry)
    {
        if (!entry["each"].AsBool())
        {
            for (const Side side : entry["sides"].AsBool() ? std::vector<Side>{ Side::Left, Side::Right } : std::vector<Side>{ Side::None })
                Shape(entry, frame.First(entry["bone"], side), entry["name"].AsString() + Suffix(side), side);
            return;
        }
        const auto names = Texts(entry["bone"]);
        for (const auto& bone : frame.bones)
            if (bone.joint && bone.usable && std::any_of(names.begin(), names.end(), [&](const auto& name) { return Matches(bone.name.base, name); }))
                Shape(entry, bone.object, bone.object->name, bone.name.side);
    }

    void Others(const std::string& panel)
    {
        for (auto& entry : morphs.entries)
        {
            if (entry.used) continue;
            const std::string own = Panel(panel, Side::None);
            std::string name = entry.name;
            for (int number = 2; rig.FindParameter(name); ++number) name = entry.name + " " + std::to_string(number);
            build.Parameter(name, own.c_str(), 0.f, 1.f);
            Drive(name, { &entry }, true);
            ++others;
        }
    }

    // Parts of a rig as they are, from Save: those whose bones and morphs this model has.
    void Own(const JsonValue& saved)
    {
        ControlRig from;
        from.Deserialize(saved);
        const auto boneNames = rig.BoneNames(), morphNames = rig.MorphNames();
        const std::unordered_set<std::string> bones(boneNames.begin(), boneNames.end()), shapes(morphNames.begin(), morphNames.end());
        const auto there = [&](const ControlRig::Driver& driver)
        {
            return (driver.kind == ControlRig::DriverTarget::Morph ? shapes : bones).count(driver.target) != 0 &&
                (driver.source == ControlRig::DriverSource::Parameter || bones.count(driver.sourceBone) != 0);
        };
        std::unordered_set<std::string> added;
        const auto panel = [&](const std::string& name)
        {
            for (auto& item : from.panels)
                if (item.name == name && !rig.FindPanel(name))
                {
                    if (!bones.count(item.anchor.bone)) item.anchor.bone.clear();
                    build.Panel(item);
                }
        };
        for (auto& item : from.parameters)
        {
            if (!std::any_of(from.drivers.begin(), from.drivers.end(), [&](const auto& driver) { return (driver.parameter == item.name || driver.gate == item.name) && there(driver); })) continue;
            made[item.name].single = true;
            if (rig.FindParameter(item.name)) continue;
            panel(item.panel);
            rig.parameters.push_back(item);
            ++build.added;
            added.insert(item.name);
        }
        for (const auto& driver : from.drivers)
        {
            if (!there(driver)) continue;
            const bool angle = driver.source == ControlRig::DriverSource::BoneAngle;
            const auto same = [&](const ControlRig::Driver& other) { return other.source == driver.source && other.sourceBone == driver.sourceBone && other.target == driver.target && other.kind == driver.kind; };
            if (angle ? std::any_of(rig.drivers.begin(), rig.drivers.end(), same) : !added.count(driver.parameter)) continue;
            rig.drivers.push_back(driver);
            if (angle) ++build.added;
        }
        for (auto& item : from.controls)
        {
            if (!made.count(item.xParameter)) item.xParameter.clear();
            if (!made.count(item.yParameter)) item.yParameter.clear();
            if (item.kind == ControlRig::ControlKind::Bone ? !bones.count(item.anchor.bone) : item.xParameter.empty() && item.yParameter.empty()) continue;
            if (!bones.count(item.anchor.bone)) item.anchor.bone.clear();
            panel(item.panel);
            build.Control(item);
        }
        for (const auto& item : from.expressions)
            if (!rig.FindExpression(item.name) && std::all_of(item.values.begin(), item.values.end(), [&](const auto& value) { return rig.FindParameter(value.first); }))
            { rig.expressions.push_back(item); ++build.added; }
    }

    void Run(bool withOthers)
    {
        if (data.Has("type") && !frame.body.mapping.HasAssignments() && frame.body.parts.empty()) return;
        Each(data["chains"], [&](const JsonValue& entry)
        {
            for (const Side side : entry["sides"].AsBool() ? std::vector<Side>{ Side::Left, Side::Right } : std::vector<Side>{ Side::None }) Chain(entry, side);
        });
        Each(data["parameters"], [&](const JsonValue& entry) { Parameter(entry); });
        Each(data["controls"], [&](const JsonValue& entry) { Control(entry); });
        Each(data["bones"], [&](const JsonValue& entry) { Bone(entry); });
        if (data["rig"].IsObject()) Own(data["rig"]);
        if (withOthers && data["others"].IsObject()) Others(data["others"]["panel"].AsString());
    }
};

// Whether a set finds something, whatever the rig has already. Morphs that are only left
// over count for a set that asks for nothing else.
bool Finds(const Set& set, const Frame& frame, Object& owner)
{
    ControlRig nothing;
    nothing.Owner = &owner;
    Maker maker(set, frame, nothing);
    maker.Run(!set.data.Has("parameters"));
    nothing.Owner = nullptr;
    return maker.build.added != 0;
}

size_t MorphCount(const Object& object)
{
    size_t count = 0;
    if (const auto* mesh = object.GetComponent<Mesh>()) count += mesh->GetMorphTargets().size();
    for (const auto* child : object.Children) if (child) count += MorphCount(*child);
    return count;
}

Engine::Model::AssetShelf<Set>& Shelf() { static Engine::Model::AssetShelf<Set> shelf(Folder, Extension, Load); return shelf; }
}

SetPointer Load(const std::string& path, std::string& error)
{
    try
    {
        auto set = std::make_shared<Set>();
        set->data = Engine::Serialization::JsonParseFile(path);
        if (!set->data.IsObject()) throw std::runtime_error("it has no JSON object");
        set->path = fs::path(path).generic_string();
        set->name = set->data["name"].IsString() && !set->data["name"].AsString().empty() ? set->data["name"].AsString() : fs::path(path).stem().string();
        if (set->data["help"].IsString()) set->help = set->data["help"].AsString();
        return set;
    }
    catch (const std::exception& failure) { error = "The control set " + path + " cannot be read: " + failure.what() + "."; return nullptr; }
}

const std::vector<SetPointer>& All() { return Shelf().All(); }

SetPointer Find(const std::string& nameOrPath, std::string& error)
{
    for (const auto& set : All()) if (Lower(set->name) == Lower(nameOrPath)) return set;
    if (Lower(fs::path(nameOrPath).extension().string()) == Extension) return Load(Mesh::ResolveFilePath(nameOrPath), error);
    error = "There is no control set '" + nameOrPath + "'. There are:";
    for (const auto& set : All()) error += (set == All().front() ? " " : ", ") + set->name;
    error += ".";
    return nullptr;
}

namespace
{
// A component that brings such controls itself, as a LayeredCharacter does for its face.
bool Has(const Object& model, const std::vector<std::string>& components)
{
    return std::any_of(model.Components.begin(), model.Components.end(), [&](const auto* component)
        { return std::find(components.begin(), components.end(), component->GetTypeName()) != components.end(); });
}
// A set can be for rigs of one type, or of some.
bool OfType(const Set& set, const std::string& type)
{
    const auto types = Texts(set.data["type"]);
    return types.empty() || std::any_of(types.begin(), types.end(), [&](const auto& name) { return Lower(name) == Lower(type); });
}
}

std::vector<SetPointer> Fitting(Object& model, const Mapping* mapping)
{
    struct Entry { uint64_t structure = 0, version = 0; size_t morphs = 0; Humanoid::Mapping mapping; std::vector<SetPointer> sets; };
    static std::unordered_map<const Object*, Entry> known;
    const auto all = All();
    const uint64_t structure = model.GetScene() ? model.GetScene()->GetStructureRevision() : 0, version = Shelf().Version() + Engine::Model::RigTypes::Version();
    const size_t morphs = MorphCount(model);
    const Mapping own = mapping ? *mapping : StoredMapping(model);
    if (const auto found = known.find(&model); found != known.end() && found->second.structure == structure && found->second.version == version &&
        found->second.morphs == morphs && found->second.mapping.bones == own.bones && found->second.mapping.type == own.type) return found->second.sets;
    if (known.size() > 16) known.clear();
    Entry entry { structure, version, morphs, own, {} };
    if (Frame frame; Read(model, &own, frame))
        for (const auto& set : all)
            if (OfType(*set, frame.body.type) && !Has(model, Texts(set->data["without"])) && Finds(*set, frame, model)) entry.sets.push_back(set);
    return (known[&model] = std::move(entry)).sets;
}

Engine::Model::RigTypes::Body BodyOf(const Object& model, const Mapping* mapping)
{
    Frame frame;
    return Read(model, mapping, frame) ? std::move(frame.body) : Engine::Model::RigTypes::Body();
}

Result Add(ControlRig& rig, const Set& set, const Mapping* mapping)
{
    Result result;
    Frame frame;
    if (!rig.Owner || !Read(*rig.Owner, mapping, frame)) { result.message = "The object has no model with bones."; return result; }
    if (!Finds(set, frame, *rig.Owner))
    {
        result.message = set.data["missing"].IsString() ? set.data["missing"].AsString() : "The model has nothing that '" + set.name + "' looks for.";
        return result;
    }
    result.found = true;
    const size_t parameters = rig.parameters.size(), controls = rig.controls.size(), drivers = rig.drivers.size();
    Maker maker(set, frame, rig);
    maker.Run(true);
    // A mirror that was not made is none.
    for (auto& parameter : rig.parameters) if (!parameter.mirror.empty() && !rig.FindParameter(parameter.mirror)) parameter.mirror.clear();
    rig.MarkConfigurationDirty();
    result.added = maker.build.added;
    result.message = set.name + ": " + (!result.added ? std::string("everything is there already; nothing was added.") :
        "added " + Counted(rig.parameters.size() - parameters, "parameter") + (maker.others ? " (" + std::to_string(maker.others) + " of them plain sliders)" : "") + ", " +
        Counted(rig.controls.size() - controls, "control") + " and " + Counted(rig.drivers.size() - drivers, "driver") + ".");
    return result;
}

bool Save(const ControlRig& rig, const std::string& name, std::string& path, std::string& error)
{
    JsonValue all = rig.Serialize(), own = JsonValue::MakeObject(), data = JsonValue::MakeObject();
    // Properties of a rig from Blender belong to that rig.
    JsonValue parameters = JsonValue::MakeArray();
    Each(all["parameters"], [&](const JsonValue& entry) { if (!entry["rigProperty"].IsString() || entry["rigProperty"].AsString().empty()) parameters.Push(entry); });
    if (!parameters.ArraySize() && !all["controls"].ArraySize() && !all["drivers"].ArraySize()) { error = "The control rig has no parameters or controls of its own to save."; return false; }
    own.Set("parameters", std::move(parameters));
    for (const char* list : { "panels", "controls", "drivers", "expressions" }) if (all.Has(list)) own.Set(list, all[list]);
    std::string clean = name;
    clean.erase(std::remove_if(clean.begin(), clean.end(), [](char c) { return std::string("<>:\"/\\|?*").find(c) != std::string::npos || static_cast<unsigned char>(c) < 32; }), clean.end());
    if (clean.empty()) { error = "Give the set a name."; return false; }
    data.Set("name", JsonValue(clean)).Set("help", JsonValue("Saved from " + (rig.Owner ? rig.Owner->name : std::string("a control rig")) + ", for models with the same bone and morph names."))
        .Set("rig", std::move(own));
    const std::string project = Engine::Core::ComponentInspector::GetAssetDirectory();
    const fs::path folder = fs::path(project.empty() ? "Assets" : project) / Folder;
    std::error_code failure;
    fs::create_directories(folder, failure);
    const fs::path file = folder / (clean + Extension);
    if (fs::exists(file, failure)) { error = "There is a control set " + file.generic_string() + " already."; return false; }
    std::ofstream out(file, std::ios::binary);
    out << Engine::Serialization::JsonWrite(data) << "\n";
    out.close();
    if (!out) { error = "Could not write " + file.generic_string() + "."; return false; }
    path = file.generic_string();
    Shelf().Refresh();
    return true;
}
}
