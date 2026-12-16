#pragma once

#include <glm/glm.hpp>

#include <array>
#include <functional>
#include <memory>

namespace Engine::Scene { class Scene; }

namespace Engine::Rendering
{
// What bends vertices near the camera (characters walking through plants):
// eight vectors of ObjectData (grassCapsules, their count in grassAnimation.w)
// for material shaders that define MATERIAL_VERTEX_BEND and implement
// MaterialVertexBend (Object.hlsl). The vectors' meaning is between the
// registered source and those shaders; the engine registers none.
struct VertexBendData
{
    std::array<glm::vec4, 8> data{};
    unsigned count = 0;
};

struct VertexBendSource
{
    // Once per frame on the simulation side: what the scene holds now, never
    // changed afterwards (a frame may still record beside the next update).
    std::function<std::shared_ptr<const void>(const Engine::Scene::Scene&)> capture;
    // While recording, per view: the vectors for a camera, from what capture returned.
    std::function<VertexBendData(const void* captured, const glm::vec3& camera)> select;
};
}
