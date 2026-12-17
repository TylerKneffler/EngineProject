#pragma once

#include "Core/Components/Component.h"

#include <glm/glm.hpp>
#include <memory>
#include <string>
#include <vector>

namespace Engine::Components
{
class Material;
class Mesh;

// How the views are gathered (Editor/Tools/Bake/ImpostorBaker.h; the
// vertex shader's captureLayout). Values are serialized: append only.
enum class ImpostorLayout : int
{
    Hemisphere = 0,   // views x views octahedral views over the upper half (trees, props seen from the side or above)
    Sphere = 1,       // views x views octahedral views over every direction (seen from below too)
    Ring = 2,         // `views` level views round the vertical axis (tall, thin things seen from the ground)
    Billboard = 3,    // one side view turned to face the camera round the vertical axis (cheapest)
    Cross = 4,        // 2 or 3 fixed planes (front, side, top), not turning (classic far foliage)
};
constexpr int ImpostorLayoutCount = 5;
const char* const* ImpostorLayoutLabels();
const char* ImpostorLayoutKey(ImpostorLayout layout);   // the bake script's name

// A common setup: layout, view count and view size together.
struct ImpostorPreset
{
    const char* label;
    ImpostorLayout layout;
    int views, viewSize;
};
const ImpostorPreset* ImpostorPresets(int& count);

// Marks its object's parts for Tools > Bake impostors: its own Mesh +
// Material and, with includeChildren, every child's (native .mesh files; a
// tree prefab's root carries it for the prefab's parts). The bake
// (Editor/Tools/Bake/ImpostorBaker.h) renders the parts' LOD0 from the
// layout's directions (hemisphere, sphere, ring, billboard or cross planes;
// Preset picks common setups) into one atlas and writes
// <outputFolder>/{Meshes,Materials,Textures}/<name>_Impostor.* and the
// impostor prefab (PrefabAsset). Placement systems draw that prefab: a terrain
// object layer with Far impostors on draws a placed prefab's impostor past the
// layer's impostor distance (PlacementImpostor). A single-part object (its
// own Mesh, no child parts) also draws it itself, as its next detail level
// after the Mesh's own lodMeshes (LOD 1 without any, at most LOD 2), past that
// level's Mesh distance (gpuLod1Distance / gpuLod2Distance). Nothing else
// changes on the Mesh or Material; removing this component removes the level.
// Meant for far views: the picture jumps by a view as the camera moves round.
class Impostor final : public Engine::Core::Component
{
public:
    Impostor();
    ~Impostor() override;

    // Listed and selected in Tools > Bake impostors.
    bool bake = true;
    // Draw the baked impostor as the object's last detail level.
    bool show = true;
    // How the views are gathered (ImpostorLayout).
    int layout = static_cast<int>(ImpostorLayout::Hemisphere);
    // Hemisphere, Sphere: views per side (views x views images, 2-32). Ring:
    // views round (3-64). Billboard: 1. Cross: planes (2 or 3).
    int views = 8;
    // Pixels per view (16-2048).
    int viewSize = 128;
    // Bake the children's Mesh + Material parts too (in this object's frame).
    bool includeChildren = true;
    // Tree shading: darker deep inside and low down, normals rounded toward
    // the centre, leaf translucency on the new material. Off for solid props.
    bool foliageShading = false;
    // Foliage shading: brightness kept deep inside the crown (0-1). At 0.42 far
    // crowns came out flat and bright next to LOD1 (2026-11-27).
    float occlusionFloor = .15f;
    // Bake how much of the sun and sky reaches each texel, from sunDirections
    // directions over the upper half, into a third atlas. The crown's own
    // shadow then follows the sun; it replaces the fixed darkening (occlusionFloor).
    bool sunShading = false;
    int sunDirections = 32;
    // Base colour of a newly written impostor material (an existing one keeps
    // its own): trees bake ~8 % brighter than the LOD1 they replace (0.92).
    float tint = 1.f;
    // File name base; empty uses the object's name.
    std::string name;
    // Where the bake writes Meshes/, Materials/ and Textures/.
    std::string outputFolder = "Assets/Models/Impostors";
    // The impostor prefab the bake writes (one object: the impostor Mesh and
    // Material); empty: <outputFolder>/Prefabs/<name>_Impostor.prefab.
    std::string prefabOutput;

    bool RequiresUpdate() const override { return false; }
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;

    ImpostorLayout Layout() const;
    int Views() const;          // views, clamped for the layout
    int ViewSize() const;
    int ViewCount() const;      // images baked (views x views, views, 1 or planes)
    int AtlasSize() const;      // atlas pixels per side
    // name, or the object's name, as a file name.
    std::string BaseName() const;
    std::string MeshAsset() const;      // "<outputFolder>/Meshes/<BaseName>_Impostor.mesh"
    std::string MaterialAsset() const;  // "<outputFolder>/Materials/<BaseName>_Impostor.material"
    std::string PrefabAsset() const;    // prefabOutput, or "<outputFolder>/Prefabs/<BaseName>_Impostor.prefab"
    // Both baked files exist.
    bool IsBaked() const;
    // Why the object cannot be baked (no part with a Mesh and a Material, a
    // mesh that is not a .mesh file), or empty.
    std::string MissingRequirement() const;
    // The parts the bake renders: each Mesh + Material on this object (and
    // its children with includeChildren), with its matrix in this object's frame.
    struct Part
    {
        Mesh* mesh = nullptr;
        Material* material = nullptr;
        glm::mat4 toObject{1.f};
    };
    std::vector<Part> Parts() const;
    // Whether the object draws the impostor itself (one part, on this object).
    bool DrawsItself() const;

    // A prefab's Impostor (on its root), read from the file: its settings,
    // with `name` defaulting to the root object's name. False when the
    // prefab has none. Any thread.
    static bool ReadPrefabImpostor(const std::string& prefab, Impostor& out);
    // The impostor prefab placement systems draw for a placed prefab
    // ("X.prefab" or "X.prefab#lodN"): its Impostor's PrefabAsset when that
    // is shown and baked, else empty. Cached by file time; any thread.
    static std::string PlacementImpostor(const std::string& prefab);

    // Runtime: the detail level the Mesh installed the impostor as (0: none).
    int InstalledLevel() const { return m_installedLevel; }
    void SetInstalledLevel(int level) { m_installedLevel = level; }
    // The impostor material (loaded on first use; null when it fails to load).
    Material* LevelMaterial();

private:
    std::string m_rootName;   // ReadPrefabImpostor: the prefab root's name
    int m_installedLevel = 0;
    std::string m_materialPath;
    std::unique_ptr<Material> m_material;
};
}
