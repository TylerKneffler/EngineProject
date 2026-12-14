#include "Core/Components/Terrain/Roads/BridgePier.h"

#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Physics/MeshObjectCollider.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Components/Terrain/Roads/RoadDecks.h"
#include "Core/Components/Terrain/Roads/TerrainTrails.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/Json.h"
#include "Core/Serialization/SceneSerializer.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/constants.hpp>

namespace Engine::Components
{
namespace
{
struct BridgePierRegistration
{
    BridgePierRegistration() { Engine::Serialization::RegisterComponentType<BridgePier>("BridgePier"); }
} registration;

void Mix(uint64_t& hash, const void* data, size_t size)
{
    for (size_t i = 0; i < size; ++i)
        hash = (hash ^ static_cast<const uint8_t*>(data)[i]) * 1099511628211ull;
}

// A quad a0 a1 b0 b1 wound to face `outward`.
void Quad(std::vector<glm::vec3>& out, glm::vec3 a0, glm::vec3 a1, glm::vec3 b0, glm::vec3 b1, glm::vec3 outward)
{
    const auto triangle = [&](glm::vec3 x, glm::vec3 y, glm::vec3 z)
    {
        if (glm::dot(glm::cross(y - x, z - x), outward) >= 0.f) out.insert(out.end(), {x, y, z});
        else out.insert(out.end(), {x, z, y});
    };
    triangle(a0, b0, a1);
    triangle(a1, b0, b1);
}

// A convex solid between two outlines (x, z) of the same count: `bottom` at
// height y0, `top` at y1, sides, top and bottom faces.
void Extrude(std::vector<glm::vec3>& out, const std::vector<glm::vec2>& bottom, float y0,
    const std::vector<glm::vec2>& top, float y1)
{
    const size_t count = bottom.size();
    if (count < 3 || top.size() != count || y1 <= y0) return;
    glm::vec2 centre(0.f);
    for (const auto& p : bottom) centre += p;
    centre /= float(count);
    for (size_t i = 0; i < count; ++i)
    {
        const size_t j = (i + 1) % count;
        const glm::vec2 middle = .25f * (bottom[i] + bottom[j] + top[i] + top[j]) - centre;
        Quad(out, {bottom[i].x, y0, bottom[i].y}, {bottom[j].x, y0, bottom[j].y}, {top[i].x, y1, top[i].y},
            {top[j].x, y1, top[j].y}, {middle.x, 0.f, middle.y});
    }
    for (size_t i = 1; i + 1 < count; ++i)
    {
        const auto fan = [&](const std::vector<glm::vec2>& ring, float y, float facing)
        {
            const glm::vec3 a(ring[0].x, y, ring[0].y), b(ring[i].x, y, ring[i].y), c(ring[i + 1].x, y, ring[i + 1].y);
            if (glm::cross(b - a, c - a).y * facing >= 0.f) out.insert(out.end(), {a, b, c});
            else out.insert(out.end(), {a, c, b});
        };
        fan(top, y1, 1.f);
        fan(bottom, y0, -1.f);
    }
}

std::vector<glm::vec2> Rectangle(float x0, float x1, float z0, float z1)
{
    return {{x0, z0}, {x1, z0}, {x1, z1}, {x0, z1}};
}

std::vector<glm::vec2> Ellipse(float cx, float rx, float rz, int sides = 16)
{
    std::vector<glm::vec2> ring;
    for (int i = 0; i < sides; ++i)
    {
        const float angle = glm::two_pi<float>() * float(i) / float(sides);
        ring.push_back({cx + rx * std::cos(angle), rz * std::sin(angle)});
    }
    return ring;
}

// A point along a polyline and its direction.
float NearestAlong(const std::vector<glm::vec2>& points, glm::vec2 p, glm::vec2& direction, float& distance)
{
    float best = std::numeric_limits<float>::max(), along = 0.f, arc = 0.f;
    direction = {1.f, 0.f};
    for (size_t i = 1; i < points.size(); ++i)
    {
        const glm::vec2 a = points[i - 1], ab = points[i] - a;
        const float length = glm::length(ab);
        const float t = length > 0.f ? std::clamp(glm::dot(p - a, ab) / (length * length), 0.f, 1.f) : 0.f;
        const float d = glm::length(p - (a + ab * t));
        if (d < best)
        {
            best = d;
            along = arc + t * length;
            if (length > 0.f) direction = ab / length;
        }
        arc += length;
    }
    distance = best;
    return along;
}
}

BridgePier::BridgePier()
{
    SetTypeName(COMPONENT_TYPE_NAME(BridgePier));
    RegisterField("style", style, "Pier");
    RegisterField("terrainObjectName", terrainObjectName, "Pier");
    RegisterField("material", material, "Pier");
    RegisterField("columnWidth", columnWidth, "Pier");
    RegisterField("columnDepth", columnDepth, "Pier");
    RegisterField("capDepth", capDepth, "Pier");
    RegisterField("capInset", capInset, "Pier");
    RegisterField("bury", bury, "Pier");
    RegisterField("alignToRoad", alignToRoad, "Pier");
    RegisterField("colliders", colliders, "Pier");
    RegisterFieldTooltip("style", "Hammerhead: one column under a cap beam (overpasses, viaducts). Bent: two columns "
        "under a cap beam. River: a masonry pier with pointed cutwaters, its long side across the road.");
    RegisterFieldTooltip("terrainObjectName", "Object with the Terrain Manager whose road decks this pier holds up. "
        "Empty: the scene's first.");
    RegisterFieldTooltip("columnWidth", "Metres: a column's width across the road (a river pier: its thickness "
        "along the road is 2.5 times this).");
    RegisterFieldTooltip("columnDepth", "Metres: a column's depth along the road.");
    RegisterFieldTooltip("capDepth", "Metres: the cap beam's height under the deck.");
    RegisterFieldTooltip("capInset", "Metres the cap beam stops short of the deck's edges.");
    RegisterFieldTooltip("bury", "Metres the pier reaches below the ground.");
    RegisterFieldTooltip("alignToRoad", "Turn the pier across the road above it; off: the object's own rotation.");
}

TerrainManager* BridgePier::ResolveManager() const
{
    if (!Owner) return nullptr;
    auto* scene = Owner->GetScene();
    // The last one found, while its object stands and terrainObjectName is the same: searching the
    // scene each frame (it runs before the signature check) was 2 ms a frame over a city's 55 piers
    // (2026-12-12).
    if (scene && m_managerObject && m_managerName == terrainObjectName)
        if (auto* object = scene->FindObjectById(m_managerObject))
            if (auto* manager = object->GetComponent<TerrainManager>()) return manager;
    TerrainManager* found = nullptr;
    if (!terrainObjectName.empty())
    {
        auto* object = Owner->FindObjectInSceneByName(terrainObjectName);
        found = object ? object->GetComponent<TerrainManager>() : nullptr;
    }
    else if (scene)
        for (const auto& object : scene->GetObjects())
            if (object)
                if ((found = object->GetComponentInChildren<TerrainManager>(true))) break;
    m_managerObject = found && found->Owner && scene ? scene->GetObjectId(found->Owner) : 0;
    m_managerName = terrainObjectName;
    return found;
}

void BridgePier::Clear()
{
    if (m_child && Owner && Owner->GetScene()) Owner->GetScene()->QueueRemoveObject(m_child);
    m_child = 0;
}

void BridgePier::OnDestroy()
{
    Clear();
}

std::vector<glm::vec3> BridgePier::BuildGeometry(float underside, float left, float right) const
{
    std::vector<glm::vec3> out;
    const float bottom = -std::max(bury, 0.f);
    if (underside <= .2f || left + right <= .5f) return out;
    const float centre = .5f * (right - left);
    const float half = .5f * (left + right);
    const float width = std::max(columnWidth, .2f), depth = std::max(columnDepth, .2f);
    if (style == "River")
    {
        // Long across the road, pointed both ends; battered 1 in 40.
        const float reach = half + 1.f, along = 1.25f * width;
        const auto outline = [&](float inset)
        {
            const float a = reach - inset, z = along - inset;
            return std::vector<glm::vec2>{{centre - a, 0.f}, {centre - a + z, -z}, {centre + a - z, -z},
                {centre + a, 0.f}, {centre + a - z, z}, {centre - a + z, z}};
        };
        const float batter = std::min((underside - bottom) / 40.f, .5f * along - .1f);
        Extrude(out, outline(0.f), bottom, outline(batter), underside);
        return out;
    }
    const float cap = std::clamp(capDepth, .3f, std::max(.3f, .6f * underside));
    const float capTop = underside, capBottom = underside - cap;
    const float capHalf = std::max(half - std::max(capInset, 0.f), .5f * width + .2f);
    const float capAlong = .5f * depth + .3f;
    if (style == "Bent")
    {
        const float spread = std::max(capHalf - width, .5f * width + .2f);
        for (const float x : {centre - spread, centre + spread})
            Extrude(out, Ellipse(x, .5f * width, .5f * depth), bottom, Ellipse(x, .5f * width, .5f * depth),
                capBottom);
        const auto beam = Rectangle(centre - capHalf, centre + capHalf, -capAlong, capAlong);
        Extrude(out, beam, capBottom, beam, capTop);
        return out;
    }
    // Hammerhead: one column, the cap widening from it to the deck's width.
    Extrude(out, Ellipse(centre, .5f * width, .5f * depth), bottom, Ellipse(centre, .5f * width, .5f * depth),
        capBottom);
    Extrude(out, Rectangle(centre - .5f * width - .3f, centre + .5f * width + .3f, -capAlong, capAlong), capBottom,
        Rectangle(centre - capHalf, centre + capHalf, -capAlong, capAlong), capTop);
    return out;
}

void BridgePier::PrepareGeometry(IGraphicsProvider* provider)
{
    if (!Owner || !Owner->GetScene() || !provider) return;
    auto* scene = Owner->GetScene();
    if (scene->IsIncrementalRestoreActive()) return;
    auto* manager = ResolveManager();
    const auto network = manager ? manager->GetTrails() : nullptr;
    const RoadDecks* decks = nullptr;
    for (auto* candidate : scene->GetComponents<RoadDecks>())
        if (candidate) { decks = candidate; break; }
    const glm::dmat4 world = Owner->transform.GetWorldMatrixD();
    uint64_t signature = 1469598103934665603ull;
    Mix(signature, &world, sizeof(world));
    const float fields[] = {columnWidth, columnDepth, capDepth, capInset, bury, alignToRoad ? 1.f : 0.f,
        colliders ? 1.f : 0.f, decks ? decks->thickness : 0.f, decks ? decks->girderDepth : 0.f,
        decks ? float(decks->girders) : 0.f, decks ? decks->parapetWidth : 0.f};
    Mix(signature, fields, sizeof(fields));
    Mix(signature, style.data(), style.size());
    Mix(signature, material.data(), material.size());
    const uint64_t networkSignature = network ? network->Signature() : 0;
    Mix(signature, &networkSignature, sizeof(networkSignature));
    if (signature == m_signature) return;
    // Waiting for its ground: tried again once the loaded cells change, not every frame (a city's
    // piers off the loaded cells searched the decks each frame: 1.6 ms a frame, 2026-12-12).
    if (signature == m_groundWaitSignature && manager && manager->GetLoadedCellsRevision() == m_groundWaitRevision) return;
    m_groundWaitSignature = 0;
    Clear();
    if (!manager || !network || !Owner->IsEnabledInHierarchy())
    {
        m_status = "no Terrain Manager with roads";
        m_signature = signature;
        return;
    }

    // The deck above: the nearest road with a deck over this point.
    const glm::dmat4 managerWorld = manager->Owner ? manager->Owner->transform.GetWorldMatrixD() : glm::dmat4(1.0);
    const glm::dmat4 toManager = glm::inverse(managerWorld);
    const glm::dvec3 position = glm::dvec3(world[3]);
    const glm::dvec3 local = glm::dvec3(toManager * glm::dvec4(position, 1.0));
    const glm::vec2 foot(float(local.x), float(local.z));
    const TerrainTrail* found = nullptr;
    glm::vec2 direction{1.f, 0.f};
    float along = 0.f, bestDistance = std::numeric_limits<float>::max(), length = 0.f;
    const auto& trails = network->Trails();
    for (uint32_t index = 0; index < trails.size(); ++index)
    {
        const auto& trail = trails[index];
        if (trail.decks.empty() || !trail.road || trail.heights.size() != trail.points.size()) continue;
        glm::vec2 d;
        float distance = 0.f;
        const float s = NearestAlong(trail.points, foot, d, distance);
        if (!trail.OnDeck(s) || distance > trail.core + 30.f || distance >= bestDistance) continue;
        found = &trail;
        direction = d;
        along = s;
        bestDistance = distance;
        length = network->TrailLengths()[index];
    }
    if (!found)
    {
        m_status = "no road deck above";
        m_signature = signature;
        return;
    }
    double groundWorld = 0.0;
    if (!manager->TryGetHeightAtWorldPosition(position, groundWorld))
    {
        m_status = "ground not loaded";
        m_groundWaitSignature = signature;   // retried when a cell loads
        m_groundWaitRevision = manager->GetLoadedCellsRevision();
        return;
    }
    m_signature = signature;
    const float ground = float((toManager * glm::dvec4(position.x, groundWorld, position.z, 1.0)).y);
    const auto& road = *found->road;
    const float half = glm::mix(road.halfWidth0, road.halfWidth1, length > 0.f ? along / length : 0.f);
    float walkLeft = 0.f, walkRight = 0.f;
    found->SidewalksAt(along, walkLeft, walkRight);
    const float parapet = decks ? std::max(decks->parapetWidth, .05f) : .4f;
    const float structure = decks ? std::max(decks->thickness, .05f) +
        (decks->girders > 0 ? std::max(decks->girderDepth, 0.f) : 0.f) : 1.2f;
    // The pier's centre line: under the road's centre line where it meets this
    // point's cross-section (the deck's width measured from there).
    const glm::vec2 right2(direction.y, -direction.x);
    const float underside = found->HeightAt(along) - structure - ground;
    // Offset of this point from the road's centre line, across it: the pier's
    // frame keeps the deck's edges where they are.
    glm::vec2 roadPoint = found->points.front();
    {
        float arc = 0.f;
        for (size_t i = 1; i < found->points.size(); ++i)
        {
            const float piece = glm::length(found->points[i] - found->points[i - 1]);
            if (along <= arc + piece)
            {
                roadPoint = glm::mix(found->points[i - 1], found->points[i], piece > 0.f ? (along - arc) / piece : 0.f);
                break;
            }
            arc += piece;
        }
    }
    const float offset = glm::dot(foot - roadPoint, right2);
    const float left = half + walkLeft + parapet + offset, rightEdge = half + walkRight + parapet - offset;
    // The frame: across (x), up (y), along (z); turned by the object's yaw instead when not aligned.
    glm::vec3 xAxis(right2.x, 0.f, right2.y), zAxis(direction.x, 0.f, direction.y);
    if (!alignToRoad)
    {
        const glm::dvec3 objectX = glm::normalize(glm::dvec3(toManager * world * glm::dvec4(1.0, 0.0, 0.0, 0.0)));
        xAxis = glm::normalize(glm::vec3(float(objectX.x), 0.f, float(objectX.z)));
        zAxis = glm::vec3(-xAxis.z, 0.f, xAxis.x);
        zAxis = glm::dot(zAxis, glm::vec3(direction.x, 0.f, direction.y)) < 0.f ? -zAxis : zAxis;
    }
    const auto triangles = BuildGeometry(underside, left, rightEdge);
    if (triangles.empty())
    {
        m_status = "the deck is too low over the ground here";
        return;
    }
    m_status.clear();
    // Pier frame to the pier object's local space.
    const glm::dmat4 toObject = glm::inverse(world) * managerWorld;
    const glm::vec3 origin(foot.x, ground, foot.y);
    using Vertex = Mesh::Vertex;
    std::vector<Vertex> vertices;
    vertices.reserve(triangles.size());
    const auto toLocal = [&](glm::vec3 p)
    {
        const glm::vec3 managerPoint = origin + xAxis * p.x + glm::vec3(0.f, p.y, 0.f) + zAxis * p.z;
        return glm::vec3(toObject * glm::dvec4(glm::dvec3(managerPoint), 1.0));
    };
    for (size_t t = 0; t + 2 < triangles.size(); t += 3)
    {
        const glm::vec3 a = toLocal(triangles[t]), b = toLocal(triangles[t + 1]), c = toLocal(triangles[t + 2]);
        const glm::vec3 normal = glm::normalize(glm::cross(b - a, c - a) + glm::vec3(0.f, 1.e-9f, 0.f));
        glm::vec3 tangent = glm::normalize(b - a + glm::vec3(1.e-9f, 0.f, 0.f));
        tangent = glm::normalize(tangent - normal * glm::dot(tangent, normal) + glm::vec3(0.f, 0.f, 1.e-9f));
        for (const glm::vec3& p : {a, b, c})
        {
            Vertex v{};
            for (int k = 0; k < 3; ++k) { v.pos[k] = p[k]; v.normal[k] = normal[k]; v.tangent[k] = tangent[k]; }
            v.tangent[3] = 1.f;
            v.uv[0] = p.x + p.z;
            v.uv[1] = p.y;
            for (int k = 0; k < 4; ++k) v.color[k] = 1.f;
            vertices.push_back(v);
        }
    }
    auto* object = scene->AddObject(Owner->name + " mesh");
    object->runtimeOnly = true;
    scene->SetParentLocal(object, Owner);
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
    m_child = scene->GetObjectId(object);
}
}
