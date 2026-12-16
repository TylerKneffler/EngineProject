#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Commands/LandscapeCommandOptions.h"
#include "Editor/State/EditorState.h"
#include "Editor/Tools/AssetGeneratorRunner.h"
#include "Editor/Tools/ImpostorBakeList.h"
#include "Editor/Tools/TerrainRegeneration.h"
#include "Editor/Tools/ToolProcess.h"
#include "Editor/Tools/WrittenAssets.h"

#include <algorithm>
#include <fstream>

namespace Engine::Editor
{
using namespace Engine::Commands;
namespace fs = std::filesystem;
using LogLevel = ProjectCommandContext::LogLevel;

namespace
{
// The programs of the engine's build that make assets, beside the Python
// scripts in tools/. They run as processes of their own: TextureCook cannot
// share a binary with the engine, and ShaderPrecompile changes its folder.
struct Program { const char* name; const char* executable; const char* summary; };
constexpr Program Programs[]{
    { "texture-cook", "TextureCook", "Cooks textures to KTX2 with mips made for their use." },
    { "prop-cook", "PropCook", "Makes .mesh LOD chains and prefabs from FBX and OBJ props." },
    { "shader-precompile", "ShaderPrecompile", "Fills the shader cache ahead of the next launch (--list shows what it would compile)." } };

struct Tool
{
    std::string name, summary;
    fs::path file;
    bool python = false;
};

// Beside this editor, or in the engine's build when this is a project's.
fs::path FindProgram(const fs::path& engineRoot, const std::string& executable)
{
    wchar_t self[MAX_PATH]{};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::error_code ignored;
    for (const fs::path& folder : { fs::path(self).parent_path(), engineRoot / "build" / "RelWithDebInfo", engineRoot / "build" / "Release" })
        if (const fs::path file = folder / (executable + ".exe"); fs::exists(file, ignored)) return file;
    return {};
}

std::vector<Tool> FindTools(AssetGeneratorRunner& runner)
{
    std::vector<Tool> tools;
    for (const auto& program : Programs)
        tools.push_back({ program.name, program.summary, FindProgram(runner.EngineRoot(), program.executable) });
    for (const auto& generator : runner.Generators())
        tools.push_back({ generator.script.stem().string(), generator.summary, generator.script, true });
    return tools;
}

// What a tool prints on its thread, for the Console on the main one.
struct Output
{
    std::mutex mutex;
    std::vector<std::string> lines;
    std::vector<fs::path> written;      // read once the job has ended

    void Pass(ProjectCommandContext& context)
    {
        std::vector<std::string> fresh;
        {
            std::lock_guard lock(mutex);
            fresh.swap(lines);
        }
        for (const auto& line : fresh) context.Log(LogLevel::Build, "  " + line);
    }
};

// Runs a tool as a job. `assets` is the folder it writes to: what changed there
// is in the result, and an open editor reloads it.
CommandOutcome RunTool(ProjectCommandContext& context, const std::string& job, const std::string& label, const Tool& tool,
    const std::vector<std::wstring>& arguments, const fs::path& directory, const fs::path& assets)
{
    std::wstring tail;
    for (const auto& argument : arguments) tail += L" " + QuoteToolArgument(argument);
    const auto output = std::make_shared<Output>();
    context.Log(LogLevel::Build, "[Tools] " + label + " started");
    const CommandOutcome outcome = context.jobs.Start(job, label,
        [tool, tail, directory, assets, output](JobProgress& progress) -> CommandResult
        {
            const auto onLine = [&](const std::string& line)
            {
                progress.ReportStage(line);
                std::lock_guard lock(output->mutex);
                output->lines.push_back(line);
            };
            const auto begin = fs::file_time_type::clock::now();
            const std::wstring file = QuoteToolArgument(tool.file.wstring());
            int exitCode = 1;
            std::string error;
            // "python" on PATH, else the Windows "py" launcher. -u: unbuffered output.
            bool ran = RunToolProcess((tool.python ? L"python -u " + file : file) + tail, directory, progress.CancelFlag(), onLine, exitCode, error);
            if (!ran && tool.python && !progress.IsCancelled())
                ran = RunToolProcess(L"py -3 -u " + file + tail, directory, progress.CancelFlag(), onLine, exitCode, error);
            if (!ran) return CommandResult::Failure(tool.python ? error + " It needs Python (python or py on PATH) with numpy." : error);
            output->written = FilesWrittenSince(assets, begin);
            if (exitCode) return CommandResult::Failure("The tool ended with exit code " + std::to_string(exitCode) + "; the Console has its output.");
            JsonValue files = JsonValue::MakeArray();
            for (const auto& path : output->written) files.Push(JsonValue(path.generic_string()));
            JsonValue data = JsonValue::MakeObject();
            data.Set("written", std::move(files));
            return CommandResult::Success("Done: " + Counted(output->written.size(), "asset file") + " written.", std::move(data));
        });
    auto* editor = dynamic_cast<EditorCommandContext*>(&context);
    return CommandOutcome::Poll([&context, editor, outcome, output, assets]() -> std::optional<CommandResult>
    {
        auto result = outcome.poll();
        output->Pass(context);
        if (result && editor && !output->written.empty()) ReloadWrittenAssets(editor->state, output->written, assets, result->Ok());
        return result;
    });
}

CommandOutcome ListTools(ProjectCommandContext&, const CommandArguments&)
{
    AssetGeneratorRunner runner;
    JsonValue list = JsonValue::MakeArray();
    std::string text;
    for (const auto& tool : FindTools(runner))
    {
        JsonValue item = JsonValue::MakeObject();
        item.Set("name", JsonValue(tool.name));
        item.Set("summary", JsonValue(tool.summary));
        item.Set("file", JsonValue(tool.file.generic_string()));
        list.Push(std::move(item));
        text += tool.name + (tool.file.empty() ? "  (not built)" : "") + "  " + tool.summary + "\n";
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("tools", std::move(list));
    return CommandResult::Success(text + "'engine tool run <name> --args \"--help\"' shows a tool's own options.", std::move(data));
}

CommandOutcome Run(ProjectCommandContext& context, const CommandArguments& arguments)
{
    AssetGeneratorRunner runner;
    const auto tools = FindTools(runner);
    const std::string name = NormalizeCommandName(arguments.String("name"));
    const auto tool = std::find_if(tools.begin(), tools.end(),
        [&](const Tool& candidate) { return NormalizeCommandName(candidate.name) == name; });
    if (tool == tools.end()) return CommandResult::Failure("No tool '" + arguments.String("name") + "'. 'engine tool list' shows them.", UsageError);
    if (tool->file.empty())
        for (const auto& program : Programs)
            if (tool->name == program.name)
                return CommandResult::Failure(std::string(program.executable) + ".exe is not built: build the target " + program.executable + " in the engine.");
    std::vector<std::wstring> words;
    for (const auto& word : SplitCommandLine(arguments.String("args"))) words.push_back(fs::u8path(word).wstring());
    // A script without options of its own would ignore --help and do its work.
    if (tool->python && std::any_of(words.begin(), words.end(), [](const std::wstring& word) { return word == L"--help" || word == L"-h"; }))
    {
        std::ifstream file(tool->file, std::ios::binary);
        const std::string source{ std::istreambuf_iterator<char>(file), {} };
        if (source.find("argparse") == std::string::npos)
        {
            const size_t first = source.find("\"\"\""), last = first == std::string::npos ? first : source.find("\"\"\"", first + 3);
            return CommandResult::Success((last == std::string::npos ? tool->summary : source.substr(first + 3, last - first - 3)) +
                "\n(This script takes no options.)");
        }
    }
    // The scripts expect the engine's folder; the programs take paths as typed.
    const fs::path directory = tool->python ? runner.EngineRoot() : arguments.callerDirectory.empty()
        ? fs::current_path() : fs::u8path(arguments.callerDirectory);
    return RunTool(context, "tool.run", "Run " + tool->name, *tool, words, directory,
        tool->python ? runner.AssetsRoot() : runner.ProjectAssetsRoot());
}

// ---- Impostors -------------------------------------------------------------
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

CommandOutcome BakeImpostors(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::vector<ImpostorTree> trees;
    std::vector<ImpostorObject> objects;
    std::string note, error;
    ScanImpostors(context.state, trees, objects, note);
    const auto names = arguments.Strings("names");
    const bool missing = arguments.Flag("missing");
    if (names.empty() && !missing)
        return CommandResult::Failure("Name objects or prefabs, or add --missing for all that are not baked. 'engine impostor list' shows them.", UsageError);
    std::vector<std::string> prefabs, jobs;
    const auto wanted = [&](const std::string& name) { return std::find(names.begin(), names.end(), name) != names.end(); };
    for (const auto& object : objects)
    {
        if (wanted(object.objectName) && !object.problem.empty())
            return CommandResult::Failure(object.objectName + " cannot be baked: " + object.problem);
        if (!object.job.empty() && (wanted(object.objectName) || (missing && !object.baked))) jobs.push_back(object.job);
    }
    if (missing)
        for (const auto& tree : trees) if (tree.hasComponent && !tree.hasImpostor) prefabs.push_back(tree.asset);
    for (const auto& name : names)
    {
        if (std::any_of(objects.begin(), objects.end(), [&](const ImpostorObject& object) { return object.objectName == name; })) continue;
        if (Lower(fs::path(name).extension().string()) != ".prefab")
            return CommandResult::Failure("No object '" + name + "' with an Impostor component (Bake on).");
        const std::string path = ResolveAsset(context, name, arguments.callerDirectory, error);
        if (path.empty()) return CommandResult::Failure(error);
        if (std::find(prefabs.begin(), prefabs.end(), path) == prefabs.end()) prefabs.push_back(path);
    }
    if (prefabs.empty() && jobs.empty()) return CommandResult::Success("All impostors are baked.");
    AssetGeneratorRunner runner;
    AssetGeneratorRunner::Generator bake;
    if (!PrepareImpostorBake(runner, prefabs, jobs, bake, error)) return CommandResult::Failure(error);
    std::vector<std::wstring> words;
    for (const auto& argument : bake.arguments) words.push_back(fs::path(argument).wstring());
    return RunTool(context, "impostor.bake", "Bake " + Counted(prefabs.size() + jobs.size(), "impostor"),
        { "bake_octahedral_impostors", {}, bake.script, true }, words, runner.EngineRoot(), bake.assets);
}

// ---- Terrain generator -----------------------------------------------------
CommandOutcome Regenerate(EditorCommandContext& context, const CommandArguments& arguments)
{
    if (context.game && context.game()) return CommandResult::Failure("Stop Play mode first: 'engine play stop'.");
    const auto source = ReadTerrainGenerator(context.state);
    if (!source.problem.empty()) return CommandResult::Failure(source.problem);
    auto settings = source.settings;
    std::string error;
    if (!ReadLandscapeSettings(context, arguments, settings, error) ||
        !context.state.GetTerrainRegeneration().Start(context.state, source, settings, error)) return CommandResult::Failure(error);
    return context.jobs.Follow("landscape.regenerate");
}
}

void WatchLandscapeJobs(EditorCommandContext& context)
{
    TerrainRegeneration& terrain = context.state.GetTerrainRegeneration();
    context.jobs.Watch({ "landscape.regenerate", "Regenerate the terrain", [&terrain] { return terrain.IsRunning(); },
        [&terrain] { return terrain.Succeeded() ? CommandResult::Success(terrain.GetMessage()) : CommandResult::Failure(terrain.GetMessage()); },
        [&terrain] { return terrain.Fraction(); }, [&terrain] { return terrain.Stage(); }, [&terrain] { terrain.Cancel(); } });
}

void RegisterToolCommands()
{
    Command command;
    command.name = "tool.list";
    command.help = "The asset tools: the engine's programs and the Python generators in tools/.";
    RegisterProjectCommand(command, ListTools);

    command = {};
    command.name = "tool.run";
    command.help = "Runs an asset tool and reloads what it wrote.";
    command.arguments = {
        { "name", ArgumentType::String, "its name in 'tool list'", true, true },
        { "args", ArgumentType::String, "its own options, in quotes" } };
    command.examples = { "tool run generate_sky_sprites", "--headless tool run shader-precompile --args \"--list\"" };
    command.changesData = true;
    RegisterProjectCommand(command, Run);

    command = {};
    command.name = "impostor.list";
    command.help = "What has an Impostor in the open scene, and whether it is baked.";
    RegisterEditorCommand(command, ListImpostors);

    command = {};
    command.name = "impostor.bake";
    command.help = "Bakes impostors with their component's settings (Tools > Bake impostors).";
    command.arguments = {
        { "names", ArgumentType::String, "objects of the scene, or prefabs", false, true, true },
        { "missing", ArgumentType::Boolean, "all that are not baked yet" } };
    command.examples = { "impostor bake --missing", "impostor bake Assets/Prefabs/Trees/Oak.prefab" };
    command.changesData = true;
    RegisterEditorCommand(command, BakeImpostors);

    command = {};
    command.name = "landscape.regenerate";
    command.help = "Regenerates the open scene's terrain (Tools > Terrain generator): saves the scene, generates, reloads.";
    command.arguments = LandscapeArguments();
    command.examples = { "landscape regenerate --seed 4 --relief 0.8 --yes" };
    command.changesData = command.needsConfirmation = true;
    RegisterEditorCommand(command, Regenerate);
}
}
