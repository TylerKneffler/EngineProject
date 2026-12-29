#include "Editor/Core/EditorExtensions.h"

#include "Editor/Core/CreateObjectPresets.h"
#include "Editor/Core/Importers/ImportExtensions.h"
#include "Editor/Core/View/Views/Scene/SceneControlRigTool.h"
#include "Editor/Core/View/Views/Scene/SceneWarpTool.h"

#include <utility>

namespace Engine::Editor
{
namespace
{
struct Registry
{
    std::vector<EditorExtensions::SceneToolFactory> tools;
    std::vector<CreateObjectItem> createItems = BuiltInCreateItems();
    std::vector<std::unique_ptr<IPathJoints>> pathJoints;
};
Registry& GetRegistry()
{
    static Registry registry;
    return registry;
}
}

void EditorExtensions::RegisterSceneTool(SceneToolFactory factory)
{
    if (factory) GetRegistry().tools.push_back(std::move(factory));
}

void EditorExtensions::RegisterCreateItem(CreateObjectItem item)
{
    if (item.create) GetRegistry().createItems.push_back(std::move(item));
}

void EditorExtensions::RegisterPathJoints(std::unique_ptr<IPathJoints> joints)
{
    if (joints) GetRegistry().pathJoints.push_back(std::move(joints));
}

std::vector<std::unique_ptr<ISceneObjectTool>> EditorExtensions::CreateSceneTools()
{
    ImportExtensions::EnsureRegistered();
    std::vector<std::unique_ptr<ISceneObjectTool>> tools;
    for (const auto& factory : GetRegistry().tools)
        if (auto tool = factory()) tools.push_back(std::move(tool));
    tools.push_back(std::make_unique<SceneWarpTool>());
    tools.push_back(std::make_unique<SceneControlRigTool>());
    return tools;
}

const std::vector<CreateObjectItem>& EditorExtensions::CreateItems()
{
    ImportExtensions::EnsureRegistered();
    return GetRegistry().createItems;
}

const IPathJoints* EditorExtensions::FindPathJoints(const SplinePath& path)
{
    ImportExtensions::EnsureRegistered();
    for (const auto& joints : GetRegistry().pathJoints)
        if (joints->Handles(path)) return joints.get();
    return nullptr;
}
}
