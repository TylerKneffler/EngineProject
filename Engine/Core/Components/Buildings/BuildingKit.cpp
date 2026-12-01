#include "Core/Components/Buildings/BuildingKit.h"

#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Scene/Object.h"
#include "Core/Serialization/Json.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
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

// One spelling per file ("Assets/..." and "Engine/Core/Assets/..." name the same one).
std::string Canonical(const std::string& path)
{
    if (path.empty()) return {};
    std::error_code error;
    const std::string resolved = Mesh::ResolveFilePath(path);
    auto normal = std::filesystem::weakly_canonical(resolved, error);
    std::string text = (error ? std::filesystem::path(resolved) : normal).generic_string();
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return text;
}

bool IsMaterial(const std::string& asset)
{
    return std::filesystem::path(asset).extension() == ".material";
}

template<typename Visit> void ForEachBelow(Engine::Core::Object* object, Visit&& visit)
{
    if (!object) return;
    for (auto* child : object->Children)
    {
        visit(child);
        ForEachBelow(child, visit);
    }
    // The building's own components too.
}
}

BuildingKit::BuildingKit()
{
    SetTypeName(COMPONENT_TYPE_NAME(BuildingKit));
    singlecomponent = true;
    RegisterField("seed", seed, "Building Kit");
    RegisterFieldTooltip("seed", "Mixed into the slots picked by placement: change it to reshuffle this building's versions.");
}

int BuildingKit::Chosen(size_t slot) const
{
    if (slot >= slots.size() || slots[slot].options.empty()) return -1;
    const auto& entry = slots[slot];
    const int count = static_cast<int>(entry.options.size());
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

size_t BuildingKit::Apply(IGraphicsProvider* provider)
{
    if (!Owner) return 0;
    // Each option's file: the slot and the option it belongs to.
    std::unordered_map<std::string, size_t> slotOf;
    std::vector<std::string> chosen(slots.size());
    for (size_t s = 0; s < slots.size(); ++s)
    {
        const int pick = Chosen(s);
        if (pick < 0) continue;
        chosen[s] = slots[s].options[size_t(pick)].asset;
        for (const auto& option : slots[s].options)
            if (!option.asset.empty()) slotOf.emplace(Canonical(option.asset), s);
    }
    size_t changed = 0;
    const auto visit = [&](Engine::Core::Object* object)
    {
        if (auto* mesh = object->GetComponent<Mesh>())
        {
            const auto found = slotOf.find(Canonical(mesh->GetFilePath()));
            if (found != slotOf.end() && !IsMaterial(chosen[found->second]) &&
                Canonical(chosen[found->second]) != found->first)
            {
                try
                {
                    mesh->LoadFromFile(chosen[found->second]);
                    if (provider) mesh->CreateBuffer(provider->GetBufferFactory());
                    ++changed;
                }
                catch (const std::exception& error)
                {
                    std::fprintf(stderr, "[BuildingKit] %s\n", error.what());
                }
            }
        }
        if (auto* material = object->GetComponent<Material>())
        {
            const auto found = slotOf.find(Canonical(material->GetFilePath()));
            if (found != slotOf.end() && IsMaterial(chosen[found->second]) &&
                Canonical(chosen[found->second]) != found->first)
            {
                auto settings = JsonValue::MakeObject();
                settings.Set("materialAsset", JsonValue(chosen[found->second]));
                material->Deserialize(settings);
                material->OnAfterDeserialize(provider);
                ++changed;
            }
        }
    };
    visit(Owner);
    ForEachBelow(Owner, visit);
    return changed;
}

uint64_t BuildingKit::Signature() const
{
    uint64_t hash = 1469598103934665603ull;
    for (size_t s = 0; s < slots.size(); ++s)
    {
        const int pick = Chosen(s);
        Mix(hash, &pick, sizeof(pick));
        for (const auto& option : slots[s].options) Mix(hash, option.asset.data(), option.asset.size());
    }
    // Children added since (a prefab's parts loading after its root).
    size_t below = 0;
    ForEachBelow(Owner, [&](Engine::Core::Object*) { ++below; });
    Mix(hash, &below, sizeof(below));
    return hash | 1ull;
}

void BuildingKit::PrepareGeometry(IGraphicsProvider* provider)
{
    const uint64_t signature = Signature();
    if (signature == m_applied) return;
    m_applied = signature;
    Apply(provider);
}

JsonValue BuildingKit::Serialize() const
{
    JsonValue out = Component::Serialize();
    JsonValue list = JsonValue::MakeArray(slots.size());
    for (const auto& slot : slots)
    {
        JsonValue options = JsonValue::MakeArray(slot.options.size());
        for (const auto& option : slot.options)
            options.Push(JsonValue::MakeObject().Set("name", JsonValue(option.name)).Set("asset", JsonValue(option.asset)));
        list.Push(JsonValue::MakeObject().Set("name", JsonValue(slot.name)).Set("selected", JsonValue(slot.selected))
            .Set("options", std::move(options)));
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
        const auto& options = item["options"];
        for (size_t k = 0; k < options.ArraySize(); ++k)
            slot.options.push_back({Text(options.ArrayAt(k), "name"), Text(options.ArrayAt(k), "asset")});
        slots.push_back(std::move(slot));
    }
    m_applied = 0;
}

bool BuildingKit::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed = Component::DrawProperties(ui);
    int removeSlot = -1;
    for (size_t s = 0; s < slots.size(); ++s)
    {
        auto& slot = slots[s];
        ui.PushId(&slot);
        const std::string header = (slot.name.empty() ? std::string("Slot ") + std::to_string(s + 1) : slot.name) +
            "###slot";
        if (ui.CollapsingHeader(header.c_str(), true))
        {
            // The version this building shows.
            std::vector<std::string> labels{"By placement"};
            for (const auto& option : slot.options) labels.push_back(option.name.empty() ? option.asset : option.name);
            std::vector<const char*> items;
            for (const auto& label : labels) items.push_back(label.c_str());
            int current = slot.selected + 1;
            if (ui.Combo("Shows", &current, items.data(), static_cast<int>(items.size())))
            {
                slot.selected = current - 1;
                changed = true;
            }
            ui.Tooltip("The option this building shows; By placement picks one from its position and the seed.");
            if (slot.selected < 0 && Chosen(s) >= 0)
                ui.ValueLabel("Now", labels[size_t(Chosen(s)) + 1].c_str());
            char name[128];
            std::snprintf(name, sizeof(name), "%s", slot.name.c_str());
            if (ui.InputText("Slot name", name, sizeof(name))) { slot.name = name; changed = true; }
            // The options: name and asset, removable.
            int removeOption = -1;
            for (size_t k = 0; k < slot.options.size(); ++k)
            {
                auto& option = slot.options[k];
                ui.PushId(&option);
                ui.Separator();
                char optionName[128];
                std::snprintf(optionName, sizeof(optionName), "%s", option.name.c_str());
                if (ui.InputText("Option", optionName, sizeof(optionName))) { option.name = optionName; changed = true; }
                const char* kind = IsMaterial(option.asset) ? "material" : "mesh";
                if (DrawAssetPathPicker(ui, &option, "asset", "Asset", kind, option.asset)) changed = true;
                if (ui.Button("Remove option")) removeOption = static_cast<int>(k);
                ui.PopId();
            }
            if (removeOption >= 0)
            {
                slot.options.erase(slot.options.begin() + removeOption);
                if (slot.selected >= static_cast<int>(slot.options.size())) slot.selected = -1;
                changed = true;
            }
            if (ui.Button("Add option")) { slot.options.push_back({}); changed = true; }
            ui.SameLine();
            if (ui.Button("Remove slot")) removeSlot = static_cast<int>(s);
        }
        ui.PopId();
    }
    if (removeSlot >= 0) { slots.erase(slots.begin() + removeSlot); changed = true; }
    if (ui.Button("Add slot")) { slots.push_back({}); changed = true; }
    if (changed) m_applied = 0;
    return changed;
}
}
