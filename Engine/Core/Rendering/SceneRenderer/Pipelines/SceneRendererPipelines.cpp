#include "Core/Rendering/SceneRenderer.h"
#include "Core/Rendering/SceneRenderer/Pipelines/SceneRendererPipelines.h"
#include "Core/Graphics/DepthConvention.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Rendering/Lighting/EnvironmentMap.h"
#include "Core/Graphics/IGraphicsProvider.h"
#ifndef ENGINE_ASSETS_PATH
#define ENGINE_ASSETS_PATH "Engine/Core/Assets/"
#endif
#include <filesystem>
#include <stdexcept>

namespace Engine::Rendering
{
using Scene = Engine::Scene::Scene;
void SceneRendererPipelines::BuildSkyboxPipeline(SceneRenderer& renderer)
{
    auto* shaderCompiler = renderer.m_graphicsProvider->GetShaderCompiler();
    auto* pipelineFactory = renderer.m_graphicsProvider->GetPipelineStateFactory();
    if (!shaderCompiler || !pipelineFactory)
        throw std::runtime_error("Failed to get skybox shader or pipeline factory");

    const std::string shaderPath = EngineShaderPath("Skybox.hlsl");
    auto vertexShader = shaderCompiler->CompileFromFile(
        shaderPath.c_str(), "VSMain", Engine::Graphics::IShaderCompiler::CompileProfile::VS_5_0);
    if (!vertexShader)
        throw std::runtime_error("Failed to compile skybox vertex shader: " + shaderCompiler->GetLastError());
    auto pixelShader = shaderCompiler->CompileFromFile(
        shaderPath.c_str(), "PSMain", Engine::Graphics::IShaderCompiler::CompileProfile::PS_5_0);
    if (!pixelShader)
        throw std::runtime_error("Failed to compile skybox pixel shader: " + shaderCompiler->GetLastError());

    // blended: premultiplied alpha, for the fog-only draw over the clouds.
    const auto buildSkyboxPipeline = [&](const char* description, bool blended)
    {
        auto builder = pipelineFactory->CreateBuilder();
        if (!builder)
            throw std::runtime_error(std::string("Failed to create ") + description + " pipeline builder");
        auto& state = builder->SetVertexShader(vertexShader.get())
            .SetPixelShader(pixelShader.get())
            .SetFillMode(false)
            .SetCullMode(false)
            .SetFrontCounterClockwise(false)
            .SetDepthClipEnable(false)
            .SetBlendEnable(blended)
            .SetSrcBlend(1)        // ONE: premultiplied
            .SetDestBlend(5)       // INV_SRC_ALPHA
            .SetBlendOp(0)
            .SetSrcBlendAlpha(1)
            .SetDestBlendAlpha(5)
            .SetBlendOpAlpha(0)
            .SetDepthEnable(false)
            .SetDepthWriteEnable(false)
            .SetDepthFunc(Engine::Graphics::Depth::CompareAlways)
            .SetInputLayout(nullptr, 0)
            .SetPrimitiveTopology(
                Engine::Graphics::IPipelineStateBuilder::PrimitiveTopology::TriangleList)
            .SetRenderTargetFormat(10, 20);
        auto pipeline = state.Build();
        if (!pipeline)
            throw std::runtime_error(std::string("Failed to build ") + description + " pipeline: " + builder->GetLastError());
        return pipeline;
    };
    renderer.m_skyboxPipeline = buildSkyboxPipeline("skybox", false);
    renderer.m_skyFogPipeline = buildSkyboxPipeline("sky fog", true);

    // Volumetric clouds: a fullscreen pass blended (premultiplied alpha)
    // over the sky before the scene's surfaces, so they hide it.
    {
        const std::string cloudPath = EngineShaderPath("Clouds.hlsl");
        auto cloudVertex = shaderCompiler->CompileFromFile(cloudPath.c_str(), "VSMain",
            Engine::Graphics::IShaderCompiler::CompileProfile::VS_5_0);
        auto cloudPixel = shaderCompiler->CompileFromFile(cloudPath.c_str(), "PSMain",
            Engine::Graphics::IShaderCompiler::CompileProfile::PS_5_0);
        if (!cloudVertex || !cloudPixel)
            throw std::runtime_error("Failed to compile cloud shaders: " + shaderCompiler->GetLastError());
        auto builder = pipelineFactory->CreateBuilder();
        if (!builder)
            throw std::runtime_error("Failed to create cloud pipeline builder");
        renderer.m_cloudPipeline = builder->SetVertexShader(cloudVertex.get())
            .SetPixelShader(cloudPixel.get())
            .SetFillMode(false)
            .SetCullMode(false)
            .SetFrontCounterClockwise(false)
            .SetDepthClipEnable(false)
            .SetBlendEnable(true)
            .SetSrcBlend(1)        // ONE: premultiplied
            .SetDestBlend(5)       // INV_SRC_ALPHA
            .SetBlendOp(0)
            .SetSrcBlendAlpha(1)
            .SetDestBlendAlpha(5)
            .SetBlendOpAlpha(0)
            .SetDepthEnable(false)
            .SetDepthWriteEnable(false)
            .SetDepthFunc(Engine::Graphics::Depth::CompareAlways)
            .SetInputLayout(nullptr, 0)
            .SetPrimitiveTopology(
                Engine::Graphics::IPipelineStateBuilder::PrimitiveTopology::TriangleList)
            .SetRenderTargetFormat(10, 20)
            .Build();
        if (!renderer.m_cloudPipeline)
            throw std::runtime_error("Failed to build cloud pipeline: " + builder->GetLastError());
        // The half-resolution march (CSMain). Optional: without compute the
        // clouds are simply not drawn.
        if (auto march = shaderCompiler->CompileFromFile(cloudPath.c_str(), "CSMain",
                Engine::Graphics::IShaderCompiler::CompileProfile::CS_5_0))
            renderer.m_cloudMarchPipeline = pipelineFactory->CreateComputePipeline(march.get());
    }

    // Screen-space ambient occlusion (compute). Optional: without it,
    // surfaces are simply unoccluded.
    {
        const std::string occlusionPath = EngineShaderPath("AmbientOcclusion.hlsl");
        if (auto occlusion = shaderCompiler->CompileFromFile(occlusionPath.c_str(), "CSMain",
                Engine::Graphics::IShaderCompiler::CompileProfile::CS_5_0))
            renderer.m_ambientOcclusionPipeline = pipelineFactory->CreateComputePipeline(occlusion.get());
        // Screen-space reflections' colour plane, written after the AO.
        const std::string reflectionPath = EngineShaderPath("ReflectionColor.hlsl");
        if (auto reflection = shaderCompiler->CompileFromFile(reflectionPath.c_str(), "CSMain",
                Engine::Graphics::IShaderCompiler::CompileProfile::CS_5_0))
            renderer.m_reflectionColorPipeline = pipelineFactory->CreateComputePipeline(reflection.get());
        // Screen-space indirect light, gathered from that colour plane.
        const std::string indirectPath = EngineShaderPath("ScreenSpaceGI.hlsl");
        if (auto indirect = shaderCompiler->CompileFromFile(indirectPath.c_str(), "CSMain",
                Engine::Graphics::IShaderCompiler::CompileProfile::CS_5_0))
            renderer.m_screenSpaceGIPipeline = pipelineFactory->CreateComputePipeline(indirect.get());
        const std::string pyramidPath = EngineShaderPath("DepthPyramid.hlsl");
        if (auto pyramid = shaderCompiler->CompileFromFile(pyramidPath.c_str(), "CSMain",
                Engine::Graphics::IShaderCompiler::CompileProfile::CS_5_0))
            renderer.m_depthPyramidPipeline = pipelineFactory->CreateComputePipeline(pyramid.get());
    }

    const std::string defaultPath =
        (std::filesystem::path(ENGINE_ASSETS_PATH) / "Textures" / "Skyboxes" /
            "editor-default-sky.png").string();
    renderer.m_defaultSkyboxTexture = Engine::Components::Texture::Acquire(defaultPath);
    if (!renderer.m_defaultSkyboxTexture->PrepareImmediate(renderer.m_graphicsProvider))
        renderer.m_defaultSkyboxTexture.reset();
}

void SceneRendererPipelines::BuildGridPipeline(SceneRenderer& renderer)
{
    if (!renderer.m_graphicsProvider)
        throw std::runtime_error("SceneRenderer::BuildGridPipeline: graphicsProvider not initialized");

    auto* shaderCompiler = renderer.m_graphicsProvider->GetShaderCompiler();
    auto* pipelineFactory = renderer.m_graphicsProvider->GetPipelineStateFactory();
    if (!shaderCompiler || !pipelineFactory)
        throw std::runtime_error("Failed to get shader compiler or pipeline factory");

    std::string shaderPath = EngineShaderPath("Grid.hlsl");
    auto vsShader = shaderCompiler->CompileFromFile(
        shaderPath.c_str(), "VSMain", Engine::Graphics::IShaderCompiler::CompileProfile::VS_5_0);
    if (!vsShader)
        throw std::runtime_error("Failed to compile grid vertex shader: " + shaderCompiler->GetLastError());

    auto psShader = shaderCompiler->CompileFromFile(
        shaderPath.c_str(), "PSMain", Engine::Graphics::IShaderCompiler::CompileProfile::PS_5_0);
    if (!psShader)
        throw std::runtime_error("Failed to compile grid pixel shader: " + shaderCompiler->GetLastError());

    auto builder = pipelineFactory->CreateBuilder();
    if (!builder)
        throw std::runtime_error("Failed to create pipeline state builder");

    auto& bp = *builder;
    renderer.m_gridPipeline = bp.SetVertexShader(vsShader.get())
        .SetPixelShader(psShader.get())
        .SetFillMode(false)
        .SetCullMode(false)
        .SetFrontCounterClockwise(false)
        .SetDepthClipEnable(true)
        .SetBlendEnable(true)
        .SetSrcBlend(4)
        .SetDestBlend(5)
        .SetBlendOp(0)
        .SetSrcBlendAlpha(1)
        .SetDestBlendAlpha(5)
        .SetBlendOpAlpha(0)
        .SetDepthEnable(true)
        .SetDepthWriteEnable(false)
        .SetDepthFunc(Engine::Graphics::Depth::CompareNearerOrEqual)
        .SetInputLayout(nullptr, 0)
        .SetPrimitiveTopology(Engine::Graphics::IPipelineStateBuilder::PrimitiveTopology::TriangleList)
        .SetRenderTargetFormat(10, 20)
        .Build();

    if (!renderer.m_gridPipeline)
        throw std::runtime_error("Failed to build grid pipeline: " + builder->GetLastError());
}

void SceneRendererPipelines::BuildSpritePipelines(SceneRenderer& renderer,
    const std::vector<Engine::Graphics::IPipelineStateBuilder::VertexElement>& layout)
{
    using BlendMode = Engine::Components::Sprite::BlendMode;
    auto* compiler = renderer.m_graphicsProvider->GetShaderCompiler();
    auto* factory = renderer.m_graphicsProvider->GetPipelineStateFactory();
    if (!compiler || !factory)
        throw std::runtime_error("Sprite rendering requires shader and pipeline factories");
    const std::string path = EngineShaderPath("Sprite.hlsl");
    auto vertex = compiler->CompileFromFile(path, "VSMain",
        Engine::Graphics::IShaderCompiler::CompileProfile::VS_5_0);
    if (!vertex)
        throw std::runtime_error("Failed to compile sprite vertex shader: " + compiler->GetLastError());
    auto pixel = compiler->CompileFromFile(path, "PSMain",
        Engine::Graphics::IShaderCompiler::CompileProfile::PS_5_0);
    if (!pixel)
        throw std::runtime_error("Failed to compile sprite pixel shader: " + compiler->GetLastError());
    auto mask = compiler->CompileFromFile(path, "PSMask",
        Engine::Graphics::IShaderCompiler::CompileProfile::PS_5_0);
    if (!mask)
        throw std::runtime_error("Failed to compile sprite mask shader: " + compiler->GetLastError());
    // Stencil: what clips a sprite (Sprite::clipTo). The masks are counted into it, each only inside
    // the one before; a clipped sprite is drawn where the count is the reference.
    enum class Stencil { None, Inside, Mask, Erase };
    const auto build = [factory, layout](const Engine::Graphics::IShader* vertexShader,
        const Engine::Graphics::IShader* pixelShader, BlendMode blend, Stencil stencil)
    {
        auto builder = factory->CreateBuilder();
        if (!builder)
            throw std::runtime_error("Failed to create sprite pipeline state builder");
        const bool shape = stencil == Stencil::Mask || stencil == Stencil::Erase;
        // Factors: 1 one, 4 source alpha, 5 one minus source alpha, 8 destination colour.
        // Stencil operations: 0 keep, 1 zero, 3 count up.
        auto pipeline = builder->SetVertexShader(vertexShader)
            .SetPixelShader(pixelShader)
            .SetFillMode(false)
            .SetCullMode(false)
            .SetFrontCounterClockwise(false)
            .SetDepthClipEnable(true)
            .SetBlendEnable(!shape)
            .SetColorWriteMask(shape ? 0x00 : 0x0F)
            .SetSrcBlend(blend == BlendMode::Multiply ? 8 : blend == BlendMode::Premultiplied ? 1 : 4)
            .SetDestBlend(blend == BlendMode::Additive ? 1 : 5)
            .SetBlendOp(0)
            // The picture stays opaque: the editor draws it with its alpha, and soft edges came out black.
            .SetSrcBlendAlpha(1)
            .SetDestBlendAlpha(5)
            .SetBlendOpAlpha(0)
            .SetStencilEnable(stencil != Stencil::None)
            .SetStencilReadMask(0xFF)
            .SetStencilWriteMask(shape ? 0xFF : 0x00)
            .SetStencilFunc(stencil == Stencil::Erase ? Engine::Graphics::Depth::CompareAlways : Engine::Graphics::Depth::CompareEqual)
            .SetStencilFailOp(0)
            .SetStencilDepthFailOp(0)
            .SetStencilPassOp(stencil == Stencil::Mask ? 3 : stencil == Stencil::Erase ? 1 : 0)
            .SetDepthEnable(!shape)     // what hides a mask does not cut a hole into it
            .SetDepthWriteEnable(false)
            .SetDepthFunc(Engine::Graphics::Depth::CompareNearerOrEqual)
            .SetInputLayout(layout.data(), static_cast<uint32_t>(layout.size()))
            .SetPrimitiveTopology(Engine::Graphics::IPipelineStateBuilder::PrimitiveTopology::TriangleList)
            .SetRenderTargetFormat(10, 20)
            .Build();
        if (!pipeline)
            throw std::runtime_error("Failed to build sprite pipeline: " + builder->GetLastError());
        return pipeline;
    };
    for (const auto stencil : { Stencil::None, Stencil::Inside })
        for (size_t index = 0; index < renderer.m_spritePipelines.size(); ++index)
        {
            const auto blend = index < static_cast<size_t>(Engine::Components::Sprite::FirstOverPicture) ? static_cast<BlendMode>(index) : BlendMode::Alpha;
            auto& pipeline = (stencil == Stencil::Inside ? renderer.m_clippedSpritePipelines : renderer.m_spritePipelines)[index];
            pipeline = build(vertex.get(), pixel.get(), blend, stencil);
            // A material's own shader keeps the sprite's blend mode and clipping.
            renderer.m_materialShaderBuilders.emplace(pipeline.get(),
                [build, blend, stencil](const Engine::Graphics::IShader* vertexShader,
                    const Engine::Graphics::IShader* pixelShader, bool, const std::string&)
                { return build(vertexShader, pixelShader, blend, stencil); });
        }
    renderer.m_spriteMaskPipeline = build(vertex.get(), mask.get(), BlendMode::Alpha, Stencil::Mask);
    renderer.m_spriteMaskErasePipeline = build(vertex.get(), mask.get(), BlendMode::Alpha, Stencil::Erase);
}

void SceneRendererPipelines::BuildParticlePipeline(SceneRenderer& renderer)
{
    auto* compiler = renderer.m_graphicsProvider->GetShaderCompiler();
    auto* factory = renderer.m_graphicsProvider->GetPipelineStateFactory();
    if (!compiler || !factory)
        throw std::runtime_error("Particle rendering requires shader and pipeline factories");
    const std::string path = EngineShaderPath("Particle.hlsl");
    auto vertex = compiler->CompileFromFile(path, "VSMain",
        Engine::Graphics::IShaderCompiler::CompileProfile::VS_5_0);
    if (!vertex)
        throw std::runtime_error("Particle vertex shader: " + compiler->GetLastError());
    auto pixel = compiler->CompileFromFile(path, "PSMain",
        Engine::Graphics::IShaderCompiler::CompileProfile::PS_5_0);
    if (!pixel)
        throw std::runtime_error("Particle pixel shader: " + compiler->GetLastError());
    auto gpuVertex = compiler->CompileFromFile(path, "VSMainGpu",
        Engine::Graphics::IShaderCompiler::CompileProfile::VS_5_0);
    if (!gpuVertex)
        throw std::runtime_error("GPU particle vertex shader: " + compiler->GetLastError());
    auto fluidVertex = compiler->CompileFromFile(path, "VSMainFluid",
        Engine::Graphics::IShaderCompiler::CompileProfile::VS_5_0);
    if (!fluidVertex)
        throw std::runtime_error("Fluid surface vertex shader: " + compiler->GetLastError());
    auto fluidPixel = compiler->CompileFromFile(path, "PSMainFluid",
        Engine::Graphics::IShaderCompiler::CompileProfile::PS_5_0);
    if (!fluidPixel)
        throw std::runtime_error("Fluid surface pixel shader: " + compiler->GetLastError());

    const Engine::Graphics::IPipelineStateBuilder::VertexElement layout[] = {
        { "POSITION", 0, 2, 0, 0, true },
        { "COLOR", 0, 2, 0, 16, true },
        { "TEXCOORD", 0, 2, 0, 32, true }
    };

    const auto build = [&](bool alphaBlend, bool gpu)
    {
        auto builder = factory->CreateBuilder();
        auto& state = builder->SetVertexShader(gpu ? gpuVertex.get() : vertex.get())
            .SetPixelShader(pixel.get())
            .SetFillMode(false)
            .SetCullMode(false)
            .SetFrontCounterClockwise(false)
            .SetDepthClipEnable(true)
            .SetBlendEnable(true)
            .SetSrcBlend(4)
            .SetDestBlend(alphaBlend ? 5 : 1)
            .SetBlendOp(0)
            .SetSrcBlendAlpha(1)
            .SetDestBlendAlpha(alphaBlend ? 5 : 1)
            .SetBlendOpAlpha(0)
            .SetDepthEnable(true)
            .SetDepthWriteEnable(false)
            .SetDepthFunc(Engine::Graphics::Depth::CompareNearerOrEqual);
        auto pipeline = state
            .SetInputLayout(gpu ? nullptr : layout, gpu ? 0 : 3)
            .SetPrimitiveTopology(Engine::Graphics::IPipelineStateBuilder::PrimitiveTopology::TriangleList)
            .SetRenderTargetFormat(10, 20)
            .Build();
        if (!pipeline)
            throw std::runtime_error(std::string("Particle pipeline ") +
                (gpu ? "GPU " : "CPU ") +
                (alphaBlend ? "alpha: " : "additive: ") +
                builder->GetLastError());
        return pipeline;
    };
    renderer.m_particlePipeline = build(false, false);
    renderer.m_particleAlphaPipeline = build(true, false);
    renderer.m_particleGpuPipeline = build(false, true);
    renderer.m_particleGpuAlphaPipeline = build(true, true);

    const auto buildFluid = [&]()
    {
        auto builder = factory->CreateBuilder();
        auto& state = builder->SetVertexShader(fluidVertex.get())
            .SetPixelShader(fluidPixel.get())
            .SetFillMode(false).SetCullMode(false)
            .SetFrontCounterClockwise(false).SetDepthClipEnable(true)
            .SetBlendEnable(true).SetSrcBlend(4).SetDestBlend(5)
            .SetBlendOp(0).SetSrcBlendAlpha(1).SetDestBlendAlpha(5)
            .SetBlendOpAlpha(0).SetDepthEnable(true)
            .SetDepthWriteEnable(false).SetDepthFunc(Engine::Graphics::Depth::CompareNearerOrEqual);
        auto pipeline = state.SetInputLayout(nullptr, 0)
            .SetPrimitiveTopology(Engine::Graphics::IPipelineStateBuilder::PrimitiveTopology::TriangleList)
            .SetRenderTargetFormat(10, 20).Build();
        if (!pipeline)
            throw std::runtime_error("Fluid surface pipeline: " + builder->GetLastError());
        return pipeline;
    };
    renderer.m_fluidSurfacePipeline = buildFluid();
}

void SceneRendererPipelines::UpdateEnvironmentLighting(SceneRenderer& renderer, const Engine::Components::Texture* texture)
{
    // Only HDRI lighting reads it, and building one takes a while.
    if (!renderer.FrameSettings().hdriLightingEnabled) texture = nullptr;
    const std::string path = texture ? texture->GetFilePath() : std::string{};
    auto environment = texture ? Engine::Rendering::EnvironmentMap::Acquire(*texture) : nullptr;
    // With reflection probes, one texture holds them and the sky.
    auto probes = renderer.reflectionProbes.Update(renderer.GetScene(), environment);
    if (path == renderer.m_environmentLightingPath && environment == renderer.m_skyEnvironmentMap &&
        (probes ? probes : environment) == renderer.m_environmentMap)
        return;

    renderer.m_environmentLightingPath = path;
    renderer.m_skyEnvironmentMap = std::move(environment);
    if (renderer.m_skyEnvironmentMap)
        renderer.m_skyEnvironmentMap->Prepare(renderer.m_graphicsProvider);
    if (probes) probes->Prepare(renderer.m_graphicsProvider);
    renderer.m_environmentMap = probes ? std::move(probes) : renderer.m_skyEnvironmentMap;
    renderer.m_environmentSH = renderer.m_skyEnvironmentMap
        ? renderer.m_skyEnvironmentMap->GetRadianceSH() : std::array<glm::vec4, 9>{};
}

std::shared_ptr<Engine::Rendering::EnvironmentMap> SceneRendererPipelines::ResolveReflectionEnvironment(
    SceneRenderer& renderer, const Engine::Components::Material& material)
{
    if (!material.useCustomReflectionEnvironment ||
        !material.reflectionEnvironmentMap ||
        !material.reflectionEnvironmentMap->HasPixels())
        return nullptr;
    auto environment = Engine::Rendering::EnvironmentMap::Acquire(*material.reflectionEnvironmentMap);
    if (environment)
        environment->Prepare(renderer.m_graphicsProvider);
    return environment;
}
}
