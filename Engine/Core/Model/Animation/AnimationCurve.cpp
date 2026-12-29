#include "Core/Model/Animation/AnimationCurve.h"
#include <algorithm>
#include <cctype>
#include <glm/gtc/quaternion.hpp>

namespace Engine::Model::AnimationCurve
{
namespace
{
constexpr const char* Names[] { "Linear", "Smooth", "Flat", "Hold", "Free" };

// The slopes at a key between two straight pieces. A smooth key never swings past
// its neighbours: it is level where the curve turns and at both ends.
glm::vec2 SlopesOf(KeyEase ease, bool hasBefore, float before, float spanBefore, bool hasAfter, float after, float spanAfter)
{
    if (ease == KeyEase::Linear) return { hasBefore ? before : 0.f, hasAfter ? after : 0.f };
    if (ease == KeyEase::Hold) return { hasBefore ? before : 0.f, 0.f };
    if (ease != KeyEase::Smooth || !hasBefore || !hasAfter || before * after <= 0.f) return glm::vec2(0.f);
    const float first = 2.f * spanAfter + spanBefore, second = spanAfter + 2.f * spanBefore;
    return glm::vec2((first + second) / (first / before + second / after));
}

float Slope(float first, float second, float span) { return span > 1e-6f ? (second - first) / span : 0.f; }
}

const char* EaseName(KeyEase ease) { return Names[static_cast<size_t>(ease)]; }

std::optional<KeyEase> EaseFromName(const std::string& name)
{
    for (size_t i = 0; i < std::size(Names); ++i)
        if (name.size() == std::char_traits<char>::length(Names[i]) && std::equal(name.begin(), name.end(), Names[i],
                [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); }))
            return static_cast<KeyEase>(i);
    return std::nullopt;
}

KeyEase EaseOf(const Track& track, size_t key) { return key < track.eases.size() ? track.eases[key].ease : KeyEase::Linear; }

void SetEase(Track& track, size_t key, AnimationClip::TrackEase ease)
{
    if (key >= track.times.size()) return;
    track.eases.resize(track.times.size());
    track.eases[key] = ease;
    // A track of straight lines needs none.
    if (std::all_of(track.eases.begin(), track.eases.end(), [](const auto& item) { return item.ease == KeyEase::Linear; })) track.eases.clear();
}

glm::vec2 Slopes(const Track& track, size_t key)
{
    if (key >= track.times.size() || track.weights.size() != track.times.size()) return glm::vec2(0.f);
    if (EaseOf(track, key) == KeyEase::Free) return { track.eases[key].in, track.eases[key].out };
    const bool before = key > 0, after = key + 1 < track.times.size();
    const float spanBefore = before ? track.times[key] - track.times[key - 1] : 0.f;
    const float spanAfter = after ? track.times[key + 1] - track.times[key] : 0.f;
    return SlopesOf(EaseOf(track, key), before, before ? Slope(track.weights[key - 1], track.weights[key], spanBefore) : 0.f, spanBefore,
        after, after ? Slope(track.weights[key], track.weights[key + 1], spanAfter) : 0.f, spanAfter);
}

float Hermite(float first, float outSlope, float second, float inSlope, float span, float amount)
{
    const float squared = amount * amount, cubed = squared * amount;
    return (2.f * cubed - 3.f * squared + 1.f) * first + (cubed - 2.f * squared + amount) * outSlope * span +
        (-2.f * cubed + 3.f * squared) * second + (cubed - squared) * inSlope * span;
}

float Sample(const Track& track, float time)
{
    if (track.times.empty() || track.weights.size() != track.times.size()) return 0.f;
    const auto later = std::upper_bound(track.times.begin(), track.times.end(), time);
    if (later == track.times.begin()) return track.weights.front();
    if (later == track.times.end()) return track.weights.back();
    const size_t right = static_cast<size_t>(later - track.times.begin()), left = right - 1;
    const float span = track.times[right] - track.times[left];
    const float amount = span > 0.f ? (time - track.times[left]) / span : 0.f;
    const KeyEase from = EaseOf(track, left), to = EaseOf(track, right);
    if (from == KeyEase::Hold) return track.weights[left];
    if (from == KeyEase::Linear && (to == KeyEase::Linear || to == KeyEase::Hold)) return glm::mix(track.weights[left], track.weights[right], amount);
    return Hermite(track.weights[left], Slopes(track, left).y, track.weights[right], Slopes(track, right).x, span, amount);
}

// ---- Bone channels -------------------------------------------------------------
void Sample(const AnimationChannel& channel, float time,
    std::vector<float>& result)
{
    result.assign(channel.valueWidth, 0.f);
    if (channel.times.empty() || channel.valueWidth == 0) return;
    const auto upper = std::upper_bound(channel.times.begin(), channel.times.end(), time);
    const size_t next = std::min<size_t>(upper - channel.times.begin(), channel.times.size() - 1);
    const size_t previous = next == 0 ? 0 : next - 1;
    const float span = channel.times[next] - channel.times[previous];
    float amount = span > 0.f ? (time - channel.times[previous]) / span : 0.f;
    amount = std::clamp(amount, 0.f, 1.f);
    // A step or hold keeps its value until the next key is reached.
    const bool eased = channel.interpolation == AnimationChannel::Interpolation::CubicSpline && channel.eases.size() == channel.times.size();
    const auto ease = [&](size_t key) { return eased ? channel.eases[key] : KeyEase::Free; };
    if (channel.interpolation == AnimationChannel::Interpolation::Step || ease(previous) == KeyEase::Hold)
        amount = amount >= 1.f ? 1.f : 0.f;
    const size_t stride = channel.valueWidth *
        (channel.interpolation == AnimationChannel::Interpolation::CubicSpline ? 3u : 1u);
    const size_t valueOffset = channel.interpolation == AnimationChannel::Interpolation::CubicSpline
        ? channel.valueWidth : 0u;
    if ((next + 1) * stride > channel.values.size()) return;
    if (channel.path == AnimationChannel::Path::Rotation && channel.valueWidth == 4 &&
        (channel.interpolation == AnimationChannel::Interpolation::Linear ||
            (ease(previous) == KeyEase::Linear && (ease(next) == KeyEase::Linear || ease(next) == KeyEase::Hold))))
    {
        const float* from = &channel.values[previous * stride + valueOffset];
        const float* to = &channel.values[next * stride + valueOffset];
        const glm::quat first(from[3], from[0], from[1], from[2]);
        const glm::quat second(to[3], to[0], to[1], to[2]);
        const glm::quat resultRotation = glm::normalize(glm::slerp(first, second, amount));
        result[0] = resultRotation.x;
        result[1] = resultRotation.y;
        result[2] = resultRotation.z;
        result[3] = resultRotation.w;
        return;
    }
    for (size_t component = 0; component < channel.valueWidth; ++component)
    {
        const float first = channel.values[previous * stride + valueOffset + component];
        const float second = channel.values[next * stride + valueOffset + component];
        if (channel.interpolation != AnimationChannel::Interpolation::CubicSpline || previous == next)
            result[component] = first + (second - first) * amount;
        else
        {
            const float squared = amount * amount;
            const float cubed = squared * amount;
            const float outTangent = channel.values[
                previous * stride + valueOffset * 2 + component] * span;
            const float inTangent = channel.values[next * stride + component] * span;
            result[component] = (2 * cubed - 3 * squared + 1) * first +
                (cubed - 2 * squared + amount) * outTangent +
                (-2 * cubed + 3 * squared) * second +
                (cubed - squared) * inTangent;
        }
    }
}

size_t ValueOffset(const AnimationChannel& channel, size_t key)
{
    const size_t width = channel.valueWidth;
    return channel.interpolation == AnimationChannel::Interpolation::CubicSpline ? (key * 3 + 1) * width : key * width;
}

KeyEase EaseOf(const AnimationChannel& channel, size_t key)
{
    if (channel.interpolation == AnimationChannel::Interpolation::Step) return KeyEase::Hold;
    if (channel.interpolation == AnimationChannel::Interpolation::Linear) return KeyEase::Linear;
    return key < channel.eases.size() ? channel.eases[key] : KeyEase::Free; // tangents from a file
}

bool MakeEased(AnimationChannel& channel)
{
    const size_t count = channel.times.size(), width = channel.valueWidth;
    if (!count || !width) return false;
    if (channel.interpolation == AnimationChannel::Interpolation::CubicSpline)
    {
        if (channel.values.size() != count * width * 3) return false;
        channel.eases.resize(count, KeyEase::Free);
        return true;
    }
    if (channel.values.size() != count * width) return false;
    std::vector<float> values(count * width * 3, 0.f);
    for (size_t key = 0; key < count; ++key)
        std::copy_n(channel.values.begin() + key * width, width, values.begin() + (key * 3 + 1) * width);
    channel.eases.assign(count, channel.interpolation == AnimationChannel::Interpolation::Step ? KeyEase::Hold : KeyEase::Linear);
    channel.values = std::move(values);
    channel.interpolation = AnimationChannel::Interpolation::CubicSpline;
    return true;
}

bool SetEase(AnimationChannel& channel, size_t key, KeyEase ease)
{
    if (key >= channel.times.size() || !MakeEased(channel)) return false;
    channel.eases[key] = ease;
    RefreshTangents(channel);
    return true;
}

void RefreshTangents(AnimationChannel& channel)
{
    const size_t count = channel.times.size(), width = channel.valueWidth;
    if (channel.interpolation != AnimationChannel::Interpolation::CubicSpline || channel.eases.size() != count ||
        !width || channel.values.size() != count * width * 3) return;
    const auto value = [&](size_t key) { return channel.values.begin() + (key * 3 + 1) * width; };
    if (channel.path == AnimationChannel::Path::Rotation && width == 4)
        for (size_t key = 1; key < count; ++key)
        {
            // The short way round, or the components would swing through nothing.
            float dot = 0.f;
            for (size_t i = 0; i < 4; ++i) dot += value(key - 1)[i] * value(key)[i];
            if (dot < 0.f) for (size_t i = 0; i < width * 3; ++i) channel.values[key * width * 3 + i] *= -1.f;
        }
    if (std::all_of(channel.eases.begin(), channel.eases.end(), [](KeyEase ease) { return ease == KeyEase::Linear; }))
    {
        std::vector<float> values(count * width);
        for (size_t key = 0; key < count; ++key) std::copy_n(value(key), width, values.begin() + key * width);
        channel.values = std::move(values);
        channel.eases.clear();
        channel.interpolation = AnimationChannel::Interpolation::Linear;
        return;
    }
    for (size_t key = 0; key < count; ++key)
    {
        if (channel.eases[key] == KeyEase::Free) continue;
        const bool before = key > 0, after = key + 1 < count;
        const float spanBefore = before ? channel.times[key] - channel.times[key - 1] : 0.f;
        const float spanAfter = after ? channel.times[key + 1] - channel.times[key] : 0.f;
        for (size_t i = 0; i < width; ++i)
        {
            const glm::vec2 slopes = SlopesOf(channel.eases[key], before, before ? Slope(value(key - 1)[i], value(key)[i], spanBefore) : 0.f, spanBefore,
                after, after ? Slope(value(key)[i], value(key + 1)[i], spanAfter) : 0.f, spanAfter);
            channel.values[key * 3 * width + i] = slopes.x;
            channel.values[(key * 3 + 2) * width + i] = slopes.y;
        }
    }
}
}
