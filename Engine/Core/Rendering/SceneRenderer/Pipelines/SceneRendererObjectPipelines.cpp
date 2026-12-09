#include "Core/Rendering/SceneRenderer.h"
#include "Core/Rendering/SceneRenderer/Pipelines/SceneRendererObjectPipelines.h"
#include "Core/Graphics/DepthConvention.h"
#include <cstdlib>

#include "Core/Graphics/IPipelineState.h"
#include "Core/Rendering/SceneRenderer/Pipelines/SceneRendererDebugPipelines.h"
#include "Core/Rendering/RenderUtilities.h"

#include <stdexcept>
#include <string>

namespace Engine::Rendering
{
using Scene = Engine::Scene::Scene;
namespace
{
}

void SceneRendererObjectPipelines::BuildObjectPipeline(SceneRenderer& renderer)
{
    Scene& scene = renderer.GetScene();
    if (!renderer.m_graphicsProvider)
        throw std::runtime_error("SceneRenderer::BuildObjectPipeline: graphicsProvider not initialized");

    auto* shaderCompiler = renderer.m_graphicsProvider->GetShaderCompiler();
    auto* pipelineFactory = renderer.m_graphicsProvider->GetPipelineStateFactory();

    if (!shaderCompiler || !pipelineFactory)
        throw std::runtime_error("Failed to get shader compiler or pipeline factory");

    const std::string shaderPath = EngineShaderPath("Object.hlsl");
    auto vsShader = shaderCompiler->CompileFromFile(
        shaderPath.c_str(),
        "VSMain",
        Engine::Graphics::IShaderCompiler::CompileProfile::VS_5_0);
    if (!vsShader)
        throw std::runtime_error("Failed to compile object vertex shader: " + shaderCompiler->GetLastError());
    auto terrainVsShader = shaderCompiler->CompileFromFile(
        shaderPath.c_str(), "VSTerrainMain",
        Engine::Graphics::IShaderCompiler::CompileProfile::VS_5_0);
    if (!terrainVsShader)
        throw std::runtime_error("Failed to compile terrain vertex shader: " +
            shaderCompiler->GetLastError());
    // Lean static meshes (Model::SurfaceVertex; Mesh::UsesSurfaceVertexFormat).
    auto surfaceVsShader = shaderCompiler->CompileFromFile(
        shaderPath.c_str(), "VSSurfaceMain",
        Engine::Graphics::IShaderCompiler::CompileProfile::VS_5_0);
    if (!surfaceVsShader)
        throw std::runtime_error("Failed to compile surface vertex shader: " +
            shaderCompiler->GetLastError());

    auto psShader = shaderCompiler->CompileFromFile(
        shaderPath.c_str(),
        "PSMain",
        Engine::Graphics::IShaderCompiler::CompileProfile::PS_5_0);
    if (!psShader)
        throw std::runtime_error("Failed to compile object pixel shader: " + shaderCompiler->GetLastError());
    auto shadowPsShader = shaderCompiler->CompileFromFile(
        shaderPath.c_str(), "PSShadowMain",
        Engine::Graphics::IShaderCompiler::CompileProfile::PS_5_0);
    if (!shadowPsShader)
        throw std::runtime_error("Failed to compile shadow pixel shader: " +
            shaderCompiler->GetLastError());
    // Optional: without it prepass visibility culling stays off.
    auto foliageIdPsShader = shaderCompiler->CompileFromFile(shaderPath.c_str(),
        "PSFoliageIdMain", Engine::Graphics::IShaderCompiler::CompileProfile::PS_5_0);
    auto equalPsShader = shaderCompiler->CompileFromFile(shaderPath.c_str(),
        "PSDepthEqualMain", Engine::Graphics::IShaderCompiler::CompileProfile::PS_5_0);
    if (!equalPsShader)
        throw std::runtime_error("Failed to compile depth-equal pixel shader: " +
            shaderCompiler->GetLastError());
    auto parallaxDepthPsShader = shaderCompiler->CompileFromFile(shaderPath.c_str(),
        "PSParallaxDepthMain", Engine::Graphics::IShaderCompiler::CompileProfile::PS_5_0);
    if (!parallaxDepthPsShader)
        throw std::runtime_error("Failed to compile parallax depth pixel shader: " +
            shaderCompiler->GetLastError());

    Engine::Graphics::IPipelineStateBuilder::VertexElement layout[] =
    {
        { "POSITION", 0, 6, 0,  0, false },
        { "NORMAL",   0, 6, 0, 12, false },
        { "TEXCOORD", 0, 16, 0, 24, false },
        { "TANGENT",  0, 2, 0, 32, false },
        { "TEXCOORD", 1, 16, 0, 48, false },
        { "COLOR",    0, 2, 0, 56, false },
        { "JOINTS",   0, 2, 0, 72, false },
        { "WEIGHTS",  0, 2, 0, 88, false },
        { "JOINTS",   1, 2, 0, 104, false },
        { "WEIGHTS",  1, 2, 0, 120, false },
        { "TEXCOORD", 3, 2, 0, 136, false },
        { "TEXCOORD", 4, 2, 0, 152, false },
        { "TEXCOORD", 5, 2, 0, 168, false },
        { "TEXCOORD", 6, 2, 0, 184, false },
        { "TEXCOORD", 7, 2, 0, 200, false },
        { "TEXCOORD", 8, 2, 0, 216, false },
        { "TEXCOORD", 9, 2, 0, 232, false },
        { "TEXCOORD", 10, 2, 0, 248, false },
    };
    // The first six elements of `layout`: Model::SurfaceVertex, 72 bytes.
    Engine::Graphics::IPipelineStateBuilder::VertexElement surfaceLayout[] =
    {
        { "POSITION", 0, 6, 0,  0, false },
        { "NORMAL",   0, 6, 0, 12, false },
        { "TEXCOORD", 0, 16, 0, 24, false },
        { "TANGENT",  0, 2, 0, 32, false },
        { "TEXCOORD", 1, 16, 0, 48, false },
        { "COLOR",    0, 2, 0, 56, false },
    };
    Engine::Graphics::IPipelineStateBuilder::VertexElement terrainLayout[] =
    {
        { "POSITION", 0, 6, 0,  0, false },
        { "NORMAL",   0, 6, 0, 12, false },
        { "TEXCOORD", 0, 16, 0, 24, false },
        { "COLOR",    0, 2, 0, 32, false },
    };
    renderer.m_terrainPipelineByBase.clear();
    renderer.m_surfacePipelineByBase.clear();
    renderer.m_fullPipelineBySurface.clear();
    renderer.m_materialShaderBuilders.clear();
    renderer.m_materialShaderPipelines.clear();
    renderer.m_materialShaderBytecode.clear();
    ++renderer.m_materialShaderBytecodeEpoch;
    if (!renderer.DefersGraphicsRetirement())
    {
        std::lock_guard<std::mutex> lock(renderer.m_retiredRenderResourcesMutex);
        renderer.m_retiredMaterialShaderPipelines.clear();
    }

    enum class PortalStencilMode
    {
        None,
        Write,
        Increment,
        ResetDepth,
        Read
    };

    // format: Model::GpuVertexFormat (0 full, 1 terrain, 2 surface).
    auto buildConfiguredMaterialPipeline = [pipelineFactory, layout, terrainLayout, surfaceLayout](
                                         const Engine::Graphics::IShader* vertex,
                                         const Engine::Graphics::IShader* pixel,
                                         bool doubleSided,
                                         bool blend,
                                         bool wireframe,
                                         PortalStencilMode stencilMode,
                                         bool colorWriteEnabled,
                                         const char* description,
                                         int format,
                                         bool overlay,
                                         const std::string& blendMode,
                                         bool depthClamp = false)
    {
        const bool depthEqual = blendMode == "DepthEqual" || blendMode == "DiagnosticDepthEqual";
        // Glass (Material::glassFresnel): blended, and it writes depth, so of a building's panes,
        // drawn in one draw in no order, the nearest wins. Without it a far pane drawn after a near
        // one blended over it (0.98 opaque: replaced it), cut up by the floors' depth into wedges.
        const bool glassDepth = blendMode == "GlassDepthWrite";
        if (glassDepth) blend = true;
        else if (blendMode == "Opaque" || depthEqual) blend = false;
        else if (blendMode == "Alpha" || blendMode == "Additive" || overlay) blend = true;
        auto materialBuilder = pipelineFactory->CreateBuilder();
        if (!materialBuilder)
            throw std::runtime_error(
                std::string("Failed to create ") + description +
                " pipeline state builder");
        auto& state = materialBuilder->SetVertexShader(vertex)
            .SetPixelShader(pixel)
            .SetFillMode(wireframe)
            .SetCullMode(!doubleSided)
            .SetFrontCounterClockwise(false)
            .SetDepthClipEnable(!depthClamp)
            .SetBlendEnable(blend)
            .SetColorWriteMask(colorWriteEnabled ? 0x0F : 0x00);
        if (blend)
        {
            state.SetSrcBlend(4)
                .SetDestBlend(blendMode == "Additive" ? 1 : 5)
                .SetBlendOp(0)
                .SetSrcBlendAlpha(1)
                .SetDestBlendAlpha(0)
                .SetBlendOpAlpha(0);
        }

        switch (stencilMode)
        {
        case PortalStencilMode::Write:
            state.SetStencilEnable(true)
                .SetStencilReadMask(0xFF)
                .SetStencilWriteMask(0xFF)
                .SetStencilFunc(7)
                .SetStencilFailOp(0)
                .SetStencilDepthFailOp(0)
                .SetStencilPassOp(2)
                .SetStencilRef(1);
            break;
        case PortalStencilMode::Increment:
            state.SetStencilEnable(true)
                .SetStencilReadMask(0xFF)
                .SetStencilWriteMask(0xFF)
                .SetStencilFunc(2)
                .SetStencilFailOp(0)
                .SetStencilDepthFailOp(0)
                .SetStencilPassOp(3)
                .SetStencilRef(1);
            break;
        case PortalStencilMode::Read:
        case PortalStencilMode::ResetDepth:
            state.SetStencilEnable(true)
                .SetStencilReadMask(0xFF)
                .SetStencilWriteMask(0x00)
                .SetStencilFunc(2)
                .SetStencilFailOp(0)
                .SetStencilDepthFailOp(0)
                .SetStencilPassOp(0)
                .SetStencilRef(1);
            break;
        case PortalStencilMode::None:
        default:
            state.SetStencilEnable(false);
            break;
        }

        auto pipeline = state.SetDepthEnable(true)
            .SetDepthWriteEnable(
                glassDepth ? true :
                depthEqual ? false :
                stencilMode == PortalStencilMode::ResetDepth ? true :
                stencilMode == PortalStencilMode::Write ||
                stencilMode == PortalStencilMode::Increment
                    ? false : (!overlay && !blend))
            .SetDepthFunc(
                // ENGINE_FOLIAGE_EQUAL_ALWAYS=1 (diagnostic): the foliage
                // colour pass ignores the prepass depth, to tell a depth
                // mismatch between the passes from a colour-pass discard.
                depthEqual ? (blendMode == "DepthEqual" && std::getenv("ENGINE_FOLIAGE_EQUAL_ALWAYS") &&
                    std::getenv("ENGINE_FOLIAGE_EQUAL_ALWAYS")[0] == '1'
                    ? Engine::Graphics::Depth::CompareAlways : Engine::Graphics::Depth::CompareEqual) :
                stencilMode == PortalStencilMode::ResetDepth
                    ? Engine::Graphics::Depth::CompareAlways :
                stencilMode == PortalStencilMode::Write ||
                stencilMode == PortalStencilMode::Increment || blend || overlay
                    ? Engine::Graphics::Depth::CompareNearerOrEqual
                    : Engine::Graphics::Depth::CompareNearer)
            .SetInputLayout(format == 1 ? terrainLayout : format == 2 ? surfaceLayout : layout,
                format == 1 ? 4u : format == 2 ? 6u : 18u)
            .SetPrimitiveTopology(
                Engine::Graphics::IPipelineStateBuilder::PrimitiveTopology::TriangleList)
            .SetRenderTargetFormat(10, 20)
            .Build();
        if (!pipeline)
            throw std::runtime_error(
                std::string("Failed to build ") + description +
                " pipeline: " + materialBuilder->GetLastError());
        return pipeline;
    };

    auto buildMaterialPipelineVariant = [&](bool doubleSided, bool blend,
                                     bool wireframe,
                                     PortalStencilMode stencilMode,
                                     bool colorWriteEnabled,
                                     const char* description,
                                     int format,
                                     bool shadowPass = false,
                                     const char* blendModeName = "Auto")
    {
        auto pipeline = buildConfiguredMaterialPipeline(
            format == 1 ? terrainVsShader.get() : format == 2 ? surfaceVsShader.get() : vsShader.get(),
            shadowPass ? shadowPsShader.get() : psShader.get(),
            doubleSided, blend, wireframe, stencilMode, colorWriteEnabled,
            description, format, false, blendModeName,
            // Sun shadow casters past the light's near plane (towers above
            // the depth range) are flattened onto it, not cut off: their tops
            // kept their shadows only while the stepped cascade's depth
            // centre left them inside, so tower-top shadows came and went as
            // the camera crossed a step (orthographic: clamping keeps them right).
            shadowPass);
        if (colorWriteEnabled && !shadowPass)
            renderer.m_materialShaderBuilders.emplace(pipeline.get(),
                [buildConfiguredMaterialPipeline, doubleSided, blend, wireframe,
                 stencilMode, format](const Engine::Graphics::IShader* vertex,
                    const Engine::Graphics::IShader* pixel, bool overlay,
                    const std::string& blendMode)
                {
                    return buildConfiguredMaterialPipeline(vertex, pixel,
                        doubleSided, blend, wireframe, stencilMode, true,
                        "material shader asset", format, overlay, blendMode);
                });
        return pipeline;
    };

    auto buildMaterialPipeline = [&](bool doubleSided, bool blend,
                                     bool wireframe,
                                     PortalStencilMode stencilMode,
                                     bool colorWriteEnabled,
                                     const char* description,
                                     bool shadowPass = false,
                                     const char* blendModeName = "Auto")
    {
        auto base = buildMaterialPipelineVariant(doubleSided, blend,
            wireframe, stencilMode, colorWriteEnabled, description, 0,
            shadowPass, blendModeName);
        auto terrain = buildMaterialPipelineVariant(doubleSided, blend,
            wireframe, stencilMode, colorWriteEnabled, description, 1,
            shadowPass, blendModeName);
        renderer.m_terrainPipelineByBase.emplace(base.get(), std::move(terrain));
        renderer.AddSurfacePipeline(base.get(), buildMaterialPipelineVariant(doubleSided, blend,
            wireframe, stencilMode, colorWriteEnabled, description, 2, shadowPass, blendModeName));
        return base;
    };

    renderer.m_objectPipeline =
        buildMaterialPipeline(false, false, false, PortalStencilMode::None,
            true, "opaque material");
    renderer.m_objectDoubleSidedPipeline =
        buildMaterialPipeline(true, false, false, PortalStencilMode::None,
            true,
            "double-sided material");
    renderer.m_objectBlendPipeline =
        buildMaterialPipeline(false, true, false, PortalStencilMode::None,
            true, "blended material");
    // Terrain virtual texture fill: three colour targets (albedo sRGB, normal
    // and roughness, layer mean sRGB), the topmost surface by depth, no
    // culling (the terrain is seen from above). Null where unsupported.
    renderer.m_terrainVirtualTexturePipeline.reset();
    try
    {
        auto vtVertex = shaderCompiler->CompileFromFile(shaderPath.c_str(),
            "VSTerrainVirtualTexture", Engine::Graphics::IShaderCompiler::CompileProfile::VS_5_0);
        auto vtPixel = shaderCompiler->CompileFromFile(shaderPath.c_str(),
            "PSTerrainVirtualTexture", Engine::Graphics::IShaderCompiler::CompileProfile::PS_5_0);
        auto vtSurfaceVertex = shaderCompiler->CompileFromFile(shaderPath.c_str(),
            "VSTerrainVirtualTextureSurface", Engine::Graphics::IShaderCompiler::CompileProfile::VS_5_0);
        const auto buildVirtualTexture = [&](const Engine::Graphics::IShader* vertex,
            const Engine::Graphics::IPipelineStateBuilder::VertexElement* elements, uint32_t count)
            -> std::unique_ptr<Engine::Graphics::IPipelineState>
        {
            auto vtBuilder = pipelineFactory->CreateBuilder();
            if (!vtBuilder) return {};
            const int formats[3] = {29, 28, 29}; // R8G8B8A8_UNORM_SRGB, _UNORM, _UNORM_SRGB
            return vtBuilder->SetVertexShader(vertex)
                    .SetPixelShader(vtPixel.get())
                    .SetFillMode(false)
                    .SetCullMode(false)
                    .SetFrontCounterClockwise(false)
                    .SetDepthClipEnable(true)
                    .SetBlendEnable(false)
                    .SetColorWriteMask(0x0F)
                    .SetStencilEnable(false)
                    .SetDepthEnable(true)
                    .SetDepthWriteEnable(true)
                    .SetDepthFunc(Engine::Graphics::Depth::CompareNearer)
                    .SetInputLayout(elements, count)
                    .SetPrimitiveTopology(Engine::Graphics::IPipelineStateBuilder::PrimitiveTopology::TriangleList)
                    .SetRenderTargetFormats(formats, 3u, 20)
                    .Build();
        };
        if (vtVertex && vtPixel)
        {
            renderer.m_terrainVirtualTexturePipeline = buildVirtualTexture(vtVertex.get(), layout, 18u);
            if (renderer.m_terrainVirtualTexturePipeline && vtSurfaceVertex)
                renderer.AddSurfacePipeline(renderer.m_terrainVirtualTexturePipeline.get(),
                    buildVirtualTexture(vtSurfaceVertex.get(), surfaceLayout, 6u));
        }
    }
    catch (const std::exception&) { renderer.m_terrainVirtualTexturePipeline.reset(); }
    for (size_t sided = 0; sided < 2; ++sided)
    {
        // Each with its lean static twin (SceneRenderer::VertexFormatPipeline).
        for (int format : {0, 2})
        {
            const auto* vertex = format == 2 ? surfaceVsShader.get() : vsShader.get();
            auto parallax = buildConfiguredMaterialPipeline(
                vertex, parallaxDepthPsShader.get(), sided != 0, false, false,
                PortalStencilMode::None, true, "parallax depth-offset material", format,
                false, "Opaque");
            auto depth = buildConfiguredMaterialPipeline(
                vertex, shadowPsShader.get(), sided != 0, false, false,
                PortalStencilMode::None, false, "foliage coverage depth", format, false, "Auto");
            auto equal = buildConfiguredMaterialPipeline(
                vertex, equalPsShader.get(), sided != 0, false, false,
                PortalStencilMode::None, true, "foliage visible-surface lighting", format, false,
                "DepthEqual");
            if (format == 0)
            {
                renderer.m_objectParallaxDepthPipelines[sided] = std::move(parallax);
                renderer.m_foliageDepthPipelines[sided] = std::move(depth);
                renderer.m_foliageEqualPipelines[sided] = std::move(equal);
                continue;
            }
            renderer.AddSurfacePipeline(renderer.m_objectParallaxDepthPipelines[sided].get(), std::move(parallax));
            renderer.AddSurfacePipeline(renderer.m_foliageDepthPipelines[sided].get(), std::move(depth));
            renderer.AddSurfacePipeline(renderer.m_foliageEqualPipelines[sided].get(), std::move(equal));
        }
        // The prepass with its placement ID target (R32_UINT): the foliage
        // depth pipeline's state, one uint colour target.
        renderer.m_foliageIdPipelines[sided].reset();
        const auto buildFoliageId = [&](const Engine::Graphics::IShader* vertex,
            const Engine::Graphics::IPipelineStateBuilder::VertexElement* elements, uint32_t count)
            -> std::unique_ptr<Engine::Graphics::IPipelineState>
        {
            auto idBuilder = pipelineFactory->CreateBuilder();
            if (!idBuilder) return {};
            return idBuilder->SetVertexShader(vertex)
                    .SetPixelShader(foliageIdPsShader.get())
                    .SetFillMode(false)
                    .SetCullMode(sided == 0)
                    .SetFrontCounterClockwise(false)
                    .SetDepthClipEnable(true)
                    .SetBlendEnable(false)
                    .SetColorWriteMask(0x0F)
                    .SetStencilEnable(false)
                    .SetDepthEnable(true)
                    .SetDepthWriteEnable(true)
                    .SetDepthFunc(Engine::Graphics::Depth::CompareNearer)
                    .SetInputLayout(elements, count)
                    .SetPrimitiveTopology(Engine::Graphics::IPipelineStateBuilder::PrimitiveTopology::TriangleList)
                    .SetRenderTargetFormat(42, 20)   // R32_UINT, D32_FLOAT_S8X24_UINT
                    .Build();
        };
        if (foliageIdPsShader)
        {
            renderer.m_foliageIdPipelines[sided] = buildFoliageId(vsShader.get(), layout, 18u);
            if (renderer.m_foliageIdPipelines[sided])
                renderer.AddSurfacePipeline(renderer.m_foliageIdPipelines[sided].get(),
                    buildFoliageId(surfaceVsShader.get(), surfaceLayout, 6u));
        }
    }
    renderer.m_objectBlendDoubleSidedPipeline =
        buildMaterialPipeline(true, true, false, PortalStencilMode::None,
            true,
            "blended double-sided material");
    renderer.m_objectGlassPipeline =
        buildMaterialPipeline(false, true, false, PortalStencilMode::None,
            true, "glass material", false, "GlassDepthWrite");
    renderer.m_objectGlassDoubleSidedPipeline =
        buildMaterialPipeline(true, true, false, PortalStencilMode::None,
            true, "glass double-sided material", false, "GlassDepthWrite");

    renderer.m_directionalShadowPipeline =
        buildMaterialPipeline(false, false, false, PortalStencilMode::None,
            false, "directional shadow caster", true);
    renderer.m_directionalShadowDoubleSidedPipeline =
        buildMaterialPipeline(true, false, false, PortalStencilMode::None,
            false, "double-sided directional shadow caster", true);

    renderer.m_objectWirePipeline =
        buildMaterialPipeline(false, false, true, PortalStencilMode::None,
            true,
            "wireframe opaque material");
    renderer.m_objectWireDoubleSidedPipeline =
        buildMaterialPipeline(true, false, true, PortalStencilMode::None,
            true,
            "wireframe double-sided material");
    renderer.m_objectBlendWirePipeline =
        buildMaterialPipeline(false, true, true, PortalStencilMode::None,
            true,
            "wireframe blended material");
    renderer.m_objectBlendWireDoubleSidedPipeline =
        buildMaterialPipeline(true, true, true, PortalStencilMode::None,
            true,
            "wireframe blended double-sided material");

    renderer.m_objectPreviewPipeline =
        buildMaterialPipeline(false, true, false, PortalStencilMode::None,
            true, "object preview");
    renderer.m_objectPreviewDoubleSidedPipeline =
        buildMaterialPipeline(true, true, false, PortalStencilMode::None,
            true,
            "double-sided object preview");
    renderer.m_objectPreviewWirePipeline =
        buildMaterialPipeline(false, true, true, PortalStencilMode::None,
            true,
            "wireframe object preview");
    renderer.m_objectPreviewWireDoubleSidedPipeline =
        buildMaterialPipeline(true, true, true, PortalStencilMode::None,
            true,
            "wireframe double-sided object preview");

    renderer.m_objectPortalStencilWritePipeline =
        buildMaterialPipeline(true, false, false, PortalStencilMode::Write,
            false, "portal stencil write");
    renderer.m_objectPortalStencilIncrementPipeline =
        buildMaterialPipeline(true, false, false, PortalStencilMode::Increment,
            false, "recursive portal stencil increment");
    renderer.m_objectPortalDepthResetPipeline =
        buildMaterialPipeline(true, false, false, PortalStencilMode::ResetDepth,
            false, "portal aperture depth reset");
    renderer.m_objectPortalStencilReadPipeline =
        buildMaterialPipeline(false, false, false, PortalStencilMode::Read,
            true, "portal stencil read opaque");
    renderer.m_objectPortalStencilReadDoubleSidedPipeline =
        buildMaterialPipeline(true, false, false, PortalStencilMode::Read,
            true, "portal stencil read double-sided");
    renderer.m_objectPortalStencilReadBlendPipeline =
        buildMaterialPipeline(false, true, false, PortalStencilMode::Read,
            true, "portal stencil read blend");
    renderer.m_objectPortalStencilReadBlendDoubleSidedPipeline =
        buildMaterialPipeline(true, true, false, PortalStencilMode::Read,
            true, "portal stencil read blend double-sided");
    renderer.m_objectPortalStencilReadWirePipeline =
        buildMaterialPipeline(false, false, true, PortalStencilMode::Read,
            true, "portal stencil read wire");
    renderer.m_objectPortalStencilReadWireDoubleSidedPipeline =
        buildMaterialPipeline(true, false, true, PortalStencilMode::Read,
            true, "portal stencil read wire double-sided");
    renderer.m_objectPortalStencilReadBlendWirePipeline =
        buildMaterialPipeline(false, true, true, PortalStencilMode::Read,
            true, "portal stencil read wire blend");
    renderer.m_objectPortalStencilReadBlendWireDoubleSidedPipeline =
        buildMaterialPipeline(true, true, true, PortalStencilMode::Read,
            true, "portal stencil read wire blend double-sided");
    renderer.m_objectPortalStencilReadPreviewPipeline =
        buildMaterialPipeline(false, true, false, PortalStencilMode::Read,
            true, "portal stencil read preview");
    renderer.m_objectPortalStencilReadPreviewDoubleSidedPipeline =
        buildMaterialPipeline(true, true, false, PortalStencilMode::Read,
            true, "portal stencil read preview double-sided");
    renderer.m_objectPortalStencilReadPreviewWirePipeline =
        buildMaterialPipeline(false, true, true, PortalStencilMode::Read,
            true, "portal stencil read preview wire");
    renderer.m_objectPortalStencilReadPreviewWireDoubleSidedPipeline =
        buildMaterialPipeline(true, true, true, PortalStencilMode::Read,
            true, "portal stencil read preview wire double-sided");

    Engine::Rendering::SceneRendererDebugPipelines::BuildObjectDebugPipelines(renderer,
        vsShader.get(),
        psShader.get(),
        layout,
        std::size(layout),
        terrainLayout,
        std::size(terrainLayout),
        surfaceVsShader.get(),
        surfaceLayout,
        std::size(surfaceLayout));
}

}
