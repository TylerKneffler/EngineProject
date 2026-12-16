#include "Editor/Core/DecalPlacement.h"

#include "Core/Components/Decals/Decal.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"

#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/euler_angles.hpp>
#include <cmath>
#include <filesystem>

namespace Engine::Editor
{
using Engine::Components::Decal;

glm::mat3 DecalBasis(const glm::vec3& normal, const glm::vec3& forward, float degrees)
{
    const glm::vec3 z = glm::normalize(normal);
    glm::vec3 up = std::abs(z.y) < .7f ? glm::vec3(0.f, 1.f, 0.f) : forward;
    up -= z * glm::dot(up, z);
    if (glm::dot(up, up) < 1e-8f)
    {
        up = std::abs(z.x) < .9f ? glm::vec3(1.f, 0.f, 0.f) : glm::vec3(0.f, 0.f, 1.f);
        up -= z * glm::dot(up, z);
    }
    glm::vec3 y = glm::normalize(up);
    glm::vec3 x = glm::cross(y, z);
    const float angle = glm::radians(degrees);
    const glm::vec3 turnedY = y * std::cos(angle) + x * std::sin(angle);
    y = glm::normalize(turnedY);
    x = glm::cross(y, z);
    return glm::mat3(x, y, z);
}

float DecalImageAspect(const std::string& path)
{
    static std::string cachedPath;
    static float cachedAspect = 1.f;
    if (path.empty()) return 1.f;
    if (path == cachedPath) return cachedAspect;
    cachedPath = path;
    cachedAspect = 1.f;
    const auto texture = Engine::Components::Texture::DecodeDetached(
        Engine::Components::Mesh::ResolveFilePath(path));
    if (texture && texture->GetWidth() > 0 && texture->GetHeight() > 0)
        cachedAspect = float(texture->GetHeight()) / float(texture->GetWidth());
    return cachedAspect;
}

Engine::Core::Object* PlaceDecal(Engine::Scene::Scene& scene, const DecalBrush& brush, const glm::dvec3& position,
    const glm::vec3& normal, const glm::vec3& forward, float degrees)
{
    const glm::mat3 placed = DecalBasis(normal, forward, degrees);
    // Placed decals gather under one group object at the scene root.
    Engine::Core::Object* group = nullptr;
    for (const auto& object : scene.GetObjects())
        if (object && !object->Parent && !object->runtimeOnly && object->name == "Decals")
        { group = object.get(); break; }
    if (!group) group = scene.AddObject("Decals");
    const bool identityGroup = group->transform.position == glm::dvec3(0.0) &&
        group->transform.rotation == glm::vec3(0.f) && group->transform.scale == glm::vec3(1.f);

    auto* object = scene.AddObject(brush.image.empty() ? std::string("Decal")
        : std::filesystem::path(brush.image).stem().string());
    if (identityGroup) scene.SetParentLocal(object, group);
    object->transform.position = position;
    float z = 0.f, y = 0.f, x = 0.f;
    glm::extractEulerAngleZYX(glm::mat4(placed), z, y, x);
    object->transform.rotation = {x, y, z};
    object->transform.scale = glm::vec3(1.f);
    auto* decal = object->AddComponent<Decal>();
    decal->image = brush.image;
    decal->tint = brush.tint;
    decal->opacity = brush.opacity;
    decal->width = brush.width;
    decal->height = brush.height;
    decal->depth = brush.depth;
    decal->surfaceOffset = brush.surfaceOffset;
    decal->projectOnObjects = brush.onObjects;
    decal->projectOnTerrain = brush.onTerrain;
    return object;
}
}
