#pragma once

#include "Core/Audio/SpeechVisemes.h"
#include "Core/Model/Animation/AnimationClip.h"
#include <array>
#include <string>
#include <vector>

namespace Engine::Components { class ControlRig; }
// Speech onto a control rig's mouth: which controls make which mouth shape, and
// their keys in a clip.
namespace Engine::Components::LipSync
{
struct Channel
{
    std::string parameter;
    std::array<float, Engine::Audio::SpeechVisemes::Count> gains {};
};
// Visemes the rig has controls for ("Mouth A", "viseme_SS"), else the jaw and
// the mouth's width. Empty: the rig has no mouth.
std::vector<Channel> Map(const ControlRig& rig);

struct Settings
{
    float strength = 1.f;
    float start = 0.f;                  // seconds into the clip
    float keyError = .02f;              // how far keys that are left out may be from the curve
};
struct Result { size_t parameters = 0, keys = 0; };
// Replaces the keys these controls have during the recording.
Result Key(const ControlRig& rig, const std::vector<Engine::Audio::SpeechVisemes::Frame>& frames,
    Engine::Model::AnimationClip& clip, const Settings& settings = {});

// Values sampled over time as a parameter's keys: they replace those between the
// first and the last time. Used by recordings too.
size_t KeySamples(Engine::Model::AnimationClip& clip, const std::string& parameter,
    std::vector<float> times, std::vector<float> values, float error);
}
