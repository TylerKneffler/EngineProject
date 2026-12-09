#pragma once

#include "Core/Components/Component.h"

namespace Engine::Components
{
// What the assembled buildings under this object draw, whatever their distance (building review,
// .md/building_impostor_plan.md): their own parts, or one of their far levels. Put it on a cell
// object (the parent of BuildingAssembly objects, as BuildingFarMeshes groups them) so rows of the
// same buildings can show each representation side by side. BuildingFarMeshes::standInMode, when
// not Auto, wins over it for the whole scene.
enum BuildingStandInMode : int
{
    StandInAuto = -1,    // by distance (BuildingFarMeshes nearDistance, levelDistance)
    StandInParts = 0,    // the building's own parts (kit modules, interior)
    StandInLevel0 = 1,   // far mesh level 0
    StandInLevel1 = 2,   // far mesh level 1
    StandInLevel2 = 3,   // far mesh level 2 (the distant cells' level)
    StandInShell = 4,    // the facade shell (BuildingFarMeshSettings::Shell; level 2 when not baked)
};
constexpr int BuildingStandInModeCount = 6;   // Auto .. Shell
// Inspector labels, Auto first (index = mode + 1).
const char* const* BuildingStandInModeLabels();

class BuildingStandIn final : public Engine::Core::Component
{
public:
    BuildingStandIn();

    int mode = StandInAuto;   // BuildingStandInMode

    bool RequiresUpdate() const override { return false; }
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;
};
}
