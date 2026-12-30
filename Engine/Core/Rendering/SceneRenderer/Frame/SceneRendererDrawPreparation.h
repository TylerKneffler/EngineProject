#pragma once

#include "Core/Rendering/SceneRenderer.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Rendering/ObjectGpuData.h"

#include <array>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

namespace Engine::Rendering
{
struct PreparedDraw
{
    Engine::Core::Object* object = nullptr;
    Engine::Components::Mesh* mesh = nullptr;
    Engine::Components::Mesh* shadowMesh = nullptr;
    // shadowMesh is mesh's runtime LOD level shadowMeshLod (-1: the mesh itself);
    // recording takes its geometry from meshState->Lod(shadowMeshLod).
    int shadowMeshLod = -1;
    // The object's own Mesh component (its frame item's mesh): LOD and cull
    // policy come from it while `mesh` may be a runtime LOD mesh. Recording
    // looked it up per draw and pass (object->GetComponent<Mesh>(), ~6,900
    // lookups a frame on the Midtown loop; read audit 2026-12-06).
    Engine::Components::Mesh* objectMesh = nullptr;
    // The frame item's MeshDrawConfig (mesh and objectMesh's scalar render
    // configuration): copied with objectMesh, read by recording in place of
    // the live mesh (todo.md A4).
    MeshDrawConfig meshConfig;
    // The frame item's MeshRenderState (mesh's geometry and instancing as
    // prepared): the back half and the shadow pass read it, not `mesh`.
    const Engine::Components::MeshRenderState* meshState = nullptr;
    // The draw's Material: identity only (cache and batch keys), never read
    // while recording; its fields are materialRecord's (todo.md A5).
    Engine::Components::Material* material = nullptr;
    const MaterialRenderRecord* materialRecord = nullptr;
    Engine::Graphics::IGraphicsBuffer* vertexBuffer = nullptr;
    Engine::Graphics::IGraphicsBuffer* indexBuffer = nullptr;
    Engine::Graphics::IGraphicsBuffer* shadowVertexBuffer = nullptr;
    Engine::Graphics::IGraphicsBuffer* shadowIndexBuffer = nullptr;
    Engine::Graphics::IGraphicsBuffer* morphDeltaBuffer = nullptr;
    Engine::Graphics::IGraphicsBuffer* morphWeightBuffer = nullptr;
    Engine::Graphics::IPipelineState* pipeline = nullptr;
    bool surfaceShaderResolved = false;
    bool treeGeometry = false;
    std::array<const Engine::Graphics::IGraphicsTexture*, 30> textures{};
    uint32_t textureSlotCount = 12;
    uint64_t constantBufferOffset = 0;
    DrawCBData drawData{};
    ObjectGPUData objectData{};
    uint32_t vertexStride = 0;
    uint32_t vertexCount = 0;
    uint32_t indexCount = 0;
    uint32_t shadowVertexStride = 0;
    uint32_t shadowVertexCount = 0;
    uint32_t shadowIndexCount = 0;
    int gpuLod = -1;
    int gpuMaximumLod = 0;
    glm::vec2 gpuLodDistances{ 0.f };
    // Quality x project-layer detail scale already applied to
    // gpuLodDistances; detail distances derived later (final LOD cull) use it.
    float lodScale = 1.f;
    uint32_t automaticGroup = UINT32_MAX;
    uint32_t frameItemIndex = 0;

    bool preview = false;
    bool terrain = false;
    // vertexBuffer / shadowVertexBuffer hold Model::SurfaceVertex (the lean
    // static format): drawn with the surface pipeline variants
    // (SceneRendererGeometrySubmission::GeometryPipeline).
    bool surfaceFormat = false;
    bool shadowSurfaceFormat = false;
    bool terrainCell = false;
    bool blended = false;
    // A Sprite's quad: drawn with its neighbours in one instanced draw when they share the
    // pipeline and textures and have consecutive object slots (Sprite.hlsl adds SV_InstanceID).
    bool sprite = false;
    // What a clipped sprite is shown inside of; its frame item holds it.
    bool overPicture = false;       // a sprite that reads the picture below it (Sprite::FirstOverPicture)
    const void* pictureOwner = nullptr;     // chunks of one tilemap do not overlap: one copy of the picture does for all
    const Engine::Components::SpriteClip* spriteClip = nullptr;
    // Its place in a 2D view's back-to-front order (sorting layer, then farther z first): particles sorted by
    // layer draw between the sprites around them.
    int sortingLayer = 0;
    float sortDepth = 0.f;
    bool pmxOutline = false;
    bool castsShadow = false;
    bool doubleSided = false;
    bool shadowDoubleSided = false;
    bool occlusionCandidate = false;
    uint64_t occlusionId = 0;
};

// Diagnostics (ENGINE_RENDER_PHASE_LOG): material records built this view.
extern size_t g_materialRecordMisses;

struct ResolvedMaterialRecord
{
    ObjectGPUData data{};
    std::array<const Engine::Graphics::IGraphicsTexture*, 30> textures{};
    bool doubleSided = false;
    Engine::Components::MaterialAlphaMode alphaMode{};
};

struct TerrainMaterialState
{
    std::shared_ptr<Engine::Components::Texture> measurementGridTexture;
    bool measurementGridReady = false;
};

struct ObjectLightingPolicy
{
    const Engine::Model::DistanceLightingBand* band = nullptr;
    bool beyondMaximumDistance = false;
    bool allowNormalMapping = true;
    bool allowParallaxMapping = true;
    bool allowSubsurfaceScattering = true;
    bool allowEnvironmentDiffuse = true;
    bool allowReflections = true;
    bool allowRealtimeShadows = true;
    float minimumProjectedPixels = 0.f;
};

class SceneRendererDrawPreparation
{
public:
    static ObjectLightingPolicy ResolveLightingPolicy(
        const Engine::Model::DistanceLightingSettings& settings,
        float lightingDistanceSquared,
        bool bakedStaticReceiver);
    static bool IsBelowProjectedSizeThreshold(
        const SceneRenderer::ViewRenderItem& item,
        const Engine::Components::Mesh* mesh,
        bool hasSprite,
        bool belongsToPreview,
        bool shadowOnly,
        const Engine::Components::Camera* camera,
        uint32_t viewportHeight,
        float minimumProjectedPixels);
    static Engine::Components::Mesh* ScreenLodPolicy(
        SceneRenderer& renderer,
        const PreparedDraw& draw,
        bool includeEditorVisuals);
    static void BindObjectGeometry(
        PreparedDraw& draw,
        const SceneRenderer::FrameRenderItem& item,
        bool useSoftSurface);
    // From the draw's MaterialRenderRecord (any thread holding the camera
    // recording lock); materialKey keys the render material cache.
    static ResolvedMaterialRecord ResolveMaterialRecord(
        SceneRenderer& renderer,
        const Engine::Components::Material* materialKey,
        const MaterialRenderRecord& material,
        const ObjectGPUData& environmentSeed,
        const std::array<const Engine::Graphics::IGraphicsTexture*, 30>& textures,
        const glm::vec3& cameraPosition,
        bool allowNormalMapping,
        bool allowParallaxMapping,
        bool allowSubsurfaceScattering,
        bool allowEnvironmentDiffuse,
        bool allowReflections);
    static void ApplyMaterialRecord(
        const ResolvedMaterialRecord& material,
        const glm::vec3& cameraPosition,
        const glm::vec3& irradiance,
        ObjectGPUData& objectData);
    // ResolveMaterialRecord + ApplyMaterialRecord for one draw. A record
    // already built this frame is applied straight from the cache: no 2 KB
    // record is zeroed, copied and returned per draw (0.35 ms of the camera
    // view's per-draw loop with ~550 draws). The environment seed is
    // objectData, as the separate calls had it.
    static void ResolveAndApplyMaterialRecord(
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
        Engine::Components::MaterialAlphaMode& alphaMode);
    // The GPU textures a material's texture fields resolved to when its
    // record was built this frame (retained draw records compare them;
    // streaming swaps them).
    static void MaterialTextureIdentity(const MaterialRenderRecord& material,
        std::array<const void*, 9>& textures);
    static void PrepareTerrainMaterial(
        SceneRenderer& renderer,
        const SceneRenderer::FrameRenderItem& item,
        PreparedDraw& draw,
        ObjectGPUData& objectData,
        bool includeEditorVisuals,
        bool forceUnlitMode,
        TerrainMaterialState& state);

};
}
