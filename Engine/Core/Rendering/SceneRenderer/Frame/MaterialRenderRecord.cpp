#include "Core/Rendering/SceneRenderer.h"
#include "Core/Rendering/SceneRenderer/Frame/MaterialRenderRecord.h"
#include "Core/Rendering/SceneRenderer/Pipelines/SceneRendererMaterialShaders.h"

#include "Core/Components/Materials/Material.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Rendering/Lighting/EnvironmentMap.h"
#include "Core/Rendering/RenderJobs.h"
#include "Core/Rendering/RenderUtilities.h"

#include <atomic>
#include <cstring>
#include <functional>
#include <string>

namespace Engine::Rendering
{
namespace
{
using Material = Engine::Components::Material;
// In MaterialRenderRecord::TextureField order.
std::array<const std::shared_ptr<Engine::Components::Texture>*, MaterialRenderRecord::TextureFieldCount> TextureFields(const Material& material)
{
    return { &material.baseColorTexture, &material.toon.sphereTexture, &material.toon.toonTexture,
        &material.metallicRoughnessTexture, &material.normalTexture, &material.occlusionTexture,
        &material.emissiveTexture, &material.subsurfaceThicknessTexture, &material.heightTexture };
}

// 64-bit running hash of the key values (order matters), as Mesh::RenderStateKey.
struct KeyHash
{
    uint64_t value = 1469598103934665603ull;
    void Add(uint64_t v)
    {
        value ^= v + 0x9e3779b97f4a7c15ull + (value << 6) + (value >> 2);
        value *= 1099511628211ull;
    }
    void Add(const void* pointer) { Add(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(pointer))); }
    void Add(float v) { uint32_t bits; std::memcpy(&bits, &v, sizeof(bits)); Add(static_cast<uint64_t>(bits)); }
    void Add(const glm::vec4& v) { for (int i = 0; i < 4; ++i) Add(v[i]); }
    void Add(const std::string& text) { Add(static_cast<uint64_t>(std::hash<std::string>{}(text))); }
};

// The fields recording read straight from the live Material before A5 (not
// through the revision-keyed render material cache). Writers that skip
// MarkConfigurationDirty (GrassField's per-frame castsShadows and shader)
// still reach the next frame's record, as they reached the draws before.
void AddLiveFields(KeyHash& key, const Material& material)
{
    key.Add(material.shader);
    key.Add(material.alphaMode);
    key.Add(material.textureFilter);
    key.Add(static_cast<uint64_t>(
        (material.doubleSided ? 1u : 0u) | (material.castsShadows ? 2u : 0u) |
        (material.shadowCasterOnly ? 4u : 0u) | (material.toon.edgeEnabled ? 8u : 0u) |
        (material.shaderUsesTime ? 16u : 0u) | (material.parallaxDepthOffset ? 32u : 0u) |
        (material.useVertexColors ? 64u : 0u) | (material.impostorBillboard ? 128u : 0u) |
        (material.overrideTextureLod ? 256u : 0u) | (material.textureLod.enabled ? 512u : 0u) |
        (material.textureLod.simplifyShading ? 1024u : 0u) |
        (material.textureLod.disableAlphaAtFar ? 2048u : 0u)));
    key.Add(material.toon.edgeWidth);
    key.Add(material.toon.edgeColor);
    key.Add(material.alphaCoverageTransmission);
    key.Add(material.alphaEdgeFade);
    key.Add(material.baseColorAlpha);
    key.Add(material.baseColorTextureTintAlpha);
    key.Add(material.alphaCutoff);
    key.Add(material.textureLod.nearDistance);
    key.Add(material.textureLod.farDistance);
    key.Add(material.textureLod.mipBias);
    key.Add(material.textureLod.alphaMipBias);
    key.Add(static_cast<uint64_t>(static_cast<uint32_t>(material.lightingChannels)));
    key.Add(static_cast<uint64_t>(
        (uint64_t(uint8_t(material.baseColorUvSet)) << 0) | (uint64_t(uint8_t(material.normalUvSet)) << 8) |
        (uint64_t(uint8_t(material.metallicRoughnessUvSet)) << 16) |
        (uint64_t(uint8_t(material.occlusionUvSet)) << 24) |
        (uint64_t(uint8_t(material.emissiveUvSet)) << 32) | (uint64_t(uint8_t(material.heightUvSet)) << 40)));
}

// The record's key: everything a record copies or resolves that can change
// without the material's configuration revision. Read only.
uint64_t MaterialRecordKey(const Material& material, uint64_t shaderGeneration, const EnvironmentMap* environment)
{
    KeyHash key;
    key.Add(material.GetConfigurationRevision());
    AddLiveFields(key, material);
    for (const auto* field : TextureFields(material))
    {
        const auto& texture = *field;
        key.Add(texture.get());
        key.Add(texture ? static_cast<const void*>(texture->GetGraphicsTexture()) : nullptr);
    }
    // A custom shader's source follows file edits (ShaderSourceCache::Poll
    // bumps the generation and marks its entries for a recheck).
    if (!material.shader.empty()) key.Add(shaderGeneration);
    key.Add(static_cast<const void*>(environment));
    key.Add(environment ? static_cast<const void*>(environment->GetSpecularTexture()) : nullptr);
    return key.value | 1;   // never 0 (HoldFrameMaterialRecord: no precomputed key)
}

// The custom reflection environment the record would read (SceneRendererPipelines::
// ResolveReflectionEnvironment), prepared; null without one.
std::shared_ptr<EnvironmentMap> ReflectionEnvironment(const Material& material,
    Engine::Graphics::IGraphicsProvider* provider)
{
    if (!material.useCustomReflectionEnvironment || !material.reflectionEnvironmentMap ||
        !material.reflectionEnvironmentMap->HasPixels())
        return nullptr;
    auto environment = EnvironmentMap::Acquire(*material.reflectionEnvironmentMap);
    if (environment) environment->Prepare(provider);
    return environment;
}
}

const MaterialRenderRecord* SceneRenderer::HoldFrameMaterialRecord(Engine::Components::Material& material,
    uint64_t precomputedKey)
{
    auto& slot = material.RenderRecordCache();
    if (slot.record && slot.stamp == m_frameMeshStateStamp) return slot.record.get();
    // Shader errors are diagnostics for the inspector: the last recording's
    // (one frame late), cleared while the material draws without one.
    if (!m_appliedShaderErrors.empty())
    {
        const auto found = m_appliedShaderErrors.find(&material);
        if (found != m_appliedShaderErrors.end()) material.shaderError = found->second;
        else if (!material.shaderError.empty()) material.shaderError.clear();
    }
    else if (!material.shaderError.empty()) material.shaderError.clear();

    // Prepared here (it may load): a material with one never takes a precomputed key.
    auto environment = ReflectionEnvironment(material, m_graphicsProvider);
    const uint64_t key = precomputedKey && !material.useCustomReflectionEnvironment ? precomputedKey
        : MaterialRecordKey(material, uint64_t(m_materialShaderSources.Generation()), environment.get());

    if (!slot.record || slot.key != key)
    {
        auto record = std::make_shared<MaterialRenderRecord>();
        auto& r = *record;
        const auto textures = TextureFields(material);
        for (size_t field = 0; field < textures.size(); ++field)
        {
            const auto& texture = *textures[field];
            r.textures[field].texture = texture.get();
            r.textures[field].graphics = texture ? texture->GetGraphicsTextureOwner() : nullptr;
        }
        r.revision = material.GetConfigurationRevision();
        r.filePath = material.GetFilePath();
        r.shader = material.shader;
        if (!material.shader.empty())
            r.shaderSource = SceneRendererMaterialShaders::ResolveMaterialShaderSource(
                *this, material, material.shader);
        r.alphaMode = material.GetAlphaMode();
        r.fastFoliageSurface = Engine::Rendering::IsFastFoliageSurface(&material);
        r.blinnPhong = material.specularModel == "BlinnPhong";
        r.reflectionEnvironment = environment;
        if (environment)
        {
            r.reflectionEnvironmentSH = environment->GetRadianceSH();
            r.reflectionEnvironmentSpecular = environment->GetSpecularTexture();
        }
        r.diffuseColor = material.diffuseColor;
        r.ambientColor = material.ambientColor;
        r.specularColor = material.specularColor;
        r.emissiveColor = material.emissiveColor;
        r.subsurfaceRadius = material.subsurfaceRadius;
        r.subsurfaceColor = material.subsurfaceColor;
        r.baseColorTextureTint = material.baseColorTextureTint;
        r.edgeColor = material.toon.edgeColor;
        r.sphereTint = material.toon.sphereTint;
        r.toonTint = material.toon.toonTint;
        r.shininess = material.shininess;
        r.metallicFactor = material.metallicFactor;
        r.roughnessFactor = material.roughnessFactor;
        r.subsurfaceWeight = material.subsurfaceWeight;
        r.subsurfaceThickness = material.subsurfaceThickness;
        r.subsurfaceTransmission = material.subsurfaceTransmission;
        r.alphaCoverageTransmission = material.alphaCoverageTransmission;
        r.alphaEdgeFade = material.alphaEdgeFade;
        r.triplanarScale = material.triplanarScale;
        r.facadeBays = material.facadeBays;
        r.facadeStoreys = material.facadeStoreys;
        r.facadeTintVariation = material.facadeTintVariation;
        r.weathering = material.weathering;
        r.foliageColorVariation = material.foliageColorVariation;
        r.foliageTranslucency = material.foliageTranslucency;
        r.foliageCrownScatter = material.foliageCrownScatter;
        r.foliageSpecular = material.foliageSpecular;
        r.environmentDiffuseStrength = material.environmentDiffuseStrength;
        r.reflectionStrength = material.reflectionStrength;
        r.glassFresnel = material.glassFresnel && material.GetAlphaMode() == Engine::Components::MaterialAlphaMode::Blend;
        r.interiorRoomDepth = material.interiorRoomDepth;
        r.interiorLitShare = material.interiorLitShare;
        r.interiorLightBrightness = material.interiorLightBrightness;
        r.interiorDaylight = material.interiorDaylight;
        r.interiorBlur = material.interiorBlur;
        r.interiorBlindShare = material.interiorBlindShare;
        r.interiorFurniture = material.interiorFurniture;
        r.interiorTransmission = material.interiorTransmission;
        r.reflectionEnvironmentExposure = material.reflectionEnvironmentExposure;
        r.reflectionEnvironmentRotation = material.reflectionEnvironmentRotation;
        r.baseColorAlpha = material.baseColorAlpha;
        r.baseColorTextureTintAlpha = material.baseColorTextureTintAlpha;
        r.edgeWidth = material.toon.edgeWidth;
        r.alphaCutoff = material.alphaCutoff;
        r.normalScale = material.normalScale;
        r.heightScale = material.heightScale;
        r.parallaxShadowStrength = material.parallaxShadowStrength;
        r.heightMinSteps = material.heightMinSteps;
        r.heightMaxSteps = material.heightMaxSteps;
        r.occlusionStrength = material.occlusionStrength;
        r.sphereMode = material.toon.sphereMode;
        r.builtinToon = material.toon.builtinToon;
        r.lightingChannels = material.lightingChannels;
        r.baseColorUvSet = material.baseColorUvSet;
        r.metallicRoughnessUvSet = material.metallicRoughnessUvSet;
        r.normalUvSet = material.normalUvSet;
        r.occlusionUvSet = material.occlusionUvSet;
        r.emissiveUvSet = material.emissiveUvSet;
        r.heightUvSet = material.heightUvSet;
        r.useVertexColors = material.useVertexColors;
        r.subsurfaceEnabled = material.subsurfaceEnabled;
        r.vertexAlphaMasksTextures = material.vertexAlphaMasksTextures;
        r.groundOverlayPaint = material.groundOverlayPaint;
        r.impostorBillboard = material.impostorBillboard;
        r.interiorEnabled = material.interiorEnabled;
        r.edgeEnabled = material.toon.edgeEnabled;
        r.heightIsDepth = material.heightIsDepth;
        r.parallaxSelfShadow = material.parallaxSelfShadow;
        r.parallaxClampUv = material.parallaxClampUv;
        r.nearestTextures = material.textureFilter == "Nearest";
        r.parallaxDepthOffset = material.parallaxDepthOffset;
        r.parallaxCostView = material.parallaxCostView;
        r.doubleSided = material.doubleSided;
        r.shaderUsesTime = material.shaderUsesTime;
        r.castsShadows = material.castsShadows;
        r.shadowCasterOnly = material.shadowCasterOnly;
        r.unlit = material.unlit;
        r.overrideTextureLod = material.overrideTextureLod;
        r.textureLod = material.textureLod;
        slot.record = std::move(record);
        slot.key = key;
        ++m_materialRecordBuilds;
    }
    slot.stamp = m_frameMeshStateStamp;
    m_frameMaterialRecords.push_back(slot.record);
    return slot.record.get();
}

void SceneRenderer::HoldFrameMaterialRecords()
{
    // The keys are hashed on the workers first: ~30 fields, two strings and
    // nine texture handles per material, mostly cache misses, were 6 % of the
    // simulation thread on the Midtown loop (2026-12-07). A material on several
    // items is hashed for each (read only). The loop below keeps the stamps,
    // shader errors and record builds. ENGINE_PARALLEL_MATERIAL_KEYS=0 hashes
    // in the loop (A/B runs).
    static const bool parallelKeys = []
    {
        const char* setting = std::getenv("ENGINE_PARALLEL_MATERIAL_KEYS");
        return !(setting && setting[0] == '0');
    }();
    static thread_local std::vector<uint64_t> keys;
    keys.assign(parallelKeys ? m_frameRenderItems.size() : 0, 0);
    if (parallelKeys)
    {
        auto& precomputed = keys;
        const uint64_t generation = uint64_t(m_materialShaderSources.Generation());
        RenderJobs::Get().For(m_frameRenderItems.size(), 128, [&](size_t index)
        {
            const auto* material = m_frameRenderItems[index].material;
            if (material && !material->useCustomReflectionEnvironment)
                precomputed[index] = MaterialRecordKey(*material, generation, nullptr);
        });
    }
    for (size_t index = 0; index < m_frameRenderItems.size(); ++index)
    {
        auto& item = m_frameRenderItems[index];
        item.materialRecord = item.material ? HoldFrameMaterialRecord(*item.material,
            parallelKeys ? keys[index] : 0) : nullptr;
        item.spriteGraphicsTexture = nullptr;
        if (item.spriteTexture)
            if (auto owner = item.spriteTexture->GetGraphicsTextureOwner())
            {
                item.spriteGraphicsTexture = owner.get();
                m_frameTextureOwners.push_back(std::move(owner));
            }
        item.spriteNormalGraphicsTexture = nullptr;
        if (item.spriteNormalTexture)
            if (auto owner = item.spriteNormalTexture->GetGraphicsTextureOwner())
            {
                item.spriteNormalGraphicsTexture = owner.get();
                m_frameTextureOwners.push_back(std::move(owner));
            }
    }
}

void SceneRenderer::ReportMaterialShaderError(const Engine::Components::Material* material, const std::string& error)
{
    if (!material) return;
    std::lock_guard lock(m_recordedShaderErrorsMutex);
    m_recordedShaderErrors[material] = error;
}
}
