#pragma once

#include "Core/Components/Component.h"
#include "Core/Components/Mesh/InstancedPartDraws.h"
#include "Core/Components/Terrain/Roads/TerrainTrails.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <vector>

class IGraphicsProvider;

namespace Engine::Components
{
class TerrainField;
class TerrainManager;
class TerrainTrailSource;

// A road kit (tools/road_kit.py writes Assets/Roads/Kit/road_kit.json): street
// furniture items, where each stands by default, and junction rule sets.
struct RoadKitDefinition
{
    // Where an item stands across the road: on the sidewalk `offset` from the
    // curb's face, or from the sidewalk's outer edge back toward the curb
    // (building); in the middle of the parking lane at the curb (parking:
    // `offset` moves it toward the road's centre; a road without that lane
    // takes the curb lane's place); or `offset` from the road's centre line
    // toward the side (centre: a travel lane, the median).
    enum class Anchor { Curb, Building, Parking, Centre };
    // One draw of an item: a material and the mesh of each detail level
    // (one mesh: every distance).
    struct Part
    {
        std::string material;
        std::vector<std::string> levels;
    };
    struct Item
    {
        // "mesh" (drawn with the kit's material), or "parts" (a prop's or a
        // vehicle's own materials and detail levels, switched at lodDistances).
        std::vector<Part> parts;
        glm::vec2 lodDistances{40.f, 120.f};
        Anchor anchor = Anchor::Curb;
        float offset = .6f;          // metres from the anchor
        float yaw = 0.f;             // degrees about the foot
        float spacing = 30.f;        // a row's default spacing
        float viewDistance = 0.f;    // metres from the camera it is drawn to (0: any)
        // Sun shadows ("shadowDistance", "shadowLod"; the kit's when the item has none):
        // placements cast out to this many metres from the camera (0: any), with this
        // detail level at every distance (-1: the level drawn there).
        float shadowDistance = 0.f;
        int shadowLod = -1;
        // "impostor": {"prefab", "distance"}: past `distance` metres the prefab's baked
        // Impostor (its root's Impostor component, Tools > Bake impostors) is drawn in
        // place of the parts, as their third level (the parts keep LOD 0 and 1). Resolved
        // when the kit loads; empty mesh: none (no prefab, no component, not baked, Show off).
        std::string impostorPrefab, impostorMesh, impostorMaterial;
        float impostorDistance = 0.f;
        // "bounds": {"centre", "size"}: the item's box in its own frame (a vehicle's
        // collider). With a size, a row's or junction fill's placement whose footprint
        // overlaps one already laid out on the road is left out (parked cars, single
        // items, the lane before), and a rolled or pitched placement rests on the box.
        glm::vec3 boundsCentre{0.f}, boundsSize{0.f};
        bool HasBounds() const { return boundsSize.x > 0.f && boundsSize.z > 0.f; }
    };
    // A scene ("scenes": a crash, a rollover, a roadblock): items laid out together
    // about one foot, which stands where an item would (anchor, offset); named anywhere
    // an item is (rows, groups, single items, junction fills). Each member stands at
    // (x along the road, z across toward the road's side) from the foot, turned yaw
    // degrees as an item is, then rolled about its length (+z; 180: on its roof, 90: on
    // its side) and pitched about its width (+x), and rests on its box (lift: metres
    // instead). Members may touch each other; the scene as a whole keeps clear of others.
    struct SceneMember
    {
        std::string item;
        glm::vec2 position{0.f};
        float yaw = 0.f, roll = 0.f, pitch = 0.f;
        float lift = std::numeric_limits<float>::quiet_NaN();   // NaN: rest on its box
    };
    struct Scene
    {
        Anchor anchor = Anchor::Centre;
        float offset = 0.f;
        float spacing = 12.f;          // a row's default spacing
        std::vector<SceneMember> members;
    };
    struct JunctionItem
    {
        std::string item;
        bool corner = false;   // false: on the approach (traffic's right); true: both sides
        float back = 1.f;      // metres back from the junction's crosswalk
    };
    // Items a row draws from by weight, one per slot ("Abandoned cars": taxis,
    // sedans, a burnt shell now and then): a row names an item or a group.
    struct Group
    {
        std::vector<std::pair<std::string, float>> items;
        float spacing = 0.f;         // a row's default spacing (0: the first item's)
    };
    std::string path, name, material;
    // Metres ("mergeCell"): in a running scene the roads' placements of one
    // part are merged into one block per square of this size. Every pass tests
    // each block of each part, so a kit of many parts (vehicles in several
    // paints and detail levels) takes larger squares; placements are still
    // culled one by one on the GPU.
    float mergeCell = 512.f;
    // Metres ("nearCell", "nearMargin"; .md/city_notes.md "Hierarchical far city (C5)"): items
    // with a view distance are merged per square of nearCell instead, by each placement's own
    // position, and only squares within the view distance + nearMargin of the game camera are
    // drawn or tested at all (dropped past view distance + 2 * nearMargin). 0: off (mergeCell).
    float nearCell = 256.f;
    float nearMargin = 32.f;
    // Every item's sun shadow range and level unless it sets its own (Item).
    float shadowDistance = 0.f;
    int shadowLod = -1;
    std::map<std::string, Item> items;
    std::map<std::string, Scene> scenes;
    std::map<std::string, Group> groups;   // members: items or scenes
    std::map<std::string, std::vector<JunctionItem>> junctions;
};
std::shared_ptr<const RoadKitDefinition> LoadRoadKit(const std::string& path, std::string* error = nullptr,
    bool reload = false);

// A road's kit (.md/todo.md "Road system"): on a road's object, beside its
// Road (any TerrainTrailSource), it lays out along the road's path, as
// settings saved with the scene:
//   sections  stretches (metres along the path) where the sidewalk differs on
//             a side: none (a highway's stretch, a park drive), or a width;
//             the road paints them (Road gives them to its trail as
//             TerrainTrail::sidewalkSpans);
//   parking   stretches where the parking lane at a curb (the profile's P
//             lane) is marked into stalls: a line along its traffic edge and a
//             tick every stall length (TerrainRoadSurface::stalls);
//   rows      an item repeated along a stretch (street lights every 30 m),
//             skipping the junctions; or one of the kit's groups, a slot
//             drawing its item by weight, with a chance of standing empty and
//             jitter along, across and in yaw (abandoned traffic), seeded by
//             the road so it lays out the same every time;
//   items     one item at a distance along the path, on a side;
//   junctions a rule set of the kit applied where the road meets a junction
//             (traffic signals on the approaches, name signs at the corners);
//   junction fill  what stands inside the junctions (abandoned city): a share of
//             them hold a lockup (both roads' lanes jammed across each other), a
//             column (one road's lanes running through, one way or the other), a
//             car or two stalled mid-turn, or a scene (a crash); one road of those
//             meeting fills each junction (the lowest trail index there).
// Vehicles with bounds keep clear of each other: a slot whose footprint overlaps
// one laid out before it (items first, then rows in order, then junction fills)
// tries again without its jitter, then stays empty.
// Items stand on the sidewalk by their anchor (the curb or the building
// line), face the road, and are drawn instanced (InstancedPartDraws). The
// Scene View road kit tool drags them and the sections' ends along the path.
class RoadKit final : public Engine::Core::Component
{
public:
    RoadKit();

    struct Section
    {
        float from = 0.f, to = 0.f;
        int side = 0;          // -1 left, 0 both, +1 right (looking along the path)
        float sidewalk = 0.f;  // metres there (0: none)
    };
    struct Parking
    {
        float from = 0.f, to = -1.f;   // to < 0: the road's end
        int side = 0;                  // -1 left, 0 both, +1 right
        float stall = 6.1f;            // stall length, metres (20 ft)
    };
    struct Row
    {
        std::string item;
        float from = 0.f, to = -1.f;   // to < 0: the road's end
        int side = 0;
        float spacing = 0.f;           // 0: the item's
        float offset = -1.f;           // < 0: the item's
        // Scatter: the share of slots filled, and each placed item moved up
        // to +-jitter metres along, +-across metres across and +-yawJitter
        // degrees, by a hash of the road, the row and the slot.
        float chance = 1.f;
        float jitter = 0.f, across = 0.f, yawJitter = 0.f;
        // Degrees about the foot added to every placement of the row: 180 turns a
        // lane's cars to face along the path on the left side (a one-way road).
        float yaw = 0.f;
    };
    struct Item
    {
        std::string item;
        float along = 0.f;
        int side = 1;
        float offset = -1.f;
        float yaw = 0.f;
    };

    std::string kitAsset = "Assets/Roads/Kit/road_kit.json";
    std::vector<Section> sections;
    std::vector<Parking> parking;
    std::vector<Row> rows;
    std::vector<Item> items;
    std::string junctions;   // a rule set of the kit ("": none)
    // What fills the junctions this road owns (see above): vehicles from a group or
    // item, scenes from a group of scenes or a scene; chance: the share of junctions
    // with anything; the weights of each kind of fill; density: the share of lane slots
    // filled in a lockup or column.
    struct JunctionFill
    {
        std::string vehicles, scenes;
        float chance = 0.f;
        float lockup = 1.f, column = 1.f, stalled = 1.f, scene = 1.f;
        float density = .7f;
    };
    JunctionFill junctionFill;

    std::shared_ptr<const RoadKitDefinition> Kit() const;
    // The sections as the trail's sidewalk spans (Road::CustomizeTrail).
    std::vector<TerrainTrail::SidewalkSpan> SidewalkSpans() const;
    // The parking stretches as the road's stalls (Road::CustomizeTrail).
    std::vector<TerrainRoadSurface::Stalls> ParkingStalls() const;
    // Sections and parking: what the road's trail takes from the kit.
    void MixSections(uint64_t& hash) const;

    // A placed item: where the layout put it (the manager's space and the
    // object's), and what placed it (kind: 0 item, 1 row, 2 junction rule,
    // 3 junction fill; index into items or rows; a scene's members share it).
    struct Placement
    {
        std::string item;
        float along = 0.f;
        int side = 1;
        glm::mat4 local{1.f};       // the object's frame
        glm::vec3 manager{0.f};     // its foot in the manager's space
        int kind = 0, index = -1;
    };
    std::vector<Placement> Layout() const;
    // The road's centre line and length (manager space), the frame from it
    // to this object's, and the road's half-width and sidewalks at a
    // distance; false without a published road.
    struct Frame
    {
        std::vector<glm::vec2> polyline;
        std::vector<float> distances;   // along the polyline at each point
        float length = 0.f;
        glm::mat4 managerToLocal{1.f};
        glm::mat4 managerToWorld{1.f};
        const TerrainTrail* trail = nullptr;
        std::shared_ptr<const TerrainTrailNetwork> network;
        int trailIndex = -1;
        TerrainManager* manager = nullptr;
        std::shared_ptr<const TerrainField> field;
    };
    bool GetFrame(Frame& frame) const;
    // The layout from a frame got on the scene thread: safe on any thread.
    std::vector<Placement> Layout(const Frame& frame) const;
    // A build in three steps, so many kits lay out in parallel (SceneFramePreparation):
    // BeginBuild on the scene thread (the frame, and whether the draws are out of date),
    // LayOut on any thread, FinishBuild on the scene thread (the draws). PrepareGeometry
    // runs all three.
    struct Build
    {
        Frame frame;
        uint64_t signature = 0;
        bool clear = false;     // no road or disabled: drop the draws
        bool needed = false;    // the draws are out of date
        std::vector<Placement> placements;
        std::string error;
    };
    Build BeginBuild(IGraphicsProvider* provider);
    void LayOut(Build& build) const;
    void FinishBuild(IGraphicsProvider* provider, Build& build);
    // Roughly where the road is (world), to build the nearest kits first; false without a road.
    bool Anchor(glm::vec3& world) const;
    // Point and direction at a distance along a polyline.
    static void PointAt(const Frame& frame, float along, glm::vec2& point, glm::vec2& direction);
    // The distance along the road of the point nearest a manager-space position.
    static float NearestAlong(const Frame& frame, glm::vec2 position);

    // Editing (one undo step each in the tool): the road and draws follow.
    void Changed();

    const std::string& GetError() const { return m_error; }
    size_t GetPlacementCount() const { return m_placementCount; }

    // Each frame before drawing (SceneFramePreparation), cheaply: whether the
    // draws may need building again (the kit, the network, the ground or a
    // transform changed). A network change waits until no trail has changed
    // for SettleSeconds (roads publish one by one while a scene loads or a
    // point is dragged), so thousands of kits do not lay out on every publish.
    // waiting: set when the draws are out of date but the network has not
    // settled yet (false is returned: try again on a later frame).
    bool Pending(IGraphicsProvider* provider, bool* waiting = nullptr);
    // Counts every change to any kit (created, loaded, edited, enabled,
    // disabled, destroyed): with the scene's own inputs it tells the frame
    // whether any kit's quick check could have changed (PrepareRenderFrame).
    static uint64_t ChangeSerial();
    void Enabled() override;
    // Rebuilds when its own road, junctions or settings changed (a content
    // signature: other roads' changes leave it alone). The caller spreads
    // these over frames (a time budget).
    void PrepareGeometry(IGraphicsProvider* provider);
    static constexpr double SettleSeconds = .4;
    void OnDestroy() override;
    void Disabled() override;
    JsonValue Serialize() const override;
    void Deserialize(const JsonValue& value) override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;
    bool RequiresUpdate() const override { return false; }

private:
    TerrainTrailSource* Source() const;
    // The junction fill (Layout's last step before the junction rules): stand(name, foot,
    // heading, along, station) places an item or scene unless it overlaps.
    void LayOutJunctionFill(const Frame& frame, const RoadKitDefinition& kit,
        const std::function<bool(const std::string&, glm::vec2, glm::vec2, float, int)>& stand) const;

    uint64_t QuickSignature(IGraphicsProvider* provider) const;
    bool SharedParts() const;   // its draws are shared prefab parts (playing, or editorSharedRoadKits)
    uint64_t ContentSignature(const Frame& frame) const;

    InstancedPartDraws m_draws;
    uint64_t m_built = 0;          // content signature of the draws
    uint64_t m_checked = 0;        // quick signature last prepared at
    uint64_t m_seenNetwork = 0;    // network signature last seen, and when it changed
    double m_networkChangedAt = 0.0;
    uint64_t m_revision = 1;
    size_t m_placementCount = 0;
    std::string m_error;
};
}
