#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Editor/Commands/EditorCommandText.h"
#include "Editor/State/EditorState.h"
#include "Editor/Tools/AssetBake.h"
#include "Editor/Tools/Bake/BakeContext.h"
#include "Editor/Tools/ImpostorBakeList.h"
#include "Editor/Tools/TreeToolsWindow.h"

#include <algorithm>
#include <filesystem>

// `impostor` (Tools > Bake impostors) and `foliage` (Tools > Tree tools): the
// editor's bakes of assets, which Tools/AssetBake.h runs.
namespace Engine::Editor
{
using namespace Engine::Commands;
namespace fs = std::filesystem;

namespace
{
CommandOutcome ListImpostors(EditorCommandContext& context, const CommandArguments&)
{
    std::vector<ImpostorTree> trees;
    std::vector<ImpostorObject> objects;
    std::string note, text;
    ScanImpostors(context.state, trees, objects, note);
    JsonValue list = JsonValue::MakeArray();
    const auto add = [&](const char* kind, const std::string& name, bool baked, const std::string& problem)
    {
        JsonValue item = JsonValue::MakeObject();
        item.Set("kind", JsonValue(kind));
        item.Set("name", JsonValue(name));
        item.Set("baked", JsonValue(baked));
        item.Set("problem", JsonValue(problem));
        list.Push(std::move(item));
        text += std::string(kind) + "  " + name + (!problem.empty() ? "  cannot bake: " + problem : baked ? "  baked" : "  not baked") + "\n";
    };
    for (const auto& object : objects) add("object", object.objectName, object.baked, object.problem);
    for (const auto& tree : trees) add("prefab", tree.asset, tree.hasImpostor, tree.hasComponent ? "" : "no Impostor component with Bake on");
    JsonValue data = JsonValue::MakeObject();
    data.Set("impostors", std::move(list));
    return CommandResult::Success(text.empty() ? (note.empty() ? "No impostors here." : note) : text, std::move(data));
}

// The prefabs of these files and folders, "Assets/..." as scenes refer to them.
bool ReadPrefabs(const EditorCommandContext& context, const CommandArguments& arguments, const std::vector<std::string>& names,
    std::vector<std::string>& prefabs, std::string& error)
{
    std::vector<std::string> sources;
    for (const auto& name : names)
    {
        // "Assets/..." also names what only the engine has.
        const std::string path = name.rfind("Assets", 0) == 0 ? name : ResolveAsset(context, name, arguments.callerDirectory, error);
        if (path.empty()) return false;
        sources.push_back(AssetReference(context, path));
    }
    try { prefabs = Bake::FindPrefabs(sources); }
    catch (const std::exception& failure) { error = failure.what(); return false; }
    if (prefabs.empty()) error = "There are no prefabs in " + Joined(sources) + ".";
    return !prefabs.empty();
}

CommandOutcome BakeImpostors(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::vector<ImpostorTree> trees;
    std::vector<ImpostorObject> objects;
    std::string note, error;
    ScanImpostors(context.state, trees, objects, note);
    const auto names = arguments.Strings("names");
    const bool missing = arguments.Flag("missing");
    if (names.empty() && !missing)
        return CommandResult::Failure("Name objects, prefabs or folders of prefabs, or add --missing for all that are not baked. 'engine impostor list' shows them.", UsageError);
    std::vector<std::string> prefabs, files;
    std::vector<Bake::ImpostorJob> jobs;
    const auto wanted = [&](const std::string& name) { return std::find(names.begin(), names.end(), name) != names.end(); };
    for (const auto& object : objects)
    {
        if (wanted(object.objectName) && !object.problem.empty())
            return CommandResult::Failure(object.objectName + " cannot be baked: " + object.problem);
        if (object.problem.empty() && (wanted(object.objectName) || (missing && !object.baked))) jobs.push_back(object.job);
    }
    if (missing)
        for (const auto& tree : trees) if (tree.hasComponent && !tree.hasImpostor) prefabs.push_back(tree.asset);
    for (const auto& name : names)
    {
        if (std::any_of(objects.begin(), objects.end(), [&](const ImpostorObject& object) { return object.objectName == name; })) continue;
        if (name.find_first_of("/\\.") == std::string::npos)
            return CommandResult::Failure("No object '" + name + "' with an Impostor component (Bake on).");
        files.assign(1, name);
        std::vector<std::string> found;
        if (!ReadPrefabs(context, arguments, files, found, error)) return CommandResult::Failure(error);
        for (const auto& prefab : found)
        {
            // A folder's prefabs without an Impostor are left out.
            Engine::Components::Impostor settings;
            const bool has = Engine::Components::Impostor::ReadPrefabImpostor(prefab, settings) && settings.bake;
            const bool named = Lower(fs::path(name).extension().string()) == ".prefab";
            if ((named || (has && !(missing && Bake::Context::Exists(settings.PrefabAsset())))) &&
                std::find(prefabs.begin(), prefabs.end(), prefab) == prefabs.end()) prefabs.push_back(prefab);
        }
    }
    if (prefabs.empty() && jobs.empty())
        return missing ? CommandResult::Success("All impostors are baked.")
            : CommandResult::Failure("No prefab there has an Impostor component (Bake on) on its root.");
    if (!StartImpostorBake(context.state, std::move(prefabs), std::move(jobs), error)) return CommandResult::Failure(error);
    return context.jobs.Follow("asset.bake");
}

CommandOutcome RunTreeTool(EditorCommandContext& context, const CommandArguments& arguments, TreeTool tool)
{
    TreeToolSettings settings;
    std::string error;
    if (!ReadPrefabs(context, arguments, arguments.Strings("prefabs"), settings.prefabs, error)) return CommandResult::Failure(error);
    const bool dryRun = arguments.Flag("dry-run");
    settings.lighting.dryRun = settings.coverage.dryRun = settings.cards.dryRun = dryRun;
    settings.lighting.crownBend = float(arguments.Number("bend", settings.lighting.crownBend));
    settings.lighting.lobeSize = float(arguments.Number("lobe-size", settings.lighting.lobeSize));
    settings.lighting.maximumLobes = arguments.Integer("lobes", settings.lighting.maximumLobes);
    settings.lighting.minimumOcclusion = float(arguments.Number("occlusion", settings.lighting.minimumOcclusion));
    settings.crownTable = arguments.String("table", settings.crownTable);
    settings.coverage.tolerance = float(arguments.Number("tolerance", settings.coverage.tolerance * 100.f)) / 100.f;
    settings.cards.farLevel = arguments.Flag("far");
    settings.cards.farWithoutNear = arguments.Flag("far-without-near");
    settings.cards.farPatches = arguments.Integer("patches", settings.cards.farPatches);
    settings.cards.atlasSize = arguments.Integer("atlas", settings.cards.atlasSize);
    settings.cards.minimumVertices = arguments.Integer("min-vertices", settings.cards.minimumVertices);
    if (arguments.Has("preview")) settings.cards.previewFolder = context.ResolvePath(arguments.String("preview"), arguments.callerDirectory);
    if (!StartTreeTool(context.state, tool, settings, error)) return CommandResult::Failure(error, UsageError);
    return context.jobs.Follow("asset.bake");
}

void RegisterTreeTool(const char* name, const char* help, TreeTool tool, std::vector<CommandArgument> options, std::vector<std::string> examples)
{
    Command command;
    command.name = name;
    command.help = help;
    command.arguments = { { "prefabs", ArgumentType::String, "prefabs, or folders of them", true, true, true } };
    command.arguments.insert(command.arguments.end(), options.begin(), options.end());
    command.examples = std::move(examples);
    command.changesData = true;
    RegisterEditorCommand(command, [tool](EditorCommandContext& context, const CommandArguments& arguments) { return RunTreeTool(context, arguments, tool); });
}
}

void WatchBakeJobs(EditorCommandContext& context)
{
    AssetBake& bake = context.state.GetAssetBake();
    context.jobs.Watch({ "asset.bake", "Bake assets", [&bake] { return bake.IsRunning(); },
        [&bake]
        {
            if (!bake.Succeeded()) return CommandResult::Failure(bake.GetLabel() + ": " + bake.GetMessage());
            JsonValue files = JsonValue::MakeArray();
            for (const auto& path : bake.GetWritten()) files.Push(JsonValue(path.generic_string()));
            JsonValue data = JsonValue::MakeObject();
            data.Set("written", std::move(files));
            return CommandResult::Success(bake.GetMessage() + " " + Counted(bake.GetWritten().size(), "file") + " written.", std::move(data));
        },
        [&bake] { return bake.Fraction(); }, [&bake] { return bake.GetLabel() + ": " + bake.Stage(); }, [&bake] { bake.Cancel(); } });
}

void RegisterBakeCommands()
{
    Command command;
    command.name = "impostor.list";
    command.help = "What has an Impostor in the open scene, and whether it is baked.";
    RegisterEditorCommand(command, ListImpostors);

    command = {};
    command.name = "impostor.bake";
    command.help = "Bakes impostors with their component's settings (Tools > Bake impostors).";
    command.arguments = {
        { "names", ArgumentType::String, "objects of the scene, prefabs, or folders of prefabs", false, true, true },
        { "missing", ArgumentType::Boolean, "only what is not baked yet; without names, all of that in the open scene" } };
    command.examples = { "impostor bake --missing", "impostor bake Assets/Prefabs/Trees/Oak.prefab", "--headless impostor bake Assets/Prefabs/Trees" };
    command.changesData = true;
    RegisterEditorCommand(command, BakeImpostors);

    const CommandArgument dryRun{ "dry-run", ArgumentType::Boolean, "only report; write nothing" };
    RegisterTreeTool("foliage.bake-lighting", "Bakes crown normals and canopy occlusion into the leaf meshes of trees and bushes.", TreeTool::Lighting,
        { { "bend", ArgumentType::Number, "how far normals turn from the leaf card's to the crown's, 0 to 1 (0.75)" },
          { "lobe-size", ArgumentType::Number, "metres of crown per lobe (4)" }, { "lobes", ArgumentType::Integer, "at most this many lobes (8)" },
          { "occlusion", ArgumentType::Number, "light kept deep inside, 0 to 1 (0.2)" }, dryRun },
        { "foliage bake-lighting Assets/Prefabs/Woodland/Oaks", "foliage bake-lighting Assets/Prefabs/Trees/Oak.prefab --dry-run" });
    RegisterTreeTool("foliage.measure-crowns", "Measures tree crowns into the table the far terrain draws its canopy from (TerrainManager.canopyCrownTable).", TreeTool::Crowns,
        { { "table", ArgumentType::String, "the table, in a folder above the prefabs (Assets/Prefabs/Woodland/tree_crowns.json)" } },
        { "foliage measure-crowns Assets/Prefabs/Woodland/Oaks Assets/Prefabs/Woodland/Conifers" });
    RegisterTreeTool("foliage.match-coverage", "Scales the leaf cards of LOD1 and LOD2 until they cover what LOD0 does.", TreeTool::Coverage,
        { { "tolerance", ArgumentType::Number, "percent a level may differ (0.5)" }, dryRun },
        { "foliage match-coverage Assets/Prefabs/Woodland/Oaks --dry-run" });
    RegisterTreeTool("foliage.bake-cards", "Bakes card crowns, the far mesh level of trees, and puts them into the prefabs.", TreeTool::Cards,
        { { "far", ArgumentType::Boolean, "the last level, which far blocks draw, instead of the near cards" },
          { "far-without-near", ArgumentType::Boolean, "with --far: also trees without near cards (conifers)" },
          { "patches", ArgumentType::Integer, "with --far: leaf patches, two cards each (6)" },
          { "atlas", ArgumentType::Integer, "pixels a side (1024 near, 256 far)" },
          { "min-vertices", ArgumentType::Integer, "trees whose last mesh is lighter need no near cards (1000)" },
          { "preview", ArgumentType::Path, "a folder for images of LOD0 beside the cards" }, dryRun },
        { "foliage bake-cards Assets/Prefabs/Woodland/Oaks", "foliage bake-cards Assets/Prefabs/Woodland/Conifers --far --far-without-near --dry-run --preview .local/cards" });
}
}
