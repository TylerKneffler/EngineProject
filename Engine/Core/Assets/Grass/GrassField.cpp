#include "Core/Rendering/Lod/DetailBudget.h"
#include "Grass/GrassField.h"
#include "Core/EngineExtensions.h"
#include "Trails/TerrainTrailOverlay.h"
#include "Grass/GrassBlades.h"
#include "Grass/GrassStats.h"

#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Rendering/RenderSystem.h"
#include "Core/Rendering/SceneRenderer.h"
#include "Core/Components/Terrain/Terrain.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Objects/TerrainObjectLayer.h"
#include "Core/Components/Terrain/Data/TerrainSurfaceSample.h"
#include <cstdlib>
#include <glm/gtc/matrix_transform.hpp>
#include "Core/Components/Materials/Material.h"
#include "Core/Serialization/SceneSerializer.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <set>
#include <limits>
#include <filesystem>
#include <tuple>
#include "Core/Memory/CacheStore.h"
#include "Core/Graphics/IGraphicsProvider.h"

namespace
{
uint32_t TileSeed(int seed, int x, int z)
{
    uint32_t value = static_cast<uint32_t>(seed) ^ 0x9e3779b9u;
    value ^= static_cast<uint32_t>(x) * 0x85ebca6bu;
    value = (value ^ (value >> 16u)) * 0xc2b2ae35u;
    value ^= static_cast<uint32_t>(z) * 0x27d4eb2fu;
    return value ^ (value >> 16u);
}

constexpr uint64_t HashOffset = 1469598103934665603ull;
constexpr uint64_t HashPrime = 1099511628211ull;

void HashBytes(uint64_t& hash, const void* bytes, size_t byteCount)
{
    const auto* source = static_cast<const unsigned char*>(bytes);
    for (size_t index = 0; index < byteCount; ++index)
    {
        hash ^= static_cast<uint64_t>(source[index]);
        hash *= HashPrime;
    }
}

void HashFloat(uint64_t& hash, float value)
{
    uint32_t bits = 0;
    static_assert(sizeof(bits) == sizeof(value), "float size mismatch");
    std::memcpy(&bits, &value, sizeof(bits));
    HashBytes(hash, &bits, sizeof(bits));
}

// Triangle-list vertices of one species mesh, shared process-wide.
std::shared_ptr<const std::vector<Engine::Components::Mesh::Vertex>> LoadSpeciesSource(const std::string& path)
{
    using Source = std::vector<Engine::Components::Mesh::Vertex>;
    const auto resolved = Engine::Components::Mesh::ResolveFilePath(path);
    std::error_code error;
    const auto modified = std::filesystem::last_write_time(resolved, error);
    const std::string key = Engine::Memory::CacheStore::PathKey(resolved,
        error ? "missing" : std::to_string(modified.time_since_epoch().count()));
    return Engine::Memory::CacheStore::Get().GetOrCreate<Source>(
        Engine::Memory::CacheLifetime::LongTerm, "GrassSpecies", key, [&]() {
            Engine::Components::Mesh mesh;
            mesh.LoadFromFile(path);
            if (!mesh.GetIndices().empty())
            {
                auto triangles = std::make_shared<Source>();
                triangles->reserve(mesh.GetIndices().size());
                for (const auto index : mesh.GetIndices()) triangles->push_back(mesh.GetVertices().at(index));
                return triangles;
            }
            return std::make_shared<Source>(mesh.TakeVertices());
        });
}

// Grass is a script asset, not an engine built-in: it registers itself when
// its project (or the engine sandbox) compiles Assets/Grass.
struct GrassFieldRegistration
{
    GrassFieldRegistration()
    {
        Engine::Serialization::RegisterComponentType<GrassField>("GrassField");
        Engine::EngineExtensions::RegisterFoliageShader("Assets/Shaders/GrassFootBend.hlsl");
        Engine::EngineExtensions::RegisterFoliageShader("Assets/Shaders/GrassBlades.hlsl");
        Engine::EngineExtensions::RegisterFoliageShader("Assets/Shaders/GrassCards.hlsl");
        Engine::EngineExtensions::RegisterFoliageShader("Assets/Shaders/GrassSheet.hlsl");
    }
};

GrassFieldRegistration g_registration;
}

GrassField::GrassField()
{
    SetTypeName(COMPONENT_TYPE_NAME(GrassField));
    RegisterField("shortMesh", shortMesh, "Assets");
    RegisterField("tallMesh", tallMesh, "Assets");
    RegisterField("shortMeshLod1", shortMeshLod1, "Assets");
    RegisterField("shortMeshLod2", shortMeshLod2, "Assets");
    RegisterField("tallMeshLod1", tallMeshLod1, "Assets");
    RegisterField("tallMeshLod2", tallMeshLod2, "Assets");
    RegisterField("viewerObjectName", viewerObjectName, "Viewer");
    RegisterField("useEditorCamera", useEditorCamera, "Viewer");
    RegisterField("visibleRadius", visibleRadius, "Viewer");
    // Serialized so test scenes can match the landscape's fields.
    RegisterField("minimumRadiusScale", minimumRadiusScale, "Viewer");
    RegisterField("perPlantDetail", perPlantDetail, "LOD");
    RegisterField("fineReachFraction", fineReachFraction, "LOD");
    // GPU blades (GrassBlades.h): falls back to mesh grass where they are off.
    RegisterField("gpuBlades", gpuBlades, "LOD");
    RegisterField("farBladeReach", farBladeReach, "LOD");
    RegisterField("bladeStyles", bladeStyles, "LOD");
    RegisterField("shortBladesPerSquareMeter", shortBladesPerSquareMeter, "LOD");
    RegisterField("tallBladesPerSquareMeter", tallBladesPerSquareMeter, "LOD");
    RegisterField("fullBladeDistance", fullBladeDistance, "LOD");
    RegisterField("tileSize", tileSize, "Tiles");
    RegisterField("shortPatchesPerSquareMeter", shortPatchesPerSquareMeter, "Tiles");
    RegisterField("tallPatchesPerSquareMeter", tallPatchesPerSquareMeter, "Tiles");
    RegisterField("tallFieldDensity", tallFieldDensity, "Tall fields");
    RegisterField("tallFieldSize", tallFieldSize, "Tall fields");
    RegisterField("tallFieldCoverage", tallFieldCoverage, "Tall fields");
    RegisterField("shortUnderTallShare", shortUnderTallShare, "Tall fields");
    RegisterField("shortBladeMinimum", shortBladeMinimum, "Blade height");
    RegisterField("shortBladeMaximum", shortBladeMaximum, "Blade height");
    RegisterField("tallBladeMinimum", tallBladeMinimum, "Blade height");
    RegisterField("tallBladeMaximum", tallBladeMaximum, "Blade height");
    RegisterField("heightNoise", heightNoise, "Blade height");
    RegisterField("heightNoiseSize", heightNoiseSize, "Blade height");
    RegisterField("streetHeight", streetHeight, "Blade height");
    RegisterField("streetDistance", streetDistance, "Blade height");
    RegisterField("seed", seed, "Tiles");
    RegisterField("maxTileBuildsPerUpdate", maxTileBuildsPerUpdate, "Tiles");
    RegisterField("castShadows", castShadows, "Lighting");
    RegisterField("shaderPath", shaderPath, "Lighting");
    RegisterField("materialPath", materialPath, "Assets");
    RegisterField("windStrength", windStrength, "Lighting");
    RegisterField("tileWorkBudgetMs", tileWorkBudgetMs, "Tiles");
    RegisterField("fadeDuration", fadeDuration, "LOD");
    RegisterField("distanceFadeWidth", distanceFadeWidth, "LOD");
    RegisterField("distanceFadeFraction", distanceFadeFraction, "LOD");
    RegisterField("distanceThinning", distanceThinning, "LOD");
    RegisterField("innerRadius", innerRadius, "LOD");
    RegisterField("innerFadeWidth", innerFadeWidth, "LOD");
    RegisterField("sheetLayers", sheetLayers, "Sheets");
    RegisterField("sheetTextureSize", sheetTextureSize, "Sheets");
    RegisterField("sheetSpacing", sheetSpacing, "Sheets");
    RegisterField("sheetRootShade", sheetRootShade, "Sheets");
    RegisterField("sheetWarp", sheetWarp, "Sheets");
    RegisterField("groundTintStrength", groundTintStrength, "Ground");
    RegisterField("groundRootShade", groundRootShade, "Ground");
    RegisterField("groundColorScale", groundColorScale, "Ground");
    RegisterField("gpuLodSelection", gpuLodSelection, "LOD");
    RegisterField("allowProceduralGeneration", allowProceduralGeneration, "Tiles");
    RegisterField("proceduralLayerMask", proceduralLayerMask, "Tiles");
    RegisterField("foliageLayer", foliageLayer, "Tiles");
    RegisterField("growOnStamps", growOnStamps, "Tiles");
    RegisterField("retainDormantTiles", retainDormantTiles, "Tiles");
    RegisterField("accentMeshes", accentMeshes, "Accents");
    RegisterField("accentPatchesPerSquareMeter", accentPatchesPerSquareMeter, "Accents");
    RegisterField("accentDriftSize", accentDriftSize, "Accents");
    RegisterField("shrubMeshes", shrubMeshes, "Shrubs");
    RegisterField("shrubPatchesPerSquareMeter", shrubPatchesPerSquareMeter, "Shrubs");
    RegisterField("shrubThicketSize", shrubThicketSize, "Shrubs");
    RegisterField("shrubCoverage", shrubCoverage, "Shrubs");
    RegisterField("bushMeshes", bushMeshes, "Bushes");
    RegisterField("bushesPerSquareMeter", bushesPerSquareMeter, "Bushes");
    RegisterField("bushClusterSize", bushClusterSize, "Bushes");
    RegisterField("bushCoverage", bushCoverage, "Bushes");
}

const std::vector<std::vector<std::string>>& GrassField::ResolveLodChains(
    const std::string& list, LodChains& cache) const
{
    if (cache.resolved && cache.source == list) return cache.chains;
    cache.resolved = true;
    cache.source = list;
    cache.chains.clear();
    const auto exists = [](const std::string& path) {
        std::error_code error;
        return std::filesystem::exists(Engine::Components::Mesh::ResolveFilePath(path), error);
    };
    size_t start = 0;
    while (start <= list.size())
    {
        size_t end = list.find_first_of(";,", start);
        if (end == std::string::npos) end = list.size();
        std::string path = list.substr(start, end - start);
        start = end + 1;
        const auto first = path.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) continue;
        path = path.substr(first, path.find_last_not_of(" \t\r\n") - first + 1);
        if (path == shortMesh || path == tallMesh) continue;
        if (!exists(path))
        {
            std::fprintf(stderr, "GrassField: mesh not found: %s\n", path.c_str());
            continue;
        }
        std::vector<std::string> chain{path};
        const auto dot = path.find_last_of('.');
        const std::string stem = dot == std::string::npos ? path : path.substr(0, dot);
        const std::string extension = dot == std::string::npos ? std::string{} : path.substr(dot);
        for (const char* suffix : {"_lod1", "_lod2"})
        {
            const std::string lod = stem + suffix + extension;
            if (!exists(lod)) break;
            chain.push_back(lod);
        }
        cache.chains.push_back(std::move(chain));
    }
    return cache.chains;
}

float GrassField::ShrubThicket(float x, float z) const
{
    return ThicketNoise(x, z, shrubThicketSize, shrubCoverage, 0u);
}

float GrassField::BushCluster(float x, float z) const
{
    return ThicketNoise(x, z, bushClusterSize, bushCoverage, 0x7c3e9a15u);
}

float GrassField::TallField(float x, float z) const
{
    return ThicketNoise(x, z, tallFieldSize, tallFieldCoverage, 0x51e7a3c9u);
}

float GrassField::ThicketNoise(float x, float z, float size, float coverage, uint32_t variant) const
{
    // Two octaves of value noise; thickets are where it rises over a
    // threshold chosen from shrubCoverage (value noise clusters around .5).
    const auto noise = [&](float period, uint32_t salt) {
        const float u = x / period, v = z / period;
        const float fx = std::floor(u), fz = std::floor(v);
        const int ix = static_cast<int>(fx), iz = static_cast<int>(fz);
        float tx = u - fx, tz = v - fz;
        tx = tx * tx * (3.f - 2.f * tx); tz = tz * tz * (3.f - 2.f * tz);
        // A full avalanche hash: TileSeed leaves axis-aligned stripes in
        // smooth noise over consecutive lattice points.
        const auto corner = [&](int dx, int dz) {
            uint32_t h = static_cast<uint32_t>(ix + dx) * 0x8da6b343u ^
                static_cast<uint32_t>(iz + dz) * 0xd8163841u ^ static_cast<uint32_t>(seed) ^ salt;
            h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;
            return static_cast<float>(h & 0xffffu) / 65535.f;
        };
        return (corner(0, 0) * (1.f - tx) + corner(1, 0) * tx) * (1.f - tz) +
            (corner(0, 1) * (1.f - tx) + corner(1, 1) * tx) * tz;
    };
    const float thicket = std::max(1.f, size);
    const float n = .68f * noise(thicket, 0x5b1d7a3u ^ variant) + .32f * noise(thicket * .37f, 0x2f6e2b1u ^ variant);
    const float threshold = .5f + (.5f - std::clamp(coverage, 0.f, 1.f)) * .5f;
    const float t = std::clamp((n - (threshold - .04f)) / .14f, 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

size_t GrassField::SpeciesOf(const std::string& asset) const
{
    const auto found = m_speciesIndex.find(asset);
    return found == m_speciesIndex.end() ? 0 : found->second;
}

std::map<std::string, Engine::Components::ObjectLodProfileData>
GrassField::GetObjectLodProfiles() const
{
    std::map<std::string, Engine::Components::ObjectLodProfileData> definitions;
    std::vector<std::vector<std::string>> chains{
        {shortMesh, shortMeshLod1, shortMeshLod2}, {tallMesh, tallMeshLod1, tallMeshLod2}};
    const auto& accents = AccentLods();
    chains.insert(chains.end(), accents.begin(), accents.end());
    const auto& shrubs = ShrubLods();
    chains.insert(chains.end(), shrubs.begin(), shrubs.end());
    const auto& bushes = BushLods();
    chains.insert(chains.end(), bushes.begin(), bushes.end());
    for (const auto& paths : chains)
    {
        if (paths.front().empty()) continue;
        auto& profile = definitions[paths.front()];
        if (!profile.meshes.empty()) continue;
        for (const auto& path : paths)
            if (!path.empty()) profile.meshes.push_back(path);
    }
    return definitions;
}

// Runs every refresh of every field in range. Resolving the species lists
// builds maps and strings (1.2-1.6 ms a frame over the landscape's fields),
// so it is redone only when this field, its layer or the device changed.
bool GrassField::LoadSources()
{
    auto* provider = Owner->GetScene()->GetGraphicsProvider();
    const void* factory = provider ? provider->GetBufferFactory() : nullptr;
    const uint64_t layerRevision = m_cachedLayer ? m_cachedLayer->GetConfigurationRevision() : 0;
    // (Not reset when the scene's structure changes: every new grass tile
    // changes it, and a layer's species only change with its revision.)
    if (m_sourcesReady && m_sourcesFactory == factory && m_sourcesLayer == m_cachedLayer &&
        m_sourcesRevision == GetConfigurationRevision() && m_sourcesLayerRevision == layerRevision)
        return true;
    m_sourcesReady = ResolveSources();
    m_sourcesFactory = factory;
    m_sourcesLayer = m_cachedLayer;
    m_sourcesRevision = GetConfigurationRevision();
    m_sourcesLayerRevision = layerRevision;
    return m_sourcesReady;
}

bool GrassField::ResolveSources()
{
    auto* provider = Owner->GetScene()->GetGraphicsProvider();
    auto* factory = provider ? provider->GetBufferFactory() : nullptr;
    auto definitions = ObjectLodProvider::GetObjectLodMeshes();
    std::vector<std::string> assets{shortMesh, tallMesh};
    // Kind per species: 0 grass, 1 accent, 2 shrub, 3 bush. A path listed
    // twice keeps its first role.
    std::vector<int> kinds{0, 0};
    for (int kind = 1; kind <= 3; ++kind)
        for (const auto& chain : kind == 1 ? AccentLods() : kind == 2 ? ShrubLods() : BushLods())
            if (std::find(assets.begin(), assets.end(), chain.front()) == assets.end())
            {
                assets.push_back(chain.front());
                kinds.push_back(kind);
            }
    // Resolve only the rendered species here; enumerating every placement belongs
    // in the inspector, not in the per-frame streaming path.
    if (m_cachedLayer)
        for (const auto& asset : assets)
            if (const auto found = m_cachedLayer->objectLods.find(asset);
                found != m_cachedLayer->objectLods.end() && !found->second.meshes.empty())
            {
                auto meshes = found->second.meshes;
                meshes.erase(std::remove(meshes.begin(), meshes.end(), std::string{}), meshes.end());
                if (meshes.size() > Engine::Components::TerrainObjectLayer::MaximumObjectLods)
                    meshes.resize(Engine::Components::TerrainObjectLayer::MaximumObjectLods);
                if (!meshes.empty()) definitions[asset] = std::move(meshes);
            }
    std::vector<std::vector<std::string>> levels;
    for (const auto& asset : assets) levels.push_back(definitions[asset]);
    if (levels[0].empty() || levels[1].empty()) return false;
    for (size_t species = levels.size(); species-- > 2;)
        if (levels[species].empty())
        {
            levels.erase(levels.begin() + species);
            assets.erase(assets.begin() + species);
            kinds.erase(kinds.begin() + species);
        }
    m_accentSpecies = static_cast<size_t>(std::count(kinds.begin(), kinds.end(), 1));
    m_shrubSpecies = static_cast<size_t>(std::count(kinds.begin(), kinds.end(), 2));
    m_bushSpecies = static_cast<size_t>(std::count(kinds.begin(), kinds.end(), 3));
    const auto distances = [&](const std::string& asset, size_t count) {
        if (m_cachedLayer) return m_cachedLayer->GetObjectLodDistances(asset, count);
        std::vector<float> result;
        for (size_t i = 1; i < count; ++i) result.push_back(std::max(2.f, visibleRadius));
        return result;
    };
    std::vector<std::vector<float>> speciesDistances;
    for (size_t species = 0; species < assets.size(); ++species)
        speciesDistances.push_back(distances(assets[species], levels[species].size()));
    // A shared tile changes only the species whose boundary was crossed.
    // The sorted union supports different LOD counts and distances per asset.
    m_lodDistances.clear();
    for (const auto& thresholds : speciesDistances)
        m_lodDistances.insert(m_lodDistances.end(), thresholds.begin(), thresholds.end());
    std::sort(m_lodDistances.begin(), m_lodDistances.end());
    m_lodDistances.erase(std::unique(m_lodDistances.begin(), m_lodDistances.end()), m_lodDistances.end());
    m_useGpuLodSelection = (gpuLodSelection || (m_cachedLayer && m_cachedLayer->screenLodSelection)) &&
        m_lodDistances.size() == 2;
    for (size_t species = 0; species < assets.size(); ++species)
        m_useGpuLodSelection = m_useGpuLodSelection && levels[species].size() == 3 &&
            speciesDistances[species] == speciesDistances[0];
    std::vector<std::vector<std::string>> paths(assets.size());
    for (size_t i = 0; i <= m_lodDistances.size(); ++i)
        for (size_t species = 0; species < assets.size(); ++species)
        {
            const auto& thresholds = speciesDistances[species];
            const size_t level = i == 0 ? size_t(0) : size_t(std::upper_bound(thresholds.begin(),
                thresholds.end(), m_lodDistances[i - 1]) - thresholds.begin());
            paths[species].push_back(levels[species][level]);
        }
    const auto ready = [&] {
        return m_speciesVertices.size() >= 2 && m_speciesVertices[0][0] && m_speciesVertices[1][0] &&
            !m_speciesVertices[0][0]->empty() && !m_speciesVertices[1][0]->empty();
    };
    if (m_loaded && m_loadedFactory == factory && m_loadedSpeciesPaths == paths)
        return ready();
    m_loaded = true;
    m_loadedFactory = factory;
    m_hasGenerationSignature = false;
    const size_t lodCount = paths[0].size();
    m_speciesAssets = assets;
    m_speciesIndex.clear();
    for (size_t species = 0; species < assets.size(); ++species)
        m_speciesIndex.emplace(assets[species], species);
    m_speciesVertices.assign(assets.size(), std::vector<std::shared_ptr<const Source>>(lodCount));
    m_sourceMeshes.assign(lodCount, nullptr);
    m_loadedSpeciesPaths = paths;
    try
    {
        for (size_t species = 0; species < paths.size(); ++species)
            for (size_t lod = 0; lod < lodCount; ++lod)
                m_speciesVertices[species][lod] = LoadSpeciesSource(paths[species][lod]);
        // Weak ownership keeps GPU resources tied to their users/device instead
        // of retaining them forever in the process-wide CPU asset cache.
        using Mesh = Engine::Components::Mesh;
        static std::map<std::pair<const void*, std::vector<const void*>>, std::weak_ptr<Mesh>> sharedMeshes;
        for (auto it = sharedMeshes.begin(); it != sharedMeshes.end();)
            if (it->second.expired()) it = sharedMeshes.erase(it); else ++it;
        bool first = true;
        for (int lod = 0; lod < static_cast<int>(m_sourceMeshes.size()); ++lod)
        {
            std::pair<const void*, std::vector<const void*>> key{factory, {}};
            for (const auto& species : m_speciesVertices) key.second.push_back(species[lod].get());
            auto mesh = sharedMeshes[key].lock();
            if (!mesh)
            {
                Source vertices;
                for (const auto& species : m_speciesVertices)
                    vertices.insert(vertices.end(), species[lod]->begin(), species[lod]->end());
                mesh = std::make_shared<Mesh>();
                mesh->SetAuthoredVertices(std::move(vertices));
                if (factory) mesh->CreateBuffer(factory);
                sharedMeshes[key] = mesh;
            }
            m_sourceMeshes[lod] = mesh;
            if (first) { m_sourceMinimum = mesh->GetBoundsMin(); m_sourceMaximum = mesh->GetBoundsMax(); first = false; }
            else { m_sourceMinimum = glm::min(m_sourceMinimum, mesh->GetBoundsMin());
                m_sourceMaximum = glm::max(m_sourceMaximum, mesh->GetBoundsMax()); }
        }
        // Reserve the largest permitted bend once, for every LOD. Wind edits
        // never regenerate placements or change their GPU buffers.
        const float windPadding = 1.5f * std::max(0.f, m_sourceMaximum.y);
        m_sourceMinimum -= glm::vec3(windPadding);
        m_sourceMaximum += glm::vec3(windPadding);
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "GrassField: unable to load source mesh: %s\n",
            error.what());
        for (auto& species : m_speciesVertices)
            for (auto& source : species) source.reset();
        for (auto& source : m_sourceMeshes) source.reset();
    }
    return ready();
}

void GrassField::Start()
{
    // Keep editor-warmed GPU geometry when entering Play.
    m_cachedViewer = nullptr;
    m_cachedStructureRevision = 0;
    EnsureAuthoredPreviewHidden();
    PublishGroundCover();
}

float GrassField::GrassRadius() const
{
    const auto* layer = Owner ? Owner->GetComponent<Engine::Components::TerrainObjectLayer>() : nullptr;
    return (layer ? std::max(1.f, layer->viewDistance) : std::max(2.f, visibleRadius)) *
        OuterRadiusScale();
}

void GrassField::PublishGroundCover()
{
    auto* terrain = Owner ? Owner->GetComponentInParent<Engine::Components::Terrain>() : nullptr;
    if (!terrain) return;
    auto& cover = terrain->groundCover;
    // A far ring (innerRadius) leaves the tint to the detailed field.
    if (innerRadius > 0.f) return;
    // Only procedural grass knows which paint layers it grows on.
    // A field without a tint leaves another field's cover alone: the forest
    // floor field (no tint) used to clear the meadow's cover on every refresh,
    // which left the bare terrain texture showing pale between the blades.
    if (groundTintStrength <= 0.f || proceduralLayerMask == 0 || !allowProceduralGeneration)
    {
        if (cover.owner == this) cover = {};
        return;
    }
    // Another field's live cover stays; a claim not renewed for two seconds
    // (its field was removed or disabled) can be taken over.
    const double now = std::chrono::duration<double>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    if (cover.owner && cover.owner != this && cover.strength > 0.f && now - cover.publishedAt < 2.0) return;
    // Mean colour of the grass species (short and tall at full detail),
    // measured once per mesh pair from the shared CPU sources (compared
    // without building a string: this runs for every field every frame).
    if (m_coverColorSource.empty() || m_coverShortMesh != shortMesh || m_coverTallMesh != tallMesh)
    {
        m_coverShortMesh = shortMesh;
        m_coverTallMesh = tallMesh;
        m_coverColorSource = shortMesh + ";" + tallMesh;
        glm::vec3 sum{0.f};
        size_t count = 0;
        try
        {
            for (const auto* path : {&shortMesh, &tallMesh})
                if (!path->empty())
                    if (const auto vertices = LoadSpeciesSource(*path))
                        for (const auto& vertex : *vertices)
                        {
                            sum += glm::vec3(vertex.color[0], vertex.color[1], vertex.color[2]);
                            ++count;
                        }
        }
        catch (const std::exception& error)
        {
            std::fprintf(stderr, "GrassField: unable to measure grass colour: %s\n", error.what());
        }
        m_coverColor = count ? sum / static_cast<float>(count) : glm::vec3(0.f);
    }
    if (glm::length(m_coverColor) <= 0.f) { if (cover.owner == this) cover = {}; return; }
    const float radius = GrassRadius();
    const float band = std::clamp(distanceFadeFraction, 0.f, .9f) * radius;
    const float scale = glm::length(glm::vec3(terrain->Owner->transform.GetWorldMatrix()[0]));
    // Upright blades shade each other and are seen edge-on, so a field looks
    // darker and duller than its blades' albedo on flat, sunlit ground. At
    // .8 the open ground past the blades measured 1.6x the meadow's
    // luminance in full sun (a bright band where the grass ends); .45, the
    // default of groundColorScale, is level with blades.
    const float luminance = glm::dot(m_coverColor, glm::vec3(.2126f, .7152f, .0722f));
    cover.color = glm::mix(m_coverColor, glm::vec3(luminance), .25f) *
        glm::max(groundColorScale, glm::vec3(0.f));
    cover.strength = std::clamp(groundTintStrength, 0.f, 1.f);
    cover.rootShade = std::clamp(groundRootShade, 0.f, 1.f);
    // The ground takes the cover's colour where the plants fade out.
    cover.fadeStart = (radius - std::max(band, std::max(.5f, distanceFadeWidth))) * scale;
    cover.fadeEnd = radius * scale;
    cover.layerMask = static_cast<uint32_t>(proceduralLayerMask);
    cover.owner = this;
    cover.publishedAt = now;
}

void GrassField::ClearTiles()
{
    if (Owner && Owner->GetScene())
        for (auto& entry : m_tiles)
            if (entry.second.object)
            {
                entry.second.object->enabled = false;
                Owner->GetScene()->RequestRemoveObject(entry.second.object);
            }
    if (Owner && Owner->GetScene())
        for (auto& tile : m_freeTiles)
            if (tile.object) Owner->GetScene()->RequestRemoveObject(tile.object);
    m_freeTiles.clear();
    m_tiles.clear();
    m_build.reset();
    m_hasGenerationSignature = false;
}

void GrassField::SuspendTiles()
{
    m_build.reset();
    for (auto& [key, tile] : m_tiles)
    {
        tile.object->enabled = false;
        tile.visibility = tile.appearance = 0.f;
        tile.mesh->SetRuntimeVisibility(0.f);
    }
}

void GrassField::LeaveSpatialRegion()
{
    if (retainDormantTiles) SuspendTiles();
    else ClearTiles();
    m_performance = {};
}

bool GrassField::EnsureAuthoredPreviewHidden()
{
    if (m_authoredPreviewHidden || !Owner) return false;
    bool changed = false;
    // Retire legacy preview objects and serialized generated tiles once.
    // Placements remain authored on the layer; tiles are regenerated as needed.
    for (auto* child : Owner->Children)
    {
        if (!child || (child->name != "Grass Preview" &&
            child->name.rfind("Grass Tile (", 0) != 0)) continue;
        if (child->enabled) { child->enabled = false; changed = true; }
        child->runtimeOnly = true;
        if (Owner->GetScene()) Owner->GetScene()->RequestRemoveObject(child);
    }
    m_authoredPreviewHidden = true;
    return changed;
}

bool GrassField::ResolveCachedReferences()
{
    if (!Owner)
    {
        m_cachedScene = nullptr;
        m_cachedViewer = nullptr;
        m_cachedTerrain = nullptr;
        m_cachedLayer = nullptr;
        m_cachedStructureRevision = 0;
        return false;
    }
    auto* scene = Owner->GetScene();
    if (!scene)
    {
        m_cachedScene = nullptr;
        m_cachedViewer = nullptr;
        m_cachedTerrain = nullptr;
        m_cachedLayer = nullptr;
        m_cachedStructureRevision = 0;
        return false;
    }
    const uint64_t structureRevision = scene->GetStructureRevision();
    const bool refreshPointers = m_cachedScene != scene ||
        m_cachedStructureRevision != structureRevision ||
        m_cachedViewerName != viewerObjectName ||
        ((m_cachedViewer == &scene->editorCamera) !=
            (useEditorCamera && !scene->HasStarted())) ||
        !m_cachedViewer || !m_cachedTerrain;
    m_cachedScene = scene;
    if (refreshPointers)
    {
        m_cachedLayer = Owner->GetComponent<Engine::Components::TerrainObjectLayer>();
        m_cachedViewer = useEditorCamera && !scene->HasStarted()
            ? &scene->editorCamera : Owner->FindObjectInSceneByName(viewerObjectName);
        m_cachedTerrain = Owner->GetComponentInParent<Engine::Components::Terrain>();
        m_cachedManager = m_cachedTerrain && m_cachedTerrain->Owner
            ? m_cachedTerrain->Owner->GetComponentInParent<Engine::Components::TerrainManager>() : nullptr;
        m_cachedViewerName = viewerObjectName;
        m_cachedStructureRevision = structureRevision;
        m_cachedViewerFrame = UINT64_MAX;
    }
    // While playing, follow the terrain's streaming viewer when it follows the
    // game camera (a PathCamera walking a trail): checked every call, as the
    // game camera can change without a structure change. The named viewer
    // stood still at the start and the walk had no grass (2026-11-27).
    // Once a frame: StreamingViewer searches the scene's cameras.
    if (scene->HasStarted() && m_cachedManager && m_cachedManager->viewerFollowsGameCamera &&
        m_cachedViewerFrame != scene->GetFrameIndex())
    {
        m_cachedViewerFrame = scene->GetFrameIndex();
        if (auto* viewer = m_cachedManager->StreamingViewer()) m_cachedViewer = viewer;
    }
    return m_cachedViewer && m_cachedTerrain;
}

void GrassField::RefreshField()
{
    auto* manager = m_cachedTerrain && m_cachedTerrain->Owner
        ? m_cachedTerrain->Owner->GetComponentInParent<Engine::Components::TerrainManager>() : nullptr;
    if (!manager)
    {
        m_field.reset();
        m_fieldTerrain = m_cachedTerrain;
        return;
    }
    const uint64_t revision = manager->GetTerrainFieldRevision();
    if (revision == m_fieldRevision && m_fieldTerrain == m_cachedTerrain) return;
    m_fieldRevision = revision;
    m_fieldTerrain = m_cachedTerrain;
    m_field = manager->EditedFieldFor(*m_cachedTerrain, m_fieldOriginX, m_fieldOriginZ);
}

float GrassField::SampleHeight(float x, float z, glm::vec3* normal) const
{
    if (const auto field = m_field)
    {
        // Volume edits reach this cell: the sculpted top surface (blades
        // stay off its steep faces, see SyncGpuBlades).
        if (const auto surface = field->SurfaceAt(m_fieldOriginX + x, m_fieldOriginZ + z))
        {
            if (normal) *normal = surface->normal;
            return surface->height;
        }
    }
    const auto* terrain = Owner
        ? Owner->GetComponentInParent<Engine::Components::Terrain>() : nullptr;
    if (!terrain || terrain->cellsX <= 0 || terrain->cellsY <= 0 ||
        terrain->cellWidth <= 0.f || terrain->cellDepth <= 0.f ||
        terrain->heights.size() != static_cast<size_t>(terrain->cellsX + 1) *
            static_cast<size_t>(terrain->cellsY + 1)) return 0.f;
    float height = 0.f;
    Engine::Components::SampleTerrainSurface(terrain->heights, terrain->cellsX,
        terrain->cellsY, terrain->cellWidth, terrain->cellDepth, x, z, height, normal);
    return height;
}

void GrassField::RefreshPlacementIndex()
{
    const auto* layer = Owner->GetComponent<Engine::Components::TerrainObjectLayer>();
    const auto revision = layer ? layer->GetConfigurationRevision() : 0;
    const auto* data = layer ? layer->placements.data() : nullptr;
    const auto count = layer ? layer->placements.size() : 0;
    if (layer == m_indexedLayer && revision == m_placementRevision &&
        data == m_placementData && count == m_placementCount &&
        tileSize == m_indexedTileSize) return;
    const auto started = Clock::now();
    m_placementTiles=layer ? &layer->GetPreparedTiles(std::max(1.f,tileSize)):nullptr;
    m_placementSignature=layer ? layer->GetPreparedSignature(std::max(1.f,tileSize)):HashOffset;
    if(layer && !layer->HasLoadedPreparedData()) m_performance.placementsScanned+=layer->placements.size();
    m_indexedLayer = layer;
    m_placementRevision = revision;
    m_placementData = data;
    m_placementCount = count;
    m_indexedTileSize = tileSize;
    m_performance.scanMs += std::chrono::duration<double, std::milli>(
        Clock::now() - started).count();
}

uint64_t GrassField::ComputeGenerationSignature() const
{
    uint64_t hash = m_placementSignature;
    for (const auto* path : {&shortMesh, &tallMesh, &shortMeshLod1,
            &shortMeshLod2, &tallMeshLod1, &tallMeshLod2})
        HashBytes(hash, path->data(), path->size());
    HashBytes(hash, accentMeshes.data(), accentMeshes.size());
    HashFloat(hash, accentPatchesPerSquareMeter);
    HashFloat(hash, accentDriftSize);
    HashBytes(hash, shrubMeshes.data(), shrubMeshes.size());
    HashFloat(hash, shrubPatchesPerSquareMeter);
    HashFloat(hash, shrubThicketSize);
    HashFloat(hash, shrubCoverage);
    HashBytes(hash, bushMeshes.data(), bushMeshes.size());
    HashFloat(hash, bushesPerSquareMeter);
    HashFloat(hash, bushClusterSize);
    HashFloat(hash, bushCoverage);
    HashFloat(hash, tileSize);
    HashFloat(hash, fineReachFraction);
    HashFloat(hash, gpuBlades ? 1.f : 0.f);
    HashFloat(hash, shortPatchesPerSquareMeter);
    HashFloat(hash, tallPatchesPerSquareMeter);
    HashFloat(hash, tallFieldDensity);
    HashFloat(hash, tallFieldSize);
    HashFloat(hash, tallFieldCoverage);
    HashFloat(hash, shortUnderTallShare);
    HashBytes(hash, &sheetLayers, sizeof(sheetLayers));
    if (sheetLayers > 0)
        for (const float value : {sheetTextureSize, sheetSpacing, sheetRootShade, shortBladeMaximum, tallBladeMaximum, sheetWarp})
            HashFloat(hash, value);
    HashBytes(hash, &seed, sizeof(seed));
    HashBytes(hash,&allowProceduralGeneration,sizeof(allowProceduralGeneration));
    HashBytes(hash,&proceduralLayerMask,sizeof(proceduralLayerMask));
    if (m_cachedTerrain)
    {
        const auto revision = m_cachedTerrain->GetConfigurationRevision();
        HashBytes(hash, &revision, sizeof(revision));
        HashBytes(hash, &m_cachedTerrain->cellsX, sizeof(m_cachedTerrain->cellsX));
        HashBytes(hash, &m_cachedTerrain->cellsY, sizeof(m_cachedTerrain->cellsY));
        HashFloat(hash, m_cachedTerrain->cellWidth);
        HashFloat(hash, m_cachedTerrain->cellDepth);
        // Tiles keep off the trails and follow the painted foliage: rebuild
        // when either changes.
        const uint64_t trails = TrailSignature();
        HashBytes(hash, &trails, sizeof(trails));
        // And off stitched stamps.
        const uint64_t stamps = growOnStamps ? 0 : StampSignature();
        HashBytes(hash, &stamps, sizeof(stamps));
        const uint64_t foliage = FoliageRevision();
        HashBytes(hash, &foliage, sizeof(foliage));
        HashBytes(hash, foliageLayer.data(), foliageLayer.size());
    }
    return hash;
}

uint64_t GrassField::FoliageRevision() const
{
    const auto* manager = m_cachedTerrain && m_cachedTerrain->Owner
        ? m_cachedTerrain->Owner->GetComponentInParent<Engine::Components::TerrainManager>() : nullptr;
    if (!manager) return 0;
    const auto cell = manager->CellOf(*m_cachedTerrain);
    return cell ? manager->GetFoliageRevision(*cell) : 0;
}

std::shared_ptr<const Engine::Components::TerrainStampFootprints> GrassField::StampFootprints() const
{
    const auto* manager = m_cachedTerrain && m_cachedTerrain->Owner
        ? m_cachedTerrain->Owner->GetComponentInParent<Engine::Components::TerrainManager>() : nullptr;
    const auto cell = manager ? manager->CellOf(*m_cachedTerrain) : std::nullopt;
    return cell ? manager->GetStampFootprints(*cell) : nullptr;
}

uint64_t GrassField::StampSignature() const
{
    const auto stamps = StampFootprints();
    return stamps ? stamps->Signature() : 0;
}

uint64_t GrassField::TrailSignature() const
{
    const auto* manager = m_cachedTerrain && m_cachedTerrain->Owner
        ? m_cachedTerrain->Owner->GetComponentInParent<Engine::Components::TerrainManager>() : nullptr;
    if (!manager) return 0;
    const auto trails = Engine::Components::TerrainTrailOverlay::Network(*manager);
    return trails->Empty() ? 0 : trails->Signature();
}

namespace
{
// Placement randomness: integer hashes only, so a candidate's numbers depend
// on nothing but its world column, the layer's seed and its index, on any
// compiler and any tile size (std distributions differ between libraries).
uint32_t Mix32(uint32_t h)
{
    h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;
    return h;
}

uint32_t HashKey(uint32_t seed, int a, int b, int c, uint32_t d)
{
    uint32_t h = Mix32(seed ^ 0x9e3779b9u);
    h = Mix32(h ^ static_cast<uint32_t>(a) * 0x85ebca6bu);
    h = Mix32(h ^ static_cast<uint32_t>(b) * 0xc2b2ae35u);
    h = Mix32(h ^ static_cast<uint32_t>(c) * 0x27d4eb2fu);
    return Mix32(h ^ d * 0x165667b1u);
}

struct HashRandom
{
    uint32_t state;
    float Next()
    {
        state = Mix32(state + 0x9e3779b9u);
        return static_cast<float>(state >> 8) * (1.f / 16777216.f);
    }
};

// Smooth value noise in [0.4, 1.6] (mean 1) over 6 m cells of world columns
// (wa, wb): bilinear between hashed corners, so a tile's edges agree.
float ClumpNoise(uint32_t seed, int group, int wa, int wb)
{
    constexpr int Period = 6;
    const auto floorDiv = [](int v) { constexpr int P = 6; return v >= 0 ? v / P : -((-v + P - 1) / P); };
    const int ca = floorDiv(wa), cb = floorDiv(wb);
    const float fa = float(wa - ca * Period) / Period, fb = float(wb - cb * Period) / Period;
    const auto corner = [&](int a, int b) {
        HashRandom r{HashKey(seed ^ 0x7a3c19u, group, a, b, 3u)};
        return r.Next();
    };
    const float ta = fa * fa * (3.f - 2.f * fa), tb = fb * fb * (3.f - 2.f * fb);
    const float v = (corner(ca, cb) * (1.f - ta) + corner(ca + 1, cb) * ta) * (1.f - tb) +
        (corner(ca, cb + 1) * (1.f - ta) + corner(ca + 1, cb + 1) * ta) * tb;
    return .4f + 1.2f * v;
}

// A surface normal counts as facing up (open ground) from here.
constexpr float UpFacing = .55f;
}

float GrassField::FoliageBaseline(const Engine::Components::Terrain& cell, const glm::vec3& local,
    const glm::vec3& normal) const
{
    // Ground cover grows on the ground its paint layers mark (at least half
    // their weight at the nearest vertex), on open ground facing up. Faces,
    // ceilings and overhangs grow only what is painted there.
    if (normal.y < UpFacing) return 0.f;
    const size_t layerCount = cell.layers.size();
    if (proceduralLayerMask == 0 || layerCount == 0 ||
        cell.weights.size() != cell.heights.size() * layerCount)
        return 1.f;
    const int col = std::clamp(static_cast<int>(std::lround(local.x / cell.cellWidth)), 0, cell.cellsX);
    const int row = std::clamp(static_cast<int>(std::lround(local.z / cell.cellDepth)), 0, cell.cellsY);
    const float* sample = &cell.weights[(static_cast<size_t>(row) * (cell.cellsX + 1) + col) * layerCount];
    float weight = 0.f;
    for (size_t layer = 0; layer < layerCount && layer < 31; ++layer)
        if (proceduralLayerMask & (1 << layer)) weight += sample[layer];
    return weight >= .5f ? 1.f : 0.f;
}

std::string GrassField::FoliageLayerName() const
{
    if (!foliageLayer.empty()) return foliageLayer;
    const auto* layer = Owner ? Owner->GetComponent<Engine::Components::TerrainObjectLayer>() : nullptr;
    return layer ? layer->layerName : std::string{};
}

std::vector<Engine::Components::TerrainObjectLayer::Placement> GrassField::GenerateTileForTesting(int x, int z)
{
    std::vector<Placement> placements;
    m_cachedTerrain = Owner ? Owner->GetComponentInParent<Engine::Components::Terrain>() : nullptr;
    m_cachedLayer = Owner ? Owner->GetComponent<Engine::Components::TerrainObjectLayer>() : nullptr;
    if (!m_cachedTerrain) return placements;
    RefreshField();
    GenerateTile({x, z}, placements);
    return placements;
}

void GrassField::GenerateTile(Tile tile, std::vector<Placement>& out)
{
    using Engine::Components::TerrainFoliageCell;
    const auto& terrain = *m_cachedTerrain;
    const float span = std::max(1.f, tileSize);
    const float width = terrain.cellsX * terrain.cellWidth;
    const float depth = terrain.cellsY * terrain.cellDepth;
    const float x0 = tile.first * span, z0 = tile.second * span;
    const float x1 = std::min(x0 + span, width), z1 = std::min(z0 + span, depth);
    if (x1 <= x0 || z1 <= z0) return;

    // The cell's corner in the manager's space: world columns, the layer's
    // noise (thickets, drifts, fields) and trails are all keyed there, so
    // every cell grows its own pattern and it continues across cells.
    const auto* manager = terrain.Owner
        ? terrain.Owner->GetComponentInParent<Engine::Components::TerrainManager>() : nullptr;
    const glm::vec3 origin = manager && manager->Owner
        ? glm::vec3(glm::inverse(manager->Owner->transform.GetWorldMatrix()) *
            terrain.Owner->transform.GetWorldMatrix()[3])
        : glm::vec3(terrain.Owner->transform.GetWorldMatrix()[3]);
    const glm::ivec3 column0(static_cast<int>(std::lround(origin.x)), static_cast<int>(std::lround(origin.y)),
        static_cast<int>(std::lround(origin.z)));
    auto paths = manager ? Engine::Components::TerrainTrailOverlay::Network(*manager) : nullptr;
    if (paths && paths->Empty()) paths = nullptr;
    // Stitched stamps (roads, slabs): nothing grows under them unless asked.
    auto stamps = growOnStamps ? nullptr : StampFootprints();
    if (stamps && stamps->Empty()) stamps = nullptr;

    // Painted density (3D) over the baseline.
    std::shared_ptr<const TerrainFoliageCell> foliage;
    if (manager)
        if (const auto cell = manager->CellOf(terrain)) foliage = manager->GetFoliage(*cell);
    const TerrainFoliageCell::Layer* painted = foliage ? foliage->Find(FoliageLayerName()) : nullptr;
    const auto density = [&](const glm::vec3& p, const glm::vec3& n) {
        return TerrainFoliageCell::Sample(painted, p,
            [&](const glm::vec3& q) { return FoliageBaseline(terrain, q, n); });
    };

    // The cell's height range: where surfaces are searched, the same for
    // every tile (so the search, and the plants it finds, do not depend on
    // the tile size), on a whole-metre lattice.
    float low = std::numeric_limits<float>::max(), high = std::numeric_limits<float>::lowest();
    for (const float h : terrain.heights) { low = std::min(low, h); high = std::max(high, h); }
    if (low > high) return;
    low = std::floor(low); high = std::ceil(high);
    // Volume edits (arches, overhangs, caves) reach past the heights.
    constexpr float Reach = 24.f;
    // Surfaces in 3D where the cell's field has edits (overhangs, arches,
    // caves: faces and ceilings). Elsewhere the ground is the height field,
    // one surface over each point, steep or not, which the vertical columns
    // cover. Painting never switches a tile between the two, so it changes
    // only the plants it reaches.
    const bool volume = static_cast<bool>(m_field);
    const glm::vec3 fieldOrigin(m_fieldOriginX, 0.f, m_fieldOriginZ);
    const auto groundDensity = [&](const glm::vec3& p) {
        if (m_field) return m_field->Density(p + fieldOrigin);
        return SampleHeight(p.x, p.z) - p.y;
    };
    const auto groundNormal = [&](const glm::vec3& p) {
        if (m_field) return m_field->Normal(p + fieldOrigin);
        glm::vec3 n(0.f, 1.f, 0.f);
        SampleHeight(p.x, p.z, &n);
        return n;
    };
    struct Hit
    {
        glm::vec3 position, normal;
        int key;
    };
    // A point from a ray's axis coordinate t and its two other coordinates.
    const auto pointOn = [](int axis, float a, float b, float t) {
        return axis == 0 ? glm::vec3(t, a, b) : axis == 1 ? glm::vec3(a, t, b) : glm::vec3(a, b, t);
    };
    // Crossings along a column's centre line, marched once per column and
    // shared by all of its candidates and groups.
    std::map<std::tuple<int, int, int, int>, std::vector<float>> crossings;
    const auto columnCrossings = [&](int axis, int ca, int cb, float from, float to) -> const std::vector<float>& {
        auto [entry, added] = crossings.try_emplace({axis, ca, cb, static_cast<int>(std::floor(from))});
        if (!added) return entry->second;
        // Through air or rock the density is about the distance to the
        // surface, so the march strides half of it (at least half a metre);
        // each crossing it brackets is found by bisection, so where the
        // march started does not change where crossings are.
        const auto at = [&](float t) { return groundDensity(pointOn(axis, ca + .5f, cb + .5f, t)); };
        float t = from, previous = at(t);
        while (t < to)
        {
            const float next = std::min(to, t + std::max(.5f, .5f * std::abs(previous)));
            const float value = at(next);
            if ((previous > 0.f) != (value > 0.f))
            {
                float lo = t, hi = next;
                const bool loInside = previous > 0.f;
                for (int i = 0; i < 12; ++i)
                {
                    const float mid = .5f * (lo + hi);
                    if ((at(mid) > 0.f) == loInside) lo = mid; else hi = mid;
                }
                entry->second.push_back(.5f * (lo + hi));
            }
            t = next;
            previous = value;
        }
        return entry->second;
    };
    // The surfaces a candidate's ray meets near its column's crossings, each
    // facing mostly along the ray's axis (every surface point belongs to one
    // axis, so none is counted twice) and inside [from, to).
    std::vector<Hit> hits;
    const auto findHits = [&](int axis, float a, float b, int ca, int cb, float from, float to) {
        hits.clear();
        // The column is marched a little past [from, to): a candidate's own
        // crossing may lie inside while its column's lies just outside.
        for (const float centre : columnCrossings(axis, ca, cb, from - 2.f, to + 2.f))
        {
            // The sign change nearest this crossing (thin rock has two close
            // together: each column crossing finds its own).
            constexpr float Bracket = 1.f, Fine = .125f;
            float best = std::numeric_limits<float>::max(), bestLow = 0.f;
            bool bestInside = false;
            float previous = groundDensity(pointOn(axis, a, b, centre - Bracket));
            for (float t = centre - Bracket + Fine; t <= centre + Bracket + 1e-3f; t += Fine)
            {
                const float value = groundDensity(pointOn(axis, a, b, t));
                if ((previous > 0.f) != (value > 0.f) && std::abs(t - Fine * .5f - centre) < best)
                {
                    best = std::abs(t - Fine * .5f - centre);
                    bestLow = t - Fine;
                    bestInside = previous > 0.f;
                }
                previous = value;
            }
            if (best == std::numeric_limits<float>::max()) continue;
            float lo = bestLow, hi = bestLow + Fine;
            for (int i = 0; i < 16; ++i)
            {
                const float mid = .5f * (lo + hi);
                if ((groundDensity(pointOn(axis, a, b, mid)) > 0.f) == bestInside) lo = mid; else hi = mid;
            }
            const float at = .5f * (lo + hi);
            if (at < from || at >= to) continue;
            const glm::vec3 position = pointOn(axis, a, b, at);
            const glm::vec3 normal = groundNormal(position);
            const glm::vec3 magnitude = glm::abs(normal);
            const float own = magnitude[axis];
            // Each surface point belongs to the axis its normal faces most.
            if (own < magnitude[(axis + 1) % 3] || own < magnitude[(axis + 2) % 3]) continue;
            // Two column crossings may still meet one surface: keep it once.
            bool seen = false;
            for (const auto& hit : hits) seen = seen || glm::distance(hit.position, position) < 1e-3f;
            if (!seen) hits.push_back({position, normal, static_cast<int>(std::floor(at * 4.f))});
        }
    };
    // Height range the side (x and z) columns search: the cell's.
    const float surfaceLow = low - Reach, surfaceHigh = high + Reach;

    const float worldX = origin.x, worldZ = origin.z;
    const size_t accentCount = m_accentSpecies, shrubCount = m_shrubSpecies, bushCount = m_bushSpecies;
    const bool thickets = shrubCount && shrubPatchesPerSquareMeter > 0.f;
    const bool bushClusters = bushCount && bushesPerSquareMeter > 0.f;
    const bool tallFields = tallFieldDensity > 0.f;
    // Candidates per world column of 1 m (projected along the ray's axis),
    // `rate` per square metre on average; each is kept where the density
    // allows and its group's own pattern says so (make returns false).
    const auto scatter = [&](int group, float rate, float margin, auto&& make)
    {
        if (rate <= 0.f) return;
        const int axes[3] = {1, 0, 2};
        for (int pass = 0; pass < (volume ? 3 : 1); ++pass)
        {
            const int axis = axes[pass];
            // Column ranges in the two other axes (cell space) and the ray's.
            int a0, a1, b0, b1, worldA, worldB;
            float from, to;
            if (axis == 1)
            {
                a0 = static_cast<int>(std::floor(x0)); a1 = static_cast<int>(std::ceil(x1));
                b0 = static_cast<int>(std::floor(z0)); b1 = static_cast<int>(std::ceil(z1));
                from = low - Reach; to = high + Reach; worldA = column0.x; worldB = column0.z;
            }
            else if (axis == 0)
            {
                a0 = static_cast<int>(surfaceLow); a1 = static_cast<int>(surfaceHigh);
                b0 = static_cast<int>(std::floor(z0)); b1 = static_cast<int>(std::ceil(z1));
                from = x0; to = x1; worldA = column0.y; worldB = column0.z;
            }
            else
            {
                a0 = static_cast<int>(std::floor(x0)); a1 = static_cast<int>(std::ceil(x1));
                b0 = static_cast<int>(surfaceLow); b1 = static_cast<int>(surfaceHigh);
                from = z0; to = z1; worldA = column0.x; worldB = column0.y;
            }
            for (int cb = b0; cb < b1; ++cb)
                for (int ca = a0; ca < a1; ++ca)
                {
                    const int wa = worldA + ca, wb = worldB + cb;
                    HashRandom count{HashKey(static_cast<uint32_t>(seed), group * 4 + axis, wa, wb, 0u)};
                    // One candidate per metre column at a low rate reads as a
                    // lattice of dots from afar (far grass on hillsides, user,
                    // 2026-11-27): a smooth 6 m noise clumps the rate (mean 1)
                    // so the sparse scatters fall in patches, as meadows do.
                    const int candidates = static_cast<int>(rate * ClumpNoise(seed, group, wa, wb) + count.Next());
                    for (int j = 0; j < candidates; ++j)
                    {
                        const uint32_t key = HashKey(static_cast<uint32_t>(seed) ^ 0x51ed27u, group * 4 + axis,
                            wa, wb, static_cast<uint32_t>(j) + 1u);
                        HashRandom candidate{key};
                        const float a = ca + candidate.Next(), b = cb + candidate.Next();
                        if (!volume)
                        {
                            // Height field: the one surface over (a, b).
                            glm::vec3 normal(0.f, 1.f, 0.f);
                            const float y = SampleHeight(a, b, &normal);
                            hits.assign(1, Hit{{a, y, b}, normal, static_cast<int>(std::floor(y))});
                        }
                        else
                            findHits(axis, a, b, ca, cb, from, to);
                        for (const auto& hit : hits)
                        {
                            const glm::vec3& p = hit.position;
                            if (p.x < x0 || p.x >= x1 || p.z < z0 || p.z >= z1) continue;
                            if (p.x < margin || p.z < margin || p.x > width - margin || p.z > depth - margin) continue;
                            HashRandom random{HashKey(key, hit.key, axis, group, 7u)};
                            if (random.Next() >= density(p, hit.normal)) continue;
                            if (paths && paths->Share(worldX + p.x, worldZ + p.z) > .45f) continue;
                            if (stamps && stamps->Covers(origin + p)) continue;
                            Placement placement;
                            placement.position = p;
                            placement.normal = hit.normal;
                            if (!make(placement, random, hit.normal.y >= UpFacing)) continue;
                            placement.id = (static_cast<uint64_t>(key) << 32 | random.state) | 1ull;
                            out.push_back(std::move(placement));
                        }
                    }
                }
        }
    };
    // Grass thins under shrub thickets and bush clusters (keyed in the
    // manager's space, so they continue across tiles and cells).
    const auto thinned = [&](const Placement& p, HashRandom& random) {
        const float x = worldX + p.position.x, z = worldZ + p.position.z;
        if (thickets && random.Next() < .4f * ShrubThicket(x, z)) return true;
        if (bushClusters && random.Next() < .5f * BushCluster(x, z)) return true;
        return false;
    };
    const auto grass = [&](const std::string& asset, bool thinInFields, bool inField) {
        return [&, thinInFields, inField](Placement& p, HashRandom& random, bool) {
            if (thinned(p, random)) return false;
            const float x = worldX + p.position.x, z = worldZ + p.position.z;
            if (thinInFields && tallFields && random.Next() < (1.f - shortUnderTallShare) * TallField(x, z))
                return false;
            if (inField && random.Next() >= TallField(x, z)) return false;
            p.asset = asset;
            p.yawDegrees = random.Next() * 360.f;
            p.scale = .8f + .4f * random.Next();
            return true;
        };
    };
    // Blade mode: the fine grass is generated on the GPU (GrassBlades).
    if (!gpuBlades)
    {
        scatter(0, shortPatchesPerSquareMeter, .3f, grass(shortMesh, true, false));
        scatter(1, tallPatchesPerSquareMeter, .3f, grass(tallMesh, false, false));
        if (tallFields) scatter(2, tallFieldDensity, .3f, grass(tallMesh, false, true));
    }
    // Accents grow in drifts: each world square of accentDriftSize favours
    // one species and has its own richness (some stay bare), so flowers
    // gather in patches. Richness is uniform in [-.3, 1.5]: the candidate
    // rate is 1.8 times the density to make up for it.
    if (accentCount && accentPatchesPerSquareMeter > 0.f)
    {
        const float drift = std::max(1.f, accentDriftSize);
        scatter(3, accentPatchesPerSquareMeter * 1.8f, .3f, [&](Placement& p, HashRandom& random, bool) {
            const float x = worldX + p.position.x, z = worldZ + p.position.z;
            const uint32_t cell = TileSeed(seed ^ 0x2c1b3c6d, static_cast<int>(std::floor(x / drift)),
                static_cast<int>(std::floor(z / drift)));
            const float richness = static_cast<float>(cell & 1023u) / 1023.f * 1.8f - .3f;
            if (random.Next() >= richness) return false;
            const float pick = random.Next();
            const size_t favoured = (cell >> 10u) % accentCount;
            const size_t species = pick < .7f ? favoured :
                std::min(accentCount - 1, static_cast<size_t>((pick - .7f) / .3f * accentCount));
            p.asset = m_speciesAssets[2 + species];
            p.yawDegrees = random.Next() * 360.f;
            p.scale = .85f + .3f * random.Next();
            return true;
        });
    }
    // Woody plants on open ground grow mostly upright (a conforming layer
    // already keeps them upright and shears only the base) and sit a little
    // into the surface so no gap shows under their lowest leaves.
    const auto settle = [&](Placement& p, bool up, float upright, float sink) {
        const glm::vec3 surface = p.normal;
        if (up && (!m_cachedLayer || !m_cachedLayer->conformToGround))
            p.normal = glm::normalize(glm::mix(p.normal, glm::vec3(0.f, 1.f, 0.f), upright));
        p.position -= surface * (sink * p.scale);
    };
    // Shrubs gather in thickets; each thicket square favours one species and
    // density rises from its rim to its heart.
    if (thickets)
    {
        const float thicket = std::max(1.f, shrubThicketSize);
        scatter(4, shrubPatchesPerSquareMeter, .5f, [&](Placement& p, HashRandom& random, bool up) {
            const float x = worldX + p.position.x, z = worldZ + p.position.z;
            if (random.Next() >= ShrubThicket(x, z)) return false;
            const float pick = random.Next();
            const uint32_t cell = TileSeed(seed ^ 0x6b43a9b5, static_cast<int>(std::floor(x / thicket)),
                static_cast<int>(std::floor(z / thicket)));
            const size_t favoured = cell % shrubCount;
            const size_t species = pick < .75f ? favoured :
                std::min(shrubCount - 1, static_cast<size_t>((pick - .75f) / .25f * shrubCount));
            p.asset = m_speciesAssets[2 + accentCount + species];
            p.yawDegrees = random.Next() * 360.f;
            p.scale = .7f + .6f * random.Next();
            settle(p, up, .6f, .03f);
            return true;
        });
    }
    // Bushes: loose clusters plus a few scattered singles; each cluster
    // square favours one species.
    if (bushClusters)
    {
        const float cluster = std::max(1.f, bushClusterSize);
        scatter(5, bushesPerSquareMeter, .8f, [&](Placement& p, HashRandom& random, bool up) {
            const float x = worldX + p.position.x, z = worldZ + p.position.z;
            if (random.Next() >= .08f + .92f * BushCluster(x, z)) return false;
            const float pick = random.Next();
            const uint32_t cell = TileSeed(seed ^ 0x3a8f05c5, static_cast<int>(std::floor(x / cluster)),
                static_cast<int>(std::floor(z / cluster)));
            const size_t favoured = cell % bushCount;
            const size_t species = pick < .7f ? favoured :
                std::min(bushCount - 1, static_cast<size_t>((pick - .7f) / .3f * bushCount));
            p.asset = m_speciesAssets[2 + accentCount + shrubCount + species];
            p.yawDegrees = random.Next() * 360.f;
            p.scale = .75f + .5f * random.Next();
            settle(p, up, .8f, .05f);
            return true;
        });
    }
}

void GrassField::BeginBuild(Tile tile, int lod, uint64_t signature)
{
    m_build.emplace();
    auto& job = *m_build;
    job.tile = tile;
    job.lod = lod;
    job.signature = signature;
    const size_t speciesCount = std::max<size_t>(2, m_speciesAssets.size());
    job.speciesCounts.assign(speciesCount, 0);
    if (m_placementCount && m_placementTiles)
    {
        const auto found=m_placementTiles->find(tile);
        if(found!=m_placementTiles->end())
        {
            const auto& prepared=found->second;
            // Prepared transforms are tile-relative in x/z only; the tile
            // object also sits at its ground height (TileState::originHeight).
            const float span=std::max(1.f,tileSize);
            const auto tileState=m_tiles.find(tile);
            const float originHeight=tileState!=m_tiles.end() ? tileState->second.originHeight
                : SampleHeight((tile.first+.5f)*span,(tile.second+.5f)*span);
            std::vector<glm::mat4> transforms;
            std::vector<uint64_t> placementIds;
            size_t placementCount=0;
            for (const auto& [asset, records] : prepared.groups)
                placementCount += records.size();
            transforms.reserve(placementCount);
            placementIds.reserve(placementCount);
            // Group instances by species so each source vertex range is drawn once.
            for(size_t species=0;species<speciesCount;++species)
                for(const auto& [asset,records]:prepared.groups) if(SpeciesOf(asset)==species)
                for(const auto& record:records)
                {
                    glm::mat4 transform(1.f);
                    for (int row = 0; row < 3; ++row)
                    {
                        transform[0][row] = record.transform.rows[row].x;
                        transform[1][row] = record.transform.rows[row].y;
                        transform[2][row] = record.transform.rows[row].z;
                        transform[3][row] = record.transform.rows[row].w;
                    }
                    transform[3][1] -= originHeight;
                    transforms.push_back(transform);
                    placementIds.push_back(m_cachedLayer->placements[record.index].id);
                    ++job.speciesCounts[species];
                }
            job.instanceLayer.SetPlacements(std::move(transforms),
                std::move(placementIds));
            const float radius=glm::length(glm::max(glm::abs(m_sourceMinimum),glm::abs(m_sourceMaximum)))*prepared.maximumScale;
            const glm::vec3 origin(0.f,originHeight,0.f);
            job.minimum=prepared.minimum-origin-glm::vec3(radius); job.maximum=prepared.maximum-origin+glm::vec3(radius);
        }
        job.totalCount=uint32_t(job.instanceLayer.Size()); job.placement=job.totalCount; job.prepared=true;
        uint64_t identity=HashOffset;
        for(auto* owner=Owner;owner;owner=owner->Parent) HashBytes(identity,owner->name.data(),owner->name.size());
        HashBytes(identity,&tile.first,sizeof(tile.first)); HashBytes(identity,&tile.second,sizeof(tile.second));
        job.instanceLayer.GetInstanceData()->stableId=identity;
        return;
    }
    else
        GenerateTile(tile, job.placements);
    job.totalCount=uint32_t(job.placements.size());
    // Procedural opt-in data still needs preparation; saved layers use baked records.
    // Group instances by species so each source vertex range is drawn once.
    std::stable_sort(job.placements.begin(), job.placements.end(),
        [&](const Placement& a, const Placement& b) { return SpeciesOf(a.asset) < SpeciesOf(b.asset); });
    for (const auto& p : job.placements) ++job.speciesCounts[SpeciesOf(p.asset)];
    job.instanceLayer.Reserve(job.placements.size());
}

bool GrassField::AdvanceBuild(Clock::time_point deadline)
{
    auto& job = *m_build;
    const auto generated = Clock::now();
    const float span = std::max(1.f, tileSize);
    // Placements are relative to the tile object, which sits at the tile's
    // ground height (TileState::originHeight).
    const auto tileState = m_tiles.find(job.tile);
    const float originHeight = tileState != m_tiles.end() ? tileState->second.originHeight
        : SampleHeight((job.tile.first + .5f) * span, (job.tile.second + .5f) * span);
    while (!job.prepared && job.placement < job.placements.size())
    {
        const size_t placementIndex = job.placement++;
        const auto& p = job.placements[placementIndex];
        // Plants off open ground (faces, ceilings) stand out of their surface;
        // a conforming layer would turn them upright.
        glm::mat4 transform = m_cachedLayer && p.normal.y >= .55f
            ? m_cachedLayer->PlacementTransform(p)
            : glm::translate(glm::mat4(1.f), p.position) *
                glm::mat4_cast(Engine::Components::TerrainObjectLayer::SurfaceRotation(p.normal, p.yawDegrees)) *
                glm::scale(glm::mat4(1.f), glm::vec3(p.scale));
        transform[3] -= glm::vec4(job.tile.first * span, originHeight, job.tile.second * span, 0.f);
        // Generated plants carry an id from their world column (the same in
        // any tile); others are numbered in the tile.
        uint64_t placementId = p.id;
        if (!placementId)
        {
            placementId = HashOffset;
            HashBytes(placementId, &seed, sizeof(seed));
            HashBytes(placementId, &job.tile.first, sizeof(job.tile.first));
            HashBytes(placementId, &job.tile.second, sizeof(job.tile.second));
            HashBytes(placementId, &placementIndex, sizeof(placementIndex));
        }
        if (!placementId) placementId = 1;
        p.id = placementId;
        job.instanceLayer.AddPlacement(transform, placementId);
        // Eight bounding corners per placement, independent of blade complexity.
        for (int corner = 0; corner < 8; ++corner)
        {
            const glm::vec3 point{corner & 1 ? m_sourceMaximum.x : m_sourceMinimum.x,
                corner & 2 ? m_sourceMaximum.y : m_sourceMinimum.y,
                corner & 4 ? m_sourceMaximum.z : m_sourceMinimum.z};
            const glm::vec3 position = glm::vec3(transform * glm::vec4(point, 1.f));
            if (job.placement == 1 && corner == 0) job.minimum = job.maximum = position;
            else { job.minimum = glm::min(job.minimum, position);
                job.maximum = glm::max(job.maximum, position); }
        }
        if (job.placement % 16 == 0 && Clock::now() >= deadline)
        {
            m_performance.generationMs += std::chrono::duration<double, std::milli>(
                Clock::now() - generated).count();
            return false;
        }
    }
    m_performance.generationMs += std::chrono::duration<double, std::milli>(
        Clock::now() - generated).count();
    // Defer publication if preparation consumed the frame's budget.
    if (Clock::now() >= deadline) return false;
    auto& tile = m_tiles.at(job.tile);
    using Mesh = Engine::Components::Mesh;
    // Register in the persistent GPU pool on first render. Custom shader
    // fallbacks create native slices lazily; normal draws have no duplicate upload.
    // All LODs reuse these placement buffers. A distance change only selects
    // another shared source range; it never schedules generation or an upload.
    for (int lod = 0; lod < static_cast<int>(m_sourceMeshes.size()); ++lod)
    {
        auto geometry = std::make_unique<Mesh>();
        std::vector<Mesh::InstanceRange> ranges;
        uint32_t firstVertex = 0, firstInstance = 0;
        for (size_t species = 0; species < m_speciesVertices.size(); ++species)
        {
            const auto vertexCount = static_cast<uint32_t>(m_speciesVertices[species][lod]->size());
            const uint32_t instanceCount = species < job.speciesCounts.size() ? job.speciesCounts[species] : 0;
            // Species order: short, tall, accents, then shrubs and bushes.
            // Shrubs and bushes keep their full reach and are not thinned:
            // they are large enough that a plant growing back in at mid
            // range reads as it rising out of the ground.
            const bool fine = species < 2 + m_accentSpecies;
            ranges.push_back({firstVertex, vertexCount, firstInstance, instanceCount,
                fine ? std::clamp(fineReachFraction, .05f, 1.f) : 1.f, fine});
            firstVertex += vertexCount;
            firstInstance += instanceCount;
        }
        geometry->SetInstancedGeometry(m_sourceMeshes[lod],
            job.instanceLayer.GetInstanceData(), std::move(ranges),
            job.minimum, job.maximum);
        tile.mesh->StoreRuntimeLod(lod, std::move(geometry));
    }
    ++m_performance.tilesBuilt;
    m_build.reset();
    return true;
}

std::unique_ptr<Engine::Components::Mesh> GrassField::BuildSheets(Tile tile, float originHeight) const
{
    using Engine::Components::TerrainFoliageCell;
    // The sheet material's alphaCutoff (tools/generate_grass_sheet.py).
    constexpr float SheetCutoff = .1f;
    const auto& terrain = *m_cachedTerrain;
    const float span = std::max(1.f, tileSize);
    const float x0 = tile.first * span, z0 = tile.second * span;
    const float sizeX = std::min(span, terrain.cellsX * terrain.cellWidth - x0);
    const float sizeZ = std::min(span, terrain.cellsY * terrain.cellDepth - z0);
    const int columns = std::max(1, int(std::lround(sizeX / std::max(.5f, sheetSpacing))));
    const int rows = std::max(1, int(std::lround(sizeZ / std::max(.5f, sheetSpacing))));
    const auto* manager = terrain.Owner
        ? terrain.Owner->GetComponentInParent<Engine::Components::TerrainManager>() : nullptr;
    const glm::vec3 corner = manager && manager->Owner
        ? glm::vec3(glm::inverse(manager->Owner->transform.GetWorldMatrix()) * terrain.Owner->transform.GetWorldMatrix()[3])
        : glm::vec3(terrain.Owner->transform.GetWorldMatrix()[3]);
    const auto paths = manager ? Engine::Components::TerrainTrailOverlay::Network(*manager) : nullptr;
    const auto stamps = growOnStamps ? nullptr : StampFootprints();
    const auto cell = manager ? manager->CellOf(terrain) : std::nullopt;
    const auto foliage = cell ? manager->GetFoliage(*cell) : nullptr;
    const auto* painted = foliage ? foliage->Find(FoliageLayerName()) : nullptr;
    const float tallest = std::max({tallBladeMaximum, shortBladeMaximum, .02f});
    const float repeat = std::max(.5f, sheetTextureSize);

    // Ground, and how high the grass stands on it.
    struct Point { glm::vec3 ground, normal; glm::vec2 uv; float cover, height; };
    std::vector<Point> points;
    points.reserve(size_t(columns + 1) * (rows + 1));
    for (int row = 0; row <= rows; ++row)
        for (int column = 0; column <= columns; ++column)
        {
            Point point;
            const float x = x0 + sizeX * column / columns, z = z0 + sizeZ * row / rows;
            point.normal = {0.f, 1.f, 0.f};
            point.ground = {x, SampleHeight(x, z, &point.normal), z};
            point.cover = TerrainFoliageCell::Sample(painted, point.ground,
                [&](const glm::vec3& at) { return FoliageBaseline(terrain, at, point.normal); });
            if (paths && !paths->Empty())
                point.cover *= 1.f - std::min(1.f, paths->Share(corner.x + x, corner.z + z) / .9f);
            if (stamps && !stamps->Empty() && stamps->Covers(corner + point.ground)) point.cover = 0.f;
            point.cover = std::clamp(point.cover, 0.f, 1.f);
            // The GPU blades' fields (SyncGpuBlades): tall patches and low sward alike.
            const float field = tallFieldDensity > 0.f ? TallField(x, z) : 0.f;
            point.height = glm::mix(shortBladeMaximum, tallest, field) * point.cover;
            // Waves out of step with the repeat bend the picture, so its copies do not line up.
            const float wx = corner.x + x, wz = corner.z + z;
            point.uv = glm::vec2(wx + sheetWarp * (std::sin(wz * .043f) + .6f * std::sin(wx * .071f + wz * .029f + 1.7f)),
                wz + sheetWarp * (std::sin(wx * .037f + 4.1f) + .6f * std::sin(wz * .067f - wx * .031f))) / repeat;
            points.push_back(point);
        }

    std::vector<Engine::Components::Mesh::Vertex> vertices;
    std::vector<uint32_t> indices;
    const int layers = std::clamp(sheetLayers, 1, 12);
    // Top first: what it covers the lower sheets need not shade.
    for (int layer = layers - 1; layer >= 0; --layer)
    {
        const float level = (layer + .5f) / layers;
        const float shade = glm::mix(sheetRootShade, 1.f, level);
        const auto base = uint32_t(vertices.size());
        for (const Point& point : points)
        {
            Engine::Components::Mesh::Vertex vertex{};
            const float rise = level * point.height;
            const glm::vec3 position = point.ground + glm::vec3(-x0, rise - originHeight, -z0);
            for (int axis = 0; axis < 3; ++axis)
            {
                vertex.pos[axis] = position[axis];
                vertex.normal[axis] = point.normal[axis];
                vertex.color[axis] = shade;
            }
            vertex.color[3] = std::min(1.f, SheetCutoff / level) * point.cover;
            vertex.tangent[0] = 1.f; vertex.tangent[3] = 1.f;
            vertex.uv[0] = vertex.uvChannels[0][0] = point.uv.x; vertex.uv[1] = vertex.uvChannels[0][1] = point.uv.y;
            vertex.uv1[0] = vertex.uvChannels[1][0] = rise;
            vertices.push_back(vertex);
        }
        for (int row = 0; row < rows; ++row)
            for (int column = 0; column < columns; ++column)
            {
                const uint32_t a = uint32_t(row * (columns + 1) + column), b = a + 1, c = a + columns + 1, d = c + 1;
                if (points[a].cover + points[b].cover + points[c].cover + points[d].cover <= 0.f) continue;
                for (const uint32_t index : {a, c, b, b, c, d}) indices.push_back(base + index);
            }
    }
    auto mesh = std::make_unique<Engine::Components::Mesh>();
    // Without grass the empty mesh is stored, so the tile is not built again.
    if (!indices.empty() && mesh->SetIndexedGeometry(std::move(vertices), std::move(indices)) && m_loadedFactory)
        mesh->CreateBuffer(m_loadedFactory);
    return mesh;
}

bool GrassField::ActivateTileLod(TileState& tile, int lod)
{
    // ENGINE_GRASS_LOD_FADE_SECONDS overrides the tile LOD cross-fade (A/B runs).
    static const float fadeOverride = [] {
        const char* value = std::getenv("ENGINE_GRASS_LOD_FADE_SECONDS");
        return value ? static_cast<float>(std::atof(value)) : -1.f; }();
    if (!tile.mesh->BeginRuntimeLodTransition(lod, std::max(0.f, fadeOverride >= 0.f ? fadeOverride : fadeDuration)))
        return false;
    tile.object->enabled = tile.mesh->GetVertexCount() > 0;
    ++m_performance.lodSwitches;
    return true;
}

bool GrassField::Refresh()
{
    const auto started = Clock::now();
    const float elapsed = m_lastRefresh.time_since_epoch().count()
        ? std::chrono::duration<float>(started - m_lastRefresh).count() : 0.f;
    m_lastRefresh = started;
    m_performance = {};
    if (!Owner || !Owner->GetScene()) return false;
    auto& scene = *Owner->GetScene();
    // Grass statistics and the shared tile-work budget (GrassStats) only
    // apply to drawn scenes; headless scenes never reset them.
    auto* stats = Engine::Rendering::RenderSystem::Find(scene)
        ? &Engine::Grass::GrassStats::For(scene) : nullptr;
    auto phaseStarted = started;
    const auto checkpoint = [&](double& milliseconds) {
        const auto now = Clock::now();
        milliseconds += std::chrono::duration<double, std::milli>(now-phaseStarted).count();
        phaseStarted = now;
    };
    const auto publish = [&] {
        checkpoint(m_performance.otherMs);
        m_performance.totalMs = std::chrono::duration<double, std::milli>(phaseStarted-started).count();
        if (stats) stats->Add(m_performance);
    };
    const float delta = std::clamp(scene.HasStarted() ? scene.GetDeltaTime() : elapsed, 0.f, .1f);
    bool changed = EnsureAuthoredPreviewHidden();
    PublishGroundCover();
    const bool referencesReady = ResolveCachedReferences();
    checkpoint(m_performance.referencesMs);
    if (!referencesReady) { publish(); return changed; }
    RefreshField();
    if (gpuBlades) SyncGpuBlades();
    // The renderer cannot draw blades (GrassBlades::Update): mesh grass again.
    if (gpuBlades && !GrassBlades::Enabled())
    {
        gpuBlades = false;
        ReleaseGpuBlades();
        MarkConfigurationDirty();
    }
    const glm::vec3 local = glm::vec3(glm::inverse(
        m_cachedTerrain->Owner->transform.GetWorldMatrix()) *
        glm::vec4(m_cachedViewer->transform.GetWorldPosition(), 1.f));
    const auto* layer = m_cachedLayer;
    const float span = std::max(1.f, tileSize);
    const float radius = (layer ? std::max(1.f, layer->viewDistance) : std::max(2.f, visibleRadius)) *
        OuterRadiusScale();
    const float terrainWidth = m_cachedTerrain->cellsX * m_cachedTerrain->cellWidth;
    const float terrainDepth = m_cachedTerrain->cellsY * m_cachedTerrain->cellDepth;
    const float cellEdgeX = local.x - std::clamp(local.x, 0.f, terrainWidth);
    const float cellEdgeZ = local.z - std::clamp(local.z, 0.f, terrainDepth);
    const float retentionRadius = radius + 2.f * span;
    // The camera's height above this field's ground (at the nearest point of
    // the cell): ranges are 3D, as the plants' own fade is (Object.hlsl
    // VSMain). Measured by horizontal distance alone, a camera flying 100 m
    // up kept the whole ring built and rebuilt it every frame at speed
    // (20-56 ms a frame flying at 250 m/s, 2026-11-26) for blades far below a
    // pixel.
    const float above = std::max(0.f, local.y - SampleHeight(
        std::clamp(local.x, 0.f, terrainWidth), std::clamp(local.z, 0.f, terrainDepth)));
    const float aboveSquared = above * above;
    if (cellEdgeX * cellEdgeX + cellEdgeZ * cellEdgeZ + aboveSquared > retentionRadius * retentionRadius)
    {
        // Distant cells must not load species meshes, index placements, or
        // generate tile geometry just because they exist in the stress scene.
        if (!m_tiles.empty() || m_build)
        { if (retainDormantTiles) SuspendTiles(); else ClearTiles(); changed = true; }
        checkpoint(m_performance.retirementMs);
        publish();
        return changed;
    }
    if((!m_cachedLayer || m_cachedLayer->placements.empty()) && !allowProceduralGeneration)
    {
        if(!m_tiles.empty() || m_build) { ClearTiles(); changed=true; }
        checkpoint(m_performance.retirementMs);
        publish(); return changed;
    }
    checkpoint(m_performance.otherMs);
    const bool sourcesReady = LoadSources();
    checkpoint(m_performance.sourcesMs);
    if (!sourcesReady) { publish(); return changed; }
    RefreshPlacementIndex();
    const uint64_t signature = ComputeGenerationSignature();
    if (!m_hasGenerationSignature || signature != m_lastGenerationSignature)
    {
        // ENGINE_GRASS_LOG=1: every regeneration (all tiles cleared and faded in again).
        static const bool log = std::getenv("ENGINE_GRASS_LOG") != nullptr;
        if (log && m_hasGenerationSignature)
            std::printf("[GrassField] %s regenerates: %zu tiles, terrain revision %llu\n",
                Owner ? Owner->name.c_str() : "?", m_tiles.size(),
                m_cachedTerrain ? static_cast<unsigned long long>(m_cachedTerrain->GetConfigurationRevision()) : 0ull);
        ClearTiles();
        m_lastGenerationSignature = signature;
        m_hasGenerationSignature = true;
    }
    checkpoint(m_performance.placementMs);
    const float lod1 = m_lodDistances.empty() ? radius : m_lodDistances.front();
    const float lod2 = m_lodDistances.size() < 2 ? radius : m_lodDistances[1];
    const float hysteresis = layer ? std::max(0.f, layer->lodHysteresis) : 0;
    const float shadowRadius = layer ? std::clamp(layer->shadowDistance, 0.f, radius) : radius;
    // Per-placement shrink fade (Object.hlsl VSMain) in world distances; the
    // terrain may be scaled.
    const float fadeBand = std::clamp(distanceFadeFraction, 0.f, .9f) * radius;
    const bool placementFade = fadeBand > 0.f;
    const float worldScale = glm::length(glm::vec3(m_cachedTerrain->Owner->transform.GetWorldMatrix()[0]));
    const int reach = static_cast<int>(std::ceil(radius / span)) + 1;
    const int centerX = static_cast<int>(std::floor(local.x / span));
    const int centerZ = static_cast<int>(std::floor(local.z / span));
    const int maxX = static_cast<int>(std::ceil(m_cachedTerrain->cellsX * m_cachedTerrain->cellWidth / span));
    const int maxZ = static_cast<int>(std::ceil(m_cachedTerrain->cellsY * m_cachedTerrain->cellDepth / span));
    // Tiles wanted this refresh carry the serial; no per-frame set of keys.
    const uint64_t refresh = ++m_refreshSerial;
    for (int z = std::max(0, centerZ - reach); z < std::min(maxZ, centerZ + reach + 1); ++z)
        for (int x = std::max(0, centerX - reach); x < std::min(maxX, centerX + reach + 1); ++x)
        {
            const float dx = (x + .5f) * span - local.x;
            const float dz = (z + .5f) * span - local.z;
            const float edgeX = std::max(0.f, std::abs(dx) - span * .5f);
            const float edgeZ = std::max(0.f, std::abs(dz) - span * .5f);
            if (edgeX * edgeX + edgeZ * edgeZ + aboveSquared > radius * radius) continue;
            // Far ring: skip tiles wholly inside the inner radius.
            if (innerRadius > 0.f)
            {
                // The inner edge follows the detailed field, whose radius the
                // detail budget scales.
                const float inner = innerRadius * DetailRadiusScale();
                const float farX = std::abs(dx) + span * .5f, farZ = std::abs(dz) + span * .5f;
                if (farX * farX + farZ * farZ + aboveSquared < inner * inner) continue;
            }
            if (m_placementCount && !m_placementTiles->count({x,z})) continue;
            const Tile key{x,z};
            auto& tile = m_tiles[key];
            tile.desiredRefresh = refresh;
            if (!tile.object && !m_freeTiles.empty())
            {
                // Reuse a retired tile object: no scene structure change.
                tile = m_freeTiles.back();
                m_freeTiles.pop_back();
                tile.desiredRefresh = refresh;
                tile.desiredLod = 0;
                tile.castsShadows = false;
                tile.distanceSquared = tile.visibility = tile.appearance = 0.f;
                tile.originHeight = SampleHeight((x + .5f) * span, (z + .5f) * span);
                tile.object->transform.position = {x * span, tile.originHeight, z * span};
                changed = true;
            }
            if (!tile.object)
            {
                char name[64];
                std::snprintf(name, sizeof(name), "Grass Tile (%d, %d)", x, z);
                tile.object = scene.AddObject(name);
                if (Owner) tile.object->layer = Owner->layer;
                tile.object->runtimeOnly = true;
                tile.object->enabled = false;
                scene.SetParentLocal(tile.object, Owner);
                tile.originHeight = SampleHeight((x + .5f) * span, (z + .5f) * span);
                tile.object->transform.position = {x * span, tile.originHeight, z * span};
                tile.mesh = tile.object->AddComponent<Engine::Components::Mesh>();
                tile.mesh->useBoundsForShadowCulling = true;
                tile.mesh->usesGrassShadowBudget = true;
                tile.mesh->SetRuntimeVisibility(0.f);
                auto* material = tile.object->AddComponent<Engine::Components::Material>();
                tile.material = material;
                material->diffuseColor = {1,1,1};
                material->useVertexColors = true;
                if (!shaderPath.empty())
                    material->shader = shaderPath;
                material->roughnessFactor = 1;
                material->metallicFactor = 0;
                material->doubleSided = true;
                changed = true;
            }
            changed = tile.mesh->AdvanceRuntimeLodTransition(delta) || changed;
            const float edgeDistance = std::sqrt(edgeX * edgeX + edgeZ * edgeZ + aboveSquared);
            // With the placement fade each plant fades itself; a tile-wide
            // dither would show the 4 m tile squares at the edge.
            const float targetVisibility = placementFade ? 1.f : distanceFadeWidth > 0.f
                ? std::clamp((radius - edgeDistance) / distanceFadeWidth, 0.f, 1.f) : 1.f;
            tile.mesh->placementFadeStart = placementFade ? (radius - fadeBand) * worldScale : 0.f;
            tile.mesh->placementFadeEnd = placementFade ? radius * worldScale : 0.f;
            if (innerRadius > 0.f)
            {
                // Fade in: none kept at the inner radius, all by
                // innerFadeWidth beyond it, without widening.
                const float innerScale = DetailRadiusScale();
                tile.mesh->placementThinStart = (innerRadius + innerFadeWidth) * innerScale * worldScale;
                tile.mesh->placementThinEnd = innerRadius * innerScale * worldScale;
                tile.mesh->placementThinMinimum = 0.f;
                tile.mesh->placementThinKeepWidth = true;
            }
            else
            {
                tile.mesh->placementThinStart = radius * .2f * worldScale;
                tile.mesh->placementThinEnd = std::max(radius * .25f, radius - fadeBand) * worldScale;
                tile.mesh->placementThinMinimum = std::clamp(distanceThinning, .1f, 1.f);
                tile.mesh->placementThinKeepWidth = false;
            }
            const float previousVisibility = tile.visibility;
            if (tile.mesh->GetActiveRuntimeLod() >= 0)
            {
                // ENGINE_GRASS_LOG=1: where each tile starts to fade in, against the range.
                static const bool log = std::getenv("ENGINE_GRASS_LOG") != nullptr;
                if (log && tile.appearance <= 0.f)
                    std::printf("[GrassField] f%llu %s tile (%d,%d) appears: nearest edge %.1f m, radius %.1f m, "
                        "centre %.1f m\n", static_cast<unsigned long long>(scene.GetFrameIndex()),
                        Owner ? Owner->name.c_str() : "?", x, z, edgeDistance, radius,
                        std::sqrt(dx * dx + dz * dz));
                // ENGINE_GRASS_APPEAR_SECONDS overrides the tile fade-in (A/B runs).
                static const float appearOverride = [] {
                    const char* value = std::getenv("ENGINE_GRASS_APPEAR_SECONDS");
                    return value ? static_cast<float>(std::atof(value)) : -1.f; }();
                const float appear = appearOverride >= 0.f ? appearOverride : fadeDuration;
                const float step = appear > 0.f ? delta / appear : 1.f;
                tile.appearance = std::min(1.f, tile.appearance + step);
                tile.visibility = tile.appearance * targetVisibility;
                tile.mesh->SetRuntimeVisibility(tile.visibility);
            }
            changed = previousVisibility != tile.visibility || changed;
            tile.distanceSquared = dx * dx + dz * dz;
            const float distance = std::sqrt(tile.distanceSquared + aboveSquared);
            const int lod = m_useGpuLodSelection ? 0 : tile.mesh->ChooseRuntimeLod(distance, m_lodDistances, hysteresis);
            tile.desiredLod = m_useGpuLodSelection || sheetLayers > 0 ? 0 : lod;
            tile.mesh->gpuLodSelection=m_useGpuLodSelection && sheetLayers <= 0;
            tile.mesh->screenLodSelection=m_useGpuLodSelection && layer && layer->screenLodSelection;
            tile.mesh->distanceLodOverride=layer && layer->distanceLodOverride;
            if(layer)
            {
                tile.mesh->screenLod1Pixels=layer->screenLod1Pixels;
                tile.mesh->screenLod2Pixels=layer->screenLod2Pixels;
                tile.mesh->screenLodHysteresis=layer->screenLodHysteresis;
            }
            tile.mesh->gpuLod1Distance=lod1; tile.mesh->gpuLod2Distance=lod2;
            tile.mesh->perPlacementLod=perPlantDetail && m_useGpuLodSelection && sheetLayers <= 0;
            // Keep caster eligibility stable. The shadow shader fades each
            // surface at the range edge; compute culls distant placements.
            const bool shadows = castShadows && shadowRadius > 0;
            tile.mesh->runtimeShadowDistance=shadowRadius;
            tile.mesh->runtimeShadowFadeWidth=std::min(shadowRadius,std::max(.25f,distanceFadeWidth));
            tile.castsShadows = shadows;
            auto* tileMaterial = tile.material;
            if (!materialPath.empty())
            {
                if (m_loadedMaterialPath!=materialPath)
                {
                    m_loadedMaterialPath=materialPath;
                    m_resolvedMaterialPath=Engine::Components::Mesh::ResolveFilePath(materialPath);
                }
                if (tileMaterial->GetFilePath()!=m_resolvedMaterialPath && tileMaterial->LoadFromFile(m_resolvedMaterialPath))
                    tileMaterial->PrepareTextures(scene.GetGraphicsProvider());
            }
            tile.mesh->foliageWindStrength=std::clamp(windStrength,0.f,1.f);
            tile.mesh->usesGrassShadowBudget=windStrength>0.f;
            tileMaterial->castsShadows = shadows;
            if (tileMaterial->shader != shaderPath) tileMaterial->shader = shaderPath;
            changed = ActivateTileLod(tile, tile.desiredLod) || changed;
            tile.object->enabled = tile.mesh->GetActiveRuntimeLod() >= 0 && tile.visibility > 0.f;
        }
    checkpoint(m_performance.visibilityMs);
    for (auto it = m_tiles.begin(); it != m_tiles.end();)
    {
        if (it->second.desiredRefresh == refresh) { ++it; continue; }
        const float edgeX = std::max(0.f, std::abs((it->first.first + .5f) * span - local.x) - span * .5f);
        const float edgeZ = std::max(0.f, std::abs((it->first.second + .5f) * span - local.z) - span * .5f);
        if (edgeX * edgeX + edgeZ * edgeZ <= retentionRadius * retentionRadius)
        {
            // ENGINE_GRASS_LOG=1: a tile in reach goes dormant (its fade restarts if wanted again).
            static const bool logDormant = std::getenv("ENGINE_GRASS_LOG") != nullptr;
            if (logDormant && it->second.appearance > 0.f)
                std::printf("[GrassField] f%llu %s tile (%d,%d) dormant: nearest edge %.1f m, radius %.1f m\n",
                    static_cast<unsigned long long>(scene.GetFrameIndex()), Owner ? Owner->name.c_str() : "?",
                    it->first.first, it->first.second, std::sqrt(edgeX * edgeX + edgeZ * edgeZ), radius);
            it->second.object->enabled = false;
            it->second.visibility = it->second.appearance = 0.f;
            it->second.mesh->SetRuntimeVisibility(0.f);
            ++it;
            continue;
        }
        if (m_build && m_build->tile == it->first) m_build.reset();
        it->second.object->enabled = false;
        if (retainDormantTiles)
        {
            it->second.visibility = it->second.appearance = 0.f;
            it->second.mesh->SetRuntimeVisibility(0.f);
            ++it;
        }
        else
        {
            // Emptied and kept for reuse; removed only if it cannot be emptied.
            it->second.visibility = it->second.appearance = 0.f;
            it->second.mesh->SetRuntimeVisibility(0.f);
            // ENGINE_GRASS_TILE_POOL=0 removes the object instead (for A/B runs).
            static const bool pooled = []
            {
                const char* setting = std::getenv("ENGINE_GRASS_TILE_POOL");
                return !(setting && setting[0] == '0');
            }();
            // The tile's meshes and placement buffers may still be drawn by
            // the frame in flight: they leave on a carrier object that the
            // scene releases behind the frame fence, as it would the tile
            // object itself had it been removed.
            auto carrier = pooled ? std::make_unique<Engine::Core::Object>() : nullptr;
            if (carrier && it->second.mesh->ResetRuntimeLods(
                    carrier->AddComponent<Engine::Components::Mesh>()))
            {
                scene.RetireRenderObject(std::move(carrier));
                m_freeTiles.push_back(it->second);
            }
            else scene.RequestRemoveObject(it->second.object);
            it = m_tiles.erase(it);
        }
        changed = true;
    }
    checkpoint(m_performance.retirementMs);
    // Prioritize nearby missing tiles. Preparing placements installs all three
    // shared-source LODs together, so resident tiles require no further builds.
    // Several tiles per refresh, nearest first, within maxTileBuildsPerUpdate
    // and the shared work budget. One per refresh left ~50 tiles waiting
    // while walking the landscape (128 before the far ring was trimmed):
    // grass and ferns appeared late, inside the radius, after their fade
    // distance had passed. A tile costs ~0.01-0.15 ms to build.
    const auto selectNearest = [&](Tile& selected, int& selectedLod, bool& urgent, bool count)
    {
        TileState* nearest = nullptr;
        selectedLod = -1; urgent = false;
        for (auto& [key, tile] : m_tiles)
        {
            if (tile.desiredRefresh != refresh) continue;
            int missing = !tile.mesh->IsRuntimeLodResident(tile.desiredLod) ? tile.desiredLod : -1;
            const bool required = missing >= 0;
            if (missing < 0 && sheetLayers <= 0)
                for (int lod = 0; lod < static_cast<int>(m_sourceMeshes.size()); ++lod)
                    if (!tile.mesh->IsRuntimeLodResident(lod)) { missing = lod; break; }
            if (missing < 0) continue;
            if (count) ++m_performance.pending;
            if (!nearest || (required && !urgent) || (required == urgent &&
                tile.distanceSquared < nearest->distanceSquared))
            { nearest = &tile; selected = key; selectedLod = missing; urgent = required; }
        }
        return nearest;
    };
    const int maximumBuilds = std::clamp(maxTileBuildsPerUpdate, 1, 64);
    for (int builds = 0; builds < maximumBuilds; ++builds)
    {
        Tile selected{};
        int selectedLod = -1;
        bool urgent = false;
        TileState* nearest = selectNearest(selected, selectedLod, urgent, builds == 0);
        if (sheetLayers > 0)
        {
            m_build.reset();
            if (!nearest || m_performance.generationMs >= std::clamp(double(tileWorkBudgetMs), .1, 16.)) break;
            const auto generated = Clock::now();
            nearest->mesh->StoreRuntimeLod(0, BuildSheets(selected, nearest->originHeight));
            changed = ActivateTileLod(*nearest, 0) || changed;
            m_performance.generationMs += std::chrono::duration<double, std::milli>(Clock::now() - generated).count();
            ++m_performance.tilesBuilt;
            continue;
        }
        if (m_build)
        {
            const auto& tile = m_tiles.at(m_build->tile);
            if (m_build->signature != signature || (urgent &&
                m_build->lod != tile.desiredLod && tile.mesh->IsRuntimeLodResident(tile.desiredLod)))
                m_build.reset();
        }
        const double spent = (stats ? stats->Get().generationMs + stats->Get().uploadMs : 0.) +
            m_performance.generationMs + m_performance.uploadMs;
        const double remaining = std::max(0., std::clamp(double(tileWorkBudgetMs), .1, 16.) - spent);
        if (!m_build && nearest && remaining > 0.) BeginBuild(selected, selectedLod, signature);
        if (builds == 0) checkpoint(m_performance.schedulingMs);
        if (!m_build || remaining <= 0.) break;
        const auto deadline = Clock::now() + std::chrono::duration_cast<Clock::duration>(
            std::chrono::duration<double, std::milli>(remaining));
        const Tile key = m_build->tile;
        if (!AdvanceBuild(deadline)) break;      // out of budget: continues next refresh
        auto& tile = m_tiles.at(key);
        // Keep current geometry until the desired replacement is resident.
        changed = ActivateTileLod(tile, tile.desiredLod) || changed;
        if (tile.mesh->GetActiveRuntimeLod() < 0)
            for (int lod = 0; lod < static_cast<int>(m_sourceMeshes.size()); ++lod)
                if (tile.mesh->IsRuntimeLodResident(lod)) { changed = ActivateTileLod(tile, lod) || changed; break; }
    }
    checkpoint(m_performance.buildMs);
    for (const auto& [key, tile] : m_tiles)
    {
        m_performance.residentLods += tile.mesh->GetResidentRuntimeLodCount();
        if (const auto& instances = tile.mesh->GetInstanceData())
        {
            if (tile.object->enabled)
            {
                m_performance.instances += instances->transforms.size();
                ++m_performance.activeTiles;
                m_performance.transitionTiles+=tile.mesh->GetPreviousRuntimeLodMesh()!=nullptr;
                m_performance.fadingTiles+=tile.mesh->GetRuntimeVisibility()<1.f;
            }
            for (const auto& slice : instances->slices)
                if (stats && stats->AccountGpuResource(slice.buffer.get()))
                    m_performance.gpuBytes += slice.buffer->GetSize();
        }
    }
    for (const auto& source : m_sourceMeshes)
        if (source && stats && stats->AccountGpuResource(source->GetGraphicsBuffer()))
            m_performance.gpuBytes += source->GetGraphicsBuffer()->GetSize();
    checkpoint(m_performance.accountingMs);
    publish();
    return changed;
}

uint64_t GrassField::SpatialRegionRevision() const
{
    uint64_t revision=HashOffset;
    if(Owner) { const auto world=Owner->transform.GetWorldRevision(); HashBytes(revision,&world,sizeof(world)); }
    // The ground's grass colour, so an edit also reaches cells without drawn tiles.
    for(const float value:{groundTintStrength,groundRootShade,groundColorScale.x,groundColorScale.y,groundColorScale.z})
        HashFloat(revision,value);
    // The viewer the field would follow now (the region holds it): entering
    // Play switches it from the editor camera to the terrain's streaming
    // viewer, and the scheduler only describes a field again when this
    // revision changes (no grass in the editor's Play, 2026-11-29). Looked
    // up once a frame for all fields. Starting or stopping Play also counts,
    // for fields that follow a named viewer rather than the game camera.
    if(Owner && Owner->GetScene())
    { const bool started=Owner->GetScene()->HasStarted(); HashBytes(revision,&started,sizeof(started)); }
    if(Owner && Owner->GetScene() && m_cachedManager && m_cachedManager->viewerFollowsGameCamera &&
        Owner->GetScene()->HasStarted())
    {
        static const void* viewerManager=nullptr;
        static uint64_t viewerFrame=UINT64_MAX;
        static const void* viewer=nullptr;
        const uint64_t frame=Owner->GetScene()->GetFrameIndex();
        if(viewerManager!=m_cachedManager || viewerFrame!=frame)
        { viewerManager=m_cachedManager; viewerFrame=frame; viewer=m_cachedManager->StreamingViewer(); }
        HashBytes(revision,&viewer,sizeof(viewer));
    }
    else HashBytes(revision,&m_cachedViewer,sizeof(m_cachedViewer));
    // The paths hashed byte by byte only when they change (this runs for
    // every field every frame).
    if(!m_regionStringsValid || m_regionViewer!=viewerObjectName || m_regionShader!=shaderPath || m_regionMaterial!=materialPath)
    {
        uint64_t strings=HashOffset;
        HashBytes(strings,viewerObjectName.data(),viewerObjectName.size());
        HashBytes(strings,shaderPath.data(),shaderPath.size());
        HashBytes(strings,materialPath.data(),materialPath.size());
        m_regionViewer=viewerObjectName; m_regionShader=shaderPath; m_regionMaterial=materialPath;
        m_regionStringsHash=strings; m_regionStringsValid=true;
    }
    HashBytes(revision,&m_regionStringsHash,sizeof(m_regionStringsHash)); HashFloat(revision,windStrength);
    HashBytes(revision,&useEditorCamera,sizeof(useEditorCamera)); HashFloat(revision,tileSize); HashFloat(revision,visibleRadius);
    HashFloat(revision,gpuBlades ? farBladeReach : 0.f);
    if(Owner && Owner->GetScene()) { const bool started=Owner->GetScene()->HasStarted(); HashBytes(revision,&started,sizeof(started)); }
    if(m_cachedLayer)
    {
        HashFloat(revision,m_cachedLayer->viewDistance);
        HashBytes(revision,&m_cachedLayer->screenLodSelection,sizeof(bool));
        HashBytes(revision,&m_cachedLayer->distanceLodOverride,sizeof(bool));
        HashFloat(revision,m_cachedLayer->screenLod1Pixels);
        HashFloat(revision,m_cachedLayer->screenLod2Pixels);
        HashFloat(revision,m_cachedLayer->screenLodHysteresis);
    }
    if(m_cachedTerrain)
    {
        HashBytes(revision,&m_cachedTerrain->cellsX,sizeof(m_cachedTerrain->cellsX));
        HashBytes(revision,&m_cachedTerrain->cellsY,sizeof(m_cachedTerrain->cellsY));
        HashFloat(revision,m_cachedTerrain->cellWidth); HashFloat(revision,m_cachedTerrain->cellDepth);
    }
    return revision;
}
Engine::Components::SpatialUpdateRegion GrassField::DescribeSpatialRegion()
{
    // Cells outside the spatial region never refresh; their ground still
    // takes the cover colour.
    PublishGroundCover();
    if(!ResolveCachedReferences()) return {};
    const auto& terrain=*m_cachedTerrain;
    const auto world=terrain.Owner->transform.GetWorldMatrix();
    // The height range, kept while the heights stay the same: the scheduler
    // describes every field again whenever the scene's structure changes
    // (most frames while streaming), and scanning each cell's height grid
    // was ~1.8 % of the simulation thread (2026-11-28).
    if(m_heightRangeTerrain!=&terrain || m_heightRangeData!=terrain.heights.data() ||
        m_heightRangeCount!=terrain.heights.size() || m_heightRangeRevision!=terrain.GetConfigurationRevision())
    {
        m_heightRangeLow=m_heightRangeHigh=0.f;
        if(!terrain.heights.empty())
        { const auto range=std::minmax_element(terrain.heights.begin(),terrain.heights.end()); m_heightRangeLow=*range.first; m_heightRangeHigh=*range.second; }
        m_heightRangeTerrain=&terrain; m_heightRangeData=terrain.heights.data();
        m_heightRangeCount=terrain.heights.size(); m_heightRangeRevision=terrain.GetConfigurationRevision();
    }
    const float low=m_heightRangeLow,high=m_heightRangeHigh;
    auto bounds=Engine::Rendering::TransformBounds({0,low,0},
        {terrain.cellsX*terrain.cellWidth,high,terrain.cellsY*terrain.cellDepth},world);
    float radius=(m_cachedLayer ? std::max(1.f,m_cachedLayer->viewDistance):std::max(2.f,visibleRadius))*OuterRadiusScale()+2.f*std::max(1.f,tileSize);
    // The far blades need this cell's heights and paint as far out as they reach.
    if(gpuBlades) radius=std::max(radius,farBladeReach);
    const float scale=glm::length(glm::vec3(glm::length(glm::vec3(world[0])),glm::length(glm::vec3(world[1])),glm::length(glm::vec3(world[2]))));
    bounds.minimum-=glm::vec3(radius*scale); bounds.maximum+=glm::vec3(radius*scale);
    return {Owner,m_cachedViewer,bounds};
}

void GrassField::Update() { Refresh(); }
void GrassField::OnDestroy() { ClearTiles(); ReleaseGpuBlades(); }

std::vector<float> GrassField::StreetHeights(const glm::vec3& corner, const std::vector<float>& heights) const
{
    const auto& terrain = *m_cachedTerrain;
    const auto* manager = terrain.Owner->GetComponentInParent<Engine::Components::TerrainManager>();
    if (streetHeight >= 1.f || !manager) return {};
    auto roads = Engine::Components::TerrainTrailOverlay::Network(*manager);
    if (roads && roads->Empty()) roads = nullptr;
    auto stamps = StampFootprints();
    if (stamps && stamps->Empty()) stamps = nullptr;
    if (!roads && !stamps) return {};
    // The distance to the nearest road, over the cell and streetDistance
    // around it (so neighbouring cells agree at their border): road samples at
    // 0, then a two-pass chamfer transform.
    const float step = terrain.cellWidth, reach = std::clamp(streetDistance, 1.f, 120.f);
    const int pad = static_cast<int>(std::ceil(reach / step));
    const int inside = terrain.cellsX + 1, side = inside + 2 * pad;
    std::vector<float> distance(static_cast<size_t>(side) * side, reach);
    const auto at = [&](int c, int r) -> float& { return distance[static_cast<size_t>(r) * side + c]; };
    for (int r = 0; r < side; ++r)
        for (int c = 0; c < side; ++c)
        {
            const int sx = std::clamp(c - pad, 0, inside - 1), sz = std::clamp(r - pad, 0, inside - 1);
            const glm::vec3 p = corner + glm::vec3((c - pad) * step,
                heights[static_cast<size_t>(sz) * inside + sx], (r - pad) * step);
            if ((roads && roads->Share(p.x, p.z) > .5f) || (stamps && stamps->Covers(p))) at(c, r) = 0.f;
        }
    const float straight = step, diagonal = step * 1.41421356f;
    const auto relax = [&](int c, int r, int dc, int dr, float cost) {
        if (c + dc >= 0 && c + dc < side && r + dr >= 0 && r + dr < side)
            at(c, r) = std::min(at(c, r), at(c + dc, r + dr) + cost);
    };
    for (int r = 0; r < side; ++r)
        for (int c = 0; c < side; ++c)
        { relax(c, r, -1, 0, straight); relax(c, r, 0, -1, straight); relax(c, r, -1, -1, diagonal); relax(c, r, 1, -1, diagonal); }
    for (int r = side - 1; r >= 0; --r)
        for (int c = side - 1; c >= 0; --c)
        { relax(c, r, 1, 0, straight); relax(c, r, 0, 1, straight); relax(c, r, 1, 1, diagonal); relax(c, r, -1, 1, diagonal); }
    std::vector<float> scale(static_cast<size_t>(inside) * inside);
    for (int r = 0; r < inside; ++r)
        for (int c = 0; c < inside; ++c)
        {
            // Low for the first third, then rising.
            const float t = std::clamp((at(c + pad, r + pad) / reach - .33f) / .67f, 0.f, 1.f);
            scale[static_cast<size_t>(r) * inside + c] = streetHeight + (1.f - streetHeight) * t * t * (3.f - 2.f * t);
        }
    return scale;
}

void GrassField::SyncGpuBlades()
{
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    if (!scene || !m_cachedTerrain || !GrassBlades::Enabled()) return;
    auto blades = GrassBlades::For(*scene);
    const auto& terrain = *m_cachedTerrain;
    RefreshField();
    // Blades thin along the trails (below): a trail change repaints them.
    const uint64_t revision = terrain.GetConfigurationRevision() ^ (m_field ? m_fieldRevision << 40 : 0) ^
        TrailSignature() ^ (FoliageRevision() * 0x9e3779b97f4a7c15ull) ^
        (growOnStamps && streetHeight >= 1.f ? 0 : StampSignature() * 0xc2b2ae3d27d4eb4full) ^
        (streetHeight >= 1.f ? 0 : static_cast<uint64_t>(streetHeight * 1000.f + streetDistance * 4096.f) * 0x165667b19e3779f9ull);
    if (m_bladeTerrain != &terrain || m_bladeTerrainRevision != revision)
    {
        const int samplesX = terrain.cellsX + 1, samplesZ = terrain.cellsY + 1;
        const size_t layerCount = terrain.layers.size();
        if (samplesX == samplesZ && terrain.heights.size() == size_t(samplesX * samplesZ) &&
            terrain.weights.size() == terrain.heights.size() * layerCount)
        {
            // Grass at the vertices: the paint layers, and none on volume
            // faces (crater walls, overhangs), where blades cannot stand.
            std::vector<float> vertexPaint(terrain.heights.size(), 1.f);
            if (proceduralLayerMask != 0 && layerCount)
                for (size_t sample = 0; sample < vertexPaint.size(); ++sample)
                {
                    float weight = 0.f;
                    for (size_t layer = 0; layer < layerCount && layer < 31; ++layer)
                        if (proceduralLayerMask & (1 << layer)) weight += terrain.weights[sample * layerCount + layer];
                    vertexPaint[sample] = weight;
                }
            std::vector<float> heights = terrain.heights;
            if (m_field)
                // Volume edits reach the cell: blades stand on the sculpted
                // top surface, and none on faces (crater walls, overhangs).
                for (size_t sample = 0; sample < heights.size(); ++sample)
                {
                    const float x = float(sample % size_t(samplesX)) * terrain.cellWidth;
                    const float z = float(sample / size_t(samplesX)) * terrain.cellDepth;
                    const auto surface = m_field->SurfaceAt(m_fieldOriginX + x, m_fieldOriginZ + z);
                    if (!surface) { vertexPaint[sample] = 0.f; continue; }
                    heights[sample] = surface->height;
                    if (surface->normal.y < .7f) vertexPaint[sample] = 0.f;
                }
            // The blades get a grid of their own, 1 m apart: trails (about
            // 3 m wide) and painted foliage are far narrower than the 4 m
            // vertex grid, and sampled there blades grew over the paths.
            constexpr float PaintSpacing = 1.f;
            const float spanX = terrain.cellsX * terrain.cellWidth;
            const int paintSamples = static_cast<int>(std::lround(spanX / PaintSpacing)) + 1;
            std::vector<float> paint(static_cast<size_t>(paintSamples) * paintSamples, 1.f);
            const auto* manager = terrain.Owner->GetComponentInParent<Engine::Components::TerrainManager>();
            const auto cell = manager ? manager->CellOf(terrain) : std::nullopt;
            const auto foliage = cell ? manager->GetFoliage(*cell) : nullptr;
            const auto* painted = foliage ? foliage->Find(FoliageLayerName()) : nullptr;
            auto paths = manager ? Engine::Components::TerrainTrailOverlay::Network(*manager) : nullptr;
            if (paths && paths->Empty()) paths = nullptr;
            auto stamps = growOnStamps ? nullptr : StampFootprints();
            if (stamps && stamps->Empty()) stamps = nullptr;
            const glm::vec3 origin(terrain.Owner->transform.GetWorldMatrix()[3]);
            // The cell corner in the manager space (trails are in it).
            const glm::vec3 corner = manager && manager->Owner
                ? glm::vec3(glm::inverse(manager->Owner->transform.GetWorldMatrix()) *
                    terrain.Owner->transform.GetWorldMatrix()[3])
                : origin;
            const auto bilinear = [&](const std::vector<float>& grid, float x, float z) {
                const float gx = std::clamp(x / terrain.cellWidth, 0.f, float(terrain.cellsX) - 1e-3f);
                const float gz = std::clamp(z / terrain.cellDepth, 0.f, float(terrain.cellsY) - 1e-3f);
                const int col = static_cast<int>(gx), row = static_cast<int>(gz);
                const float tx = gx - col, tz = gz - row;
                const auto at = [&](int c, int r) { return grid[static_cast<size_t>(r) * samplesX + c]; };
                return (at(col, row) * (1.f - tx) + at(col + 1, row) * tx) * (1.f - tz) +
                    (at(col, row + 1) * (1.f - tx) + at(col + 1, row + 1) * tx) * tz;
            };
            for (int row = 0; row < paintSamples; ++row)
                for (int col = 0; col < paintSamples; ++col)
                {
                    const float x = col * PaintSpacing, z = row * PaintSpacing;
                    float value = bilinear(vertexPaint, x, z);
                    // Painted foliage density (3D) over that baseline, on the
                    // top surface the blades stand on.
                    if (painted)
                    {
                        const float baseline = value;
                        value = Engine::Components::TerrainFoliageCell::Sample(painted,
                            {x, bilinear(heights, x, z), z}, [baseline](const glm::vec3&) { return baseline; });
                    }
                    // Trails are not in the paint: the blades keep off them.
                    if (paths) value *= 1.f - std::min(1.f, paths->Share(corner.x + x, corner.z + z) / .9f);
                    // Nor under stitched stamps.
                    if (stamps && stamps->Covers(corner + glm::vec3(x, bilinear(heights, x, z), z))) value = 0.f;
                    paint[static_cast<size_t>(row) * paintSamples + col] = value;
                }
            auto scale = StreetHeights(corner, heights);
            blades->SetCell(this, origin, samplesX, terrain.cellWidth, std::move(heights),
                paintSamples, PaintSpacing, std::move(paint), std::move(scale));
            m_bladeTerrain = &terrain;
            m_bladeTerrainRevision = revision;
        }
    }
    GrassBlades::Settings settings;
    settings.seed = seed;
    settings.fieldSize = tallFieldSize;
    settings.fieldCoverage = tallFieldCoverage;
    settings.shortUnderTall = shortUnderTallShare;
    settings.reach = GrassRadius() * std::clamp(fineReachFraction, .05f, 1.f);
    settings.farReach = farBladeReach;
    settings.shortDensity = std::clamp(shortBladesPerSquareMeter, 0.f, 1200.f);
    settings.tallDensity = std::clamp(tallBladesPerSquareMeter, 0.f, 1200.f);
    settings.keepDistance = std::clamp(fullBladeDistance, 1.f, 30.f);
    GrassBlades::ReadStyles(bladeStyles, settings.styles);
    settings.windStrength = windStrength;
    settings.projectLayer = Owner->layer;
    settings.shortHeight[0] = std::min(shortBladeMinimum, shortBladeMaximum);
    settings.shortHeight[1] = shortBladeMaximum;
    settings.tallHeight[0] = std::min(tallBladeMinimum, tallBladeMaximum);
    settings.tallHeight[1] = tallBladeMaximum;
    settings.heightNoise = heightNoise;
    settings.heightNoiseSize = heightNoiseSize;
    blades->SetSettings(this, settings);
    blades->Update(*scene, scene->GetGraphicsProvider());
}

void GrassField::ReleaseGpuBlades()
{
    if (!m_bladeTerrain) return;
    if (auto* scene = Owner ? Owner->GetScene() : nullptr)
        if (scene->extensionState.count("GrassBlades")) GrassBlades::For(*scene)->RemoveCell(this);
    m_bladeTerrain = nullptr;
}
bool GrassField::RefreshEditorPreview()
{
    if (!Owner || !Owner->GetScene() || Owner->GetScene()->HasStarted()) return false;
    return Refresh();
}

float GrassField::DetailRadiusScale() const
{
    // The project layer's detail scale (see DetailBudget). Generation is CPU
    // work the GPU budget cannot see, so grass reach stays within half to
    // twice its authored radius.
    const int layer = Owner ? Owner->layer : 0;
    return std::clamp(Engine::Rendering::DetailBudget::Get().LayerLodScale(layer),
        std::clamp(minimumRadiusScale, .25f, 2.f), 2.f);
}
