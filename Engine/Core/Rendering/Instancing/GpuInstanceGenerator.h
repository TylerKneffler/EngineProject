#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <memory>

namespace Engine::Graphics { class IGraphicsBuffer; }

namespace Engine::Rendering
{
// Instances a compute shader makes every frame, with no CPU placements. A
// carrier Mesh (one template, one dummy placement, Mesh::instanceGenerator)
// draws through the ordinary instanced batch path, but its visible list is
// written by the generator's shader instead of the placement cull. The owner
// keeps `data` current; its layout and the instance record are between the
// generator's shader and the carrier's material shader. Camera passes only.
class GpuInstanceGenerator
{
public:
    virtual ~GpuInstanceGenerator() = default;

    // The compute shader, as RenderUtilities EngineShaderPath names it
    // (Shaders/<Name>/<Name>.hlsl), entry point CSMain: t0 and t1 the data,
    // t2 last frame's depth (the data when there is none), u0 the visible
    // list. The same for the generator's life.
    virtual const char* Shader() const = 0;

    struct View
    {
        glm::mat4 viewProjection{1.f};
        glm::vec3 cameraPosition{0.f};
        uint32_t objectSlot = 0, indexCount = 0;   // for the draw arguments and records
        bool occlusion = false;                    // t2 holds depth to test against
    };
    // One group with the reset constants, then `groups` with the generate ones.
    struct Dispatch
    {
        uint32_t groups = 0, constantSize = 0;
        std::array<uint8_t, 128> reset{}, generate{};
    };
    virtual Dispatch Prepare(const View& view) const = 0;

    std::shared_ptr<Engine::Graphics::IGraphicsBuffer> data;   // null: draws nothing
    // Instances the visible list can hold (more are dropped).
    uint32_t capacity = 0;
    // Set by the renderer when it cannot run the generator (no indirect draws
    // or instance culling, or its shader failed to build); the owner then
    // draws another way.
    bool unavailable = false;
};
}
