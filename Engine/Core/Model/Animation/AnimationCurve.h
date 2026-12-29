#pragma once

#include "Core/Model/Animation/AnimationClip.h"
#include <glm/glm.hpp>
#include <optional>
#include <string>

// How keys meet: the slopes of eased keys and the curve through them. Parameter
// and morph tracks work them out while sampling; bone channels store them as the
// tangents of a cubic spline, which glTF files have too, and remember in their
// eases how each key was set, so that the tangents follow when keys move.
namespace Engine::Model::AnimationCurve
{
const char* EaseName(KeyEase ease);
std::optional<KeyEase> EaseFromName(const std::string& name); // in any case

// ---- Tracks ----
using Track = AnimationClip::ComponentMorphTrack;
KeyEase EaseOf(const Track& track, size_t key);
void SetEase(Track& track, size_t key, AnimationClip::TrackEase ease);
// Value per second just before and just after a key.
glm::vec2 Slopes(const Track& track, size_t key);
float Sample(const Track& track, float time);
// Between two keys of a curve with these slopes.
float Hermite(float first, float outSlope, float second, float inSlope, float span, float amount);

// ---- Bone channels ----
void Sample(const AnimationChannel& channel, float time, std::vector<float>& result);
KeyEase EaseOf(const AnimationChannel& channel, size_t key);
// Turns a straight channel into a curve that still looks the same.
bool MakeEased(AnimationChannel& channel);
bool SetEase(AnimationChannel& channel, size_t key, KeyEase ease);
// After keys were added, moved, changed or removed. Free keys keep their tangents;
// a channel with only straight keys becomes a plain one again.
void RefreshTangents(AnimationChannel& channel);
// The place of a key's values in the channel.
size_t ValueOffset(const AnimationChannel& channel, size_t key);
}
