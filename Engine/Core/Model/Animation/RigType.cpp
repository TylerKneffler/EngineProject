#include "Core/Model/Animation/RigType.h"
#include "Core/Components/Animation/ControlRigBuilder.h"
#include "Core/Model/Animation/DeformBones.h"
#include "Core/Model/AssetShelf.h"
#include "Core/Serialization/Json.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <stdexcept>

namespace Engine::Model::RigTypes
{
namespace
{
using Engine::Components::ControlRigBuilder::Side;
using Engine::Components::ControlRigBuilder::Split;
using Engine::Serialization::JsonValue;
using HumanoidRig::Mapping;
using HumanoidRig::Node;

std::string Lower(std::string text)
{
    for (char& c : text) if (static_cast<unsigned char>(c) < 0x80) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}
std::string Key(const std::string& label)
{
    std::string key = Lower(label);
    key.erase(std::remove(key.begin(), key.end(), ' '), key.end());
    return key;
}
std::vector<std::string> Texts(const JsonValue& value)
{
    std::vector<std::string> texts;
    if (value.IsString()) texts.push_back(value.AsString());
    for (size_t i = 0; i < value.ArraySize(); ++i) if (value.ArrayAt(i).IsString()) texts.push_back(value.ArrayAt(i).AsString());
    return texts;
}
AssetShelf<Type>& Shelf() { static AssetShelf<Type> shelf(Folder, Extension, Load); return shelf; }

// Two legs beside each other, from the body to the ground.
struct Legs { std::vector<int> positive, negative; float ahead = 0.f; };
struct Shape
{
    const std::vector<Node>& nodes;
    int up = 1, side = 0, ahead = 2;
    std::vector<char> joint;
    std::vector<int> parent;            // the next joint above
    std::vector<Legs> legs;             // the front ones first
    bool leftPositive = true, forwardPositive = true;
    float low = 0.f;

    float Height(int node) const { return nodes[node].position[up] - low; }
    explicit Shape(const std::vector<Node>& all, const Mapping& settings) : nodes(all), joint(all.size()), parent(all.size(), -1)
    {
        if (settings.upAxis >= 0 && settings.upAxis < 3 && settings.forwardAxis >= 0 && settings.forwardAxis < 3 && settings.upAxis != settings.forwardAxis)
        { up = settings.upAxis; ahead = settings.forwardAxis; side = 3 - up - ahead; }
        const int count = static_cast<int>(nodes.size());
        // Controls and helpers of Rigify's rigs lie where the bones are.
        const bool helpers = std::any_of(nodes.begin(), nodes.end(), [](const Node& node) { return node.joint && DeformBones::IsDeformBone(node.name); });
        glm::vec3 lowest(1e30f), highest(-1e30f);
        for (int i = 0; i < count; ++i)
        {
            joint[i] = nodes[i].joint && (!helpers || DeformBones::IsDeformBone(nodes[i].name));
            if (joint[i]) { lowest = glm::min(lowest, nodes[i].position); highest = glm::max(highest, nodes[i].position); }
        }
        for (int i = 0; i < count; ++i)
        {
            int above = nodes[i].parent, steps = 0;
            while (above >= 0 && above < count && !joint[above] && steps++ < count) above = nodes[above].parent;
            parent[i] = above >= 0 && above < count && joint[above] ? above : -1;
        }
        if (lowest.x > highest.x) return;
        low = lowest[up];
        const glm::vec3 extent = highest - lowest;
        const float size = std::max({ extent.x, extent.y, extent.z }), tall = extent[up], middle = (lowest[side] + highest[side]) * .5f;
        if (!(size > 1e-6f)) return;
        // Which side all bones from here on lie on; 0 when they lie on both or in the middle.
        std::vector<int> lies(count, 2), lowestBelow(count, -1);
        for (int i = 0; i < count; ++i)
        {
            if (!joint[i]) continue;
            const float x = nodes[i].position[side] - middle;
            const int own = x > size * .02f ? 1 : x < -size * .02f ? -1 : 0;
            int steps = 0;
            for (int above = i; above >= 0 && steps++ < count; above = parent[above])
            {
                lies[above] = lies[above] == 2 || lies[above] == own ? own : 0;
                if (lowestBelow[above] < 0 || Height(i) < Height(lowestBelow[above])) lowestBelow[above] = i;
            }
        }
        std::vector<std::vector<int>> left, right;
        for (int i = 0; i < count; ++i)
        {
            if (!joint[i] || (lies[i] != 1 && lies[i] != -1) || (parent[i] >= 0 && lies[parent[i]] == lies[i])) continue;
            const int end = lowestBelow[i];
            if (Height(end) > Height(i) * .25f || Height(i) - Height(end) < tall * .15f) continue;
            std::vector<int> chain;
            for (int bone = end; bone != i; bone = parent[bone]) chain.push_back(bone);
            chain.push_back(i);
            std::reverse(chain.begin(), chain.end());
            if (chain.size() > 1) (lies[i] > 0 ? left : right).push_back(std::move(chain));
        }
        for (auto& chain : left)
        {
            auto best = right.end();
            float nearest = size * .15f;
            for (auto other = right.begin(); other != right.end(); ++other)
            {
                if (other->empty()) continue;
                glm::vec3 away = nodes[chain.front()].position - nodes[other->front()].position;
                away[side] = nodes[chain.front()].position[side] + nodes[other->front()].position[side] - 2.f * middle;
                if (const float distance = glm::length(away); distance < nearest) { nearest = distance; best = other; }
            }
            if (best == right.end()) continue;
            const float place = (nodes[chain.front()].position[ahead] + nodes[best->front()].position[ahead]) * .5f;
            // A second leg in the same place is a copy that controls the first.
            const bool copy = std::any_of(legs.begin(), legs.end(), [&](const Legs& known)
                { return glm::length(nodes[known.positive.front()].position - nodes[chain.front()].position) < size * .01f; });
            if (!copy) legs.push_back({ chain, *best, place });
            best->clear();
        }
        // The head is in front. Without a name it is what stands highest.
        int head = -1, top = -1;
        for (int i = 0; i < count; ++i)
        {
            if (!joint[i]) continue;
            const auto name = Split(nodes[i].name);
            if (head < 0 && name.side == Side::None && name.base.find("head") != std::string::npos) head = i;
            if (top < 0 || Height(i) > Height(top)) top = i;
        }
        float mean = 0.f;
        for (const auto& pair : legs) mean += pair.ahead / static_cast<float>(legs.size());
        if (!legs.empty()) forwardPositive = nodes[head >= 0 ? head : top].position[ahead] >= mean;
        std::sort(legs.begin(), legs.end(), [&](const Legs& a, const Legs& b) { return forwardPositive ? a.ahead > b.ahead : a.ahead < b.ahead; });
        // Files can be mirrored, so names say which side is the left; else the way it faces.
        int votes = 0;
        for (const auto& pair : legs)
            for (const bool positive : { true, false })
                for (const int bone : positive ? pair.positive : pair.negative)
                    if (const Side own = Split(nodes[bone].name).side; own != Side::None) votes += (own == Side::Left) == positive ? 1 : -1;
        glm::vec3 upward(0.f), onward(0.f);
        upward[up] = 1.f;
        onward[ahead] = forwardPositive ? 1.f : -1.f;
        leftPositive = votes ? votes > 0 : glm::cross(upward, onward)[side] > 0.f;
    }
    // Where the leg comes down: from there on it is foot and toes.
    size_t FootOf(const std::vector<int>& leg) const
    {
        for (size_t i = 1; i < leg.size(); ++i) if (Height(leg[i]) < Height(leg.front()) * .2f) return i;
        return leg.size() - 1;
    }
    int Above(int first, int second) const
    {
        for (int a = first; a >= 0; a = parent[a]) for (int b = second; b >= 0; b = parent[b]) if (a == b) return a;
        return -1;
    }
};

int FindPart(const Shape& shape, const Part& part, Side side, const std::vector<std::pair<std::string, int>>& taken)
{
    const auto open = [&](int bone) { return bone >= 0 && std::none_of(taken.begin(), taken.end(), [&](const auto& other) { return other.second == bone; }); };
    const auto any = [&](const std::vector<std::string>& patterns, int bone)
    {
        const std::string base = Split(shape.nodes[bone].name).base;
        return std::any_of(patterns.begin(), patterns.end(), [&](const auto& pattern) { return Matches(base, pattern); });
    };
    const auto pair = [&](int number) { return number > 0 && number <= static_cast<int>(shape.legs.size()) ? &shape.legs[number - 1] : nullptr; };
    if (const auto* legs = pair(part.between)) if (const int bone = shape.Above(legs->positive.front(), legs->negative.front()); open(bone)) return bone;
    if (const auto* legs = pair(part.limb))
    {
        const auto& leg = (side == Side::Left) == shape.leftPositive ? legs->positive : legs->negative;
        const size_t foot = shape.FootOf(leg);
        if (part.foot) return leg[foot];
        int number = 0, counted = -1;
        for (size_t i = 0; i < foot; ++i)
        {
            if (any(part.skip, leg[i])) continue;
            if (any(part.names, leg[i])) return leg[i];
            if (++number == part.bone) counted = leg[i];
        }
        return open(counted) ? counted : -1;
    }
    for (const auto& pattern : part.names)
        for (size_t i = 0; i < shape.nodes.size(); ++i)
        {
            const int bone = static_cast<int>(i);
            if (!shape.joint[i] || !open(bone)) continue;
            const auto name = Split(shape.nodes[i].name);
            if (name.side == side && Matches(name.base, pattern) && !any(part.skip, bone)) return bone;
        }
    return -1;
}

// False: the bones are not of this type. The parts that are there are filled in even so.
bool Fits(const Type& type, const Shape& shape, Body& body)
{
    bool fits = type.feet < 0 || type.feet == static_cast<int>(shape.legs.size()) * 2;
    for (const auto& part : type.parts)
        for (const Side side : part.sides ? std::vector<Side>{ Side::Left, Side::Right } : std::vector<Side>{ Side::None })
        {
            const int bone = FindPart(shape, part, side, body.parts);
            if (bone >= 0) body.parts.emplace_back(part.key + (side == Side::Left ? ".L" : side == Side::Right ? ".R" : ""), bone);
            else if (part.needed) fits = false;
        }
    return fits && type.Conditions();
}
}

size_t Type::Conditions() const
{ return (feet >= 0 ? 1 : 0) + static_cast<size_t>(std::count_if(parts.begin(), parts.end(), [](const Part& part) { return part.needed; })); }

int Body::Find(const std::string& part) const
{
    const auto found = std::find_if(parts.begin(), parts.end(), [&](const auto& item) { return item.first == part; });
    return found == parts.end() ? -1 : found->second;
}

bool Matches(const std::string& text, std::string pattern)
{
    const bool before = !pattern.empty() && pattern.front() == '*';
    if (before) pattern.erase(0, 1);
    const bool after = !pattern.empty() && pattern.back() == '*';
    if (after) pattern.pop_back();
    if (before && (after || pattern.empty())) return text.find(pattern) != std::string::npos;
    if (text.size() < pattern.size()) return false;
    if (before) return text.compare(text.size() - pattern.size(), pattern.size(), pattern) == 0;
    return after ? text.compare(0, pattern.size(), pattern) == 0 : text == pattern;
}

TypePointer Load(const std::string& path, std::string& error)
{
    try
    {
        const auto data = Engine::Serialization::JsonParseFile(path);
        if (!data.IsObject()) throw std::runtime_error("it has no JSON object");
        auto type = std::make_shared<Type>();
        type->path = std::filesystem::path(path).generic_string();
        type->name = data["name"].IsString() ? data["name"].AsString() : std::string();
        if (type->name.empty()) type->name = std::filesystem::path(path).stem().string();
        if (data["help"].IsString()) type->help = data["help"].AsString();
        if (data["feet"].IsNumber()) type->feet = data["feet"].AsInt();
        if (type->feet >= 0 && type->feet % 2) throw std::runtime_error("\"feet\" are counted in pairs, so the number is even");
        for (const char* own : { Humanoid, Other, "Automatic" }) if (Lower(type->name) == Lower(own)) throw std::runtime_error("the engine has the type '" + std::string(own) + "' itself");
        const auto& parts = data["parts"];
        for (size_t i = 0; i < parts.ArraySize(); ++i)
        {
            const auto& entry = parts.ArrayAt(i);
            Part part;
            part.label = entry["name"].IsString() ? entry["name"].AsString() : std::string();
            part.key = Key(part.label);
            if (part.key.empty()) throw std::runtime_error("part " + std::to_string(i + 1) + " has no \"name\"");
            part.needed = entry["needed"].AsBool();
            if (entry["leg"].IsNumber()) part.limb = entry["leg"].AsInt();
            part.sides = entry["sides"].AsBool() || part.limb > 0;
            if (entry["bone"].IsNumber()) part.bone = entry["bone"].AsInt();
            part.foot = entry["bone"].IsString() && entry["bone"].AsString() == "foot";
            if (part.limb > 0 && !part.foot && part.bone < 1) throw std::runtime_error("'" + part.label + "' needs a \"bone\": a number from 1, or \"foot\"");
            if (entry["between"].IsNumber()) part.between = entry["between"].AsInt();
            part.names = Texts(entry["names"]);
            part.skip = Texts(entry["skip"]);
            type->parts.push_back(std::move(part));
        }
        if (!type->Conditions()) throw std::runtime_error("nothing tells such a rig from others: give it \"feet\" or a part that is \"needed\"");
        return type;
    }
    catch (const std::exception& failure) { error = "The rig type " + path + " cannot be read: " + failure.what() + "."; return nullptr; }
}

const std::vector<TypePointer>& All() { return Shelf().All(); }
uint64_t Version() { return Shelf().Version(); }
TypePointer Find(const std::string& name)
{
    for (const auto& type : All()) if (Lower(type->name) == Lower(name)) return type;
    return nullptr;
}
std::vector<std::string> Names()
{
    std::vector<std::string> names { Humanoid };
    for (const auto& type : All()) names.push_back(type->name);
    names.push_back(Other);
    return names;
}
std::string Known(const std::string& name)
{
    for (const auto& known : Names()) if (Lower(known) == Lower(name)) return known;
    return {};
}

Body Read(const std::vector<Node>& nodes, const Mapping& settings, const std::vector<Node>* rest)
{
    Body body;
    body.type = settings.type;
    if (settings.type == Other) return body;
    const bool automatic = settings.type.empty();
    if (automatic || settings.type == Humanoid)
    {
        body.mapping = settings.HasAssignments() ? settings : HumanoidRig::DetectHuman(nodes, settings).mapping;
        body.human = !automatic || HumanoidRig::HasLimbs(body.mapping);
        if (body.human) { body.type = Humanoid; return body; }
    }
    const Shape shape(rest ? *rest : nodes, settings);
    body.feet = static_cast<int>(shape.legs.size()) * 2;
    if (automatic)
    {
        // The type that asks for most says most.
        size_t conditions = 0;
        for (const auto& type : All())
        {
            Body found;
            if (type->Conditions() <= conditions || !Fits(*type, shape, found)) continue;
            conditions = type->Conditions();
            body.type = type->name;
            body.parts = std::move(found.parts);
            body.mapping = {};
        }
    }
    else if (const auto type = Find(settings.type)) Fits(*type, shape, body);
    body.oriented = !body.parts.empty() && !shape.legs.empty();
    body.left = body.up = body.forward = glm::vec3(0.f);
    body.left[shape.side] = shape.leftPositive ? 1.f : -1.f;
    body.up[shape.up] = 1.f;
    body.forward[shape.ahead] = shape.forwardPositive ? 1.f : -1.f;
    return body;
}
}
