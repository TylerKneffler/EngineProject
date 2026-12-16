#include "pch.h"
#include "Editor/Commands/LandscapeCommandOptions.h"

#include "Core/Components/Terrain/Editing/LandscapeGenerator.h"
#include "Core/Serialization/Json.h"

#include <cstdio>
#include <fstream>

namespace Engine::Editor
{
using namespace Engine::Commands;
using namespace Engine::Components;
namespace fs = std::filesystem;

std::vector<CommandArgument> LandscapeArguments()
{
    return {
        { "settings", ArgumentType::Path, "a settings file ('landscape settings' writes one); the options below override it" },
        { "extent", ArgumentType::Integer, "half the map's size in cells of 128 m (default 94)" },
        { "fine", ArgumentType::Integer, "half the play area's size in cells, stored at 4 m (default 23)" },
        { "seed", ArgumentType::Integer, "0 is the demo map; others vary every noise" },
        { "relief", ArgumentType::Number, "height of the ranges (default 1)" },
        { "erosion", ArgumentType::Number, "droplets per 16 m texel (default 0.2, 0 for none)" },
        { "water", ArgumentType::Number, "water level in metres (default -40)" },
        { "lakes", ArgumentType::Boolean, "carve lakes (--no-lakes turns them off)" },
        { "hills", ArgumentType::Boolean, "lowland hills (--no-hills)" },
        { "escarpment", ArgumentType::Boolean, "the rock escarpment (--no-escarpment)" } };
}

bool ReadLandscapeSettings(const ProjectCommandContext& context, const CommandArguments& arguments,
    LandscapeGeneratorSettings& settings, std::string& error)
{
    if (arguments.Has("settings"))
    {
        const std::string file = context.ResolvePath(arguments.String("settings"), arguments.callerDirectory);
        try { settings = DeserializeLandscapeGeneratorSettings(Engine::Serialization::JsonParseFile(file)); }
        catch (const std::exception& problem) { error = "Could not read " + file + ": " + problem.what(); return false; }
    }
    settings.halfExtentCells = arguments.Integer("extent", settings.halfExtentCells);
    settings.fineHalfExtentCells = arguments.Integer("fine", settings.fineHalfExtentCells);
    settings.seed = arguments.Integer("seed", settings.seed);
    settings.relief = static_cast<float>(arguments.Number("relief", settings.relief));
    settings.erosion = static_cast<float>(arguments.Number("erosion", settings.erosion));
    settings.waterLevel = static_cast<float>(arguments.Number("water", settings.waterLevel));
    if (arguments.Has("lakes")) settings.lakes = arguments.Flag("lakes");
    if (arguments.Has("hills")) settings.hills = arguments.Flag("hills");
    if (arguments.Has("escarpment")) settings.escarpment = arguments.Flag("escarpment");
    return true;
}

namespace
{
// An output that does not exist yet belongs where the caller is.
std::string OutputPath(const std::string& typed, const std::string& callerDirectory)
{
    const fs::path path = fs::u8path(typed);
    return (path.is_absolute() || callerDirectory.empty() ? path : fs::u8path(callerDirectory) / path)
        .lexically_normal().string();
}

CommandOutcome Generate(ProjectCommandContext& context, const CommandArguments& arguments)
{
    LandscapeGeneratorSettings settings;
    std::string error;
    if (!ReadLandscapeSettings(context, arguments, settings, error)) return CommandResult::Failure(error);
    LandscapeGeneratorPaths paths;
    paths.heights = OutputPath(arguments.String("heights"), arguments.callerDirectory);
    if (arguments.Has("objects")) paths.objectArchive = OutputPath(arguments.String("objects"), arguments.callerDirectory);
    if (arguments.Has("cells")) paths.cellData = OutputPath(arguments.String("cells"), arguments.callerDirectory);
    std::error_code ignored;
    if (fs::exists(paths.heights, ignored) && !arguments.Flag("yes"))
        return CommandResult::Failure(paths.heights + " already exists. Add --yes to replace it"
            " and move what stands on it (--objects, --cells).", UsageError);

    context.Log(ProjectCommandContext::LogLevel::Build, "[Landscape] Generating " + paths.heights);
    return context.jobs.Start("landscape.generate", "Generate " + fs::path(paths.heights).filename().string(),
        [settings, paths](JobProgress& progress) -> CommandResult
        {
            std::string problem;
            LandscapeGeneratorReport report;
            if (!GenerateLandscape(settings, paths, problem,
                    [&](float fraction, const char* stage) { progress.Report(fraction, stage); },
                    &progress.CancelFlag(), &report))
                return CommandResult::Failure(problem);
            // The words of LandscapeGenerate.exe, which scripts read.
            char text[384];
            std::snprintf(text, sizeof(text), "heights %.0f..%.0f m, %zu cells changed; re-seated %zu sculpts, %zu placements, "
                "%zu object files, %zu volume edit files, %zu foliage files re-seated, %.1f s", report.lowest, report.highest,
                report.changedCells, report.sculptsMoved, report.placementsMoved, report.objectFilesMoved,
                report.volumeEditsMoved, report.foliageCellsMoved, report.seconds);
            JsonValue data = JsonValue::MakeObject();
            data.Set("heights", JsonValue(paths.heights));
            data.Set("signature", JsonValue(std::to_string(report.signature)));
            data.Set("lowest", JsonValue(report.lowest));
            data.Set("highest", JsonValue(report.highest));
            data.Set("changedCells", JsonValue(static_cast<double>(report.changedCells)));
            data.Set("sculptsMoved", JsonValue(static_cast<double>(report.sculptsMoved)));
            data.Set("placementsMoved", JsonValue(static_cast<double>(report.placementsMoved)));
            data.Set("objectFilesMoved", JsonValue(static_cast<double>(report.objectFilesMoved)));
            data.Set("volumeEditsMoved", JsonValue(static_cast<double>(report.volumeEditsMoved)));
            data.Set("foliageCellsMoved", JsonValue(static_cast<double>(report.foliageCellsMoved)));
            data.Set("seconds", JsonValue(report.seconds));
            return CommandResult::Success(text, std::move(data));
        });
}

CommandOutcome WriteSettings(ProjectCommandContext& context, const CommandArguments& arguments)
{
    LandscapeGeneratorSettings settings;
    std::string error;
    if (!ReadLandscapeSettings(context, arguments, settings, error)) return CommandResult::Failure(error);
    JsonValue values = SerializeLandscapeGeneratorSettings(settings);
    if (!arguments.Has("output"))
    {
        const std::string text = Engine::Serialization::JsonWrite(values); // before the values move
        return CommandResult::Success(text, std::move(values));
    }
    const std::string path = OutputPath(arguments.String("output"), arguments.callerDirectory);
    std::error_code ignored;
    if (fs::exists(path, ignored) && !arguments.Flag("yes"))
        return CommandResult::Failure(path + " already exists. Add --yes to replace it.", UsageError);
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << Engine::Serialization::JsonWrite(values) << '\n';
    if (!file.flush()) return CommandResult::Failure("Could not write " + path + ".");
    context.Log(ProjectCommandContext::LogLevel::Info, "[Landscape] Wrote " + path);
    return CommandResult::Success("Wrote " + path, std::move(values));
}
}

void RegisterLandscapeCommands()
{
    const auto settings = LandscapeArguments();
    Command command;
    command.name = "landscape.generate";
    command.help = "Generates a map's base heights into files; what stands on the old ones moves with the ground.";
    command.arguments = {
        { "heights", ArgumentType::Path, "the height archive to write (world.heights)", true, true },
        { "objects", ArgumentType::Path, "its object archive (world.objects), moved with the ground" },
        { "cells", ArgumentType::Path, "its cell data folder: sculpts, objects, volume edits and foliage, moved as well" } };
    command.arguments.insert(command.arguments.end(), settings.begin(), settings.end());
    command.examples = { "--headless landscape generate .local/map/world.heights --extent 12 --fine 4 --seed 3" };
    command.changesData = true;
    RegisterProjectCommand(command, Generate);

    command = {};
    command.name = "landscape.settings";
    command.help = "Prints the generator's settings, or writes them to a file for --settings.";
    command.arguments = { { "output", ArgumentType::Path, "the file to write", false, true } };
    command.arguments.insert(command.arguments.end(), settings.begin(), settings.end());
    RegisterProjectCommand(command, WriteSettings);
}
}
