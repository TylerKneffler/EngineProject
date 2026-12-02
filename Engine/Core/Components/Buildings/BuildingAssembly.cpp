#include "Core/Components/Buildings/BuildingAssembly.h"

#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Mesh/MeshInstanceLayerData.h"
#include "Core/Components/Terrain/SharedPrefabParts.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/Json.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <map>
#include <mutex>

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

// Module meshes shared by every building (and by a building's distance
// levels): loaded once per graphics provider, kept while anything draws them.
std::shared_ptr<Mesh> LoadModuleMesh(Engine::Graphics::IGraphicsProvider* provider, const std::string& path)
{
    static std::mutex mutex;
    static std::map<std::pair<Engine::Graphics::IGraphicsProvider*, std::string>, std::weak_ptr<Mesh>> cache;
    std::lock_guard lock(mutex);
    auto& slot = cache[{provider, path}];
    if (auto mesh = slot.lock()) return mesh;
    auto mesh = std::make_shared<Mesh>();
    mesh->LoadFromFile(path);
    mesh->PrepareGraphicsResources(provider);
    if (!mesh->IsReady()) throw std::runtime_error("module mesh is not graphics-ready: " + path);
    slot = mesh;
    return mesh;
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

std::vector<std::string> KitPaths()
{
    std::vector<std::string> kits;
    std::error_code error;
    const std::string root = Mesh::ResolveFilePath("Assets/Buildings/Kits");
    if (root.empty()) return kits;
    for (const auto& entry : std::filesystem::directory_iterator(root, error))
        if (entry.is_directory() && std::filesystem::exists(entry.path() / "kit.json"))
            kits.push_back("Assets/Buildings/Kits/" + entry.path().filename().string() + "/kit.json");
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
    RegisterField("podiumFloors", podiumFloors, "Tower");
    RegisterFieldTooltip("podiumFloors", "Towers: floors of a podium on the whole lot (0: none).");
    RegisterField("setback", setback, "Tower");
    RegisterFieldTooltip("setback", "Towers: how far the tower above the podium stands back on every side (m).");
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
    spec.choices = choices;
    spec.overrides = overrides;
    spec.bayOverlays = bayOverlays;
    return spec;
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
    MarkConfigurationDirty();
    if (Owner && Owner->GetScene()) DeferGraphicsPreparation(Owner->GetScene()->GetGraphicsProvider());
}

void BuildingAssembly::Clear()
{
    if (Owner && Owner->GetScene())
        for (const uint64_t id : m_objects)
            if (auto* object = Owner->GetScene()->FindObjectById(id)) Owner->GetScene()->RemoveObject(object);
    m_objects.clear();
    m_sharedBlocks.clear();   // detached on the next flush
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
    const bool missing = std::any_of(m_objects.begin(), m_objects.end(),
        [&](uint64_t id) { return scene->FindObjectById(id) == nullptr; });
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
    auto* scene = Owner->GetScene();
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
        if (const auto glass = kit->glassParts.find(mesh); glass != kit->glassParts.end())
            parts.push_back({glass->second, kit->glassMaterial.empty() ? kit->material : kit->glassMaterial, -1, 1,
                distances, &transforms});
    }
    m_statistics.parts = parts.size();

    const glm::mat4 world = Owner->transform.GetWorldMatrix();
    // Placement records are shared by a mesh's levels (the GPU picks one per placement).
    std::map<std::pair<const std::vector<glm::mat4>*, int>, std::shared_ptr<MeshInstanceLayerData>> records;
    for (const auto& part : parts)
    {
        auto source = LoadModuleMesh(provider, part.mesh);
        auto& data = records[{part.transforms, part.bands}];
        if (!data)
        {
            data = std::make_shared<MeshInstanceLayerData>();
            std::vector<glm::mat4> transforms = *part.transforms;
            if (shared)
                for (auto& transform : transforms) transform = world * transform;
            std::vector<uint64_t> ids(transforms.size());
            for (size_t i = 0; i < ids.size(); ++i) ids[i] = i + 1;
            data->SetPlacements(std::move(transforms), std::move(ids));
        }
        const auto batch = data->BuildBatch(*source);
        const auto& instances = data->GetInstanceData();
        instances->maximumLod = std::max(instances->maximumLod, part.bands - 1);
        const uint32_t elements = source->GetIndexCount() ? source->GetIndexCount() : source->GetVertexCount();
        const auto configure = [&, part](Engine::Core::Object& object, Mesh& mesh) {
            mesh.useBoundsForShadowCulling = true;
            if (part.band >= 0)
            {
                mesh.instanceLodBand = part.band;
                mesh.instanceLodDistances = part.distances;
            }
            if (!part.material.empty())
            {
                auto* material = object.AddComponent<Material>();
                if (!material->LoadFromFile(part.material))
                    throw std::runtime_error("material not found: " + part.material);
                material->OnAfterDeserialize(provider);
            }
        };
        if (shared)
        {
            char key[96];
            std::snprintf(key, sizeof(key), "|band %d/%d|%g|%g|layer %d", part.band, part.bands,
                part.distances.x, part.distances.y, Owner->layer);
            SharedPrefabParts::Part sharedPart;
            sharedPart.key = "BuildingAssembly|" + part.mesh + "|" + part.material + key;
            sharedPart.name = Stem(part.mesh) + (part.band >= 0 ? " (lod " + std::to_string(part.band) + ")" : "");
            sharedPart.projectLayer = Owner->layer;
            sharedPart.source = source;
            sharedPart.ranges = {{0, elements, 0, 0}};
            sharedPart.maximumLod = part.bands - 1;
            sharedPart.configure = configure;
            Mesh::InstanceBlock block{instances, batch.minimum, batch.maximum};
            auto handle = SharedPrefabParts::For(*scene)->Attach(*scene, sharedPart, std::move(block));
            SharedPrefabParts::Activate(handle);
            m_sharedBlocks.push_back(std::move(handle));
            continue;
        }
        auto* object = scene->AddObject("Assembled " + Stem(part.mesh) +
            (part.band >= 0 ? " (lod " + std::to_string(part.band) + ")" : ""));
        if (!object) throw std::runtime_error("could not create a module object");
        object->runtimeOnly = true;
        object->layer = Owner->layer;
        m_objects.push_back(scene->GetObjectId(object));
        if (!scene->SetParentLocal(object, Owner)) throw std::runtime_error("could not parent a module object");
        auto* mesh = object->AddComponent<Mesh>();
        mesh->SetInstancedGeometry(source, instances,
            {{0, elements, 0, static_cast<uint32_t>(instances->transforms.size())}}, batch.minimum, batch.maximum);
        configure(*object, *mesh);
    }
    m_statistics.objects = shared ? m_sharedBlocks.size() : m_objects.size();
}

JsonValue BuildingAssembly::Serialize() const
{
    JsonValue out = Component::Serialize();
    out.Set("kit", JsonValue(kitAsset));
    if (!groundRole.empty()) out.Set("groundRole", JsonValue(groundRole));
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
    return out;
}

void BuildingAssembly::Deserialize(const JsonValue& value)
{
    Component::Deserialize(value);
    if (value.Has("kit")) kitAsset = Text(value, "kit");
    groundRole = Text(value, "groundRole");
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
    m_built = 0;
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
    ui.ValueLabel("Assembled", status);
    if (!m_error.empty()) ui.ColoredLabel(m_error.c_str(), Engine::Core::InspectorColor{1.f, .45f, .4f, 1.f});
    if (ui.Button("Reload kit"))
    {
        std::string error;
        if (!LoadBuildingKit(kitAsset, &error, true)) m_error = error;
        changed = true;
    }
    ui.Tooltip("Read the kit file again (after building_kit.py wrote it).");
    if (changed) Rebuild();
    return changed;
}
}
