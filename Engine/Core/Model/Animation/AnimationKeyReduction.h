#pragma once

#include "Core/Model/Animation/AnimationClip.h"
#include <functional>
#include <vector>

namespace Engine::Components { class Model; }
namespace Engine::Model
{
// Removes keys that playback does not need: those that lie, within an error, on
// the line between the keys that stay. Importers sample curves many times a
// second, since channels play as straight lines; most samples are such keys.
struct AnimationKeyReduction
{
    bool enabled = true;
    float rotationDegrees = .05f;
    float positionPercent = .02f;   // of the model's size
    float valuePercent = .1f;       // scale and morph weights, of 1

    struct Count
    {
        size_t before = 0, after = 0;
        Count& operator+=(const Count& other) { before += other.before; after += other.after; return *this; }
    };

    // A node at rest, for what a position error is measured against.
    // parentScale is 0 where the model has no such node.
    struct RestNode { glm::vec3 place { 0.f }; float parentScale = 0.f; };
    static float LargestScale(const glm::mat4& matrix);
    static std::vector<RestNode> RestNodes(const Engine::Components::Model& model);

    // How far a node's translation may move in its parent's units.
    using PositionError = std::function<float(unsigned node)>;
    PositionError Positions(const std::vector<RestNode>& nodes) const;

    // One channel. A key time of the source is preferred to one between two;
    // authored (sorted) may be null. positionError is only read for translations.
    // Curved channels (cubic spline) stay as they are.
    Count Reduce(AnimationChannel& channel, float positionError, const std::vector<float>* authored = nullptr) const;
    // A clip's bone and mesh channels and its component morphs. Limb, controller,
    // switch and control rig keys are set by hand and stay.
    Count Reduce(AnimationClip& clip, const PositionError& positionError, const std::vector<float>* authored = nullptr) const;
};
}
