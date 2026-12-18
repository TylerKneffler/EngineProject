#pragma once
#include "Core/Rendering/SceneRenderer.h"

#include <glm/glm.hpp>
#include <memory>
#include <vector>

namespace Engine::Graphics { class IGraphicsContext; class IGraphicsTexture; }
namespace Engine::Core { class Object; }
namespace Engine::Components { class Texture; class ParticleEmitter; }
namespace Engine::Scene { class Scene; }

namespace Engine::Rendering
{
// What the particle pass draws, read from the emitters when the frame is
// prepared (plan A2), so recording never walks the live emitters or their
// particle arrays. Records match Particle.hlsl's vertex layout.
struct ParticleFrame
{
    struct Record { glm::vec4 positionSize, colorAlpha, rotation; };
    struct Batch
    {
        uint32_t first = 0, count = 0;
        // The emitter texture's GPU texture when the frame was prepared (A5).
        std::shared_ptr<Engine::Graphics::IGraphicsTexture> texture;
        bool alphaBlend = false;
        const Engine::Core::Object* owner = nullptr;
        float softness = 0.f, nearFadeDistance = 0.f;
        bool textured = false;   // the emitter has a texture (resident or not)
        int sortingLayer = 0;    // ParticleEmitter::GetSortingOrder, for 2D views
        float sortDepth = 0.f;   // its object's world z
        int sheetColumns = 1, sheetRows = 1;   // record rotation.y is the frame
    };
    struct FluidSample { glm::vec4 positionAge, velocityLife, colorSize; glm::uvec4 meta; };
    struct FluidSurface
    {
        std::vector<FluidSample> samples;   // [0].meta.x = sample count
        const Engine::Core::Object* owner = nullptr;
        float opacity = 0.f;
        uint32_t particleCount = 0;
        int sortingLayer = 0;
        float sortDepth = 0.f;
    };
    struct GpuEmitter
    {
        const Engine::Components::ParticleEmitter* emitter = nullptr;   // its GPU draw buffer
        const Engine::Core::Object* owner = nullptr;
        std::shared_ptr<Engine::Graphics::IGraphicsTexture> texture;   // as Batch::texture
        float opacity = 0.f;
        bool alphaBlend = false;
        bool textured = false;   // as Batch::textured
        int sortingLayer = 0;
        float sortDepth = 0.f;
    };
    std::vector<Record> records;
    std::vector<Batch> batches;
    std::vector<FluidSurface> fluidSurfaces;
    std::vector<GpuEmitter> gpuEmitters;
};

class SceneRendererParticles
{
public:
    using Scene = Engine::Scene::Scene;
    // Owner thread, before recording (PrepareTexture loads emitter textures).
    static void Snapshot(SceneRenderer& renderer, ParticleFrame& frame);
    static void RecordGpuSimulation(SceneRenderer& renderer, Engine::Graphics::IGraphicsContext* context);
    static void Render(SceneRenderer& renderer, Engine::Graphics::IGraphicsContext* context,
        const glm::mat4& viewProjection, const glm::mat4& view,
        ParticleSortWindow* window = nullptr, bool all = true, int layer = 0, float depth = 0.f);
    // The view's emitters' sort keys (2D views).
    static void PrepareSortWindow(SceneRenderer& renderer, ParticleSortWindow& window);
};
}
