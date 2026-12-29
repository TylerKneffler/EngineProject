// AnimationKeyReduction: what stays lies within the error, the source's key times come first, and long clips stay quick.
#include "Core/Model/Animation/AnimationKeyReduction.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <glm/gtc/quaternion.hpp>

using Engine::Model::AnimationChannel;
using Engine::Model::AnimationClip;
using Engine::Model::AnimationKeyReduction;

namespace
{
int failures = 0;
void Check(bool condition, int line)
{
    if (!condition) { std::fprintf(stderr, "FAILED line %d\n", line); ++failures; }
}
#define CHECK(condition) Check((condition), __LINE__)

template<typename Value>
AnimationChannel Sampled(AnimationChannel::Path path, unsigned width, int count, float rate, Value value)
{
    AnimationChannel channel;
    channel.path = path;
    channel.valueWidth = width;
    for (int key = 0; key < count; ++key)
    {
        channel.times.push_back(key / rate);
        for (unsigned i = 0; i < width; ++i) channel.values.push_back(value(key / rate, i));
    }
    return channel;
}

// The value between two keys, as AnimationManager samples it.
std::vector<float> At(const AnimationChannel& channel, float time)
{
    const size_t next = std::min<size_t>(std::upper_bound(channel.times.begin(), channel.times.end(), time) - channel.times.begin(), channel.times.size() - 1);
    const size_t from = next ? next - 1 : 0;
    const float span = channel.times[next] - channel.times[from];
    const float share = span > 0.f ? std::clamp((time - channel.times[from]) / span, 0.f, 1.f) : 0.f;
    const float* a = &channel.values[from * channel.valueWidth];
    const float* b = &channel.values[next * channel.valueWidth];
    if (channel.path == AnimationChannel::Path::Rotation)
    {
        const glm::quat q = glm::normalize(glm::slerp(glm::quat(a[3], a[0], a[1], a[2]), glm::quat(b[3], b[0], b[1], b[2]), share));
        return { q.x, q.y, q.z, q.w };
    }
    std::vector<float> result;
    for (unsigned i = 0; i < channel.valueWidth; ++i) result.push_back(a[i] + (b[i] - a[i]) * share);
    return result;
}

float LargestDistance(const AnimationChannel& before, const AnimationChannel& after)
{
    float most = 0.f;
    for (size_t key = 0; key < before.times.size(); ++key)
    {
        const auto value = At(after, before.times[key]);
        float squared = 0.f;
        for (unsigned i = 0; i < before.valueWidth; ++i) squared += std::pow(value[i] - before.values[key * before.valueWidth + i], 2.f);
        most = std::max(most, std::sqrt(squared));
    }
    return most;
}

float LargestAngle(const AnimationChannel& before, const AnimationChannel& after)
{
    float most = 0.f;
    for (size_t key = 0; key < before.times.size(); ++key)
    {
        const auto v = At(after, before.times[key]);
        const float* w = &before.values[key * 4];
        const glm::quat a(v[3], v[0], v[1], v[2]), b(w[3], w[0], w[1], w[2]);
        most = std::max(most, glm::degrees(4.f * std::asin(std::min(1.f, std::min(glm::length(a - b), glm::length(a + b)) * .5f))));
    }
    return most;
}

float Turn(float time, unsigned i)
{
    const glm::quat q = glm::angleAxis(std::sin(time * 3.f) * 1.4f, glm::normalize(glm::vec3(1.f, .4f, .2f)));
    const float values[] { q.x, q.y, q.z, q.w };
    return values[i];
}
}

int main()
{
    using Path = AnimationChannel::Path;
    AnimationKeyReduction reduction;

    // A straight line keeps its ends, a corner stays, nothing moving is one key.
    auto line = Sampled(Path::Translation, 3, 121, 120.f, [](float time, unsigned i) { return time * (i + 1.f); });
    CHECK(reduction.Reduce(line, 1e-4f).after == 2 && line.times.back() == 1.f && line.values.size() == 6);
    auto corner = Sampled(Path::Translation, 3, 121, 120.f, [](float time, unsigned) { return std::min(time, .5f); });
    reduction.Reduce(corner, 1e-5f);
    CHECK(corner.times.size() == 3 && std::abs(corner.times[1] - .5f) < 1e-4f);
    auto still = Sampled(Path::Rotation, 4, 500, 120.f, [](float, unsigned i) { return i == 3 ? 1.f : 0.f; });
    CHECK(reduction.Reduce(still, 0.f).after == 1 && still.values.size() == 4);

    // Curves: far fewer keys, all samples within the error.
    const auto wave = Sampled(Path::Translation, 3, 1201, 120.f, [](float time, unsigned i) { return std::sin(time * (2.f + i)); });
    auto fewer = wave;
    const auto counted = reduction.Reduce(fewer, .002f);
    CHECK(counted.before == 1201 && counted.after == fewer.times.size() && counted.after < 400);
    CHECK(LargestDistance(wave, fewer) <= .0021f);
    const auto turn = Sampled(Path::Rotation, 4, 1201, 120.f, Turn);
    size_t previous = turn.times.size();
    for (float degrees : { .05f, .5f, 3.f })
    {
        auto turned = turn;
        reduction.rotationDegrees = degrees;
        reduction.Reduce(turned, 0.f);
        CHECK(turned.times.size() < previous && LargestAngle(turn, turned) <= degrees * 1.02f + .01f);
        previous = turned.times.size();
    }
    reduction.rotationDegrees = .05f;

    // A flipped sign is the same rotation.
    auto flipped = turn;
    for (size_t key = 0; key < flipped.times.size(); key += 2)
        for (int i = 0; i < 4; ++i) flipped.values[key * 4 + i] *= -1.f;
    reduction.Reduce(flipped, 0.f);
    CHECK(flipped.times.size() < 600 && LargestAngle(turn, flipped) <= .062f);

    // The source's key times are used where they fit: here its curve bends only there.
    const std::vector<float> authored { 0.f, .4f, 1.f, 1.7f, 2.f };
    const auto bends = [&](float time, unsigned)
    {
        float value = 0.f, side = 1.f;
        for (size_t key = 1; key < authored.size(); ++key, side = -side) value += side * std::clamp(time - authored[key - 1], 0.f, authored[key] - authored[key - 1]);
        return value;
    };
    auto keyed = Sampled(Path::Translation, 3, 241, 120.f, bends);
    reduction.Reduce(keyed, .01f, &authored);
    CHECK(keyed.times.size() == authored.size());
    for (size_t key = 0; key < std::min(keyed.times.size(), authored.size()); ++key) CHECK(std::abs(keyed.times[key] - authored[key]) < 1e-3f);

    // Steps lose repeats only; curved channels and a reduction that is off change nothing.
    auto steps = Sampled(Path::Scale, 3, 100, 10.f, [](float time, unsigned) { return time < 5.f ? 1.f : 2.f; });
    steps.interpolation = AnimationChannel::Interpolation::Step;
    reduction.Reduce(steps, 0.f);
    CHECK(steps.times.size() == 2 && steps.times[1] == 5.f && steps.values[3] == 2.f);
    auto cubic = line;
    cubic.interpolation = AnimationChannel::Interpolation::CubicSpline;
    cubic.values.resize(cubic.times.size() * 9);
    CHECK(reduction.Reduce(cubic, 1.f).after == cubic.times.size() && cubic.values.size() == cubic.times.size() * 9);
    auto all = wave;
    AnimationKeyReduction off;
    off.enabled = false;
    CHECK(off.Reduce(all, 1.f).after == 1201 && all.values == wave.values);

    // A position error follows the model's size and the units of the node's parent.
    const auto positions = reduction.Positions({ { { 0.f, 0.f, 0.f }, 1.f }, { { 0.f, 2.f, 0.f }, .01f }, {} });
    CHECK(std::abs(positions(0) - .0004f) < 1e-7f && std::abs(positions(1) - .04f) < 1e-5f && positions(2) == 0.f && positions(9) == 0.f);

    // A clip: channels and morphs, and nothing that was keyed by hand.
    AnimationClip clip;
    clip.channels = { wave, turn };
    auto& morph = clip.componentMorphs.emplace_back();
    for (int key = 0; key <= 100; ++key) { morph.times.push_back(key * .01f); morph.weights.push_back(key * .01f); }
    clip.visibility = { { 0.f, true }, { 1.f, true } };
    const auto total = reduction.Reduce(clip, [](unsigned) { return .002f; });
    CHECK(total.before == 1201 * 2 + 101 && total.after == clip.channels[0].times.size() + clip.channels[1].times.size() + 2);
    CHECK(clip.componentMorphs[0].times.size() == 2 && clip.visibility.size() == 2);

    // Ten minutes at 120 keys a second, with a hold of five in it.
    auto lengthy = Sampled(Path::Rotation, 4, 72000, 120.f, [](float time, unsigned i) { return Turn(time < 300.f ? time : 300.f, i); });
    const auto start = std::chrono::steady_clock::now();
    reduction.Reduce(lengthy, 0.f);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    CHECK(seconds < 2.);

    if (!failures) std::printf("AnimationKeyReductionTests passed (wave %zu, turn %zu of 1201 keys; 72000 keys in %.0f ms)\n",
        counted.after, clip.channels[1].times.size(), seconds * 1000.);
    return failures ? 1 : 0;
}
