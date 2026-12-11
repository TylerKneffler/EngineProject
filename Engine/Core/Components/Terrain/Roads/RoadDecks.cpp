#include "Core/Components/Terrain/Roads/RoadDecks.h"

#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Physics/MeshObjectCollider.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/Json.h"
#include "Core/Serialization/SceneSerializer.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace Engine::Components
{
namespace
{
struct RoadDecksRegistration
{
    RoadDecksRegistration() { Engine::Serialization::RegisterComponentType<RoadDecks>("RoadDecks"); }
} registration;

glm::vec2 Unit(glm::vec2 v, glm::vec2 fallback = {1.f, 0.f})
{
    const float length = glm::length(v);
    return length > 1.e-6f ? v / length : fallback;
}

void Mix(uint64_t& hash, const void* data, size_t size)
{
    for (size_t i = 0; i < size; ++i)
        hash = (hash ^ static_cast<const uint8_t*>(data)[i]) * 1099511628211ull;
}

// A point along a polyline: position and direction at `along` metres.
void PointAt(const std::vector<glm::vec2>& points, float along, glm::vec2& position, glm::vec2& direction)
{
    float arc = 0.f;
    for (size_t i = 1; i < points.size(); ++i)
    {
        const float length = glm::length(points[i] - points[i - 1]);
        if (along <= arc + length || i + 1 == points.size())
        {
            const float t = length > 0.f ? std::clamp((along - arc) / length, 0.f, 1.f) : 0.f;
            position = glm::mix(points[i - 1], points[i], t);
            direction = Unit(points[i] - points[i - 1]);
            return;
        }
        arc += length;
    }
    position = points.empty() ? glm::vec2(0.f) : points.front();
    direction = {1.f, 0.f};
}
}

RoadDecks::RoadDecks()
{
    SetTypeName(COMPONENT_TYPE_NAME(RoadDecks));
    singlecomponent = true;
    RegisterField("terrainObjectName", terrainObjectName, "Decks");
    RegisterField("surfaceMaterial", surfaceMaterial, "Decks");
    RegisterField("structureMaterial", structureMaterial, "Decks");
    RegisterField("thickness", thickness, "Decks");
    RegisterField("parapetHeight", parapetHeight, "Decks");
    RegisterField("parapetWidth", parapetWidth, "Decks");
    RegisterField("parapetLead", parapetLead, "Decks");
    RegisterField("sidewalkRaise", sidewalkRaise, "Decks");
    RegisterField("step", step, "Decks");
    RegisterField("girders", girders, "Decks");
    RegisterField("girderDepth", girderDepth, "Decks");
    RegisterField("girderWidth", girderWidth, "Decks");
    RegisterField("colliders", colliders, "Decks");
    RegisterFieldTooltip("terrainObjectName", "Object with the Terrain Manager whose roads' decks are built. "
        "Empty: this object's, else the scene's first.");
    RegisterFieldTooltip("surfaceMaterial", "Material of the deck's roadbed.");
    RegisterFieldTooltip("structureMaterial", "Material of the sidewalks, parapets and slab.");
    RegisterFieldTooltip("thickness", "Metres of slab under the roadbed.");
    RegisterFieldTooltip("parapetHeight", "Metres the parapets stand above the sidewalk (or the roadbed).");
    RegisterFieldTooltip("parapetWidth", "Metres: thickness of the parapet walls.");
    RegisterFieldTooltip("parapetLead", "Metres from each deck end over which the parapets rise from nothing to their "
        "height (a deck starting at grade has no wall at its entrance); 0: full height to the ends.");
    RegisterFieldTooltip("sidewalkRaise", "Metres a sidewalk (the road's W lanes) stands above the roadbed.");
    RegisterFieldTooltip("step", "Metres between the deck's cross-sections (also one at each of the road's points).");
    RegisterFieldTooltip("girders", "Beams under the slab, spread evenly across it (0: a plain slab).");
    RegisterField("girderMinSpan", girderMinSpan, "Decks");
    RegisterFieldTooltip("girderMinSpan", "Metres: decks shorter than this are plain slabs, without girders (a street "
        "over a road's cut).");
    RegisterFieldTooltip("girderDepth", "Metres the girders reach below the slab.");
    RegisterFieldTooltip("girderWidth", "Metres: width of each girder.");
}

TerrainManager* RoadDecks::ResolveManager() const
{
    if (!Owner) return nullptr;
    if (!terrainObjectName.empty())
    {
        auto* object = Owner->FindObjectInSceneByName(terrainObjectName);
        return object ? object->GetComponent<TerrainManager>() : nullptr;
    }
    if (auto* own = Owner->GetComponent<TerrainManager>()) return own;
    if (auto* scene = Owner->GetScene())
        for (const auto& object : scene->GetObjects())
            if (object)
                if (auto* manager = object->GetComponentInChildren<TerrainManager>(true)) return manager;
    return nullptr;
}

void RoadDecks::Clear()
{
    if (Owner && Owner->GetScene())
        for (const uint64_t id : m_objects) Owner->GetScene()->QueueRemoveObject(id);
    m_objects.clear();
    m_deckCount = 0;
}

void RoadDecks::OnDestroy()
{
    Clear();
}

RoadDecks::Geometry RoadDecks::BuildDeck(const TerrainTrail& trail, float length,
    const TerrainTrail::DeckSpan& deck) const
{
    Geometry geometry;
    if (!trail.road || trail.points.size() < 2 || trail.heights.size() != trail.points.size()) return geometry;
    const float from = std::clamp(deck.from, 0.f, length), to = std::clamp(deck.to, 0.f, length);
    if (to - from < .1f) return geometry;
    const auto& road = *trail.road;

    // Cross-sections: every `step` metres, at the road's points, and at both ends.
    std::vector<float> stations{from, to};
    const float spacing = std::max(step, .5f);
    for (float s = from + spacing; s < to - .25f * spacing; s += spacing) stations.push_back(s);
    float arc = 0.f;
    for (size_t i = 1; i < trail.points.size(); ++i)
    {
        arc += glm::length(trail.points[i] - trail.points[i - 1]);
        if (arc > from + .05f && arc < to - .05f) stations.push_back(arc);
    }
    std::sort(stations.begin(), stations.end());
    stations.erase(std::unique(stations.begin(), stations.end(), [](float a, float b) { return b - a < .05f; }),
        stations.end());

    struct Section
    {
        glm::vec2 p{0.f}, right{1.f, 0.f};
        float s = 0.f, y = 0.f;
        // Profile corners (x right of the centre, y up from the roadbed): the
        // structure's outline from the roadbed's right edge round the outside
        // to its left edge, and the roadbed's two edges.
        std::vector<glm::vec2> outline;
        float left = 0.f, rightEdge = 0.f;
    };
    const float slab = std::max(thickness, .05f), wall = std::max(parapetWidth, .05f);
    const float parapet = std::max(parapetHeight, 0.f), raise = std::max(sidewalkRaise, 0.f);
    std::vector<Section> sections;
    for (const float s : stations)
    {
        Section section;
        glm::vec2 direction;
        PointAt(trail.points, s, section.p, direction);
        // Mitred between the two pieces meeting at a road point.
        glm::vec2 before, after, ignored;
        PointAt(trail.points, std::max(s - .05f, 0.f), ignored, before);
        PointAt(trail.points, std::min(s + .05f, length), ignored, after);
        direction = Unit(before + after, direction);
        section.right = glm::vec2(direction.y, -direction.x);   // clockwise (x east, z north)
        section.s = s;
        section.y = trail.HeightAt(s);
        const float half = glm::mix(road.halfWidth0, road.halfWidth1, length > 0.f ? s / length : 0.f);
        float walkLeft = 0.f, walkRight = 0.f;
        trail.SidewalksAt(s, walkLeft, walkRight);
        const float kRight = walkRight > 0.f ? raise : 0.f, kLeft = walkLeft > 0.f ? raise : 0.f;
        const float outRight = half + walkRight + wall, outLeft = -(half + walkLeft + wall);
        // Rising from each end over parapetLead (kept a hair tall so the walls' faces stay apart).
        const float lead = parapetLead > 0.f ?
            std::clamp(std::min(s - deck.from, deck.to - s) / parapetLead, 0.f, 1.f) : 1.f;
        const float parapetHere = std::max(parapet * lead, .01f);
        section.left = -half;
        section.rightEdge = half;
        section.outline = {{half, 0.f}, {half, kRight}, {half + walkRight, kRight},
            {half + walkRight, kRight + parapetHere}, {outRight, kRight + parapetHere}, {outRight, -slab},
            {outLeft, -slab}, {outLeft, kLeft + parapetHere}, {-(half + walkLeft), kLeft + parapetHere},
            {-(half + walkLeft), kLeft}, {-half, kLeft}, {-half, 0.f}};
        sections.push_back(std::move(section));
    }
    const auto place = [](const Section& section, glm::vec2 q)
    {
        return glm::vec3(section.p.x + section.right.x * q.x, section.y + q.y, section.p.y + section.right.y * q.x);
    };
    // A quad a0 a1 (this section) b0 b1 (the next), wound to face `outward`.
    const auto quad = [](std::vector<glm::vec3>& out, glm::vec3 a0, glm::vec3 a1, glm::vec3 b0, glm::vec3 b1,
        glm::vec3 outward)
    {
        const auto triangle = [&](glm::vec3 x, glm::vec3 y, glm::vec3 z)
        {
            if (glm::dot(glm::cross(y - x, z - x), outward) >= 0.f) out.insert(out.end(), {x, y, z});
            else out.insert(out.end(), {x, z, y});
        };
        triangle(a0, b0, a1);
        triangle(a1, b0, b1);
    };
    for (size_t i = 0; i + 1 < sections.size(); ++i)
    {
        const Section& a = sections[i];
        const Section& b = sections[i + 1];
        const glm::vec2 right = Unit(a.right + b.right);
        // The roadbed: up, with each corner's road-space position.
        {
            const glm::vec3 corner[4] = {place(a, {a.left, 0.f}), place(a, {a.rightEdge, 0.f}),
                place(b, {b.left, 0.f}), place(b, {b.rightEdge, 0.f})};
            const glm::vec2 road[4] = {{a.s, a.left}, {a.s, a.rightEdge}, {b.s, b.left}, {b.s, b.rightEdge}};
            for (const auto& t : {std::array<int, 3>{0, 2, 1}, std::array<int, 3>{1, 2, 3}})
            {
                const bool up = glm::cross(corner[t[1]] - corner[t[0]], corner[t[2]] - corner[t[0]]).y >= 0.f;
                for (const int k : {t[0], up ? t[1] : t[2], up ? t[2] : t[1]})
                {
                    geometry.surface.push_back(corner[k]);
                    geometry.surfaceRoad.push_back(road[k]);
                }
            }
        }
        // The structure's outline: each edge faces away from the deck's inside
        // (the outline runs clockwise in the profile plane: its outside is
        // to the left of each edge).
        for (size_t k = 0; k + 1 < a.outline.size(); ++k)
        {
            const glm::vec2 q = a.outline[k + 1] - a.outline[k];
            if (glm::length(q) < 1.e-4f && glm::length(b.outline[k + 1] - b.outline[k]) < 1.e-4f) continue;
            const glm::vec2 n = Unit(glm::vec2(-q.y, q.x), {0.f, 1.f});
            const glm::vec3 outward(right.x * n.x, n.y, right.y * n.x);
            quad(geometry.structure, place(a, a.outline[k]), place(a, a.outline[k + 1]), place(b, b.outline[k]),
                place(b, b.outline[k + 1]), outward);
        }
    }
    // Girders: boxes under the slab, spread across it (their sides and bottom
    // swept; their ends with the deck's ends below).
    const int beams = deck.to - deck.from < girderMinSpan ? 0 : std::max(girders, 0);
    const float beamDepth = std::max(girderDepth, 0.f), beamWidth = std::max(girderWidth, .05f);
    const auto beamCentre = [&](const Section& section, int k)
    {
        const float low = section.outline[6].x + beamWidth, high = section.outline[5].x - beamWidth;
        return beams == 1 ? .5f * (low + high) : low + (high - low) * float(k) / float(beams - 1);
    };
    if (beams > 0 && beamDepth > 0.f)
        for (size_t i = 0; i + 1 < sections.size(); ++i)
        {
            const Section& a = sections[i];
            const Section& b = sections[i + 1];
            const glm::vec2 right = Unit(a.right + b.right);
            for (int k = 0; k < beams; ++k)
            {
                const float ca = beamCentre(a, k), cb = beamCentre(b, k), w = .5f * beamWidth;
                const float top = -slab, bottom = -slab - beamDepth;
                // Right side, bottom, left side (clockwise: outward to the left of each edge).
                const glm::vec2 corners[2][4] = {
                    {{ca + w, top}, {ca + w, bottom}, {ca - w, bottom}, {ca - w, top}},
                    {{cb + w, top}, {cb + w, bottom}, {cb - w, bottom}, {cb - w, top}}};
                for (int e = 0; e < 3; ++e)
                {
                    const glm::vec2 q = corners[0][e + 1] - corners[0][e];
                    const glm::vec2 n = Unit(glm::vec2(-q.y, q.x), {0.f, -1.f});
                    quad(geometry.structure, place(a, corners[0][e]), place(a, corners[0][e + 1]),
                        place(b, corners[1][e]), place(b, corners[1][e + 1]),
                        glm::vec3(right.x * n.x, n.y, right.y * n.x));
                }
            }
        }
    // Ends: the slab and each side's sidewalk and parapet, as rectangles.
    for (const bool last : {false, true})
    {
        const Section& section = last ? sections.back() : sections.front();
        const glm::vec2 forward(-section.right.y, section.right.x);
        const glm::vec3 outward = last ? glm::vec3(forward.x, 0.f, forward.y) : glm::vec3(-forward.x, 0.f, -forward.y);
        const auto& o = section.outline;
        const auto rectangle = [&](glm::vec2 low, glm::vec2 high)
        {
            if (high.x - low.x < 1.e-4f || high.y - low.y < 1.e-4f) return;
            quad(geometry.structure, place(section, low), place(section, {high.x, low.y}),
                place(section, {low.x, high.y}), place(section, high), outward);
        };
        rectangle({o[6].x, -slab}, {o[5].x, 0.f});                     // slab
        rectangle({o[0].x, 0.f}, {o[2].x, o[2].y});                    // right sidewalk
        rectangle({o[2].x, 0.f}, {o[4].x, o[4].y});                    // right parapet
        rectangle({o[9].x, 0.f}, {o[11].x, o[10].y});                  // left sidewalk
        rectangle({o[7].x, 0.f}, {o[9].x, o[7].y});                    // left parapet
        if (beams > 0 && beamDepth > 0.f)
            for (int k = 0; k < beams; ++k)
            {
                const float c = beamCentre(section, k), w = .5f * beamWidth;
                rectangle({c - w, -slab - beamDepth}, {c + w, -slab});
            }
    }
    return geometry;
}

void RoadDecks::PrepareGeometry(IGraphicsProvider* provider)
{
    auto* manager = ResolveManager();
    if (!manager || !Owner || !Owner->GetScene() || !provider) return;
    auto* scene = Owner->GetScene();
    if (scene->IsIncrementalRestoreActive()) return;   // the editor restoring: wait for all roads
    const auto network = manager->GetTrails();
    uint64_t settings = 1469598103934665603ull;
    const float fields[] = {thickness, parapetHeight, parapetWidth, sidewalkRaise, step, colliders ? 1.f : 0.f,
        float(girders), girderDepth, girderWidth, girderMinSpan, parapetLead};
    Mix(settings, fields, sizeof(fields));
    Mix(settings, surfaceMaterial.data(), surfaceMaterial.size());
    Mix(settings, structureMaterial.data(), structureMaterial.size());
    const uint64_t signature = network ? network->Signature() : 0;
    if (signature == m_networkSignature && settings == m_settingsSignature) return;
    Clear();
    m_networkSignature = signature;
    m_settingsSignature = settings;
    if (!network || !Owner->IsEnabledInHierarchy()) return;

    using Vertex = Mesh::Vertex;
    const auto& trails = network->Trails();
    const auto& lengths = network->TrailLengths();
    const std::vector<uint32_t> records = network->RecordTexels();
    // road: the roadbed's road-space positions (uv, metres) and its road's
    // record texel (uv1.x) for the markings (Material::roadMarkings).
    const auto addObject = [&](const std::string& name, const std::vector<glm::vec3>& triangles,
        const std::string& material, const std::vector<glm::vec2>* road = nullptr, uint32_t record = 0)
    {
        if (triangles.size() < 3) return;
        std::vector<Vertex> vertices;
        vertices.reserve(triangles.size());
        for (size_t t = 0; t + 2 < triangles.size(); t += 3)
        {
            const glm::vec3 a = triangles[t], b = triangles[t + 1], c = triangles[t + 2];
            const glm::vec3 normal = glm::normalize(glm::cross(b - a, c - a) + glm::vec3(0.f, 1.e-9f, 0.f));
            // Tangent along the deck's length: the edge most nearly level.
            glm::vec3 tangent = std::abs(glm::normalize(b - a).y) < std::abs(glm::normalize(c - a).y) ? b - a : c - a;
            tangent = glm::normalize(tangent - normal * glm::dot(tangent, normal) + glm::vec3(1.e-9f, 0.f, 0.f));
            for (int corner = 0; corner < 3; ++corner)
            {
                const glm::vec3 p = triangles[t + corner];
                Vertex v{};
                for (int k = 0; k < 3; ++k) { v.pos[k] = p[k]; v.normal[k] = normal[k]; v.tangent[k] = tangent[k]; }
                v.tangent[3] = 1.f;
                // Planar UVs (metres): the materials are triplanar. The
                // roadbed's are road space instead.
                v.uv[0] = p.x; v.uv[1] = p.z;
                if (road && road->size() == triangles.size())
                {
                    v.uv[0] = (*road)[t + corner].x; v.uv[1] = (*road)[t + corner].y;
                    v.uv1[0] = float(record);
                }
                for (int k = 0; k < 4; ++k) v.color[k] = 1.f;
                vertices.push_back(v);
            }
        }
        auto* object = scene->AddObject(name);
        object->runtimeOnly = true;
        if (manager->Owner) scene->SetParentLocal(object, manager->Owner);
        auto* mesh = object->AddComponent<Mesh>();
        if (!mesh->SetAuthoredVertices(std::move(vertices)))
        {
            scene->QueueRemoveObject(scene->GetObjectId(object));
            return;
        }
        mesh->CreateBuffer(provider->GetBufferFactory());
        auto* surface = object->AddComponent<Material>();
        auto json = Engine::Serialization::JsonValue::MakeObject();
        json.Set("materialAsset", Engine::Serialization::JsonValue(material));
        surface->Deserialize(json);
        surface->OnAfterDeserialize(provider);
        if (colliders)
        {
            auto* collider = object->AddComponent<MeshObjectCollider>();
            collider->convex = false;
            auto* body = object->AddComponent<RigidBody>();
            body->bodyType = "Static";
            body->useGravity = false;
        }
        m_objects.push_back(scene->GetObjectId(object));
    };
    for (uint32_t index = 0; index < trails.size(); ++index)
        for (size_t k = 0; k < trails[index].decks.size(); ++k)
        {
            const Geometry geometry = BuildDeck(trails[index], lengths[index], trails[index].decks[k]);
            if (geometry.surface.empty() && geometry.structure.empty()) continue;
            const std::string name = "Deck " + std::to_string(index) + "." + std::to_string(k);
            addObject(name + " roadbed", geometry.surface, surfaceMaterial, &geometry.surfaceRoad,
                index < records.size() ? records[index] : 0u);
            addObject(name + " structure", geometry.structure, structureMaterial);
            ++m_deckCount;
        }
}
}
