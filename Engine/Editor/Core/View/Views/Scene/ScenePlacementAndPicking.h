#pragma once

#include "Editor/UI/IEditorUi.h"
#include <glm/glm.hpp>
#include <cstdint>

namespace Engine::Core { class Object; }
namespace Engine::Components { class TerrainManager; }
namespace Engine::Scene { class Scene; }

namespace Engine::Editor
{
class ScenePlacementAndPicking
{
public:
    static void PrepareSkinnedGeometry(const Engine::Scene::Scene& scene);
    static void ClearCaches();
    // Hits only terrain meshes belonging to the selected terrain or manager.
    // No editor grid fallback: object paint must land on a real surface.
    static bool FindTerrainPlacement(const Engine::Scene::Scene& scene,
        const Engine::Core::Object* terrainRoot,
        const EditorUiVec2& mousePos, const EditorUiVec2& viewportSize,
        glm::vec3& placement, glm::vec3& normal);
    // Sculpt/paint brush target: the nearest height-field hit among enabled
    // Terrain cells at or below terrainRoot, in world space.
    static bool FindTerrainSurfaceHit(const Engine::Scene::Scene& scene,
        const Engine::Core::Object* terrainRoot,
        const EditorUiVec2& mousePos, const EditorUiVec2& viewportSize,
        glm::dvec3& hit);
    // Decal painting target: the nearest surface under the mouse, on any
    // paintable mesh (Decal::IsPaintable: placed objects, instanced layers,
    // shared prefab parts) or on a terrain manager's field, in world space,
    // with the surface normal turned toward the camera. `object`: the mesh's
    // object (null on terrain).
    static bool FindSurfaceHit(const Engine::Scene::Scene& scene,
        const EditorUiVec2& mousePos, const EditorUiVec2& viewportSize,
        glm::dvec3& hit, glm::vec3& normal, const Engine::Core::Object** object = nullptr);
    // Volume sculpting target: the first crossing of the manager's terrain
    // field (TerrainField::Raycast: seed ground and volume edits, so carved
    // holes and overhangs), in world space, with the surface normal (world).
    static bool FindFieldSurfaceHit(const Engine::Scene::Scene& scene,
        Engine::Components::TerrainManager& manager,
        const EditorUiVec2& mousePos, const EditorUiVec2& viewportSize,
        glm::dvec3& hit, glm::vec3& normal);
    // Returns the last completed hover only while its camera, pose, and scene
    // snapshot still match. A new query is queued when any input changes.
    static Engine::Core::Object* PickObjectHoverAsync(
        const Engine::Scene::Scene& scene, const EditorUiVec2& mousePos,
        const EditorUiVec2& viewportSize);
    static bool FindPrefabPlacement(const Engine::Scene::Scene& scene,
        const Engine::Core::Object* prefabPreview,
        const EditorUiVec2& mousePos,
        const EditorUiVec2& viewportSize,
        glm::vec3& placement);

    static Engine::Core::Object* PickObjectInViewport(
        const Engine::Scene::Scene& scene,
        const EditorUiVec2& mousePos,
        const EditorUiVec2& viewportSize,
        bool preserveMeshChild = false,
        uint64_t* pickedPlacementId = nullptr);
    // What a click on PickObjectInViewport's answer selects: for one of a terrain layer's
    // placements its own handle object (TerrainPlacementHandle), so the gizmo and outline act on
    // it alone, also where an impostor or far tree stands for it. A far one's cell loads first
    // (loadedCell). Null: the placement is gone.
    static Engine::Core::Object* SelectableObject(Engine::Scene::Scene& scene,
        Engine::Core::Object* picked, uint64_t placementId, bool* loadedCell = nullptr);
    static Engine::Core::Object* PickBoneInViewport(
        const Engine::Scene::Scene& scene,
        const EditorUiVec2& mousePos,
        const EditorUiVec2& viewportSize);
    static Engine::Core::Object* PickSkinnedBoneInViewport(
        const Engine::Scene::Scene& scene,
        const EditorUiVec2& mousePos,
        const EditorUiVec2& viewportSize);
};
}
