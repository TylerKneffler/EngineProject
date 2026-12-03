#include "Core/Components/Buildings/BuildingAssembly.h"

#include "Core/Components/Camera/Camera.h"

#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Mesh/InstancedPartDraws.h"
#include "Core/Components/Physics/MeshObjectCollider.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Components/Terrain/Objects/SharedPrefabParts.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/Json.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <map>
#include <mutex>
#include <set>

namespace Engine::Components
{
using Engine::Serialization::JsonValue;

namespace
{
void Mix(uint64_t& hash, const void* data, size_t size)
{
    for (size_t i = 0; i < size; ++i) hash = (hash ^ static_cast<const uint8_t*>(data)[i]) * 1099511628211ull;
}
template<class T> void MixValue(uint64_t& hash, const T& value) { Mix(hash, &value, sizeof(value)); }
void MixText(uint64_t& hash, const std::string& text)
{
    MixValue(hash, text.size());
    Mix(hash, text.data(), text.size());
}

std::string Text(const JsonValue& value, const char* key)
{
    const auto& entry = value[key];
    return entry.IsString() ? entry.AsString() : std::string{};
}

// One instanced draw: a module mesh at a distance level (or its glass), on a material.
struct Part
{
    std::string mesh, material;
    int band = -1;        // -1: every distance; else the level of a `bands`-level chain
    int bands = 1;
    glm::vec2 distances{0.f};
    const std::vector<glm::mat4>* transforms = nullptr;
};

// The kit files in a folder of Assets/Buildings ("Kits" kit.json, "FloorKits" floorkit.json).
std::vector<std::string> KitPaths(const std::string& folder = "Kits", const std::string& file = "kit.json")
{
    std::vector<std::string> kits;
    std::error_code error;
    const std::string root = Mesh::ResolveFilePath("Assets/Buildings/" + folder);
    if (root.empty()) return kits;
    for (const auto& entry : std::filesystem::directory_iterator(root, error))
        if (entry.is_directory() && std::filesystem::exists(entry.path() / file))
            kits.push_back("Assets/Buildings/" + folder + "/" + entry.path().filename().string() + "/" + file);
    std::sort(kits.begin(), kits.end());
    return kits;
}


const char* FaceName(int face)
{
    static const char* names[4] = {"Front", "Right", "Back", "Left"};
    if (face < 0) return "-";
    return names[face % 4];
}

std::string Stem(const std::string& path)
{
    const auto slash = path.find_last_of("/\\");
    std::string stem = slash == std::string::npos ? path : path.substr(slash + 1);
    if (const auto dot = stem.rfind('.'); dot != std::string::npos) stem.resize(dot);
    return stem;
}
}

BuildingAssembly::BuildingAssembly()
{
    SetTypeName(COMPONENT_TYPE_NAME(BuildingAssembly));
    singlecomponent = true;
    RegisterField("width", width, "Building");
    RegisterFieldTooltip("width", "Frontage (m): bays are fitted to it (stretched up to about 15 %).");
    RegisterField("depth", depth, "Building");
    RegisterFieldTooltip("depth", "From the front back (m).");
    RegisterField("floors", floors, "Building");
    RegisterFieldTooltip("floors", "Floors, counting the ground floor.");
    RegisterField("seed", seed, "Building");
    RegisterFieldTooltip("seed", "Picks the options left to chance and places the roof props.");
    RegisterField("entranceColumn", entranceColumn, "Building");
    RegisterFieldTooltip("entranceColumn", "The front's entrance bay, counted from the left end (-1: the kit's rule).");
    RegisterField("sideWindows", sideWindows, "Building");
    RegisterFieldTooltip("sideWindows", "Sides with windows instead of a blind party wall (a corner lot): 1 left, 2 right, 3 both.");
    RegisterField("interior", interior, "Interior");
    RegisterFieldTooltip("interior", "0 the shell only (fake rooms behind the glass), 1 floor "
        "slabs at every floor, 2 floors and a stair core, 3 modular: those and each floor furnished from its floor "
        "kit (rooms, doors, furniture). With an interior the glass is clear.");
    RegisterField("interiorDistance", interiorDistance, "Interior");
    RegisterFieldTooltip("interiorDistance", "Running: the interior is built only while the camera is within this "
        "distance (m) and looking this way (or very near); zoom does not change it, so what hides a player inside "
        "is the same for everyone. Past it the windows show their fake rooms. 0: always built.");
    RegisterField("colliderDistance", colliderDistance, "Interior");
    RegisterFieldTooltip("colliderDistance", "Running: the interior's colliders only within this distance of the "
        "camera (m; 0: always with the interior).");
    RegisterField("colliders", colliders, "Interior");
    RegisterFieldTooltip("colliders", "With an interior, in a running scene: colliders for the walls, floors and "
        "stairs (one static triangle mesh).");
    RegisterField("shadowProxy", shadowProxy, "Shadows");
    RegisterFieldTooltip("shadowProxy", "A solid box inside the walls, drawn into the shadow maps only: the sun "
        "cannot shine through the hollow building's seams and windows.");
    RegisterField("podiumFloors", podiumFloors, "Building");
    RegisterFieldTooltip("podiumFloors", "Rectangles: floors of a podium on the whole lot, the floors above set back "
        "(0: none; a second tier). Outline buildings set their tiers instead.");
    RegisterField("setback", setback, "Building");
    RegisterFieldTooltip("setback", "Rectangles: how far the floors above the podium stand back on every side (m).");
}

BuildingAssemblySpec BuildingAssembly::Spec() const
{
    BuildingAssemblySpec spec;
    spec.width = width;
    spec.depth = depth;
    spec.floors = floors;
    spec.seed = seed;
    spec.groundRole = groundRole;
    spec.podiumFloors = podiumFloors;
    spec.setback = setback;
    spec.extra = extra;
    spec.entranceColumn = entranceColumn;
    spec.sideWindows = sideWindows;
    spec.choices = choices;
    spec.overrides = overrides;
    spec.bayOverlays = bayOverlays;
    spec.tiers = tiers;
    spec.interior = BuiltInterior();
    spec.groundFloorKit = groundFloorKit;
    spec.floorKit = floorKit;
    spec.roomTypes = roomTypes;
    spec.pieceEdits = pieceEdits;
    spec.addedProps = addedProps;
    return spec;
}

int BuildingAssembly::BuiltInterior() const
{
    const bool running = Owner && Owner->GetScene() && Owner->GetScene()->HasStarted();
    if (!running || !(interiorDistance > 0.f)) return interior;
    return m_interiorOpen ? interior : InteriorNone;
}

std::shared_ptr<const BuildingKitDefinition> BuildingAssembly::Kit() const
{
    return LoadBuildingKit(kitAsset);
}

std::vector<BuildingModulePlacement> BuildingAssembly::Assemble() const
{
    const auto kit = Kit();
    return kit ? AssembleBuilding(*kit, Spec()) : std::vector<BuildingModulePlacement>{};
}

bool BuildingAssembly::MakeOutline()
{
    if (!tiers.empty()) return false;
    const auto outline = BuildingOutlineSpec(Spec());
    if (outline.tiers.empty()) return false;
    tiers = outline.tiers;
    overrides = outline.overrides;
    bayOverlays = outline.bayOverlays;
    podiumFloors = 0;
    setback = 0.f;
    sideWindows = 0;
    Rebuild();
    return true;
}

void BuildingAssembly::SetRoomType(int floor, int room, const std::string& type)
{
    roomTypes.erase(std::remove_if(roomTypes.begin(), roomTypes.end(), [&](const auto& entry) {
        return entry.floor == floor && entry.room == room;
    }), roomTypes.end());
    pieceEdits.erase(std::remove_if(pieceEdits.begin(), pieceEdits.end(), [&](const auto& entry) {
        return entry.floor == floor && entry.room == room;
    }), pieceEdits.end());
    if (!type.empty()) roomTypes.push_back({floor, room, type});
    Rebuild();
}

BuildingAssemblySpec::PieceEdit& BuildingAssembly::EditPiece(int floor, int room, int piece)
{
    for (auto& entry : pieceEdits)
        if (entry.floor == floor && entry.room == room && entry.piece == piece) return entry;
    BuildingAssemblySpec::PieceEdit entry;
    entry.floor = floor;
    entry.room = room;
    entry.piece = piece;
    pieceEdits.push_back(entry);
    return pieceEdits.back();
}

bool BuildingAssembly::ClearPieceEdit(int floor, int room, int piece)
{
    const auto before = pieceEdits.size();
    pieceEdits.erase(std::remove_if(pieceEdits.begin(), pieceEdits.end(), [&](const auto& entry) {
        return entry.floor == floor && entry.room == room && entry.piece == piece;
    }), pieceEdits.end());
    if (pieceEdits.size() == before) return false;
    Rebuild();
    return true;
}

void BuildingAssembly::SetBayOverride(int face, int column, int floor, const std::string& module)
{
    for (auto& entry : overrides)
        if (entry.face == face && entry.column == column && entry.floor == floor)
        {
            entry.module = module;
            Rebuild();
            return;
        }
    overrides.push_back({face, column, floor, module});
    Rebuild();
}

bool BuildingAssembly::ClearBayOverride(int face, int column, int floor)
{
    const auto before = overrides.size();
    overrides.erase(std::remove_if(overrides.begin(), overrides.end(), [&](const auto& entry) {
        return entry.face == face && entry.column == column && entry.floor == floor;
    }), overrides.end());
    if (overrides.size() == before) return false;
    Rebuild();
    return true;
}

bool BuildingAssembly::HasBayOverlay(int face, int column, int floor, const std::string& name) const
{
    return std::any_of(bayOverlays.begin(), bayOverlays.end(), [&](const auto& entry) {
        return entry.face == face && entry.column == column && entry.floor == floor && entry.name == name;
    });
}

bool BuildingAssembly::SetBayOverlay(int face, int column, int floor, const std::string& name, bool on)
{
    if (HasBayOverlay(face, column, floor, name) == on) return false;
    if (on) bayOverlays.push_back({face, column, floor, name});
    else
        bayOverlays.erase(std::remove_if(bayOverlays.begin(), bayOverlays.end(), [&](const auto& entry) {
            return entry.face == face && entry.column == column && entry.floor == floor && entry.name == name;
        }), bayOverlays.end());
    Rebuild();
    return true;
}

void BuildingAssembly::SetEntranceColumn(int column)
{
    column = std::max(-1, column);
    if (entranceColumn == column) return;
    entranceColumn = column;
    Rebuild();
}

uint64_t BuildingAssembly::Signature(IGraphicsProvider* provider, bool shared) const
{
    uint64_t hash = 1469598103934665603ull;
    MixValue(hash, provider);
    MixValue(hash, shared);
    MixValue(hash, Kit().get());   // a reloaded kit is a new definition
    MixText(hash, kitAsset);
    MixValue(hash, width);
    MixValue(hash, depth);
    MixValue(hash, floors);
    MixValue(hash, seed);
    MixText(hash, groundRole);
    MixValue(hash, podiumFloors);
    MixValue(hash, setback);
    MixText(hash, extra);
    MixValue(hash, entranceColumn);
    MixValue(hash, sideWindows);
    MixValue(hash, interior);
    MixText(hash, groundFloorKit);
    MixText(hash, floorKit);
    MixValue(hash, BuiltInterior());
    MixValue(hash, m_collidersOpen || !(colliderDistance > 0.f));
    if (interior == InteriorModular)
        if (const auto kit = Kit())
        {
            // A reloaded floor kit is a new definition.
            MixValue(hash, LoadBuildingFloorKit(groundFloorKit.empty() ? kit->groundFloorKit : groundFloorKit).get());
            MixValue(hash, LoadBuildingFloorKit(floorKit.empty() ? kit->upperFloorKit : floorKit).get());
        }
    MixValue(hash, colliders);
    MixValue(hash, shadowProxy);
    for (const auto& [role, option] : choices)
    {
        MixText(hash, role);
        MixValue(hash, option);
    }
    for (const auto& entry : overrides)
    {
        MixValue(hash, entry.face);
        MixValue(hash, entry.column);
        MixValue(hash, entry.floor);
        MixText(hash, entry.module);
    }
    for (const auto& entry : bayOverlays)
    {
        MixValue(hash, entry.face);
        MixValue(hash, entry.column);
        MixValue(hash, entry.floor);
        MixText(hash, entry.name);
    }
    for (const auto& entry : roomTypes)
    {
        MixValue(hash, entry.floor);
        MixValue(hash, entry.room);
        MixText(hash, entry.type);
    }
    for (const auto& entry : pieceEdits)
    {
        MixValue(hash, entry.floor);
        MixValue(hash, entry.room);
        MixValue(hash, entry.piece);
        MixValue(hash, entry.remove);
        MixText(hash, entry.prop);
        MixValue(hash, entry.moved);
        MixValue(hash, entry.at);
        MixValue(hash, entry.yaw);
    }
    for (const auto& entry : addedProps)
    {
        MixValue(hash, entry.floor);
        MixText(hash, entry.prop);
        MixValue(hash, entry.at);
        MixValue(hash, entry.yaw);
    }
    for (const auto& tier : tiers)
    {
        MixValue(hash, tier.fromFloor);
        MixValue(hash, tier.outline.size());
        for (const auto& point : tier.outline) MixValue(hash, point);
        MixValue(hash, tier.edges.size());
        for (int kind : tier.edges) MixValue(hash, kind);
        MixValue(hash, tier.courts.size());
        for (const auto& court : tier.courts)
        {
            MixValue(hash, court.size());
            for (const auto& point : court) MixValue(hash, point);
        }
    }
    if (shared && Owner)
    {
        // Shared draws hold world-space placements: moving the building rebuilds them.
        const glm::mat4 world = Owner->transform.GetWorldMatrix();
        Mix(hash, &world, sizeof(world));
        MixValue(hash, Owner->layer);
    }
    return hash;
}

void BuildingAssembly::Rebuild()
{
    m_built = 0;
    m_boundsRadius = -1.f;
    MarkConfigurationDirty();
    if (Owner && Owner->GetScene()) DeferGraphicsPreparation(Owner->GetScene()->GetGraphicsProvider());
}

void BuildingAssembly::Clear()
{
    if (m_collision && Owner && Owner->GetScene())
        if (auto* object = Owner->GetScene()->FindObjectById(m_collision)) Owner->GetScene()->RemoveObject(object);
    m_collision = 0;
    if (m_shadowProxy && Owner && Owner->GetScene())
        if (auto* object = Owner->GetScene()->FindObjectById(m_shadowProxy)) Owner->GetScene()->RemoveObject(object);
    m_shadowProxy = 0;
    m_draws.Clear(Owner);
    m_statistics = {};
}

void BuildingAssembly::OnAfterDeserialize(IGraphicsProvider* provider)
{
    if (provider && !DeferGraphicsPreparation(provider)) PrepareGraphicsResources(provider);
}

void BuildingAssembly::Enabled()
{
    Rebuild();
}

void BuildingAssembly::Disabled()
{
    Clear();
    m_built = 0;
}

void BuildingAssembly::OnDestroy()
{
    Clear();
}

void BuildingAssembly::PrepareGraphicsResources(IGraphicsProvider* provider)
{
    if (!provider || !Owner || !Owner->GetScene()) return;
    if (!Owner->IsEnabledInHierarchy())
    {
        Clear();
        m_built = 0;
        return;
    }
    auto* scene = Owner->GetScene();
    const bool shared = SharedPrefabParts::Enabled() && scene->HasStarted();
    const uint64_t signature = Signature(provider, shared);
    const bool missing = m_draws.Missing(*Owner);
    if (signature == m_built && !missing) return;
    Clear();
    try
    {
        Build(provider, shared);
        m_built = signature;
    }
    catch (const std::exception& failure)
    {
        Clear();
        m_error = failure.what();
        m_built = signature;   // not again until something changes
    }
}

void BuildingAssembly::Build(IGraphicsProvider* provider, bool shared)
{
    std::string error;
    const auto kit = LoadBuildingKit(kitAsset, &error);
    if (!kit)
    {
        m_error = error.empty() ? "no kit" : error;
        return;
    }
    m_error.clear();
    const auto placements = AssembleBuilding(*kit, Spec());
    m_statistics.placements = placements.size();
    m_statistics.shared = shared;

    // Placements of each mesh, in the building's frame.
    std::map<std::string, std::vector<glm::mat4>> byMesh;
    for (const auto& placement : placements) byMesh[placement.mesh].push_back(placement.Matrix());

    // Each mesh's draws: its distance levels on the kit material, its glass on the glass material.
    const glm::vec2 distances(kit->lodDistances.size() > 0 ? kit->lodDistances[0] : 35.f,
        kit->lodDistances.size() > 1 ? kit->lodDistances[1] : 1.e20f);
    std::vector<Part> parts;
    for (const auto& [mesh, transforms] : byMesh)
    {
        std::vector<std::string> chain{mesh};
        if (const auto found = kit->lods.find(mesh); found != kit->lods.end())
            chain.insert(chain.end(), found->second.begin(), found->second.end());
        if (chain.size() > 3) chain.resize(3);
        const int bands = static_cast<int>(chain.size());
        for (int band = 0; band < bands; ++band)
        {
            if (chain[size_t(band)].empty()) continue;   // hidden at this distance
            parts.push_back({chain[size_t(band)], kit->material, bands > 1 ? band : -1, bands, distances, &transforms});
        }
        // With an interior the glass is clear (the real floors show), else its fake rooms.
        const std::string& glassMaterial = BuiltInterior() != InteriorNone &&
            !kit->clearGlassMaterial.empty() ? kit->clearGlassMaterial : kit->glassMaterial;
        if (const auto glass = kit->glassParts.find(mesh); glass != kit->glassParts.end())
            parts.push_back({glass->second, glassMaterial.empty() ? kit->material : glassMaterial, -1, 1,
                distances, &transforms});
    }
    m_statistics.parts = parts.size();

    std::vector<InstancedPartDraws::Part> draws;
    for (const auto& part : parts)
        draws.push_back({part.mesh, part.material, part.band, part.bands, part.distances, part.transforms});
    m_draws.Build(*Owner, provider, draws, shared, "BuildingAssembly");
    m_statistics.objects = m_draws.Count();
    if (shadowProxy) BuildShadowProxy(provider, *kit);
    if (BuiltInterior() != InteriorNone && colliders && Owner->GetScene()->HasStarted() &&
        (m_collidersOpen || !(colliderDistance > 0.f)))
        BuildColliders(*kit, placements);
}

bool BuildingAssembly::UpdateBounds()
{
    // The building's bounding sphere (its frame): the outline (or rectangle) up to the top
    // floor and crown. Kept until a setting changes (Rebuild, Deserialize).
    if (m_boundsRadius >= 0.f) return true;
    const auto kit = Kit();
    if (!kit) return false;
    glm::vec2 low(0.f, -depth), high(width, 0.f);
    if (!tiers.empty())
    {
        low = glm::vec2(std::numeric_limits<float>::max());
        high = -low;
        for (const auto& tier : tiers)
            for (const auto& point : tier.outline) { low = glm::min(low, point); high = glm::max(high, point); }
    }
    const float top = kit->ground + float(std::max(0, floors - 1)) * kit->floor + kit->crown + 1.f;
    m_boundsCentre = {(low.x + high.x) * .5f, top * .5f, (low.y + high.y) * .5f};
    m_boundsRadius = glm::length(glm::vec3(high.x - low.x, top, high.y - low.y)) * .5f;
    return true;
}

void BuildingAssembly::UpdateInteriors(Engine::Scene::Scene& scene)
{
    if (!scene.HasStarted()) return;   // the editor keeps every interior
    auto* camera = scene.FindGameCamera();
    if (!camera || !camera->Owner) return;
    // The camera's eye and view direction, and a cone round it holding the whole view at any
    // aspect up to 21:9, with a margin (turning a little never finds a closed interior).
    const auto pose = camera->GetWorldPose();
    const glm::vec3 eye(pose.eye);
    const glm::dvec3 look = pose.target - pose.eye;
    if (glm::length(look) < 1e-9) return;
    const glm::vec3 forward(glm::normalize(look));
    const float halfFov = glm::radians(std::clamp(camera->fov, 1.f, 179.f)) * .5f;
    const float cone = std::min(glm::radians(89.f), std::atan(std::tan(halfFov) * std::sqrt(1.f + 2.4f * 2.4f)) +
        glm::radians(10.f));
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    struct Change { BuildingAssembly* building; float distance; bool interior, colliders; };
    std::vector<Change> changes;
    for (auto* building : scene.GetComponents<BuildingAssembly>())
    {
        if (!building->Owner || building->interior == InteriorNone ||
            !building->Owner->IsEnabledInHierarchy() || !building->UpdateBounds())
            continue;
        const glm::mat4 world = building->Owner->transform.GetWorldMatrix();
        const glm::vec3 centre(world * glm::vec4(building->m_boundsCentre, 1.f));
        const float scale = std::max({glm::length(glm::vec3(world[0])), glm::length(glm::vec3(world[1])),
            glm::length(glm::vec3(world[2]))});
        const float radius = building->m_boundsRadius * scale;
        const glm::vec3 toCentre = centre - eye;
        const float centreDistance = glm::length(toCentre);
        const float distance = std::max(0.f, centreDistance - radius);   // to its nearest side
        // In view: the sphere reaches into the cone (or the camera is inside it).
        bool inView = centreDistance <= radius;
        if (!inView)
        {
            const float angle = std::acos(std::clamp(glm::dot(toCentre / centreDistance, forward), -1.f, 1.f));
            inView = angle - std::asin(std::clamp(radius / centreDistance, 0.f, 1.f)) <= cone;
        }
        const bool always = !(building->interiorDistance > 0.f);
        const bool wanted = always || (distance <= building->interiorDistance &&
            (inView || distance <= InteriorNearDistance));
        if (wanted) building->m_lastWanted = now;
        // Open at once; close once it has not been wanted for a while, or straight away past
        // the look-in distance (no one can look in there).
        bool open = building->m_interiorOpen;
        if (wanted) open = true;
        else if (distance > building->interiorDistance * 1.1f ||
            now - building->m_lastWanted > InteriorCloseDelay) open = false;
        const bool colliders = open && (!(building->colliderDistance > 0.f) ||
            distance <= building->colliderDistance * (building->m_collidersOpen ? 1.1f : 1.f));
        if (open != building->m_interiorOpen || colliders != building->m_collidersOpen)
            changes.push_back({building, distance, open, colliders});
    }
    // The nearest first, a few a frame (each rebuilds its building).
    std::sort(changes.begin(), changes.end(), [](const Change& a, const Change& b) { return a.distance < b.distance; });
    if (changes.size() > size_t(InteriorChangesPerFrame)) changes.resize(size_t(InteriorChangesPerFrame));
    for (const auto& change : changes)
    {
        change.building->m_interiorOpen = change.interior;
        change.building->m_collidersOpen = change.colliders;
        change.building->Rebuild();
    }
}

namespace
{
// A mesh file's triangles (positions, three per triangle), read once per path.
std::shared_ptr<const std::vector<glm::vec3>> CollisionTriangles(const std::string& path)
{
    static std::mutex mutex;
    static std::map<std::string, std::shared_ptr<const std::vector<glm::vec3>>> cache;
    std::lock_guard lock(mutex);
    if (const auto found = cache.find(path); found != cache.end()) return found->second;
    auto triangles = std::make_shared<std::vector<glm::vec3>>();
    try
    {
        Mesh mesh;
        mesh.LoadFromFile(path);
        const auto& vertices = mesh.GetVertices();
        const auto& indices = mesh.GetIndices();
        const auto at = [&](size_t i) { return glm::vec3(vertices[i].pos[0], vertices[i].pos[1], vertices[i].pos[2]); };
        if (!indices.empty())
        {
            for (size_t k = 0; k + 2 < indices.size(); k += 3)
                if (indices[k] < vertices.size() && indices[k + 1] < vertices.size() && indices[k + 2] < vertices.size())
                    triangles->insert(triangles->end(), {at(indices[k]), at(indices[k + 1]), at(indices[k + 2])});
        }
        else
            for (size_t k = 0; k + 2 < vertices.size(); k += 3) triangles->insert(triangles->end(), {at(k), at(k + 1), at(k + 2)});
    }
    catch (const std::exception&) {}
    cache[path] = triangles;
    return triangles;
}
}

void BuildingAssembly::BuildShadowProxy(IGraphicsProvider* provider, const BuildingKitDefinition& kit)
{
    static const std::string material = "Assets/Buildings/ShadowProxy/shadow_proxy.material";
    const auto triangles = BuildingShadowProxyTriangles(kit, Spec());
    if (triangles.size() < 3) return;
    std::vector<Mesh::Vertex> vertices;
    vertices.reserve(triangles.size());
    for (size_t i = 0; i + 2 < triangles.size(); i += 3)
    {
        glm::vec3 normal = glm::cross(triangles[i + 1] - triangles[i], triangles[i + 2] - triangles[i]);
        normal = glm::dot(normal, normal) > 0.f ? glm::normalize(normal) : glm::vec3(0.f, 1.f, 0.f);
        for (size_t k = 0; k < 3; ++k)
        {
            Mesh::Vertex vertex{};
            for (int axis = 0; axis < 3; ++axis)
            {
                vertex.pos[axis] = triangles[i + k][axis];
                vertex.normal[axis] = normal[axis];
            }
            vertex.tangent[0] = 1.f;
            vertex.tangent[3] = 1.f;
            for (float& channel : vertex.color) channel = 1.f;
            vertices.push_back(vertex);
        }
    }
    auto* scene = Owner->GetScene();
    auto* object = scene->AddObject(Owner->name + " shadow proxy");
    object->runtimeOnly = true;
    scene->SetParentLocal(object, Owner);
    std::vector<uint32_t> indices(vertices.size());
    for (size_t i = 0; i < indices.size(); ++i) indices[i] = static_cast<uint32_t>(i);
    auto* mesh = object->AddComponent<Mesh>();
    if (!mesh->SetIndexedGeometry(std::move(vertices), std::move(indices)))
    {
        scene->RemoveObject(object);
        return;
    }
    if (provider) mesh->CreateBuffer(provider->GetBufferFactory());
    auto* shadowMaterial = object->AddComponent<Material>();
    if (!shadowMaterial->LoadFromFile(material))
    {
        scene->RemoveObject(object);
        return;
    }
    shadowMaterial->OnAfterDeserialize(provider);
    m_shadowProxy = scene->GetObjectId(object);
}

void BuildingAssembly::BuildColliders(const BuildingKitDefinition& kit,
    const std::vector<BuildingModulePlacement>& placements)
{
    // The shell's pieces at their last distance level (the openings stay, the trims go), the
    // floors, the core (its stairs) and the floor kits' partitions and doors in full, their
    // furniture as footprint blocks (waist high), roof props and overlays left out.
    std::vector<Mesh::Vertex> vertices;
    const auto add = [&](const glm::mat4& matrix, glm::vec3 p) {
        p = glm::vec3(matrix * glm::vec4(p, 1.f));
        Mesh::Vertex vertex{};
        vertex.pos[0] = p.x;
        vertex.pos[1] = p.y;
        vertex.pos[2] = p.z;
        vertex.normal[1] = 1.f;
        vertices.push_back(vertex);
    };
    for (const auto& placement : placements)
    {
        if (placement.overlay) continue;
        if (placement.role.rfind("interior.prop.", 0) == 0)
        {
            // The footprint (x centred, z 0..depth) as a closed box 0.9 m high.
            const float w = placement.size.x * .5f, d = placement.size.y, h = .9f;
            const glm::vec3 c[8] = {{-w, 0, 0}, {w, 0, 0}, {w, 0, d}, {-w, 0, d}, {-w, h, 0}, {w, h, 0}, {w, h, d}, {-w, h, d}};
            static const int faces[6][4] = {{0, 1, 2, 3}, {4, 7, 6, 5}, {0, 4, 5, 1}, {1, 5, 6, 2}, {2, 6, 7, 3}, {3, 7, 4, 0}};
            const glm::mat4 matrix = placement.Matrix();
            for (const auto& face : faces)
                for (const int k : {0, 1, 2, 0, 2, 3}) add(matrix, c[face[k]]);
            continue;
        }
        const bool interiorPiece = placement.role.rfind("core.", 0) == 0 ||
            placement.role.rfind("interior.", 0) == 0 || placement.role == "prop.roof_tri";
        if (!interiorPiece && placement.role.rfind("prop.", 0) == 0) continue;
        std::string path = placement.mesh;
        if (!interiorPiece)
            if (const auto chain = kit.lods.find(path); chain != kit.lods.end())
                for (auto level = chain->second.rbegin(); level != chain->second.rend(); ++level)
                    if (!level->empty()) { path = *level; break; }
        const auto triangles = CollisionTriangles(path);
        const glm::mat4 matrix = placement.Matrix();
        for (const auto& point : *triangles) add(matrix, point);
    }
    if (vertices.size() < 3) return;
    auto* scene = Owner->GetScene();
    auto* object = scene->AddObject(Owner->name + " colliders");
    object->runtimeOnly = true;
    scene->SetParentLocal(object, Owner);
    std::vector<uint32_t> indices(vertices.size());
    for (size_t i = 0; i < indices.size(); ++i) indices[i] = static_cast<uint32_t>(i);
    m_statistics.colliderTriangles = vertices.size() / 3;
    auto* mesh = object->AddComponent<Mesh>();
    mesh->SetIndexedGeometry(std::move(vertices), std::move(indices));
    mesh->SetAnimationVisible(false);   // collision only, never drawn
    auto* collider = object->AddComponent<MeshObjectCollider>();
    collider->convex = false;
    auto* body = object->AddComponent<RigidBody>();
    body->bodyType = "Static";
    body->useGravity = false;
    body->friction = .9f;
    body->restitution = 0.f;
    m_collision = scene->GetObjectId(object);
    std::fprintf(stderr, "[Buildings] %s: colliders, %zu triangles\n", Owner->name.c_str(),
        m_statistics.colliderTriangles);
}

JsonValue BuildingAssembly::Serialize() const
{
    JsonValue out = Component::Serialize();
    out.Set("kit", JsonValue(kitAsset));
    if (!groundRole.empty()) out.Set("groundRole", JsonValue(groundRole));
    if (!groundFloorKit.empty()) out.Set("groundFloorKit", JsonValue(groundFloorKit));
    if (!floorKit.empty()) out.Set("floorKit", JsonValue(floorKit));
    if (!extra.empty()) out.Set("extra", JsonValue(extra));
    if (!choices.empty())
    {
        JsonValue list = JsonValue::MakeArray(choices.size());
        for (const auto& [role, option] : choices)
            list.Push(JsonValue::MakeObject().Set("role", JsonValue(role)).Set("option", JsonValue(option)));
        out.Set("choices", std::move(list));
    }
    if (!overrides.empty())
    {
        JsonValue list = JsonValue::MakeArray(overrides.size());
        for (const auto& entry : overrides)
            list.Push(JsonValue::MakeObject().Set("face", JsonValue(entry.face))
                .Set("column", JsonValue(entry.column)).Set("floor", JsonValue(entry.floor))
                .Set("module", JsonValue(entry.module)));
        out.Set("overrides", std::move(list));
    }
    if (!bayOverlays.empty())
    {
        JsonValue list = JsonValue::MakeArray(bayOverlays.size());
        for (const auto& entry : bayOverlays)
            list.Push(JsonValue::MakeObject().Set("face", JsonValue(entry.face))
                .Set("column", JsonValue(entry.column)).Set("floor", JsonValue(entry.floor))
                .Set("name", JsonValue(entry.name)));
        out.Set("bayOverlays", std::move(list));
    }
    if (!tiers.empty())
    {
        // Points as flat x, z lists (cm-exact numbers as written).
        const auto points = [](const std::vector<glm::vec2>& ring) {
            JsonValue list = JsonValue::MakeArray(ring.size() * 2);
            for (const auto& point : ring) list.Push(JsonValue(point.x)).Push(JsonValue(point.y));
            return list;
        };
        JsonValue list = JsonValue::MakeArray(tiers.size());
        for (const auto& tier : tiers)
        {
            JsonValue entry = JsonValue::MakeObject();
            entry.Set("from", JsonValue(tier.fromFloor)).Set("outline", points(tier.outline));
            if (!tier.edges.empty())
            {
                JsonValue kinds = JsonValue::MakeArray(tier.edges.size());
                for (int kind : tier.edges) kinds.Push(JsonValue(kind));
                entry.Set("edges", std::move(kinds));
            }
            if (!tier.courts.empty())
            {
                JsonValue courts = JsonValue::MakeArray(tier.courts.size());
                for (const auto& court : tier.courts) courts.Push(JsonValue::MakeObject().Set("outline", points(court)));
                entry.Set("courts", std::move(courts));
            }
            list.Push(std::move(entry));
        }
        out.Set("tiers", std::move(list));
    }
    // The interior's hand edits (points as x, z).
    if (!roomTypes.empty())
    {
        JsonValue list = JsonValue::MakeArray(roomTypes.size());
        for (const auto& entry : roomTypes)
            list.Push(JsonValue::MakeObject().Set("floor", JsonValue(entry.floor)).Set("room", JsonValue(entry.room))
                .Set("kind", JsonValue(entry.type)));   // not "type": the XML scene file reads that as an element type
        out.Set("roomTypes", std::move(list));
    }
    if (!pieceEdits.empty())
    {
        JsonValue list = JsonValue::MakeArray(pieceEdits.size());
        for (const auto& entry : pieceEdits)
        {
            JsonValue item = JsonValue::MakeObject();
            item.Set("floor", JsonValue(entry.floor)).Set("room", JsonValue(entry.room))
                .Set("piece", JsonValue(entry.piece));
            if (entry.remove) item.Set("remove", JsonValue(true));
            if (!entry.prop.empty()) item.Set("prop", JsonValue(entry.prop));
            if (entry.moved)
                item.Set("moved", JsonValue(true)).Set("x", JsonValue(entry.at.x)).Set("z", JsonValue(entry.at.y))
                    .Set("yaw", JsonValue(entry.yaw));
            list.Push(std::move(item));
        }
        out.Set("pieceEdits", std::move(list));
    }
    if (!addedProps.empty())
    {
        JsonValue list = JsonValue::MakeArray(addedProps.size());
        for (const auto& entry : addedProps)
            list.Push(JsonValue::MakeObject().Set("floor", JsonValue(entry.floor)).Set("prop", JsonValue(entry.prop))
                .Set("x", JsonValue(entry.at.x)).Set("z", JsonValue(entry.at.y)).Set("yaw", JsonValue(entry.yaw)));
        out.Set("addedProps", std::move(list));
    }
    return out;
}

void BuildingAssembly::Deserialize(const JsonValue& value)
{
    Component::Deserialize(value);
    if (value.Has("kit")) kitAsset = Text(value, "kit");
    groundRole = Text(value, "groundRole");
    groundFloorKit = Text(value, "groundFloorKit");
    floorKit = Text(value, "floorKit");
    extra = Text(value, "extra");
    choices.clear();
    const auto& list = value["choices"];
    for (size_t i = 0; i < list.ArraySize(); ++i)
    {
        const auto& entry = list.ArrayAt(i);
        if (const std::string role = Text(entry, "role"); !role.empty() && entry["option"].IsNumber())
            choices[role] = entry["option"].AsInt();
    }
    overrides.clear();
    const auto& bays = value["overrides"];
    for (size_t i = 0; i < bays.ArraySize(); ++i)
    {
        const auto& entry = bays.ArrayAt(i);
        overrides.push_back({entry["face"].IsNumber() ? entry["face"].AsInt() : 0,
            entry["column"].IsNumber() ? entry["column"].AsInt() : 0,
            entry["floor"].IsNumber() ? entry["floor"].AsInt() : 0, Text(entry, "module")});
    }
    bayOverlays.clear();
    const auto& laid = value["bayOverlays"];
    for (size_t i = 0; i < laid.ArraySize(); ++i)
    {
        const auto& entry = laid.ArrayAt(i);
        if (const std::string name = Text(entry, "name"); !name.empty())
            bayOverlays.push_back({entry["face"].IsNumber() ? entry["face"].AsInt() : 0,
                entry["column"].IsNumber() ? entry["column"].AsInt() : 0,
                entry["floor"].IsNumber() ? entry["floor"].AsInt() : 0, name});
    }
    tiers.clear();
    const auto points = [](const JsonValue& list) {
        std::vector<glm::vec2> ring;
        for (size_t k = 0; k + 1 < list.ArraySize(); k += 2)
            ring.emplace_back(list.ArrayAt(k).AsFloat(), list.ArrayAt(k + 1).AsFloat());
        return ring;
    };
    const auto& tierList = value["tiers"];
    for (size_t i = 0; i < tierList.ArraySize(); ++i)
    {
        const auto& entry = tierList.ArrayAt(i);
        BuildingTier tier;
        tier.fromFloor = entry["from"].IsNumber() ? entry["from"].AsInt() : 0;
        tier.outline = points(entry["outline"]);
        for (size_t k = 0; k < entry["edges"].ArraySize(); ++k)
            tier.edges.push_back(entry["edges"].ArrayAt(k).IsNumber() ? entry["edges"].ArrayAt(k).AsInt() : EdgeRear);
        for (size_t k = 0; k < entry["courts"].ArraySize(); ++k)
            tier.courts.push_back(points(entry["courts"].ArrayAt(k)["outline"]));
        if (tier.outline.size() >= 3) tiers.push_back(std::move(tier));
    }
    const auto number = [](const JsonValue& entry, const char* key) {
        return entry[key].IsNumber() ? entry[key].AsInt() : 0;
    };
    const auto real = [](const JsonValue& entry, const char* key) {
        return entry[key].IsNumber() ? entry[key].AsFloat() : 0.f;
    };
    const auto flag = [](const JsonValue& entry, const char* key) {
        return entry[key].IsBool() ? entry[key].AsBool() : entry[key].IsString() && entry[key].AsString() == "true";
    };
    roomTypes.clear();
    for (size_t i = 0; i < value["roomTypes"].ArraySize(); ++i)
    {
        const auto& entry = value["roomTypes"].ArrayAt(i);
        if (const std::string type = Text(entry, "kind"); !type.empty())
            roomTypes.push_back({number(entry, "floor"), number(entry, "room"), type});
    }
    pieceEdits.clear();
    for (size_t i = 0; i < value["pieceEdits"].ArraySize(); ++i)
    {
        const auto& entry = value["pieceEdits"].ArrayAt(i);
        BuildingAssemblySpec::PieceEdit edit;
        edit.floor = number(entry, "floor");
        edit.room = number(entry, "room");
        edit.piece = number(entry, "piece");
        edit.remove = flag(entry, "remove");
        edit.prop = Text(entry, "prop");
        edit.moved = flag(entry, "moved");
        edit.at = {real(entry, "x"), real(entry, "z")};
        edit.yaw = real(entry, "yaw");
        pieceEdits.push_back(std::move(edit));
    }
    addedProps.clear();
    for (size_t i = 0; i < value["addedProps"].ArraySize(); ++i)
    {
        const auto& entry = value["addedProps"].ArrayAt(i);
        if (const std::string prop = Text(entry, "prop"); !prop.empty())
            addedProps.push_back({number(entry, "floor"), prop, {real(entry, "x"), real(entry, "z")}, real(entry, "yaw")});
    }
    m_built = 0;
    m_boundsRadius = -1.f;
    if (Owner && Owner->GetScene()) DeferGraphicsPreparation(Owner->GetScene()->GetGraphicsProvider());
}

bool BuildingAssembly::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed = false;
    // Kit: the kits under Assets/Buildings/Kits (or a path typed in).
    {
        auto kits = KitPaths();
        if (std::find(kits.begin(), kits.end(), kitAsset) == kits.end()) kits.insert(kits.begin(), kitAsset);
        std::vector<std::string> labels;
        int current = 0;
        for (size_t i = 0; i < kits.size(); ++i)
        {
            const auto definition = LoadBuildingKit(kits[i]);
            labels.push_back(definition && !definition->name.empty() ? definition->name : kits[i]);
            if (kits[i] == kitAsset) current = static_cast<int>(i);
        }
        std::vector<const char*> items;
        for (const auto& label : labels) items.push_back(label.c_str());
        if (ui.Combo("Kit", &current, items.data(), static_cast<int>(items.size())))
        {
            kitAsset = kits[size_t(current)];
            choices.clear();   // option indices belong to the old kit
            changed = true;
        }
        ui.Tooltip(kitAsset.c_str());
    }
    changed |= Component::DrawProperties(ui);
    if (!tiers.empty())
    {
        // An outline building: width and depth are not used.
        std::string text;
        for (size_t i = 0; i < tiers.size(); ++i)
            text += (i ? ", " : "") + std::to_string(tiers[i].outline.size()) + " points from floor " +
                std::to_string(tiers[i].fromFloor) +
                (tiers[i].courts.empty() ? "" : " (" + std::to_string(tiers[i].courts.size()) + " courts)");
        ui.ValueLabel("Outline", text.c_str());
        ui.Tooltip("Tiers of an outline building (faces: tier x 100 + edge). Width and depth are not used.");
        if (ui.Button("Use width and depth"))
        {
            tiers.clear();
            changed = true;
        }
        ui.Tooltip("Drop the outline: the building becomes the rectangle of width and depth.");
    }
    const auto kit = Kit();
    if (!kit)
    {
        ui.ColoredLabel(("Kit: " + (m_error.empty() ? std::string("cannot read ") + kitAsset : m_error)).c_str(),
            Engine::Core::InspectorColor{1.f, .45f, .4f, 1.f});
        if (changed) Rebuild();
        return changed;
    }
    // Ground bays (masonry kits) and extra.
    if (!kit->IsTower())
    {
        std::vector<std::string> roles{""};
        for (const auto& [role, mesh] : kit->modules)
            if (role.rfind("ground.", 0) == 0 && role != "ground.entrance") roles.push_back(role);
        int current = 0;
        std::vector<std::string> labels;
        for (size_t i = 0; i < roles.size(); ++i)
        {
            labels.push_back(roles[i].empty() ? "Kit's (" + kit->groundDefault + ")" : roles[i]);
            if (roles[i] == groundRole) current = static_cast<int>(i);
        }
        std::vector<const char*> items;
        for (const auto& label : labels) items.push_back(label.c_str());
        if (ui.Combo("Ground bays", &current, items.data(), static_cast<int>(items.size())))
        {
            groundRole = roles[size_t(current)];
            changed = true;
        }
        ui.Tooltip("The ground floor's bays beside the entrance.");
    }
    {
        std::vector<std::string> extras{""};
        if (kit->IsTower()) extras.push_back("Antenna");
        else extras.insert(extras.end(), {"Scaffolding", "Wall lamps"});
        int current = 0;
        for (size_t i = 0; i < extras.size(); ++i) if (extras[i] == extra) current = static_cast<int>(i);
        std::vector<const char*> items;
        for (const auto& label : extras) items.push_back(label.empty() ? "None" : label.c_str());
        if (ui.Combo("Extra", &current, items.data(), static_cast<int>(items.size())))
        {
            extra = extras[size_t(current)];
            changed = true;
        }
    }
    // Modular interior: the floor kits (the kit's for its land use, or one chosen).
    if (interior == InteriorModular)
    {
        const auto floorKits = KitPaths("FloorKits", "floorkit.json");
        const auto pick = [&](const char* label, std::string& path, const std::string& kits, const char* tooltip) {
            std::vector<std::string> paths{""};
            const auto own = LoadBuildingFloorKit(kits);
            std::vector<std::string> labels{"Kit's (" + (own ? own->name : kits.empty() ? std::string("none") : kits) + ")"};
            int current = 0;
            for (const auto& candidate : floorKits)
            {
                const auto definition = LoadBuildingFloorKit(candidate);
                paths.push_back(candidate);
                labels.push_back(definition && !definition->name.empty() ? definition->name : candidate);
                if (candidate == path) current = static_cast<int>(paths.size()) - 1;
            }
            if (!path.empty() && current == 0)
            {
                paths.push_back(path);
                labels.push_back(path + " (missing)");
                current = static_cast<int>(paths.size()) - 1;
            }
            std::vector<const char*> items;
            for (const auto& entry : labels) items.push_back(entry.c_str());
            if (ui.Combo(label, &current, items.data(), static_cast<int>(items.size())))
            {
                path = paths[size_t(current)];
                changed = true;
            }
            ui.Tooltip(tooltip);
        };
        pick("Ground floor kit", groundFloorKit, kit->groundFloorKit,
            "What furnishes the ground floor (shop, lobby, apartments...). Kit's: the facade kit's land use.");
        pick("Floor kit", floorKit, kit->upperFloorKit,
            "What furnishes the floors above the ground floor. Kit's: the facade kit's land use.");
    }
    // Options: one combo per role that has them.
    if (!kit->options.empty() && ui.CollapsingHeader("Options", true))
    {
        const auto spec = Spec();
        for (const auto& [role, options] : kit->options)
        {
            ui.PushId(role.c_str());
            std::vector<std::string> labels{"By seed"};
            for (const auto& option : options) labels.push_back(option.name);
            std::vector<const char*> items;
            for (const auto& label : labels) items.push_back(label.c_str());
            const auto found = choices.find(role);
            int current = found == choices.end() || found->second < 0 ? 0 :
                std::min(found->second, static_cast<int>(options.size()) - 1) + 1;
            const auto slot = kit->slotNames.find(role);
            const std::string label = slot == kit->slotNames.end() ? role : slot->second;
            if (ui.Combo(label.c_str(), &current, items.data(), static_cast<int>(items.size())))
            {
                if (current == 0) choices.erase(role);
                else choices[role] = current - 1;
                changed = true;
            }
            if (current == 0)
                if (const int chosen = ChosenBuildingOption(*kit, spec, role); chosen >= 0)
                    ui.ValueLabel("Now", options[size_t(chosen)].name.c_str());
            ui.PopId();
        }
    }
    // Bay overrides: a bay (face, column along it, floor its module starts on) shows its own module.
    if (ui.CollapsingHeader("Bay overrides", false))
    {
        ui.DisabledLabel("Faces: 0 front, 1 right, 2 back, 3 left (a setback tower's: 4-7). Floor 0 is the "
            "ground floor; the crown is on the floor above the top one.");
        int remove = -1;
        for (size_t i = 0; i < overrides.size(); ++i)
        {
            auto& entry = overrides[i];
            ui.PushId(static_cast<const void*>(&entry));
            ui.Separator();
            changed |= ui.SliderInt("Face", &entry.face, 0, kit->IsTower() ? 7 : 3);
            changed |= ui.SliderInt("Column", &entry.column, 0, 64);
            changed |= ui.SliderInt("Floor", &entry.floor, 0, std::max(1, floors));
            // Modules of every role and option, plus "Remove the bay".
            std::vector<std::string> meshes{""};
            std::vector<std::string> labels{"Remove the bay"};
            for (const auto& [role, mesh] : kit->modules)
                for (const auto& option : kit->Choices(role))
                {
                    meshes.push_back(option.asset);
                    labels.push_back(role + (option.name == "Original" ? "" : " - " + option.name));
                }
            int current = 0;
            for (size_t m = 0; m < meshes.size(); ++m) if (meshes[m] == entry.module) current = static_cast<int>(m);
            std::vector<const char*> items;
            for (const auto& label : labels) items.push_back(label.c_str());
            if (ui.Combo("Module", &current, items.data(), static_cast<int>(items.size())))
            {
                entry.module = meshes[size_t(current)];
                changed = true;
            }
            if (ui.Button("Remove override")) remove = static_cast<int>(i);
            ui.PopId();
        }
        if (remove >= 0)
        {
            overrides.erase(overrides.begin() + remove);
            changed = true;
        }
        if (ui.Button("Add bay override"))
        {
            overrides.push_back({FaceFront, 0, 1, kit->Module("floor.window")});
            changed = true;
        }
    }
    if (!bayOverlays.empty() && ui.CollapsingHeader("Bay overlays", false))
    {
        int remove = -1;
        for (size_t i = 0; i < bayOverlays.size(); ++i)
        {
            const auto& entry = bayOverlays[i];
            ui.PushId(static_cast<const void*>(&entry));
            const std::string label = entry.name + ": " + FaceName(entry.face) + " " + std::to_string(entry.column) +
                ", floor " + std::to_string(entry.floor) +
                (kit->overlayChoices.count(entry.name) ? "" : " (not in this kit)");
            ui.Label(label.c_str());
            ui.SameLine();
            if (ui.Button("x")) remove = static_cast<int>(i);
            ui.PopId();
        }
        if (remove >= 0)
        {
            bayOverlays.erase(bayOverlays.begin() + remove);
            changed = true;
        }
        ui.DisabledLabel("Lay overlays on bays with the Scene View building tool (B).");
    }
    char status[160];
    std::snprintf(status, sizeof(status), "%zu modules, %zu draws%s", m_statistics.placements,
        m_statistics.parts, m_statistics.shared ? " (shared)" : "");
    if (m_statistics.colliderTriangles)
        std::snprintf(status + std::strlen(status), sizeof(status) - std::strlen(status), ", %zu collider triangles",
            m_statistics.colliderTriangles);
    ui.ValueLabel("Assembled", status);
    if (interior != InteriorNone && Owner && Owner->GetScene() && Owner->GetScene()->HasStarted())
    {
        ui.ValueLabel("Interior now", !(interiorDistance > 0.f) ? "always built" : m_interiorOpen
            ? (m_collidersOpen ? "built, with colliders" : "built") : "not built (out of view or too far)");
        ui.Tooltip("Running: interiors are built only where the camera could look in (Interior distance).");
    }
    if (HasInteriorEdits())
    {
        char edits[128];
        std::snprintf(edits, sizeof(edits), "%zu room types, %zu pieces changed, %zu props added", roomTypes.size(),
            pieceEdits.size(), addedProps.size());
        ui.ValueLabel("Interior edits", edits);
        if (ui.Button("Clear interior edits"))
        {
            roomTypes.clear();
            pieceEdits.clear();
            addedProps.clear();
            changed = true;
        }
        ui.Tooltip("Back to the floor kits' layout (edit the interior in the Scene View: select the building, I).");
    }
    if (!m_error.empty()) ui.ColoredLabel(m_error.c_str(), Engine::Core::InspectorColor{1.f, .45f, .4f, 1.f});
    if (ui.Button("Reload kit"))
    {
        std::string error;
        if (!LoadBuildingKit(kitAsset, &error, true)) m_error = error;
        else if (interior == InteriorModular)
            for (const auto& path : {groundFloorKit.empty() ? kit->groundFloorKit : groundFloorKit,
                     floorKit.empty() ? kit->upperFloorKit : floorKit})
                if (!path.empty() && !LoadBuildingFloorKit(path, &error, true)) m_error = error;
        changed = true;
    }
    ui.Tooltip("Read the kit file (and its floor kits) again (after building_kit.py wrote them).");
    if (changed) Rebuild();
    return changed;
}
}
