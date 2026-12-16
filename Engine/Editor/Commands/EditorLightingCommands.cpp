#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/Components/Lighting/LightProbe.h"
#include "Core/Components/Lighting/ReflectionProbe.h"
#include "Core/Rendering/Lighting/BakedLightingData.h"
#include "Core/Rendering/RenderSystem.h"
#include "Core/Rendering/SceneRenderer.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/GameBuildManager.h"
#include "Editor/State/EditorState.h"

namespace Engine::Editor
{
using namespace Engine::Commands;

namespace
{
// Baking acts on the main scene in edit mode, like the Rendering menu. Empty
// when it can start.
std::string WhyNot(const EditorCommandContext& context)
{
    const PlayState play = context.build.GetPlayState();
    if (play == PlayState::Playing || play == PlayState::Paused) return "Stop Play mode first: 'engine play stop'.";
    if (context.state.IsSceneLoadPending()) return "A scene is still loading. 'engine wait' waits for it.";
    if (!context.state.GetScene()) return "No scene is open.";
    if (context.state.IsBakeJobRunning() || context.state.IsBakingReflectionProbes())
        return "A bake is already running. 'engine job wait' waits for it, 'engine job cancel' stops it.";
    return {};
}

CommandOutcome Bake(EditorCommandContext& context, const CommandArguments& arguments)
{
    if (const std::string problem = WhyNot(context); !problem.empty()) return CommandResult::Failure(problem);
    context.state.BakeLighting();
    return SaveAfter(context, context.jobs.Follow("lighting.bake"), arguments.Flag("save"));
}

CommandOutcome BakeProbes(EditorCommandContext& context, const CommandArguments& arguments)
{
    if (const std::string problem = WhyNot(context); !problem.empty()) return CommandResult::Failure(problem);
    context.state.BakeReflectionProbes();
    return SaveAfter(context, context.jobs.Follow("lighting.probes"), arguments.Flag("save"));
}

CommandOutcome Clear(EditorCommandContext& context, const CommandArguments& arguments)
{
    if (const std::string problem = WhyNot(context); !problem.empty()) return CommandResult::Failure(problem);
    context.state.ClearBakedLighting();
    return SaveAfter(context, FinishEdit(context, "Cleared the baked lighting."), arguments.Flag("save"));
}

CommandOutcome Status(EditorCommandContext& context, const CommandArguments&)
{
    auto* scene = context.state.GetScene();
    if (!scene) return CommandResult::Failure("No scene is open.");
    int baked = 0, probes = 0, bakedProbes = 0, reflections = 0, bakedReflections = 0;
    for (const auto& object : scene->GetObjects())
    {
        if (!object) continue;
        if (const auto* data = object->GetComponent<Engine::Rendering::BakedLightingData>()) baked += data->valid;
        if (const auto* probe = object->GetComponent<Engine::Components::LightProbe>()) { ++probes; bakedProbes += probe->valid; }
        if (const auto* group = object->GetComponent<Engine::Components::LightProbeGroup>()) { ++probes; bakedProbes += group->valid; }
        if (const auto* probe = object->GetComponent<Engine::Components::ReflectionProbe>()) { ++reflections; bakedReflections += !probe->cubemap.empty(); }
    }
    const std::string last = Engine::Rendering::RenderSystem::For(*scene).GetLightingBakeStatus();
    JsonValue data = JsonValue::MakeObject();
    data.Set("baking", JsonValue(context.state.IsBakeJobRunning() || context.state.IsBakingReflectionProbes()));
    data.Set("bakedObjects", JsonValue(baked));
    data.Set("lightProbes", JsonValue(probes));
    data.Set("bakedLightProbes", JsonValue(bakedProbes));
    data.Set("reflectionProbes", JsonValue(reflections));
    data.Set("bakedReflectionProbes", JsonValue(bakedReflections));
    data.Set("status", JsonValue(last));
    return CommandResult::Success(Counted(static_cast<size_t>(baked), "object") + " with baked lighting; light probes " +
        std::to_string(bakedProbes) + " of " + std::to_string(probes) + " baked, reflection probes " +
        std::to_string(bakedReflections) + " of " + std::to_string(reflections) + (last.empty() ? "" : "\n" + last), std::move(data));
}
}

void WatchLightingJobs(EditorCommandContext& context)
{
    EditorState& state = context.state;
    context.jobs.Watch({ "lighting.bake", "Bake lighting", [&state] { return state.IsBakeJobRunning(); },
        [&state]
        {
            const auto& last = state.GetLastBake();
            return last.succeeded ? CommandResult::Success(last.message) : CommandResult::Failure(last.message);
        },
        [&state] { return state.GetBakeJobProgress(); }, {}, [&state] { state.CancelBakeJob(); } });
    context.jobs.Watch({ "lighting.probes", "Bake reflection probes", [&state] { return state.IsBakingReflectionProbes(); },
        [&state]
        {
            const auto& baker = state.GetReflectionProbeBaker();
            return baker.Succeeded() ? CommandResult::Success(baker.Status()) : CommandResult::Failure(baker.Status());
        },
        [&state] { return state.GetReflectionProbeBaker().Progress(); }, {},
        // Called while it runs: the menu item stops it then.
        [&state] { if (state.IsBakingReflectionProbes()) state.BakeReflectionProbes(); } });
}

void RegisterLightingCommands()
{
    const CommandArgument save{ "save", ArgumentType::Boolean, "save the scene afterwards; a one-command headless run needs it" };
    Command command;
    command.name = "lighting.bake";
    command.help = "Bakes lightmaps and light probes, with the project's baked lighting settings.";
    command.arguments = { save };
    command.examples = { "lighting bake", "--headless=Assets/Scenes/room.scene lighting bake --save" };
    command.changesData = true;
    RegisterEditorCommand(command, Bake);

    command = {};
    command.name = "lighting.probes";
    command.help = "Captures the scene's reflection probes.";
    command.arguments = { save };
    command.changesData = command.needsWindow = true;
    RegisterEditorCommand(command, BakeProbes);

    command = {};
    command.name = "lighting.clear";
    command.help = "Removes the baked lighting from the scene.";
    command.arguments = { save };
    command.changesData = true;
    RegisterEditorCommand(command, Clear);

    command = {};
    command.name = "lighting.status";
    command.help = "What is baked, and how the last bake ended.";
    RegisterEditorCommand(command, Status);
}
}
