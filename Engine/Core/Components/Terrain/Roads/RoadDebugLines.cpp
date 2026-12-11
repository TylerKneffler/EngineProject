#include "Core/Components/Terrain/Roads/RoadDebugLines.h"

#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Terrain/Roads/RoadTunnels.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Volume/TerrainField.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"

#include "Core/Components/Terrain/Data/TerrainSurfaceSample.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <cstdlib>
#include <vector>

namespace Engine::Components
{
RoadDebugLines::RoadDebugLines()
{
    SetTypeName("RoadDebugLines");
}

bool RoadDebugLines::Enabled()
{
    static const bool enabled = [] {
        const char* value = std::getenv("ENGINE_DEBUG_ROADS");
        return value && value[0] && value[0] != '0';
    }();
    return enabled;
}

void RoadDebugLines::Clear()
{
    if (m_object && Owner && Owner->GetScene()) Owner->GetScene()->QueueRemoveObject(m_object);
    m_object = 0;
}

void RoadDebugLines::OnDestroy()
{
    Clear();
}

void RoadDebugLines::PrepareGeometry(IGraphicsProvider* provider, TerrainManager& manager)
{
    auto* scene = Owner ? Owner->GetScene() : nullptr;
    if (!scene || !provider) return;
    const auto network = manager.GetTrails();
    const auto field = manager.PeekTerrainField();
    const uint64_t signature = (network ? network->Signature() : 0) ^ (field ? 0x9e3779b97f4a7c15ull : 0);
    if (signature == m_signature) return;
    // Roads publish one by one while a scene loads: build once they have settled for a second.
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (signature != m_seen) { m_seen = signature; m_seenAt = now; return; }
    if (now - m_seenAt < 1.0) return;
    m_signature = signature;
    Clear();
    if (!network) return;
    // The seed ground (cells read once each).
    std::map<std::pair<int, int>, std::vector<float>> seeds;
    const auto ground = [&](glm::vec2 p) -> float {
        if (!field) return 0.f;
        const auto cell = field->CellAt(p.x, p.y);
        auto found = seeds.find(cell);
        if (found == seeds.end())
        {
            std::vector<float> heights;
            if (!field->ReadSeedHeights(cell, heights)) heights.clear();
            found = seeds.emplace(cell, std::move(heights)).first;
        }
        const auto& layout = field->Layout();
        float height = 0.f;
        if (found->second.empty() || !SampleTerrainSurface(found->second, layout.cellsX, layout.cellsY, layout.cellWidth,
                layout.cellDepth, p.x - cell.first * layout.SpanX(), p.y - cell.second * layout.SpanZ(), height))
            return 0.f;
        return height;
    };
    // Each trail in pieces of at most 4 m, a ribbon per piece in its stretch's colour.
    std::vector<Mesh::Vertex> vertices;
    const auto& trails = network->Trails();
    const auto& lengths = network->TrailLengths();
    for (size_t index = 0; index < trails.size(); ++index)
    {
        const auto& trail = trails[index];
        if (trail.points.size() < 2) continue;
        std::vector<TerrainTrail::DeckSpan> roofs;
        for (const auto& tunnel : trail.tunnels)
            for (const auto& roof : RoadTunnels::RoofsOf(trail, tunnel, lengths[index])) roofs.push_back(roof);
        const auto colourAt = [&](float s) -> glm::vec3 {
            if (trail.InGap(s)) return {1.f, 0.f, 1.f};
            if (trail.OnDeck(s)) return {.2f, .5f, 1.f};
            if (trail.InTunnel(s))
            {
                for (const auto& roof : roofs)
                    if (s > roof.from && s < roof.to) return {1.f, .1f, .1f};
                return {1.f, .55f, 0.f};
            }
            return {1.f, 1.f, 1.f};
        };
        const auto heightAt = [&](float s, glm::vec2 p) {
            const float road = trail.HeightAt(s);
            const float floor = ground(p);
            // A road with its own heights: over the road, or over the ground above a tunnel.
            return (std::isfinite(road) ? std::max(road, floor) : floor) + lift;
        };
        float arc = 0.f;
        for (size_t i = 1; i < trail.points.size(); ++i)
        {
            const glm::vec2 a = trail.points[i - 1], b = trail.points[i];
            const float length = glm::length(b - a);
            if (length < 1.e-4f) continue;
            const glm::vec2 along = (b - a) / length, right(along.y, -along.x);
            const int parts = std::max(1, int(std::ceil(length / 4.f)));
            for (int k = 0; k < parts; ++k)
            {
                const float t0 = float(k) / parts, t1 = float(k + 1) / parts;
                const glm::vec2 p0 = glm::mix(a, b, t0), p1 = glm::mix(a, b, t1);
                const float s0 = arc + length * t0, s1 = arc + length * t1;
                const glm::vec3 colour = colourAt(.5f * (s0 + s1));
                const float y0 = heightAt(s0, p0), y1 = heightAt(s1, p1);
                const float w = .5f * std::max(width, .05f);
                const glm::vec3 c[4] = {{p0.x - right.x * w, y0, p0.y - right.y * w}, {p0.x + right.x * w, y0, p0.y + right.y * w},
                    {p1.x - right.x * w, y1, p1.y - right.y * w}, {p1.x + right.x * w, y1, p1.y + right.y * w}};
                // Up-facing, both windings (seen from above and below).
                for (const int corner : {0, 2, 1, 1, 2, 3, 0, 1, 2, 1, 3, 2})
                {
                    Mesh::Vertex v{};
                    v.pos[0] = c[corner].x; v.pos[1] = c[corner].y; v.pos[2] = c[corner].z;
                    v.normal[1] = 1.f;
                    v.tangent[0] = 1.f; v.tangent[3] = 1.f;
                    v.color[0] = colour.r; v.color[1] = colour.g; v.color[2] = colour.b; v.color[3] = 1.f;
                    vertices.push_back(v);
                }
            }
            arc += length;
        }
    }
    if (vertices.size() < 3) return;
    auto* object = scene->AddObject("Road debug lines");
    object->runtimeOnly = true;
    scene->SetParentLocal(object, Owner);
    auto* mesh = object->AddComponent<Mesh>();
    if (!mesh->SetAuthoredVertices(std::move(vertices)))
    {
        scene->QueueRemoveObject(scene->GetObjectId(object));
        return;
    }
    mesh->CreateBuffer(provider->GetBufferFactory());
    auto* material = object->AddComponent<Material>();
    material->diffuseColor = {1.f, 1.f, 1.f};
    material->useVertexColors = true;
    material->unlit = true;
    material->castsShadows = false;
    m_object = scene->GetObjectId(object);
}
}
