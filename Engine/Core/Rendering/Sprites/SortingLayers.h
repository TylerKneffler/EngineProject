#pragma once

#include "Core/Model/Settings/ProjectLayers.h"
#include <memory>
#include <string>
#include <vector>

namespace Engine::Core { class IInspectorUi; }

namespace Engine::Rendering
{
// The Sorting Layer control of sprite and tilemap inspectors: a named layer, or Number for the
// number itself. A chosen name also sets the number to its order. True when either changed.
bool DrawSortingLayerField(Engine::Core::IInspectorUi& ui, std::string& name, int& number);

// The project's named sorting layers (ProjectSettings::sortingLayers), for the renderer, picking
// and inspectors. The editor and the game configure it when the project settings load or change.
class SortingLayers
{
public:
    static SortingLayers& Get();
    void Configure(std::vector<Engine::Model::SortingLayer> layers);
    std::shared_ptr<const std::vector<Engine::Model::SortingLayer>> GetLayers() const;
    // The named layer's order; `fallback` (the component's number) for no name or an unknown one.
    int Resolve(const std::string& name, int fallback) const;

private:
    std::shared_ptr<const std::vector<Engine::Model::SortingLayer>> m_layers =
        std::make_shared<const std::vector<Engine::Model::SortingLayer>>(Engine::Model::DefaultSortingLayers());
};
}
