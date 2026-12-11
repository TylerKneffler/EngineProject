#pragma once

#include <glm/glm.hpp>
#include <cstdint>
#include <string>
#include <vector>

namespace Engine::Graphics
{
class IGraphicsProvider;
}
namespace Engine::Core
{
class Object;
}

namespace Engine::Components::BridgeParts
{
// Generated bridge structure (BridgeCable, BridgeTower, BridgeTruss): triangles
// (three vertices each) with a normal per vertex, in the owning object's frame.
struct Part
{
    std::vector<glm::vec3> positions, normals;
    size_t Triangles() const { return positions.size() / 3; }
    void Append(const Part& other);
};

// A triangle wound to face `outward`.
void Triangle(Part& out, glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 na, glm::vec3 nb, glm::vec3 nc,
    glm::vec3 outward);
// A round tube along a polyline, smooth-shaded, closed at both ends.
void Tube(Part& out, const std::vector<glm::vec3>& path, float radius, int sides);
// A straight member of rectangular section from a to b (flat-shaded, closed):
// `width` across it sideways (horizontal where it can be), `depth` the other way.
void Beam(Part& out, glm::vec3 a, glm::vec3 b, float width, float depth);
// A closed solid between two quadrilaterals (bottom and top, corners in the
// same order), flat-shaded: a tapered leg or a block.
void Frustum(Part& out, const glm::vec3 (&bottom)[4], const glm::vec3 (&top)[4]);
void Box(Part& out, glm::vec3 low, glm::vec3 high);

// A runtime child object of `owner` drawing `part` with the material asset,
// colliding (a static mesh collider) when `collide`. Returns its object id, 0
// when nothing was built.
uint64_t AddChild(Engine::Core::Object& owner, const Part& part, const std::string& name,
    const std::string& material, bool collide, Engine::Graphics::IGraphicsProvider* provider);
}
