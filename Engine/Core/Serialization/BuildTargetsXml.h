#pragma once

#include "Core/Model/Settings/BuildTargets.h"
#include <pugixml.hpp>
#include <string>
#include <vector>

// The <BuildTargets> element of a project file.
namespace Engine::Serialization
{
// Renderers as "DirectX12;Vulkan".
std::string JoinRenderers(const std::vector<std::string>& renderers);
std::vector<std::string> SplitRenderers(const std::string& text);

// Reads the element over the targets. Targets it does not name stay as they are;
// unknown ones are left out.
void ReadBuildTargets(const pugi::xml_node& element, std::vector<Engine::Model::BuildTargetSettings>& targets);
// Writes the element into a property group, replacing the one that is there.
void WriteBuildTargets(pugi::xml_node group, const std::vector<Engine::Model::BuildTargetSettings>& targets);
}
