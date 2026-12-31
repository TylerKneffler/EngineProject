#include "pch.h"
#include "Core/Serialization/BuildTargetsXml.h"

namespace Engine::Serialization
{
std::string JoinRenderers(const std::vector<std::string>& renderers)
{
    std::string text;
    for (const auto& renderer : renderers) text += (text.empty() ? "" : ";") + renderer;
    return text;
}

std::vector<std::string> SplitRenderers(const std::string& text)
{
    std::vector<std::string> renderers;
    std::string word;
    for (const char character : text + ";")
    {
        if (character != ';' && character != ',' && character != ' ') { word += character; continue; }
        if (!word.empty()) renderers.push_back(word);
        word.clear();
    }
    return renderers;
}

void ReadBuildTargets(const pugi::xml_node& element, std::vector<Engine::Model::BuildTargetSettings>& targets)
{
    for (const auto node : element.children("Target"))
    {
        auto* target = Engine::Model::FindBuildTarget(targets, node.attribute("Name").as_string());
        if (!target) continue;
        if (const auto renderers = node.attribute("Renderers")) target->renderers = SplitRenderers(renderers.as_string());
        const std::string profile = node.attribute("GraphicsProfile").as_string();
        for (const auto& [value, name] : Engine::Model::BuildTargetProfiles())
            if (name == profile) target->graphicsProfile = value;
        if (const auto window = node.attribute("Window")) target->window = window.as_string();
        target->appId = node.attribute("AppId").as_string();
        target->orientation = node.attribute("Orientation").as_string();
        target->icon = node.attribute("Icon").as_string();
        target->Normalize();
    }
}

void WriteBuildTargets(pugi::xml_node group, const std::vector<Engine::Model::BuildTargetSettings>& targets)
{
    auto element = group.child("BuildTargets");
    if (!element) element = group.append_child("BuildTargets");
    element.remove_children();
    for (const auto& target : targets)
    {
        auto node = element.append_child("Target");
        node.append_attribute("Name").set_value(target.name.c_str());
        node.append_attribute("Renderers").set_value(JoinRenderers(target.renderers).c_str());
        for (const auto& [value, name] : Engine::Model::BuildTargetProfiles())
            if (value == target.graphicsProfile) node.append_attribute("GraphicsProfile").set_value(name.c_str());
        node.append_attribute("Window").set_value(target.window.c_str());
        const auto* info = Engine::Model::FindBuildTargetInfo(target.name);
        if (!info) continue;
        if (info->HasAppId()) node.append_attribute("AppId").set_value(target.appId.c_str());
        if (info->IsPhone()) node.append_attribute("Orientation").set_value(target.orientation.c_str());
        if (info->HasIcon()) node.append_attribute("Icon").set_value(target.icon.c_str());
    }
}
}
