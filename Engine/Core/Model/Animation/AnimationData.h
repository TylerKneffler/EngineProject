#pragma once

#include <vector>
#include <string>

// Serializable animation channel data. Sampling and playback live in
// AnimationManager, not in this model type.
namespace Engine::Model
{
// How a key meets its neighbours: a straight line, a curve through it, level, the
// value kept until the next key, or slopes of its own.
enum class KeyEase { Linear, Smooth, Flat, Hold, Free };

struct AnimationChannel
{
    // Skew: what a bone's translation, rotation and scale cannot hold of its pose, as three columns that the
    // skin's bind pose is multiplied by (Skeleton::jointSkews). The bones below do not inherit it.
    enum class Path { Translation, Rotation, Scale, Weights, Skew };
    enum class Interpolation { Linear, Step, CubicSpline };
    unsigned nodeIndex = 0;
    // Name path from the model root. Numeric indices alone are not a
    // portable bone identity when a clip is used with another model.
    std::string targetPath;
    // Optional mesh object path for weights. Keeps separate primitives on the
    // same model node from overwriting each other's morph weights.
    std::string targetMesh;
    Path path = Path::Translation;
    Interpolation interpolation = Interpolation::Linear;
    unsigned valueWidth = 3;
    std::vector<float> times;
    std::vector<float> values;
    // Cubic splines edited here: how each key's tangents are made (AnimationCurve.h).
    // Empty for others, such as splines from a file.
    std::vector<KeyEase> eases;
};

struct AnimationLayer
{
    std::string clip;
    float weight = 1.f;
    float speed = 1.f;
    float time = 0.f;
    bool enabled = true;
    bool looping = true;
    bool additive = false;
    std::vector<unsigned> nodeMask;
    float startSeconds = 0.f;
    int repeatCount = 0;
};
}

