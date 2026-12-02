#pragma once
#include "Engine/Editor/Core/Mesh/MeshCombine.h"
#include "Engine/Editor/Core/Mesh/MaterialMerge.h"
#include "Engine/Editor/Core/Mesh/MeshBoolean.h"

#include <filesystem>
#include <string>
#include <vector>

namespace Engine::Scene { class Scene; }
namespace Engine::Core { class Object; }

// Combine into mesh, object level (Tools > Combine into mesh; EditorState::
// CombineSelectionIntoMesh is the editor's wrapper): the selected objects'
// meshes (their hierarchies included) become one mesh per material and LOD
// level (MeshCombine.h), written as .mesh files and placed as a new object with
// copies of the materials and, optionally, the colliders. The originals are
// disabled or deleted.
namespace Engine::Editor
{
struct ObjectCombineSettings
{
    MeshCombineOptions geometry;
    enum class Originals : int { Disable = 0, Delete = 1 };
    Originals originals = Originals::Disable;
    // The result's origin: the selection's bounds (bottom centre), the first
    // selected object (without its scale), or the world origin.
    enum class Pivot : int { BoundsBottom = 0, FirstSelected = 1, WorldOrigin = 2 };
    Pivot pivot = Pivot::BoundsBottom;
    bool keepColliders = true;   // copies of the parts' colliders under the result
    bool combineLods = true;     // a level per Mesh.lodMeshes level of the parts
    // Merge materials that differ only in colours and textures (MaterialMerge.h):
    // colours into vertex colours, textures into atlases.
    bool mergeMaterials = false;
    MaterialMergeOptions atlas;
    std::string name;            // empty: from the first selected object
};

struct ObjectCombinePreview
{
    size_t objects = 0, parts = 0, materials = 0, triangles = 0, vertices = 0, levels = 1;
    size_t mergedMaterials = 0;  // materials left when similar ones merge
    size_t skipped = 0;          // instanced, skinned, morphing or empty meshes
    std::string problem;         // why it cannot run (empty: it can)
};

ObjectCombinePreview PreviewObjectCombine(const std::vector<Engine::Core::Object*>& selection);

// folder: where the .mesh files go (inside assetsRoot, whose "Assets/" paths
// the meshes are saved under). Returns the result's root, null on failure;
// report says what it did or why not.
Engine::Core::Object* CombineObjects(Engine::Scene::Scene& scene,
    const std::vector<Engine::Core::Object*>& selection, const ObjectCombineSettings& settings,
    const std::filesystem::path& folder, const std::filesystem::path& assetsRoot, std::string& report);

// Mesh boolean, object level (Tools > Mesh boolean; EditorState::
// BooleanSelection): the first selected object is the target, the others are
// cutters (or more solids for union and intersect); each object's meshes, its
// hierarchy included, make one solid (MeshBoolean.h). The result is written
// like a combine's (one mesh per material) and placed at the target's
// position; the originals are disabled or deleted. LOD levels are not carried.
struct ObjectBooleanSettings
{
    MeshBooleanOperation operation = MeshBooleanOperation::Difference;
    MeshBooleanOptions geometry;
    ObjectCombineSettings::Originals originals = ObjectCombineSettings::Originals::Disable;
    std::string name;   // empty: from the target
};

struct ObjectBooleanPreview
{
    size_t objects = 0, parts = 0, triangles = 0;
    size_t skipped = 0;     // instanced, skinned, morphing or empty meshes
    std::string target;     // the first selected object's name
    std::string problem;    // why it cannot run (empty: it can)
};

ObjectBooleanPreview PreviewObjectBoolean(const std::vector<Engine::Core::Object*>& selection);

Engine::Core::Object* BooleanObjects(Engine::Scene::Scene& scene,
    const std::vector<Engine::Core::Object*>& selection, const ObjectBooleanSettings& settings,
    const std::filesystem::path& folder, const std::filesystem::path& assetsRoot, std::string& report);
}
