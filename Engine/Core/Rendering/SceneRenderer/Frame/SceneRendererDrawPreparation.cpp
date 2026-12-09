#include "Core/Rendering/SceneRenderer.h"
#include "Core/Rendering/SceneRenderer/Frame/SceneRendererDrawPreparation.h"
#include "Core/Rendering/SceneRenderer/Frame/MaterialRenderRecord.h"

#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Mesh/MeshRenderState.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Rendering/Lighting/EnvironmentMap.h"
#include "Core/Rendering/Textures/MaterialCachePolicy.h"
#include "Core/Rendering/RenderUtilities.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <glm/gtc/packing.hpp>

namespace Engine::Rendering
{
using Scene = Engine::Scene::Scene;
ObjectLightingPolicy SceneRendererDrawPreparation::ResolveLightingPolicy(
    const Engine::Model::DistanceLightingSettings& settings,
    float lightingDistanceSquared,
    bool bakedStaticReceiver)
{
    ObjectLightingPolicy policy;
    if (settings.enabled && !settings.bands.empty())
    {
        const float distance = std::sqrt(lightingDistanceSquared);
        policy.beyondMaximumDistance = distance > settings.maximumDistance;
        for (const auto& candidate : settings.bands)
        {
            policy.band = &candidate;
            if (distance <= candidate.endDistance)
                break;
        }
    }
    policy.allowNormalMapping = !policy.beyondMaximumDistance &&
        (!policy.band || policy.band->normalMapping);
    policy.allowParallaxMapping = !policy.beyondMaximumDistance &&
        (!policy.band || policy.band->parallaxMapping);
    policy.allowSubsurfaceScattering = !policy.beyondMaximumDistance &&
        (!policy.band || policy.band->subsurfaceScattering);
    policy.allowEnvironmentDiffuse = !policy.beyondMaximumDistance &&
        (!policy.band || policy.band->environmentDiffuse);
    policy.allowReflections = !policy.beyondMaximumDistance &&
        (!policy.band || policy.band->reflections);
    policy.allowRealtimeShadows = !bakedStaticReceiver &&
        !policy.beyondMaximumDistance &&
        (!policy.band || policy.band->realtimeShadows);
    policy.minimumProjectedPixels = !policy.beyondMaximumDistance && policy.band
        ? std::max(0.f, policy.band->minimumProjectedPixels) : 0.f;
    return policy;
}

bool SceneRendererDrawPreparation::IsBelowProjectedSizeThreshold(
    const SceneRenderer::ViewRenderItem& item,
    const Engine::Components::Mesh* mesh,
    bool hasSprite,
    bool belongsToPreview,
    bool shadowOnly,
    const Engine::Components::Camera* camera,
    uint32_t viewportHeight,
    float minimumProjectedPixels)
{
    // The item's prepared config, not the live mesh (plan B2).
    const auto& config = item.source->meshConfig;
    if (shadowOnly || minimumProjectedPixels <= 0.f || !mesh ||
        !config.hasBounds || hasSprite || belongsToPreview)
        return false;
    const auto bounds = Engine::Rendering::TransformBounds(
        config.boundsMinimum, config.boundsMaximum, item.source->world);
    const glm::vec3 extent = (bounds.maximum - bounds.minimum) * 0.5f;
    const float radius = glm::length(extent);
    if (radius <= 0.f)
        return false;
    const float centerDistance = std::sqrt(
        std::max(0.f, item.cameraDistanceSquared));
    const float distance = std::max(0.001f, centerDistance - radius);
    float projectedDiameter = 0.f;
    const auto projection = SceneRenderer::FrameCameraProjection(*camera);
    if (projection.orthographic)
    {
        const float halfHeight = std::max(0.01f, projection.orthographicSize);
        projectedDiameter = radius * static_cast<float>(viewportHeight) / halfHeight;
    }
    else
    {
        const float halfFov = glm::radians(std::clamp(projection.fov, 1.f, 179.f)) * 0.5f;
        const float tanHalfFov = std::tan(halfFov);
        if (tanHalfFov > 0.f)
            projectedDiameter = radius * static_cast<float>(viewportHeight) /
                (tanHalfFov * distance);
    }
    return projectedDiameter > 0.f &&
        projectedDiameter < minimumProjectedPixels;
}

Engine::Components::Mesh* SceneRendererDrawPreparation::ScreenLodPolicy(
    SceneRenderer& renderer,
    const PreparedDraw& draw,
    bool hasPortalViews,
    bool includeEditorVisuals)
{
    auto* source = draw.object ? draw.objectMesh : nullptr;
    // ENGINE_OBJECT_MESH_VERIFY=1: compare with the lookup it replaces.
    static const bool verifyObjectMesh = std::getenv("ENGINE_OBJECT_MESH_VERIFY") != nullptr;
    if (verifyObjectMesh && draw.object && source != draw.object->GetComponent<Engine::Components::Mesh>())
        std::fprintf(stderr, "[ObjectMesh] mismatch on %s\n", draw.object->name.c_str());
    const bool editorSelection = includeEditorVisuals &&
        (draw.object == renderer.GetViewOverlays().selectedObject ||
            source == renderer.GetViewOverlays().selectedMesh ||
            source == renderer.GetViewOverlays().weightPaintMesh);
    // source and draw.mesh are the same mesh: its MeshDrawConfig (todo.md A4).
    const auto& config = draw.meshConfig;
    const bool eligible = source && config.screenLodSelection &&
        !config.distanceLodOverride && !hasPortalViews &&
        !renderer.FrameMode2D() && !draw.blended && !draw.preview &&
        !draw.pmxOutline && draw.mesh && config.hasBounds &&
        !config.hasMorphTargets && !config.hasSurfaceOffsets &&
        draw.objectData.skinParams.y <= 0.f &&
        draw.vertexBuffer == draw.meshState->geometry.VertexBuffer() &&
        !draw.spatialManipulator && !draw.traversalChartPortal &&
        !editorSelection &&
        (!draw.materialRecord || draw.materialRecord->fastFoliageSurface ||
            draw.materialRecord->shader.empty()) &&
        (draw.gpuLod >= 0 || (draw.drawData.flags & 0x00100000u));
    return eligible ? source : nullptr;
}

void SceneRendererDrawPreparation::BindObjectGeometry(
    PreparedDraw& draw,
    const SceneRenderer::FrameRenderItem& item,
    bool useSourceChart,
    bool useSoftSurface)
{
    // The mesh's geometry as prepared (MeshRenderState) and its config, not
    // the live mesh (plan B2: phases 1-5 read only the packet).
    auto* sprite = item.sprite;
    const auto& front = item.meshConfig.front;
    const auto* state = !sprite && item.mesh ? item.meshState : nullptr;
    const auto* geometry = state ? &state->geometry : nullptr;
    auto* const ownBuffer = geometry ? geometry->VertexBuffer() : nullptr;
    draw.vertexBuffer = sprite
        ? item.spriteVertexBuffer
        : (!useSourceChart && item.warpedVertexBuffer
            ? item.warpedVertexBuffer
            : (geometry ? (useSoftSurface ? front.posedVertexBuffer : ownBuffer) : nullptr));
    // A posed or warped buffer holds full vertices whatever the mesh's own is.
    draw.surfaceFormat = geometry && front.surfaceFormat && draw.vertexBuffer == ownBuffer;
    draw.vertexStride = sprite
        ? sprite->GetVertexStride()
        : (front.surfaceFormat && !draw.surfaceFormat
            ? uint32_t(sizeof(Engine::Components::Mesh::Vertex)) : front.vertexStride);
    draw.vertexCount = sprite
        ? sprite->GetVertexCount() : front.vertexCount;
    // shadowMesh marks a mesh draw; its level's geometry is state->Lod(shadowMeshLod).
    draw.shadowMesh = sprite ? nullptr : item.mesh;
    draw.shadowMeshLod = -1;
    const auto* shadowGeometry = geometry;
    if (geometry && !front.instanced && draw.gpuLod > 0 && front.gpuLodSelection)
    {
        if (const auto* level = state->Lod(draw.gpuLod))
        {
            shadowGeometry = level;
            draw.shadowMeshLod = draw.gpuLod;
        }
    }
    draw.shadowVertexBuffer = shadowGeometry ? shadowGeometry->VertexBuffer() : draw.vertexBuffer;
    draw.shadowVertexStride = shadowGeometry ? shadowGeometry->vertexStride : draw.vertexStride;
    draw.shadowSurfaceFormat = shadowGeometry ? shadowGeometry->surfaceFormat
        : !sprite && draw.surfaceFormat;
    draw.shadowVertexCount = shadowGeometry ? shadowGeometry->vertexCount : draw.vertexCount;
    const bool usesDirectMeshBuffer = !sprite && !useSourceChart &&
        !item.warpedVertexBuffer;
    if (usesDirectMeshBuffer && geometry && geometry->IndexBuffer())
    {
        draw.indexBuffer = geometry->IndexBuffer();
        draw.indexCount = geometry->indexCount;
    }
    if (usesDirectMeshBuffer && shadowGeometry && shadowGeometry->IndexBuffer())
    {
        draw.shadowIndexBuffer = shadowGeometry->IndexBuffer();
        draw.shadowIndexCount = shadowGeometry->indexCount;
    }
}

namespace
{
using Record = MaterialRenderRecord;

// Almost every landscape draw has its own Material copy (generated batches),
// so a record kept for one frame was rebuilt for ~500 of ~640 camera draws
// every frame. ENGINE_MATERIAL_RECORDS_ACROSS_FRAMES=0 keeps them per frame (A/B).
template<class Cached>
bool MaterialRecordValid(uint64_t serial, const glm::vec3& ambient, const Record& material,
    const Cached& cached, const ObjectGPUData& seed,
    const std::array<const Engine::Graphics::IGraphicsTexture*, 30>& initialTextures)
{
    if (cached.data.size() != sizeof(ObjectGPUData) || cached.revision != material.revision ||
        cached.initial != initialTextures)
        return false;
    if (cached.frame == serial) return true;
    static const bool acrossFrames = [] {
        const char* value = std::getenv("ENGINE_MATERIAL_RECORDS_ACROSS_FRAMES");
        return !(value && value[0] == '0');
    }();
    if (!acrossFrames || cached.frameScoped) return false;
    if (cached.ambient != ambient ||
        cached.environmentSeed != seed.environmentParams ||
        cached.reflectionSeed != seed.reflectionEnvironmentParams)
        return false;
    for (uint8_t i = 0; i < cached.sourceCount; ++i)
    {
        const auto& source = cached.sources[i];
        // The field still holds that Texture, and it still resolves to the
        // same GPU texture (streaming swaps it): as the material record says.
        const auto& texture = material.textures[source.field];
        if (texture.texture != source.texture) return false;
        if (static_cast<const void*>(texture.graphics.get()) != source.graphics)
            return false;
    }
    return true;
}
}

ResolvedMaterialRecord SceneRendererDrawPreparation::ResolveMaterialRecord(
    SceneRenderer& renderer,
    const Engine::Components::Material* materialKey,
    const MaterialRenderRecord& material,
    const ObjectGPUData& environmentSeed,
    const std::array<const Engine::Graphics::IGraphicsTexture*, 30>& initialTextures,
    const glm::vec3& cameraPosition,
    bool allowNormalMapping,
    bool allowParallaxMapping,
    bool allowSubsurfaceScattering,
    bool allowEnvironmentDiffuse,
    bool allowReflections)
{
    ObjectGPUData data{};
    auto textures = initialTextures;
    bool doubleSided = false;
    auto alphaMode = Engine::Components::MaterialAlphaMode::Opaque;
    data.environmentParams = environmentSeed.environmentParams;
    data.reflectionEnvironmentParams = environmentSeed.reflectionEnvironmentParams;
    const uint32_t variant = (allowNormalMapping ? 1u : 0u) |
        (allowParallaxMapping ? 2u : 0u) |
        (allowEnvironmentDiffuse ? 4u : 0u) |
        (allowReflections ? 8u : 0u) |
        (allowSubsurfaceScattering ? 16u : 0u);
    // With the render material cache off, the record is built into a scratch
    // entry that is never reused (MaterialCacheSettings::renderMaterialCache).
    SceneRenderer::CachedRenderMaterial uncached;
    const bool useCache =
        Engine::Rendering::MaterialCachePolicy::Get().RenderMaterialCacheEnabled();
    auto& cached = useCache
        ? renderer.m_renderMaterialCache[materialKey][variant] : uncached;
    if (useCache && MaterialRecordValid(renderer.FrameMaterialSerial(), renderer.FrameSettings().ambientColor, material, cached, environmentSeed,
            initialTextures))
    {
        std::memcpy(&data, cached.data.data(), sizeof(data));
        textures = cached.textures;
        doubleSided = cached.doubleSided;
        alphaMode = static_cast<Engine::Components::MaterialAlphaMode>(cached.alphaMode);
        data.viewPositionAlphaCutoff = glm::vec4(cameraPosition,
            data.viewPositionAlphaCutoff.w);
    }
    else
    {
        // The record's fields (MaterialRenderRecord), named as the Material's.
        const auto* record = &material;
        alphaMode = material.alphaMode;
        doubleSided = material.doubleSided;
        uint32_t textureFlags = material.useVertexColors ? 0u : 4096u;
        cached.sourceCount = 0;
        cached.frameScoped = false;
        auto prepareTexture = [&](uint32_t slot, Record::TextureField field, uint32_t flag)
        {
            const auto& texture = material.textures[field];
            const auto* graphicsTexture = texture.graphics.get();
            textures[slot] = graphicsTexture;
            if (graphicsTexture) textureFlags |= flag;
            if (cached.sourceCount < cached.sources.size())
                cached.sources[cached.sourceCount++] = {uint8_t(field), texture.texture, graphicsTexture};
            else cached.frameScoped = true;
        };
        prepareTexture(0, Record::BaseColor, 1u);
        prepareTexture(10, Record::Sphere, 256u);
        prepareTexture(11, Record::Toon, 512u);
        prepareTexture(1, Record::MetallicRoughness, 2u);
        if (allowNormalMapping) prepareTexture(2, Record::Normal, 4u);
        prepareTexture(3, Record::Occlusion, 8u);
        prepareTexture(4, Record::Emissive, 16u);
        if (allowSubsurfaceScattering && record->subsurfaceEnabled &&
            record->subsurfaceWeight > 0.f && !record->unlit &&
            alphaMode != Engine::Components::MaterialAlphaMode::Blend)
            prepareTexture(9, Record::SubsurfaceThickness, 128u);
        if (allowParallaxMapping) prepareTexture(5, Record::Height, 64u);
        if (alphaMode == Engine::Components::MaterialAlphaMode::Mask)
            textureFlags |= 32u;
        // Vertex alpha as the texture mask (Material::vertexAlphaMasksTextures).
        if (record->vertexAlphaMasksTextures && alphaMode == Engine::Components::MaterialAlphaMode::Opaque)
            textureFlags |= 1024u;
        // Octahedral impostors (Material::impostorBillboard): 1024 with the
        // mask flag 32 (Object.hlsl IsImpostorDraw).
        if (record->impostorBillboard && alphaMode == Engine::Components::MaterialAlphaMode::Mask)
            textureFlags |= 1024u;

        data.baseColor = glm::vec4(record->diffuseColor, record->baseColorAlpha);
        data.pmxTextureTint = glm::vec4(record->baseColorTextureTint,
            record->baseColorTextureTintAlpha);
        data.pmxSphereTint = record->sphereTint;
        data.pmxToonTint = record->toonTint;
        data.pmxEdgeColor = record->edgeColor;
        // Fake interiors (BuildingInterior.hlsl) in the PMX sphere tint and
        // edge colour slots, which only PMX materials read.
        if (record->interiorEnabled)
        {
            data.pmxSphereTint = {record->interiorRoomDepth, record->interiorLitShare,
                record->interiorLightBrightness, record->interiorDaylight};
            data.pmxEdgeColor = {record->interiorBlur, record->interiorBlindShare,
                record->interiorFurniture, record->interiorTransmission};
        }
        // Box facades (Material::facadeBays): mapped in the vertex shader from
        // each placement's frame (Object.hlsl BoxFacadeMapping), so the pixel
        // shader's triplanar is off; the grid rides in the sphere tint lane.
        const bool boxFacade = record->facadeBays > 0.f && record->triplanarScale > 0.f && !record->interiorEnabled;
        if (boxFacade)
        {
            textureFlags |= 8388608u;
            data.pmxSphereTint = {record->triplanarScale, record->facadeBays, record->facadeStoreys,
                record->facadeTintVariation};
        }
        data.pmxParams = { record->edgeWidth, static_cast<float>(record->sphereMode),
            static_cast<float>(record->builtinToon), record->edgeEnabled ? 1.f : 0.f };
        data.ambientUnlit = glm::vec4(renderer.FrameSettings().ambientColor + record->ambientColor,
            record->unlit ? 1.f : 0.f);
        data.emissiveOcclusion = glm::vec4(record->emissiveColor, record->occlusionStrength);
        data.materialParams = { record->metallicFactor, record->roughnessFactor,
            record->normalScale, static_cast<float>(textureFlags) };
        if (record->blinnPhong)
            data.blinnPhongSpecularShininess = glm::vec4(record->specularColor,
                std::max(record->shininess, 0.f) + 1.f);
        if (allowSubsurfaceScattering && record->subsurfaceEnabled && !record->unlit &&
            alphaMode != Engine::Components::MaterialAlphaMode::Blend)
        {
            data.subsurfaceColorWeight = glm::vec4(record->subsurfaceColor,
                record->subsurfaceWeight);
            data.subsurfaceRadiusThickness = glm::vec4(record->subsurfaceRadius,
                record->subsurfaceThickness);
            data.subsurfaceTransmission.x = record->subsurfaceTransmission;
        }
        // y: leaf lighting for masked foliage (Material::foliageTranslucency,
        // Object.hlsl FoliageLeafLight).
        if (alphaMode == Engine::Components::MaterialAlphaMode::Mask && !record->unlit)
        {
            data.subsurfaceTransmission.y = std::clamp(record->foliageTranslucency, 0.f, 2.f);
            // z: crown scatter (Material::foliageCrownScatter, FoliageTransmission).
            data.subsurfaceTransmission.z = std::clamp(record->foliageCrownScatter, 0.f, 1.f);
            // w: how much the leaves' sun specular is reduced (1 -
            // Material::foliageSpecular; 0, the default, keeps it whole).
            data.subsurfaceTransmission.w = 1.f - std::clamp(record->foliageSpecular, 0.f, 1.f);
        }
        data.viewPositionAlphaCutoff = glm::vec4(cameraPosition, record->alphaCutoff);
        // w: parallax flags in the integer part (1 = height texture stores
        // depth, 2 = relief self-shadow, 4 = clip outside 0..1 UV, 8 = depth
        // offset, 16 = editor cost view) and the self-shadow strength * 0.5
        // in the fraction (see Object.hlsl).
        const int parallaxFlags = (record->heightIsDepth ? 1 : 0) |
            (record->parallaxSelfShadow ? 2 : 0) | (record->parallaxClampUv ? 4 : 0) |
            (record->parallaxDepthOffset ? 8 : 0) | (record->parallaxCostView ? 16 : 0);
        data.parallaxParams = { record->heightScale, record->heightMinSteps,
            record->heightMaxSteps, static_cast<float>(parallaxFlags) +
                std::clamp(record->parallaxShadowStrength, 0.f, 1.f) * 0.5f };
        data.environmentParams.z = allowEnvironmentDiffuse
            ? record->environmentDiffuseStrength : 0.f;
        data.environmentParams.w = allowReflections ? record->reflectionStrength : 0.f;
        // The custom reflection environment, resolved and prepared with the
        // record (HoldFrameMaterialRecord).
        if (allowReflections && record->reflectionEnvironment)
        {
            cached.frameScoped = true;
            data.reflectionEnvironmentParams = {
                std::exp2(std::clamp(record->reflectionEnvironmentExposure, -16.f, 16.f)),
                glm::radians(record->reflectionEnvironmentRotation), 1.f, 0.f };
            const auto& sh = record->reflectionEnvironmentSH;
            std::copy(sh.begin(), sh.end(), data.reflectionEnvironmentSH);
            if (record->reflectionEnvironmentSpecular)
            {
                textures[6] = record->reflectionEnvironmentSpecular;
                data.reflectionEnvironmentParams.w = 1.f;
            }
        }
        data.textureUvSets0 = { float(record->baseColorUvSet),
            float(record->metallicRoughnessUvSet), float(record->normalUvSet),
            float(record->occlusionUvSet) };
        // z: triplanar metres per repeat, w: foliage colour variation, or
        // minus the weathering (opaque materials; Object.hlsl); terrain draws
        // reuse these lanes for their tiling and runtime lighting after the
        // material record is applied.
        const float foliageVariation = std::clamp(record->foliageColorVariation, 0.f, 1.f);
        data.textureUvSets1 = { float(record->emissiveUvSet),
            float(record->heightUvSet), record->facadeBays > 0.f && !record->interiorEnabled ? 0.f : std::max(0.f, record->triplanarScale),
            foliageVariation > 0.f ? foliageVariation : -std::clamp(record->weathering, 0.f, 2.f) };
        cached.data.resize(sizeof(data));
        std::memcpy(cached.data.data(), &data, sizeof(data));
        cached.textures = textures;
        cached.initial = initialTextures;
        cached.doubleSided = doubleSided;
        cached.alphaMode = uint32_t(alphaMode);
        cached.revision = material.revision;
        cached.frame = renderer.FrameMaterialSerial();
        cached.ambient = renderer.FrameSettings().ambientColor;
        cached.environmentSeed = environmentSeed.environmentParams;
        cached.reflectionSeed = environmentSeed.reflectionEnvironmentParams;
    }
    return { data, textures, doubleSided, alphaMode };
}

namespace
{
void ApplyMaterialData(const ObjectGPUData& data, const glm::vec3& cameraPosition,
    const glm::vec3& irradiance, ObjectGPUData& objectData);
}

size_t g_materialRecordMisses = 0;

void SceneRendererDrawPreparation::MaterialTextureIdentity(
    const MaterialRenderRecord& material, std::array<const void*, 9>& textures)
{
    static_assert(MaterialRenderRecord::TextureFieldCount == 9);
    for (size_t field = 0; field < MaterialRenderRecord::TextureFieldCount; ++field)
        textures[field] = material.textures[field].graphics.get();
}


void SceneRendererDrawPreparation::ResolveAndApplyMaterialRecord(
    SceneRenderer& renderer,
    const Engine::Components::Material* materialKey,
    const MaterialRenderRecord& material,
    ObjectGPUData& objectData,
    std::array<const Engine::Graphics::IGraphicsTexture*, 30>& textures,
    const glm::vec3& cameraPosition,
    const glm::vec3& irradiance,
    bool allowNormalMapping,
    bool allowParallaxMapping,
    bool allowSubsurfaceScattering,
    bool allowEnvironmentDiffuse,
    bool allowReflections,
    bool& doubleSided,
    Engine::Components::MaterialAlphaMode& alphaMode)
{
    const uint32_t variant = (allowNormalMapping ? 1u : 0u) |
        (allowParallaxMapping ? 2u : 0u) |
        (allowEnvironmentDiffuse ? 4u : 0u) |
        (allowReflections ? 8u : 0u) |
        (allowSubsurfaceScattering ? 16u : 0u);
    if (Engine::Rendering::MaterialCachePolicy::Get().RenderMaterialCacheEnabled())
    {
        const auto byMaterial = renderer.m_renderMaterialCache.find(materialKey);
        if (byMaterial != renderer.m_renderMaterialCache.end())
        {
            const auto found = byMaterial->second.find(variant);
            if (found != byMaterial->second.end())
            {
                const auto& cached = found->second;
                if (MaterialRecordValid(renderer.FrameMaterialSerial(), renderer.FrameSettings().ambientColor, material, cached, objectData,
                    textures))
                {
                    // operator new storage: aligned for ObjectGPUData.
                    ApplyMaterialData(*reinterpret_cast<const ObjectGPUData*>(cached.data.data()),
                        cameraPosition, irradiance, objectData);
                    textures = cached.textures;
                    doubleSided = cached.doubleSided;
                    alphaMode = static_cast<Engine::Components::MaterialAlphaMode>(cached.alphaMode);
                    return;
                }
            }
        }
    }
    ++g_materialRecordMisses;
    const auto resolved = ResolveMaterialRecord(renderer, materialKey, material, objectData, textures,
        cameraPosition, allowNormalMapping, allowParallaxMapping, allowSubsurfaceScattering,
        allowEnvironmentDiffuse, allowReflections);
    ApplyMaterialRecord(resolved, cameraPosition, irradiance, objectData);
    textures = resolved.textures;
    doubleSided = resolved.doubleSided;
    alphaMode = resolved.alphaMode;
}

void SceneRendererDrawPreparation::ApplyMaterialRecord(
    const ResolvedMaterialRecord& material,
    const glm::vec3& cameraPosition,
    const glm::vec3& irradiance,
    ObjectGPUData& objectData)
{
    ApplyMaterialData(material.data, cameraPosition, irradiance, objectData);
}

namespace
{
void ApplyMaterialData(const ObjectGPUData& data, const glm::vec3& cameraPosition,
    const glm::vec3& irradiance, ObjectGPUData& objectData)
{
    objectData.ambientUnlit = data.ambientUnlit;
    objectData.baseColor = data.baseColor;
    objectData.blinnPhongSpecularShininess = data.blinnPhongSpecularShininess;
    objectData.emissiveOcclusion = data.emissiveOcclusion;
    objectData.environmentParams = data.environmentParams;
    objectData.materialParams = data.materialParams;
    objectData.parallaxParams = data.parallaxParams;
    objectData.pmxEdgeColor = data.pmxEdgeColor;
    objectData.pmxParams = data.pmxParams;
    objectData.pmxSphereTint = data.pmxSphereTint;
    objectData.pmxTextureTint = data.pmxTextureTint;
    objectData.pmxToonTint = data.pmxToonTint;
    objectData.reflectionEnvironmentParams = data.reflectionEnvironmentParams;
    std::copy(std::begin(data.reflectionEnvironmentSH),
        std::end(data.reflectionEnvironmentSH),
        objectData.reflectionEnvironmentSH);
    objectData.subsurfaceColorWeight = data.subsurfaceColorWeight;
    objectData.subsurfaceRadiusThickness = data.subsurfaceRadiusThickness;
    objectData.subsurfaceTransmission = data.subsurfaceTransmission;
    objectData.textureUvSets0 = data.textureUvSets0;
    objectData.textureUvSets1 = data.textureUvSets1;
    objectData.viewPositionAlphaCutoff = data.viewPositionAlphaCutoff;
    objectData.ambientUnlit += glm::vec4(irradiance, 0.f);
    objectData.viewPositionAlphaCutoff = glm::vec4(cameraPosition,
        data.viewPositionAlphaCutoff.w);
}
}
}
