#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Objects/TerrainObjectLayer.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Rendering/Lod/DetailBudget.h"
#include "Core/Serialization/Json.h"
#include "Core/Serialization/SceneSerializer.h"

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

// The TerrainManager inspector's "Object layer settings" section: every
// TerrainObjectLayer::Settings field of a layer name, and its component
// templates (Settings::components) drawn with the ordinary component
// inspector on temporary components and serialized back. Edits go through
// SetObjectLayerSettings, so they reach every loaded cell's layer of that
// name, and are inspector edits of the manager (saved with the scene, one
// undo step each, like any other property).
namespace Engine::Components
{
using Engine::Serialization::JsonValue;

struct TerrainManager::ObjectLayerTemplateEditor
{
    // A template's temporary component, by layer name, index and type, and
    // the template value it last took.
    struct Entry
    {
        std::unique_ptr<Engine::Core::Component> component;
        std::string value;
    };
    std::map<std::string, Entry> entries;
};

bool TerrainManager::DrawObjectLayerSettings(Engine::Core::IInspectorUi& ui)
{
    if (!ui.CollapsingHeader("Object layer settings", false)) return false;
    if (!m_objectLayerTemplateEditor) m_objectLayerTemplateEditor = std::make_shared<ObjectLayerTemplateEditor>();
    auto& editor = *m_objectLayerTemplateEditor;
    auto names = GetKnownObjectLayerNames();
    if (!inspectedObjectLayer.empty() &&
        std::find(names.begin(), names.end(), inspectedObjectLayer) == names.end())
        names.push_back(inspectedObjectLayer);   // a new name from the Objects tool
    if (names.empty())
    {
        ui.DisabledLabel("No object layers yet: paint objects or add a layer.");
        return false;
    }
    if (std::find(names.begin(), names.end(), inspectedObjectLayer) == names.end())
        inspectedObjectLayer = names.front();
    {
        std::vector<const char*> items;
        int selected = 0;
        for (size_t i = 0; i < names.size(); ++i)
        {
            items.push_back(names[i].c_str());
            if (names[i] == inspectedObjectLayer) selected = static_cast<int>(i);
        }
        if (ui.Combo("Layer##ObjectLayerSettings", &selected, items.data(), static_cast<int>(items.size())))
            inspectedObjectLayer = names[static_cast<size_t>(selected)];
        ui.Tooltip("How every cell's layer of this name draws, painted ones included, and the "
            "components its object carries (a ground-cover layer's GrassField).");
    }
    const std::string name = inspectedObjectLayer;
    const auto* stored = GetObjectLayerSettings(name);
    auto* loaded = FindLoadedObjectLayer(name);
    TerrainObjectLayer::Settings settings = stored ? *stored
        : loaded ? TerrainObjectLayer::Settings::From(*loaded) : TerrainObjectLayer::Settings{};
    if (!stored)
        ui.DisabledLabel(loaded ? "No settings saved: shown from a loaded cell's layer. Editing saves them."
            : "No settings saved: shown are the defaults. Editing saves them.");
    bool changed = false;
    ui.PushId("ObjectLayerSettings");
    ui.PushId(name.c_str());

    // ---- distances and detail levels ----
    changed |= ui.DragFloat("View distance (m)", &settings.viewDistance, 1.f, 1.f, 100000.f);
    ui.Tooltip("Objects beyond this distance are hidden (measured to each object tile's centre).");
    changed |= ui.DragFloat("Detail 1 from (m)", &settings.lod1Distance, .5f, 0.f, settings.viewDistance);
    changed |= ui.DragFloat("Detail 2 from (m)", &settings.lod2Distance, .5f, settings.lod1Distance,
        settings.viewDistance);
    changed |= ui.DragFloat("Detail hysteresis (m)", &settings.lodHysteresis, .05f, 0.f, 10.f);
    ui.Tooltip("An object switches back to a finer level this much closer than it left it, so one at a "
        "switch distance does not flicker between levels.");
    changed |= ui.DragFloat("Detail reference height (m)", &settings.lodReferenceHeight, .5f, 0.f, 500.f);
    ui.Tooltip("Switch distances are for an object this tall: a shorter one switches proportionally "
        "closer (down to a fifth), so each switches at about the same size on screen. 0: one distance for all.");
    changed |= ui.Checkbox("Keep LOD detail", &settings.keepLodDetail);
    ui.Tooltip("Layer level of the LOD priority (object > layer > landscape > scene): the quality setting, screen "
        "coverage and the detail budget may push these distances out but never pull them in. Off: the scene "
        "scales them. Prefabs with Own LOD distances keep theirs either way.");
    changed |= ui.Checkbox("Choose detail by screen size", &settings.screenLodSelection);
    ui.Tooltip("Levels by the object's size on screen (pixels below) instead of the distances above.");
    if (settings.screenLodSelection)
    {
        changed |= ui.DragFloat("Detail 1 below (px)", &settings.screenLod1Pixels, 1.f, 1.f, 10000.f);
        changed |= ui.DragFloat("Detail 2 below (px)", &settings.screenLod2Pixels, 1.f, 1.f, 10000.f);
    }

    // ---- shadows ----
    changed |= ui.DragFloat("Shadows to (m)", &settings.shadowDistance, .5f, 0.f, settings.viewDistance);
    ui.Tooltip("Objects cast shadows out to this distance. 0: no shadows.");
    changed |= ui.DragFloat("Far shadows to (m)", &settings.farShadowDistance, 1.f, 0.f, settings.viewDistance);
    ui.Tooltip("Beyond the shadow distance, the last detail level (a tree's card crown) keeps casting "
        "out to this distance, into the far shadow cascade. 0: off.");
    changed |= ui.DragFloat("Shadow fade width (m)", &settings.shadowFadeWidth, .1f, 0.f, 1000.f);
    ui.Tooltip("Shadows fade out over the last metres before the shadow distance.");
    {
        static const char* const shadowLods[] = {"Follows the drawn level", "Detail 0", "Detail 1", "Detail 2"};
        int index = std::clamp(settings.shadowLod, -1, 2) + 1;
        if (ui.Combo("Shadow detail level", &index, shadowLods, 4))
        { settings.shadowLod = index - 1; changed = true; }
        ui.Tooltip("Which level casts the shadows: the one drawn, or a fixed one (a cheaper shadow proxy).");
    }
    changed |= ui.Checkbox("Far objects", &settings.farObjects);
    ui.Tooltip("Whether the far blocks draw this layer beyond the loaded cells (as its last detail level). "
        "Off for small things that only matter near.");
    if (settings.farObjects)
    {
        changed |= ui.Checkbox("Far impostors", &settings.farImpostors);
        ui.Tooltip("Past the impostor distance the far blocks draw this layer's placements as their octahedral "
            "impostors (one baked view of the object, turned to the camera) instead of their last detail level. "
            "Placements need an Impostor component on their prefab's root, baked (Tools > Bake impostors); those without "
            "keep their last level. "
            "Not with \"Far blocks draw meshes\".");
        if (settings.farImpostors)
        {
            changed |= ui.DragFloat("Impostor distance (m)", &settings.farImpostorDistance, 10.f, 0.f, 100000.f);
            ui.Tooltip("Distance from the camera at which far placements switch to impostors. Keep it far out "
                "(3-5 km): impostors change picture as the view moves round an object, which only goes unnoticed "
                "far away. The far blocks must reach it (Far object distance, Far canopy distance).");
        }
    }

    // ---- ground ----
    {
        static const char* const modes[] = {"Layer's own", "Off", "On"};
        int snap = std::clamp(settings.snapToGround, -1, 1) + 1;
        if (ui.Combo("Ground cover (snap to ground)", &snap, modes, 3))
        { settings.snapToGround = snap - 1; changed = true; }
        ui.Tooltip("Sculpting moves every placement onto the new surface, and the object eraser leaves "
            "the layer alone unless a prefab is chosen. Layer's own: each cell's layer keeps its flag.");
        int conform = std::clamp(settings.conformToGround, -1, 1) + 1;
        if (ui.Combo("Conform to ground", &conform, modes, 3))
        { settings.conformToGround = conform - 1; changed = true; }
        ui.Tooltip("Shears placement vertices to follow the ground while staying upright (grass clumps).");
    }
    {
        // Project detail-budget layer of the layer's object.
        const auto layers = Engine::Rendering::DetailBudget::Get().GetLayers();
        std::vector<std::string> labels{"(its components' choice)"};
        int index = 0;
        for (const auto& layer : layers)
        {
            if (layer.name == settings.detailLayer) index = static_cast<int>(labels.size());
            labels.push_back(layer.name);
        }
        if (!settings.detailLayer.empty() && index == 0)
        {
            index = static_cast<int>(labels.size());
            labels.push_back(settings.detailLayer + " (missing)");
        }
        std::vector<const char*> items;
        for (const auto& label : labels) items.push_back(label.c_str());
        const int before = index;
        if (ui.Combo("Detail budget layer", &index, items.data(), static_cast<int>(items.size())) &&
            index != before && static_cast<size_t>(index) <= layers.size())
        {
            settings.detailLayer = index ? layers[static_cast<size_t>(index - 1)].name : std::string{};
            changed = true;
        }
        ui.Tooltip("Project layer (Project settings > Layers) that scales this layer's detail with the "
            "detail budget. Its components' choice: e.g. Grass for ground cover, otherwise Props.");
    }

    // ---- component templates ----
    ui.Separator();
    ui.Label("Components of the layer's object");
    ui.Tooltip("Added to every cell's layer object of this name and configured from these values "
        "(e.g. the GrassField that grows a ground-cover layer).");
    int removeIndex = -1;
    for (size_t i = 0; i < settings.components.ArraySize(); ++i)
    {
        JsonValue& entry = settings.components.ArrayAt(i);
        const std::string type = entry["type"].AsString();
        const std::string id = "Template" + std::to_string(i);
        ui.PushId(id.c_str());
        const bool open = ui.CollapsingHeader((type.empty() ? std::string("(no type)") : type).c_str(), true);
        if (open)
        {
            ui.Indent(12.f);
            if (ui.Button("Remove component")) removeIndex = static_cast<int>(i);
            ui.Tooltip("Removes it from the template and from every loaded cell's layer object.");
            const std::string key = name + "\n" + std::to_string(i) + "\n" + type;
            auto& cached = editor.entries[key];
            if (!cached.component || cached.component->GetTypeName() != type)
            {
                cached.component.reset(Engine::Serialization::SceneSerializer::CreateRegisteredComponent(type));
                cached.value.clear();
            }
            if (!cached.component)
                ui.DisabledLabel("Unknown component type: kept as it is.");
            else
            {
                const std::string value = Engine::Serialization::JsonWriteCompact(entry["value"]);
                if (cached.value != value)
                {
                    cached.component->Deserialize(entry["value"]);
                    cached.value = value;
                }
                if (cached.component->DrawProperties(ui))
                {
                    JsonValue edited = cached.component->Serialize();
                    cached.value = Engine::Serialization::JsonWriteCompact(edited);
                    entry.Set("value", std::move(edited));
                    changed = true;
                }
            }
            ui.Unindent(12.f);
        }
        ui.PopId();
    }
    if (removeIndex >= 0)
    {
        JsonValue kept = JsonValue::MakeArray();
        for (size_t i = 0; i < settings.components.ArraySize(); ++i)
            if (static_cast<int>(i) != removeIndex) kept.Push(settings.components.ArrayAt(i));
        settings.components = std::move(kept);
        // Indices moved: the temporary components start again.
        for (auto it = editor.entries.begin(); it != editor.entries.end();)
            it = it->first.rfind(name + "\n", 0) == 0 ? editor.entries.erase(it) : std::next(it);
        changed = true;
    }
    {
        // Component types the template may add: any registered one the
        // object does not carry yet, except the layer and terrain types.
        std::vector<std::string> types;
        for (const auto& type : Engine::Serialization::SceneSerializer::GetRegisteredComponentTypes())
        {
            if (type == "TerrainObjectLayer" || type == "Terrain" || type == "TerrainManager") continue;
            bool present = false;
            for (size_t i = 0; i < settings.components.ArraySize() && !present; ++i)
                present = settings.components.ArrayAt(i)["type"].AsString() == type;
            if (!present) types.push_back(type);
        }
        std::vector<const char*> items{"Add component..."};
        for (const auto& type : types) items.push_back(type.c_str());
        int index = 0;
        if (ui.Combo("##AddTemplateComponent", &index, items.data(), static_cast<int>(items.size())) && index > 0)
        {
            const std::string type = types[static_cast<size_t>(index - 1)];
            if (std::unique_ptr<Engine::Core::Component> component{
                    Engine::Serialization::SceneSerializer::CreateRegisteredComponent(type)})
            {
                settings.components.Push(JsonValue::MakeObject().Set("type", JsonValue(type))
                    .Set("value", component->Serialize()));
                changed = true;
            }
        }
        ui.Tooltip("Adds a component, with its defaults, to every cell's layer object of this name.");
    }

    ui.Separator();
    if (loaded && ui.Button("Take from a loaded cell's layer"))
    {
        // A cell's layer object edited by hand (its GrassField, say): its
        // values and components become the name's settings.
        TakeObjectLayerSettings(*loaded);
        ui.PopId();
        ui.PopId();
        return true;
    }
    if (loaded)
        ui.Tooltip("The settings and components of the first loaded cell's layer of this name become the "
            "layer's settings, for every cell. To take a particular cell's, select its layer object and use "
            "\"Use as the layer's settings\" in its Terrain Object Layer.");
    ui.PopId();
    ui.PopId();
    if (changed) SetObjectLayerSettings(name, settings);
    return changed;
}
}
