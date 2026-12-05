#pragma once

#include "Core/Components/Component.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <string>

namespace Engine::Components
{
// A door leaf that opens and closes: the object turns about its own pivot (the hinge, at the
// leaf's foot) by `swing` degrees at open = 1, or, with `lift`, rolls up (a shop's roll gate:
// raised by lift x open and shortened toward its top). `open` is its state, 0 closed .. 1 fully
// open; a door script sets it (SetOpen). The pose it opens from is the object's own when the door
// starts, or the one a spawner gives (SetClosedPose: BuildingAssembly's kit and interior doors).
//
// A building's doors are runtime objects made from the building's settings: their state is the
// building's (BuildingAssembly::doorStates, by `key`); editing `open` on one in the editor writes
// it there, so it is saved with the building.
class Door final : public Engine::Core::Component
{
public:
    Door();

    float open = 0.f;     // 0 closed .. 1 fully open
    float swing = 90.f;   // degrees turned about +y at open = 1 (sign: which way)
    float lift = 0.f;     // m: > 0, a roll gate raised this far at open = 1 instead of turning

    // The building door's key (BuildingAssembly door states); empty for a door of its own.
    std::string key;

    void SetClosedPose(const glm::vec3& position, const glm::vec3& rotation, const glm::vec3& scale);
    void SetOpen(float amount);
    // Puts the object at its closed pose opened by `open`.
    void Apply();

    void Start() override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;
    bool RequiresUpdate() const override { return false; }

private:
    bool m_hasPose = false;
    glm::vec3 m_position{0.f}, m_rotation{0.f}, m_scale{1.f};
};
}
