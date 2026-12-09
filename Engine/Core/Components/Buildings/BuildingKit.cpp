#include "Core/Components/Buildings/BuildingKit.h"

#include "Core/Inspection/IInspectorUi.h"
#include "Core/Scene/Object.h"
#include "Core/Serialization/Json.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <unordered_map>

namespace Engine::Components
{
using Engine::Serialization::JsonValue;

namespace
{
std::string Text(const JsonValue& value, const char* key)
{
    const auto& entry = value[key];
    return entry.IsString() ? entry.AsString() : std::string{};
}

void Mix(uint64_t& hash, const void* data, size_t size)
{
    for (size_t i = 0; i < size; ++i)
        hash = (hash ^ static_cast<const uint8_t*>(data)[i]) * 1099511628211ull;
}

// A child's path segment: its name, "#k" for the k-th sibling of that name (k >= 2).
std::string Segment(const Engine::Core::Object& child)
{
    if (!child.Parent) return child.name;
    int index = 0;
    for (const auto* sibling : child.Parent->Children)
    {
        if (sibling == &child) break;
        if (sibling && sibling->name == child.name) ++index;
    }
    return index ? child.name + "#" + std::to_string(index + 1) : child.name;
}

bool Covers(const std::string& parent, const std::string& path)
{
    return path.size() > parent.size() && path.compare(0, parent.size(), parent) == 0 && path[parent.size()] == '/';
}

std::string Leaf(const std::string& path)
{
    const auto slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}
}

BuildingKit::BuildingKit()
{
    SetTypeName(COMPONENT_TYPE_NAME(BuildingKit));
    singlecomponent = true;
    RegisterField("seed", seed, "Building Kit");
    RegisterFieldTooltip("seed", "Mixed into the slots picked by placement: change it to reshuffle this building's variations.");
}

std::string BuildingKit::PathOf(const Engine::Core::Object* object) const
{
    std::vector<std::string> segments;
    for (const auto* at = object; at; at = at->Parent)
    {
        if (at == Owner) break;
        if (!at->Parent) return {};   // not below this object
        segments.push_back(Segment(*at));
    }
    if (!object || object == Owner) return {};
    std::string path;
    for (auto it = segments.rbegin(); it != segments.rend(); ++it) path += (path.empty() ? "" : "/") + *it;
    return path;
}

Engine::Core::Object* BuildingKit::Find(const std::string& path) const
{
    Engine::Core::Object* at = Owner;
    size_t start = 0;
    while (at && start <= path.size() && !path.empty())
    {
        const size_t slash = path.find('/', start);
        std::string segment = path.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
        int wanted = 1;
        if (const auto hash = segment.rfind('#'); hash != std::string::npos)
        {
            const std::string number = segment.substr(hash + 1);
            if (!number.empty() && std::all_of(number.begin(), number.end(), ::isdigit))
            {
                wanted = std::stoi(number);
                segment.resize(hash);
            }
        }
        Engine::Core::Object* next = nullptr;
        int seen = 0;
        for (auto* child : at->Children)
            if (child && child->name == segment && ++seen == wanted) { next = child; break; }
        at = next;
        if (slash == std::string::npos) return at;
        start = slash + 1;
    }
    return nullptr;
}

int BuildingKit::Chosen(size_t slot) const
{
    if (slot >= slots.size() || slots[slot].layers.empty()) return -1;
    const auto& entry = slots[slot];
    const int count = static_cast<int>(entry.layers.size());
    if (entry.selected >= 0) return std::min(entry.selected, count - 1);
    // By placement: the world position (to 10 cm), the seed and the slot.
    glm::dvec3 position(0.0);
    if (Owner) position = Owner->transform.GetWorldPositionD();
    uint64_t hash = 1469598103934665603ull;
    const int64_t cells[3] = {int64_t(std::floor(position.x * 10.0)), int64_t(std::floor(position.y * 10.0)),
        int64_t(std::floor(position.z * 10.0))};
    Mix(hash, cells, sizeof(cells));
    Mix(hash, &seed, sizeof(seed));
    Mix(hash, entry.name.data(), entry.name.size());
    hash ^= hash >> 33; hash *= 0xff51afd7ed558ccdull; hash ^= hash >> 33;
    return static_cast<int>(hash % uint64_t(count));
}

size_t BuildingKit::Apply()
{
    if (!Owner) return 0;
    // An object shows when, in every slot that lists it, it is in the slot's
    // chosen layer (in several layers of one slot: any of them chosen).
    std::unordered_map<Engine::Core::Object*, bool> visible;
    for (size_t s = 0; s < slots.size(); ++s)
    {
        const int chosen = Chosen(s);
        std::unordered_map<Engine::Core::Object*, bool> inSlot;
        for (size_t l = 0; l < slots[s].layers.size(); ++l)
            for (const auto& path : slots[s].layers[l].objects)
                if (auto* object = Find(path))
                    inSlot[object] = inSlot[object] || showAllLayers || static_cast<int>(l) == chosen;
        for (const auto& [object, shown] : inSlot)
        {
            auto [it, added] = visible.try_emplace(object, shown);
            if (!added) it->second = it->second && shown;
        }
    }
    size_t changed = 0;
    for (const auto& [object, show] : visible)
    {
        if (object->enabled == show) continue;
        show ? object->Enabled() : object->Disabled();
        ++changed;
    }
    return changed;
}

uint64_t BuildingKit::Signature() const
{
    uint64_t hash = 1469598103934665603ull;
    for (size_t s = 0; s < slots.size(); ++s)
    {
        const int pick = Chosen(s);
        Mix(hash, &pick, sizeof(pick));
        for (const auto& layer : slots[s].layers)
        {
            const size_t count = layer.objects.size();
            Mix(hash, &count, sizeof(count));
            for (const auto& path : layer.objects) Mix(hash, path.data(), path.size());
        }
    }
    Mix(hash, &showAllLayers, sizeof(showAllLayers));
    // Children arriving after the root (a prefab's parts loading after it).
    const size_t children = Owner ? Owner->Children.size() : 0;
    Mix(hash, &children, sizeof(children));
    return hash | 1ull;
}

void BuildingKit::PrepareGeometry(IGraphicsProvider*)
{
    const uint64_t signature = Signature();
    if (signature == m_applied) return;
    m_applied = signature;
    Apply();
}

int BuildingKit::AddObjects(size_t slot, int layer, const std::vector<Engine::Core::Object*>& objects)
{
    if (slot >= slots.size()) return -1;
    std::vector<std::string> paths;
    for (const auto* object : objects)
        if (const std::string path = PathOf(object); !path.empty()) paths.push_back(path);
    if (paths.empty()) return -1;
    // Parents first, so their children are skipped as covered.
    std::sort(paths.begin(), paths.end(), [](const std::string& a, const std::string& b) { return a.size() < b.size(); });
    auto& layers = slots[slot].layers;
    if (layer < 0 || layer >= static_cast<int>(layers.size()))
    {
        layers.push_back({Leaf(paths.front()), {}});
        layer = static_cast<int>(layers.size()) - 1;
    }
    auto& entries = layers[size_t(layer)].objects;
    for (const auto& path : paths)
    {
        if (std::any_of(entries.begin(), entries.end(),
                [&](const std::string& entry) { return entry == path || Covers(entry, path); }))
            continue;
        entries.erase(std::remove_if(entries.begin(), entries.end(),
            [&](const std::string& entry) { return Covers(path, entry); }), entries.end());
        entries.push_back(path);
    }
    m_applied = 0;
    return layer;
}

JsonValue BuildingKit::Serialize() const
{
    JsonValue out = Component::Serialize();
    JsonValue list = JsonValue::MakeArray(slots.size());
    for (const auto& slot : slots)
    {
        JsonValue layers = JsonValue::MakeArray(slot.layers.size());
        for (const auto& layer : slot.layers)
        {
            JsonValue objects = JsonValue::MakeArray(layer.objects.size());
            for (const auto& path : layer.objects)
                objects.Push(JsonValue::MakeObject().Set("path", JsonValue(path)));
            layers.Push(JsonValue::MakeObject().Set("name", JsonValue(layer.name)).Set("objects", std::move(objects)));
        }
        list.Push(JsonValue::MakeObject().Set("name", JsonValue(slot.name)).Set("selected", JsonValue(slot.selected))
            .Set("layers", std::move(layers)));
    }
    out.Set("slots", std::move(list));
    return out;
}

void BuildingKit::Deserialize(const JsonValue& value)
{
    Component::Deserialize(value);
    slots.clear();
    const auto& list = value["slots"];
    for (size_t i = 0; i < list.ArraySize(); ++i)
    {
        const auto& item = list.ArrayAt(i);
        Slot slot;
        slot.name = Text(item, "name");
        slot.selected = item["selected"].IsNumber() ? item["selected"].AsInt() : -1;
        const auto& layers = item["layers"];
        for (size_t k = 0; k < layers.ArraySize(); ++k)
        {
            Layer layer;
            layer.name = Text(layers.ArrayAt(k), "name");
            const auto& objects = layers.ArrayAt(k)["objects"];
            for (size_t o = 0; o < objects.ArraySize(); ++o)
                if (const std::string path = Text(objects.ArrayAt(o), "path"); !path.empty())
                    layer.objects.push_back(path);
            slot.layers.push_back(std::move(layer));
        }
        slots.push_back(std::move(slot));
    }
    m_applied = 0;
}

namespace
{
// Objects dropped from the Hierarchy onto the last item: the dragged object, or
// the whole editor selection when it is part of one.
std::vector<Engine::Core::Object*> AcceptObjects(Engine::Core::IInspectorUi& ui)
{
    std::vector<Engine::Core::Object*> dropped;
    if (!ui.BeginDragDropTarget()) return dropped;
    size_t size = 0;
    if (const void* data = ui.AcceptDragDropPayload("ENGINE_SCENE_OBJECT", &size); data && size == sizeof(void*))
    {
        auto* object = *static_cast<Engine::Core::Object* const*>(data);
        const auto selection = ui.EditorSelection();
        if (object && std::find(selection.begin(), selection.end(), object) != selection.end())
            dropped = selection;
        else if (object)
            dropped.push_back(object);
    }
    ui.EndDragDropTarget();
    return dropped;
}
}

bool BuildingKit::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed = Component::DrawProperties(ui);
    if (ui.Checkbox("Show every layer", &showAllLayers)) m_applied = 0;
    ui.Tooltip("While editing: every layer's objects show (not saved).");
    ui.DisabledLabel("Drag objects from the Hierarchy onto a layer, or onto New layer. Lock this inspector "
        "to drag a multi-selection.");
    int removeSlot = -1;
    for (size_t s = 0; s < slots.size(); ++s)
    {
        auto& slot = slots[s];
        ui.PushId(&slot);
        const std::string header = (slot.name.empty() ? std::string("Slot ") + std::to_string(s + 1) : slot.name) +
            "###slot";
        if (ui.CollapsingHeader(header.c_str(), true))
        {
            std::vector<std::string> labels{"By placement"};
            for (size_t l = 0; l < slot.layers.size(); ++l)
                labels.push_back(slot.layers[l].name.empty() ? "Layer " + std::to_string(l + 1) : slot.layers[l].name);
            std::vector<const char*> items;
            for (const auto& label : labels) items.push_back(label.c_str());
            int current = slot.selected + 1;
            if (ui.Combo("Shows", &current, items.data(), static_cast<int>(items.size())))
            {
                slot.selected = current - 1;
                changed = true;
            }
            ui.Tooltip("The layer this building shows; By placement picks one from its position and the seed.");
            if (slot.selected < 0 && Chosen(s) >= 0) ui.ValueLabel("Now", labels[size_t(Chosen(s)) + 1].c_str());
            char name[128];
            std::snprintf(name, sizeof(name), "%s", slot.name.c_str());
            if (ui.InputText("Slot name", name, sizeof(name))) { slot.name = name; changed = true; }

            int removeLayer = -1;
            for (size_t l = 0; l < slot.layers.size(); ++l)
            {
                auto& layer = slot.layers[l];
                ui.PushId(&layer);
                ui.Separator();
                char layerName[128];
                std::snprintf(layerName, sizeof(layerName), "%s", layer.name.c_str());
                if (ui.InputText("Layer", layerName, sizeof(layerName))) { layer.name = layerName; changed = true; }
                // The drop target: the layer's object list.
                const std::string summary = std::to_string(layer.objects.size()) + " object" +
                    (layer.objects.size() == 1 ? "" : "s") + " (drop here to add)";
                ui.Selectable(summary.c_str());
                if (const auto dropped = AcceptObjects(ui); !dropped.empty())
                    changed |= AddObjects(s, static_cast<int>(l), dropped) >= 0;
                int removeObject = -1;
                ui.Indent(12.f);
                for (size_t o = 0; o < layer.objects.size(); ++o)
                {
                    ui.PushId(static_cast<const void*>(&layer.objects[o]));
                    auto* object = Find(layer.objects[o]);
                    size_t below = 0;
                    if (object)
                    {
                        std::vector<Engine::Core::Object*> stack(object->Children.begin(), object->Children.end());
                        while (!stack.empty())
                        {
                            auto* next = stack.back(); stack.pop_back();
                            if (!next) continue;
                            ++below;
                            stack.insert(stack.end(), next->Children.begin(), next->Children.end());
                        }
                    }
                    const std::string label = layer.objects[o] + (object ? (below ? " (+" + std::to_string(below) +
                        " below)" : std::string{}) : std::string(" (missing)"));
                    if (object) ui.Label(label.c_str());
                    else ui.ColoredLabel(label.c_str(), Engine::Core::InspectorColor{1.f, .45f, .4f, 1.f});
                    ui.SameLine();
                    if (ui.Button("x")) removeObject = static_cast<int>(o);
                    ui.PopId();
                }
                ui.Unindent(12.f);
                if (removeObject >= 0)
                {
                    layer.objects.erase(layer.objects.begin() + removeObject);
                    changed = true;
                }
                if (ui.Button("Remove layer")) removeLayer = static_cast<int>(l);
                ui.PopId();
            }
            if (removeLayer >= 0)
            {
                // Its objects show again (they belong to no layer now).
                const auto objects = slot.layers[size_t(removeLayer)].objects;
                slot.layers.erase(slot.layers.begin() + removeLayer);
                for (const auto& path : objects)
                    if (auto* object = Find(path); object && !object->enabled) object->Enabled();
                if (slot.selected >= static_cast<int>(slot.layers.size())) slot.selected = -1;
                changed = true;
            }
            ui.Separator();
            ui.Selectable("New layer (drop objects here)");
            if (const auto dropped = AcceptObjects(ui); !dropped.empty())
                changed |= AddObjects(s, -1, dropped) >= 0;
            if (ui.Button("Remove slot")) removeSlot = static_cast<int>(s);
        }
        ui.PopId();
    }
    if (removeSlot >= 0)
    {
        for (const auto& layer : slots[size_t(removeSlot)].layers)
            for (const auto& path : layer.objects)
                if (auto* object = Find(path); object && !object->enabled) object->Enabled();
        slots.erase(slots.begin() + removeSlot);
        changed = true;
    }
    if (ui.Button("Add slot")) { slots.push_back({"Slot " + std::to_string(slots.size() + 1), {}, -1}); changed = true; }
    if (changed) m_applied = 0;
    return changed;
}
}
