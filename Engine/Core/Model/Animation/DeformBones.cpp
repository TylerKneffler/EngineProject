#include "Core/Model/Animation/DeformBones.h"
#include "Core/Model/Animation/AnimationCurve.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

namespace Engine::Model::DeformBones
{
namespace
{
using Path = AnimationChannel::Path;
using Interpolation = AnimationChannel::Interpolation;

struct Pose { glm::vec3 translation { 0.f }; glm::quat rotation { 1.f, 0.f, 0.f, 0.f }; glm::vec3 scale { 1.f }; };

glm::mat4 Matrix(const Pose& pose)
{
    return glm::translate(glm::mat4(1.f), pose.translation) * glm::mat4_cast(pose.rotation) * glm::scale(glm::mat4(1.f), pose.scale);
}
Pose PoseOf(const ImportedNode& node) { return { node.translation, node.rotation, node.scale }; }

// A skewed matrix loses its skew: a node has none.
Pose Split(const glm::mat4& matrix)
{
    Pose pose;
    pose.translation = glm::vec3(matrix[3]);
    glm::mat3 axes(matrix);
    for (int i = 0; i < 3; ++i) pose.scale[i] = glm::length(axes[i]);
    if (glm::determinant(axes) < 0.f) pose.scale.x = -pose.scale.x;
    if (std::abs(pose.scale.x) < 1e-12f || pose.scale.y < 1e-12f || pose.scale.z < 1e-12f) return pose;
    // The bone's own direction (Y) stays, the others are set square to it.
    const glm::vec3 y = axes[1] / pose.scale.y;
    glm::vec3 x = axes[0] / pose.scale.x;
    x = x - y * glm::dot(x, y);
    if (glm::length(x) < 1e-6f) return pose;
    x = glm::normalize(x);
    pose.rotation = glm::normalize(glm::quat_cast(glm::mat3(x, y, glm::cross(x, y))));
    return pose;
}

bool StartsWith(const std::string& text, const char* start) { return text.rfind(start, 0) == 0; }
bool IsPivot(const std::string& name) { return name.find("$AssimpFbx$") != std::string::npos; }
bool IsOneOf(const std::string& name, std::initializer_list<const char*> starts)
{
    return std::any_of(starts.begin(), starts.end(), [&](const char* start) { return StartsWith(name, start); });
}
// ".L", ".L.001" or "_R": which side the name says, 0 for none.
char Side(const std::string& name)
{
    for (size_t i = 1; i < name.size(); ++i)
        if ((name[i] == 'L' || name[i] == 'R') && (name[i - 1] == '.' || name[i - 1] == '_') && (i + 1 == name.size() || name[i + 1] == '.')) return name[i];
    return 0;
}
// What the lower jaw takes along.
bool OnJaw(const std::string& name)
{
    if (IsOneOf(name, { "chin", "lip.B", "tongue", "teeth.B" })) return true;
    return StartsWith(name, "jaw.") && Side(name) && name.size() > 5; // "jaw.L.001" is, "jaw.L" lies at the ear
}
bool OnHead(const std::string& name)
{
    return IsOneOf(name, { "brow", "lid", "eye", "lip", "nose", "cheek", "chin", "jaw", "ear", "temple", "forehead", "tongue", "teeth", "hair", "face" });
}

float ToSegment(const glm::vec3& point, const glm::vec3& from, const glm::vec3& to)
{
    const glm::vec3 along = to - from;
    const float square = glm::dot(along, along);
    const float amount = square > 1e-12f ? std::clamp(glm::dot(point - from, along) / square, 0.f, 1.f) : 0.f;
    return glm::distance(point, from + along * amount);
}

std::vector<glm::mat4> RestWorld(const std::vector<ImportedNode>& nodes)
{
    std::vector<glm::mat4> world(nodes.size(), glm::mat4(1.f));
    std::vector<char> known(nodes.size(), 0);
    const auto place = [&](auto&& self, size_t index) -> const glm::mat4&
    {
        if (known[index]) return world[index];
        known[index] = 1;
        const glm::mat4 local = Matrix(PoseOf(nodes[index]));
        const int parent = nodes[index].parent;
        world[index] = parent >= 0 && static_cast<size_t>(parent) < nodes.size() ? self(self, static_cast<size_t>(parent)) * local : local;
        return world[index];
    };
    for (size_t index = 0; index < nodes.size(); ++index) place(place, index);
    return world;
}

// The bones from the hips to the head: the longest piece without a side.
std::vector<unsigned> BodyChain(const std::vector<ImportedNode>& nodes, const std::vector<unsigned>& tops,
    const std::vector<std::vector<unsigned>>& below, const std::vector<glm::mat4>& world)
{
    std::vector<unsigned> best;
    float longest = 0.f;
    for (const unsigned top : tops)
    {
        if (Side(PlainName(nodes[top].name))) continue;
        std::vector<unsigned> chain { top };
        const auto depth = [&](auto&& self, unsigned node) -> size_t
        {
            size_t most = 0;
            for (const unsigned child : below[node]) if (!Side(PlainName(nodes[child].name))) most = std::max(most, self(self, child));
            return most + 1;
        };
        for (;;)
        {
            int next = -1;
            size_t deepest = 0;
            for (const unsigned child : below[chain.back()])
                if (!Side(PlainName(nodes[child].name)))
                    if (const size_t deep = depth(depth, child); deep > deepest) { deepest = deep; next = static_cast<int>(child); }
            if (next < 0) break;
            chain.push_back(static_cast<unsigned>(next));
        }
        float length = 0.f;
        for (size_t i = 1; i < chain.size(); ++i) length += glm::distance(glm::vec3(world[chain[i]][3]), glm::vec3(world[chain[i - 1]][3]));
        if (length > longest) { longest = length; best = std::move(chain); }
    }
    return best;
}

// The three channels of a node, as they are played.
struct Tracks { const AnimationChannel* channels[3] {}; };
Pose Sampled(const Pose& rest, const Tracks& tracks, float time, std::vector<float>& values)
{
    Pose pose = rest;
    for (int i = 0; i < 3; ++i)
    {
        if (!tracks.channels[i] || tracks.channels[i]->times.empty()) continue;
        AnimationCurve::Sample(*tracks.channels[i], time, values);
        if (values.size() < (i == 1 ? 4u : 3u)) continue;
        if (i == 1) pose.rotation = glm::normalize(glm::quat(values[3], values[0], values[1], values[2]));
        else (i ? pose.scale : pose.translation) = glm::vec3(values[0], values[1], values[2]);
    }
    return pose;
}

// Keys that are far apart get some between them: what was one straight line is now
// the difference of several.
std::vector<float> Filled(std::vector<float> times)
{
    constexpr float Step = 1.f / 60.f;
    std::sort(times.begin(), times.end());
    times.erase(std::unique(times.begin(), times.end(), [](float a, float b) { return b - a < 1e-5f; }), times.end());
    std::vector<float> result;
    for (size_t i = 0; i < times.size(); ++i)
    {
        if (i)
            if (const float gap = times[i] - times[i - 1]; gap > 2.05f * Step)
                for (int part = 1, parts = static_cast<int>(std::ceil(gap / Step - 1e-3f)); part < parts; ++part)
                    result.push_back(times[i - 1] + gap * static_cast<float>(part) / static_cast<float>(parts));
        result.push_back(times[i]);
    }
    return result;
}

void ConnectMotion(const Motion& motion, const std::vector<ImportedNode>& before, const std::vector<ImportedNode>& nodes,
    const std::vector<Connection>& connections)
{
    auto& channels = *motion.channels;
    std::vector<Tracks> tracks(nodes.size());
    const auto trackOf = [](Path path) { return path == Path::Translation ? 0 : path == Path::Rotation ? 1 : path == Path::Scale ? 2 : -1; };
    for (const auto& channel : channels)
        if (const int track = trackOf(channel.path); track >= 0 && channel.nodeIndex < nodes.size()) tracks[channel.nodeIndex].channels[track] = &channel;

    // Everything above a piece, where it was and where it is now.
    std::vector<char> connected(nodes.size(), 0), involved(nodes.size(), 0);
    for (const auto& connection : connections)
    {
        connected[connection.node] = 1;
        for (const auto* tree : { &before, &nodes })
            for (int node = static_cast<int>(connection.node); node >= 0; node = (*tree)[static_cast<size_t>(node)].parent) involved[static_cast<size_t>(node)] = 1;
    }
    std::vector<float> times, sourceTimes;
    bool stepped = true;
    for (size_t index = 0; index < channels.size(); ++index)
    {
        const auto& channel = channels[index];
        if (trackOf(channel.path) < 0 || channel.nodeIndex >= nodes.size() || !involved[channel.nodeIndex]) continue;
        times.insert(times.end(), channel.times.begin(), channel.times.end());
        stepped = stepped && channel.interpolation == Interpolation::Step;
        if (motion.sourceKeyTimes && index < motion.sourceKeyTimes->size())
            sourceTimes.insert(sourceTimes.end(), (*motion.sourceKeyTimes)[index].begin(), (*motion.sourceKeyTimes)[index].end());
    }
    if (times.empty()) return;
    if (stepped)
    {
        std::sort(times.begin(), times.end());
        times.erase(std::unique(times.begin(), times.end()), times.end());
    }
    else times = Filled(std::move(times));
    std::sort(sourceTimes.begin(), sourceTimes.end());
    sourceTimes.erase(std::unique(sourceTimes.begin(), sourceTimes.end()), sourceTimes.end());

    std::vector<std::array<AnimationChannel, 3>> made(connections.size());
    for (size_t i = 0; i < connections.size(); ++i)
        for (int track = 0; track < 3; ++track)
        {
            auto& channel = made[i][static_cast<size_t>(track)];
            channel.nodeIndex = connections[i].node;
            channel.path = track == 0 ? Path::Translation : track == 1 ? Path::Rotation : Path::Scale;
            channel.valueWidth = track == 1 ? 4u : 3u;
            channel.interpolation = stepped ? Interpolation::Step : Interpolation::Linear;
            channel.times = times;
            channel.values.reserve(times.size() * channel.valueWidth);
        }

    std::vector<glm::mat4> oldWorld(nodes.size()), newWorld(nodes.size());
    std::vector<size_t> oldKnown(nodes.size(), 0), newKnown(nodes.size(), 0);
    std::vector<float> values;
    size_t turn = 0;
    float time = 0.f;
    const auto place = [&](auto&& self, const std::vector<ImportedNode>& tree, std::vector<glm::mat4>& world, std::vector<size_t>& known, size_t node) -> const glm::mat4&
    {
        if (known[node] == turn) return world[node];
        known[node] = turn;
        const glm::mat4 local = Matrix(Sampled(PoseOf(before[node]), tracks[node], time, values));
        const int parent = tree[node].parent;
        world[node] = parent >= 0 ? self(self, tree, world, known, static_cast<size_t>(parent)) * local : local;
        return world[node];
    };
    for (const float at : times)
    {
        time = at;
        ++turn;
        for (size_t i = 0; i < connections.size(); ++i)
        {
            const auto [node, parent] = connections[i];
            // Parents come first, so theirs is already the new place; what a skewed
            // parent could not keep is made up for here instead of adding up.
            const glm::mat4 above = place(place, nodes, newWorld, newKnown, parent);
            Pose pose = Split(glm::inverse(above) * place(place, before, oldWorld, oldKnown, node));
            newWorld[node] = above * Matrix(pose);
            newKnown[node] = turn;
            auto& rotations = made[i][1].values;
            if (rotations.size() >= 4)
            {
                const float* last = &rotations[rotations.size() - 4];
                if (last[0] * pose.rotation.x + last[1] * pose.rotation.y + last[2] * pose.rotation.z + last[3] * pose.rotation.w < 0.f) pose.rotation = -pose.rotation;
            }
            made[i][0].values.insert(made[i][0].values.end(), { pose.translation.x, pose.translation.y, pose.translation.z });
            rotations.insert(rotations.end(), { pose.rotation.x, pose.rotation.y, pose.rotation.z, pose.rotation.w });
            made[i][2].values.insert(made[i][2].values.end(), { pose.scale.x, pose.scale.y, pose.scale.z });
        }
    }

    std::vector<AnimationChannel> kept;
    std::vector<std::vector<float>> keptTimes;
    kept.reserve(channels.size() + made.size() * 3);
    for (size_t index = 0; index < channels.size(); ++index)
    {
        if (trackOf(channels[index].path) >= 0 && channels[index].nodeIndex < nodes.size() && connected[channels[index].nodeIndex]) continue;
        kept.push_back(std::move(channels[index]));
        if (motion.sourceKeyTimes) keptTimes.push_back(index < motion.sourceKeyTimes->size() ? std::move((*motion.sourceKeyTimes)[index]) : std::vector<float>());
    }
    for (auto& node : made)
        for (auto& channel : node)
        {
            kept.push_back(std::move(channel));
            if (motion.sourceKeyTimes) keptTimes.push_back(sourceTimes);
        }
    channels = std::move(kept);
    if (motion.sourceKeyTimes) *motion.sourceKeyTimes = std::move(keptTimes);
}
}

bool IsDeformBone(const std::string& name)
{
    const size_t start = name.rfind(':') == std::string::npos ? 0 : name.rfind(':') + 1;
    if (name.compare(start, 4, "DEF-") != 0 || name.size() == start + 4 || IsPivot(name)) return false;
    return name.size() < 4 || name.compare(name.size() - 4, 4, "_end") != 0;
}

std::string PlainName(const std::string& name)
{
    std::string plain = name.substr(name.rfind(':') == std::string::npos ? 0 : name.rfind(':') + 1);
    for (const char* prefix : { "DEF-", "ORG-", "MCH-" }) if (StartsWith(plain, prefix)) return plain.substr(4);
    return plain;
}

std::vector<Connection> FindLoose(const std::vector<ImportedNode>& nodes)
{
    std::unordered_map<std::string, unsigned> bones;
    std::vector<unsigned> order;
    for (unsigned index = 0; index < nodes.size(); ++index)
    {
        if (nodes[index].parent >= static_cast<int>(nodes.size())) return {};
        if (!IsDeformBone(nodes[index].name)) continue;
        // Two of these rigs in one file: which piece is whose cannot be told by name.
        if (!bones.emplace(PlainName(nodes[index].name), index).second) return {};
        order.push_back(index);
    }
    if (order.size() < 2) return {};

    // The deform bone above each, or none; FBX pivots belong to the bone under them.
    std::vector<unsigned> tops;
    std::vector<std::vector<unsigned>> below(nodes.size());
    for (const unsigned bone : order)
    {
        int above = nodes[bone].parent;
        size_t steps = 0;
        while (above >= 0 && !IsDeformBone(nodes[static_cast<size_t>(above)].name))
        {
            if (++steps > nodes.size()) return {};
            above = nodes[static_cast<size_t>(above)].parent;
        }
        if (above < 0) tops.push_back(bone);
        else below[static_cast<size_t>(above)].push_back(bone);
    }
    if (tops.size() < 2) return {};
    const auto world = RestWorld(nodes);
    const auto place = [&](unsigned node) { return glm::vec3(world[node][3]); };
    const auto chain = BodyChain(nodes, tops, below, world);
    if (chain.size() < 2) return {};
    const auto named = [&](const std::string& name) { const auto found = bones.find(name); return found == bones.end() ? -1 : static_cast<int>(found->second); };
    const int jaw = named("jaw");

    std::vector<int> parents(nodes.size(), -1); // of tops, by bone
    for (const unsigned top : tops)
    {
        if (top == chain.front()) continue;
        const std::string name = PlainName(nodes[top].name);
        const char side = Side(name);
        int parent = -1;
        if (jaw >= 0 && static_cast<unsigned>(jaw) != top && OnJaw(name)) parent = jaw;
        // Rigify's own bones ("ORG-") are the skeleton it was made from.
        for (int above = nodes[top].parent; parent < 0 && above >= 0; above = nodes[static_cast<size_t>(above)].parent)
            if (const auto& helper = nodes[static_cast<size_t>(above)].name; helper.find("ORG-") != std::string::npos)
                if (const int bone = named(PlainName(helper)); bone >= 0 && static_cast<unsigned>(bone) != top) parent = bone;
        // Without them: arms at the shoulder, the face on the head, the rest where it is closest.
        if (parent < 0 && side && IsOneOf(name, { "upper_arm", "upperarm" }))
            for (const char* shoulder : { "shoulder.", "clavicle." }) if (parent < 0) parent = named(std::string(shoulder) + side);
        if (parent < 0 && OnHead(name)) parent = static_cast<int>(chain.back());
        if (parent < 0)
        {
            float closest = std::numeric_limits<float>::max();
            for (size_t i = 0; i < chain.size(); ++i)
            {
                const float distance = ToSegment(place(top), place(chain[i]), place(chain[i + 1 < chain.size() ? i + 1 : i]));
                if (distance < closest - 1e-6f) { closest = distance; parent = static_cast<int>(chain[i]); }
            }
        }
        parents[top] = parent;
    }

    // The deform bone above, with the new parents. A ring would hang on itself.
    std::vector<int> above(nodes.size(), -1);
    for (unsigned bone = 0; bone < nodes.size(); ++bone) for (const unsigned child : below[bone]) above[child] = static_cast<int>(bone);
    for (const unsigned top : tops) above[top] = parents[top];
    const auto depth = [&](unsigned bone)
    {
        size_t steps = 0;
        for (int node = above[bone]; node >= 0; node = above[static_cast<size_t>(node)]) if (++steps > nodes.size()) return std::numeric_limits<size_t>::max();
        return steps;
    };
    std::vector<std::pair<size_t, Connection>> found;
    for (const unsigned top : tops)
    {
        if (parents[top] < 0) continue;
        const size_t steps = depth(top);
        if (steps == std::numeric_limits<size_t>::max()) return {};
        unsigned piece = top;
        while (nodes[piece].parent >= 0 && IsPivot(nodes[static_cast<size_t>(nodes[piece].parent)].name)) piece = static_cast<unsigned>(nodes[piece].parent);
        found.push_back({ steps, { piece, static_cast<unsigned>(parents[top]) } });
    }
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<Connection> result;
    for (const auto& [steps, connection] : found) result.push_back(connection);
    return result;
}

void Connect(std::vector<ImportedNode>& nodes, const std::vector<Connection>& connections, const std::vector<Motion>& motions)
{
    if (connections.empty()) return;
    const std::vector<ImportedNode> before = nodes;
    const auto world = RestWorld(before);
    for (const auto& connection : connections) nodes[connection.node].parent = static_cast<int>(connection.parent);
    for (const auto& connection : connections)
    {
        glm::mat4 above(1.f);
        for (int node = static_cast<int>(connection.parent); node >= 0; node = nodes[static_cast<size_t>(node)].parent)
            above = Matrix(PoseOf(nodes[static_cast<size_t>(node)])) * above;
        const Pose pose = Split(glm::inverse(above) * world[connection.node]);
        auto& node = nodes[connection.node];
        node.translation = pose.translation;
        node.rotation = pose.rotation;
        node.scale = pose.scale;
    }
    for (const auto& motion : motions) if (motion.channels) ConnectMotion(motion, before, nodes, connections);
}

size_t Connect(ImportedModel& model)
{
    const auto connections = FindLoose(model.nodes);
    if (connections.empty()) return 0;
    std::vector<Motion> motions;
    for (auto& animation : model.animations) motions.push_back({ &animation.channels, &animation.sourceKeyTimes });
    Connect(model.nodes, connections, motions);

    // What reads the nodes expects parents before children.
    std::vector<unsigned> order;
    std::vector<unsigned> places(model.nodes.size(), 0);
    std::vector<char> done(model.nodes.size(), 0);
    const auto visit = [&](auto&& self, unsigned node) -> void
    {
        if (done[node]) return;
        done[node] = 1;
        if (model.nodes[node].parent >= 0) self(self, static_cast<unsigned>(model.nodes[node].parent));
        places[node] = static_cast<unsigned>(order.size());
        order.push_back(node);
    };
    for (unsigned node = 0; node < model.nodes.size(); ++node) visit(visit, node);
    std::vector<ImportedNode> sorted;
    sorted.reserve(order.size());
    for (const unsigned node : order)
    {
        sorted.push_back(std::move(model.nodes[node]));
        if (sorted.back().parent >= 0) sorted.back().parent = static_cast<int>(places[static_cast<size_t>(sorted.back().parent)]);
    }
    model.nodes = std::move(sorted);
    const auto move = [&](unsigned& node) { if (node < places.size()) node = places[node]; };
    for (auto& skin : model.skins) for (auto& joint : skin.jointNodes) move(joint);
    for (auto& camera : model.cameras) move(camera.nodeIndex);
    for (auto& light : model.lights) move(light.nodeIndex);
    for (auto& animation : model.animations) for (auto& channel : animation.channels) move(channel.nodeIndex);
    model.connectedBones = connections.size();
    return connections.size();
}

std::string Describe(size_t connected)
{
    return connected ? "Connected " + std::to_string(connected) + " loose deform bone" + (connected == 1 ? "" : "s") + " to the body, as in Rigify's own skeleton" : std::string();
}
}
