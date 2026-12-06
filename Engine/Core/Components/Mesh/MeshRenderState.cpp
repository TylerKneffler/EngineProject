#include "Core/Components/Mesh/MeshRenderState.h"

#include <cstring>

namespace Engine::Components
{
namespace
{
std::atomic<uint64_t> g_renderStateBuilds{0};

uint64_t FloatPair(float a, float b)
{
    uint32_t x = 0, y = 0;
    std::memcpy(&x, &a, sizeof(x));
    std::memcpy(&y, &b, sizeof(y));
    return uint64_t(x) | (uint64_t(y) << 32);
}

// 64-bit running hash of the key values (order matters).
struct KeyHash
{
    uint64_t value = 0x9e3779b97f4a7c15ull;
    void Add(uint64_t x)
    {
        x ^= x >> 33; x *= 0xff51afd7ed558ccdull; x ^= x >> 33;
        value = (value ^ x) * 0xc4ceb9fe1a85ec53ull + 0x632be59bd9b4e019ull;
    }
    void Add(const void* pointer) { Add(uint64_t(reinterpret_cast<uintptr_t>(pointer))); }
};

// One mesh's identity and everything its Geometry holds, as revisions and
// pointers (cheap: no geometry is read). Counts, stride, format and ranges
// change only with a revision or a new buffer.
void AddGeometryKey(KeyHash& key, const Mesh& mesh)
{
    const auto& data = mesh.GetInstanceData();
    const Mesh* source = mesh.GetInstanceSource();
    key.Add(&mesh);
    key.Add(mesh.GetConfigurationRevision());
    key.Add(mesh.GetAuthoredGeometryRevision());
    key.Add(mesh.GetCpuGeometryRevision());
    key.Add(mesh.GetGraphicsBuffer());
    key.Add(mesh.GetIndexBuffer());
    key.Add(data.get());
    key.Add(data ? data->revision : 0u);
    key.Add(source);
    if (source)
    {
        // The source's bounds carry its own deformation padding.
        key.Add(source->GetAuthoredGeometryRevision());
        key.Add(FloatPair(source->foliageWindStrength, source->deformationBoundsPadding));
    }
    // Instance geometry bounds take the wind and padding fields, written
    // without a configuration revision.
    key.Add(FloatPair(mesh.foliageWindStrength, mesh.deformationBoundsPadding));
}

void FillGeometry(MeshRenderState::Geometry& geometry, const Mesh& mesh, const Mesh& policy)
{
    geometry.resident = true;
    geometry.vertexBuffer = mesh.GetVertexBufferOwner();
    geometry.indexBuffer = mesh.GetIndexBufferOwner();
    geometry.instanced = mesh.IsInstanced();
    // As GetInstanceData returns it (set exactly when instanced, in practice).
    geometry.instanceData = mesh.GetInstanceData();
    geometry.instanceRevision = geometry.instanceData ? geometry.instanceData->revision : 0u;
    if (geometry.instanced)
    {
        geometry.hasInstanceBounds = mesh.GetInstanceGeometryBounds(
            geometry.instanceBoundsMinimum, geometry.instanceBoundsMaximum, &policy);
    }
    geometry.instanceRanges = mesh.GetInstanceRanges();
    geometry.authoredGeometryRevision = mesh.GetAuthoredGeometryRevision();
    geometry.filePath = mesh.GetFilePath();
    geometry.vertexStride = mesh.GetVertexStride();
    geometry.vertexCount = mesh.GetVertexCount();
    geometry.indexCount = mesh.GetIndexCount();
    geometry.vertexFormat = mesh.GetGpuVertexFormat();
    geometry.surfaceFormat = mesh.UsesSurfaceVertexFormat();
}
}

const std::vector<Mesh::InstanceBlock>& MeshRenderState::EmptyBlocks()
{
    static const std::vector<Mesh::InstanceBlock> empty;
    return empty;
}

uint64_t Mesh::RenderStateKey() const
{
    KeyHash key;
    AddGeometryKey(key, *this);
    key.Add(m_instanceBlocks.get());
    key.Add(uint64_t(m_usesInstanceBlocks) | (uint64_t(uint32_t(m_activeRuntimeLod)) << 8) |
        (uint64_t(m_runtimeLods.size()) << 40));
    if (!m_runtimeLods.empty())
        for (int lod = 0; lod < 3; ++lod)
        {
            const Mesh* level = GetRuntimeLodMesh(lod);
            key.Add(level);
            if (level && level != this) AddGeometryKey(key, *level);
        }
    return key.value;
}

std::shared_ptr<MeshRenderState> Mesh::BuildRenderState() const
{
    auto state = std::make_shared<MeshRenderState>();
    FillGeometry(state->geometry, *this, *this);
    for (int lod = 0; lod < int(state->lods.size()); ++lod)
        if (const Mesh* level = GetRuntimeLodMesh(lod))
            FillGeometry(state->lods[size_t(lod)], *level, *this);
    state->instanceBlocks = m_instanceBlocks;
    state->usesInstanceBlocks = m_usesInstanceBlocks;
    return state;
}

const std::shared_ptr<const MeshRenderState>& Mesh::RenderState() const
{
    const uint64_t key = RenderStateKey();
    if (!m_renderState || m_renderStateKey != key)
    {
        m_renderState = BuildRenderState();
        m_renderStateKey = key;
        // A new state: not taken by any frame yet.
        m_renderStateStamp = 0;
        g_renderStateBuilds.fetch_add(1, std::memory_order_relaxed);
    }
    return m_renderState;
}

const std::shared_ptr<const MeshRenderState>& Mesh::RenderState(uint64_t frameStamp, bool& fresh) const
{
    const auto& state = RenderState();
    fresh = m_renderStateStamp != frameStamp;
    m_renderStateStamp = frameStamp;
    return state;
}

uint64_t Mesh::RenderStateBuilds()
{
    return g_renderStateBuilds.load(std::memory_order_relaxed);
}

namespace
{
template<class T>
bool Differs(const T& a, const T& b) { return std::memcmp(&a, &b, sizeof(T)) != 0; }

bool RangesDiffer(const std::vector<Mesh::InstanceRange>& a, const std::vector<Mesh::InstanceRange>& b)
{
    if (a.size() != b.size()) return true;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].firstVertex != b[i].firstVertex || a[i].vertexCount != b[i].vertexCount ||
            a[i].firstInstance != b[i].firstInstance || a[i].instanceCount != b[i].instanceCount ||
            Differs(a[i].reachScale, b[i].reachScale) || a[i].thinned != b[i].thinned)
            return true;
    return false;
}

// Per geometry: 8 bits (geometry, lods 0..2), then the state's own.
constexpr const char* kGeometryFields[] = { "resident/instanced", "buffers", "instanceData", "instanceRanges",
    "instanceBounds", "counts/stride/format", "authoredRevision", "filePath" };
constexpr const char* kFieldNames[] = {
    "geometry.resident/instanced", "geometry.buffers", "geometry.instanceData", "geometry.instanceRanges",
    "geometry.instanceBounds", "geometry.counts/stride/format", "geometry.authoredRevision", "geometry.filePath",
    "lod0.resident/instanced", "lod0.buffers", "lod0.instanceData", "lod0.instanceRanges",
    "lod0.instanceBounds", "lod0.counts/stride/format", "lod0.authoredRevision", "lod0.filePath",
    "lod1.resident/instanced", "lod1.buffers", "lod1.instanceData", "lod1.instanceRanges",
    "lod1.instanceBounds", "lod1.counts/stride/format", "lod1.authoredRevision", "lod1.filePath",
    "lod2.resident/instanced", "lod2.buffers", "lod2.instanceData", "lod2.instanceRanges",
    "lod2.instanceBounds", "lod2.counts/stride/format", "lod2.authoredRevision", "lod2.filePath",
};
static_assert(sizeof(kGeometryFields) / sizeof(kGeometryFields[0]) == 8);

uint32_t CompareGeometry(const MeshRenderState::Geometry& a, const MeshRenderState::Geometry& b)
{
    uint32_t bits = 0;
    if (a.resident != b.resident || a.instanced != b.instanced) bits |= 1u;
    if (!a.resident && !b.resident) return bits;
    if (a.vertexBuffer != b.vertexBuffer || a.indexBuffer != b.indexBuffer) bits |= 2u;
    if (a.instanceData != b.instanceData || a.instanceRevision != b.instanceRevision) bits |= 4u;
    if (RangesDiffer(a.instanceRanges, b.instanceRanges)) bits |= 8u;
    if (a.hasInstanceBounds != b.hasInstanceBounds || (a.hasInstanceBounds &&
        (Differs(a.instanceBoundsMinimum, b.instanceBoundsMinimum) || Differs(a.instanceBoundsMaximum, b.instanceBoundsMaximum))))
        bits |= 16u;
    if (a.vertexStride != b.vertexStride || a.vertexCount != b.vertexCount || a.indexCount != b.indexCount ||
        a.vertexFormat != b.vertexFormat || a.surfaceFormat != b.surfaceFormat)
        bits |= 32u;
    if (a.authoredGeometryRevision != b.authoredGeometryRevision) bits |= 64u;
    if (a.filePath != b.filePath) bits |= 128u;
    return bits;
}
}

uint32_t CompareMeshRenderState(const MeshRenderState& a, const MeshRenderState& b)
{
    // The four geometries use all 32 bits; the blocks share the geometry's
    // instanceData bit (a new block list comes with a new stub).
    uint32_t bits = CompareGeometry(a.geometry, b.geometry);
    if (a.instanceBlocks != b.instanceBlocks || a.usesInstanceBlocks != b.usesInstanceBlocks) bits |= 4u;
    for (size_t lod = 0; lod < a.lods.size(); ++lod)
        bits |= CompareGeometry(a.lods[lod], b.lods[lod]) << (8u * (lod + 1u));
    return bits;
}

const char* MeshRenderStateFieldName(uint32_t bit)
{
    return bit < sizeof(kFieldNames) / sizeof(kFieldNames[0]) ? kFieldNames[bit] : "?";
}
}
