#include "pch.h"
#include "Editor/Commands/EditorCommandTerrain.h"

#include "Core/Components/Terrain/Editing/TerrainBrushStroke.h"
#include "Core/Components/Terrain/Terrain.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/State/EditorState.h"
#include "Editor/Tools/TerrainBake.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <filesystem>
#include <memory>

// The terrain's data apart from brushes: cells, paint layers, object layers,
// single placements and volume edits. Strokes and regions are in
// EditorTerrainStrokeCommands.cpp.
namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Components::Terrain;
using Engine::Components::TerrainManager;
using Engine::Components::TerrainObjectLayer;
using Engine::Components::TerrainVolumeEdit;
using Engine::Core::Object;

namespace
{
std::string CellText(std::pair<int, int> cell) { return std::to_string(cell.first) + "," + std::to_string(cell.second); }

JsonValue CellJson(std::pair<int, int> cell)
{
    JsonValue value = JsonValue::MakeArray();
    value.Push(JsonValue(cell.first)).Push(JsonValue(cell.second));
    return value;
}

bool ReadCell(const std::string& text, std::pair<int, int>& cell, std::string& error)
{
    std::vector<double> numbers;
    if (!ReadNumbers(text, 2, numbers) || numbers[0] != std::floor(numbers[0]) || numbers[1] != std::floor(numbers[1]) ||
        std::abs(numbers[0]) > 1e6 || std::abs(numbers[1]) > 1e6)
    {
        error = "'" + text + "' is not a cell. Write its column and row: 0,-1.";
        return false;
    }
    cell = { static_cast<int>(numbers[0]), static_cast<int>(numbers[1]) };
    return true;
}

// The target, when it must be a TerrainManager. Null with the failure in error.
TerrainManager* Manager(const CommandTerrain& target, std::string& error)
{
    if (!target.Ok()) error = target.error;
    else if (!target.manager) error = ObjectPath(*target.root) + " is a single Terrain; this needs a TerrainManager.";
    return error.empty() ? target.manager : nullptr;
}

// The layers that exist as objects: the loaded cells', or the single Terrain's.
struct LoadedLayer { std::pair<int, int> cell{ 0, 0 }; TerrainObjectLayer* layer = nullptr; };
std::vector<LoadedLayer> LoadedLayers(const CommandTerrain& target)
{
    std::vector<LoadedLayer> layers;
    const auto add = [&](std::pair<int, int> cell, const Object* object)
    {
        if (!object) return;
        for (Object* child : object->Children)
            if (auto* layer = child ? child->GetComponent<TerrainObjectLayer>() : nullptr) layers.push_back({ cell, layer });
    };
    if (target.manager)
        for (const auto& [cell, terrain] : target.manager->GetLoadedCells()) add(cell, terrain ? terrain->Owner : nullptr);
    else add({ 0, 0 }, target.root);
    return layers;
}

std::string PaintJobText(const TerrainManager::PaintLayerJobStatus& status)
{
    return status.description + ": " + (status.cellsTotal ? std::to_string(status.cellsDone) + " of " +
        std::to_string(status.cellsTotal) + " cells" : std::string("starting"));
}

// ---- What is there ----------------------------------------------------------
CommandOutcome Get(EditorCommandContext& context, const CommandArguments& arguments)
{
    const CommandTerrain target(context, arguments, false);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const auto paint = target.PaintLayerNames();
    JsonValue data = JsonValue::MakeObject();
    data.Set("object", JsonValue(ObjectPath(*target.root)));
    data.Set("component", JsonValue(target.manager ? "TerrainManager" : "Terrain"));
    const auto strings = [](const std::vector<std::string>& values)
    {
        JsonValue array = JsonValue::MakeArray();
        for (const auto& value : values) array.Push(JsonValue(value));
        return array;
    };
    data.Set("paintLayers", strings(paint));
    const int columns = target.manager ? target.manager->cellsX : target.terrain->cellsX;
    const int rows = target.manager ? target.manager->cellsY : target.terrain->cellsY;
    const double width = target.manager ? target.manager->cellWidth : target.terrain->cellWidth;
    const double depth = target.manager ? target.manager->cellDepth : target.terrain->cellDepth;
    JsonValue size = JsonValue::MakeArray();
    size.Push(JsonValue(columns * width)).Push(JsonValue(rows * depth));
    data.Set(target.manager ? "cellSize" : "size", Tidy(size));
    data.Set("heightSpacing", Tidy(JsonValue(width)));
    std::string text = ObjectPath(*target.root) + (target.manager ? "  TerrainManager, cells of " : "  Terrain, ") +
        NumberText(columns * width) + " x " + NumberText(rows * depth) + " m, a height every " + NumberText(width) + " m";
    if (target.manager)
    {
        auto& manager = *target.manager;
        std::pair<int, int> low{ INT_MAX, INT_MAX }, high{ INT_MIN, INT_MIN };
        for (const auto& cell : manager.GetCells())
        {
            low = { std::min(low.first, cell.first), std::min(low.second, cell.second) };
            high = { std::max(high.first, cell.first), std::max(high.second, cell.second) };
        }
        data.Set("cells", JsonValue(static_cast<int>(manager.GetCellCount())));
        data.Set("loadedCells", JsonValue(static_cast<int>(manager.GetLoadedCellCount())));
        data.Set("preparingCells", JsonValue(static_cast<int>(manager.GetPreparingCellCount())));
        text += "\ncells          " + std::to_string(manager.GetCellCount());
        if (manager.GetCellCount())
        {
            data.Set("firstCell", CellJson(low));
            data.Set("lastCell", CellJson(high));
            text += ", from " + CellText(low) + " to " + CellText(high);
        }
        text += "; " + std::to_string(manager.GetLoadedCellCount()) + " loaded";
        const auto layers = manager.GetKnownObjectLayerNames();
        data.Set("objectLayers", strings(layers));
        text += "\nobject layers  " + (layers.empty() ? std::string("none") : Joined(layers));
        size_t edits = 0;
        for (const auto& cell : manager.VolumeEditOwners()) edits += manager.GetVolumeEdits(cell).size();
        data.Set("volumeEdits", JsonValue(static_cast<int>(edits)));
        text += "\nvolume edits   " + std::to_string(edits) + (manager.cellDataDirectory.empty()
            ? " (set cellDataDirectory to use them)" : "");
        data.Set("cellDataDirectory", JsonValue(manager.cellDataDirectory));
        data.Set("bakeDirectory", JsonValue(manager.runtimeBakeDirectory));
        data.Set("baked", JsonValue(manager.HasCompleteRuntimeBake()));
        text += "\nbaked          " + std::string(manager.HasCompleteRuntimeBake() ? "yes, in " + manager.runtimeBakeDirectory : "no");
        if (const auto job = manager.GetPaintLayerJobStatus(); job.running)
        {
            data.Set("layerJob", JsonValue(PaintJobText(job)));
            text += "\nrunning        " + PaintJobText(job);
        }
    }
    text += "\npaint layers   " + (paint.empty() ? std::string("none") : Joined(paint)) + "\npaint detail   " +
        std::to_string(target.manager ? target.manager->paintResolution : target.terrain->paintResolution);
    data.Set("paintDetail", JsonValue(target.manager ? target.manager->paintResolution : target.terrain->paintResolution));
    return CommandResult::Success(text, std::move(data));
}

CommandOutcome Sample(EditorCommandContext& context, const CommandArguments& arguments)
{
    const CommandTerrain target(context, arguments, false);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    std::string error, text;
    JsonValue samples = JsonValue::MakeArray();
    const auto names = target.PaintLayerNames();
    for (const auto& word : arguments.Strings("points"))
    {
        std::vector<glm::dvec3> points;
        if (!target.ReadPoints({ word }, points, error)) return CommandResult::Failure(error, UsageError);
        const glm::dvec3 local = points.front();
        const auto ground = target.GroundAt(local.x, local.z);
        if (!ground) return CommandResult::Failure("There is no terrain at " + word + ".");
        const glm::dvec3 world = target.ToWorld({ local.x, ground->height, local.z });
        const double slope = glm::degrees(std::acos(std::clamp(double(ground->normal.y), -1., 1.)));
        const auto cell = target.CellAt(local.x, local.z);
        const Terrain* loaded = target.LoadedCellAt(local.x, local.z);
        JsonValue sample = JsonValue::MakeObject();
        sample.Set("position", Vector(world));
        sample.Set("slope", Tidy(JsonValue(std::round(slope * 100.) / 100.)));
        if (target.manager) sample.Set("cell", CellJson(cell));
        sample.Set("loaded", JsonValue(loaded != nullptr));
        if (!text.empty()) text += "\n";
        text += word + "  height " + NumberText(std::round(world.y * 1000.) / 1000.) + ", slope " +
            NumberText(std::round(slope * 10.) / 10.) + " degrees" +
            (target.manager ? ", cell " + CellText(cell) + (loaded ? "" : " (not loaded)") : "");
        const size_t layers = loaded ? loaded->layers.size() : 0;
        if (layers && loaded->cellsX > 0 && loaded->cellsY > 0)
        {
            // The paint of the nearest vertex, as the rules of brushes read it.
            const double spanX = double(loaded->cellsX) * loaded->cellWidth, spanZ = double(loaded->cellsY) * loaded->cellDepth;
            const int column = std::clamp(static_cast<int>(std::lround((local.x - cell.first * spanX) / loaded->cellWidth)), 0, loaded->cellsX);
            const int row = std::clamp(static_cast<int>(std::lround((local.z - cell.second * spanZ) / loaded->cellDepth)), 0, loaded->cellsY);
            const size_t vertex = static_cast<size_t>(row) * static_cast<size_t>(loaded->cellsX + 1) + static_cast<size_t>(column);
            JsonValue weights = JsonValue::MakeObject();
            std::vector<std::string> shares;
            for (size_t layer = 0; layer < layers && (vertex + 1) * layers <= loaded->weights.size(); ++layer)
            {
                const double weight = std::round(loaded->weights[vertex * layers + layer] * 100.) / 100.;
                if (weight <= 0.) continue;
                const std::string name = layer < names.size() ? names[layer] : std::to_string(layer);
                weights.Set(name, Tidy(JsonValue(weight)));
                shares.push_back(name + " " + NumberText(weight));
            }
            sample.Set("paint", std::move(weights));
            if (!shares.empty()) text += ", " + Joined(shares);
            if (vertex < loaded->lushness.size())
                sample.Set("lushness", Tidy(JsonValue(std::round(loaded->lushness[vertex] * 100.) / 100.)));
        }
        samples.Push(std::move(sample));
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("samples", std::move(samples));
    return CommandResult::Success(text, std::move(data));
}

// ---- Cells ------------------------------------------------------------------
CommandOutcome ListCells(EditorCommandContext& context, const CommandArguments& arguments)
{
    const CommandTerrain target(context, arguments, false);
    std::string error;
    TerrainManager* manager = Manager(target, error);
    if (!manager) return CommandResult::Failure(error);
    const bool all = arguments.Flag("all");
    const size_t limit = static_cast<size_t>(std::clamp(arguments.Integer("limit", 200), 1, 100000));
    auto cells = manager->GetCells();
    std::sort(cells.begin(), cells.end());
    JsonValue list = JsonValue::MakeArray();
    std::string text;
    size_t matching = 0;
    for (const auto& cell : cells)
    {
        const Terrain* loaded = manager->GetLoadedCell(cell.first, cell.second);
        if (!loaded && !all) continue;
        if (++matching > limit) continue;
        size_t objects = 0;
        if (loaded && loaded->Owner)
            for (const Object* child : loaded->Owner->Children)
                if (const auto* layer = child ? child->GetComponent<TerrainObjectLayer>() : nullptr) objects += layer->placements.size();
        JsonValue item = JsonValue::MakeObject();
        item.Set("cell", CellJson(cell));
        item.Set("loaded", JsonValue(loaded != nullptr));
        if (loaded) item.Set("objects", JsonValue(static_cast<int>(objects)));
        list.Push(std::move(item));
        text += CellText(cell) + (loaded ? "    loaded, " + Counted(objects, "object") : std::string()) + "\n";
    }
    if (matching > limit) text += "and " + std::to_string(matching - limit) + " more (--limit)\n";
    JsonValue data = JsonValue::MakeObject();
    data.Set("cells", std::move(list));
    data.Set("count", JsonValue(static_cast<int>(matching)));
    return CommandResult::Success(text.empty() ? "No cell is " + std::string(all ? "there." : "loaded. --all lists every one.") : text,
        std::move(data));
}

CommandOutcome AddCell(EditorCommandContext& context, const CommandArguments& arguments)
{
    const CommandTerrain target(context, arguments, true);
    std::string error;
    std::pair<int, int> cell;
    TerrainManager* manager = Manager(target, error);
    if (!manager) return CommandResult::Failure(error);
    if (!ReadCell(arguments.String("cell"), cell, error)) return CommandResult::Failure(error, UsageError);
    if (!manager->AddCell(cell.first, cell.second))
        return CommandResult::Failure("There is a cell " + CellText(cell) + " already.");
    return FinishTerrainEdit(context, target, "Added cell " + CellText(cell) + " to " + ObjectPath(*target.root));
}

CommandOutcome RemoveCell(EditorCommandContext& context, const CommandArguments& arguments)
{
    const CommandTerrain target(context, arguments, true);
    std::string error;
    std::pair<int, int> cell;
    TerrainManager* manager = Manager(target, error);
    if (!manager) return CommandResult::Failure(error);
    if (!ReadCell(arguments.String("cell"), cell, error)) return CommandResult::Failure(error, UsageError);
    if (!manager->RemoveCell(cell.first, cell.second))
        return CommandResult::Failure("There is no cell " + CellText(cell) + ". 'engine terrain cells --all' lists them.");
    return FinishTerrainEdit(context, target, "Removed cell " + CellText(cell) + " from " + ObjectPath(*target.root));
}

CommandOutcome Bake(EditorCommandContext& context, const CommandArguments& arguments)
{
    const CommandTerrain target(context, arguments, true);
    std::string error;
    TerrainManager* manager = Manager(target, error);
    if (!manager) return CommandResult::Failure(error);
    if (arguments.Has("cell"))
    {
        std::pair<int, int> cell;
        if (!ReadCell(arguments.String("cell"), cell, error)) return CommandResult::Failure(error, UsageError);
        if (!manager->HasCell(cell.first, cell.second)) return CommandResult::Failure("There is no cell " + CellText(cell) + ".");
        if (!manager->BakeProceduralCell(cell.first, cell.second, true))
            return CommandResult::Failure("Cell " + CellText(cell) + " was not cached: only generated cells with a "
                "cacheDirectory are.");
        const std::string text = "Cached cell " + CellText(cell) + " in " + manager->GetCacheFilePath(cell.first, cell.second);
        if (auto* console = context.state.GetConsole()) console->AddLog(ConsoleView::Level::Info, "[Terrain] " + text);
        return CommandResult::Success(text);
    }
    if (!context.state.GetTerrainBake().Start(*target.scene, *manager, error)) return CommandResult::Failure(error);
    return context.jobs.Follow("terrain.bake");
}

// ---- Paint layers -----------------------------------------------------------
CommandOutcome ListPaintLayers(EditorCommandContext& context, const CommandArguments& arguments)
{
    const CommandTerrain target(context, arguments, false);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    std::vector<std::string> materials;
    if (const Terrain* cell = target.AnyCell()) for (const auto& layer : cell->layers) materials.push_back(layer.material);
    else if (target.manager) for (const auto& layer : target.manager->terrainLayers) materials.push_back(layer.material);
    const auto names = target.PaintLayerNames();
    std::string text;
    JsonValue layers = JsonValue::MakeArray();
    for (size_t index = 0; index < names.size(); ++index)
    {
        const bool standard = target.manager && target.manager->defaultPaintLayer == static_cast<int>(index);
        text += std::to_string(index) + "  " + names[index] + "    " + materials[index] + (standard ? "  (default)" : "") + "\n";
        JsonValue layer = JsonValue::MakeObject();
        layer.Set("name", JsonValue(names[index]));
        layer.Set("material", JsonValue(materials[index]));
        layer.Set("default", JsonValue(standard));
        layers.Push(std::move(layer));
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("layers", std::move(layers));
    if (target.manager)
    {
        const auto job = target.manager->GetPaintLayerJobStatus();
        data.Set("running", JsonValue(job.running));
        data.Set("message", JsonValue(target.manager->GetPaintLayerMessage()));
        if (job.running) text += PaintJobText(job) + "\n";
        else if (!target.manager->GetPaintLayerMessage().empty()) text += target.manager->GetPaintLayerMessage() + "\n";
        if (target.manager->terrainLayers.empty())
            text += "The cells hold these layers themselves (no archive), so layer-add, -remove and -move do not apply.\n";
        else text += "'engine component set " + ObjectPath(*target.root) +
            " TerrainManager.terrainLayers.0.material <material>' changes one in place.\n";
    }
    return CommandResult::Success(text.empty() ? "It has no paint layers." : text, std::move(data));
}

// Answers when the job, which rewrites the paint archive, is installed. The
// inspector may be the one that installs it.
CommandOutcome FinishPaintLayers(EditorCommandContext& context, const CommandTerrain& target)
{
    const uint64_t revision = target.manager->GetPaintLayoutRevision();
    const auto generation = target.scene->CaptureSceneGeneration();
    auto finish = std::make_shared<CommandOutcome::Poll>();
    return CommandOutcome::Poll([&context, target, revision, generation, finish]() -> std::optional<CommandResult>
    {
        if (*finish) return (*finish)();
        std::string error;
        if (CommandScene(context, error) != target.scene || target.scene->CaptureSceneGeneration() != generation)
            return CommandResult::Failure("The scene was replaced while the layers changed. 'engine terrain layers' shows them.");
        TerrainManager& manager = *target.manager;
        const bool installed = manager.FinishPaintLayerJob(false) || manager.GetPaintLayoutRevision() != revision;
        if (!installed)
        {
            if (manager.GetPaintLayerJobStatus().running) return std::nullopt;
            return CommandResult::Failure(manager.GetPaintLayerMessage());
        }
        CommandOutcome outcome = FinishTerrainEdit(context, target, manager.GetPaintLayerMessage());
        if (outcome.result) return std::move(outcome.result);
        *finish = std::move(outcome.poll);
        return std::nullopt;
    });
}

CommandOutcome AddPaintLayer(EditorCommandContext& context, const CommandArguments& arguments)
{
    const CommandTerrain target(context, arguments, true);
    std::string error;
    TerrainManager* manager = Manager(target, error);
    if (!manager) return CommandResult::Failure(error);
    if (manager->terrainLayers.empty())
        return CommandResult::Failure("Its cells hold their layers themselves (no terrainLayers); there is no list to add to.");
    TerrainManager::TerrainLayerSource layer;
    layer.material = ResolveAsset(context, arguments.String("material"), arguments.callerDirectory, error);
    if (layer.material.empty()) return CommandResult::Failure(error);
    layer.material = AssetReference(context, layer.material);
    if (std::filesystem::path(layer.material).extension() != ".material")
        return CommandResult::Failure(layer.material + " is not a .material.", UsageError);
    if (arguments.Has("color"))
    {
        glm::dvec3 color;
        if (!ParseVector(arguments.String("color"), color)) return CommandResult::Failure("--color is r,g,b from 0 to 1.", UsageError);
        layer.preview = glm::vec3(color);
    }
    if (!manager->AddPaintLayer(layer, &error)) return CommandResult::Failure(error);
    return FinishPaintLayers(context, target);
}

CommandOutcome RemovePaintLayer(EditorCommandContext& context, const CommandArguments& arguments)
{
    const CommandTerrain target(context, arguments, true);
    std::string error;
    int layer = 0;
    TerrainManager* manager = Manager(target, error);
    if (!manager) return CommandResult::Failure(error);
    if (!target.FindPaintLayer(arguments.String("layer"), layer, error)) return CommandResult::Failure(error, UsageError);
    if (!manager->RemovePaintLayer(static_cast<size_t>(layer), &error)) return CommandResult::Failure(error);
    return FinishPaintLayers(context, target);
}

CommandOutcome MovePaintLayer(EditorCommandContext& context, const CommandArguments& arguments)
{
    const CommandTerrain target(context, arguments, true);
    std::string error;
    int layer = 0;
    TerrainManager* manager = Manager(target, error);
    if (!manager) return CommandResult::Failure(error);
    if (!target.FindPaintLayer(arguments.String("layer"), layer, error)) return CommandResult::Failure(error, UsageError);
    const int to = arguments.Integer("to");
    if (to < 0) return CommandResult::Failure("--to is a layer's number, from 0.", UsageError);
    if (!manager->MovePaintLayer(static_cast<size_t>(layer), static_cast<size_t>(to), &error)) return CommandResult::Failure(error);
    return FinishPaintLayers(context, target);
}

CommandOutcome CancelPaintLayers(EditorCommandContext& context, const CommandArguments& arguments)
{
    const CommandTerrain target(context, arguments, false);
    std::string error;
    TerrainManager* manager = Manager(target, error);
    if (!manager) return CommandResult::Failure(error);
    if (!manager->GetPaintLayerJobStatus().running) return CommandResult::Success("No layer change is running.");
    manager->CancelPaintLayerJob();
    return CommandResult::Success(manager->GetPaintLayerMessage());
}

CommandOutcome SetPaintDetail(EditorCommandContext& context, const CommandArguments& arguments)
{
    const CommandTerrain target(context, arguments, true);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const int detail = std::atoi(arguments.String("samples").c_str());
    if (target.manager)
    {
        target.manager->paintResolution = detail;
        target.manager->MarkConfigurationDirty();
    }
    else
    {
        target.terrain->SetPaintResolution(detail);
        target.terrain->MarkConfigurationDirty();
    }
    return FinishTerrainEdit(context, target, "Paint detail of " + ObjectPath(*target.root) + " = " + std::to_string(detail) +
        (target.manager ? "\nA cell takes it at its next paint stroke; generated cells keep vertex paint." : ""));
}

// ---- Object layers ----------------------------------------------------------
CommandOutcome ListObjectLayers(EditorCommandContext& context, const CommandArguments& arguments)
{
    const CommandTerrain target(context, arguments, false);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    std::map<std::string, size_t> counts;
    if (target.manager) for (const auto& name : target.manager->GetKnownObjectLayerNames()) counts[name] = 0;
    for (const auto& loaded : LoadedLayers(target)) counts[loaded.layer->layerName] += loaded.layer->placements.size();
    std::string text;
    JsonValue layers = JsonValue::MakeArray();
    for (const auto& [name, count] : counts)
    {
        const bool settings = target.manager && target.manager->GetObjectLayerSettings(name);
        text += name + "    " + Counted(count, "object") + (target.manager ? " in loaded cells" : "") +
            (settings ? ", with settings" : "") + "\n";
        JsonValue layer = JsonValue::MakeObject();
        layer.Set("name", JsonValue(name));
        layer.Set("objects", JsonValue(static_cast<int>(count)));
        layer.Set("settings", JsonValue(settings));
        layers.Push(std::move(layer));
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("layers", std::move(layers));
    return CommandResult::Success(text.empty() ? "It has no object layers. 'engine terrain object-layer-add' makes one." : text,
        std::move(data));
}

CommandOutcome AddObjectLayer(EditorCommandContext& context, const CommandArguments& arguments)
{
    const CommandTerrain target(context, arguments, true);
    std::string error;
    TerrainManager* manager = Manager(target, error);
    if (!manager) return CommandResult::Failure(error);
    const std::string name = arguments.String("name");
    if (!manager->AddObjectLayer(name)) return CommandResult::Failure("It has an object layer '" + name + "', or the name is empty.");
    return FinishTerrainEdit(context, target, "Added object layer " + name + " to " + ObjectPath(*target.root));
}

CommandOutcome RemoveObjectLayer(EditorCommandContext& context, const CommandArguments& arguments)
{
    const CommandTerrain target(context, arguments, true);
    std::string error;
    TerrainManager* manager = Manager(target, error);
    if (!manager) return CommandResult::Failure(error);
    const std::string name = arguments.String("name");
    if (!manager->RemoveObjectLayer(name))
        return CommandResult::Failure("'" + name + "' is not one of the added layers: " +
            (manager->GetObjectLayerNames().empty() ? std::string("there are none") : Joined(manager->GetObjectLayerNames())) +
            ". 'engine terrain place --layer " + name + " --erase' empties the others.");
    return FinishTerrainEdit(context, target, "Removed object layer " + name + " from " + ObjectPath(*target.root));
}

// A layer's settings: its name's, else those its loaded layer has. Null with the reason in error.
std::optional<JsonValue> LayerSettings(const TerrainManager& manager, const std::string& name, std::string& error)
{
    if (const auto* settings = manager.GetObjectLayerSettings(name)) return settings->Serialize();
    if (const auto* layer = manager.FindLoadedObjectLayer(name)) return TerrainObjectLayer::Settings::From(*layer).Serialize();
    const auto names = manager.GetKnownObjectLayerNames();
    if (std::find(names.begin(), names.end(), name) != names.end()) return TerrainObjectLayer::Settings{}.Serialize();
    error = "It has no object layer '" + name + "'." + (names.empty() ? "" : " It has " + Joined(names) + ".");
    return std::nullopt;
}

CommandOutcome GetObjectLayer(EditorCommandContext& context, const CommandArguments& arguments)
{
    const CommandTerrain target(context, arguments, false);
    std::string error;
    TerrainManager* manager = Manager(target, error);
    if (!manager) return CommandResult::Failure(error);
    const auto settings = LayerSettings(*manager, arguments.String("name"), error);
    if (!settings) return CommandResult::Failure(error);
    std::vector<std::pair<std::string, JsonValue>> leaves;
    FlattenJson(*settings, "", leaves);
    std::string text;
    for (const auto& [field, value] : leaves) text += field + " = " + ValueText(value) + "\n";
    return CommandResult::Success(text, Tidy(*settings));
}

CommandOutcome SetObjectLayer(EditorCommandContext& context, const CommandArguments& arguments)
{
    const CommandTerrain target(context, arguments, true);
    std::string error;
    TerrainManager* manager = Manager(target, error);
    if (!manager) return CommandResult::Failure(error);
    const std::string name = arguments.String("name"), field = arguments.String("field");
    auto settings = LayerSettings(*manager, name, error);
    if (!settings) return CommandResult::Failure(error);
    const JsonValue* current = FindJsonPath(*settings, field);
    if (!current)
    {
        std::vector<std::pair<std::string, JsonValue>> leaves;
        FlattenJson(*settings, "", leaves);
        std::vector<std::string> fields;
        for (const auto& [leaf, value] : leaves) fields.push_back(leaf);
        return CommandResult::Failure("An object layer has no setting '" + field + "'. It has " + Joined(fields) + ".", UsageError);
    }
    const JsonValue before = *current;
    JsonValue value;
    if (!ConvertToTypeOf(before, arguments.String("value"), value, error)) return CommandResult::Failure(error, UsageError);
    if (!SetJsonPath(*settings, field, value)) return CommandResult::Failure("Could not set " + field + ".");
    manager->SetObjectLayerSettings(name, TerrainObjectLayer::Settings::Deserialize(*settings));
    return FinishTerrainEdit(context, target, "Object layer " + name + " " + field + " = " + ValueText(Tidy(value)) +
        "  (was " + ValueText(Tidy(before)) + ")");
}

// ---- Placements -------------------------------------------------------------
CommandOutcome ListPlacements(EditorCommandContext& context, const CommandArguments& arguments)
{
    const CommandTerrain target(context, arguments, false);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const std::string wantedLayer = Lower(arguments.String("layer")), wantedAsset = Lower(arguments.String("asset"));
    std::vector<double> around;
    if (arguments.Has("near") && !ReadNumbers(arguments.String("near"), 3, around))
        return CommandResult::Failure("--near is x,z,radius.", UsageError);
    const size_t limit = static_cast<size_t>(std::clamp(arguments.Integer("limit", 50), 1, 100000));
    struct Found { double distance; JsonValue data; std::string text; };
    std::vector<Found> found;
    size_t total = 0;
    for (const auto& loaded : LoadedLayers(target))
    {
        auto& layer = *loaded.layer;
        if (!wantedLayer.empty() && Lower(layer.layerName) != wantedLayer) continue;
        layer.GetPlacementSignature();      // gives new placements their ids
        const glm::dmat4 toWorld = layer.Owner->transform.GetWorldMatrixD();
        for (const auto& placement : layer.placements)
        {
            if (!wantedAsset.empty() && Lower(placement.asset).find(wantedAsset) == std::string::npos) continue;
            const glm::dvec3 world(toWorld * glm::dvec4(glm::dvec3(placement.position), 1.));
            const double distance = around.empty() ? 0. : std::hypot(world.x - around[0], world.z - around[1]);
            if (!around.empty() && distance > around[2]) continue;
            ++total;
            if (around.empty() && found.size() >= limit) continue;
            JsonValue item = JsonValue::MakeObject();
            item.Set("id", JsonValue(std::to_string(placement.id)));
            item.Set("layer", JsonValue(layer.layerName));
            item.Set("asset", JsonValue(placement.asset));
            item.Set("position", Vector(glm::round(world * 1e3) / 1e3));
            item.Set("yaw", Tidy(JsonValue(placement.yawDegrees)));
            item.Set("scale", Tidy(JsonValue(placement.scale)));
            if (target.manager) item.Set("cell", CellJson(loaded.cell));
            std::string text = std::to_string(placement.id) + "  " + layer.layerName + "  " + placement.asset + "  at " +
                ValueText(item["position"]) + "  yaw " + NumberText(placement.yawDegrees) + "  scale " + NumberText(placement.scale);
            found.push_back({ distance, std::move(item), std::move(text) });
        }
    }
    if (!around.empty()) std::stable_sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.distance < b.distance; });
    std::string text;
    JsonValue list = JsonValue::MakeArray();
    for (size_t index = 0; index < found.size() && index < limit; ++index)
    {
        text += found[index].text + "\n";
        list.Push(std::move(found[index].data));
    }
    if (total > limit) text += "and " + std::to_string(total - limit) + " more (--limit, --near, --layer, --asset)\n";
    JsonValue data = JsonValue::MakeObject();
    data.Set("placements", std::move(list));
    data.Set("count", JsonValue(static_cast<double>(total)));
    return CommandResult::Success(text.empty() ? "No placed objects match" + std::string(target.manager ? " in the loaded cells." : ".") : text,
        std::move(data));
}

// A placement by its id. Null with the reason in error.
TerrainObjectLayer* FindPlacement(const CommandTerrain& target, const std::string& id, size_t& index, std::pair<int, int>& cell,
    std::string& error)
{
    for (const auto& loaded : LoadedLayers(target))
    {
        loaded.layer->GetPlacementSignature();
        for (size_t at = 0; at < loaded.layer->placements.size(); ++at)
            if (std::to_string(loaded.layer->placements[at].id) == id)
            {
                index = at;
                cell = loaded.cell;
                return loaded.layer;
            }
    }
    error = "No placed object has the id " + id + (target.manager ? " in the loaded cells" : "") +
        ". 'engine terrain placements' lists them.";
    return nullptr;
}

CommandOutcome SetPlacement(EditorCommandContext& context, const CommandArguments& arguments)
{
    const CommandTerrain target(context, arguments, true);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    std::string error;
    size_t index = 0;
    std::pair<int, int> cell;
    TerrainObjectLayer* layer = FindPlacement(target, arguments.String("id"), index, cell, error);
    if (!layer) return CommandResult::Failure(error);
    auto changed = layer->placements[index];
    const glm::dmat4 toWorld = layer->Owner->transform.GetWorldMatrixD();
    glm::dvec3 local = target.ToLocal(glm::dvec3(toWorld * glm::dvec4(glm::dvec3(changed.position), 1.)));
    const glm::dvec3 old = local;
    if (arguments.Has("position"))
    {
        std::vector<glm::dvec3> points;
        if (!target.ReadPoints({ arguments.String("position") }, points, error)) return CommandResult::Failure(error, UsageError);
        local = points.front();
        if (target.manager && target.CellAt(local.x, local.z) != cell)
            return CommandResult::Failure("That is in cell " + CellText(target.CellAt(local.x, local.z)) + "; the object belongs to " +
                CellText(cell) + ". Remove it and place one there ('engine terrain place').");
        changed.position = glm::vec3(glm::inverse(toWorld) * glm::dvec4(target.ToWorld(local), 1.));
    }
    if (arguments.Flag("align"))
    {
        const auto ground = target.GroundAt(local.x, local.z);
        if (!ground) return CommandResult::Failure("There is no ground there to stand along.");
        changed.normal = ground->normal;
    }
    else if (arguments.Has("align")) changed.normal = glm::vec3(0.f, 1.f, 0.f);
    changed.yawDegrees = static_cast<float>(arguments.Number("yaw", changed.yawDegrees));
    changed.scale = static_cast<float>(arguments.Number("scale", changed.scale));
    if (changed.scale <= 0.f) return CommandResult::Failure("--scale must be above 0.", UsageError);
    auto& placement = layer->placements[index];
    if (changed.position == placement.position && changed.normal == placement.normal &&
        changed.yawDegrees == placement.yawDegrees && changed.scale == placement.scale)
        return CommandResult::Failure("Nothing to change: give --position, --yaw, --scale or --align.", UsageError);
    placement = changed;
    layer->MarkConfigurationDirty();
    Engine::Components::TerrainBrushStroke::PlacementsChanged(target.manager, old);
    Engine::Components::TerrainBrushStroke::PlacementsChanged(target.manager, local);
    JsonValue data = JsonValue::MakeObject();
    data.Set("position", Vector(target.ToWorld(local)));
    return FinishTerrainEdit(context, target, "Changed the " + std::filesystem::path(changed.asset).stem().string() + " " +
        arguments.String("id") + " on layer " + layer->layerName, std::move(data));
}

CommandOutcome RemovePlacements(EditorCommandContext& context, const CommandArguments& arguments)
{
    const CommandTerrain target(context, arguments, true);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const auto ids = arguments.Strings("ids");
    std::string error;
    size_t index = 0;
    std::pair<int, int> cell;
    for (const auto& id : ids)      // all of them or none
        if (!FindPlacement(target, id, index, cell, error)) return CommandResult::Failure(error);
    size_t removed = 0;
    for (const auto& id : ids)
    {
        TerrainObjectLayer* layer = FindPlacement(target, id, index, cell, error);
        if (!layer) continue;       // the same id twice
        const glm::dvec3 world(layer->Owner->transform.GetWorldMatrixD() *
            glm::dvec4(glm::dvec3(layer->placements[index].position), 1.));
        layer->placements.erase(layer->placements.begin() + static_cast<std::ptrdiff_t>(index));
        layer->MarkConfigurationDirty();
        Engine::Components::TerrainBrushStroke::PlacementsChanged(target.manager, target.ToLocal(world));
        ++removed;
    }
    return FinishTerrainEdit(context, target, "Removed " + Counted(removed, "placed object") + " from " + ObjectPath(*target.root));
}

// ---- Volume edits -----------------------------------------------------------
const char* ShapeName(const TerrainVolumeEdit& edit)
{
    switch (edit.shape)
    {
    case TerrainVolumeEdit::Shape::Box: return "box";
    case TerrainVolumeEdit::Shape::Capsule: return "capsule";
    case TerrainVolumeEdit::Shape::Mesh: return "mesh";
    default: return "sphere";
    }
}

CommandOutcome ListVolumeEdits(EditorCommandContext& context, const CommandArguments& arguments)
{
    const CommandTerrain target(context, arguments, false);
    std::string error;
    TerrainManager* manager = Manager(target, error);
    if (!manager) return CommandResult::Failure(error);
    std::pair<int, int> only;
    if (arguments.Has("cell") && !ReadCell(arguments.String("cell"), only, error)) return CommandResult::Failure(error, UsageError);
    const size_t limit = static_cast<size_t>(std::clamp(arguments.Integer("limit", 100), 1, 100000));
    std::string text;
    JsonValue list = JsonValue::MakeArray();
    size_t total = 0;
    for (const auto& cell : manager->VolumeEditOwners())
    {
        if (arguments.Has("cell") && cell != only) continue;
        const auto& edits = manager->GetVolumeEdits(cell);
        const glm::dvec3 origin(double(cell.first) * manager->cellsX * manager->cellWidth, 0.,
            double(cell.second) * manager->cellsY * manager->cellDepth);
        for (size_t index = 0; index < edits.size(); ++index)
        {
            if (++total > limit) continue;
            const auto& edit = edits[index];
            const char* action = edit.detailOnly ? "detail" : edit.subtract ? "carve" : "add";
            JsonValue item = JsonValue::MakeObject();
            item.Set("cell", CellJson(cell));
            item.Set("index", JsonValue(static_cast<int>(index)));
            item.Set("action", JsonValue(action));
            item.Set("shape", JsonValue(ShapeName(edit)));
            item.Set("position", Vector(glm::round(target.ToWorld(glm::dvec3(edit.a) + origin) * 1e3) / 1e3));
            item.Set("radius", Tidy(JsonValue(edit.radius)));
            item.Set("detail", JsonValue(edit.detail));
            if (!edit.meshPath.empty()) item.Set("mesh", JsonValue(edit.meshPath));
            text += CellText(cell) + " #" + std::to_string(index) + "  " + action + " " + ShapeName(edit) + " at " +
                ValueText(item["position"]) + (edit.meshPath.empty() ? "  radius " + NumberText(edit.radius) : "  " + edit.meshPath) + "\n";
            list.Push(std::move(item));
        }
    }
    if (total > limit) text += "and " + std::to_string(total - limit) + " more (--limit, --cell)\n";
    JsonValue data = JsonValue::MakeObject();
    data.Set("edits", std::move(list));
    data.Set("count", JsonValue(static_cast<int>(total)));
    return CommandResult::Success(text.empty() ? "There are no volume edits." : text, std::move(data));
}

CommandOutcome RemoveVolumeEdits(EditorCommandContext& context, const CommandArguments& arguments)
{
    const CommandTerrain target(context, arguments, true);
    std::string error;
    TerrainManager* manager = Manager(target, error);
    if (!manager) return CommandResult::Failure(error);
    std::pair<int, int> cell;
    if (!ReadCell(arguments.String("cell"), cell, error)) return CommandResult::Failure(error, UsageError);
    auto edits = manager->GetVolumeEdits(cell);
    if (edits.empty()) return CommandResult::Failure("Cell " + CellText(cell) + " has no volume edits. 'engine terrain volume-list' shows them.");
    size_t removed = edits.size();
    if (arguments.Has("index"))
    {
        const int index = arguments.Integer("index");
        if (index < 0 || static_cast<size_t>(index) >= edits.size())
            return CommandResult::Failure("Cell " + CellText(cell) + " has " + Counted(edits.size(), "edit") + ", numbered from 0.", UsageError);
        edits.erase(edits.begin() + index);
        removed = 1;
    }
    else if (arguments.Flag("all")) edits.clear();
    else return CommandResult::Failure("Which one? --index, or --all.", UsageError);
    if (!manager->SetVolumeEdits(cell, std::move(edits)))
        return CommandResult::Failure("The cell's file " + manager->GetVolumeEditFilePath(cell) + " could not be written.");
    manager->MarkConfigurationDirty();
    return FinishTerrainEdit(context, target, "Removed " + Counted(removed, "volume edit") + " from cell " + CellText(cell) +
        "\nObjects that had moved with them stay where they are.");
}
}

void WatchTerrainJobs(EditorCommandContext& context)
{
    TerrainBake& bake = context.state.GetTerrainBake();
    context.jobs.Watch({ "terrain.bake", "Bake the terrain", [&bake] { return bake.IsRunning(); },
        [&bake]
        {
            if (!bake.Succeeded()) return CommandResult::Failure(bake.GetMessage());
            JsonValue data = JsonValue::MakeObject();
            data.Set("directory", JsonValue(bake.GetDirectory()));
            return CommandResult::Success(bake.GetMessage(), std::move(data));
        },
        [&bake] { return bake.Fraction(); }, [&bake] { return bake.Stage(); }, [&bake] { bake.Cancel(); } });
}

void RegisterTerrainCommands()
{
    const CommandArgument terrain = TerrainArgument();
    const CommandArgument cell{ "cell", ArgumentType::String, "its column and row: 0,-1", true, true };
    const CommandArgument paintLayer{ "layer", ArgumentType::String, "its number or material", true, true };
    const CommandArgument objectLayer{ "name", ArgumentType::String, "the object layer", true, true };

    Command command;
    command.name = "terrain.get";
    command.help = "Shows a terrain: its size, cells, layers, volume edits and bake.";
    command.arguments = { terrain };
    command.examples = { "terrain get", "terrain get --terrain Landscape --json" };
    RegisterEditorCommand(command, Get);

    command = {};
    command.name = "terrain.sample";
    command.help = "Shows the ground at points: height, slope, cell and paint.";
    command.arguments = { { "points", ArgumentType::String, "x,z in world metres", true, true, true }, terrain };
    command.examples = { "terrain sample 10,20 14,22" };
    RegisterEditorCommand(command, Sample);

    command = {};
    command.name = "terrain.cells";
    command.help = "Lists the loaded cells, or all of them.";
    command.arguments = { terrain, { "all", ArgumentType::Boolean, "cells that are not loaded too" },
        { "limit", ArgumentType::Integer, "how many to list (200)" } };
    RegisterEditorCommand(command, ListCells);

    command = {};
    command.name = "terrain.cell-add";
    command.help = "Adds a flat cell to a TerrainManager, its border joined to its neighbours'.";
    command.arguments = { cell, terrain };
    command.examples = { "terrain cell-add 1,0" };
    command.changesData = true;
    RegisterEditorCommand(command, AddCell);

    command.name = "terrain.cell-remove";
    command.help = "Removes a cell with what is on it.";
    command.examples = { "terrain cell-remove 1,0 --yes" };
    command.needsConfirmation = true;
    RegisterEditorCommand(command, RemoveCell);

    command = {};
    command.name = "terrain.bake";
    command.help = "Writes every cell into the runtime bake, as the inspector's button does. Stopping it leaves the last bake as it was.";
    command.arguments = { { "cell", ArgumentType::String, "only write this generated cell's cache again: 0,-1" }, terrain };
    command.changesData = true;
    RegisterEditorCommand(command, Bake);

    command = {};
    command.name = "terrain.layers";
    command.help = "Lists the paint layers, and how a running change of them is going.";
    command.arguments = { terrain };
    RegisterEditorCommand(command, ListPaintLayers);

    command = {};
    command.name = "terrain.layer-add";
    command.help = "Adds a paint layer with a material (six at most). Rewrites the paint archive and waits for it.";
    command.arguments = { { "material", ArgumentType::String, "the .material asset", true, true }, terrain,
        { "color", ArgumentType::String, "its colour until the textures load: r,g,b (0.5,0.5,0.5)" } };
    command.examples = { "terrain layer-add Materials/Ground/moss.material" };
    command.changesData = true;
    RegisterEditorCommand(command, AddPaintLayer);

    command = {};
    command.name = "terrain.layer-remove";
    command.help = "Removes a paint layer; its ground goes to the layers mixed with it, or the default one. Undo brings it back.";
    command.arguments = { paintLayer, terrain };
    command.changesData = true;
    RegisterEditorCommand(command, RemovePaintLayer);

    command = {};
    command.name = "terrain.layer-move";
    command.help = "Gives a paint layer another number; the ground looks the same.";
    command.arguments = { paintLayer, { "to", ArgumentType::Integer, "its new number, from 0", true, true }, terrain };
    command.changesData = true;
    RegisterEditorCommand(command, MovePaintLayer);

    command = {};
    command.name = "terrain.layer-cancel";
    command.help = "Stops a running change of the paint layers; nothing is written.";
    command.arguments = { terrain };
    RegisterEditorCommand(command, CancelPaintLayers);

    command = {};
    command.name = "terrain.paint-detail";
    command.help = "Sets how many paint samples a height cell's edge has; 0 paints the vertices.";
    command.arguments = { { "samples", ArgumentType::String, "per edge", true, true, false, { "0", "2", "4", "8", "16" } }, terrain };
    command.changesData = true;
    RegisterEditorCommand(command, SetPaintDetail);

    command = {};
    command.name = "terrain.object-layers";
    command.help = "Lists the layers objects are placed in.";
    command.arguments = { terrain };
    RegisterEditorCommand(command, ListObjectLayers);

    command = {};
    command.name = "terrain.object-layer-add";
    command.help = "Adds an object layer to every cell.";
    command.arguments = { objectLayer, terrain };
    command.changesData = true;
    RegisterEditorCommand(command, AddObjectLayer);

    command.name = "terrain.object-layer-remove";
    command.help = "Removes an added object layer with its objects.";
    command.needsConfirmation = true;
    RegisterEditorCommand(command, RemoveObjectLayer);

    command = {};
    command.name = "terrain.object-layer-get";
    command.help = "Shows an object layer's settings: view, LOD and shadow distances.";
    command.arguments = { objectLayer, terrain };
    RegisterEditorCommand(command, GetObjectLayer);

    command = {};
    command.name = "terrain.object-layer-set";
    command.help = "Changes one setting of an object layer, in every cell.";
    command.arguments = { objectLayer, { "field", ArgumentType::String, "as 'terrain object-layer-get' shows it", true, true },
        { "value", ArgumentType::String, "the new value", true, true }, terrain };
    command.examples = { "terrain object-layer-set Trees viewDistance 400" };
    command.changesData = true;
    RegisterEditorCommand(command, SetObjectLayer);

    command = {};
    command.name = "terrain.placements";
    command.help = "Lists objects placed on the loaded cells, with their ids.";
    command.arguments = { terrain, { "layer", ArgumentType::String, "only this object layer" },
        { "asset", ArgumentType::String, "only assets whose path contains this" },
        { "near", ArgumentType::String, "only around a point, nearest first: x,z,radius" },
        { "limit", ArgumentType::Integer, "how many to list (50)" } };
    command.examples = { "terrain placements --near 10,20,15 --asset oak" };
    RegisterEditorCommand(command, ListPlacements);

    command = {};
    command.name = "terrain.placement-set";
    command.help = "Moves, turns or scales one placed object.";
    command.arguments = { { "id", ArgumentType::String, "from 'terrain placements'", true, true }, terrain,
        { "position", ArgumentType::String, "x,z on the ground, or x,y,z" },
        { "yaw", ArgumentType::Number, "degrees" },
        { "scale", ArgumentType::Number, "its size, 1 is the prefab's" },
        { "align", ArgumentType::Boolean, "stand along the ground; --no-align upright" } };
    command.examples = { "terrain placement-set 7315 --position 12,24 --yaw 90" };
    command.changesData = true;
    RegisterEditorCommand(command, SetPlacement);

    command = {};
    command.name = "terrain.placement-remove";
    command.help = "Removes placed objects by id. 'terrain place --erase' removes them by area.";
    command.arguments = { { "ids", ArgumentType::String, "from 'terrain placements'", true, true, true }, terrain };
    command.changesData = true;
    RegisterEditorCommand(command, RemovePlacements);

    command = {};
    command.name = "terrain.volume-list";
    command.help = "Lists the volume edits: rock added, carved, levelled and pressed in.";
    command.arguments = { terrain, { "cell", ArgumentType::String, "only this cell's: 0,-1" },
        { "limit", ArgumentType::Integer, "how many to list (100)" } };
    RegisterEditorCommand(command, ListVolumeEdits);

    command = {};
    command.name = "terrain.volume-remove";
    command.help = "Removes a cell's volume edits, one or all.";
    command.arguments = { cell, { "index", ArgumentType::Integer, "its number in 'terrain volume-list'" },
        { "all", ArgumentType::Boolean, "every one of the cell" }, terrain };
    command.examples = { "terrain volume-remove 0,-1 --index 3" };
    command.changesData = true;
    RegisterEditorCommand(command, RemoveVolumeEdits);
}
}
