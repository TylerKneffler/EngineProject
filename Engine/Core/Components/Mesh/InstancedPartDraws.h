#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Engine::Core { class Object; }
namespace Engine::Graphics { class IGraphicsProvider; }

namespace Engine::Components
{
class Mesh;

// Instanced draws of a component's own placements of shared meshes (an
// assembled building's modules, a road kit's signs and lights): each part is
// one mesh file at one distance level (or every distance), on one material,
// drawn at every transform given (the owner's frame). In a running scene the
// draws are shared prefab parts (SharedPrefabParts, world space), so every
// owner using a mesh draws it together; in the editor each owner keeps
// runtime objects under it (picking, live edits). Mesh files are loaded once
// per graphics provider and shared while drawn.
class InstancedPartDraws
{
public:
    struct Part
    {
        std::string mesh, material;
        int band = -1;          // -1: every distance; else the level of a `bands`-level chain
        int bands = 1;
        glm::vec2 distances{0.f};
        // The owner's frame. Parts with the same list and level count share
        // placement records (the GPU picks a level per placement).
        const std::vector<glm::mat4>* transforms = nullptr;
        // Placements past this distance from the camera are not drawn (per
        // instance, on the GPU); 0: any distance.
        float cullDistance = 0.f;
        float mergeCell = 0.f;       // shared parts: SharedPrefabParts::Part::mergeCell
        // Shared parts with a cullDistance: SharedPrefabParts::Part::nearCell / nearMargin
        // (listed only near the camera; nearCell 0: off).
        float nearCell = 0.f, nearMargin = 32.f;
        bool castShadows = true;     // false: no sun shadows (pieces inside a closed shell)
        // Sun shadows: placements cast out to this distance from the camera (0: any; on the
        // GPU, fading over the last tenth), and only `shadowBand` casts, at every distance
        // (-1: the band drawn there).
        float shadowDistance = 0.f;
        int shadowBand = -1;
        uint8_t debugCategory = 0;   // Mesh::debugCategory
    };

    // Replaces the draws. `keyPrefix` names the owner kind in shared part keys
    // and object names ("BuildingAssembly"). Throws on a mesh or material
    // that cannot be loaded (the caller clears and reports).
    // waitForMeshes false (running scenes): a mesh not loaded yet is loaded on
    // a worker and its parts are left out of this build (MeshesPending); build
    // again once MeshesArrived. A first visit to a building's interior loaded
    // hundreds of furniture meshes on the scene thread (~0.9 ms each, frames of
    // 50-200 ms in the city, 2026-12-05).
    void Build(Engine::Core::Object& owner, Engine::Graphics::IGraphicsProvider* provider,
        const std::vector<Part>& parts, bool shared, const std::string& keyPrefix, bool waitForMeshes = true);
    bool MeshesPending() const { return !m_waitingMeshes.empty(); }
    bool MeshesArrived() const;
    void Clear(Engine::Core::Object* owner);
    // Runtime objects, or shared blocks in a running scene.
    size_t Count() const { return m_objects.size() + m_sharedBlocks.size(); }
    // Whether a runtime object of the last build is gone (the scene removed it).
    bool Missing(const Engine::Core::Object& owner) const;

    static std::shared_ptr<Mesh> LoadSharedMesh(Engine::Graphics::IGraphicsProvider* provider, const std::string& path);
    // The loaded mesh, or null while it loads on a worker (started by the first request).
    static std::shared_ptr<Mesh> RequestSharedMesh(Engine::Graphics::IGraphicsProvider* provider, const std::string& path);
    static bool SharedMeshLoaded(Engine::Graphics::IGraphicsProvider* provider, const std::string& path);

private:
    std::vector<uint64_t> m_objects;
    std::vector<std::shared_ptr<void>> m_sharedBlocks;
    Engine::Graphics::IGraphicsProvider* m_waitingProvider = nullptr;
    std::vector<std::string> m_waitingMeshes;
};
}
