#include "Core/Rendering/Sprites/SortingLayers.h"

#include "Core/Inspection/IInspectorUi.h"

#include <atomic>

namespace Engine::Rendering
{
SortingLayers& SortingLayers::Get()
{
    static SortingLayers instance;
    return instance;
}

void SortingLayers::Configure(std::vector<Engine::Model::SortingLayer> layers)
{
    std::atomic_store(&m_layers,
        std::shared_ptr<const std::vector<Engine::Model::SortingLayer>>(
            std::make_shared<const std::vector<Engine::Model::SortingLayer>>(std::move(layers))));
}

std::shared_ptr<const std::vector<Engine::Model::SortingLayer>> SortingLayers::GetLayers() const
{
    return std::atomic_load(&m_layers);
}

bool DrawSortingLayerField(Engine::Core::IInspectorUi& ui, std::string& name, int& number)
{
    const auto layers = SortingLayers::Get().GetLayers();
    std::vector<std::string> labels{ "Number" };
    int selected = 0;
    for (size_t index = 0; index < layers->size(); ++index)
    {
        const auto& layer = (*layers)[index];
        labels.push_back(layer.name + " (" + std::to_string(layer.order) + ")");
        if (layer.name == name) selected = static_cast<int>(index) + 1;
    }
    if (!name.empty() && selected == 0) labels.push_back(name + " (missing)"), selected = static_cast<int>(labels.size()) - 1;
    std::vector<const char*> items;
    for (const auto& label : labels) items.push_back(label.c_str());
    bool changed = false;
    if (ui.Combo("Sorting Layer", &selected, items.data(), static_cast<int>(items.size())))
    {
        if (selected == 0) name.clear();
        else if (static_cast<size_t>(selected) <= layers->size())
        {
            name = (*layers)[size_t(selected) - 1].name;
            number = (*layers)[size_t(selected) - 1].order;
        }
        changed = true;
    }
    if (ui.IsItemHovered())
        ui.Tooltip("Above 0: in front of the scene; 0: among the meshes by depth; below 0: behind. Named layers are "
            "in Preferences > Layers.");
    if (name.empty()) changed = ui.SliderInt("Sorting Order", &number, -1000, 1000) || changed;
    return changed;
}

int SortingLayers::Resolve(const std::string& name, int fallback) const
{
    if (name.empty()) return fallback;
    const auto layers = GetLayers();
    for (const auto& layer : *layers)
        if (layer.name == name) return layer.order;
    return fallback;
}
}
