#pragma once
#include "Core/Components/Materials/Material.h"
#include "Core/Rendering/ShaderSourceCache.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>

namespace Engine::Graphics { class IGraphicsTexture; }

namespace Engine::Rendering
{
class EnvironmentMap;

// What recording reads of a drawn Material (todo.md "frame as a pipeline", A5),
// so the passes never read the live component or its Textures while the next
// frame's update edits materials and the next preparation swaps streamed mips.
//
// Immutable once built and shared (std::shared_ptr<const MaterialRenderRecord>):
// SceneRenderer::HoldFrameMaterialRecord builds a material's record in frame
// preparation (owner thread) when its key changed, a 64-bit hash kept on the
// material (Material::RenderRecordCache): the configuration revision, each
// texture field's Texture and the GPU texture it resolves to now (streaming
// swaps it), the shader source generation (custom shaders) and the custom
// reflection environment. Frame items and prepared draws carry a raw pointer;
// the native render packet holds the records, and through them the GPU
// textures they name, until it is released.
//
// Fields keep the Material's names, so the record reads like the component.
struct MaterialRenderRecord
{
    using IGraphicsTexture = Engine::Graphics::IGraphicsTexture;
    using MaterialAlphaMode = Engine::Components::MaterialAlphaMode;

    // The texture fields recording binds (CachedRenderMaterial::TextureSource
    // indexes them).
    enum TextureField : uint8_t
    {
        BaseColor, Sphere, Toon, MetallicRoughness, Normal, Occlusion, Emissive,
        SubsurfaceThickness, Height, TextureFieldCount
    };
    struct TextureBinding
    {
        // The Texture the field held (identity only, never dereferenced while
        // recording); null when the field is empty.
        const void* texture = nullptr;
        // Its GPU texture when the record was built (Texture::GetGraphicsTextureOwner).
        std::shared_ptr<IGraphicsTexture> graphics;
    };
    std::array<TextureBinding, TextureFieldCount> textures;
    const IGraphicsTexture* Graphics(TextureField field) const { return textures[field].graphics.get(); }
    bool HasTexture(TextureField field) const { return textures[field].texture != nullptr; }

    uint64_t revision = 0;   // Material::GetConfigurationRevision
    std::string filePath;    // Material::GetFilePath (diagnostics, shader lookup)
    std::string shader;
    // The custom shader's source as resolved in preparation (empty path for
    // the built-in surface).
    ShaderSourceCache::Source shaderSource;
    MaterialAlphaMode alphaMode = MaterialAlphaMode::Opaque;   // GetAlphaMode
    bool fastFoliageSurface = false;                           // IsFastFoliageSurface
    bool blinnPhong = false;                                   // specularModel == "BlinnPhong"

    // Custom reflection environment (Material::useCustomReflectionEnvironment),
    // resolved and prepared in preparation: its radiance SH and specular map.
    std::shared_ptr<EnvironmentMap> reflectionEnvironment;
    std::array<glm::vec4, 9> reflectionEnvironmentSH{};
    const IGraphicsTexture* reflectionEnvironmentSpecular = nullptr;

    glm::vec3 diffuseColor{1.f}, ambientColor{0.f}, specularColor{1.f}, emissiveColor{0.f};
    glm::vec3 subsurfaceRadius{0.f}, subsurfaceColor{0.f};
    glm::vec3 baseColorTextureTint{1.f};
    glm::vec4 edgeColor{0.f}, sphereTint{1.f}, toonTint{1.f};
    float shininess = 0.f, metallicFactor = 0.f, roughnessFactor = 1.f;
    float subsurfaceWeight = 0.f, subsurfaceThickness = 0.f, subsurfaceTransmission = 0.f;
    float alphaCoverageTransmission = 0.f, alphaEdgeFade = 0.f;
    float triplanarScale = 0.f, facadeBays = 0.f, facadeStoreys = 0.f, facadeTintVariation = 0.f;
    float weathering = 0.f, foliageColorVariation = 0.f;
    float foliageTranslucency = 0.f, foliageCrownScatter = 1.f, foliageSpecular = 1.f;
    float environmentDiffuseStrength = 1.f, reflectionStrength = 1.f;
    bool glassFresnel = false;   // Material::glassFresnel on a blended material
    float interiorRoomDepth = 0.f, interiorLitShare = 0.f, interiorLightBrightness = 0.f,
        interiorDaylight = 0.f, interiorBlur = 0.f, interiorBlindShare = 0.f,
        interiorFurniture = 0.f, interiorTransmission = 0.f;
    float reflectionEnvironmentExposure = 0.f, reflectionEnvironmentRotation = 0.f;
    float baseColorAlpha = 1.f, baseColorTextureTintAlpha = 1.f, edgeWidth = 0.f;
    float alphaCutoff = .5f, normalScale = 1.f, heightScale = 0.f;
    float parallaxShadowStrength = 1.f, heightMinSteps = 8.f, heightMaxSteps = 32.f;
    float occlusionStrength = 1.f;
    int sphereMode = 0, builtinToon = -1, lightingChannels = -1;
    int baseColorUvSet = 0, metallicRoughnessUvSet = 0, normalUvSet = 0,
        occlusionUvSet = 0, emissiveUvSet = 0, heightUvSet = 0;
    bool useVertexColors = true, subsurfaceEnabled = false, vertexAlphaMasksTextures = false;
    bool groundOverlayPaint = false;   // Material::groundOverlayPaint
    bool impostorBillboard = false, interiorEnabled = false, edgeEnabled = false;
    bool heightIsDepth = false, parallaxSelfShadow = false, parallaxClampUv = false;
    bool nearestTextures = false; // Material::textureFilter "Nearest"
    bool parallaxDepthOffset = false, parallaxCostView = false;
    bool doubleSided = false, shaderUsesTime = false, castsShadows = true;
    bool shadowCasterOnly = false, unlit = false, overrideTextureLod = false;
    Engine::Model::TextureLodSettings textureLod;
};
}
