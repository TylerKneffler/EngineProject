#include "Core/Rendering/Lighting/ReflectionProbeAtlas.h"

#include "Core/Components/Lighting/ReflectionProbe.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Rendering/Lighting/EnvironmentMap.h"
#include "Core/Rendering/RenderJobs.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <map>
#include <mutex>
#include <system_error>
#include <tuple>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace Engine::Rendering
{
namespace
{
constexpr float kPi = 3.14159265358979323846f;

// Six square faces of linear radiance.
struct Cube
{
    uint32_t size = 0;
    std::vector<glm::vec3> texels;
    const glm::vec3& At(uint32_t face, uint32_t x, uint32_t y) const
    { return texels[(size_t(face) * size + y) * size + x]; }
    glm::vec3& At(uint32_t face, uint32_t x, uint32_t y)
    { return texels[(size_t(face) * size + y) * size + x]; }
};
// One Cube per mip of the atlas, sharpest first.
using Cell = std::vector<Cube>;

Cube MakeCube(uint32_t size)
{
    Cube cube;
    cube.size = size;
    cube.texels.resize(size_t(size) * size * 6u);
    return cube;
}

template<class Read>
glm::vec3 SampleFace(uint32_t size, float u, float v, Read&& read)
{
    const float last = float(size) - 1.f;
    const float px = std::clamp(u * size - 0.5f, 0.f, last);
    const float py = std::clamp(v * size - 0.5f, 0.f, last);
    const uint32_t x0 = uint32_t(px), y0 = uint32_t(py);
    const uint32_t x1 = std::min(x0 + 1u, size - 1u), y1 = std::min(y0 + 1u, size - 1u);
    return glm::mix(glm::mix(read(x0, y0), read(x1, y0), px - float(x0)),
        glm::mix(read(x0, y1), read(x1, y1), px - float(x0)), py - float(y0));
}

glm::vec3 SampleCube(const Cube& cube, const glm::vec3& direction)
{
    float u = 0.f, v = 0.f;
    const uint32_t face = EnvironmentMap::CubeFace(direction, u, v);
    return SampleFace(cube.size, u, v,
        [&](uint32_t x, uint32_t y) { return cube.At(face, x, y); });
}

uint32_t AtlasMips(uint32_t faceSize)
{
    // Down to 4-pixel faces: smaller ones would not keep the blocks whole.
    uint32_t mips = 1;
    for (uint32_t size = faceSize; size > 4u; size /= 2u) ++mips;
    return mips;
}

float RadicalInverse(uint32_t bits)
{
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return float(bits) * 2.3283064365386963e-10f;
}

// GGX-prefiltered mips. Each sample reads the source averaged over the solid
// angle it stands for, so small bright lamps blur instead of speckling.
Cell Prefilter(const Engine::Components::Texture& panorama, uint32_t faceSize)
{
    std::vector<Cube> chain;
    chain.push_back(MakeCube(faceSize));
    for (uint32_t face = 0; face < 6u; ++face)
    for (uint32_t y = 0; y < faceSize; ++y)
    for (uint32_t x = 0; x < faceSize; ++x)
        chain[0].At(face, x, y) = EnvironmentMap::SamplePanorama(panorama,
            EnvironmentMap::CubeDirection(face, (x + 0.5f) / faceSize, (y + 0.5f) / faceSize));
    while (chain.back().size > 1u)
    {
        const Cube& source = chain.back();
        Cube half = MakeCube(source.size / 2u);
        for (uint32_t face = 0; face < 6u; ++face)
        for (uint32_t y = 0; y < half.size; ++y)
        for (uint32_t x = 0; x < half.size; ++x)
            half.At(face, x, y) = 0.25f * (source.At(face, x * 2u, y * 2u) +
                source.At(face, x * 2u + 1u, y * 2u) + source.At(face, x * 2u, y * 2u + 1u) +
                source.At(face, x * 2u + 1u, y * 2u + 1u));
        chain.push_back(std::move(half));
    }

    Cell cell;
    cell.push_back(chain[0]);
    const uint32_t mips = AtlasMips(faceSize);
    constexpr uint32_t samples = 64u;
    const float texelAngle = 4.f * kPi / (6.f * faceSize * faceSize);
    for (uint32_t mip = 1; mip < mips; ++mip)
    {
        Cube output = MakeCube(faceSize >> mip);
        const float roughness = float(mip) / float(mips - 1u);
        const float alpha2 = roughness * roughness * roughness * roughness;
        for (uint32_t face = 0; face < 6u; ++face)
        for (uint32_t y = 0; y < output.size; ++y)
        for (uint32_t x = 0; x < output.size; ++x)
        {
            const glm::vec3 normal = EnvironmentMap::CubeDirection(face,
                (x + 0.5f) / output.size, (y + 0.5f) / output.size);
            const glm::vec3 tangent = std::abs(normal.y) < 0.999f
                ? glm::normalize(glm::cross(glm::vec3(0.f, 1.f, 0.f), normal))
                : glm::vec3(1.f, 0.f, 0.f);
            const glm::vec3 bitangent = glm::cross(normal, tangent);
            glm::vec3 radiance{ 0.f };
            float weight = 0.f;
            for (uint32_t sample = 0; sample < samples; ++sample)
            {
                const float phi = 2.f * kPi * (sample + 0.5f) / samples;
                const float xi = RadicalInverse(sample);
                const float cosTheta = std::sqrt((1.f - xi) / (1.f + (alpha2 - 1.f) * xi));
                const float sinTheta = std::sqrt(std::max(0.f, 1.f - cosTheta * cosTheta));
                const glm::vec3 halfVector = tangent * (std::cos(phi) * sinTheta) +
                    bitangent * (std::sin(phi) * sinTheta) + normal * cosTheta;
                const glm::vec3 light = 2.f * cosTheta * halfVector - normal;
                const float noL = glm::dot(normal, light);
                if (noL <= 0.f) continue;
                const float d = cosTheta * cosTheta * (alpha2 - 1.f) + 1.f;
                const float pdf = alpha2 / (kPi * d * d) * 0.25f;
                const float level = std::clamp(0.5f * std::log2(
                    1.f / (samples * std::max(pdf, 1e-6f) * texelAngle)) + 1.f,
                    0.f, float(chain.size() - 1u));
                const size_t low = size_t(level), high = std::min(low + 1u, chain.size() - 1u);
                radiance += noL * glm::mix(SampleCube(chain[low], light),
                    SampleCube(chain[high], light), level - float(low));
                weight += noL;
            }
            output.At(face, x, y) = radiance / std::max(weight, 1e-4f);
        }
        cell.push_back(std::move(output));
    }
    return cell;
}

// The sky's already prefiltered mips at the atlas's size and roughness steps.
Cell ResampleSky(const EnvironmentMap& sky, uint32_t faceSize)
{
    const uint8_t* pixels = sky.GetSpecularPixels().data();
    const auto sample = [&](uint32_t level, const glm::vec3& direction)
    {
        size_t offset = 0;
        uint32_t size = sky.GetFaceSize();
        for (uint32_t i = 0; i < level; ++i)
        {
            offset += size_t(size) * 3u * size * 2u * 16u;
            size = std::max(1u, size / 2u);
        }
        float u = 0.f, v = 0.f;
        const uint32_t face = EnvironmentMap::CubeFace(direction, u, v);
        return SampleFace(size, u, v, [&](uint32_t x, uint32_t y)
        {
            glm::vec3 value;
            std::memcpy(&value.x, pixels + offset +
                (size_t(face / 3u * size + y) * size * 3u + face % 3u * size + x) * 16u, 12u);
            return value;
        });
    };
    const uint32_t mips = AtlasMips(faceSize);
    Cell cell;
    for (uint32_t mip = 0; mip < mips; ++mip)
    {
        Cube output = MakeCube(faceSize >> mip);
        // Mip 0 is the mirror, but no sharper than its own pixels.
        float level = float(mip) / float(mips - 1u) * float(sky.GetMipLevels() - 1u);
        if (mip == 0u && sky.GetFaceSize() > faceSize)
            level = std::log2(float(sky.GetFaceSize()) / faceSize);
        const uint32_t low = uint32_t(level), high = std::min(low + 1u, sky.GetMipLevels() - 1u);
        for (uint32_t face = 0; face < 6u; ++face)
        for (uint32_t y = 0; y < output.size; ++y)
        for (uint32_t x = 0; x < output.size; ++x)
        {
            const glm::vec3 direction = EnvironmentMap::CubeDirection(face,
                (x + 0.5f) / output.size, (y + 0.5f) / output.size);
            output.At(face, x, y) = glm::mix(sample(low, direction),
                sample(high, direction), level - float(low));
        }
        cell.push_back(std::move(output));
    }
    return cell;
}

// Prefiltered probes by file, its time and face size: moving a probe's box or
// a new sky keeps them.
using CellKey = std::tuple<std::string, int64_t, uint32_t>;
std::mutex s_cellMutex;
std::map<CellKey, std::weak_ptr<const Cell>> s_cells;
// The cells of the latest atlas, so the next build finds them.
std::vector<std::shared_ptr<const Cell>> s_latestCells;

std::shared_ptr<const Cell> AcquireCell(const std::string& path, uint32_t faceSize)
{
    std::error_code error;
    const auto time = std::filesystem::last_write_time(path, error);
    if (error) return nullptr;
    const CellKey key{ path, int64_t(time.time_since_epoch().count()), faceSize };
    {
        std::lock_guard lock(s_cellMutex);
        if (const auto found = s_cells.find(key); found != s_cells.end())
            if (auto cell = found->second.lock()) return cell;
    }
    const auto panorama = Engine::Components::Texture::DecodeDetached(path, false);
    if (!panorama || panorama->GetPixels().empty()) return nullptr;
    auto cell = std::make_shared<const Cell>(Prefilter(*panorama, faceSize));
    std::lock_guard lock(s_cellMutex);
    for (auto entry = s_cells.begin(); entry != s_cells.end();)
        entry = entry->second.expired() ? s_cells.erase(entry) : std::next(entry);
    s_cells[key] = cell;
    return cell;
}
}

bool ReflectionProbeAtlas::Probe::operator==(const Probe& other) const
{
    return cubemap == other.cubemap && center == other.center &&
        axes[0] == other.axes[0] && axes[1] == other.axes[1] && axes[2] == other.axes[2] &&
        halfSize == other.halfSize && capture == other.capture &&
        fadeDistance == other.fadeDistance && intensity == other.intensity &&
        boxProjection == other.boxProjection && resolution == other.resolution;
}

std::vector<ReflectionProbeAtlas::Probe> ReflectionProbeAtlas::Collect(
    const Engine::Scene::Scene& scene)
{
    std::vector<Probe> result;
    for (const auto* probe : scene.GetComponents<Engine::Components::ReflectionProbe>())
    {
        if (!probe->Owner || probe->cubemap.empty() || !probe->Owner->IsEnabledInHierarchy())
            continue;
        const glm::mat4 world = probe->Owner->transform.GetWorldMatrix();
        Probe entry;
        entry.cubemap = probe->cubemap;
        entry.center = glm::vec3(world[3]);
        bool usable = true;
        for (int axis = 0; axis < 3; ++axis)
        {
            const glm::vec3 column(world[axis]);
            const float scale = glm::length(column);
            if (scale <= 1e-6f) { usable = false; break; }
            entry.axes[axis] = column / scale;
            entry.halfSize[axis] = std::max(std::abs(probe->size[axis]) * scale * 0.5f, 0.005f);
        }
        if (!usable) continue;
        entry.capture = probe->CapturePosition();
        entry.fadeDistance = std::max(probe->fadeDistance, 0.f);
        entry.intensity = std::max(probe->intensity, 0.f);
        entry.boxProjection = probe->boxProjection;
        entry.resolution = probe->FaceResolution();
        result.push_back(std::move(entry));
    }
    const auto volume = [](const Probe& probe)
    { return probe.halfSize.x * probe.halfSize.y * probe.halfSize.z; };
    std::stable_sort(result.begin(), result.end(),
        [&](const Probe& a, const Probe& b) { return volume(a) < volume(b); });
    if (result.size() > MaximumProbes) result.resize(MaximumProbes);
    return result;
}

std::shared_ptr<EnvironmentMap> ReflectionProbeAtlas::Build(std::vector<Probe> probes,
    const std::shared_ptr<EnvironmentMap>& sky)
{
    uint32_t faceSize = 64u;
    for (const Probe& probe : probes) faceSize = std::max(faceSize, probe.resolution);
    std::vector<std::shared_ptr<const Cell>> cells;
    for (auto probe = probes.begin(); probe != probes.end();)
        if (auto cell = AcquireCell(probe->cubemap, faceSize))
        { cells.push_back(std::move(cell)); ++probe; }
        else probe = probes.erase(probe);
    if (probes.empty()) return nullptr;
    const Cell skyCell = sky && sky->GetFaceSize() && !sky->GetSpecularPixels().empty()
        ? ResampleSky(*sky, faceSize) : Cell{};

    const uint32_t mips = AtlasMips(faceSize);
    const uint32_t blocks = uint32_t(cells.size()) + 1u;
    // Whole rows at every mip: a multiple of the smallest mip's scale.
    const uint32_t step = faceSize / 4u;
    const uint32_t dataRows = (uint32_t(probes.size()) + step) / step * step;
    const uint32_t width = faceSize * 3u, height = faceSize * 2u * blocks + dataRows;
    size_t bytes = 0;
    for (uint32_t mip = 0; mip < mips; ++mip)
        bytes += size_t(width >> mip) * (height >> mip) * 16u;
    std::vector<uint8_t> pixels(bytes);
    const auto write = [&](size_t offset, uint32_t rowPixels, uint32_t x, uint32_t y,
        const glm::vec3& rgb, float a)
    {
        const float value[4]{ rgb.x, rgb.y, rgb.z, a };
        std::memcpy(pixels.data() + offset + (size_t(y) * rowPixels + x) * 16u, value, 16u);
    };
    size_t offset = 0;
    for (uint32_t mip = 0; mip < mips; ++mip)
    {
        const uint32_t size = faceSize >> mip, rowPixels = width >> mip;
        for (uint32_t block = 0; block < blocks; ++block)
        {
            const Cell& cell = block ? *cells[block - 1u] : skyCell;
            if (cell.empty()) continue;
            for (uint32_t face = 0; face < 6u; ++face)
            for (uint32_t y = 0; y < size; ++y)
            for (uint32_t x = 0; x < size; ++x)
                write(offset, rowPixels, face % 3u * size + x,
                    (block * 2u + face / 3u) * size + y, cell[mip].At(face, x, y), 1.f);
        }
        offset += size_t(rowPixels) * (height >> mip) * 16u;
    }
    // The last row: counts. Above it one row per probe.
    write(0, width, 0, height - 1u, { float(probes.size()), float(blocks), 0.f }, 0.f);
    for (size_t index = 0; index < probes.size(); ++index)
    {
        const Probe& probe = probes[index];
        const uint32_t row = height - 2u - uint32_t(index);
        write(0, width, 0, row, probe.center, probe.fadeDistance);
        for (int axis = 0; axis < 3; ++axis)
            write(0, width, 1u + axis, row, probe.axes[axis], probe.halfSize[axis]);
        write(0, width, 4, row, probe.capture, probe.intensity);
        write(0, width, 5, row, { probe.boxProjection ? 1.f : 0.f, 0.f, 0.f }, 0.f);
    }
    {
        std::lock_guard lock(s_cellMutex);
        s_latestCells = std::move(cells);
    }
    return EnvironmentMap::CreateProbeAtlas(faceSize, height, mips,
        uint32_t(probes.size()), std::move(pixels));
}

std::shared_ptr<EnvironmentMap> ReflectionProbeAtlas::Update(
    const Engine::Scene::Scene& scene, const std::shared_ptr<EnvironmentMap>& sky)
{
    std::vector<Probe> probes;
    if (m_enabled) probes = Collect(scene);
    if (probes.empty())
    {
        m_probes.clear();
        m_sky.reset();
        m_current.reset();
        return nullptr;
    }
    if (m_build.valid())
    {
        if (m_build.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return m_current;
        auto built = m_build.get();
        // Empty: the probes went away while it was building.
        if (!m_probes.empty()) m_current = std::move(built);
    }
    const uint64_t revision = EnvironmentMap::SourceRevision();
    if (probes != m_probes || sky != m_sky || revision != m_revision)
    {
        m_probes = probes;
        m_sky = sky;
        m_revision = revision;
        m_build = RenderJobs::Get().Submit([probes = std::move(probes), sky]() mutable
            { return Build(std::move(probes), sky); });
    }
    return m_current;
}
}
