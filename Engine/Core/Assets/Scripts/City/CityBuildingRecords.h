#pragma once
#include "Core/Components/Component.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

// The city's building records (todo.md "City scene", stage 4): one record per
// building, keyed by BIN, read from the records asset tools/build_city_blockout.py
// writes beside the city data (footprint, heights, MapPLUTO lot data, style
// kit, damage state, and what draws it: its boxes in the streamed "Buildings"
// layer or the "Skyline buildings" layer, or its special mesh object). The
// asset is generated data; what the editor changes per building (style kit,
// damage state) is kept here as overrides, saved with the scene, so undo and
// save round-trip it and a rebuild of the asset keeps it (the script carries
// the overrides into the scene it writes).
//
// Editor: selecting a building's box (a layer placement) shows its record in
// the placement's inspector, with the style kit and damage state editable;
// this component's own inspector finds a building by BIN.
class CityBuildingRecords final : public Engine::Core::Component
{
public:
    CityBuildingRecords();
    ~CityBuildingRecords() override;

    // Assets path of the records (binary asset or JSON).
    std::string recordsAsset;
    // Object whose space the records' coordinates are in (the TerrainManager
    // holding the streamed layer); empty or missing: world space.
    std::string terrainObjectName;

    struct Override
    {
        std::string bin, styleKit, damage;   // empty: the record's own
    };
    std::vector<Override> overrides;

    struct Building
    {
        std::string bin, bbl, address, buildingClass, landUse, historicDistrict, landmark;
        std::string styleKit, damage;        // as generated (overrides apply on top)
        std::string layer, object, mesh;     // what draws it
        std::vector<std::vector<glm::vec2>> footprint;
        std::vector<glm::vec2> boxes;        // box centres (x, z)
        float base = 0.f, roof = 0.f, height = 0.f, ground = 0.f, floors = 0.f;
        bool hasGround = false, floorsEstimated = false;
        int year = 0;
    };
    struct Data
    {
        std::vector<Building> buildings;
        std::vector<std::string> styleKits, damageStates;
        std::map<std::string, size_t> byBin;
        // Box centres on a 64 m grid, for FindAt.
        std::map<std::pair<int, int>, std::vector<uint32_t>> grid;
        std::string error;
    };
    // The records (read once per file version, shared; never null).
    std::shared_ptr<const Data> GetData() const;
    const Building* Find(const std::string& bin) const;
    // The building at a point of the records' space (x, z): the one with a
    // box centred within 5 cm of it, else the one whose footprint holds it.
    const Building* FindAt(const glm::vec2& point) const;
    // A world position in the records' space (terrainObjectName).
    glm::vec2 ToRecordSpace(const glm::dvec3& world) const;

    // With the overrides applied.
    std::string StyleKit(const Building& building) const;
    std::string Damage(const Building& building) const;
    // Sets the override (removed when equal to the record's own value).
    // False when nothing changed.
    bool SetStyleKit(const std::string& bin, const std::string& kit);
    bool SetDamage(const std::string& bin, const std::string& state);

    // The record's fields and its editable style kit and damage state.
    bool DrawBuilding(Engine::Core::IInspectorUi& ui, const Building& building);

    JsonValue Serialize() const override;
    void Deserialize(const JsonValue& value) override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;
    bool RequiresUpdate() const override { return false; }

private:
    Override* FindOverride(const std::string& bin);
    const Override* FindOverride(const std::string& bin) const;
    void TrimOverride(const std::string& bin);
    uint64_t m_sectionToken = 0;
    char m_search[64] = {};
};
