#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/Components/Light2D/Light2D.h"
#include "Core/Components/Light2D/ShadowCaster2D.h"
#include "Core/Components/Sprite/Sprite.h"
#include "Core/Components/Sprite/Tilemap.h"
#include "Core/Rendering/SceneRenderer/Passes/SceneRendererLights2D.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Editor/Commands/EditorCommandText.h"

#include <cstdio>

// `light2d status`: the 2D lights of the scene, its shadow casters and which sprites they light.
namespace Engine::Editor
{
using namespace Engine::Commands;

namespace
{
CommandOutcome Status(EditorCommandContext& context, const CommandArguments&)
{
    std::string error;
    Engine::Scene::Scene* scene = CommandScene(context, error);
    if (!scene) return CommandResult::Failure(error);
    Engine::Rendering::Light2DFrame frame;
    Engine::Rendering::Light2DFrame::Snapshot(*scene, frame);
    std::string text = "2D lighting: " + frame.Describe();
    if (!scene->IsMode2D()) text += "\n(the scene is not 2D: sprites draw unlit)";
    for (auto* light : scene->GetComponents<Engine::Components::Light2D>())
        if (light && light->Owner)
            text += "\n  light   " + light->Describe() + (light->Owner->IsEnabledInHierarchy() ? "" : " (disabled)");
    for (auto* caster : scene->GetComponents<Engine::Components::ShadowCaster2D>())
        if (caster && caster->Owner)
        {
            std::vector<glm::vec4> segments;
            caster->CollectSegments(segments);
            char line[256];
            std::snprintf(line, sizeof(line), "\n  caster  %s: %zu segments from %s%s", ObjectPath(*caster->Owner).c_str(),
                caster->SegmentCount(), caster->SourceName().c_str(), caster->selfShadows ? ", shadows itself" : "");
            text += line;
        }
    size_t lit = 0, unlit = 0, normals = 0;
    for (auto* sprite : scene->GetComponents<Engine::Components::Sprite>())
    {
        if (!sprite) continue;
        (sprite->lit ? lit : unlit)++;
        if (sprite->lit && !sprite->normalMap.empty()) ++normals;
    }
    for (auto* tilemap : scene->GetComponents<Engine::Components::Tilemap>())
        if (tilemap) (tilemap->lit ? lit : unlit)++;
    char line[160];
    std::snprintf(line, sizeof(line), "\n  sprites and tilemaps: %zu lit (%zu with normal maps), %zu unlit", lit, normals, unlit);
    text += line;
    if (frame.droppedLights || frame.droppedSegments)
    {
        std::snprintf(line, sizeof(line), "\n  over the limits: %u lights, %u segments left out", frame.droppedLights, frame.droppedSegments);
        text += line;
    }
    return CommandResult::Success(text);
}
}

void RegisterLight2DCommands()
{
    Command command;
    command.name = "light2d.status";
    command.help = "The scene's 2D lights (Light2D): ambient, each light, the ShadowCaster2D outlines (segments and where "
        "they come from) and how many sprites and tilemaps they light.";
    command.examples = { "light2d status" };
    RegisterEditorCommand(command, Status);
}
}
