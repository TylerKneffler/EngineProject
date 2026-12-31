#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"
#include "Editor/Commands/EditorCommandText.h"

#include "Core/Serialization/BuildTargetsXml.h"
#include "Editor/Core/View/Views/PreferencesView.h"
#include "Editor/Export/GameExporter.h"
#include "Editor/Export/LinuxSystem.h"
#include "Editor/State/EditorState.h"

// The build targets of Preferences > Build Targets. `export game --target`
// exports one (EditorExportCommands.cpp); their settings are
// project.BuildTargets.* of `settings get|set`.
namespace Engine::Editor
{
using namespace Engine::Commands;
namespace fs = std::filesystem;

namespace
{
std::string ProfileName(int profile)
{
    for (const auto& [value, name] : Engine::Model::BuildTargetProfiles()) if (value == profile) return name;
    return {};
}

CommandOutcome ListTargets(EditorCommandContext& context, const CommandArguments&)
{
    const auto settings = context.state.GetPreferences()->GetSettings();
    JsonValue list = JsonValue::MakeArray();
    std::string text;
    for (const auto& info : Engine::Model::BuildTargetTable())
    {
        const auto* target = Engine::Model::FindBuildTarget(settings.buildTargets, info.name);
        if (!target) continue;
        std::error_code ignored;
        const fs::path game = context.projectFile.empty() ? fs::path() : ExportedGame(context.projectFile, info.name);
        const bool exported = !game.empty() && fs::is_regular_file(game, ignored);
        const std::string renderers = Engine::Serialization::JoinRenderers(target->renderers);
        JsonValue item = JsonValue::MakeObject();
        item.Set("name", JsonValue(info.name));
        item.Set("ready", JsonValue(info.notReady.empty()));
        item.Set("reason", JsonValue(info.notReady));
        item.Set("renderers", JsonValue(renderers));
        item.Set("possibleRenderers", JsonValue(Engine::Serialization::JoinRenderers(info.renderers)));
        item.Set("graphicsProfile", JsonValue(ProfileName(target->graphicsProfile)));
        item.Set("window", JsonValue(target->window));
        if (info.HasAppId()) item.Set("appId", JsonValue(target->appId));
        if (info.IsPhone()) item.Set("orientation", JsonValue(target->orientation));
        if (info.HasIcon()) item.Set("icon", JsonValue(target->icon));
        item.Set("exported", JsonValue(exported ? game.generic_string() : std::string()));
        list.Push(std::move(item));
        text += info.name + "  " + renderers + "  (of " + Engine::Serialization::JoinRenderers(info.renderers) + ")  profile " +
            ProfileName(target->graphicsProfile) + "  window " + target->window + (target->appId.empty() ? "" : "  app id " + target->appId) +
            (info.IsPhone() ? "  " + target->orientation : "") + (target->icon.empty() ? "" : "  icon " + target->icon) + (info.notReady.empty() ? "" : "  not ready: " + info.notReady) +
            (exported ? "  exported: " + game.string() : "") + "\n";
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("targets", std::move(list));
    return CommandResult::Success(text + "'engine export game --target <name>' exports one; "
        "'engine settings set project.BuildTargets.<name>.Renderers \"Vulkan;DirectX12\"' chooses its renderers, the first tried first.",
        std::move(data));
}

CommandOutcome RunTarget(EditorCommandContext& context, const CommandArguments& arguments)
{
    if (context.projectFile.empty()) return CommandResult::Failure("The Engine Sandbox has no exported game; open a project.");
    const std::string target = arguments.String("name", "Windows");
    const std::string error = RunExportedGame(context.projectFile, target);
    if (!error.empty()) return CommandResult::Failure(error);
    return CommandResult::Success("Started " + ExportedGame(context.projectFile, target).string() + ".");
}

std::string NoLinux(const std::string& target)
{
    return "There is no Linux on this PC. Install one: 'wsl --install Ubuntu-24.04' in a terminal, then 'engine target setup " + target + "'.";
}

// Whether this PC can build for a target, without building.
CommandOutcome CheckTarget(EditorCommandContext& context, const CommandArguments& arguments)
{
    const std::string target = arguments.String("name", "Windows");
    if (const auto* info = Engine::Model::FindBuildTargetInfo(target); info && !info->notReady.empty()) return CommandResult::Failure(info->notReady);
    if (LinuxBuildScriptName(target).empty()) return CommandResult::Success(target + " is built with the tools that built this editor.");
    return context.jobs.Start("target.check", "Check the tools for " + target, [target](JobProgress&)
    {
        const LinuxSystem system = FindLinuxSystem(target);
        if (system.name.empty()) return CommandResult::Failure(NoLinux(target));
        if (!system.missing.empty()) return CommandResult::Failure(system.name + ": " + system.missing + ". 'engine target setup " + target + "' installs it.");
        JsonValue data = JsonValue::MakeObject();
        data.Set("system", JsonValue(system.name));
        return CommandResult::Success("Games for " + target + " are built in " + system.name + " (WSL2). ENGINE_LINUX_DISTRO names another one.", std::move(data));
    });
}

CommandOutcome SetUpTarget(EditorCommandContext& context, const CommandArguments& arguments)
{
    const std::string target = arguments.String("name");
    if (LinuxBuildScriptName(target).empty()) return CommandResult::Failure("Nothing is installed for " + target + " by this command.", UsageError);
    const bool emulator = arguments.Flag("emulator");
    if (emulator && target != "Android") return CommandResult::Failure("Only Android has an emulator.", UsageError);
    return context.jobs.Start("target.setup", "Install the build tools for " + target, [target, emulator, yes = arguments.Flag("yes")](JobProgress& progress)
    {
        const LinuxSystem system = FindLinuxSystem(target);
        if (system.name.empty()) return CommandResult::Failure(NoLinux(target));
        if (emulator)
        {
            if (!system.missing.empty()) return CommandResult::Failure(system.name + ": " + system.missing + ". 'engine target setup Android' first.");
            if (!yes) return CommandResult::Failure("Downloads Google's emulator and a phone's system for it into " + system.name + " (5 GB). Add --yes.", UsageError);
            progress.ReportStage("Downloading the emulator");
            const auto [done, said] = SetUpLinuxSystem(system, target, progress.CancelFlag(), "--setup-emulator");
            if (!done) return CommandResult::Failure(system.name + ": " + said);
            return CommandResult::Success("The emulator is there. 'engine target run Android' starts the exported game in it.");
        }
        if (system.missing.empty()) return CommandResult::Success(system.name + " has everything.");
        if (!yes)
            return CommandResult::Failure("Installs compilers and libraries in " + system.name + " with its package manager (" + system.missing + "). " +
                (target == "Android" ? "Downloads Google's Android SDK and NDK (3 GB); using them means accepting their licence, https://developer.android.com/studio/terms. " : "") +
                "Add --yes.", UsageError);
        progress.ReportStage("Installing in " + system.name);
        const auto [done, said] = SetUpLinuxSystem(system, target, progress.CancelFlag());
        const LinuxSystem after = FindLinuxSystem(target);
        if (!done || !after.missing.empty()) return CommandResult::Failure(system.name + ": " + (done ? after.missing : said));
        return CommandResult::Success(system.name + " can build now.");
    });
}
}

std::vector<std::string> BuildTargetNames()
{
    std::vector<std::string> names;
    for (const auto& info : Engine::Model::BuildTargetTable()) names.push_back(info.name);
    return names;
}

void RegisterTargetCommands()
{
    Command command;
    command.name = "target.list";
    command.help = "The systems the game can be exported for, with their renderers, graphics profile and exported game.";
    command.examples = { "target list" };
    RegisterEditorCommand(command, ListTargets);

    command = {};
    command.name = "target.run";
    command.help = "Starts the exported game of a build target; Web: in the default browser, served by this editor until it closes; "
        "Android: on the connected phone, or in the emulator (target setup Android --emulator).";
    command.arguments = { { "name", ArgumentType::String, "the build target (default: Windows)", false, true, false, BuildTargetNames() } };
    command.examples = { "target run Windows", "target run Linux", "target run Web", "target run Android" };
    RegisterEditorCommand(command, RunTarget);

    command = {};
    command.name = "target.check";
    command.help = "Says whether this PC has the tools to build for a target.";
    command.arguments = { { "name", ArgumentType::String, "the build target (default: Windows)", false, true, false, BuildTargetNames() } };
    command.examples = { "target check Linux" };
    RegisterEditorCommand(command, CheckTarget);

    command = {};
    command.name = "target.setup";
    command.help = "Installs what is missing to build for a target. Linux, Web and Android: compilers and libraries inside WSL2.";
    command.arguments = { { "name", ArgumentType::String, "the build target", true, true, false, BuildTargetNames() },
        { "emulator", ArgumentType::Boolean, "Android: the emulator and a phone's system for it" } };
    command.examples = { "target setup Linux --yes", "target setup Web --yes", "target setup Android --yes", "target setup Android --emulator --yes" };
    command.changesData = true;
    RegisterEditorCommand(command, SetUpTarget);
}
}
