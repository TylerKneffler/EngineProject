#pragma once

#include "Core/Components/Mesh/Impostor.h"
#include "Core/Serialization/Json.h"

#include <glm/glm.hpp>

#include <string>
#include <vector>

// Bakes what an Impostor component asks for (Core/Components/Mesh/Impostor.h):
// the parts' LOD0 seen from its layout's directions in one colour and one
// normal atlas, the mesh that shows them, their material, and the impostor
// prefab. The alpha cutoff is the one at which the views cover what LOD0
// covers, so a far tree lets through what a near one does. An existing impostor
// material keeps its own settings (tint, translucency...): only its textures
// and cutoff are written.
//
// The impostor is a prefab of its own, never a level of its source: near and
// mid trees must not change picture as the camera moves round them.
namespace Engine::Editor::Bake
{
class Context;

struct ImpostorJob
{
    struct Part
    {
        std::string mesh;                           // a native .mesh asset
        std::string materialAsset;                  // or, when empty:
        Engine::Serialization::JsonValue material;  // a Material component's values
        glm::dmat4 toObject{ 1. };
    };
    std::string name;       // Impostor::BaseName
    std::vector<Part> parts;
    Engine::Components::ImpostorLayout layout = Engine::Components::ImpostorLayout::Hemisphere;
    int views = 8, viewSize = 128;
    bool foliageShading = false;
    float occlusionFloor = .15f, tint = 1.f;
    int sunDirections = 0;  // Impostor::sunShading; 0: no sun atlas
    // "Assets/..." paths of what it writes.
    std::string mesh, material, textureFolder, prefab;
};

// With the component's settings and outputs; the parts are left to the caller.
ImpostorJob MakeImpostorJob(const Engine::Components::Impostor& impostor);
// A prefab whose root has an Impostor. Throws with the reason when it cannot be baked.
ImpostorJob ReadImpostorPrefab(const std::string& prefab);
// Reports its progress from `start` to `end`.
void BakeImpostor(Context& context, const ImpostorJob& job, float start, float end);
}
