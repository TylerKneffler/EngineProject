#pragma once

#include "Core/Components/Materials/Material.h"
#include "Core/Components/Materials/Texture.h"

#include <memory>

namespace Engine::Editor::Paint
{
// A material's texture by Mesh mode's slot: base color, metallic/roughness,
// normal, occlusion, emissive, height; with the UV set it is drawn with.
inline std::shared_ptr<Engine::Components::Texture> PaintTextureForSlot(
    const Engine::Components::Material& material, int slot,
    int& uvSet)
{
    switch (slot)
    {
    case 0: uvSet = material.baseColorUvSet;
        return material.baseColorTexture;
    case 1: uvSet = material.metallicRoughnessUvSet;
        return material.metallicRoughnessTexture;
    case 2: uvSet = material.normalUvSet;
        return material.normalTexture;
    case 3: uvSet = material.occlusionUvSet;
        return material.occlusionTexture;
    case 4: uvSet = material.emissiveUvSet;
        return material.emissiveTexture;
    case 5: uvSet = material.heightUvSet;
        return material.heightTexture;
    default: uvSet = 0; return nullptr;
    }
}
}
