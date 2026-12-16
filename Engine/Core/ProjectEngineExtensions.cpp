#include "Core/EngineExtensions.h"

namespace Engine
{
// A project adds runtime features by replacing this file in its Engine/
// overlay (<project>/Engine/Core/ProjectEngineExtensions.cpp) and registering
// them here:
//
//   Serialization::RegisterComponentType<Components::MyComponent>();
//   EngineExtensions::RegisterContentPreparer("My content", PrepareMyContent);
//   Components::TerrainCellContent::Register([](Components::TerrainManager& manager)
//       { return std::make_unique<MyCellContent>(manager); });
//   Components::TerrainGroundOverlay::Register(...), EngineExtensions::RegisterSceneSetting(...)
void RegisterProjectEngineExtensions()
{
}
}
