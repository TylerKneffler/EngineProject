#pragma once

#include "Core/Components/Component.h"
#include "Core/Components/PropertyMacros.h"
#include <glm/glm.hpp>
#include <string>

namespace Engine::Scene { class Scene; }

namespace Engine::Components
{
// On a background or foreground object of a 2D scene: in play it moves with the game camera by Factor of the
// camera's movement since play started (0: stays put like the level; 1: travels with the camera, infinitely far;
// 0.5: halfway; below 0: a foreground that passes faster). Repeat Width, when above 0, moves it by whole widths to
// stay round the camera, for a strip of copies (its children) at least the view plus one width wide.
class ParallaxLayer2D : public Engine::Core::Component
{
public:
    ParallaxLayer2D();
    ~ParallaxLayer2D() override;

    PROPERTY(Inspector, EditAnywhere, Category = "Parallax Layer 2D")
    glm::vec3 factor { 0.5f, 0.5f, 0.f };
    PROPERTY(Inspector, EditAnywhere, Category = "Parallax Layer 2D", ClampMin = "0")
    float repeatWidth = 0.f;

    void Start() override;
    void Update() override;
    void OnDestroy() override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;

    // Moves every layer of the scene for its camera where it is now (CameraFollow2D calls it after moving).
    static void FollowCamera(Engine::Scene::Scene& scene, Engine::Core::Object& camera);
    std::string Describe() const;

private:
    void Apply(const glm::vec2& cameraPosition);

    bool m_started = false;
    glm::vec2 m_start { 0.f }, m_cameraStart { 0.f }, m_lastCamera { 0.f };
};
}
