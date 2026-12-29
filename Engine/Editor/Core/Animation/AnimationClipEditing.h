#pragma once

#include "Core/Model/Animation/AnimationClip.h"
#include "Core/Model/Animation/AnimationCurve.h"
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace Engine::Editor::AnimationClipEditing
{
using Channel = Engine::Model::AnimationChannel;
using Clip = Engine::Model::AnimationClip;

// Parameter tracks of a control rig take part in key lists, moves and deletes
// under node numbers of their own: this bit and the track's index.
inline constexpr unsigned ParameterBit = 0x80000000u;
inline constexpr unsigned ParameterNode(size_t track) { return ParameterBit | static_cast<unsigned>(track); }
// The parameter track a node number stands for, or null.
inline const Clip::ComponentMorphTrack* ParameterTrack(const Clip& clip, unsigned node)
{
    // The largest number marks unresolved bones.
    const unsigned index = node & ~ParameterBit;
    return (node & ParameterBit) && index < clip.rigParameters.size() ? &clip.rigParameters[index] : nullptr;
}

// A new key takes the ease of the one before it, unless one is given; the first
// key of a track takes the given one or a straight line.
inline bool UpsertParameterKey(Clip& clip, const std::string& name, float time, float value,
    std::optional<Clip::TrackEase> ease = std::nullopt)
{
    if (name.empty() || !std::isfinite(time) || time < 0.f || !std::isfinite(value)) return false;
    auto track = std::find_if(clip.rigParameters.begin(), clip.rigParameters.end(),
        [&](const auto& item) { return item.name == name; });
    if (track == clip.rigParameters.end())
    {
        clip.rigParameters.emplace_back().name = name;
        track = std::prev(clip.rigParameters.end());
    }
    track->weights.resize(track->times.size(), 0.f);
    const size_t index = static_cast<size_t>(std::lower_bound(track->times.begin(),
        track->times.end(), time - 1e-4f) - track->times.begin());
    if (index < track->times.size() && std::abs(track->times[index] - time) <= 1e-4f)
        track->weights[index] = value;
    else
    {
        track->times.insert(track->times.begin() + index, time);
        track->weights.insert(track->weights.begin() + index, value);
        if (!track->eases.empty())
        {
            Clip::TrackEase given = index && !ease ? track->eases[index - 1] : Clip::TrackEase{};
            if (given.ease == Engine::Model::KeyEase::Free) given.ease = Engine::Model::KeyEase::Smooth;
            track->eases.insert(track->eases.begin() + index, given);
        }
    }
    if (ease) Engine::Model::AnimationCurve::SetEase(*track, index, *ease);
    clip.duration = std::max(clip.duration, time);
    return true;
}

// A key of a control rig's parameter, to paste elsewhere.
struct ParameterKey
{
    std::string name;
    float time = 0.f, value = 0.f;      // after the first copied key
    Clip::TrackEase ease;
};
inline std::optional<ParameterKey> CopyParameterKey(const Clip& clip, unsigned node, float time, float relativeTime)
{
    if (const auto* track = ParameterTrack(clip, node))
        for (size_t key = 0; key < std::min(track->times.size(), track->weights.size()); ++key)
            if (std::abs(track->times[key] - time) <= 1e-4f)
                return ParameterKey{ track->name, relativeTime, track->weights[key], key < track->eases.size() ? track->eases[key] : Clip::TrackEase{} };
    return std::nullopt;
}

inline bool IsKeyed(const Clip& clip, unsigned node, float time,
    float tolerance = 1e-4f)
{
    for (const Channel& channel : clip.channels)
        if (channel.nodeIndex == node && channel.path != Channel::Path::Weights)
            for (float key : channel.times)
                if (std::abs(key - time) <= tolerance) return true;
    for (const auto& track : clip.controllers)
        if (track.node == node)
            for (const auto& key : track.keys)
                if (std::abs(key.time - time) <= tolerance) return true;
    if (const auto* track = ParameterTrack(clip, node))
        for (float key : track->times)
            if (std::abs(key - time) <= tolerance) return true;
    return false;
}

inline std::vector<float> KeyTimes(const Clip& clip, unsigned node)
{
    std::vector<float> times;
    for (const Channel& channel : clip.channels)
        if (channel.nodeIndex == node && channel.path != Channel::Path::Weights)
            times.insert(times.end(), channel.times.begin(), channel.times.end());
    for (const auto& track : clip.controllers)
        if (track.node == node)
            for (const auto& key : track.keys)
                times.push_back(key.time);
    if (const auto* track = ParameterTrack(clip, node))
        times.insert(times.end(), track->times.begin(), track->times.end());
    std::sort(times.begin(), times.end());
    times.erase(std::unique(times.begin(), times.end(),
        [](float a, float b) { return std::abs(a - b) <= 1e-4f; }),
        times.end());
    return times;
}

inline std::optional<float> NearestKeyTime(const Clip& clip, unsigned node,
    float time, float tolerance)
{
    std::optional<float> nearest;
    float distance = tolerance;
    for (float key : KeyTimes(clip, node))
        if (std::abs(key - time) <= distance)
        {
            nearest = key;
            distance = std::abs(key - time);
        }
    return nearest;
}

inline void UpsertChannel(Clip& clip, unsigned node, Channel::Path path,
    float time, const float* values, unsigned width)
{
    auto found = std::find_if(clip.channels.begin(), clip.channels.end(),
        [&](const Channel& candidate)
        { return candidate.nodeIndex == node && candidate.path == path; });
    if (found == clip.channels.end())
    {
        clip.channels.emplace_back();
        found = std::prev(clip.channels.end());
        found->nodeIndex = node;
        found->path = path;
        found->valueWidth = width;
    }
    Channel& channel = *found;
    // A curve stays one: a new key gets the ease of the one before it.
    if (channel.interpolation == Channel::Interpolation::CubicSpline && channel.valueWidth == width &&
        Engine::Model::AnimationCurve::MakeEased(channel))
    {
        const size_t index = static_cast<size_t>(std::lower_bound(channel.times.begin(), channel.times.end(), time - 1e-4f) - channel.times.begin());
        if (index == channel.times.size() || std::abs(channel.times[index] - time) > 1e-4f)
        {
            const auto before = index ? channel.eases[index - 1] : Engine::Model::KeyEase::Smooth;
            channel.eases.insert(channel.eases.begin() + index, before == Engine::Model::KeyEase::Free ? Engine::Model::KeyEase::Smooth : before);
            channel.times.insert(channel.times.begin() + index, time);
            channel.values.insert(channel.values.begin() + index * width * 3, width * 3, 0.f);
        }
        std::copy(values, values + width, channel.values.begin() + (index * 3 + 1) * width);
        Engine::Model::AnimationCurve::RefreshTangents(channel);
        return;
    }
    if (channel.interpolation == Channel::Interpolation::CubicSpline)
    { channel.values.clear(); channel.times.clear(); channel.eases.clear(); channel.interpolation = Channel::Interpolation::Linear; }
    channel.valueWidth = width;
    channel.values.resize(channel.times.size() * width, 0.f);
    auto at = std::lower_bound(channel.times.begin(), channel.times.end(), time);
    if (at != channel.times.begin() &&
        std::abs(*(at - 1) - time) <= 1e-4f)
        --at;
    const size_t index = static_cast<size_t>(at - channel.times.begin());
    if (at == channel.times.end() || std::abs(*at - time) > 1e-4f)
    {
        channel.times.insert(at, time);
        channel.values.insert(channel.values.begin() + index * width,
            values, values + width);
    }
    else std::copy(values, values + width,
        channel.values.begin() + index * width);
}

inline bool UpsertBonePose(Clip& clip, unsigned node, float time,
    const glm::vec3& translation, const glm::quat& rotation,
    const glm::vec3& scale)
{
    if (!std::isfinite(time) || time < 0.f ||
        !std::isfinite(glm::length(rotation)) ||
        glm::length(rotation) < 1e-6f ||
        !std::isfinite(translation.x) || !std::isfinite(translation.y) ||
        !std::isfinite(translation.z) || !std::isfinite(scale.x) ||
        !std::isfinite(scale.y) || !std::isfinite(scale.z)) return false;
    const glm::quat q = glm::normalize(rotation);
    const float position[]{ translation.x, translation.y, translation.z };
    const float quaternion[]{ q.x, q.y, q.z, q.w };
    const float size[]{ scale.x, scale.y, scale.z };
    UpsertChannel(clip, node, Channel::Path::Translation, time, position, 3);
    UpsertChannel(clip, node, Channel::Path::Rotation, time, quaternion, 4);
    UpsertChannel(clip, node, Channel::Path::Scale, time, size, 3);
    clip.duration = std::max(clip.duration, time);
    return true;
}

inline bool DeleteBoneKey(Clip& clip, unsigned node, float time)
{
    bool removed = false;
    // An emptied track stays, so that the others keep their numbers; it is not saved.
    if (ParameterTrack(clip, node))
    {
        auto& track = clip.rigParameters[node & ~ParameterBit];
        for (size_t key = track.times.size(); key-- > 0;)
            if (std::abs(track.times[key] - time) <= 1e-4f)
            {
                track.times.erase(track.times.begin() + key);
                if (key < track.weights.size()) track.weights.erase(track.weights.begin() + key);
                if (key < track.eases.size()) track.eases.erase(track.eases.begin() + key);
                removed = true;
            }
        return removed;
    }
    for (auto it = clip.channels.begin(); it != clip.channels.end();)
    {
        if (it->nodeIndex == node && it->path != Channel::Path::Weights)
        {
            const unsigned stride = it->valueWidth *
                (it->interpolation == Channel::Interpolation::CubicSpline ? 3u : 1u);
            for (size_t key = it->times.size(); key-- > 0;)
                if (std::abs(it->times[key] - time) <= 1e-4f)
                {
                    it->times.erase(it->times.begin() + key);
                    const size_t start = key * stride;
                    if (start + stride <= it->values.size())
                        it->values.erase(it->values.begin() + start,
                            it->values.begin() + start + stride);
                    if (key < it->eases.size()) it->eases.erase(it->eases.begin() + key);
                    removed = true;
                }
            Engine::Model::AnimationCurve::RefreshTangents(*it);
            if (it->times.empty())
            { it = clip.channels.erase(it); continue; }
        }
        ++it;
    }
    for (auto track = clip.controllers.begin();
        track != clip.controllers.end();)
    {
        if (track->node == node)
        {
            const size_t oldSize = track->keys.size();
            track->keys.erase(std::remove_if(track->keys.begin(),
                track->keys.end(), [time](const auto& key) {
                    return std::abs(key.time - time) <= 1e-4f;
                }), track->keys.end());
            removed |= track->keys.size() != oldSize;
            if (track->keys.empty())
            { track = clip.controllers.erase(track); continue; }
        }
        ++track;
    }
    return removed;
}

struct KeyRef
{
    unsigned node = 0;
    float time = 0.f;
};

// One copied key keeps its channel identity and interpolation data. Its single
// time is relative to the first selected key on the editor timeline.
inline std::vector<Channel> CopyKeyBlocks(const Clip& clip, unsigned node,
    float sourceTime, float relativeTime)
{
    std::vector<Channel> result;
    for (const Channel& channel : clip.channels)
    {
        if (channel.nodeIndex != node || channel.path == Channel::Path::Weights)
            continue;
        const unsigned stride = channel.valueWidth *
            (channel.interpolation == Channel::Interpolation::CubicSpline ? 3u : 1u);
        if (!stride || channel.values.size() != channel.times.size() * stride)
            continue;
        for (size_t index = 0; index < channel.times.size(); ++index)
        {
            if (std::abs(channel.times[index] - sourceTime) > 1e-4f)
                continue;
            Channel copied = channel;
            copied.times = { relativeTime };
            copied.values.assign(channel.values.begin() + index * stride,
                channel.values.begin() + (index + 1) * stride);
            if (index < channel.eases.size()) copied.eases = { channel.eases[index] };
            result.push_back(std::move(copied));
            break;
        }
    }
    return result;
}

inline bool PasteKeyBlocks(Clip& clip, const std::vector<Channel>& copied,
    float localStart)
{
    if (copied.empty() || !std::isfinite(localStart) || localStart < 0.f)
        return false;
    Clip result = clip;
    bool changed = false;
    for (const Channel& key : copied)
    {
        if (key.times.size() != 1 || !std::isfinite(key.times.front()) ||
            key.times.front() < 0.f) return false;
        const float time = localStart + key.times.front();
        if (!std::isfinite(time) || time < 0.f) return false;
        const unsigned sourceStride = key.valueWidth *
            (key.interpolation == Channel::Interpolation::CubicSpline ? 3u : 1u);
        if (!sourceStride || key.values.size() != sourceStride) return false;
        auto found = std::find_if(result.channels.begin(), result.channels.end(),
            [&](const Channel& channel)
            { return channel.nodeIndex == key.nodeIndex &&
                channel.path == key.path &&
                channel.targetMesh == key.targetMesh; });
        if (found == result.channels.end())
        {
            Channel inserted = key;
            inserted.times.front() = time;
            result.channels.push_back(std::move(inserted));
        }
        else
        {
            Channel& channel = *found;
            if (channel.valueWidth != key.valueWidth) return false;
            // An eased key takes its curve into a straight channel.
            if (!key.eases.empty() || !channel.eases.empty()) Engine::Model::AnimationCurve::MakeEased(channel);
            const auto pasted = key.eases.empty() ? Engine::Model::AnimationCurve::EaseOf(key, 0) : key.eases.front();
            const unsigned destinationStride = channel.valueWidth *
                (channel.interpolation == Channel::Interpolation::CubicSpline ? 3u : 1u);
            if (channel.values.size() != channel.times.size() *
                    destinationStride) return false;
            std::vector<float> values;
            if (destinationStride == sourceStride &&
                channel.interpolation == key.interpolation)
                values = key.values;
            else if (channel.interpolation == Channel::Interpolation::CubicSpline)
            {
                values.assign(destinationStride, 0.f);
                const size_t sourceCenter =
                    key.interpolation == Channel::Interpolation::CubicSpline
                        ? key.valueWidth : 0;
                std::copy_n(key.values.begin() + sourceCenter,
                    key.valueWidth, values.begin() + key.valueWidth);
            }
            else
            {
                const size_t sourceCenter =
                    key.interpolation == Channel::Interpolation::CubicSpline
                        ? key.valueWidth : 0;
                values.assign(key.values.begin() + sourceCenter,
                    key.values.begin() + sourceCenter + key.valueWidth);
            }
            if (channel.targetPath.empty()) channel.targetPath = key.targetPath;
            auto at = std::lower_bound(channel.times.begin(),
                channel.times.end(), time);
            if (at != channel.times.begin() &&
                std::abs(*(at - 1) - time) <= 1e-4f)
                --at;
            const size_t index = static_cast<size_t>(at - channel.times.begin());
            if (at != channel.times.end() && std::abs(*at - time) <= 1e-4f)
            {
                std::copy(values.begin(), values.end(),
                    channel.values.begin() + index * destinationStride);
                if (!channel.eases.empty()) channel.eases[index] = pasted;
            }
            else
            {
                if (!channel.eases.empty()) channel.eases.insert(channel.eases.begin() + index, pasted);
                channel.times.insert(at, time);
                channel.values.insert(channel.values.begin() +
                    index * destinationStride, values.begin(), values.end());
            }
            Engine::Model::AnimationCurve::RefreshTangents(channel);
        }
        result.duration = std::max(result.duration, time);
        changed = true;
    }
    if (changed) clip = std::move(result);
    return changed;
}

// Move complete value blocks, including the tangents of cubic spline keys.
// Reject collisions instead of silently replacing another key.
inline bool MoveKeys(Clip& clip, const std::vector<KeyRef>& keys, float delta)
{
    if (keys.empty() || !std::isfinite(delta) || std::abs(delta) < 1e-6f)
        return false;
    for (const KeyRef& key : keys)
    {
        const float target = key.time + delta;
        if (!std::isfinite(target) || target < 0.f) return false;
        for (float existing : KeyTimes(clip, key.node))
            if (std::abs(existing - target) <= 1e-4f &&
                std::none_of(keys.begin(), keys.end(), [&](const KeyRef& moving)
                { return moving.node == key.node &&
                    std::abs(moving.time - existing) <= 1e-4f; }))
                return false;
    }
    Clip moved = clip;
    bool changed = false;
    for (Channel& channel : moved.channels)
    {
        if (channel.path == Channel::Path::Weights) continue;
        const size_t stride = channel.valueWidth *
            (channel.interpolation == Channel::Interpolation::CubicSpline ? 3u : 1u);
        if (!stride || channel.values.size() != channel.times.size() * stride)
            return false;
        std::vector<bool> selected(channel.times.size(), false);
        for (size_t i = 0; i < channel.times.size(); ++i)
            for (const KeyRef& key : keys)
                if (key.node == channel.nodeIndex &&
                    std::abs(key.time - channel.times[i]) <= 1e-4f)
                { selected[i] = true; changed = true; break; }
        for (size_t i = 0; i < channel.times.size(); ++i)
        {
            if (!selected[i]) continue;
            const float target = channel.times[i] + delta;
            if (!std::isfinite(target) || target < 0.f) return false;
            for (size_t j = 0; j < channel.times.size(); ++j)
                if (!selected[j] && std::abs(channel.times[j] - target) <= 1e-4f)
                    return false;
            channel.times[i] = target;
        }
        std::vector<size_t> order(channel.times.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b)
            { return channel.times[a] < channel.times[b]; });
        std::vector<float> times, values;
        times.reserve(order.size());
        values.reserve(channel.values.size());
        for (size_t i : order)
        {
            times.push_back(channel.times[i]);
            values.insert(values.end(), channel.values.begin() + i * stride,
                channel.values.begin() + (i + 1) * stride);
        }
        channel.times = std::move(times);
        channel.values = std::move(values);
        if (channel.eases.size() == order.size())
        {
            const auto eases = channel.eases;
            for (size_t i = 0; i < order.size(); ++i) channel.eases[i] = eases[order[i]];
            Engine::Model::AnimationCurve::RefreshTangents(channel);
        }
    }
    for (auto& track : moved.controllers)
    {
        std::vector<bool> selected(track.keys.size(), false);
        for (size_t i = 0; i < track.keys.size(); ++i)
            for (const KeyRef& key : keys)
                if (key.node == track.node &&
                    std::abs(key.time - track.keys[i].time) <= 1e-4f)
                { selected[i] = true; changed = true; break; }
        for (size_t i = 0; i < track.keys.size(); ++i)
        {
            if (!selected[i]) continue;
            const float target = track.keys[i].time + delta;
            if (!std::isfinite(target) || target < 0.f) return false;
            for (size_t j = 0; j < track.keys.size(); ++j)
                if (!selected[j] &&
                    std::abs(track.keys[j].time - target) <= 1e-4f)
                    return false;
            track.keys[i].time = target;
        }
        std::stable_sort(track.keys.begin(), track.keys.end(),
            [](const auto& a, const auto& b) {
                return a.time < b.time;
            });
    }
    for (size_t index = 0; index < moved.rigParameters.size(); ++index)
    {
        auto& track = moved.rigParameters[index];
        track.weights.resize(track.times.size(), 0.f);
        struct Key { float time, value; Clip::TrackEase ease; };
        std::vector<Key> sorted;
        for (size_t i = 0; i < track.times.size(); ++i)
        {
            const bool selected = std::any_of(keys.begin(), keys.end(), [&](const KeyRef& key)
                { return key.node == ParameterNode(index) && std::abs(key.time - track.times[i]) <= 1e-4f; });
            changed |= selected;
            sorted.push_back({ track.times[i] + (selected ? delta : 0.f), track.weights[i], i < track.eases.size() ? track.eases[i] : Clip::TrackEase{} });
        }
        std::stable_sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.time < b.time; });
        for (size_t i = 0; i < sorted.size(); ++i)
        {
            track.times[i] = sorted[i].time;
            track.weights[i] = sorted[i].value;
            if (i < track.eases.size()) track.eases[i] = sorted[i].ease;
        }
    }
    if (!changed) return false;
    for (const KeyRef& key : keys)
        moved.duration = std::max(moved.duration, key.time + delta);
    clip = std::move(moved);
    return true;
}
}
