#pragma once
#include "Core/Components/Mesh/Mesh.h"

#include <glm/glm.hpp>

#include <array>
#include <filesystem>
#include <string>
#include <vector>

namespace Engine::Components { class Material; }

// Merge materials (Combine into mesh, "Merge materials"; .md/todo.md "Editor
// modeling tools" phase 2): parts on different materials that differ only in
// their colour factors and the five mergeable texture slots (base colour,
// metal/roughness, normal, occlusion, emissive) share one material.
//
// - No textures: each part's base colour (and alpha) folds into its vertex
//   colours; the merged material is white.
// - Textures: each material gets a cell in one atlas per slot, holding the
//   part of its textures its uvs cover (a tiling texture unrolled across the
//   uv range, so no unwrap is needed and normal maps stay valid), its factors
//   and tint baked in; the parts' uvs move into the cell. A material without
//   a slot's texture fills its cell with its factor (a flat normal).
//
// Materials with a custom shader, interiors, a height, sphere or toon map,
// triplanar mapping or a uv set other than 0 never merge (their own key).
namespace Engine::Editor
{
struct MaterialMergeOptions
{
    int maxAtlasSize = 2048;   // px, per side
    int maxCellSize = 1024;    // px: one material's share of the atlas at most
    int padding = 4;           // px of bleed around each cell (mips)
};

// What a material may merge with: equal keys merge. Unsupported materials
// get a key of their own.
std::string MaterialMergeKey(const Engine::Components::Material& material);

struct MaterialMergeMember
{
    const Engine::Components::Material* material = nullptr;
    // Every vertex list drawn with it (all parts, all LOD levels).
    std::vector<const std::vector<Engine::Components::Mesh::Vertex>*> vertices;
};

struct MaterialMergeResult
{
    // How one member's vertices change.
    struct Remap
    {
        bool remapUv = false;
        glm::vec2 sourceMin{0.f}, sourceSize{1.f};   // its uv range
        glm::vec2 cellMin{0.f}, cellSize{1.f};       // its cell in the atlas (0..1)
        glm::vec4 colorScale{1.f};                   // vertex colour factor
        bool replaceColor = false;                   // vertex colours were off
    };
    bool merged = false;
    std::string error;
    std::vector<Remap> remaps;                       // one per member
    // The merged material's slots: atlas files written (empty: no atlas) in
    // the order base colour, metal/roughness, normal, occlusion, emissive.
    std::array<std::filesystem::path, 5> textures;
    glm::vec3 emissiveColor{1.f};                    // with an emissive atlas
    int atlasWidth = 0, atlasHeight = 0;
};

// files: written as <folder>/<stem>_<slot>.png.
MaterialMergeResult MergeMaterials(const std::vector<MaterialMergeMember>& members,
    const MaterialMergeOptions& options, const std::filesystem::path& folder, const std::string& stem);

void ApplyMaterialRemap(const MaterialMergeResult::Remap& remap,
    std::vector<Engine::Components::Mesh::Vertex>& vertices);

// The merged material: `material` (a copy of the first member) with its
// factors reset and the atlases (as "Assets/..." paths) set.
void ApplyMergedMaterial(Engine::Components::Material& material, const MaterialMergeResult& result,
    const std::array<std::string, 5>& portableTextures);
}
