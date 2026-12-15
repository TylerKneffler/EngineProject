#include "Core/Components/Mesh/Mesh.h"
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <vector>

namespace Engine::Components
{
bool Mesh::StoreRuntimeLod(int lod, std::unique_ptr<Mesh> geometry, bool keepCrossfade,
    std::unique_ptr<Mesh>* replaced)
{
    if (lod < 0 || lod >= MaximumRuntimeLods || !geometry || geometry.get() == this ||
        HasMorphTargets() || HasSurfaceOffsets() || geometry->HasMorphTargets() ||
        geometry->HasSurfaceOffsets() || !geometry->m_runtimeLods.empty()) return false;
    if (m_runtimeLods.empty() && GetVertexCount() > 0)
    {
        // Preserve an ordinary object's existing geometry as its base LOD.
        m_runtimeLods.push_back(std::make_unique<Mesh>());
        m_activeRuntimeLod = 0;
    }
    if (m_runtimeLods.size() <= static_cast<size_t>(lod)) m_runtimeLods.resize(lod + 1);
    if ((lod == m_previousRuntimeLod || lod == m_activeRuntimeLod) && !keepCrossfade)
    { m_previousRuntimeLod = -1; m_runtimeLodProgress = 1.f; m_runtimeLodCrossfade = false; }
    if (m_activeRuntimeLod == lod)
    {
        if (!ExchangeStaticGeometry(*geometry)) return false;
        // geometry now owns the replaced buffers: the caller's, or released
        // here; a holder stays in the table.
        if (replaced) *replaced = std::move(geometry);
        m_runtimeLods[lod] = std::make_unique<Mesh>();
    }
    else
    {
        if (replaced) *replaced = std::move(m_runtimeLods[lod]);
        m_runtimeLods[lod] = std::move(geometry);
    }
    MarkConfigurationDirty();
    return true;
}

std::unique_ptr<Mesh> Mesh::TakeRuntimeLod(int lod)
{
    if (lod < 0 || static_cast<size_t>(lod) >= m_runtimeLods.size() ||
        lod == m_activeRuntimeLod || lod == m_previousRuntimeLod) return nullptr;
    return std::move(m_runtimeLods[lod]);
}

bool Mesh::IsRuntimeLodResident(int lod) const
{
    return lod >= 0 && static_cast<size_t>(lod) < m_runtimeLods.size() &&
        m_runtimeLods[lod] != nullptr;
}

bool Mesh::SelectRuntimeLod(int lod)
{
    if (lod == m_activeRuntimeLod || !IsRuntimeLodResident(lod) ||
        HasMorphTargets() || HasSurfaceOffsets()) return false;
    if (m_activeRuntimeLod >= 0 &&
        !ExchangeStaticGeometry(*m_runtimeLods[m_activeRuntimeLod])) return false;
    ExchangeStaticGeometry(*m_runtimeLods[lod]);
    m_activeRuntimeLod = lod;
    m_previousRuntimeLod = -1;
    m_runtimeLodProgress = 1.f;
    return true;
}

bool Mesh::BeginRuntimeLodTransition(int lod, float durationSeconds)
{
    // Complete the current pair before accepting another target. The caller
    // can retry its desired level next frame without allocations or thrashing.
    if (m_previousRuntimeLod >= 0) return false;
    const int previous = m_activeRuntimeLod;
    if (!SelectRuntimeLod(lod)) return false;
    if (previous >= 0 && durationSeconds > 0.f)
    {
        m_previousRuntimeLod = previous;
        m_runtimeLodProgress = 0.f;
        m_runtimeLodDuration = durationSeconds;
    }
    return true;
}

bool Mesh::BeginRuntimeLodCrossfade(int lod)
{
    if (m_previousRuntimeLod >= 0) return false;
    const int previous = m_activeRuntimeLod;
    if (!SelectRuntimeLod(lod)) return false;
    if (previous < 0) return true;
    m_previousRuntimeLod = previous;
    m_runtimeLodCrossfade = true;
    m_runtimeLodProgress = 0.f;
    m_runtimeLodIncoming = 0.f;
    m_runtimeLodOutgoing = 1.f;
    ++m_runtimeFadeRevision;
    return true;
}


void Mesh::SetRuntimeLodCrossfade(float incoming, float outgoing)
{
    const float in = std::clamp(incoming, 0.f, 1.f), out = std::clamp(outgoing, 0.f, 1.f);
    if ((in <= 0.f) != (m_runtimeLodIncoming <= 0.f) || (in >= 1.f) != (m_runtimeLodIncoming >= 1.f) ||
        (out <= 0.f) != (m_runtimeLodOutgoing <= 0.f) || (out >= 1.f) != (m_runtimeLodOutgoing >= 1.f))
        ++m_runtimeFadeRevision;
    m_runtimeLodIncoming = in;
    m_runtimeLodOutgoing = out;
}

bool Mesh::SwapRuntimeLodCrossfade()
{
    if (!IsRuntimeLodCrossfading()) return false;
    const int previous = m_previousRuntimeLod, active = m_activeRuntimeLod;
    const float incoming = m_runtimeLodIncoming, outgoing = m_runtimeLodOutgoing;
    m_previousRuntimeLod = -1;
    if (!SelectRuntimeLod(previous)) { m_previousRuntimeLod = previous; return false; }
    m_previousRuntimeLod = active;
    m_runtimeLodCrossfade = true;
    m_runtimeLodProgress = 0.f;
    m_runtimeLodIncoming = outgoing;
    m_runtimeLodOutgoing = incoming;
    ++m_runtimeFadeRevision;
    return true;
}

void Mesh::EndRuntimeLodCrossfade()
{
    if (!m_runtimeLodCrossfade) return;
    m_runtimeLodCrossfade = false;
    m_runtimeLodIncoming = 1.f;
    m_runtimeLodOutgoing = 0.f;
    if (m_previousRuntimeLod >= 0) { m_previousRuntimeLod = -1; m_runtimeLodProgress = 1.f; }
    ++m_runtimeFadeRevision;
}

bool Mesh::AdvanceRuntimeLodTransition(float deltaSeconds)
{
    if (m_previousRuntimeLod < 0 || deltaSeconds <= 0.f || m_runtimeLodCrossfade) return false;
    m_runtimeLodProgress = std::min(1.f, m_runtimeLodProgress +
        deltaSeconds / std::max(.001f, m_runtimeLodDuration));
    if (m_runtimeLodProgress >= 1.f)
    { m_previousRuntimeLod = -1; ++m_runtimeFadeRevision; }
    return true;
}

Mesh* Mesh::GetPreviousRuntimeLodMesh() const
{
    // A cross-fade's outgoing level at 0 stays resident (the camera may turn
    // back) but is not drawn.
    if (m_runtimeLodCrossfade && m_runtimeLodOutgoing <= 0.f) return nullptr;
    return IsRuntimeLodResident(m_previousRuntimeLod)
        ? m_runtimeLods[m_previousRuntimeLod].get() : nullptr;
}

void Mesh::SetRuntimeVisibility(float visibility, bool fromEnd)
{
    const float next = std::clamp(visibility, 0.f, 1.f);
    if ((next <= 0.f) != (m_runtimeVisibility <= 0.f) ||
        (next >= 1.f) != (m_runtimeVisibility >= 1.f) ||
        fromEnd != m_runtimeVisibilityFromEnd) ++m_runtimeFadeRevision;
    m_runtimeVisibility = next;
    m_runtimeVisibilityFromEnd = fromEnd;
}

glm::vec4 Mesh::GetRuntimeGeometryFade(bool previous) const
{
    if (m_runtimeLodCrossfade && m_previousRuntimeLod >= 0)
    {
        // Overlapped: both levels keep the start of the dither range.
        const float share = (previous ? m_runtimeLodOutgoing : m_runtimeLodIncoming) * m_runtimeVisibility;
        return {0.f, share, 0.f, share < 1.f ? 1.f : 0.f};
    }
    // A timed level swap (grass tiles) overlaps as the distance-driven ones
    // do: the new level is complete by the middle, then the old one leaves,
    // both from the start of the dither range (a pixel either covers shows).
    if (m_previousRuntimeLod >= 0)
    {
        const float share = (previous ? std::min(1.f, 2.f - 2.f * m_runtimeLodProgress)
            : std::min(1.f, 2.f * m_runtimeLodProgress)) * m_runtimeVisibility;
        return {0.f, share, 0.f, share < 1.f ? 1.f : 0.f};
    }
    const float split = 1.f;
    const float boundary = split * m_runtimeVisibility;
    // Complementary coverage intervals preserve opaque depth writes and avoid
    // transparent sorting. Ordinary, fully visible meshes use the fast path.
    if (previous) return {boundary, m_runtimeVisibility, 0.f, 1.f};
    if (m_runtimeVisibilityFromEnd && m_previousRuntimeLod < 0)
        return {1.f - m_runtimeVisibility, 1.f, 0.f, m_runtimeVisibility < 1.f ? 1.f : 0.f};
    return {0.f, boundary, 0.f, boundary < 1.f ? 1.f : 0.f};
}

int Mesh::ChooseRuntimeLod(float distance, std::initializer_list<float> thresholds,
    float hysteresis) const
{
    return ChooseRuntimeLod(distance, std::vector<float>(thresholds), hysteresis);
}

int Mesh::ChooseRuntimeLod(float distance, const std::vector<float>& thresholds,
    float hysteresis) const
{
    if (std::isnan(distance)) return std::max(0, m_activeRuntimeLod);
    hysteresis = std::max(0.f, hysteresis);
    int target = 0, level = 0;
    float lower = 0.f;
    float activeLower = 0.f, activeUpper = std::numeric_limits<float>::infinity();
    for (float threshold : thresholds)
    {
        if (level == MaximumRuntimeLods - 1) break;
        const float upper = std::max(lower, threshold);
        if (distance >= upper) target = level + 1;
        if (m_activeRuntimeLod == level) { activeLower = lower; activeUpper = upper; }
        lower = upper;
        ++level;
    }
    if (m_activeRuntimeLod == level) activeLower = lower;
    if (m_activeRuntimeLod >= 0 && m_activeRuntimeLod <= level &&
        (m_activeRuntimeLod == 0 || distance >= activeLower - hysteresis) &&
        distance < activeUpper + hysteresis) return m_activeRuntimeLod;
    return target;
}

int Mesh::ChooseScreenRuntimeLod(const glm::mat4& world,
    const Engine::Rendering::MeshLodView& view,
    const std::vector<float>& pixelThresholds, float hysteresis,
    std::optional<int> distanceOverride) const
{
    if (distanceOverride) return std::clamp(*distanceOverride, 0, MaximumRuntimeLods - 1);
    if (!HasBounds()) return 0;
    glm::vec3 minimum, maximum;
    if (!GetRuntimeLodAggregateBounds(minimum, maximum)) return 0;
    return std::min(MaximumRuntimeLods - 1, Engine::Rendering::SelectScreenMeshLod(
        Engine::Rendering::ProjectedLodPixels(minimum, maximum, world, view),
        pixelThresholds, m_activeRuntimeLod, hysteresis));
}

size_t Mesh::GetResidentRuntimeLodCount() const
{
    return std::count_if(m_runtimeLods.begin(), m_runtimeLods.end(),
        [](const auto& geometry) { return geometry != nullptr; });
}

bool Mesh::GetRuntimeLodAggregateBounds(glm::vec3& minimum,
    glm::vec3& maximum) const
{
    if (!HasBounds()) return false;
    minimum = GetBoundsMin();
    maximum = GetBoundsMax();
    if (m_hasRuntimeLodEnvelope)
    {
        minimum = glm::min(minimum, m_runtimeLodEnvelopeMin);
        maximum = glm::max(maximum, m_runtimeLodEnvelopeMax);
    }
    for (const auto& lod : m_runtimeLods)
    {
        if (!lod) continue;
        if (!lod->HasBounds()) return false;
        minimum = glm::min(minimum, lod->GetBoundsMin());
        maximum = glm::max(maximum, lod->GetBoundsMax());
    }
    return true;
}

void Mesh::SetRuntimeLodBoundsEnvelope(const glm::vec3& minimum,
    const glm::vec3& maximum)
{
    if (m_hasRuntimeLodEnvelope &&
        glm::all(glm::equal(m_runtimeLodEnvelopeMin, minimum)) &&
        glm::all(glm::equal(m_runtimeLodEnvelopeMax, maximum))) return;
    m_runtimeLodEnvelopeMin = glm::min(minimum, maximum);
    m_runtimeLodEnvelopeMax = glm::max(minimum, maximum);
    m_hasRuntimeLodEnvelope = true;
    MarkConfigurationDirty();
}

uint64_t Mesh::GetRuntimeLodGpuMemoryBytes() const
{
    if (IsInstanced())
    {
        std::unordered_set<const void*> resources;
        uint64_t bytes = 0;
        const auto count = [&](const Mesh& mesh) {
            if (auto* buffer = mesh.GetGraphicsBuffer(); buffer && resources.insert(buffer).second)
                bytes += buffer->GetSize();
            if (mesh.m_instances) for (const auto& slice : mesh.m_instances->slices)
                if (auto* buffer = slice.buffer.get(); buffer && resources.insert(buffer).second)
                    bytes += buffer->GetSize();
        };
        count(*this);
        for (const auto& geometry : m_runtimeLods) if (geometry) count(*geometry);
        return bytes;
    }
    uint64_t bytes = m_activeRuntimeLod >= 0 ? GetGpuBufferMemoryBytes() : 0;
    for (const auto& geometry : m_runtimeLods)
        if (geometry) bytes += geometry->GetGpuBufferMemoryBytes();
    return bytes;
}

void Mesh::ClearRuntimeLods()
{
    m_runtimeLods.clear();
    m_hasRuntimeLodEnvelope = false;
    m_activeRuntimeLod = -1;
    m_previousRuntimeLod = -1;
    m_runtimeLodProgress = 1.f;
}

bool Mesh::ResetRuntimeLods(Mesh* receiver)
{
    // The holder in the active slot owns what this mesh held before the
    // first selection (empty for meshes that only ever show runtime LODs).
    if (m_activeRuntimeLod >= 0 && IsRuntimeLodResident(m_activeRuntimeLod) &&
        !ExchangeStaticGeometry(*m_runtimeLods[m_activeRuntimeLod])) return false;
    if (receiver && receiver != this) receiver->m_runtimeLods = std::move(m_runtimeLods);
    ClearRuntimeLods();
    MarkConfigurationDirty();
    return true;
}


} // namespace Engine::Components
