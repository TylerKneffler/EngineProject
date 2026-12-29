#include "Core/Components/Animation/LipSync.h"
#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/ControlRigBuilder.h"
#include "Core/Model/Animation/AnimationKeyReduction.h"
#include <algorithm>
#include <cmath>

namespace Engine::Components::LipSync
{
namespace Speech = Engine::Audio::SpeechVisemes;

std::vector<Channel> Map(const ControlRig& rig)
{
    std::vector<Channel> channels;
    const auto channel = [&](const std::string& name) -> Channel&
    {
        for (auto& existing : channels) if (existing.parameter == name) return existing;
        channels.emplace_back().parameter = name;
        return channels.back();
    };
    // The builder's five vowels first, then sliders named after a viseme.
    const char* vowels[] { "Mouth A", "Mouth E", "Mouth I", "Mouth O", "Mouth U" };
    std::array<std::string, Speech::Count> own;
    for (size_t i = 0; i < 5; ++i) if (rig.FindParameter(vowels[i])) own[Speech::AA + i] = vowels[i];
    for (size_t viseme = 0; viseme < Speech::Count; ++viseme)
    {
        std::string wanted;
        for (const char* c = Speech::Names[viseme]; *c; ++c) wanted += static_cast<char>(*c >= 'A' && *c <= 'Z' ? *c - 'A' + 'a' : *c);
        for (const auto& parameter : rig.parameters)
            if (const std::string base = ControlRigBuilder::Split(parameter.name).base; own[viseme].empty() && (base == "viseme" + wanted || base == "v" + wanted)) own[viseme] = parameter.name;
    }
    const bool speaks = !own[Speech::AA].empty() || !own[Speech::OH].empty();
    if (speaks)
    {
        for (size_t viseme = 0; viseme < Speech::Count; ++viseme) if (!own[viseme].empty()) channel(own[viseme]).gains[viseme] = 1.f;
        // Without shapes of their own the hissing sounds show the teeth a little.
        if (!own[Speech::IH].empty())
            for (const auto& [viseme, gain] : { std::pair{ Speech::SS, .4f }, { Speech::CH, .25f }, { Speech::FF, .15f }, { Speech::NN, .1f } })
                if (own[viseme].empty()) channel(own[Speech::IH]).gains[viseme] = gain;
        for (const auto& [viseme, other] : { std::pair{ Speech::E, Speech::IH }, { Speech::OU, Speech::OH }, { Speech::IH, Speech::E }, { Speech::OH, Speech::OU } })
            if (own[viseme].empty() && !own[other].empty()) channel(own[other]).gains[viseme] = .8f;
        return channels;
    }
    if (rig.FindParameter("Jaw"))
        for (const auto& [viseme, gain] : { std::pair{ Speech::AA, 1.f }, { Speech::E, .5f }, { Speech::IH, .28f }, { Speech::OH, .65f }, { Speech::OU, .3f }, { Speech::CH, .12f }, { Speech::SS, .06f }, { Speech::NN, .08f } })
            channel("Jaw").gains[viseme] = gain;
    for (const char* name : { "Mouth Width", "Mouth Width L", "Mouth Width R" })
        if (const auto* parameter = rig.FindParameter(name))
            for (const auto& [viseme, gain] : { std::pair{ Speech::E, .3f }, { Speech::IH, .5f }, { Speech::SS, .35f }, { Speech::OH, -.6f }, { Speech::OU, -.95f }, { Speech::CH, -.4f } })
                if (gain > 0.f ? parameter->maximum > 0.f : parameter->minimum < 0.f) channel(name).gains[viseme] = gain;
    // ARKit's lone pucker is a slider of its own.
    for (const auto& parameter : rig.parameters)
        if (ControlRigBuilder::Split(parameter.name).base == "mouthpucker")
            for (const auto& [viseme, gain] : { std::pair{ Speech::OH, .45f }, { Speech::OU, .85f }, { Speech::CH, .3f } }) channel(parameter.name).gains[viseme] = gain;
    return channels;
}

size_t KeySamples(Engine::Model::AnimationClip& clip, const std::string& parameter, std::vector<float> times, std::vector<float> values, float error)
{
    if (parameter.empty() || times.empty() || times.size() != values.size()) return 0;
    Engine::Model::AnimationClip sampled;
    auto& track = sampled.componentMorphs.emplace_back();
    track.name = parameter;
    track.times = std::move(times);
    track.weights = std::move(values);
    Engine::Model::AnimationKeyReduction reduction;
    reduction.enabled = error > 0.f;
    reduction.valuePercent = error * 100.f;
    reduction.Reduce(sampled, {});
    if (sampled.componentMorphs.empty()) return 0;
    const auto& keys = sampled.componentMorphs.front();
    auto existing = std::find_if(clip.rigParameters.begin(), clip.rigParameters.end(), [&](const auto& item) { return item.name == parameter; });
    if (existing == clip.rigParameters.end())
    {
        clip.rigParameters.push_back({ parameter, keys.times, keys.weights });
        clip.duration = std::max(clip.duration, keys.times.back());
        return keys.times.size();
    }
    Engine::Model::AnimationClip::ComponentMorphTrack merged;
    merged.name = parameter;
    const bool eased = !existing->eases.empty();
    const auto take = [&](const auto& from, size_t i)
    {
        merged.times.push_back(from.times[i]);
        merged.weights.push_back(from.weights[i]);
        if (eased) merged.eases.push_back(i < from.eases.size() ? from.eases[i] : Engine::Model::AnimationClip::TrackEase{});
    };
    const float first = keys.times.front() - 1e-4f, last = keys.times.back() + 1e-4f;
    for (size_t i = 0; i < existing->times.size(); ++i) if (existing->times[i] < first) take(*existing, i);
    for (size_t i = 0; i < keys.times.size(); ++i) take(keys, i);
    for (size_t i = 0; i < existing->times.size(); ++i) if (existing->times[i] > last) take(*existing, i);
    *existing = std::move(merged);
    clip.duration = std::max(clip.duration, keys.times.back());
    return keys.times.size();
}

Result Key(const ControlRig& rig, const std::vector<Speech::Frame>& frames, Engine::Model::AnimationClip& clip, const Settings& settings)
{
    Result result;
    if (frames.empty()) return result;
    for (const auto& channel : Map(rig))
    {
        const auto* parameter = rig.FindParameter(channel.parameter);
        if (!parameter) continue;
        std::vector<float> times, values;
        for (const auto& frame : frames)
        {
            const float time = settings.start + frame.time;
            if (time < 0.f) continue;
            float amount = 0.f;
            for (size_t viseme = 0; viseme < Speech::Count; ++viseme) amount += frame.weights[viseme] * channel.gains[viseme];
            amount *= settings.strength;
            const float value = parameter->value + (amount >= 0.f ? amount * (parameter->maximum - parameter->value) : -amount * (parameter->minimum - parameter->value));
            times.push_back(time);
            values.push_back(std::clamp(value, std::min(parameter->minimum, parameter->maximum), std::max(parameter->minimum, parameter->maximum)));
        }
        if (const size_t keys = KeySamples(clip, channel.parameter, std::move(times), std::move(values), settings.keyError)) { ++result.parameters; result.keys += keys; }
    }
    return result;
}
}
