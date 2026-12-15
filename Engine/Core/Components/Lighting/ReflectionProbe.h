#pragma once

#include "Core/Components/Component.h"
#include "Core/Components/PropertyMacros.h"
#include <cstdint>
#include <glm/glm.hpp>
#include <string>

namespace Engine::Components
{
// A box that reflects its own surroundings instead of the sky: an
// environment captured from inside it (Rendering > Lighting > Bake
// Reflection Probes) and stored as an equirectangular .hdr beside the scene.
// Overlapping probes blend, the smallest box first.
class ReflectionProbe final : public Engine::Core::Component
{
public:
    ReflectionProbe();

    // The box, in the object's space (its rotation and scale apply).
    PROPERTY(Inspector,EditAnywhere,Category="Reflection Probe")
    glm::vec3 size{10.f,5.f,10.f};
    // World metres outside the box over which the probe fades out.
    PROPERTY(Inspector,EditAnywhere,Category="Reflection Probe")
    float fadeDistance=1.f;
    // Where the environment is captured from, relative to the object.
    PROPERTY(Inspector,EditAnywhere,Category="Reflection Probe")
    glm::vec3 captureOffset{0.f};
    PROPERTY(Inspector,EditAnywhere,Category="Reflection Probe")
    float intensity=1.f;
    // Reflections meet the walls of the box (parallax) instead of being
    // infinitely far away. Off for open spaces without walls near the box.
    PROPERTY(Inspector,EditAnywhere,Category="Reflection Probe")
    bool boxProjection=true;
    // Pixels along one face of the captured cube: 64, 128 or 256.
    PROPERTY(Inspector,EditAnywhere,Category="Reflection Probe")
    int resolution=128;
    // Equirectangular environment; baking writes it, or any .hdr by hand.
    PROPERTY(Inspector,EditAnywhere,Category="Reflection Probe")
    std::string cubemap;

    // 64, 128 or 256, whatever the field holds.
    uint32_t FaceResolution() const;
    glm::vec3 CapturePosition() const;

    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;
};
}
