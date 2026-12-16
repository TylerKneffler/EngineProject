#pragma once

#include <glm/glm.hpp>
#include <string>

namespace Engine::Core { class Object; }
namespace Engine::Scene { class Scene; }

// Putting a decal on a surface: what the Scene View's decal tool does on a
// click, also for 'engine decal place'.
namespace Engine::Editor
{
struct DecalBrush
{
    std::string image;
    glm::vec3 tint{1.f};
    float opacity = 1.f;
    float width = 1.5f, height = 1.5f;      // metres
    float depth = .5f;
    float surfaceOffset = .01f;
    bool onObjects = true, onTerrain = true;
};

// The decal's frame on a surface: Z along the normal, Y the image's up
// (world up on walls; along `forward`, away from the viewer, on floors and
// ceilings), turned `degrees` about the normal.
glm::mat3 DecalBasis(const glm::vec3& normal, const glm::vec3& forward, float degrees);

// The image's height / width, 1 when unreadable (decoded once per image chosen).
float DecalImageAspect(const std::string& path);

// Adds a Decal object standing on the surface, under the scene's "Decals" object.
Engine::Core::Object* PlaceDecal(Engine::Scene::Scene& scene, const DecalBrush& brush, const glm::dvec3& position,
    const glm::vec3& normal, const glm::vec3& forward, float degrees);
}
