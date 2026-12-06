#include "Core/Rendering/SceneRenderer.h"
#include "Core/Rendering/SceneRenderer/Frame/SceneRendererDrawPreparation.h"
#include "Core/Rendering/SceneRenderer/Frame/SceneTerrainFrame.h"

#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Mesh/MeshRenderState.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Components/Terrain/Terrain.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Objects/TerrainBatchAppearance.h"
#include "Core/Components/Terrain/Data/TerrainLayerArrays.h"
#include "Core/Components/Terrain/Volume/VolumeTerrain.h"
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
    if (shadowOnly || minimumProjectedPixels <= 0.f || !mesh ||
        !mesh->HasBounds() || hasSprite || belongsToPreview)
        return false;
    const auto bounds = Engine::Rendering::TransformBounds(
        mesh->GetBoundsMin(), mesh->GetBoundsMax(), item.source->world);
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
        (!draw.material || IsFastFoliageSurface(draw.material) ||
            draw.material->shader.empty()) &&
        (draw.gpuLod >= 0 || (draw.drawData.flags & 0x00100000u));
    return eligible ? source : nullptr;
}

void SceneRendererDrawPreparation::BindObjectGeometry(
    PreparedDraw& draw,
    const SceneRenderer::FrameRenderItem& item,
    bool useSourceChart,
    bool useSoftSurface)
{
    auto* mesh = item.mesh;
    auto* sprite = item.sprite;
    draw.vertexBuffer = sprite
        ? item.spriteVertexBuffer
        : (!useSourceChart && item.warpedVertexBuffer
            ? item.warpedVertexBuffer
            : (mesh ? (useSoftSurface ? mesh->GetPosedVertexBuffer()
                : mesh->GetGraphicsBuffer()) : nullptr));
    // A posed or warped buffer holds full vertices whatever the mesh's own is.
    draw.surfaceFormat = !sprite && mesh && mesh->UsesSurfaceVertexFormat() &&
        draw.vertexBuffer == mesh->GetGraphicsBuffer();
    draw.vertexStride = sprite
        ? sprite->GetVertexStride()
        : (mesh->UsesSurfaceVertexFormat() && !draw.surfaceFormat
            ? uint32_t(sizeof(Engine::Components::Mesh::Vertex)) : mesh->GetVertexStride());
    draw.vertexCount = sprite
        ? sprite->GetVertexCount() : mesh->GetVertexCount();
    draw.shadowMesh = mesh;
    draw.shadowMeshLod = -1;
    if (!sprite && mesh && !mesh->IsInstanced() &&
        draw.gpuLod > 0 && mesh->gpuLodSelection)
    {
        if (auto* runtimeShadowMesh = mesh->GetRuntimeLodMesh(draw.gpuLod))
        {
            draw.shadowMesh = runtimeShadowMesh;
            draw.shadowMeshLod = draw.gpuLod;
        }
    }
    draw.shadowVertexBuffer = sprite
        ? draw.vertexBuffer
        : (draw.shadowMesh ? draw.shadowMesh->GetGraphicsBuffer()
            : draw.vertexBuffer);
    draw.shadowVertexStride = sprite
        ? draw.vertexStride
        : (draw.shadowMesh ? draw.shadowMesh->GetVertexStride()
            : draw.vertexStride);
    draw.shadowSurfaceFormat = !sprite && (draw.shadowMesh
        ? draw.shadowMesh->UsesSurfaceVertexFormat() : draw.surfaceFormat);
    draw.shadowVertexCount = sprite
        ? draw.vertexCount
        : (draw.shadowMesh ? draw.shadowMesh->GetVertexCount()
            : draw.vertexCount);
    const bool usesDirectMeshBuffer = !sprite && !useSourceChart &&
        !item.warpedVertexBuffer;
    if (usesDirectMeshBuffer && mesh && mesh->GetIndexBuffer())
    {
        draw.indexBuffer = mesh->GetIndexBuffer();
        draw.indexCount = mesh->GetIndexCount();
    }
    if (usesDirectMeshBuffer && draw.shadowMesh &&
        draw.shadowMesh->GetIndexBuffer())
    {
        draw.shadowIndexBuffer = draw.shadowMesh->GetIndexBuffer();
        draw.shadowIndexCount = draw.shadowMesh->GetIndexCount();
    }
}

namespace
{
using TextureField = std::shared_ptr<Engine::Components::Texture> Engine::Components::Material::*;
// The texture fields a material record reads, by CachedRenderMaterial::TextureSource::field.
constexpr std::array<TextureField, 9> kMaterialTextureFields{
    &Engine::Components::Material::baseColorTexture, &Engine::Components::Material::sphereTexture,
    &Engine::Components::Material::toonTexture, &Engine::Components::Material::metallicRoughnessTexture,
    &Engine::Components::Material::normalTexture, &Engine::Components::Material::occlusionTexture,
    &Engine::Components::Material::emissiveTexture, &Engine::Components::Material::subsurfaceThicknessTexture,
    &Engine::Components::Material::heightTexture};

// Almost every landscape draw has its own Material copy (generated batches),
// so a record kept for one frame was rebuilt for ~500 of ~640 camera draws
// every frame. ENGINE_MATERIAL_RECORDS_ACROSS_FRAMES=0 keeps them per frame (A/B).
template<class Cached>
bool MaterialRecordValid(uint64_t serial, const glm::vec3& ambient, const Engine::Components::Material& material,
    const Cached& cached, const ObjectGPUData& seed,
    const std::array<const Engine::Graphics::IGraphicsTexture*, 30>& initialTextures)
{
    if (cached.data.size() != sizeof(ObjectGPUData) || cached.revision != material.GetConfigurationRevision() ||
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
        // The field still holds that Texture (so it is alive), and it still
        // resolves to the same GPU texture (streaming swaps it).
        const auto& texture = material.*kMaterialTextureFields[source.field];
        if (texture.get() != source.texture) return false;
        if ((texture ? static_cast<const void*>(texture->GetGraphicsTexture()) : nullptr) != source.graphics)
            return false;
    }
    return true;
}
}

ResolvedMaterialRecord SceneRendererDrawPreparation::ResolveMaterialRecord(
    SceneRenderer& renderer,
    Engine::Components::Material& material,
    const ObjectGPUData& environmentSeed,
    const std::array<const Engine::Graphics::IGraphicsTexture*, 30>& initialTextures,
    const glm::vec3& cameraPosition,
    bool allowNormalMapping,
    bool allowParallaxMapping,
    bool allowSubsurfaceScattering,
    bool allowEnvironmentDiffuse,
    bool allowReflections)
{
    Scene& scene = renderer.GetScene();
    scene.AssertOwnerThread();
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
        ? renderer.m_renderMaterialCache[&material][variant] : uncached;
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
        auto* mat = &material;
        alphaMode = material.GetAlphaMode();
        doubleSided = material.doubleSided;
        uint32_t textureFlags = material.useVertexColors ? 0u : 4096u;
        cached.sourceCount = 0;
        cached.frameScoped = false;
        auto prepareTexture = [&](uint32_t slot,
            const std::shared_ptr<Engine::Components::Texture>& texture,
            uint32_t flag)
        {
            const auto* graphicsTexture = texture
                ? texture->GetGraphicsTexture() : nullptr;
            textures[slot] = graphicsTexture;
            if (graphicsTexture) textureFlags |= flag;
            for (uint8_t field = 0; field < kMaterialTextureFields.size(); ++field)
                if (&(material.*kMaterialTextureFields[field]) == &texture)
                {
                    if (cached.sourceCount < cached.sources.size())
                        cached.sources[cached.sourceCount++] = {field, texture.get(), graphicsTexture};
                    else cached.frameScoped = true;
                    break;
                }
        };
        prepareTexture(0, mat->baseColorTexture, 1u);
        prepareTexture(10, mat->sphereTexture, 256u);
        prepareTexture(11, mat->toonTexture, 512u);
        prepareTexture(1, mat->metallicRoughnessTexture, 2u);
        if (allowNormalMapping) prepareTexture(2, mat->normalTexture, 4u);
        prepareTexture(3, mat->occlusionTexture, 8u);
        prepareTexture(4, mat->emissiveTexture, 16u);
        if (allowSubsurfaceScattering && mat->subsurfaceEnabled &&
            mat->subsurfaceWeight > 0.f && !mat->unlit &&
            alphaMode != Engine::Components::MaterialAlphaMode::Blend)
            prepareTexture(9, mat->subsurfaceThicknessTexture, 128u);
        if (allowParallaxMapping) prepareTexture(5, mat->heightTexture, 64u);
        if (alphaMode == Engine::Components::MaterialAlphaMode::Mask)
            textureFlags |= 32u;
        // Vertex alpha as the texture mask (Material::vertexAlphaMasksTextures).
        if (mat->vertexAlphaMasksTextures && alphaMode == Engine::Components::MaterialAlphaMode::Opaque)
            textureFlags |= 1024u;
        // Octahedral impostors (Material::impostorBillboard): 1024 with the
        // mask flag 32 (Object.hlsl IsImpostorDraw).
        if (mat->impostorBillboard && alphaMode == Engine::Components::MaterialAlphaMode::Mask)
            textureFlags |= 1024u;

        data.baseColor = glm::vec4(mat->diffuseColor, mat->baseColorAlpha);
        data.pmxTextureTint = glm::vec4(mat->baseColorTextureTint,
            mat->baseColorTextureTintAlpha);
        data.pmxSphereTint = mat->sphereTint;
        data.pmxToonTint = mat->toonTint;
        data.pmxEdgeColor = mat->edgeColor;
        // Fake interiors (BuildingInterior.hlsl) in the PMX sphere tint and
        // edge colour slots, which only PMX materials read.
        if (mat->interiorEnabled)
        {
            data.pmxSphereTint = {mat->interiorRoomDepth, mat->interiorLitShare,
                mat->interiorLightBrightness, mat->interiorDaylight};
            data.pmxEdgeColor = {mat->interiorBlur, mat->interiorBlindShare,
                mat->interiorFurniture, mat->interiorTransmission};
        }
        // Box facades (Material::facadeBays): mapped in the vertex shader from
        // each placement's frame (Object.hlsl BoxFacadeMapping), so the pixel
        // shader's triplanar is off; the grid rides in the sphere tint lane.
        const bool boxFacade = mat->facadeBays > 0.f && mat->triplanarScale > 0.f && !mat->interiorEnabled;
        if (boxFacade)
        {
            textureFlags |= 8388608u;
            data.pmxSphereTint = {mat->triplanarScale, mat->facadeBays, mat->facadeStoreys,
                mat->facadeTintVariation};
        }
        data.pmxParams = { mat->edgeWidth, static_cast<float>(mat->sphereMode),
            static_cast<float>(mat->builtinToon), mat->edgeEnabled ? 1.f : 0.f };
        data.ambientUnlit = glm::vec4(renderer.FrameSettings().ambientColor + mat->ambientColor,
            mat->unlit ? 1.f : 0.f);
        data.emissiveOcclusion = glm::vec4(mat->emissiveColor, mat->occlusionStrength);
        data.materialParams = { mat->metallicFactor, mat->roughnessFactor,
            mat->normalScale, static_cast<float>(textureFlags) };
        if (mat->specularModel == "BlinnPhong")
            data.blinnPhongSpecularShininess = glm::vec4(mat->specularColor,
                std::max(mat->shininess, 0.f) + 1.f);
        if (allowSubsurfaceScattering && mat->subsurfaceEnabled && !mat->unlit &&
            alphaMode != Engine::Components::MaterialAlphaMode::Blend)
        {
            data.subsurfaceColorWeight = glm::vec4(mat->subsurfaceColor,
                mat->subsurfaceWeight);
            data.subsurfaceRadiusThickness = glm::vec4(mat->subsurfaceRadius,
                mat->subsurfaceThickness);
            data.subsurfaceTransmission.x = mat->subsurfaceTransmission;
        }
        // y: leaf lighting for masked foliage (Material::foliageTranslucency,
        // Object.hlsl FoliageLeafLight).
        if (alphaMode == Engine::Components::MaterialAlphaMode::Mask && !mat->unlit)
        {
            data.subsurfaceTransmission.y = std::clamp(mat->foliageTranslucency, 0.f, 2.f);
            // z: crown scatter (Material::foliageCrownScatter, FoliageTransmission).
            data.subsurfaceTransmission.z = std::clamp(mat->foliageCrownScatter, 0.f, 1.f);
            // w: how much the leaves' sun specular is reduced (1 -
            // Material::foliageSpecular; 0, the default, keeps it whole).
            data.subsurfaceTransmission.w = 1.f - std::clamp(mat->foliageSpecular, 0.f, 1.f);
        }
        data.viewPositionAlphaCutoff = glm::vec4(cameraPosition, mat->alphaCutoff);
        // w: parallax flags in the integer part (1 = height texture stores
        // depth, 2 = relief self-shadow, 4 = clip outside 0..1 UV, 8 = depth
        // offset, 16 = editor cost view) and the self-shadow strength * 0.5
        // in the fraction (see Object.hlsl).
        const int parallaxFlags = (mat->heightIsDepth ? 1 : 0) |
            (mat->parallaxSelfShadow ? 2 : 0) | (mat->parallaxClampUv ? 4 : 0) |
            (mat->parallaxDepthOffset ? 8 : 0) | (mat->parallaxCostView ? 16 : 0);
        data.parallaxParams = { mat->heightScale, mat->heightMinSteps,
            mat->heightMaxSteps, static_cast<float>(parallaxFlags) +
                std::clamp(mat->parallaxShadowStrength, 0.f, 1.f) * 0.5f };
        data.environmentParams.z = allowEnvironmentDiffuse
            ? mat->environmentDiffuseStrength : 0.f;
        data.environmentParams.w = allowReflections ? mat->reflectionStrength : 0.f;
        if (allowReflections)
        if (const auto environment = renderer.ResolveReflectionEnvironment(*mat))
        {
            cached.frameScoped = true;
            data.reflectionEnvironmentParams = {
                std::exp2(std::clamp(mat->reflectionEnvironmentExposure, -16.f, 16.f)),
                glm::radians(mat->reflectionEnvironmentRotation), 1.f, 0.f };
            const auto& sh = environment->GetRadianceSH();
            std::copy(sh.begin(), sh.end(), data.reflectionEnvironmentSH);
            if (environment->GetSpecularTexture())
            {
                textures[6] = environment->GetSpecularTexture();
                data.reflectionEnvironmentParams.w = 1.f;
            }
        }
        data.textureUvSets0 = { float(mat->baseColorUvSet),
            float(mat->metallicRoughnessUvSet), float(mat->normalUvSet),
            float(mat->occlusionUvSet) };
        // z: triplanar metres per repeat, w: foliage colour variation, or
        // minus the weathering (opaque materials; Object.hlsl); terrain draws
        // reuse these lanes for their tiling and runtime lighting after the
        // material record is applied.
        const float foliageVariation = std::clamp(mat->foliageColorVariation, 0.f, 1.f);
        data.textureUvSets1 = { float(mat->emissiveUvSet),
            float(mat->heightUvSet), mat->facadeBays > 0.f && !mat->interiorEnabled ? 0.f : std::max(0.f, mat->triplanarScale),
            foliageVariation > 0.f ? foliageVariation : -std::clamp(mat->weathering, 0.f, 2.f) };
        cached.data.resize(sizeof(data));
        std::memcpy(cached.data.data(), &data, sizeof(data));
        cached.textures = textures;
        cached.initial = initialTextures;
        cached.doubleSided = doubleSided;
        cached.alphaMode = uint32_t(alphaMode);
        cached.revision = material.GetConfigurationRevision();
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
    const Engine::Components::Material& material, std::array<const void*, 9>& textures)
{
    for (size_t field = 0; field < kMaterialTextureFields.size(); ++field)
    {
        const auto& texture = material.*kMaterialTextureFields[field];
        textures[field] = texture ? static_cast<const void*>(texture->GetGraphicsTexture()) : nullptr;
    }
}


void SceneRendererDrawPreparation::ResolveAndApplyMaterialRecord(
    SceneRenderer& renderer,
    Engine::Components::Material& material,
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
        const auto byMaterial = renderer.m_renderMaterialCache.find(&material);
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
    const auto resolved = ResolveMaterialRecord(renderer, material, objectData, textures,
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

void SceneRendererDrawPreparation::PrepareTerrainMaterial(
    SceneRenderer& renderer,
    const SceneRenderer::FrameRenderItem& item,
    PreparedDraw& draw,
    ObjectGPUData& objectData,
    bool includeEditorVisuals,
    bool forceUnlitMode,
    TerrainMaterialState& state)
{
    auto* mesh = item.mesh;
    auto* object = item.object;
    // Only terrain cells and batches carry layer materials; skip the
    // component scans for every other draw.
    if (!mesh || !item.terrainSurface)
        return;
    auto* terrain = object->GetComponent<Engine::Components::Terrain>();
    auto* batch = object->GetComponent<Engine::Components::TerrainBatchAppearance>();
    if (!terrain && !batch)
        return;
    // ENGINE_TERRAIN_LEVEL_DEBUG=1: flat colour by chunk level / distant node
    // size (Object.hlsl, terrainTrailReserved.w 20 + level).
    // (2: odd frames only, SceneRendering sets PassLevelDebugDraws.)
    static const bool levelDebug = [] {
        const char* value = std::getenv("ENGINE_TERRAIN_LEVEL_DEBUG");
        return value != nullptr && value[0] && value[0] != '0' && value[0] != '2' && value[0] != '3'; }();
    if (levelDebug || renderer.PassLevelDebugDraws())
        objectData.terrainTrailReserved = glm::vec4(0.f, 0.f, 0.f,
            (renderer.m_levelDistanceDraws && !levelDebug ? 40.f : 20.f) +
            float(batch && batch->debugLevel >= 0 ? batch->debugLevel : 9));
    // Compact terrain vertices carry no layer weights: only a cell with a
    // paint map (Terrain::compactMesh) can be shaded with its layers.
    // Distant terrain tiles carry no layers at all (vertex colour only), so
    // their compact vertices still take the distant-terrain path below.
    if (mesh->UsesTerrainVertexFormat() && (!terrain || !terrain->HasPaintMap()) &&
        !(batch && batch->distantVisual))
        return;

    const auto& materials = terrain ? terrain->GetArrayMaterials() : batch->materials;
    bool textured = false;
    for (uint32_t slot = 0; slot < 6; ++slot)
        draw.textures[slot] = nullptr;
    // Masks: w albedo, x normal, y roughness or AO, z height blend. Slices a
    // layer lacks hold neutral values, so the masks only skip fetches. Up to
    // the shader's layer count (the inspector refuses more:
    // TerrainManager::PaintLayerLimitReason).
    constexpr size_t maxLayers = Engine::Components::TerrainLayerArrays::MaxLayers;
    static_assert(sizeof(objectData.terrainLayerParams) / sizeof(objectData.terrainLayerParams[0]) == maxLayers &&
        sizeof(objectData.terrainMacroColors) / sizeof(objectData.terrainMacroColors[0]) >= maxLayers,
        "the object record's per-layer data must cover the terrain layers");
    for (size_t layer = 0; layer < std::min<size_t>(materials.size(), maxLayers); ++layer)
    {
        const auto* material = materials[layer].get();
        const uint32_t bit = 1u << layer;
        // x: roughness and normal scale as two halves; y: the lush tint
        // (Material::PackTerrainLushTint), which needed the room (the record
        // is full); Object.hlsl TerrainLayerRoughness / NormalScale / LushTint.
        const uint32_t surface = glm::packHalf2x16(glm::vec2(
            material ? material->roughnessFactor : 1.f, material ? material->normalScale : 1.f));
        // Bit 27: regular tiling (Object.hlsl TerrainLayerRegular).
        const uint32_t lush = Engine::Components::Material::PackTerrainLushTint(material) |
            (material && material->terrainRegularTiling ? (1u << 27) : 0u);
        float surfaceBits = 0.f, lushBits = 0.f;
        std::memcpy(&surfaceBits, &surface, sizeof(surface));
        std::memcpy(&lushBits, &lush, sizeof(lush));
        objectData.terrainLayerParams[layer] = {
            surfaceBits,
            lushBits,
            material ? material->terrainHeightBlendStrength : 0.f,
            material ? material->terrainUvScale : 1.f };
        if (!material) continue;
        objectData.terrainMacroColors[layer] = glm::vec4(
            glm::length(material->terrainMacroColor) > 0.f
                ? material->terrainMacroColor : material->diffuseColor, 0.f);
        if (material->baseColorTexture) objectData.terrainMapMasks.w |= bit;
        if (material->normalTexture) objectData.terrainMapMasks.x |= bit;
        if (material->metallicRoughnessTexture || material->occlusionTexture)
            objectData.terrainMapMasks.y |= bit;
        if (material->heightTexture && material->terrainHeightBlendStrength > 0.f)
            objectData.terrainMapMasks.z |= bit;
        textured |= material->baseColorTexture || material->normalTexture ||
            material->metallicRoughnessTexture || material->occlusionTexture ||
            material->heightTexture;
    }
    // Layers are shaded from three Texture2DArrays (slots 12-14, slice = layer).
    // Until they are built the shader shows each layer's mean color.
    const auto* arrays = textured ? Engine::Components::TerrainLayerArrays::Acquire(
        materials, renderer.m_graphicsProvider) : nullptr;
    if (arrays)
    {
        draw.textures[12] = arrays->albedoHeight.get();
        draw.textures[13] = arrays->normal.get();
        draw.textures[14] = arrays->roughAo.get();
        draw.textureSlotCount = std::max(draw.textureSlotCount, 15u);
        // Measured means replace the material's flat color when no macro
        // color was authored.
        for (size_t layer = 0; layer < std::min<size_t>(materials.size(), 6); ++layer)
            if (const auto* material = materials[layer].get();
                material && glm::length(material->terrainMacroColor) <= 0.f &&
                (arrays->albedoMask & (1u << layer)))
                objectData.terrainMacroColors[layer] =
                    glm::vec4(arrays->meanAlbedo[layer], 0.f);
        // Relief depth per layer (macro color w), only where a height map exists.
        for (size_t layer = 0; layer < std::min<size_t>(materials.size(), 6); ++layer)
            if (const auto* material = materials[layer].get();
                material && (arrays->heightMask & (1u << layer)))
                objectData.terrainMacroColors[layer].w = std::max(material->heightScale, 0.f);
    }

    // Ground cover colours tint the ground under and beyond the cover. A
    // volume chunk (a batch under its cell) takes its cell's cover.
    const auto* coverTerrain = terrain ? terrain
        : object->Parent ? object->Parent->GetComponent<Engine::Components::Terrain>() : nullptr;
    if (coverTerrain && coverTerrain->groundCover.strength > 0.f && coverTerrain->groundCover.layerMask)
    {
        const auto& cover = coverTerrain->groundCover;
        objectData.groundCoverColor = glm::vec4(cover.color, std::clamp(cover.strength, 0.f, 1.f));
        objectData.groundCoverRange = glm::vec4(cover.fadeStart, cover.fadeEnd,
            static_cast<float>(cover.layerMask & 63u), std::clamp(cover.rootShade, 0.f, 1.f));
    }
    objectData.baseColor = glm::vec4(1.f);
    objectData.materialParams.w = textured ? 2048.f : 0.f;
    if (textured && arrays) objectData.materialParams.w += 262144.f;
    // The draw's terrain manager as the frame was prepared (the packet's);
    // read from the live manager on the immediate paths.
    TerrainManagerFrame liveManager;
    const TerrainManagerFrame* reliefManager = nullptr;
    if (const auto* constants = SceneRenderer::RecordingConstants(); constants && constants->terrain)
        reliefManager = constants->terrain->Find(object);
    else if (auto* manager = object->GetComponentInParent<Engine::Components::TerrainManager>())
    {
        liveManager = TerrainManagerFrame::Capture(*manager, renderer.m_graphicsProvider);
        reliefManager = &liveManager;
    }
    // Distant terrain keeps its own path (Object.hlsl flag 16384) and only
    // learns that its layers are bound (4194304): its compact vertices carry
    // no weights, so the near layered path must not run for it. The shader
    // infers the layers from the macro colour and the slope (steep layer).
    const bool distantLayers = batch && batch->distantVisual;
    if (distantLayers)
    {
        objectData.materialParams.w = textured && arrays ? 4194304.f : 0.f;
        if (reliefManager)
        {
            objectData.terrainSteep = glm::vec4(.25f, .45f,
                static_cast<float>(std::clamp(reliefManager->volumeSteepLayer, 0, 5)), 1.f);
            // Grass to the horizon (G1-G2): the loaded cells' ground cover on
            // the distant nodes, weighted per pixel by the macro map's grass
            // share; SceneRendering gives such draws the wind time.
            const auto& cover = reliefManager->distantCover;
            if (cover.strength > 0.f && reliefManager->distantGrass)
            {
                objectData.groundCoverColor = glm::vec4(cover.color, std::clamp(cover.strength, 0.f, 1.f));
                objectData.groundCoverRange = glm::vec4(0.f, 0.f, float(cover.layerMask & 63u), cover.rootShade);
            }
        }
    }
    if (!distantLayers && textured && arrays &&
        (reliefManager ? reliefManager->reliefMapping : (terrain && terrain->reliefMapping)))
    {
        objectData.materialParams.w += 1048576.f;
        if (reliefManager ? reliefManager->reliefShadows : (terrain && terrain->reliefShadows))
            objectData.materialParams.w += 2097152.f;
    }
    // Paint map (slot 15) replaces the vertex weights where a cell has one.
    if (terrain && textured)
        if (const auto* paint = terrain->GetPaintTexture(renderer.m_graphicsProvider))
        {
            draw.textures[15] = paint;
            draw.textureSlotCount = std::max(draw.textureSlotCount, 16u);
            objectData.materialParams.w += 524288.f;
        }
    // A volume chunk of a cell takes the cell's paint map too: its vertex
    // weights are sampled at the chunk's spacing, which coarsens with its
    // level, so materials followed the mesh LOD. Per pixel they do not.
    // Its UV is the cell's 0..1 (VolumeTerrain ApplyPaintWeights); the
    // steep layer, baked into the vertex weights, is blended in per pixel.
    if (!terrain && batch && !batch->distantVisual && textured && object->Parent)
        if (auto* cell = object->Parent->GetComponent<Engine::Components::Terrain>())
            if (const auto* paint = cell->GetPaintTexture(renderer.m_graphicsProvider))
            {
                draw.textures[15] = paint;
                draw.textureSlotCount = std::max(draw.textureSlotCount, 16u);
                objectData.materialParams.w += 524288.f;
                if (const auto* volume = object->Parent->GetComponent<Engine::Components::VolumeTerrain>())
                    objectData.terrainSteep = glm::vec4(volume->steepStart, volume->steepEnd,
                        static_cast<float>(std::clamp(volume->steepLayer, 0, 5)), 1.f);
            }
    auto* terrainManager = reliefManager;
    if (!includeEditorVisuals && !forceUnlitMode && terrainManager &&
        terrainManager->fastRuntimeLighting)
    {
        objectData.materialParams.w += batch && batch->distantVisual
            ? 16384.f : 8192.f;
        objectData.textureUvSets1.w = static_cast<float>(
            std::max(terrainManager->loadedRadius, terrainManager->farRadius)) *
            std::max(terrainManager->cellsX * terrainManager->cellWidth,
                terrainManager->cellsY * terrainManager->cellDepth);
    }
    objectData.textureUvSets1.z = terrain ? terrain->textureTiling : batch->textureTiling;
    // Layer textures map world X/Z, in the editor too: volume chunks (all
    // terrain since the volume-first conversion) carry no per-cell UV, so
    // the editor's view showed each layer as one flat texel.
    if (terrainManager)
        objectData.textureUvSets1.x = std::max(
            terrainManager->cellsX * terrainManager->cellWidth,
            terrainManager->cellsY * terrainManager->cellDepth);
    // A standalone terrain maps world X/Z over its own extent, which also
    // enables the cliff side projections.
    if (!terrainManager && terrain)
        objectData.textureUvSets1.x = std::max(terrain->cellsX * terrain->cellWidth,
            terrain->cellsY * terrain->cellDepth);
    // A standalone batch surface (VolumeTerrain) states its own extent.
    else if (!terrainManager && batch && batch->worldExtent > 0.f)
        objectData.textureUvSets1.x = batch->worldExtent;
    // Hex-tiling: the manager's stochastic variation switch; always on for
    // standalone terrain.
    if (!terrainManager || terrainManager->stochasticTerrainVariation)
        objectData.materialParams.w += 65536.f;
    if (terrainManager && terrainManager->terrainMacroColorEnabled)
        objectData.materialParams.w += 131072.f;
    // Macro color map: terrain leaves material slots 0-5 empty (slot 4 holds
    // the long-range sun shadow), so the map borrows slot 5.
    if (terrainManager)
        if (const auto& macro = terrainManager->macro; macro.texture)
        {
            draw.textures[5] = macro.texture;
            draw.textureSlotCount = std::max(draw.textureSlotCount, 6u);
            // Its normals (slot 2, also unused by terrain) light distant tiles.
            if (macro.normalTexture) draw.textures[2] = macro.normalTexture;
            objectData.terrainMacroMap = macro.mapping;
            // The fade must be complete where the loaded cells end (their
            // nearest edge: loadedRadius cells past the camera's cell), or
            // the two sides of the border differ: with 256-640 m and the edge
            // at ~384 m the loaded side was a third of the way to the map's
            // colour (user, 2026-11-28: a colour seam). The properties stay
            // as set; the fade is clamped to the edge.
            const float loadedEdge = std::max(1.f, float(terrainManager->loadedRadius)) *
                float(terrainManager->cellsX) * terrainManager->cellWidth;
            float macroFar = std::min(std::max(terrainManager->macroColorFar,
                terrainManager->macroColorNear + 1.f), loadedEdge);
            float macroNear = std::min(terrainManager->macroColorNear, macroFar * 0.6f);
            // Distant tiles shaded from the paint (distantPaint): they are
            // the loaded cells' material at 16 m, so the cells keep their
            // layers to their edge and do not fade to the macro colour.
            const bool distantPaint = terrainManager->distantPaintActive;
            if (distantPaint) { macroNear = 1.e6f; macroFar = 1.e6f + 1.f; }
            if (distantPaint && batch && batch->distantVisual && textured && arrays)
            {
                draw.textures[15] = macro.paintTexture;
                draw.textureSlotCount = std::max(draw.textureSlotCount, 16u);
                objectData.materialParams.w += 524288.f;
                // The loaded cells' scanned rock for steep faces: slice + 1
                // and tint (RGB8) packed in the trail offset's spare z,
                // repeats per metre in w (the record is full).
                const auto& rock = terrainManager->farRock;
                if (rock.slice >= 0 && size_t(rock.slice) < materials.size() &&
                    (arrays->albedoMask & (1u << rock.slice)))
                {
                    const glm::vec3 tint = glm::clamp(rock.tint * .5f, glm::vec3(0.f), glm::vec3(1.f));
                    const uint32_t packed = uint32_t(rock.slice + 1) |
                        (uint32_t(std::lround(tint.r * 255.f)) << 8) |
                        (uint32_t(std::lround(tint.g * 255.f)) << 16) |
                        (uint32_t(std::lround(tint.b * 255.f)) << 24);
                    std::memcpy(&objectData.terrainTrailOffset.z, &packed, sizeof(packed));
                    objectData.terrainTrailOffset.w = rock.repeatsPerMetre;
                }
            }
            objectData.terrainMacroParams = glm::vec4(macroNear, macroFar,
                // z: bound (> 0.5) and the far canopy distance (Object.hlsl
                // paints canopy over its last 10 %; 1 = everywhere).
                // w: 0 without normals, else 1 + canopy relief.
                std::max(1.f, terrainManager->farCanopyDistance), macro.normalTexture
                    ? 1.f + std::clamp(terrainManager->canopyRelief, 0.f, 1.f) : 0.f);
        }
    // Trails (TerrainManager trails; Object.hlsl TerrainTrailSample): their
    // segments and bin grid in slot 3, which terrain leaves empty.
    if (terrainManager)
        if (const auto& trails = terrainManager->trails; trails.texture)
        {
            draw.textures[3] = trails.texture;
            draw.textureSlotCount = std::max(draw.textureSlotCount, 4u);
            objectData.terrainTrailGrid = trails.grid;
            objectData.terrainTrailKeys = trails.keys;
            if (terrainManager->owner)
            {
                const glm::dvec3 origin = terrainManager->origin;
                objectData.terrainTrailOffset.x = float(origin.x);
                objectData.terrainTrailOffset.y = float(origin.z);
            }
        }
    if (!terrainManager || !terrainManager->measurementGrid)
        return;

    if (!state.measurementGridTexture)
    {
        state.measurementGridTexture = Engine::Components::Texture::Acquire(
            Engine::Components::Mesh::ResolveFilePath(
                "Assets/Textures/Terrain/measurement_grid.png"));
        state.measurementGridReady = state.measurementGridTexture &&
            state.measurementGridTexture->Prepare(renderer.m_graphicsProvider);
    }
    if (!state.measurementGridReady)
        return;
    draw.textures[0] = state.measurementGridTexture->GetGraphicsTexture();
    objectData.materialParams.w = 32768.f;
    objectData.textureUvSets1.x = terrainManager->cellsX * terrainManager->cellWidth;
    objectData.textureUvSets1.y = terrainManager->cellsY * terrainManager->cellDepth;
}
}
