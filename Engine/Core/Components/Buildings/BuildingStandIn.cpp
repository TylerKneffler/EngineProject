#include "Core/Components/Buildings/BuildingStandIn.h"

#include "Core/Inspection/IInspectorUi.h"

#include <algorithm>

namespace Engine::Components
{
const char* const* BuildingStandInModeLabels()
{
    static const char* const labels[BuildingStandInModeCount] = {
        "Auto (by distance)", "Parts", "Far level 0", "Far level 1", "Far level 2", "Facade shell"};
    return labels;
}

BuildingStandIn::BuildingStandIn()
{
    SetTypeName(COMPONENT_TYPE_NAME(BuildingStandIn));
    singlecomponent = true;
    RegisterField("mode", mode, "Stand-in");
    RegisterFieldTooltip("mode", "What the buildings under this object draw while running, whatever their "
        "distance: -1 by distance, 0 their parts, 1-3 far level 0-2, 4 the facade shell.");
}

bool BuildingStandIn::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    int selected = std::clamp(mode, int(StandInAuto), int(StandInShell)) + 1;
    const bool changed = ui.Combo("Draw as", &selected, BuildingStandInModeLabels(), BuildingStandInModeCount);
    ui.Tooltip("What the buildings under this object draw while running, whatever their distance. "
        "Far Buildings' standInMode, when not Auto, wins for the whole scene.");
    if (!changed) return false;
    mode = selected - 1;
    MarkConfigurationDirty();
    return true;
}
}
