#include "Core/Components/Buildings/BuildingFarMesh.h"

#include "Core/Components/Buildings/BuildingAssembly.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Serialization/Json.h"

#include <glm/gtc/matrix_inverse.hpp>
#include <miniz.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace Engine::Components
{
namespace
{
// A part mesh's CPU geometry, indexed (a non-indexed file gets 0..n-1).
struct SourceMesh
{
    std::vector<Mesh::Vertex> vertices;
    std::vector<uint32_t> indices;
};

std::shared_ptr<const SourceMesh> LoadSource(const std::string& path)
{
    static std::mutex mutex;
    static std::unordered_map<std::string, std::shared_ptr<const SourceMesh>> cache;
    {
        std::lock_guard lock(mutex);
        if (const auto found = cache.find(path); found != cache.end()) return found->second;
    }
    auto source = std::make_shared<SourceMesh>();
    {
        Mesh mesh;
        mesh.LoadFromFile(path);
        source->vertices = mesh.GetVertices();
        source->indices = mesh.GetIndices();
    }
    if (source->indices.empty())
    {
        source->indices.resize(source->vertices.size() - source->vertices.size() % 3);
        for (uint32_t i = 0; i < source->indices.size(); ++i) source->indices[i] = i;
    }
    std::lock_guard lock(mutex);
    return cache.emplace(path, std::move(source)).first->second;
}

float SrgbToLinear(uint8_t value)
{
    const float v = value / 255.f;
    return v <= .04045f ? v / 12.92f : std::pow((v + .055f) / 1.055f, 2.4f);
}

// What a far mesh needs of a material: whether it is merged (opaque) or kept (blended,
// masked), and its colour across its UV square (base colour times the base colour texture,
// box-filtered to a small grid, linear).
struct SurfaceColour
{
    bool kept = false;
    bool glass = false;   // blended: merged opaque in the glass colour (shell-only far meshes)
    bool fresnel = false;  // glass with Fresnel (Material glassFresnel): a curtain wall's glass
    bool vertexColours = false;
    glm::vec3 base{1.f};
    static constexpr int Grid = 16;
    std::vector<glm::vec3> grid;   // Grid x Grid, empty: no texture
    glm::vec3 Sample(const glm::vec2& uv) const
    {
        if (grid.empty()) return base;
        const float u = uv.x - std::floor(uv.x), v = uv.y - std::floor(uv.y);
        const int x = std::clamp(int(u * Grid), 0, Grid - 1), y = std::clamp(int(v * Grid), 0, Grid - 1);
        return base * grid[size_t(y * Grid + x)];
    }
};

std::shared_ptr<const SurfaceColour> LoadSurface(const std::string& path)
{
    static std::mutex mutex;
    static std::unordered_map<std::string, std::shared_ptr<const SurfaceColour>> cache;
    {
        std::lock_guard lock(mutex);
        if (const auto found = cache.find(path); found != cache.end()) return found->second;
    }
    auto surface = std::make_shared<SurfaceColour>();
    try
    {
        const auto json = Engine::Serialization::JsonParseFile(Mesh::ResolveFilePath(path));
        if (json.Has("baseColor") && json["baseColor"].IsArray() && json["baseColor"].ArraySize() >= 3)
            surface->base = {json["baseColor"].ArrayAt(0).AsFloat(), json["baseColor"].ArrayAt(1).AsFloat(), json["baseColor"].ArrayAt(2).AsFloat()};
        if (json.Has("alphaMode") && json["alphaMode"].IsString())
        {
            surface->glass = json["alphaMode"].AsString() == "Blend";
            surface->kept = json["alphaMode"].AsString() == "Mask";
        }
        if (json.Has("glassFresnel") && json["glassFresnel"].IsBool())
            surface->fresnel = surface->glass && json["glassFresnel"].AsBool();
        if (json.Has("useVertexColors") && json["useVertexColors"].IsBool())
            surface->vertexColours = json["useVertexColors"].AsBool();
        if (json.Has("baseColorTexture") && json["baseColorTexture"].IsString() && !json["baseColorTexture"].AsString().empty())
            if (const auto texture = Texture::DecodeDetached(json["baseColorTexture"].AsString(), true))
            {
                const auto& pixels = texture->GetPixels();
                const uint32_t width = texture->GetWidth(), height = texture->GetHeight();
                if (width && height && pixels.size() >= size_t(width) * height * 4)
                {
                    constexpr int Grid = SurfaceColour::Grid;
                    std::vector<glm::dvec4> sums(Grid * Grid, glm::dvec4(0.0));
                    // Every texel when small, else a stride (a few hundred thousand reads at most).
                    const uint32_t step = std::max(1u, std::max(width, height) / 512u);
                    for (uint32_t y = 0; y < height; y += step)
                        for (uint32_t x = 0; x < width; x += step)
                        {
                            const uint8_t* texel = pixels.data() + (size_t(y) * width + x) * 4;
                            auto& sum = sums[size_t((y * Grid / height) * Grid + x * Grid / width)];
                            sum += glm::dvec4(SrgbToLinear(texel[0]), SrgbToLinear(texel[1]), SrgbToLinear(texel[2]), 1.0);
                        }
                    surface->grid.resize(Grid * Grid);
                    for (size_t i = 0; i < sums.size(); ++i)
                        surface->grid[i] = sums[i].w > 0.0 ? glm::vec3(glm::dvec3(sums[i]) / sums[i].w) : glm::vec3(1.f);
                }
            }
    }
    catch (...)
    {
        // Unreadable: drawn white, merged.
    }
    std::lock_guard lock(mutex);
    return cache.emplace(path, std::move(surface)).first->second;
}

// The level a part shows at `distance` (as the instanced draws choose it).
bool PartShows(const BuildingAssembly::DrawPart& part, float distance)
{
    if (part.band < 0) return true;
    const int band = std::min(part.bands - 1, distance < part.distances.x ? 0 : distance < part.distances.y ? 1 : 2);
    return part.band == band;
}

uint64_t Mix(uint64_t hash, uint64_t value)
{
    hash ^= value + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2);
    return hash;
}

// Vertex clustering of merged opaque triangles.
class Clusterer
{
public:
    explicit Clusterer(float cell) : m_cell(std::max(cell, 1e-3f)) {}

    void Add(const glm::vec3 (&p)[3], const glm::vec3 (&c)[3])
    {
        const glm::vec3 face = glm::cross(p[1] - p[0], p[2] - p[0]);
        const float area = glm::length(face);
        if (!(area > 1e-12f)) return;
        const glm::vec3 n = face / area;
        // Face direction bucket: the dominant axis and its sign (walls, floors and ceilings
        // stay apart where they meet in a cell).
        const glm::vec3 a = glm::abs(n);
        const int axis = a.x >= a.y && a.x >= a.z ? 0 : a.y >= a.z ? 1 : 2;
        const uint32_t bucket = uint32_t(axis * 2 + (n[axis] < 0.f ? 1 : 0));
        uint32_t ids[3];
        for (int i = 0; i < 3; ++i)
        {
            const glm::ivec3 cell(glm::floor(p[i] / m_cell));
            const uint64_t cellKey = (uint64_t(uint32_t(cell.x) & 0x1fffff) << 42) |
                (uint64_t(uint32_t(cell.y) & 0x1fffff) << 21) | uint64_t(uint32_t(cell.z) & 0x1fffff);
            auto [position, added] = m_cells.try_emplace(cellKey, uint32_t(m_positions.size()));
            if (added) m_positions.push_back(glm::dvec4(0.0));
            m_positions[position->second] += glm::dvec4(glm::dvec3(p[i]), 1.0);
            auto [cluster, fresh] = m_clusters.try_emplace(cellKey * 8 + bucket, uint32_t(m_members.size()));
            if (fresh) m_members.push_back({position->second, glm::dvec3(0.0), glm::dvec4(0.0)});
            auto& member = m_members[cluster->second];
            member.normal += glm::dvec3(n) * double(area);
            member.colour += glm::dvec4(glm::dvec3(c[i]) * double(area), double(area));
            ids[i] = cluster->second;
        }
        if (ids[0] == ids[1] || ids[1] == ids[2] || ids[0] == ids[2]) return;
        // One copy of each triangle (same winding, smallest id first).
        const int first = ids[0] < ids[1] ? (ids[0] < ids[2] ? 0 : 2) : (ids[1] < ids[2] ? 1 : 2);
        const uint32_t a0 = ids[first], a1 = ids[(first + 1) % 3], a2 = ids[(first + 2) % 3];
        const auto key = std::make_pair(uint64_t(a0) << 32 | a1, a2);
        if (m_seen.insert(key).second) m_triangles.push_back({a0, a1, a2});
    }

    void Write(std::vector<Mesh::Vertex>& vertices, std::vector<uint32_t>& indices) const
    {
        vertices.clear();
        indices.clear();
        std::vector<uint32_t> remap(m_members.size(), UINT32_MAX);
        for (const auto& triangle : m_triangles)
            for (const uint32_t id : triangle)
            {
                if (remap[id] == UINT32_MAX)
                {
                    remap[id] = uint32_t(vertices.size());
                    const auto& member = m_members[id];
                    const auto& position = m_positions[member.position];
                    Mesh::Vertex vertex{};
                    const glm::vec3 p(glm::dvec3(position) / position.w);
                    const glm::vec3 n = glm::length(member.normal) > 0.0 ? glm::vec3(glm::normalize(member.normal)) : glm::vec3(0.f, 1.f, 0.f);
                    const glm::vec3 c = member.colour.w > 0.0 ? glm::vec3(glm::dvec3(member.colour) / member.colour.w) : glm::vec3(1.f);
                    for (int k = 0; k < 3; ++k) { vertex.pos[k] = p[k]; vertex.normal[k] = n[k]; vertex.color[k] = c[k]; }
                    vertex.color[3] = 1.f;
                    vertices.push_back(vertex);
                }
                indices.push_back(remap[id]);
            }
    }

private:
    struct Member { uint32_t position; glm::dvec3 normal; glm::dvec4 colour; };
    struct PairHash
    {
        size_t operator()(const std::pair<uint64_t, uint32_t>& key) const
        { return size_t(Mix(key.first, key.second)); }
    };
    float m_cell;
    std::unordered_map<uint64_t, uint32_t> m_cells, m_clusters;
    std::vector<glm::dvec4> m_positions;
    std::vector<Member> m_members;
    std::unordered_set<std::pair<uint64_t, uint32_t>, PairHash> m_seen;
    std::vector<std::array<uint32_t, 3>> m_triangles;
};
}

size_t BuildingFarMeshLevel::Triangles() const
{
    size_t count = indices.size() / 3;
    for (const auto& surface : surfaces) count += surface.indices.size() / 3;
    return count;
}

namespace
{
// The building's serialized fields, hashed.
uint64_t RecordHash(const BuildingAssembly& building)
{
    // Properties added since the bake that only matter while running near the building (they
    // never change its shell) are left out, so adding one keeps every baked key: with
    // colliderHeight hashed, every cell looked missing and baked again (2026-12-08). The older
    // ones of that kind (interior, collider and door distances) are still hashed; they can join
    // this list with the next format revision.
    auto record = building.Serialize();
    for (const char* runtimeOnly : {"colliderHeight", "floorsPerBlock", "stampGround", "groundBand", "groundDrop",
             "groundFill", "groundFollow", "groundDepth", "disarray"}) record.Erase(runtimeOnly);
    // Unset (no limit), it changes nothing: left out so the buildings without it keep their keys.
    if (building.frontRoom <= 0.f) record.Erase("frontRoom");
    if (building.baseCourse) record.Erase("baseCourse");   // (the default: keys baked before it stay)
    if (building.groundLine.empty()) record.Erase("groundBlind");   // (no ground line: it changes nothing)
    const std::string text = Engine::Serialization::JsonWriteCompact(record);
    uint64_t hash = 1469598103934665603ull;
    for (const unsigned char c : text) hash = (hash ^ c) * 1099511628211ull;
    return hash;
}
}

uint64_t BuildingFarMeshKey(const BuildingAssembly& building, const BuildingFarMeshSettings& settings)
{
    uint64_t hash = RecordHash(building);
    // Format revision (2: shell only, glass merged opaque; 3: floors behind clear glass in the
    // levels below floorLevels).
    hash = Mix(hash, 3);
    {
        uint32_t bits[3];
        std::memcpy(bits, &settings.glassColour, 12);
        hash = Mix(Mix(Mix(hash, bits[0]), bits[1]), bits[2]);
    }
    hash = Mix(hash, uint64_t(std::max(settings.floorLevels, 0)));
    for (const auto& level : settings.levels)
    {
        uint32_t bits[2];
        std::memcpy(&bits[0], &level.sampleDistance, 4);
        std::memcpy(&bits[1], &level.cluster, 4);
        hash = Mix(hash, uint64_t(bits[0]) << 32 | bits[1]);
    }
    // The shell is not in it: it is baked and stored apart (BuildingFarShellKey).
    return hash;
}

uint64_t BuildingFarShellKey(const BuildingAssembly& building, const BuildingFarMeshSettings& settings)
{
    uint64_t hash = RecordHash(building);
    uint32_t bits[6];
    std::memcpy(&bits[0], &settings.shell.partsSample, 4);
    std::memcpy(&bits[1], &settings.shell.cluster, 4);
    std::memcpy(&bits[2], &settings.shell.backingInset, 4);
    std::memcpy(&bits[3], &settings.glassColour, 12);
    // Shell revision 3: stored apart from the levels (2: curtain walls open: glass kept,
    // floors, no cards or prism).
    hash = Mix(hash, 0x5348454c4cull + 3);
    for (const uint32_t value : bits) hash = Mix(hash, value);
    return hash;
}

namespace
{
// What the far meshes are made of: the shell parts (facades, corners, roofs, rooftop stair heads)
// and, when wanted, the floor slabs.
struct FarSource
{
    std::shared_ptr<const BuildingKitDefinition> kit;
    bool clearGlass = false;
    std::vector<BuildingModulePlacement> placements, floors;
    std::vector<BuildingAssembly::DrawPart> shellParts, floorParts;
};

bool GatherFarSource(const BuildingAssembly& building, const BuildingFarMeshSettings& settings, bool forShell,
    FarSource& source, std::string& error)
{
    source.kit = building.Kit();
    const auto& kit = source.kit;
    if (!kit) { error = "no kit"; return false; }
    // The shell: what shows from outside past the near distance (facades, corners, roofs,
    // rooftop stair heads). A building with an interior also keeps its floor slabs, seen through
    // its clear glass in the levels below floorLevels (its glass is clear there: DrawParts picks
    // the kit's clear glass for it). Furniture, partitions and stair cores stay out: they only
    // add triangles at these distances.
    source.clearGlass = building.BuiltInterior() != InteriorNone && !kit->clearGlassMaterial.empty();
    const int floorLevels = source.clearGlass ? std::max(settings.floorLevels, 0) : 0;
    for (auto& placement : building.Assemble())
    {
        const auto& role = placement.role;
        if (role == "interior.floor")
        {
            if (forShell ? source.clearGlass : floorLevels > 0) source.floors.push_back(std::move(placement));
        }
        else if (role.rfind("interior", 0) != 0 && (role.rfind("core", 0) != 0 || role == "core.top"))
            source.placements.push_back(std::move(placement));
    }
    source.shellParts = building.DrawParts(*kit, source.placements, true, false, false, false);
    if (!source.floors.empty()) source.floorParts = building.DrawParts(*kit, source.floors, true, false, false, false);
    return true;
}
}

bool BakeBuildingFarMesh(const BuildingAssembly& building, const BuildingFarMeshSettings& settings,
    BuildingFarMesh& result, std::string& error)
{
    result = {};
    FarSource gathered;
    if (!GatherFarSource(building, settings, false, gathered, error)) return false;
    const auto& shellParts = gathered.shellParts;
    const auto& floorParts = gathered.floorParts;
    const int floorLevels = gathered.clearGlass ? std::max(settings.floorLevels, 0) : 0;
    bool first = true;
    for (size_t levelIndex = 0; levelIndex < settings.levels.size(); ++levelIndex)
    {
        const auto& levelSettings = settings.levels[levelIndex];
        const bool open = int(levelIndex) < floorLevels;   // floors behind clear glass
        BuildingFarMeshLevel level;
        Clusterer clusterer(levelSettings.cluster);
        std::map<std::string, size_t> surfaceOf;
        for (const auto* list : {&shellParts, &floorParts})
        for (const auto& part : *list)
        {
            if (list == &floorParts && !open) break;
            if (!part.transforms || part.transforms->empty() || !PartShows(part, levelSettings.sampleDistance)) continue;
            const auto source = LoadSource(part.mesh);
            const auto surface = LoadSurface(part.material);
            if (source->indices.empty()) continue;
            if (first) result.sourceTriangles += uint64_t(source->indices.size() / 3) * part.transforms->size();
            BuildingFarMeshLevel::Surface* kept = nullptr;
            if (surface->kept || (open && surface->glass))
            {
                auto [entry, added] = surfaceOf.try_emplace(part.material, level.surfaces.size());
                if (added) level.surfaces.push_back({part.material, {}, {}});
                kept = &level.surfaces[entry->second];
            }
            for (const auto& transform : *part.transforms)
            {
                const glm::mat3 normalMatrix = glm::inverseTranspose(glm::mat3(transform));
                if (kept)
                {
                    const uint32_t base = uint32_t(kept->vertices.size());
                    for (const auto& vertex : source->vertices)
                    {
                        Mesh::Vertex out = vertex;
                        const glm::vec3 p(transform * glm::vec4(vertex.pos[0], vertex.pos[1], vertex.pos[2], 1.f));
                        glm::vec3 n = normalMatrix * glm::vec3(vertex.normal[0], vertex.normal[1], vertex.normal[2]);
                        if (glm::length(n) > 0.f) n = glm::normalize(n);
                        for (int k = 0; k < 3; ++k) { out.pos[k] = p[k]; out.normal[k] = n[k]; }
                        kept->vertices.push_back(out);
                    }
                    for (const uint32_t index : source->indices) kept->indices.push_back(base + index);
                    continue;
                }
                for (size_t i = 0; i + 2 < source->indices.size(); i += 3)
                {
                    glm::vec3 p[3], c[3];
                    for (int k = 0; k < 3; ++k)
                    {
                        const auto& vertex = source->vertices[source->indices[i + size_t(k)]];
                        p[k] = glm::vec3(transform * glm::vec4(vertex.pos[0], vertex.pos[1], vertex.pos[2], 1.f));
                        c[k] = surface->glass ? settings.glassColour : surface->Sample({vertex.uv[0], vertex.uv[1]});
                        if (surface->vertexColours && !surface->glass) c[k] *= glm::vec3(vertex.color[0], vertex.color[1], vertex.color[2]);
                    }
                    clusterer.Add(p, c);
                }
            }
        }
        clusterer.Write(level.vertices, level.indices);
        result.levels.push_back(std::move(level));
        first = false;
    }
    if (settings.shell.enabled)
    {
        BuildingFarMeshLevel shell;
        if (BakeBuildingFarShell(building, settings, shell, error)) result.levels.push_back(std::move(shell));
    }
    // Bounds over every level's geometry.
    glm::vec3 low(std::numeric_limits<float>::max()), high(-std::numeric_limits<float>::max());
    const auto grow = [&](const std::vector<Mesh::Vertex>& vertices) {
        for (const auto& vertex : vertices)
        {
            const glm::vec3 p(vertex.pos[0], vertex.pos[1], vertex.pos[2]);
            low = glm::min(low, p);
            high = glm::max(high, p);
        }
    };
    for (const auto& level : result.levels)
    {
        grow(level.vertices);
        for (const auto& surface : level.surfaces) grow(surface.vertices);
    }
    if (low.x <= high.x) { result.minimum = low; result.maximum = high; }
    return true;
}

bool BakeBuildingFarShell(const BuildingAssembly& building, const BuildingFarMeshSettings& settings,
    BuildingFarMeshLevel& level, std::string& error)
{
    level = {};
    FarSource gathered;
    if (!GatherFarSource(building, settings, true, gathered, error)) return false;
    const auto& kit = gathered.kit;
    const bool clearGlass = gathered.clearGlass;
    const auto& placements = gathered.placements;
    const auto& floorParts = gathered.floorParts;
    // The facade shell (R4): each bay with a far card is that card where the bay stands (kept,
    // on the card's material, so its windows stay where the building's are); every other
    // shell piece (bays without a card, corners, crowns, roofs, rooftop heads) is clustered at
    // the shell's part distance, without its glass; a prism of the outline in the glass
    // colour, set in by backingInset, closes the building behind the cards' cut-outs.
    // A curtain wall over real floors (its clear glass is Fresnel glass) is open instead: no
    // cards (they paint the glass opaque) and no prism; its bays' panes keep their glass
    // material and its floor slabs stay behind them, so whoever stands behind the glass is
    // seen as up close (the kit's far cards hid them).
    const bool openShell = clearGlass && LoadSurface(kit->clearGlassMaterial)->fresnel;
    std::map<std::string, size_t> surfaceOf;
    const auto keep = [&](const std::string& material) -> BuildingFarMeshLevel::Surface& {
        auto [entry, added] = surfaceOf.try_emplace(material, level.surfaces.size());
        if (added) level.surfaces.push_back({material, {}, {}});
        return level.surfaces[entry->second];
    };
    const auto keepMesh = [&](BuildingFarMeshLevel::Surface& kept, const SourceMesh& source, const glm::mat4& transform) {
        const glm::mat3 normalMatrix = glm::inverseTranspose(glm::mat3(transform));
        const uint32_t base = uint32_t(kept.vertices.size());
        for (const auto& vertex : source.vertices)
        {
            Mesh::Vertex out = vertex;
            const glm::vec3 p(transform * glm::vec4(vertex.pos[0], vertex.pos[1], vertex.pos[2], 1.f));
            glm::vec3 n = normalMatrix * glm::vec3(vertex.normal[0], vertex.normal[1], vertex.normal[2]);
            if (glm::length(n) > 0.f) n = glm::normalize(n);
            for (int k = 0; k < 3; ++k) { out.pos[k] = p[k]; out.normal[k] = n[k]; }
            kept.vertices.push_back(out);
        }
        for (const uint32_t index : source.indices) kept.indices.push_back(base + index);
    };
    std::vector<BuildingModulePlacement> others;
    for (const auto& placement : placements)
    {
        std::string card;
        if (!openShell && placement.face >= 0 && !placement.overlay)
            if (const auto chain = kit->lods.find(placement.mesh); chain != kit->lods.end())
                for (auto it = chain->second.rbegin(); it != chain->second.rend(); ++it)
                    if (!it->empty()) { card = *it; break; }
        const auto material = card.empty() ? kit->lodMaterials.end() : kit->lodMaterials.find(card);
        if (material == kit->lodMaterials.end()) { others.push_back(placement); continue; }
        const auto source = LoadSource(card);
        if (!source->indices.empty()) keepMesh(keep(material->second), *source, placement.Matrix());
    }
    Clusterer clusterer(settings.shell.cluster);
    const auto addTriangle = [&](const glm::vec3 (&p)[3], const glm::vec3& colour) {
        const glm::vec3 c[3] = {colour, colour, colour};
        clusterer.Add(p, c);
    };
    auto parts = building.DrawParts(*kit, others, true, false, false, false);
    if (openShell)
        for (auto& part : floorParts) parts.push_back(part);
    for (const auto& part : parts)
    {
        if (!part.transforms || part.transforms->empty() || !PartShows(part, settings.shell.partsSample)) continue;
        const auto surface = LoadSurface(part.material);
        if (surface->glass && !openShell) continue;
        const auto source = LoadSource(part.mesh);
        if (source->indices.empty()) continue;
        for (const auto& transform : *part.transforms)
        {
            if (surface->kept || surface->glass) { keepMesh(keep(part.material), *source, transform); continue; }
            for (size_t i = 0; i + 2 < source->indices.size(); i += 3)
            {
                glm::vec3 p[3], c[3];
                for (int k = 0; k < 3; ++k)
                {
                    const auto& vertex = source->vertices[source->indices[i + size_t(k)]];
                    p[k] = glm::vec3(transform * glm::vec4(vertex.pos[0], vertex.pos[1], vertex.pos[2], 1.f));
                    c[k] = surface->Sample({vertex.uv[0], vertex.uv[1]});
                    if (surface->vertexColours) c[k] *= glm::vec3(vertex.color[0], vertex.color[1], vertex.color[2]);
                }
                clusterer.Add(p, c);
            }
        }
    }
    const auto backing = openShell ? std::vector<glm::vec3>{}
        : BuildingShadowProxyTriangles(*kit, building.Spec(), settings.shell.backingInset);
    for (size_t i = 0; i + 2 < backing.size(); i += 3)
        addTriangle({backing[i], backing[i + 1], backing[i + 2]}, settings.glassColour);
    clusterer.Write(level.vertices, level.indices);
    return true;
}
namespace
{
constexpr uint64_t CellMagic = 0x31485345524146ull;   // "FARESH1" (little endian)
constexpr uint32_t CellVersion = 2;

struct Writer
{
    std::string bytes;
    template<class T> void Put(const T& value) { bytes.append(reinterpret_cast<const char*>(&value), sizeof(T)); }
    void PutString(const std::string& text) { Put(uint32_t(text.size())); bytes += text; }
};

struct Reader
{
    const uint8_t* data;
    size_t size, at = 0;
    bool ok = true;
    template<class T> T Get()
    {
        T value{};
        if (at + sizeof(T) > size) { ok = false; return value; }
        std::memcpy(&value, data + at, sizeof(T));
        at += sizeof(T);
        return value;
    }
    std::string GetString()
    {
        const uint32_t length = Get<uint32_t>();
        if (!ok || at + length > size) { ok = false; return {}; }
        std::string text(reinterpret_cast<const char*>(data + at), length);
        at += length;
        return text;
    }
    bool Fits(uint64_t count, size_t each) { return ok && count <= (size - at) / std::max<size_t>(each, 1); }
};

uint8_t EncodeColour(float linear)
{
    linear = std::clamp(linear, 0.f, 1.f);
    const float v = linear <= .0031308f ? linear * 12.92f : 1.055f * std::pow(linear, 1.f / 2.4f) - .055f;
    return uint8_t(std::clamp(v * 255.f + .5f, 0.f, 255.f));
}

int8_t EncodeNormal(float value) { return int8_t(std::clamp(value * 127.f, -127.f, 127.f)); }

// Streams that compress well: positions quantized to 16 bits in the building's bounds and
// delta coded per axis (vertices come in first-use order, so neighbours are near), normals
// and colours each in their own run, indices as zigzag deltas in varints.
void PutVarint(Writer& w, uint64_t value)
{
    while (value >= 0x80) { w.bytes += char(uint8_t(value) | 0x80); value >>= 7; }
    w.bytes += char(uint8_t(value));
}

uint64_t GetVarint(Reader& r)
{
    uint64_t value = 0;
    for (int shift = 0; shift < 64; shift += 7)
    {
        const uint8_t byte = r.Get<uint8_t>();
        if (!r.ok) return 0;
        value |= uint64_t(byte & 0x7f) << shift;
        if (!(byte & 0x80)) return value;
    }
    r.ok = false;
    return 0;
}

void PutIndices(Writer& w, const std::vector<uint32_t>& indices)
{
    w.Put(uint32_t(indices.size()));
    int64_t previous = 0;
    for (const uint32_t index : indices)
    {
        const int64_t delta = int64_t(index) - previous;
        previous = index;
        PutVarint(w, uint64_t((delta << 1) ^ (delta >> 63)));
    }
}

bool GetIndices(Reader& r, std::vector<uint32_t>& indices, uint32_t vertexCount)
{
    const uint32_t count = r.Get<uint32_t>();
    if (!r.Fits(count, 1)) return false;
    indices.resize(count);
    int64_t previous = 0;
    for (auto& index : indices)
    {
        const uint64_t coded = GetVarint(r);
        previous += int64_t(coded >> 1) ^ -int64_t(coded & 1);
        if (!r.ok || previous < 0 || previous >= int64_t(vertexCount)) return false;
        index = uint32_t(previous);
    }
    return true;
}

struct Quantizer
{
    glm::vec3 low, step;
    Quantizer(const glm::vec3& minimum, const glm::vec3& maximum)
        : low(minimum), step(glm::max(maximum - minimum, glm::vec3(0.f)) / 65535.f) {}
    uint16_t Encode(float value, int axis) const
    {
        return step[axis] > 0.f ? uint16_t(std::clamp((value - low[axis]) / step[axis] + .5f, 0.f, 65535.f)) : 0;
    }
    float Decode(uint16_t value, int axis) const { return low[axis] + float(value) * step[axis]; }
};

void PutColours(Writer& w, const std::vector<Mesh::Vertex>& vertices)
{
    for (const auto& vertex : vertices)
    {
        const uint8_t colour[4] = {EncodeColour(vertex.color[0]), EncodeColour(vertex.color[1]), EncodeColour(vertex.color[2]),
            uint8_t(std::clamp(vertex.color[3] * 255.f + .5f, 0.f, 255.f))};
        w.Put(colour);
    }
}

void PutVertices(Writer& w, const std::vector<Mesh::Vertex>& vertices, const Quantizer& q, bool uvs)
{
    w.Put(uint32_t(vertices.size()));
    for (int axis = 0; axis < 3; ++axis)
    {
        uint16_t previous = 0;
        for (const auto& vertex : vertices)
        {
            const uint16_t value = q.Encode(vertex.pos[axis], axis);
            w.Put(uint16_t(value - previous));
            previous = value;
        }
    }
    for (int axis = 0; axis < 3; ++axis)
        for (const auto& vertex : vertices) w.Put(EncodeNormal(vertex.normal[axis]));
    PutColours(w, vertices);
    if (uvs)
        for (const auto& vertex : vertices) { w.Put(vertex.uv[0]); w.Put(vertex.uv[1]); }
}

bool GetVertices(Reader& r, std::vector<Mesh::Vertex>& vertices, const Quantizer& q, bool uvs)
{
    const uint32_t count = r.Get<uint32_t>();
    if (!r.Fits(count, uvs ? 21 : 13)) return false;
    vertices.assign(count, Mesh::Vertex{});
    for (int axis = 0; axis < 3; ++axis)
    {
        uint16_t value = 0;
        for (auto& vertex : vertices)
        {
            value = uint16_t(value + r.Get<uint16_t>());
            vertex.pos[axis] = q.Decode(value, axis);
        }
    }
    for (int axis = 0; axis < 3; ++axis)
        for (auto& vertex : vertices) vertex.normal[axis] = r.Get<int8_t>() / 127.f;
    for (auto& vertex : vertices)
    {
        const auto colour = r.Get<std::array<uint8_t, 4>>();
        for (int k = 0; k < 3; ++k) vertex.color[k] = SrgbToLinear(colour[size_t(k)]);
        vertex.color[3] = colour[3] / 255.f;
    }
    if (uvs)
        for (auto& vertex : vertices) { vertex.uv[0] = r.Get<float>(); vertex.uv[1] = r.Get<float>(); }
    return r.ok;
}
}

uint64_t BuildingFarMeshCellKey(std::vector<uint64_t> buildingKeys)
{
    std::sort(buildingKeys.begin(), buildingKeys.end());
    uint64_t hash = 1469598103934665603ull;
    for (const uint64_t key : buildingKeys) hash ^= key + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2);
    return hash;
}

std::string BuildingFarMeshCellPath(const std::string& directory, uint64_t cellKey)
{
    char name[40];
    std::snprintf(name, sizeof(name), "%016llx.farmesh", static_cast<unsigned long long>(cellKey));
    return (std::filesystem::path(directory) / name).string();
}

bool WriteBuildingFarMeshCell(const std::string& path, const BuildingFarMeshCell& cell)
{
    Writer w;
    w.Put(uint32_t(cell.buildings.size()));
    for (size_t b = 0; b < cell.buildings.size(); ++b)
    {
        const auto& building = cell.buildings[b];
        w.Put(b < cell.keys.size() ? cell.keys[b] : uint64_t(0));
        w.Put(building.minimum); w.Put(building.maximum);
        w.Put(building.sourceTriangles);
        w.Put(uint32_t(building.levels.size()));
        const Quantizer q(building.minimum, building.maximum);
        for (const auto& level : building.levels)
        {
            PutVertices(w, level.vertices, q, false);
            PutIndices(w, level.indices);
            w.Put(uint32_t(level.surfaces.size()));
            for (const auto& surface : level.surfaces)
            {
                w.PutString(surface.material);
                PutVertices(w, surface.vertices, q, true);
                PutIndices(w, surface.indices);
            }
        }
    }
    mz_ulong stored = mz_compressBound(mz_ulong(w.bytes.size()));
    std::vector<uint8_t> compressed(stored);
    if (mz_compress2(compressed.data(), &stored, reinterpret_cast<const uint8_t*>(w.bytes.data()),
            mz_ulong(w.bytes.size()), 6) != MZ_OK)
        return false;
    std::error_code error;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), error);
    const std::string temporary = path + ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        const uint64_t raw = w.bytes.size();
        out.write(reinterpret_cast<const char*>(&CellMagic), 8);
        out.write(reinterpret_cast<const char*>(&CellVersion), 4);
        out.write(reinterpret_cast<const char*>(&raw), 8);
        out.write(reinterpret_cast<const char*>(compressed.data()), std::streamsize(stored));
        if (!out) return false;
    }
    std::filesystem::rename(temporary, path, error);
    if (error)
    {
        error.clear();
        std::filesystem::remove(path, error);
        error.clear();
        std::filesystem::rename(temporary, path, error);
        if (error) { std::filesystem::remove(temporary, error); return false; }
    }
    return true;
}

bool ReadBuildingFarMeshCell(const std::string& path, BuildingFarMeshCell& cell)
{
    cell = {};
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    uint64_t magic = 0, raw = 0;
    uint32_t version = 0;
    in.read(reinterpret_cast<char*>(&magic), 8);
    in.read(reinterpret_cast<char*>(&version), 4);
    in.read(reinterpret_cast<char*>(&raw), 8);
    if (!in || magic != CellMagic || version != CellVersion || raw > (uint64_t(4) << 30)) return false;
    const std::vector<uint8_t> compressed((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::vector<uint8_t> bytes(raw);
    mz_ulong size = mz_ulong(raw);
    if (mz_uncompress(bytes.data(), &size, compressed.data(), mz_ulong(compressed.size())) != MZ_OK || size != raw) return false;
    Reader r{bytes.data(), bytes.size()};
    const uint32_t count = r.Get<uint32_t>();
    if (!r.Fits(count, 40)) return false;
    cell.keys.resize(count);
    cell.buildings.resize(count);
    for (uint32_t b = 0; b < count && r.ok; ++b)
    {
        auto& building = cell.buildings[b];
        cell.keys[b] = r.Get<uint64_t>();
        building.minimum = r.Get<glm::vec3>();
        building.maximum = r.Get<glm::vec3>();
        building.sourceTriangles = r.Get<uint64_t>();
        const uint32_t levels = r.Get<uint32_t>();
        if (!r.Fits(levels, 12)) return false;
        building.levels.resize(levels);
        const Quantizer q(building.minimum, building.maximum);
        for (auto& level : building.levels)
        {
            if (!GetVertices(r, level.vertices, q, false) ||
                !GetIndices(r, level.indices, uint32_t(level.vertices.size())))
                return false;
            const uint32_t surfaces = r.Get<uint32_t>();
            if (!r.Fits(surfaces, 12)) return false;
            level.surfaces.resize(surfaces);
            for (auto& surface : level.surfaces)
            {
                surface.material = r.GetString();
                if (!GetVertices(r, surface.vertices, q, true) ||
                    !GetIndices(r, surface.indices, uint32_t(surface.vertices.size())))
                    return false;
            }
        }
    }
    return r.ok;
}

std::string BuildingFarShellCellPath(const std::string& directory, const std::vector<uint64_t>& shellKeys)
{
    return BuildingFarMeshCellPath(directory, BuildingFarMeshCellKey(shellKeys));
}

bool ReadBuildingFarShellCell(const std::string& directory, const std::vector<uint64_t>& shellKeys,
    BuildingFarMeshCell& cell)
{
    return ReadBuildingFarMeshCell(BuildingFarShellCellPath(directory, shellKeys), cell) && cell.keys == shellKeys &&
        cell.buildings.size() == shellKeys.size();
}

bool WriteBuildingFarShellCell(const std::string& directory, const BuildingFarMeshCell& cell)
{
    return WriteBuildingFarMeshCell(BuildingFarShellCellPath(directory, cell.keys), cell);
}

void AppendBuildingFarShells(BuildingFarMeshCell& cell, const BuildingFarMeshCell& shells)
{
    for (size_t i = 0; i < cell.buildings.size() && i < shells.buildings.size(); ++i)
    {
        auto& building = cell.buildings[i];
        const auto& source = shells.buildings[i];
        if (building.levels.empty() || source.levels.empty() || source.levels[0].Triangles() == 0) continue;
        building.levels.push_back(source.levels[0]);
        if (source.minimum.x <= source.maximum.x)
        {
            building.minimum = glm::min(building.minimum, source.minimum);
            building.maximum = glm::max(building.maximum, source.maximum);
        }
    }
}

BuildingFarMesh BakeBuildingFarShellMesh(const BuildingAssembly& building, const BuildingFarMeshSettings& settings)
{
    BuildingFarMesh mesh;
    BuildingFarMeshLevel shell;
    std::string error;
    if (!BakeBuildingFarShell(building, settings, shell, error)) return mesh;
    glm::vec3 low(std::numeric_limits<float>::max()), high(-std::numeric_limits<float>::max());
    const auto grow = [&](const std::vector<Mesh::Vertex>& vertices) {
        for (const auto& vertex : vertices)
        {
            low = glm::min(low, glm::vec3(vertex.pos[0], vertex.pos[1], vertex.pos[2]));
            high = glm::max(high, glm::vec3(vertex.pos[0], vertex.pos[1], vertex.pos[2]));
        }
    };
    grow(shell.vertices);
    for (const auto& surface : shell.surfaces) grow(surface.vertices);
    if (low.x > high.x) return mesh;
    mesh.minimum = low;
    mesh.maximum = high;
    mesh.levels.push_back(std::move(shell));
    return mesh;
}
}
