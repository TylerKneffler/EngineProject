#pragma once

#include "Core/Components/Component.h"
#include "Core/Components/PropertyMacros.h"
#include <glm/glm.hpp>
#include <string>

namespace Engine::Components
{
// A light for 2D scenes. Once a scene has one, lit sprites and tilemaps (Sprite/Tilemap "Lit") show the
// sum of the Global lights' colour plus every Point and Spot light reaching them; with none they draw
// unlit, as before. Point and Spot lights cast shadows from ShadowCaster2D outlines when Casts Shadows is on.
class Light2D : public Engine::Core::Component
{
public:
    enum class Type { Global = 0, Point = 1, Spot = 2 };

    Light2D();

    PROPERTY(Inspector, EditAnywhere, Category = "Light 2D")
    int lightType = static_cast<int>(Type::Point);
    PROPERTY(Inspector, EditAnywhere, Category = "Light 2D")
    glm::vec3 color { 1.f, 1.f, 1.f };
    PROPERTY(Inspector, EditAnywhere, Category = "Light 2D", ClampMin = "0")
    float intensity = 1.f;
    // Point and Spot: world units from the light where it reaches 0; full strength inside Inner Radius.
    PROPERTY(Inspector, EditAnywhere, Category = "Light 2D", ClampMin = "0")
    float radius = 5.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Light 2D", ClampMin = "0")
    float innerRadius = 0.f;
    // The fall-off's curve between the radii: 1 linear, 2 quadratic (softer centre, quicker edge).
    PROPERTY(Inspector, EditAnywhere, Category = "Light 2D", ClampMin = "0.1")
    float falloff = 2.f;
    // Spot: the cone's full angle in degrees round the object's +X (turned by its z rotation), and
    // the inner angle of full strength.
    PROPERTY(Inspector, EditAnywhere, Category = "Light 2D", ClampMin = "0", ClampMax = "360")
    float angle = 60.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Light 2D", ClampMin = "0", ClampMax = "360")
    float innerAngle = 40.f;
    // Normal-mapped sprites: how far in front of the sprites the light sits (world units).
    PROPERTY(Inspector, EditAnywhere, Category = "Light 2D", ClampMin = "0.01")
    float height = 1.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Light 2D")
    bool castsShadows = false;
    // How dark a shadow is: 1 none of this light, 0.5 half.
    PROPERTY(Inspector, EditAnywhere, Category = "Light 2D", ClampMin = "0", ClampMax = "1")
    float shadowStrength = 1.f;

    Type GetType() const;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;
    std::string Describe() const;
};
}
