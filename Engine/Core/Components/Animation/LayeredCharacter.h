#pragma once
#include "Core/Component.h"
#include <string>
#include <vector>

namespace Engine::Components
{
class ControlRig;
// What only a character made of drawn layers has: Sprites below this object, named by
// what they show ("Face", "Eye L", "Hair Front"). Beside the ControlRig on the same
// object, whose bones, warps and board its buttons make (SpriteRigBuilder).
class LayeredCharacter final : public Engine::Core::Component
{
public:
    // How a part of the head moves when it turns.
    struct Part
    {
        std::string name;       // of its object
        float depth = 0.f;      // how far it stands off the head's surface, in head radii
        bool behind = false;    // hangs behind the head
    };

    LayeredCharacter();
    // Degrees the drawn head turns to each side, on a ball (1) or a card (0).
    float turnDegrees = 30.f, turnRoundness = .6f;
    std::vector<Part> parts;    // filled when the character is rigged

    Part* FindPart(const std::string& name);
    // The object's own ControlRig, made when it has none.
    ControlRig* Rig();

    bool RequiresUpdate() const override { return false; }
    JsonValue Serialize() const override;
    void Deserialize(const JsonValue& value) override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;
    std::vector<Action> GetActions() override;
};
}
