#pragma once

#include <glm/glm.hpp>
#include <cstdint>
#include <memory>
#include <vector>

namespace Engine::Core { class Object; }
namespace Engine::Components { class Mesh; }

namespace Engine::Editor
{
// Picking on impostors (Core/Components/Mesh/Impostor.h). Their mesh is a stand-in the vertex shader
// turns to the camera (ObjectVertex.hlsli), so a ray tests the picture they show: the view nearest
// the camera's direction and its alpha.
class ImpostorPick
{
public:
    // The object draws an impostor that turns to the camera (cross planes are ordinary geometry).
    static bool IsImpostor(const Engine::Core::Object& object);
    // Cached by mesh and texture; null when the mesh is not such an impostor.
    static std::shared_ptr<const ImpostorPick> For(const Engine::Core::Object& object, const Engine::Components::Mesh& source);
    static void ClearCache();

    // Distance along the unit ray to the picture of an impostor placed with `world`, else FLT_MAX.
    // reach: radians round the ray that still hit, so a tree a few pixels tall can be clicked.
    float Intersect(const glm::mat4& world, const glm::vec3& origin, const glm::vec3& direction, float reach) const;

private:
    glm::vec3 m_center{0.f};
    float m_radius = 0.f;
    int m_views = 0, m_layout = 0;
    // Alpha of the atlas at no more than 1024 pixels a side; empty: the whole disc counts.
    int m_side = 0;
    std::vector<uint8_t> m_alpha;
    float m_cutoff = .5f;
};
}
