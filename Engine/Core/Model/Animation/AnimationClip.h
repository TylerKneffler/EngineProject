#pragma once

#include "Core/Model/Animation/AnimationData.h"
#include "Core/Components/ComponentReference.h"
#include "Core/Serialization/Json.h"
#include <string>
#include <vector>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace Engine::Model
{
// Serializable clip data owned by AnimationManager. Not a scene component.
struct AnimationClip
{
    struct VisibilityKey
    {
        float time = 0.f;
        bool visible = true;
    };
    struct IkSwitchKey
    {
        float time = 0.f;
        std::string name;
        bool enabled = true;
    };
    struct TrackEase
    {
        KeyEase ease = KeyEase::Linear;
        float in = 0.f, out = 0.f;  // Free: value per second, before and after the key
    };
    struct ComponentMorphTrack
    {
        std::string name;
        std::vector<float> times;
        std::vector<float> weights;
        std::vector<TrackEase> eases;   // one for each key, or empty: straight lines
    };
    struct LimbKey
    {
        enum class Space { Body, Local, World, Prop };
        float time = 0.f;
        glm::vec3 target { 0.f }; // In the selected control space.
        glm::vec3 pole { 0.f };
        glm::quat rotation { 1.f, 0.f, 0.f, 0.f };
        float blend = 0.f;
        Space space = Space::Body;
        int spaceNode = -1; // Model node used by Prop.
        Engine::Core::ComponentReference propReference { "Transform" };
    };
    struct LimbTrack
    {
        unsigned upper = 0, lower = 0, tip = 0;
        std::vector<LimbKey> keys;
    };
    struct ControllerKey
    {
        enum class Space { World, Body };
        float time = 0.f;
        bool active = false;
        bool fixedPosition = false;
        bool fixedRotation = false;
        glm::vec3 target{0.f};
        glm::vec3 fixedTarget{0.f};
        glm::vec3 fixedRotationEuler{0.f};
        glm::vec3 pole{0.f};
        // Older clips stored world-space targets without a space field.
        Space space = Space::World;
    };
    struct ControllerTrack
    {
        unsigned node = 0;
        std::vector<ControllerKey> keys;
    };
    std::string clipName;
    float duration = 0.f;
    bool looping = true;
    enum class RigIkOverride { UseModel, Disabled, Enabled };
    RigIkOverride rigIkOverride = RigIkOverride::UseModel;
    // It keys the controls of the character's own rig, which then poses the bones (ControlRig::rigFile).
    bool movesRigControls = false;
    bool LeavesBonesToRig() const { return movesRigControls || channels.empty(); }
    std::vector<AnimationChannel> channels;
    std::vector<VisibilityKey> visibility;
    std::vector<IkSwitchKey> ikSwitches;
    std::vector<ComponentMorphTrack> componentMorphs;
    // ControlRig parameters: the parameter's name, its keys and values.
    std::vector<ComponentMorphTrack> rigParameters;
    std::vector<LimbTrack> limbs;
    std::vector<ControllerTrack> controllers;

    static LimbKey SampleLimb(const LimbTrack& track, float time);
    static ControllerKey SampleController(const ControllerTrack& track,
        float time);

    Engine::Serialization::JsonValue Serialize() const;
    void Deserialize(const Engine::Serialization::JsonValue& value);
};
}
