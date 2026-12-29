#include "Core/Model/Animation/AnimationKeyReduction.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Scene/Object.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

namespace Engine::Model
{
namespace
{
glm::dquat Rotation(const float* value)
{
    const glm::dquat result(value[3], value[0], value[1], value[2]);
    const double length = glm::length(result);
    return length > 1e-12 ? result / length : glm::dquat(1., 0., 0., 0.);
}

// Whether the line from one key to another gives every key between them.
template<typename Within>
bool Straight(size_t from, size_t to, const Within& within)
{
    for (size_t key = from + 1; key < to; ++key)
        if (!within(from, to, key)) return false;
    return true;
}

// The keys that stay, as indices. Reaches from each kept key as far as the line
// holds; the reach is found by doubling and halving, so that long holds are cheap.
template<typename Within>
std::vector<size_t> Kept(const std::vector<float>& times, const Within& within, const std::vector<float>* authored)
{
    const size_t last = times.size() - 1;
    std::vector<size_t> kept { 0 };
    // Nothing moves: one key says so.
    size_t still = 1;
    while (still <= last && within(0, 0, still)) ++still;
    if (still > last) return kept;
    while (kept.back() < last)
    {
        const size_t from = kept.back();
        size_t good = from + 1, step = 1, bad = last + 1;
        while (good < last)
        {
            const size_t next = std::min(good + step, last);
            if (!Straight(from, next, within)) { bad = next; break; }
            good = next;
            step *= 2;
        }
        while (good + 1 < bad)
        {
            const size_t middle = good + (bad - good) / 2;
            (Straight(from, middle, within) ? good : bad) = middle;
        }
        if (authored && good < last && good > from + 1)
        {
            // The source's last key in the farther half of the reach.
            const float earliest = times[from + 1 + (good - from - 1) / 2];
            auto key = std::upper_bound(authored->begin(), authored->end(), times[good] + 1e-4f);
            if (key != authored->begin() && *--key >= earliest - 1e-4f)
            {
                const auto found = std::lower_bound(times.begin() + from + 1, times.begin() + good + 1, *key - 1e-4f);
                const size_t index = static_cast<size_t>(found - times.begin());
                if (index > from && index <= good && std::abs(times[index] - *key) <= 1e-4f && Straight(from, index, within)) good = index;
            }
        }
        kept.push_back(good);
    }
    return kept;
}

float Share(const std::vector<float>& times, size_t from, size_t to, size_t key)
{
    const float span = times[to] - times[from];
    return span > 0.f ? (times[key] - times[from]) / span : 0.f;
}

void Keep(std::vector<float>& times, std::vector<float>& values, size_t width, const std::vector<size_t>& kept)
{
    for (size_t index = 0; index < kept.size(); ++index)
    {
        times[index] = times[kept[index]];
        std::copy_n(values.begin() + kept[index] * width, width, values.begin() + index * width);
    }
    times.resize(kept.size());
    values.resize(kept.size() * width);
    times.shrink_to_fit();
    values.shrink_to_fit();
}

AnimationKeyReduction::Count ReduceValues(std::vector<float>& times, std::vector<float>& values, size_t width,
    float error, bool distance, const std::vector<float>* authored)
{
    const size_t count = times.size();
    const auto within = [&](size_t from, size_t to, size_t key)
    {
        const float share = Share(times, from, to, key);
        double squared = 0.;
        for (size_t i = 0; i < width; ++i)
        {
            const double first = values[from * width + i], second = values[to * width + i];
            const double off = first + (second - first) * share - values[key * width + i];
            if (!distance && std::abs(off) > error) return false;
            squared += off * off;
        }
        return !distance || squared <= static_cast<double>(error) * error;
    };
    Keep(times, values, width, Kept(times, within, authored));
    return { count, times.size() };
}
}

float AnimationKeyReduction::LargestScale(const glm::mat4& matrix)
{
    return std::max({ glm::length(glm::vec3(matrix[0])), glm::length(glm::vec3(matrix[1])), glm::length(glm::vec3(matrix[2])) });
}

std::vector<AnimationKeyReduction::RestNode> AnimationKeyReduction::RestNodes(const Engine::Components::Model& model)
{
    std::vector<RestNode> result;
    for (const auto* object : model.ResolveNodes())
    {
        auto& node = result.emplace_back();
        if (!object || !model.Owner) continue;
        const auto local = [](const Engine::Core::Object& item)
        {
            return glm::translate(glm::mat4(1.f), glm::vec3(item.transform.position)) *
                glm::mat4_cast(glm::quat(glm::vec3(item.transform.rotation))) * glm::scale(glm::mat4(1.f), glm::vec3(item.transform.scale));
        };
        glm::mat4 parent(1.f);
        for (const auto* above = object == model.Owner ? nullptr : object->Parent; above && above != model.Owner; above = above->Parent)
            parent = local(*above) * parent;
        node = { object == model.Owner ? glm::vec3(0.f) : glm::vec3(parent * glm::vec4(glm::vec3(object->transform.position), 1.f)), LargestScale(parent) };
    }
    return result;
}

AnimationKeyReduction::PositionError AnimationKeyReduction::Positions(const std::vector<RestNode>& nodes) const
{
    glm::vec3 low(std::numeric_limits<float>::max()), high(std::numeric_limits<float>::lowest());
    for (const auto& node : nodes)
        if (node.parentScale > 0.f) { low = glm::min(low, node.place); high = glm::max(high, node.place); }
    const glm::vec3 size = glm::max(high - low, glm::vec3(0.f));
    const float error = std::max({ size.x, size.y, size.z }) * positionPercent * .01f;
    std::vector<float> errors;
    for (const auto& node : nodes) errors.push_back(node.parentScale > 0.f ? error / node.parentScale : 0.f);
    return [errors = std::move(errors)](unsigned node) { return node < errors.size() ? errors[node] : 0.f; };
}

AnimationKeyReduction::Count AnimationKeyReduction::Reduce(AnimationChannel& channel, float positionError,
    const std::vector<float>* authored) const
{
    const size_t count = channel.times.size(), width = channel.valueWidth;
    const Count unchanged { count, count };
    if (!enabled || count < 2 || !width || channel.values.size() != count * width ||
        channel.interpolation == AnimationChannel::Interpolation::CubicSpline ||
        !std::is_sorted(channel.times.begin(), channel.times.end())) return unchanged;
    if (channel.interpolation == AnimationChannel::Interpolation::Step)
    {
        // A step holds its value: a key that repeats it does nothing.
        std::vector<size_t> kept { 0 };
        for (size_t key = 1; key < count; ++key)
            if (!std::equal(channel.values.begin() + key * width, channel.values.begin() + (key + 1) * width,
                    channel.values.begin() + kept.back() * width)) kept.push_back(key);
        Keep(channel.times, channel.values, width, kept);
        return { count, channel.times.size() };
    }
    if (channel.path == AnimationChannel::Path::Rotation && width == 4)
    {
        std::vector<glm::dquat> rotations;
        rotations.reserve(count);
        for (size_t key = 0; key < count; ++key) rotations.push_back(Rotation(&channel.values[key * 4]));
        // Between two unit quaternions, half the angle is twice the arc sine of half their distance.
        const double chord = 2. * std::sin(glm::radians(static_cast<double>(std::max(rotationDegrees, 0.f))) * .25);
        const auto matches = [&](const glm::dquat& a, const glm::dquat& b)
        { return std::min(glm::length(a - b), glm::length(a + b)) <= chord + 1e-7; };
        const auto within = [&](size_t from, size_t to, size_t key)
        { return matches(glm::normalize(glm::slerp(rotations[from], rotations[to], static_cast<double>(Share(channel.times, from, to, key)))), rotations[key]); };
        Keep(channel.times, channel.values, width, Kept(channel.times, within, authored));
        return { count, channel.times.size() };
    }
    const bool position = channel.path == AnimationChannel::Path::Translation;
    return ReduceValues(channel.times, channel.values, width, position ? std::max(positionError, 0.f) : std::max(valuePercent, 0.f) * .01f, position, authored);
}

AnimationKeyReduction::Count AnimationKeyReduction::Reduce(AnimationClip& clip, const PositionError& positionError,
    const std::vector<float>* authored) const
{
    Count total;
    for (auto& channel : clip.channels) total += Reduce(channel, positionError ? positionError(channel.nodeIndex) : 0.f, authored);
    for (auto& track : clip.componentMorphs)
        if (enabled && track.eases.empty() && track.times.size() > 1 && track.weights.size() == track.times.size() && std::is_sorted(track.times.begin(), track.times.end()))
            total += ReduceValues(track.times, track.weights, 1, std::max(valuePercent, 0.f) * .01f, false, authored);
        else total += { track.times.size(), track.times.size() };
    return total;
}
}
