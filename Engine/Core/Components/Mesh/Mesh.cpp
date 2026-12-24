#include "Core/Rendering/RenderJobs.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Terrain/Data/TerrainSurfaceWinding.h"
#include "Core/Rendering/Instancing/SharedMeshBuffers.h"
#include "Core/Threading/JobScheduler.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Model/MeshPackAsset.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Inspection/IInspectorUi.h"
#include <fstream>
#include <algorithm>
#include <exception>
#include <sstream>
#include <array>
#include <filesystem>
#include <stdexcept>
#include <cstring>
#include <cstdio>
#include <cmath>
#include <chrono>
#include <limits>
#include <mutex>
#include <unordered_map>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <glm/gtc/quaternion.hpp>
#ifdef _WIN32
#define NOMINMAX
#include <Windows.h>
#endif

namespace Engine::Components
{
namespace
{
// The largest world length per UV unit over a mesh's triangles, UV sets 0 and 1
// (Mesh::GetTextureUvWorldScale). Large meshes are measured in chunks on the
// render jobs, each chunk's maximum combined after (the same result): a mesh's
// first draw measured every triangle on the simulation thread, up to 14 ms a
// frame in the city (2026-12-07). ENGINE_UV_SCALE_PARALLEL=0: serial (A/B).
template<class V> std::array<float,2> MeasureUvWorldScale(const std::vector<V>& vertices, const std::vector<uint32_t>& indices)
{
    static const bool parallel=[] { const char* v=std::getenv("ENGINE_UV_SCALE_PARALLEL"); return !(v && v[0]=='0'); }();
    const size_t count=indices.empty() ? vertices.size():indices.size();
    const auto range=[&](size_t first,size_t last,glm::vec2& scale) {
        for(size_t triangle=first;triangle+2<last;triangle+=3)
        {
            const size_t ia=indices.empty()?triangle:indices[triangle];
            const size_t ib=indices.empty()?triangle+1:indices[triangle+1];
            const size_t ic=indices.empty()?triangle+2:indices[triangle+2];
            if(std::max({ia,ib,ic})>=vertices.size()) continue;
            const auto& a=vertices[ia];const auto& b=vertices[ib];const auto& c=vertices[ic];
            const glm::vec3 e1(b.pos[0]-a.pos[0],b.pos[1]-a.pos[1],b.pos[2]-a.pos[2]);
            const glm::vec3 e2(c.pos[0]-a.pos[0],c.pos[1]-a.pos[1],c.pos[2]-a.pos[2]);
            for(uint32_t set=0;set<2;++set)
            {
                const auto uv=[&](const V& v) {
                    if constexpr(std::is_same_v<V,Mesh::Vertex>)
                        if(set) return glm::vec2(v.uv1[0],v.uv1[1]);
                    return glm::vec2(v.uv[0],v.uv[1]);
                };
                const glm::vec2 u=uv(b)-uv(a),v=uv(c)-uv(a);
                const float determinant=u.x*v.y-u.y*v.x;
                if(std::abs(determinant)<1e-12f) continue;
                const glm::vec3 du=(e1*v.y-e2*u.y)/determinant;
                const glm::vec3 dv=(e2*u.x-e1*v.x)/determinant;
                scale[set]=std::max(scale[set],std::sqrt(glm::dot(du,du)+glm::dot(dv,dv)));
            }
        }
    };
    std::array<float,2> result{0.f,0.f};
    constexpr size_t ChunkTriangles=2048;
    const size_t chunks=(count/3+ChunkTriangles-1)/ChunkTriangles;
    if(!parallel || chunks<2) { glm::vec2 scale(0.f); range(0,count,scale); result={scale[0],scale[1]}; }
    else
    {
        std::vector<glm::vec2> scales(chunks,glm::vec2(0.f));
        Engine::Rendering::RenderJobs::Get().For(chunks,1,[&](size_t chunk) {
            range(chunk*ChunkTriangles*3,std::min(count,(chunk+1)*ChunkTriangles*3),scales[chunk]); });
        for(const auto& scale:scales)
            for(int set=0;set<2;++set) result[set]=std::max(result[set],scale[set]);
    }
    for(auto& scale:result) if(!(scale>0.f) || !std::isfinite(scale)) scale=std::numeric_limits<float>::infinity();
    return result;
}
}

bool Mesh::PrecomputeTextureUvWorldScale()
{
    // ENGINE_UV_SCALE_PRECOMPUTE=0: measured at the first draw only (A/B).
    static const bool enabled=[] { const char* v=std::getenv("ENGINE_UV_SCALE_PRECOMPUTE"); return !(v && v[0]=='0'); }();
    return enabled;
}

std::array<float,2> Mesh::MeasureTextureUvWorldScale(const std::vector<TerrainVertex>& vertices, const std::vector<uint32_t>& indices)
{
    return MeasureUvWorldScale(vertices,indices);
}

float Mesh::GetTextureUvWorldScale(uint32_t uvSet) const
{
    if (m_instanceSource) return m_instanceSource->GetTextureUvWorldScale(uvSet);
    if (m_textureUvRevision != m_authoredGeometryRevision)
    {
        m_textureUvScale=!m_terrainVertices.empty() ? MeasureUvWorldScale(m_terrainVertices,m_indices)
            : MeasureUvWorldScale(m_vertices,m_indices);
        m_textureUvRevision=m_authoredGeometryRevision;
    }
    return m_textureUvScale[std::min(1u,uvSet)];
}

Mesh::Mesh()
{
    SetTypeName(COMPONENT_TYPE_NAME(Mesh));
    RegisterField("file", m_filePath);
    RegisterField("foliageWindStrength",foliageWindStrength,"Foliage");
    RegisterField("foliageWindTree",foliageWindTree,"Foliage");
    RegisterField("deformationBoundsPadding",deformationBoundsPadding,"Rendering");
    RegisterField("useLightProbes",useLightProbes,"Lighting");
    RegisterField("shadowUpdates",shadowUpdates,"Shadows");
    RegisterField("gpuLodSelection",gpuLodSelection,"LOD");
    RegisterField("gpuLod1Distance",gpuLod1Distance,"LOD");
    RegisterField("ownLodDistances",ownLodDistances,"LOD");
    RegisterField("screenLodSelection",screenLodSelection,"LOD");
    RegisterField("distanceLodOverride",distanceLodOverride,"LOD");
    RegisterField("screenLod1Pixels",screenLod1Pixels,"LOD");
    RegisterField("screenLod2Pixels",screenLod2Pixels,"LOD");
    RegisterField("screenLodHysteresis",screenLodHysteresis,"LOD");
    RegisterField("gpuLod2Distance",gpuLod2Distance,"LOD");
}

#ifndef ENGINE_ASSETS_PATH
#define ENGINE_ASSETS_PATH "Engine/Core/Assets/"
#endif

namespace
{
// The resolution (and whether it found a file), without the cache below.
std::pair<std::string, bool> ResolveFilePathUncached(const std::string& path)
{
    const std::filesystem::path requested(path);
    if (std::filesystem::exists(requested))
        return {requested.lexically_normal().generic_string(), true};

    // Bundled assets may carry absolute paths from the checkout that authored
    // them. Resolve only paths under the built-in asset root in this checkout.
    const std::string generic = requested.generic_string();
    constexpr std::string_view marker = "Engine/Core/Assets/";
    const size_t root = generic.find(marker);
    if (root != std::string::npos)
    {
        const std::filesystem::path relocated =
            std::filesystem::path(ENGINE_ASSETS_PATH) /
            generic.substr(root + marker.size());
        if (std::filesystem::exists(relocated))
            return {relocated.lexically_normal().generic_string(), true};
    }

    // Scenes distributed with a project deliberately store portable paths such
    // as Assets/Mesh/cube.obj. In the project-free Engine Sandbox, resolve that
    // same path against the built-in template assets instead.
    const std::filesystem::path projectAssets("Assets");
    const std::filesystem::path relativeAsset = requested.lexically_relative(projectAssets);
    if (!relativeAsset.empty() && *relativeAsset.begin() != "..")
    {
        const std::filesystem::path engineAsset =
            std::filesystem::path(ENGINE_ASSETS_PATH) / relativeAsset;
        if (std::filesystem::exists(engineAsset))
            return {engineAsset.lexically_normal().generic_string(), true};
    }

    return {requested.lexically_normal().generic_string(), false};
}
}

// Cached: terrain archives, prefab levels and material textures resolve the
// same paths every frame, and each resolution asks the filesystem up to three
// times (~2 % of the simulation thread while moving, 2026-11-28). A path that
// found its file keeps its answer; one that did not is asked again after a
// second (a file being written appears).
std::string Mesh::ResolveFilePath(const std::string& path)
{
    struct Entry { std::string resolved; bool found = false; std::chrono::steady_clock::time_point checked{}; };
    static std::mutex mutex;
    // Never destroyed, as NativeMeshCache: background mesh reads may still resolve at exit.
    static auto& cache = *new std::unordered_map<std::string, Entry>;
    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard lock(mutex);
        const auto hit = cache.find(path);
        if (hit != cache.end() && (hit->second.found || now - hit->second.checked < std::chrono::seconds(1)))
            return hit->second.resolved;
    }
    auto [resolved, found] = ResolveFilePathUncached(path);
    std::lock_guard lock(mutex);
    cache[path] = Entry{resolved, found, now};
    return resolved;
}

// The GPU buffers of one decoded native mesh file, for every Mesh loaded from it
// (see InstallFileBuffers). Weak: the meshes own them.
struct Mesh::FileBuffers
{
    std::mutex mutex;
    IGraphicsBufferFactory* factory = nullptr;
    std::weak_ptr<IGraphicsBuffer> vertex, index;
    bool surface = false;
};

namespace
{
constexpr uint32_t kNativeMeshMagic = 0x4853454d; // "MESH"
constexpr uint32_t kNativeMeshVersion = 7;
constexpr float kPi = 3.14159265358979323846f;

// Decoded native meshes by resolved path. A city cell loads the same door,
// furniture and LOD files for every instance (each object's own LoadFromFile
// and its authored levels): reading and validating them again was ~25 % of the
// simulation thread while cells streamed in (2026-12-04). An entry is checked
// against the file's write time at most once a second, so a re-exported file
// loads anew; the least recently used entries go past the byte limit.
struct NativeMeshGeometry
{
    std::vector<Mesh::Vertex> vertices;
    std::vector<uint32_t> indices;
    // Its buffers once a mesh made them: the copies skip conversion, hashing and the
    // byte comparison of AcquireMeshBuffer (~10 % of the simulation thread in the city).
    std::shared_ptr<Mesh::FileBuffers> buffers = std::make_shared<Mesh::FileBuffers>();
};
class NativeMeshCache
{
public:
    // Never destroyed: the part mesh reader thread (InstancedPartDraws.cpp) may still be
    // storing a read while static destructors run at exit.
    static NativeMeshCache& Get() { static NativeMeshCache* cache = new NativeMeshCache; return *cache; }

    std::shared_ptr<const NativeMeshGeometry> Find(const std::filesystem::path& path)
    {        const std::string key = path.generic_string();
        const auto now = std::chrono::steady_clock::now();
        std::unique_lock lock(m_mutex);
        const auto found = m_entries.find(key);
        if (found == m_entries.end()) return {};
        if (now - found->second.checked >= std::chrono::seconds(1))
        {
            const auto written = found->second.written;
            lock.unlock();
            const auto current = WriteTime(path);
            lock.lock();
            const auto again = m_entries.find(key);
            if (again == m_entries.end()) return {};
            if (current != written) { Erase(again); return {}; }
            again->second.checked = now;
        }
        auto& entry = m_entries.find(key)->second;
        entry.used = ++m_clock;
        return entry.geometry;
    }

    void Store(const std::filesystem::path& path, std::shared_ptr<const NativeMeshGeometry> geometry)
    {
        const size_t bytes = geometry->vertices.size() * sizeof(Mesh::Vertex) +
            geometry->indices.size() * sizeof(uint32_t);
        if (bytes > kLimit / 8) return;   // a huge one-off mesh is not worth holding
        const auto written = WriteTime(path);
        std::lock_guard lock(m_mutex);
        const std::string key = path.generic_string();
        if (const auto old = m_entries.find(key); old != m_entries.end()) Erase(old);
        m_entries[key] = Entry{std::move(geometry), bytes, written, std::chrono::steady_clock::now(), ++m_clock};
        m_bytes += bytes;
        while (m_bytes > kLimit && !m_entries.empty())
        {
            auto oldest = m_entries.begin();
            for (auto it = m_entries.begin(); it != m_entries.end(); ++it)
                if (it->second.used < oldest->second.used) oldest = it;
            Erase(oldest);
        }
    }

    void Clear()
    {
        std::lock_guard lock(m_mutex);
        m_entries.clear();
        m_bytes = 0;
    }

private:
    // Engine-internal memory bound, not a look or behaviour setting.
    static constexpr size_t kLimit = size_t(512) << 20;
    struct Entry
    {
        std::shared_ptr<const NativeMeshGeometry> geometry;
        size_t bytes = 0;
        std::filesystem::file_time_type written{};
        std::chrono::steady_clock::time_point checked{};
        uint64_t used = 0;
    };
    static std::filesystem::file_time_type WriteTime(const std::filesystem::path& path)
    {
        std::error_code error;   // a mesh inside a .meshpack has no file of its own
        const auto time = std::filesystem::last_write_time(path, error);
        return error ? std::filesystem::file_time_type{} : time;
    }
    void Erase(std::unordered_map<std::string, Entry>::iterator it)
    {
        m_bytes -= it->second.bytes;
        m_entries.erase(it);
    }
    std::mutex m_mutex;
    std::unordered_map<std::string, Entry> m_entries;
    size_t m_bytes = 0;
    uint64_t m_clock = 0;
};
struct LegacyVertexV2
{
    float pos[3], normal[3], uv[2], tangent[4];
};
struct LegacyVertexV3
{
    float pos[3], normal[3], uv[2], tangent[4], uv1[2], color[4];
};
struct LegacyVertexV5
{
    float pos[3], normal[3], uv[2], tangent[4], uv1[2], color[4];
    float joints0[4], weights0[4], joints1[4], weights1[4];
};
static_assert(sizeof(LegacyVertexV5) == 136);
struct LegacyVertexV6
{
    LegacyVertexV5 base;
    float uvChannels[5][4];
};
static_assert(sizeof(LegacyVertexV6) == 216);

Mesh::Vertex SphereVertex(float longitude, float latitude, float u, float v)
{
    const float sinLatitude = std::sin(latitude);
    const glm::vec3 normal(
        sinLatitude * std::cos(longitude),
        std::cos(latitude),
        sinLatitude * std::sin(longitude));
    const glm::vec3 tangent(-std::sin(longitude), 0.f, std::cos(longitude));
    Mesh::Vertex vertex{};
    vertex.pos[0] = normal.x * 0.5f;
    vertex.pos[1] = normal.y * 0.5f;
    vertex.pos[2] = normal.z * 0.5f;
    vertex.normal[0] = normal.x;
    vertex.normal[1] = normal.y;
    vertex.normal[2] = normal.z;
    vertex.uv[0] = u;
    vertex.uv[1] = v;
    vertex.tangent[0] = tangent.x;
    vertex.tangent[1] = tangent.y;
    vertex.tangent[2] = tangent.z;
    vertex.tangent[3] = 1.f;
    return vertex;
}

// Tangents for a triangle list without authored ones (OBJ). T follows +U and
// w orients cross(N, T) along +V, matching the procedural sphere and the
// shader's bitangent = cross(N, T) * w. Corners with identical position,
// normal and UV share one accumulated frame so curved primitives stay smooth.
void GenerateTriangleTangents(std::vector<Mesh::Vertex>& vertices)
{
    struct Key
    {
        float data[8];
        bool operator==(const Key& other) const { return std::memcmp(data, other.data, sizeof(data)) == 0; }
    };
    struct KeyHash
    {
        size_t operator()(const Key& key) const
        {
            size_t hash = 0;
            for (float value : key.data)
            {
                uint32_t bits = 0;
                std::memcpy(&bits, &value, sizeof(bits));
                hash = hash * 1099511628211ull ^ bits;
            }
            return hash;
        }
    };
    struct Frame { glm::vec3 tangent{0.f}, bitangent{0.f}; };
    std::unordered_map<Key, Frame, KeyHash> frames;
    const auto keyOf = [](const Mesh::Vertex& v) {
        Key key{};
        std::memcpy(key.data, v.pos, sizeof(float) * 3);
        std::memcpy(key.data + 3, v.normal, sizeof(float) * 3);
        std::memcpy(key.data + 6, v.uv, sizeof(float) * 2);
        return key;
    };
    for (size_t i = 0; i + 2 < vertices.size(); i += 3)
    {
        const auto& a = vertices[i];
        const auto& b = vertices[i + 1];
        const auto& c = vertices[i + 2];
        const glm::vec3 e1(b.pos[0] - a.pos[0], b.pos[1] - a.pos[1], b.pos[2] - a.pos[2]);
        const glm::vec3 e2(c.pos[0] - a.pos[0], c.pos[1] - a.pos[1], c.pos[2] - a.pos[2]);
        const float du1 = b.uv[0] - a.uv[0], dv1 = b.uv[1] - a.uv[1];
        const float du2 = c.uv[0] - a.uv[0], dv2 = c.uv[1] - a.uv[1];
        const float det = du1 * dv2 - du2 * dv1;
        if (std::abs(det) < 1e-12f) continue; // no UV mapping on this face
        // Area-weighted (unnormalised) so large faces dominate shared corners.
        const float sign = det < 0.f ? -1.f : 1.f;
        const glm::vec3 tangent = (e1 * dv2 - e2 * dv1) * sign;
        const glm::vec3 bitangent = (e2 * du1 - e1 * du2) * sign;
        for (size_t corner = 0; corner < 3; ++corner)
        {
            auto& frame = frames[keyOf(vertices[i + corner])];
            frame.tangent += tangent;
            frame.bitangent += bitangent;
        }
    }
    for (auto& vertex : vertices)
    {
        const auto found = frames.find(keyOf(vertex));
        if (found == frames.end()) continue;
        glm::vec3 normal(vertex.normal[0], vertex.normal[1], vertex.normal[2]);
        if (glm::dot(normal, normal) < 1e-12f) continue;
        normal = glm::normalize(normal);
        glm::vec3 tangent = found->second.tangent - normal * glm::dot(normal, found->second.tangent);
        if (glm::dot(tangent, tangent) < 1e-12f) continue;
        tangent = glm::normalize(tangent);
        const float w = glm::dot(glm::cross(normal, tangent), found->second.bitangent) < 0.f ? -1.f : 1.f;
        vertex.tangent[0] = tangent.x;
        vertex.tangent[1] = tangent.y;
        vertex.tangent[2] = tangent.z;
        vertex.tangent[3] = w;
    }
}

std::vector<Mesh::Vertex> GenerateSmoothSphere()
{
    constexpr uint32_t longitudeSegments = 48;
    constexpr uint32_t latitudeSegments = 24;
    std::vector<Mesh::Vertex> vertices;
    vertices.reserve(longitudeSegments * (latitudeSegments - 1) * 6);

    auto emitTriangle = [&](Mesh::Vertex first, Mesh::Vertex second,
                            Mesh::Vertex third)
    {
        const glm::vec3 a(first.pos[0], first.pos[1], first.pos[2]);
        const glm::vec3 b(second.pos[0], second.pos[1], second.pos[2]);
        const glm::vec3 c(third.pos[0], third.pos[1], third.pos[2]);
        if (glm::dot(glm::cross(b - a, c - a), a + b + c) < 0.f)
            std::swap(second, third);
        vertices.push_back(first);
        vertices.push_back(second);
        vertices.push_back(third);
    };

    for (uint32_t latitudeIndex = 0;
         latitudeIndex < latitudeSegments; ++latitudeIndex)
    {
        const float v0 = static_cast<float>(latitudeIndex) / latitudeSegments;
        const float v1 = static_cast<float>(latitudeIndex + 1) / latitudeSegments;
        const float latitude0 = v0 * kPi;
        const float latitude1 = v1 * kPi;
        for (uint32_t longitudeIndex = 0;
             longitudeIndex < longitudeSegments; ++longitudeIndex)
        {
            const float u0 = static_cast<float>(longitudeIndex) / longitudeSegments;
            const float u1 = static_cast<float>(longitudeIndex + 1) / longitudeSegments;
            const float longitude0 = u0 * 2.f * kPi;
            const float longitude1 = u1 * 2.f * kPi;
            const auto topLeft = SphereVertex(longitude0, latitude0, u0, v0);
            const auto topRight = SphereVertex(longitude1, latitude0, u1, v0);
            const auto bottomLeft = SphereVertex(longitude0, latitude1, u0, v1);
            const auto bottomRight = SphereVertex(longitude1, latitude1, u1, v1);
            if (latitudeIndex != 0)
                emitTriangle(topLeft, bottomLeft, topRight);
            if (latitudeIndex + 1 != latitudeSegments)
                emitTriangle(topRight, bottomLeft, bottomRight);
        }
    }
    return vertices;
}
}

#pragma region OBJ file parsing helpers
static void ParseFaceToken(const std::string& t, int& vi, int& vti, int& vni)
{
    vi = vti = vni = 0;
    size_t a = t.find('/');
    if (a == std::string::npos) { vi = std::stoi(t); return; }
    vi = std::stoi(t.substr(0, a));
    size_t b = t.find('/', a + 1);
    if (b == std::string::npos)
    {
        if (a + 1 < t.size()) vti = std::stoi(t.substr(a + 1));
        return;
    }
    if (b > a + 1) vti = std::stoi(t.substr(a + 1, b - a - 1));
    if (b + 1 < t.size()) vni = std::stoi(t.substr(b + 1));
}

static size_t ResolveObjIndex(int index, size_t count,
    const char* semantic, const std::string& path)
{
    // OBJ indices are one-based; negative values address backward from the
    // elements defined so far. Zero is never valid.
    const int64_t resolved = index > 0
        ? static_cast<int64_t>(index) - 1
        : (index < 0 ? static_cast<int64_t>(count) + index : -1);
    if (resolved < 0 || resolved >= static_cast<int64_t>(count))
    {
        throw std::runtime_error("Mesh: invalid OBJ " +
            std::string(semantic) + " index in " + path);
    }
    return static_cast<size_t>(resolved);
}
#pragma endregion
#pragma region Mesh implementation

bool Mesh::UsesDeferredGraphicsRetirement() const
{
    return Owner && Owner->GetScene() &&
        Owner->GetScene()->IsDeferredGraphicsRetirementEnabled();
}

void Mesh::ReplaceVertexBuffer(std::shared_ptr<IGraphicsBuffer> buffer)
{
    if (m_vertexBuffer != buffer && Owner && Owner->GetScene())
        Owner->GetScene()->RetireGraphicsBuffer(std::move(m_vertexBuffer));
    m_vertexBuffer = std::move(buffer);
    m_surfaceVertexBuffer = false; // set again by the installers that upload SurfaceVertex
}

void Mesh::ReplaceIndexBuffer(std::shared_ptr<IGraphicsBuffer> buffer)
{
    if (m_indexBuffer != buffer && Owner && Owner->GetScene())
        Owner->GetScene()->RetireGraphicsBuffer(std::move(m_indexBuffer));
    m_indexBuffer = std::move(buffer);
}

void Mesh::ReplacePosedVertexBuffer(std::shared_ptr<IGraphicsBuffer> buffer)
{
    if (Owner && Owner->GetScene())
        Owner->GetScene()->RetireGraphicsBuffer(std::move(m_posedVertexBuffer));
    m_posedVertexBuffer = std::move(buffer);
}

void Mesh::ReplaceMorphDeltaBuffer(std::shared_ptr<IGraphicsBuffer> buffer)
{
    if (Owner && Owner->GetScene())
        Owner->GetScene()->RetireGraphicsBuffer(std::move(m_morphDeltaBuffer));
    m_morphDeltaBuffer = std::move(buffer);
}

void Mesh::ReplaceMorphWeightBuffer(std::shared_ptr<IGraphicsBuffer> buffer)
{
    if (Owner && Owner->GetScene())
        Owner->GetScene()->RetireGraphicsBuffer(std::move(m_morphWeightBuffer));
    m_morphWeightBuffer = std::move(buffer);
}

void Mesh::ForgetLoadedFiles()
{
    NativeMeshCache::Get().Clear();
}

bool Mesh::InstallFileBuffers(IGraphicsBufferFactory* bufferFactory)
{    if (!m_fileBuffers || m_fileBuffersRevision != GetConfigurationRevision() ||
        HasMorphTargets() || !m_terrainVertices.empty() || m_vertices.empty())
        return false;
    std::shared_ptr<IGraphicsBuffer> vertex, index;
    bool surface = false;
    {
        std::lock_guard lock(m_fileBuffers->mutex);
        if (m_fileBuffers->factory != bufferFactory) return false;
        vertex = m_fileBuffers->vertex.lock();
        index = m_fileBuffers->index.lock();
        surface = m_fileBuffers->surface;
    }
    if (!vertex || (!m_indices.empty() && !index)) return false;
    const uint64_t stride = surface ? sizeof(Engine::Model::SurfaceVertex) : sizeof(Vertex);
    if (vertex->GetSize() < m_vertices.size() * stride) return false;   // not this geometry
    ReplaceVertexBuffer(std::move(vertex));
    m_sharedVertexBuffer = true;
    m_surfaceVertexBuffer = surface;
    if (m_indices.empty()) ReplaceIndexBuffer({});
    else { ReplaceIndexBuffer(std::move(index)); m_sharedIndexBuffer = true; }
    m_ready = true;
    return true;
}

void Mesh::KeepFileBuffers(IGraphicsBufferFactory* bufferFactory)
{
    if (!m_fileBuffers || m_fileBuffersRevision != GetConfigurationRevision() ||
        HasMorphTargets() || !m_vertexBuffer || !m_sharedVertexBuffer) return;
    std::lock_guard lock(m_fileBuffers->mutex);
    m_fileBuffers->factory = bufferFactory;
    m_fileBuffers->vertex = m_vertexBuffer;
    m_fileBuffers->index = m_indexBuffer;
    m_fileBuffers->surface = m_surfaceVertexBuffer;
}

void Mesh::LoadFromFile(const std::string& path)
{
    m_preparedMorphDeltas.clear();
    ClearInstancing();
    ClearRuntimeLods();
    ClearSurfaceOffsets();
    MarkConfigurationDirty();
    m_fileBuffers.reset();
    ++m_authoredGeometryRevision;
    m_terrainVertices.clear();
    m_indices.clear();
    ReplaceIndexBuffer({});
    m_filePath = path;  // store for serialization
    m_fileGeometryDeferred = false;
    // The UV world scale is measured here, on the loading thread (mostly a
    // worker), not at the mesh's first draw (FillMeshDrawConfig on the scene
    // thread: 2-20 ms for a streamed vehicle in the city, 2026-12-07).
    struct MeasureOnExit
    {
        const Mesh& mesh;
        int exceptions = std::uncaught_exceptions();
        ~MeasureOnExit()
        {
            if (PrecomputeTextureUvWorldScale() && std::uncaught_exceptions() == exceptions && !mesh.m_fileGeometryDeferred &&
                (!mesh.m_vertices.empty() || !mesh.m_terrainVertices.empty()))
                mesh.GetTextureUvWorldScale(0);
        }
    } measureOnExit{*this};
    const std::filesystem::path resolvedPath = ResolveFilePath(path);
    if (resolvedPath.filename() == "sphere.obj")
    {
        // The built-in sphere is procedural so reflective silhouettes have
        // enough geometric resolution without carrying a large OBJ asset.
        m_vertices = GenerateSmoothSphere();
        UpdateBounds();
        m_ready = false;
        return;
    }
    if (resolvedPath.extension() == ".mesh")
    {
        if (const auto cached = NativeMeshCache::Get().Find(resolvedPath))
        {
            m_vertices = cached->vertices;
            m_indices = cached->indices;
            m_fileBuffers = cached->buffers;
            m_fileBuffersRevision = GetConfigurationRevision();
            UpdateBounds();
            m_ready = false;
            return;
        }
        auto nativeFile = Engine::Model::MeshPackAsset::Open(resolvedPath);
        if (!nativeFile)
            throw std::runtime_error("Mesh: failed to open native mesh: " + path);
        std::istream& native = *nativeFile;
        uint32_t magic = 0, version = 0, count = 0;
        native.read(reinterpret_cast<char*>(&magic), sizeof(magic));
        native.read(reinterpret_cast<char*>(&version), sizeof(version));
        native.read(reinterpret_cast<char*>(&count), sizeof(count));
        if (!native || magic != kNativeMeshMagic ||
            (version != 2 && version != 3 && version != 4 && version != 5 &&
                version != 6 &&
                version != kNativeMeshVersion))
            throw std::runtime_error("Mesh: invalid native mesh: " + path);
        uint32_t indexCount = 0;
        if (version >= 5)
            native.read(reinterpret_cast<char*>(&indexCount), sizeof(indexCount));
        if (!native || count == 0 || count > 100000000u ||
            indexCount > 300000000u)
            throw std::runtime_error("Mesh: invalid native mesh size: " + path);
        m_vertices.assign(count, Vertex{});
        if (version == 2)
        {
            std::vector<LegacyVertexV2> legacy(count);
            native.read(reinterpret_cast<char*>(legacy.data()),
                static_cast<std::streamsize>(legacy.size() * sizeof(LegacyVertexV2)));
            for (size_t i = 0; i < legacy.size(); ++i)
            {
                std::copy(std::begin(legacy[i].pos), std::end(legacy[i].pos), m_vertices[i].pos);
                std::copy(std::begin(legacy[i].normal), std::end(legacy[i].normal), m_vertices[i].normal);
                std::copy(std::begin(legacy[i].uv), std::end(legacy[i].uv), m_vertices[i].uv);
                std::copy(std::begin(legacy[i].tangent), std::end(legacy[i].tangent), m_vertices[i].tangent);
            }
        }
        else if (version == 3)
        {
            std::vector<LegacyVertexV3> legacy(count);
            native.read(reinterpret_cast<char*>(legacy.data()),
                static_cast<std::streamsize>(legacy.size() * sizeof(LegacyVertexV3)));
            for (size_t i = 0; i < legacy.size(); ++i)
            {
                std::memcpy(m_vertices[i].pos, legacy[i].pos, sizeof(LegacyVertexV3));
            }
        }
        else if (version <= 5)
        {
            std::vector<LegacyVertexV5> legacy(count);
            native.read(reinterpret_cast<char*>(legacy.data()),
                static_cast<std::streamsize>(legacy.size() * sizeof(LegacyVertexV5)));
            for (size_t i = 0; i < legacy.size(); ++i)
                std::memcpy(m_vertices[i].pos, legacy[i].pos, sizeof(LegacyVertexV5));
        }
        else if (version == 6)
        {
            std::vector<LegacyVertexV6> legacy(count);
            native.read(reinterpret_cast<char*>(legacy.data()),
                static_cast<std::streamsize>(legacy.size() * sizeof(LegacyVertexV6)));
            for (size_t i = 0; i < legacy.size(); ++i)
                std::memcpy(m_vertices[i].pos, &legacy[i], sizeof(LegacyVertexV6));
        }
        else
            native.read(reinterpret_cast<char*>(m_vertices.data()),
                static_cast<std::streamsize>(m_vertices.size() * sizeof(Vertex)));
        if (version >= 5)
        {
            m_indices.resize(indexCount);
            native.read(reinterpret_cast<char*>(m_indices.data()),
                static_cast<std::streamsize>(m_indices.size() * sizeof(uint32_t)));
        }
        if (version <= 5)
            for (Vertex& vertex : m_vertices)
            {
                std::copy(std::begin(vertex.uv), std::end(vertex.uv), vertex.uvChannels[0]);
                std::copy(std::begin(vertex.uv1), std::end(vertex.uv1), vertex.uvChannels[1]);
            }
        if (!native)
            throw std::runtime_error("Mesh: truncated native mesh: " + path);
        if (!ValidateAuthoredGeometry(m_vertices, m_indices))
            throw std::runtime_error("Mesh: invalid native mesh geometry: " + path);
        {
            auto geometry = std::make_shared<NativeMeshGeometry>();
            geometry->vertices = m_vertices;
            geometry->indices = m_indices;
            m_fileBuffers = geometry->buffers;
            m_fileBuffersRevision = GetConfigurationRevision();
            NativeMeshCache::Get().Store(resolvedPath, std::move(geometry));
        }
        UpdateBounds();
        m_ready = false;
        return;
    }

    std::ifstream file(resolvedPath);
    if (!file.is_open())
        throw std::runtime_error("Mesh: failed to open OBJ: " + path +
            " (resolved to " + resolvedPath.string() + ")");

    std::vector<std::array<float, 3>> positions;
    std::vector<std::array<float, 4>> colors;
    std::vector<std::array<float, 3>> normals;
    std::vector<std::array<float, 2>> texcoords;
    m_vertices.clear();

    std::string line;
    while (std::getline(file, line))
    {
        std::istringstream ss(line);
        std::string token;
        ss >> token;

        if (token == "v")
        {
            std::array<float, 3> p{};
            ss >> p[0] >> p[1] >> p[2];
            positions.push_back(p);
            // Common OBJ extension: optional RGB/RGBA values follow XYZ.
            // Keeping these indexed with positions lets diagnostic meshes
            // supply face colors without requiring a texture atlas.
            std::array<float, 4> color { 1.f, 1.f, 1.f, 1.f };
            if (ss >> color[0] >> color[1] >> color[2])
                ss >> color[3];
            colors.push_back(color);
        }
        else if (token == "vn")
        {
            std::array<float, 3> n{};
            ss >> n[0] >> n[1] >> n[2];
            normals.push_back(n);
        }
        else if (token == "vt")
        {
            std::array<float, 2> uv{};
            ss >> uv[0] >> uv[1];
            texcoords.push_back(uv);
        }
        else if (token == "f")
        {
            std::vector<Vertex> faceVertices;
            std::string faceToken;
            while (ss >> faceToken)
            {
                int vi = 0, vti = 0, vni = 0;
                ParseFaceToken(faceToken, vi, vti, vni);
                Vertex v{};
                const size_t positionIndex = ResolveObjIndex(
                    vi, positions.size(), "position", path);
                const auto& p = positions[positionIndex];
                v.pos[0] = p[0]; v.pos[1] = p[1]; v.pos[2] = p[2];
                const auto& color = colors[positionIndex];
                std::copy(color.begin(), color.end(), v.color);
                if (vti != 0)
                {
                    const auto& uv = texcoords[ResolveObjIndex(
                        vti, texcoords.size(), "texture-coordinate", path)];
                    v.uv[0] = uv[0]; v.uv[1] = uv[1];
                }
                if (vni != 0)
                {
                    const auto& n = normals[ResolveObjIndex(
                        vni, normals.size(), "normal", path)];
                    v.normal[0] = n[0]; v.normal[1] = n[1]; v.normal[2] = n[2];
                }
                faceVertices.push_back(v);
            }

            // Preserve authored winding while triangulating the complete
            // polygon. The old three-token parser discarded every vertex
            // after the third, leaving a diagonal hole in every quad.
            for (size_t corner = 1; corner + 1 < faceVertices.size(); ++corner)
            {
                m_vertices.push_back(faceVertices[0]);
                m_vertices.push_back(faceVertices[corner]);
                m_vertices.push_back(faceVertices[corner + 1]);
            }
        }
    }

    // OBJ carries no tangents; without them normal and height maps are skipped.
    GenerateTriangleTangents(m_vertices);
    UpdateBounds();
    m_ready = false;
}

} // namespace Engine::Components

