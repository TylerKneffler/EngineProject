#pragma once

#include "Core/Components/Buildings/BuildingAssembler.h"
#include "Core/Components/Component.h"
#include "Core/Components/Mesh/InstancedPartDraws.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace Engine::Scene { class Scene; }

namespace Engine::Components
{
// A building assembled from a facade kit (.md/buildings_notes.md "Putting a
// building together" 4): kit, rectangle, floors, seed, the option per role and
// per-bay overrides are its settings, saved with the scene; the modules are
// laid out live (AssembleBuilding) and drawn instanced, not an object per
// module. The building's frame is its object's: x along the front from its
// left end, y up, +z out of the front, the building back to z = -depth.
//
// Drawing: each distinct module mesh (per distance level, and its glass part)
// is one instanced draw of every placement of it in this building. In a
// running scene the draws are shared prefab parts (SharedPrefabParts), so all
// assembled buildings using a module draw it together; in the editor each
// building keeps its own runtime objects under it (picking, live edits).
class BuildingAssembly final : public Engine::Core::Component
{
public:
    BuildingAssembly();

    std::string kitAsset = "Assets/Buildings/Kits/BrickTenement/kit.json";
    float width = 7.6f;
    float depth = 22.f;
    int floors = 5;
    uint32_t seed = 0;
    std::string groundRole;
    int podiumFloors = 0;
    float setback = 0.f;
    std::string extra;
    int entranceColumn = -1;   // -1: the kit's rule
    int sideWindows = 0;       // windowed sides: 1 left, 2 right (a corner lot)
    // Option per role (-1 or missing: by seed).
    std::map<std::string, int> choices;
    std::vector<BuildingAssemblySpec::BayOverride> overrides;
    std::vector<BuildingAssemblySpec::BayOverlay> bayOverlays;
    // An outline building's tiers (BuildingTier; building frame). Empty: the
    // rectangle (width, depth).
    std::vector<BuildingTier> tiers;
    // A rectangle building as its outline from now on (the building tool's outline mode):
    // tiers from the rectangle (BuildingRectangleTiers: the podium's set-back block a second
    // tier, its bays' overrides and overlays moved with it), podium, setback and side windows
    // cleared (the tiers and edge kinds hold them). False when it already has tiers.
    bool MakeOutline();
    // Rebuilds after the tiers (or floors) changed in place.
    void OutlineChanged() { Rebuild(); }
    // What is built inside (BuildingInterior: 0 the shell, 1 floors,
    // 2 floors and a stair core, 3 those furnished from floor kits). With an interior the
    // glass is clear and, in a running scene, the building gets colliders (shell, floors,
    // stairs, partitions, furniture) when `colliders` is on.
    int interior = InteriorNone;
    // Modular: the floor kits of the ground floor and of the floors above (floorkit.json
    // paths; "": the facade kit's for its land use).
    std::string groundFloorKit, floorKit;
    // The Modular interior edited by hand (the building tool's interior mode, I): rooms' types,
    // laid pieces removed, replaced, moved or turned, and props added (BuildingAssemblySpec).
    std::vector<BuildingAssemblySpec::RoomType> roomTypes;
    std::vector<BuildingAssemblySpec::PieceEdit> pieceEdits;
    std::vector<BuildingAssemblySpec::AddedProp> addedProps;
    bool HasInteriorEdits() const { return !roomTypes.empty() || !pieceEdits.empty() || !addedProps.empty(); }
    // A room's type by hand ("": the kit's draw again; "-": empty). Its pieces' edits go: the
    // room is laid anew.
    void SetRoomType(int floor, int room, const std::string& type);
    // The edit of a laid piece (made when missing), and dropping it.
    BuildingAssemblySpec::PieceEdit& EditPiece(int floor, int room, int piece);
    bool ClearPieceEdit(int floor, int room, int piece);
    // Rebuilds after the interior lists changed in place.
    void InteriorChanged() { Rebuild(); }
    // In a running scene the interior is built only while someone could look in: within
    // `interiorDistance` (m) of the camera and in its view (or within InteriorNearDistance, so
    // turning round finds it there). Zoom never moves that distance (fair visibility: what
    // hides a player inside is the same zoomed in or not); past it, or out of view, the
    // building is its shell behind the fake-interior glass. 0: always built.
    float interiorDistance = 400.f;
    // Its colliders only within this distance of the camera (m; 0: always with the interior).
    float colliderDistance = 60.f;
    bool colliders = true;
    // A solid inside the shell drawn into the shadow maps only
    // (BuildingShadowProxyTriangles), so sun does not cross the hollow building.
    bool shadowProxy = true;

    BuildingAssemblySpec Spec() const;
    // The interior as built now: `interior` in the editor, and in a running scene while open.
    int BuiltInterior() const;
    bool InteriorOpen() const { return m_interiorOpen; }
    bool CollidersOpen() const { return m_collidersOpen; }

    // Each frame before drawing (SceneFramePreparation): opens the interiors the game camera
    // could look into and closes the rest (built and dropped within a few per frame, the
    // nearest first). Editor scenes keep every interior.
    static void UpdateInteriors(Engine::Scene::Scene& scene);
    static constexpr float InteriorNearDistance = 40.f;   // m: open whatever the view
    static constexpr double InteriorCloseDelay = 3.0;     // s out of view before closing
    static constexpr int InteriorChangesPerFrame = 3;
    std::shared_ptr<const BuildingKitDefinition> Kit() const;
    // The module placements (building frame), empty when the kit cannot be read.
    std::vector<BuildingModulePlacement> Assemble() const;
    // A bay's override (adds or replaces it); an empty module removes the bay.
    void SetBayOverride(int face, int column, int floor, const std::string& module);
    bool ClearBayOverride(int face, int column, int floor);
    // Lays an overlay choice of the kit over a bay, or takes it off.
    bool SetBayOverlay(int face, int column, int floor, const std::string& name, bool on);
    bool HasBayOverlay(int face, int column, int floor, const std::string& name) const;
    // The front's entrance bay (-1: the kit's rule).
    void SetEntranceColumn(int column);

    struct Statistics { size_t placements = 0, parts = 0, objects = 0, colliderTriangles = 0; bool shared = false; };
    const Statistics& GetStatistics() const { return m_statistics; }
    const std::string& GetError() const { return m_error; }

    void OnAfterDeserialize(IGraphicsProvider* provider) override;
    void PrepareGraphicsResources(IGraphicsProvider* provider) override;
    void Enabled() override;
    void Disabled() override;
    void OnDestroy() override;
    JsonValue Serialize() const override;
    void Deserialize(const JsonValue& value) override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;
    bool RequiresUpdate() const override { return false; }

private:
    uint64_t Signature(IGraphicsProvider* provider, bool shared) const;
    void Rebuild();
    bool UpdateBounds();
    void Clear();
    void Build(IGraphicsProvider* provider, bool shared);

    void BuildShadowProxy(IGraphicsProvider* provider, const BuildingKitDefinition& kit);
    void BuildColliders(const BuildingKitDefinition& kit, const std::vector<BuildingModulePlacement>& placements);

    InstancedPartDraws m_draws;
    uint64_t m_collision = 0;   // the runtime collision object (0: none)
    uint64_t m_shadowProxy = 0; // the runtime shadow proxy object (0: none)
    uint64_t m_built = 0;
    bool m_interiorOpen = false, m_collidersOpen = false;
    double m_lastWanted = -1.0;                 // when it last wanted its interior (s)
    glm::vec3 m_boundsCentre{0.f};              // the building's bounding sphere (its frame)
    float m_boundsRadius = -1.f;
    Statistics m_statistics;
    std::string m_error;
    std::string m_selectedRole;   // inspector: the role whose module a new bay override uses
};
}
