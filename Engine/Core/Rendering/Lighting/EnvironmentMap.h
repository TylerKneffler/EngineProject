#pragma once

#include "Core/Graphics/IGraphicsTexture.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

namespace Engine::Components { class Texture; }
namespace Engine::Graphics { class IGraphicsProvider; }

namespace Engine::Rendering
{
// Derived image-based-lighting data for an equirectangular source image.
// Cube faces are stored in a 3x2 atlas at every mip so the product remains
// portable across the render backends while retaining cube-map directions.
class EnvironmentMap final
{
public:
    static std::shared_ptr<EnvironmentMap> Acquire(
        const Engine::Components::Texture& source);
    static void Invalidate(const std::string& sourcePath);
    // Counts Invalidate calls, so what is derived from several sources
    // (ReflectionProbeAtlas) notices a changed file.
    static uint64_t SourceRevision();
    // Wraps a texture ReflectionProbeAtlas packed: cubes of `faceSize` stacked
    // in a faceSize * 3 wide RGBA32F atlas. It has no diffuse part; the CPU
    // copy is dropped once uploaded.
    static std::shared_ptr<EnvironmentMap> CreateProbeAtlas(uint32_t faceSize,
        uint32_t height, uint32_t mipLevels, uint32_t probeCount,
        std::vector<uint8_t> pixels);

    // The mapping every producer and consumer of these maps shares: the
    // direction through a point (0..1) of a cube face, its inverse, and the
    // equirectangular source.
    static glm::vec3 CubeDirection(uint32_t face, float u, float v);
    static uint32_t CubeFace(const glm::vec3& direction, float& u, float& v);
    static glm::vec3 SamplePanorama(const Engine::Components::Texture& source,
        const glm::vec3& direction);

    bool Prepare(Engine::Graphics::IGraphicsProvider* graphicsProvider);

    uint32_t GetFaceSize() const { return m_faceSize; }
    uint32_t GetMipLevels() const { return m_mipLevels; }
    // Reflection probes in the texture besides the sky; 0 for a plain cubemap.
    uint32_t GetProbeCount() const { return m_probeCount; }
    uint32_t GetIrradianceFaceSize() const { return m_irradianceFaceSize; }
    const std::vector<uint8_t>& GetSpecularPixels() const
    { return m_specularPixels; }
    const std::vector<uint8_t>& GetIrradiancePixels() const
    { return m_irradiancePixels; }
    const std::array<glm::vec4, 9>& GetRadianceSH() const
    { return m_radianceSH; }
    const Engine::Graphics::IGraphicsTexture* GetSpecularTexture() const
    { return m_specularTexture.get(); }
    const Engine::Graphics::IGraphicsTexture* GetIrradianceTexture() const
    { return m_irradianceTexture.get(); }

private:
    EnvironmentMap() = default;
    explicit EnvironmentMap(const Engine::Components::Texture& source);
    bool Build(const Engine::Components::Texture& source);

    std::string m_sourcePath;
    uint32_t m_faceSize = 0;
    uint32_t m_atlasHeight = 0; // 2 faces, or a probe atlas's stacked cubes
    uint32_t m_probeCount = 0;
    uint32_t m_mipLevels = 0;
    uint32_t m_irradianceFaceSize = 0;
    std::vector<uint8_t> m_specularPixels;
    std::vector<uint8_t> m_irradiancePixels;
    std::array<glm::vec4, 9> m_radianceSH{};
    Engine::Graphics::IGraphicsProvider* m_preparedProvider = nullptr;
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> m_specularTexture;
    std::shared_ptr<Engine::Graphics::IGraphicsTexture> m_irradianceTexture;
};
}
