#include "Core/Components/Mesh/Impostor.h"

#include "Core/Components/Materials/Material.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Scene/Object.h"
#include "Core/Serialization/PrefabLod.h"
#include "Core/Serialization/SceneSerializer.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <vector>

namespace Engine::Components
{
namespace
{
std::string Lower(std::string text)
{
    for (auto& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

bool AssetExists(const std::string& asset)
{
    std::error_code error;
    return std::filesystem::is_regular_file(Mesh::ResolveFilePath(asset), error);
}
}

const char* const* ImpostorLayoutLabels()
{
    static const char* const labels[ImpostorLayoutCount] = {
        "Hemisphere (octahedral, upper half)", "Sphere (octahedral, all directions)",
        "Ring (views round the vertical axis)", "Billboard (one view, faces the camera)",
        "Cross (fixed planes)"};
    return labels;
}

const char* ImpostorLayoutKey(ImpostorLayout layout)
{
    static const char* const keys[ImpostorLayoutCount] = {"hemisphere", "sphere", "ring", "billboard", "cross"};
    const int index = std::clamp(static_cast<int>(layout), 0, ImpostorLayoutCount - 1);
    return keys[index];
}

const ImpostorPreset* ImpostorPresets(int& count)
{
    static const ImpostorPreset presets[] = {
        {"Hemisphere 4 x 4, 128 px (cheap, far only)", ImpostorLayout::Hemisphere, 4, 128},
        {"Hemisphere 8 x 8, 128 px (trees, default)", ImpostorLayout::Hemisphere, 8, 128},
        {"Hemisphere 12 x 12, 128 px", ImpostorLayout::Hemisphere, 12, 128},
        {"Hemisphere 16 x 16, 128 px (smooth turning)", ImpostorLayout::Hemisphere, 16, 128},
        {"Hemisphere 8 x 8, 256 px (large objects)", ImpostorLayout::Hemisphere, 8, 256},
        {"Sphere 8 x 8, 128 px", ImpostorLayout::Sphere, 8, 128},
        {"Sphere 12 x 12, 128 px (as sharp as hemisphere 8 x 8)", ImpostorLayout::Sphere, 12, 128},
        {"Sphere 16 x 16, 256 px (hero objects)", ImpostorLayout::Sphere, 16, 256},
        {"Sphere 32 x 32, 128 px (finest turning)", ImpostorLayout::Sphere, 32, 128},
        {"Ring 8 views, 256 px", ImpostorLayout::Ring, 8, 256},
        {"Ring 16 views, 256 px", ImpostorLayout::Ring, 16, 256},
        {"Ring 32 views, 128 px", ImpostorLayout::Ring, 32, 128},
        {"Billboard, 512 px", ImpostorLayout::Billboard, 1, 512},
        {"Cross 2 planes, 512 px", ImpostorLayout::Cross, 2, 512},
        {"Cross 3 planes (with top), 512 px", ImpostorLayout::Cross, 3, 512},
    };
    count = static_cast<int>(sizeof(presets) / sizeof(presets[0]));
    return presets;
}

Impostor::Impostor()
{
    SetTypeName(COMPONENT_TYPE_NAME(Impostor));
    singlecomponent = true;
    RegisterField("bake", bake, "Bake");
    RegisterField("layout", layout, "Bake");
    RegisterField("views", views, "Bake");
    RegisterField("viewSize", viewSize, "Bake");
    RegisterField("includeChildren", includeChildren, "Bake");
    RegisterField("foliageShading", foliageShading, "Bake");
    RegisterField("occlusionFloor", occlusionFloor, "Bake");
    RegisterField("sunShading", sunShading, "Bake");
    RegisterField("sunDirections", sunDirections, "Bake");
    RegisterField("tint", tint, "Bake");
    RegisterField("name", name, "Output");
    RegisterField("outputFolder", outputFolder, "Output");
    RegisterField("prefabOutput", prefabOutput, "Output");
    RegisterField("show", show, "Display");
}

Impostor::~Impostor() = default;

ImpostorLayout Impostor::Layout() const
{
    return static_cast<ImpostorLayout>(std::clamp(layout, 0, ImpostorLayoutCount - 1));
}

int Impostor::Views() const
{
    switch (Layout())
    {
    case ImpostorLayout::Ring: return std::clamp(views, 3, 64);
    case ImpostorLayout::Billboard: return 1;
    case ImpostorLayout::Cross: return std::clamp(views, 2, 3);
    default: return std::clamp(views, 2, 32);
    }
}

int Impostor::ViewSize() const { return std::clamp(viewSize, 16, 2048); }

int Impostor::ViewCount() const
{
    const int count = Views();
    const ImpostorLayout shape = Layout();
    return shape == ImpostorLayout::Hemisphere || shape == ImpostorLayout::Sphere ? count * count : count;
}

int Impostor::AtlasSize() const
{
    int cells = Views();
    switch (Layout())
    {
    case ImpostorLayout::Ring: cells = 1; while (cells * cells < Views()) ++cells; break;
    case ImpostorLayout::Billboard: cells = 1; break;
    case ImpostorLayout::Cross: cells = 2; break;
    default: break;
    }
    return cells * ViewSize();
}

std::string Impostor::BaseName() const
{
    std::string base = !name.empty() ? name : (Owner ? Owner->name : m_rootName);
    for (auto& c : base)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_') c = '_';
    return base.empty() ? std::string("Object") : base;
}

std::string Impostor::MeshAsset() const
{
    return outputFolder + "/Meshes/" + BaseName() + "_Impostor.mesh";
}

std::string Impostor::MaterialAsset() const
{
    return outputFolder + "/Materials/" + BaseName() + "_Impostor.material";
}

std::string Impostor::PrefabAsset() const
{
    return !prefabOutput.empty() ? prefabOutput : outputFolder + "/Prefabs/" + BaseName() + "_Impostor.prefab";
}

bool Impostor::IsBaked() const
{
    return AssetExists(MeshAsset()) && AssetExists(MaterialAsset());
}

std::vector<Impostor::Part> Impostor::Parts() const
{
    std::vector<Part> parts;
    if (!Owner) return parts;
    const glm::mat4 toObject = glm::inverse(Owner->transform.GetWorldMatrix());
    const std::function<void(Engine::Core::Object*, bool)> visit = [&](Engine::Core::Object* object, bool self) {
        if (!object || (!self && !object->IsEnabledInHierarchy())) return;
        auto* mesh = object->GetComponent<Mesh>();
        auto* material = object->GetComponent<Material>();
        if (mesh && material)
            parts.push_back({mesh, material, self ? glm::mat4(1.f) : toObject * object->transform.GetWorldMatrix()});
        if (self && !includeChildren) return;
        for (auto* child : object->Children) visit(child, false);
    };
    visit(Owner, true);
    return parts;
}

bool Impostor::DrawsItself() const
{
    const auto parts = Parts();
    return parts.size() == 1 && parts.front().mesh->Owner == Owner;
}

std::string Impostor::MissingRequirement() const
{
    const auto parts = Parts();
    if (parts.empty())
        return includeChildren ? "Needs a Mesh and a Material on this object or a child."
                               : "Needs a Mesh and a Material on this object.";
    for (const auto& part : parts)
    {
        const std::string& file = part.mesh->GetFilePath();
        if (file.empty()) return "A part's Mesh has no file (" + part.mesh->Owner->name + ").";
        if (Lower(std::filesystem::path(file).extension().string()) != ".mesh")
            return "Meshes must be native .mesh files (" + part.mesh->Owner->name + ").";
    }
    return {};
}

bool Impostor::ReadPrefabImpostor(const std::string& prefab, Impostor& out)
{
    try
    {
        const auto document = Engine::Serialization::SceneSerializer::ReadPrefabFile(prefab);
        const auto& root = document["object"];
        const auto& components = root["components"];
        for (size_t index = 0; index < components.ArraySize(); ++index)
        {
            const auto& component = components.ArrayAt(index);
            if (!component["type"].IsString() || component["type"].AsString() != "Impostor") continue;
            out.Deserialize(component);
            out.m_rootName = root["name"].IsString() ? root["name"].AsString() : std::string{};
            return true;
        }
    }
    catch (...) {}
    return false;
}

std::string Impostor::PlacementImpostor(const std::string& prefab)
{
    if (!Engine::Serialization::PrefabLod::IsPrefab(prefab)) return {};
    const std::string base = Engine::Serialization::PrefabLod::Split(prefab).base;
    struct Entry
    {
        std::filesystem::file_time_type modified{};
        std::chrono::steady_clock::time_point checked{};
        std::string impostor;
    };
    static std::mutex mutex;
    static std::map<std::string, Entry> cache;
    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard lock(mutex);
        if (const auto found = cache.find(base); found != cache.end() &&
            now - found->second.checked < std::chrono::seconds(1))
            return found->second.impostor;
    }
    std::error_code error;
    const auto modified = std::filesystem::last_write_time(Mesh::ResolveFilePath(base), error);
    {
        std::lock_guard lock(mutex);
        if (const auto found = cache.find(base); found != cache.end() && !error &&
            found->second.modified == modified)
        {
            found->second.checked = now;
            return found->second.impostor;
        }
    }
    std::string impostor;
    Impostor settings;
    if (!error && ReadPrefabImpostor(base, settings) && settings.show && AssetExists(settings.PrefabAsset()))
        impostor = settings.PrefabAsset();
    std::lock_guard lock(mutex);
    cache[base] = Entry{modified, now, impostor};
    return impostor;
}

Material* Impostor::LevelMaterial()
{
    const std::string path = MaterialAsset();
    if (path != m_materialPath)
    {
        m_materialPath = path;
        m_material.reset();
        auto material = std::make_unique<Material>();
        if (material->LoadFromFile(path))
        {
            material->Validate();
            m_material = std::move(material);
        }
    }
    return m_material.get();
}

bool Impostor::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed = false;
    changed |= ui.Checkbox("Bake", &bake);
    ui.Tooltip("Listed and selected in Tools > Bake impostors.");

    // Preset: a common layout, view count and view size together.
    int presetCount = 0;
    const ImpostorPreset* presets = ImpostorPresets(presetCount);
    std::vector<const char*> presetLabels{"Custom"};
    int current = 0;
    for (int index = 0; index < presetCount; ++index)
    {
        presetLabels.push_back(presets[index].label);
        if (current == 0 && static_cast<int>(presets[index].layout) == layout &&
            presets[index].views == Views() && presets[index].viewSize == viewSize)
            current = index + 1;
    }
    int chosen = current;
    if (ui.Combo("Preset", &chosen, presetLabels.data(), static_cast<int>(presetLabels.size())) &&
        chosen != current && chosen > 0)
    {
        const ImpostorPreset& preset = presets[chosen - 1];
        layout = static_cast<int>(preset.layout);
        views = preset.views;
        viewSize = preset.viewSize;
        changed = true;
    }
    ui.Tooltip("Common setups. Hemisphere: trees and props seen from the side or above. Sphere: also seen from "
        "below (needs about 1.5x the views per side for the same sharpness). Ring: level views only, for tall "
        "thin things seen from the ground. Billboard: one picture, cheapest. Cross: fixed planes, no turning.");

    int shape = static_cast<int>(Layout());
    if (ui.Combo("Layout", &shape, ImpostorLayoutLabels(), ImpostorLayoutCount))
    {
        layout = shape;
        changed = true;
    }
    ui.Tooltip("How the views are gathered round the object.");
    const ImpostorLayout current_layout = Layout();
    if (current_layout == ImpostorLayout::Hemisphere || current_layout == ImpostorLayout::Sphere)
    {
        int value = Views();
        if (ui.SliderInt("Views per side", &value, 2, 32)) { views = value; changed = true; }
        ui.Tooltip("views x views images. More views: smaller jumps as the camera moves round, a larger atlas "
            "and a longer bake.");
    }
    else if (current_layout == ImpostorLayout::Ring)
    {
        int value = Views();
        if (ui.SliderInt("Views round", &value, 3, 64)) { views = value; changed = true; }
        ui.Tooltip("Level views round the vertical axis; the two either side of the camera blend.");
    }
    else if (current_layout == ImpostorLayout::Cross)
    {
        int value = Views();
        if (ui.SliderInt("Planes", &value, 2, 3)) { views = value; changed = true; }
        ui.Tooltip("2: front and side planes. 3: also a top plane (for objects seen from above).");
    }
    const int sizes[]{32, 64, 128, 256, 512, 1024, 2048};
    const char* sizeLabels[]{"32 px", "64 px", "128 px", "256 px", "512 px", "1024 px", "2048 px"};
    int sizeChoice = 2;
    for (int index = 0; index < 7; ++index) if (sizes[index] == ViewSize()) sizeChoice = index;
    if (ui.Combo("View size", &sizeChoice, sizeLabels, 7)) { viewSize = sizes[sizeChoice]; changed = true; }
    ui.Tooltip("Pixels per view. Size it to how large the object shows where the impostor takes over.");
    char summary[96];
    std::snprintf(summary, sizeof(summary), "%d views, atlas %d x %d px", ViewCount(), AtlasSize(), AtlasSize());
    ui.DisabledLabel(summary);

    changed |= ui.Checkbox("Include children", &includeChildren);
    ui.Tooltip("Bake the children's Mesh + Material parts too, in this object's frame (a tree prefab's root).");
    changed |= ui.Checkbox("Foliage shading", &foliageShading);
    ui.Tooltip("Tree shading: darker deep inside and low down, normals rounded toward the centre, leaf "
        "translucency. Off for solid props.");
    changed |= ui.Checkbox("Sun shading", &sunShading);
    ui.Tooltip("Bakes the object's shadow on itself for every sun direction (a third atlas, about half as much "
        "texture memory again). Off: the same fixed shading whatever the sun.");
    if (sunShading)
    {
        changed |= ui.SliderInt("Sun directions", &sunDirections, 8, 128);
        ui.Tooltip("Directions tested while baking. More: a smoother result and a longer bake, the same texture size.");
    }
    if (foliageShading && !sunShading)
    {
        changed |= ui.SliderFloat("Occlusion floor", &occlusionFloor, 0.f, 1.f);
        ui.Tooltip("Brightness kept deep inside the crown. Higher: flatter, brighter far crowns.");
    }
    changed |= ui.SliderFloat("New material tint", &tint, .5f, 1.5f);
    ui.Tooltip("Base colour of a newly written impostor material; an existing one keeps its own (edit it in the "
        "material). Trees use 0.92: their views bake brighter than the LOD1 they replace.");
    char text[260];
    std::snprintf(text, sizeof(text), "%s", name.c_str());
    if (ui.InputText("Name", text, sizeof(text))) { name = text; changed = true; }
    ui.Tooltip("File name base of the baked files; empty uses the object's name.");
    std::snprintf(text, sizeof(text), "%s", outputFolder.c_str());
    if (ui.InputText("Output folder", text, sizeof(text))) { outputFolder = text; changed = true; }
    ui.Tooltip("Folder for the baked Meshes/, Materials/ and Textures/ (under Assets).");
    std::snprintf(text, sizeof(text), "%s", prefabOutput.c_str());
    if (ui.InputText("Impostor prefab", text, sizeof(text))) { prefabOutput = text; changed = true; }
    ui.Tooltip("The prefab the bake writes for placement systems (terrain far blocks draw it past the layer's "
        "impostor distance). Empty: <Output folder>/Prefabs/<Name>_Impostor.prefab.");
    changed |= ui.Checkbox("Show", &show);
    ui.Tooltip("Draw the baked impostor: as a single-part object's next detail level after the Mesh's own "
        "levels (past that level's Mesh distance), and in placement systems for a prefab carrying it.");
    if (changed) MarkConfigurationDirty();

    ui.Separator();
    if (const std::string missing = MissingRequirement(); !missing.empty())
    {
        ui.ColoredLabel(missing.c_str(), Engine::Core::InspectorColor{1.f, .75f, .3f, 1.f});
        return changed;
    }
    const auto* mesh = Owner->GetComponent<Mesh>();
    char parts[96];
    std::snprintf(parts, sizeof(parts), "%zu part%s", Parts().size(), Parts().size() == 1 ? "" : "s");
    ui.DisabledLabel(parts);
    if (!IsBaked())
    {
        ui.DisabledLabel("Not baked yet: Tools > Bake impostors.");
        return changed;
    }
    if (!DrawsItself())
        std::snprintf(text, sizeof(text), "Baked; drawn by placement systems (impostor prefab), not by this object.");
    else if (m_installedLevel > 0)
    {
        const float distance = m_installedLevel == 1 ? mesh->gpuLod1Distance : mesh->gpuLod2Distance;
        std::snprintf(text, sizeof(text), "Baked; draws as LOD %d past %.0f m (Mesh > LOD %d distance).",
            m_installedLevel, distance, m_installedLevel);
    }
    else
        std::snprintf(text, sizeof(text), "%s", show ? "Baked; installs as a detail level once the mesh is ready."
            : "Baked; not drawn (Show is off).");
    ui.DisabledLabel(text);
    ui.Tooltip(MeshAsset().c_str());
    return changed;
}
}
