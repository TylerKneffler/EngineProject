#include "Scripts/City/CityBuildingRecords.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Terrain/Objects/TerrainObjectLayer.h"
#include "Core/Components/Terrain/Editing/TerrainPlacementHandle.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/Json.h"
#include "Core/Serialization/SceneSerializer.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>

using Engine::Serialization::JsonValue;

namespace
{
struct CityBuildingRecordsRegistration
{
    CityBuildingRecordsRegistration()
    {
        Engine::Serialization::RegisterComponentType<CityBuildingRecords>("CityBuildingRecords");
    }
} registration;

constexpr float GridSize = 64.f;      // m, FindAt's lookup grid
constexpr float BoxMatch = .05f;      // m, a box centre this close is the building's

std::pair<int, int> GridCell(const glm::vec2& point)
{
    return {int(std::floor(point.x / GridSize)), int(std::floor(point.y / GridSize))};
}

std::string Text(const JsonValue& record, const char* key)
{
    const auto& value = record[key];
    if (value.IsString()) return value.AsString();
    if (value.IsNumber())
    {
        // Scene XML turns digit-only attributes (a BIN) into numbers.
        char buffer[40];
        const double number = value.AsDouble();
        if (std::trunc(number) == number && std::abs(number) < 1e15)
            std::snprintf(buffer, sizeof(buffer), "%lld", static_cast<long long>(number));
        else
            std::snprintf(buffer, sizeof(buffer), "%.17g", number);
        return buffer;
    }
    return {};
}

float Number(const JsonValue& record, const char* key, float fallback = 0.f)
{
    const auto& value = record[key];
    return value.IsNumber() ? value.AsFloat() : fallback;
}

// Flat x, z lists of whole centimetres (build_city_blockout.py centimetres()).
std::vector<glm::vec2> Points(const JsonValue& list)
{
    std::vector<glm::vec2> points;
    if (!list.IsArray()) return points;
    for (size_t i = 0; i + 1 < list.ArraySize(); i += 2)
        points.emplace_back(list.ArrayAt(i).AsFloat() * .01f, list.ArrayAt(i + 1).AsFloat() * .01f);
    return points;
}

bool Inside(const std::vector<glm::vec2>& ring, const glm::vec2& p)
{
    bool inside = false;
    for (size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++)
        if ((ring[i].y > p.y) != (ring[j].y > p.y) &&
            p.x < (ring[j].x - ring[i].x) * (p.y - ring[i].y) / (ring[j].y - ring[i].y) + ring[i].x)
            inside = !inside;
    return inside;
}

struct Loaded
{
    uint64_t signature = 0;
    std::shared_ptr<const CityBuildingRecords::Data> data;
};
std::mutex g_cacheMutex;
std::map<std::string, Loaded> g_cache;

std::shared_ptr<const CityBuildingRecords::Data> Load(const std::string& path)
{
    auto data = std::make_shared<CityBuildingRecords::Data>();
    JsonValue file;
    try { file = Engine::Serialization::AssetParseFile(path); }
    catch (const std::exception& error) { data->error = error.what(); return data; }
    if (!file["buildings"].IsArray()) { data->error = "no buildings in " + path; return data; }
    for (const char* key : {"styleKits", "damageStates"})
    {
        const auto& names = file[key];
        auto& target = std::strcmp(key, "styleKits") == 0 ? data->styleKits : data->damageStates;
        for (size_t i = 0; i < names.ArraySize(); ++i)
            if (names.ArrayAt(i).IsString()) target.push_back(names.ArrayAt(i).AsString());
    }
    const auto& records = file["buildings"];
    data->buildings.reserve(records.ArraySize());
    for (size_t i = 0; i < records.ArraySize(); ++i)
    {
        const auto& record = records.ArrayAt(i);
        CityBuildingRecords::Building b;
        b.bin = Text(record, "bin");
        if (b.bin.empty() || data->byBin.count(b.bin)) continue;
        b.bbl = Text(record, "bbl");
        b.address = Text(record, "address");
        b.buildingClass = Text(record, "buildingClass");
        b.landUse = Text(record, "landUse");
        b.historicDistrict = Text(record, "historicDistrict");
        b.landmark = Text(record, "landmark");
        b.styleKit = Text(record, "styleKit");
        b.damage = Text(record, "damage");
        b.layer = Text(record, "layer");
        b.object = Text(record, "object");
        b.mesh = Text(record, "mesh");
        const auto& outlines = record["footprint"];
        for (size_t j = 0; j < outlines.ArraySize(); ++j)
            if (auto ring = Points(outlines.ArrayAt(j)); ring.size() >= 3) b.footprint.push_back(std::move(ring));
        b.boxes = Points(record["boxes"]);
        b.base = Number(record, "base");
        b.roof = Number(record, "roof");
        b.height = Number(record, "height");
        b.hasGround = record["ground"].IsNumber();
        b.ground = Number(record, "ground");
        b.floors = Number(record, "floors");
        b.floorsEstimated = record["floorsEstimated"].IsBool() && record["floorsEstimated"].AsBool();
        b.year = int(Number(record, "year"));
        const auto index = uint32_t(data->buildings.size());
        data->byBin[b.bin] = index;
        // Indexed by every grid square its footprint's bounds touch (box
        // centres lie inside them, near enough).
        glm::vec2 low(1e30f), high(-1e30f);
        for (const auto& ring : b.footprint)
            for (const auto& p : ring) { low = glm::min(low, p); high = glm::max(high, p); }
        for (const auto& p : b.boxes) { low = glm::min(low, p); high = glm::max(high, p); }
        if (low.x <= high.x)
        {
            const auto a = GridCell(low), c = GridCell(high);
            for (int z = a.second; z <= c.second; ++z)
                for (int x = a.first; x <= c.first; ++x) data->grid[{x, z}].push_back(index);
        }
        data->buildings.push_back(std::move(b));
    }
    return data;
}
}

CityBuildingRecords::CityBuildingRecords()
{
    SetTypeName(COMPONENT_TYPE_NAME(CityBuildingRecords));
    singlecomponent = true;
    RegisterField("recordsAsset", recordsAsset, "Records");
    RegisterField("terrainObjectName", terrainObjectName, "Records");
    RegisterFieldTooltip("recordsAsset", "Building records written by tools/build_city_blockout.py (one per building, keyed by BIN).");
    RegisterFieldTooltip("terrainObjectName", "Object whose space the records' coordinates are in (the city's TerrainManager). Empty: world space.");
    // Selected building boxes show their record (the editor's placement inspector).
    m_sectionToken = Engine::Components::TerrainPlacementHandle::AddInspectorSection(
        [this](Engine::Core::IInspectorUi& ui, Engine::Components::TerrainPlacementHandle& handle) {
            if (!Owner || !handle.Owner || Owner->GetScene() != handle.Owner->GetScene()) return false;
            const auto* layer = handle.GetLayer();
            const auto* placement = handle.GetPlacement();
            if (!layer || !layer->Owner || !placement) return false;
            const glm::vec4 world = layer->Owner->transform.GetWorldMatrix() * glm::vec4(placement->position, 1.f);
            const auto* building = FindAt(ToRecordSpace(glm::dvec3(world)));
            if (!building || building->layer != layer->layerName) return false;
            ui.Separator();
            return DrawBuilding(ui, *building);
        });
}

CityBuildingRecords::~CityBuildingRecords()
{
    Engine::Components::TerrainPlacementHandle::RemoveInspectorSection(m_sectionToken);
}

std::shared_ptr<const CityBuildingRecords::Data> CityBuildingRecords::GetData() const
{
    static const auto empty = std::make_shared<const Data>();
    if (recordsAsset.empty()) return empty;
    const std::string path = Engine::Components::Mesh::ResolveFilePath(recordsAsset);
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error) return empty;
    const auto time = std::filesystem::last_write_time(path, error);
    const uint64_t signature = (uint64_t(size) * 0x9e3779b97f4a7c15ull) ^ uint64_t(time.time_since_epoch().count());
    std::lock_guard lock(g_cacheMutex);
    auto& loaded = g_cache[path];
    if (!loaded.data || loaded.signature != signature)
    {
        loaded.data = Load(path);
        loaded.signature = signature;
    }
    return loaded.data;
}

const CityBuildingRecords::Building* CityBuildingRecords::Find(const std::string& bin) const
{
    const auto data = GetData();
    const auto found = data->byBin.find(bin);
    // The cache keeps the data alive while its file is unchanged.
    return found == data->byBin.end() ? nullptr : &data->buildings[found->second];
}

const CityBuildingRecords::Building* CityBuildingRecords::FindAt(const glm::vec2& point) const
{
    const auto data = GetData();
    const auto found = data->grid.find(GridCell(point));
    if (found == data->grid.end()) return nullptr;
    for (const uint32_t index : found->second)
        for (const auto& box : data->buildings[index].boxes)
            if (glm::length(box - point) <= BoxMatch) return &data->buildings[index];
    for (const uint32_t index : found->second)
        for (const auto& ring : data->buildings[index].footprint)
            if (Inside(ring, point)) return &data->buildings[index];
    return nullptr;
}

glm::vec2 CityBuildingRecords::ToRecordSpace(const glm::dvec3& world) const
{
    glm::dvec3 local = world;
    if (const auto* scene = Owner ? Owner->GetScene() : nullptr; scene && !terrainObjectName.empty())
        if (const auto* frame = scene->FindObjectByName(terrainObjectName))
            local = glm::dvec3(glm::inverse(frame->transform.GetWorldMatrix()) * glm::vec4(glm::vec3(world), 1.f));
    return {float(local.x), float(local.z)};
}

CityBuildingRecords::Override* CityBuildingRecords::FindOverride(const std::string& bin)
{
    for (auto& entry : overrides)
        if (entry.bin == bin) return &entry;
    return nullptr;
}

const CityBuildingRecords::Override* CityBuildingRecords::FindOverride(const std::string& bin) const
{
    return const_cast<CityBuildingRecords*>(this)->FindOverride(bin);
}

std::string CityBuildingRecords::StyleKit(const Building& building) const
{
    const auto* entry = FindOverride(building.bin);
    return entry && !entry->styleKit.empty() ? entry->styleKit : building.styleKit;
}

std::string CityBuildingRecords::Damage(const Building& building) const
{
    const auto* entry = FindOverride(building.bin);
    return entry && !entry->damage.empty() ? entry->damage : building.damage;
}

void CityBuildingRecords::TrimOverride(const std::string& bin)
{
    const auto* building = Find(bin);
    for (auto it = overrides.begin(); it != overrides.end(); ++it)
        if (it->bin == bin)
        {
            if (building && it->styleKit == building->styleKit) it->styleKit.clear();
            if (building && it->damage == building->damage) it->damage.clear();
            if (it->styleKit.empty() && it->damage.empty()) overrides.erase(it);
            return;
        }
}

bool CityBuildingRecords::SetStyleKit(const std::string& bin, const std::string& kit)
{
    const auto* building = Find(bin);
    if (!building || StyleKit(*building) == kit) return false;
    auto* entry = FindOverride(bin);
    if (!entry) entry = &overrides.emplace_back(Override{bin, {}, {}});
    entry->styleKit = kit;
    TrimOverride(bin);
    MarkConfigurationDirty();
    return true;
}

bool CityBuildingRecords::SetDamage(const std::string& bin, const std::string& state)
{
    const auto* building = Find(bin);
    if (!building || Damage(*building) == state) return false;
    auto* entry = FindOverride(bin);
    if (!entry) entry = &overrides.emplace_back(Override{bin, {}, {}});
    entry->damage = state;
    TrimOverride(bin);
    MarkConfigurationDirty();
    return true;
}

JsonValue CityBuildingRecords::Serialize() const
{
    JsonValue out = Component::Serialize();
    JsonValue list = JsonValue::MakeArray(overrides.size());
    for (const auto& entry : overrides)
    {
        JsonValue item = JsonValue::MakeObject().Set("bin", JsonValue(entry.bin));
        if (!entry.styleKit.empty()) item.Set("styleKit", JsonValue(entry.styleKit));
        if (!entry.damage.empty()) item.Set("damage", JsonValue(entry.damage));
        list.Push(std::move(item));
    }
    out.Set("overrides", std::move(list));
    return out;
}

void CityBuildingRecords::Deserialize(const JsonValue& value)
{
    Component::Deserialize(value);
    overrides.clear();
    const auto& list = value["overrides"];
    for (size_t i = 0; i < list.ArraySize(); ++i)
    {
        const auto& item = list.ArrayAt(i);
        Override entry{Text(item, "bin"), Text(item, "styleKit"), Text(item, "damage")};
        if (!entry.bin.empty() && (!entry.styleKit.empty() || !entry.damage.empty()) && !FindOverride(entry.bin))
            overrides.push_back(std::move(entry));
    }
}

bool CityBuildingRecords::DrawBuilding(Engine::Core::IInspectorUi& ui, const Building& building)
{
    bool changed = false;
    ui.PushId(building.bin.c_str());
    ui.Label("Building record");
    char text[256];
    const auto value = [&](const char* label, const std::string& content) {
        if (!content.empty()) ui.ValueLabel(label, content.c_str());
    };
    value("BIN", building.bin);
    value("BBL (tax lot)", building.bbl);
    value("Address", building.address);
    value("Building class", building.buildingClass);
    value("Land use", building.landUse);
    if (building.year) value("Year built", std::to_string(building.year));
    std::snprintf(text, sizeof(text), "%g%s", building.floors, building.floorsEstimated ? " (estimated from height)" : "");
    value("Floors", text);
    std::snprintf(text, sizeof(text), "%.1f m (roof at %.1f m, base at %.1f m)", building.height, building.roof, building.base);
    value("Height", text);
    if (building.hasGround)
    {
        std::snprintf(text, sizeof(text), "%.1f m", building.ground);
        value("Surveyed ground", text);
    }
    value("Historic district", building.historicDistrict);
    value("Landmark", building.landmark);
    if (!building.object.empty()) value("Special object", building.object);
    else
    {
        std::snprintf(text, sizeof(text), "%zu in \"%s\"", building.boxes.size(), building.layer.c_str());
        value("Boxes", text);
    }
    const auto data = GetData();
    const auto combo = [&](const char* label, const std::vector<std::string>& names, const std::string& current,
                           const char* tooltip, bool kit) {
        std::vector<const char*> items;
        int selected = -1;
        for (size_t i = 0; i < names.size(); ++i)
        {
            items.push_back(names[i].c_str());
            if (names[i] == current) selected = int(i);
        }
        if (items.empty()) { value(label, current); return; }
        if (ui.Combo(label, &selected, items.data(), int(items.size())) && selected >= 0)
            changed |= kit ? SetStyleKit(building.bin, names[size_t(selected)])
                           : SetDamage(building.bin, names[size_t(selected)]);
        ui.Tooltip(tooltip);
    };
    combo("Style kit", data->styleKits, StyleKit(building),
        "Facade kit the near rings build this building from (stage 6). Generated from its MapPLUTO class, year and floors; a change is saved with the scene.", true);
    combo("Damage state", data->damageStates, Damage(building),
        "Ruin state (stage 10). Saved with the scene.", false);
    if (FindOverride(building.bin) && ui.Button("Back to the generated values"))
    {
        overrides.erase(std::remove_if(overrides.begin(), overrides.end(),
            [&](const Override& entry) { return entry.bin == building.bin; }), overrides.end());
        MarkConfigurationDirty();
        changed = true;
    }
    ui.PopId();
    return changed;
}

bool CityBuildingRecords::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed = Component::DrawProperties(ui);
    const auto data = GetData();
    char text[256];
    if (!data->error.empty()) ui.ColoredLabel(data->error.c_str(), Engine::Core::InspectorColor{1.f, .45f, .4f, 1.f});
    std::snprintf(text, sizeof(text), "%zu buildings, %zu edited", data->buildings.size(), overrides.size());
    ui.Label(text);
    ui.Tooltip("Select a building's box in the Scene view to see its record, or find one by BIN.");
    ui.InputText("Find BIN", m_search, sizeof(m_search));
    if (m_search[0])
    {
        if (const auto* building = Find(m_search)) changed |= DrawBuilding(ui, *building);
        else ui.DisabledLabel("No building with that BIN.");
    }
    return changed;
}
