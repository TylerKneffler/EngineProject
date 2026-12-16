#include "pch.h"
#include "Editor/Commands/EditorCommandTerrain.h"

#include "Core/Brushes/BrushPreset.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Terrain/Editing/TerrainBrushShape.h"
#include "Core/Components/Terrain/Editing/TerrainBrushStroke.h"
#include "Core/Components/Terrain/Editing/TerrainPlacementBrush.h"
#include "Core/Components/Terrain/Editing/TerrainRegionEdit.h"
#include "Core/Components/Terrain/Terrain.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/View/Views/Scene/SceneTerrainTools.h"
#include "Editor/State/EditorState.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>

namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Components::TerrainBrushStroke;
using Engine::Components::TerrainRegionMask;
using Engine::Components::TerrainRegionOperation;
using Engine::Components::TerrainStrokeSettings;
using Engine::Components::TerrainStrokeTool;

namespace
{
// The main thread's share of a frame a long stroke takes.
constexpr double SliceMilliseconds = 30.;
constexpr size_t MaximumDabs = 20000;

struct NamedTool { const char* name; TerrainStrokeTool tool; };
constexpr NamedTool SculptTools[]{ { "raise", TerrainStrokeTool::Raise }, { "lower", TerrainStrokeTool::Lower },
    { "smooth", TerrainStrokeTool::Smooth }, { "flatten", TerrainStrokeTool::Flatten },
    { "stamp", TerrainStrokeTool::Stamp }, { "erode", TerrainStrokeTool::Erode },
    { "weather", TerrainStrokeTool::Weather }, { "noise", TerrainStrokeTool::Noise },
    { "terrace", TerrainStrokeTool::Terrace } };
constexpr NamedTool VolumeTools[]{ { "rock", TerrainStrokeTool::Rock }, { "carve", TerrainStrokeTool::Carve },
    { "ledge", TerrainStrokeTool::Ledge }, { "detail", TerrainStrokeTool::Detail },
    { "mesh", TerrainStrokeTool::MeshStamp } };

template<size_t Count>
std::vector<std::string> Names(const NamedTool (&tools)[Count])
{
    std::vector<std::string> names;
    for (const auto& tool : tools) names.push_back(tool.name);
    return names;
}

template<size_t Count>
TerrainStrokeTool FindTool(const NamedTool (&tools)[Count], const std::string& name)
{
    for (const auto& tool : tools) if (name == tool.name) return tool.tool;
    return tools[0].tool;
}

// A stroke over as many frames as it needs, kept as one undo step.
struct Stroke
{
    EditorCommandContext& context;
    CommandTerrain target;
    TerrainBrushStroke brush;
    TerrainStrokeSettings settings;
    Engine::Brushes::BrushPreset preset;            // settings.brush points here
    SceneTerrainTools::ScatterSettings scatter;     // --prefab: placed without a brush
    std::vector<glm::dvec3> dabs;
    float amount = 1.f;
    uint32_t random = 0x9e3779b9u;
    Engine::Scene::Scene::SceneGeneration generation = 0;
    std::string what;

    size_t next = 0;
    int changed = 0;
    size_t unloaded = 0;                // dabs over ground whose cell is not loaded
    bool held = false;
    std::chrono::steady_clock::time_point begin;
    CommandOutcome::Poll finish;

    Stroke(EditorCommandContext& editor, const CommandArguments& arguments)
        : context(editor), target(editor, arguments, true),
          brush(static_cast<uint32_t>(std::max(1, arguments.Integer("seed", 1)))) {}
    Stroke(const Stroke&) = delete;
    Stroke& operator=(const Stroke&) = delete;
    ~Stroke() { Release(); }

    void Release()
    {
        if (held) context.state.EndSceneEdit();
        held = false;
    }

    int Dab(const glm::dvec3& point)
    {
        if (!target.LoadedCellAt(point.x, point.z)) ++unloaded;
        if (!scatter.prefab.empty())
        {
            SceneTerrainTools::Target surface;
            surface.manager = target.manager;
            surface.terrain = target.terrain;
            surface.root = target.root;
            return settings.invert ? SceneTerrainTools::Erase(surface, point, settings.radius, scatter.prefab)
                : SceneTerrainTools::Scatter(*target.scene, surface, point, settings.radius, scatter, random);
        }
        // Each mesh is a press of its own.
        if (settings.tool == TerrainStrokeTool::MeshStamp) brush.End();
        return brush.Dab(*target.scene, target.manager, target.terrain, settings, point, amount, random);
    }

    std::optional<CommandResult> Update()
    {
        if (finish) return finish();
        // Undo, a load or a script reload replaces every object.
        std::string error;
        if (CommandScene(context, error) != target.scene || target.scene->CaptureSceneGeneration() != generation ||
            target.scene->HasStarted())
            return CommandResult::Failure("The scene was replaced or started during the stroke; " + std::to_string(next) +
                " of " + std::to_string(dabs.size()) + " dabs were done. 'engine edit history' shows what is left of them.");
        const auto slice = std::chrono::steady_clock::now();
        while (next < dabs.size())
        {
            changed += Dab(dabs[next++]);
            if (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - slice).count() > SliceMilliseconds)
                break;
        }
        if (next < dabs.size()) return std::nullopt;
        brush.End();
        Release();
        if (!changed) return CommandResult::Failure(Nothing());
        JsonValue data = JsonValue::MakeObject();
        const bool counts = settings.tool == TerrainStrokeTool::Place;
        data.Set("dabs", JsonValue(static_cast<int>(dabs.size())));
        data.Set(counts ? "objects" : "dabsThatChanged", JsonValue(changed));
        data.Set("milliseconds", JsonValue(std::round(std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - begin).count())));
        std::string text = what + (counts ? ": " + Counted(static_cast<size_t>(changed), "object") + (settings.invert ? " removed" : " placed")
            : ": " + Counted(dabs.size(), "dab")) + " on " + ObjectPath(*target.root);
        if (unloaded) text += "\n" + Counted(unloaded, "dab") + " lay outside the loaded cells. 'engine view camera' over "
            "the place loads them; objects and foliage are painted only there.";
        CommandOutcome outcome = FinishTerrainEdit(context, target, text, std::move(data));
        if (outcome.result) return std::move(outcome.result);
        finish = std::move(outcome.poll);
        return std::nullopt;
    }

    std::string Nothing() const
    {
        std::string text = what + " changed nothing.";
        if (unloaded == dabs.size())
            return text + " The ground there is not loaded. Move the view there ('engine view camera') and 'engine wait'.";
        if (settings.brush && settings.brush->terrain.rules.Any())
            text += " The brush acts only where its rules allow (height, slope, paint layers).";
        if (settings.tool == TerrainStrokeTool::Place && !settings.invert)
            text += " The spacing or the layer's placements may leave no room.";
        if (settings.tool >= TerrainStrokeTool::Rock)
            text += " An edit must be smaller than a cell, and the TerrainManager needs a cellDataDirectory.";
        return text;
    }
};

// Dabs along the points, a step apart; every point gets one.
std::vector<glm::dvec3> Along(const CommandTerrain& target, const std::vector<glm::dvec3>& points, double step, bool ownHeights)
{
    std::vector<glm::dvec3> dabs;
    for (size_t index = 0; index < points.size(); ++index)
    {
        if (index == 0) { dabs.push_back(points[0]); continue; }
        const glm::dvec3 from = points[index - 1], to = points[index];
        const double length = glm::length(glm::dvec2(to.x - from.x, to.z - from.z));
        const auto pieces = static_cast<size_t>(std::clamp(std::floor(length / step + 1e-6), 1., double(MaximumDabs) + 1.));
        for (size_t piece = 1; piece <= pieces && dabs.size() <= MaximumDabs; ++piece)
        {
            glm::dvec3 point = glm::mix(from, to, double(piece) / double(pieces));
            if (!ownHeights)
                if (const auto ground = target.GroundAt(point.x, point.z)) point.y = ground->height;
            dabs.push_back(point);
        }
    }
    return dabs;
}

bool LoadBrush(EditorCommandContext& context, const CommandArguments& arguments, Stroke& stroke, std::string& error)
{
    if (!arguments.Has("brush")) return true;
    const std::string file = ResolveAsset(context, arguments.String("brush"), arguments.callerDirectory, error);
    if (file.empty() || !Engine::Brushes::LoadBrushPreset(Engine::Components::Mesh::ResolveFilePath(file), stroke.preset, error))
        return false;
    // As choosing it in the toolbar does.
    const auto& preset = stroke.preset;
    auto& settings = stroke.settings;
    settings.brush = &stroke.preset;
    settings.shape = Engine::Components::TerrainBrushShape::Load(file);
    settings.hardness = preset.hardness;
    settings.falloff = preset.falloff;
    settings.yawDegrees = preset.rotation;
    if (preset.relief.Present()) settings.stampBacked = preset.relief.backed;
    settings.lushness = preset.terrain.target == Engine::Brushes::BrushPaintTarget::Lushness;
    const auto& volume = preset.terrain.volume;
    settings.volumeDetail = volume.detail;
    if (!volume.stampMesh.empty())
    {
        settings.stampMesh = volume.stampMesh;
        settings.stampScale = volume.stampScale;
        settings.stampSink = volume.stampSink;
        settings.stampCarve = volume.stampCarve;
        settings.stampMerge = volume.stampMerge;
        settings.stampBand = volume.stampBand;
        settings.stampMaterial = volume.stampMaterial;
    }
    return true;
}

// The arguments every stroke has. False with the reason in error.
bool ReadStroke(const CommandArguments& arguments, Stroke& stroke, std::string& error)
{
    auto& settings = stroke.settings;
    settings.radius = static_cast<float>(arguments.Number("radius", settings.radius));
    settings.strength = static_cast<float>(arguments.Number("strength", settings.strength));
    settings.hardness = static_cast<float>(std::clamp(arguments.Number("hardness", settings.hardness), 0., 1.));
    settings.yawDegrees = static_cast<float>(arguments.Number("yaw", settings.yawDegrees));
    if (arguments.Has("falloff"))
        settings.falloff = arguments.String("falloff") == "hard" ? 0 : arguments.String("falloff") == "linear" ? 1 : 2;
    settings.invert = arguments.Flag("erase");
    stroke.random = static_cast<uint32_t>(std::max(1, arguments.Integer("seed", 1))) * 0x9e3779b9u;
    if (settings.radius <= 0.f) { error = "--radius must be above 0."; return false; }
    if (settings.strength <= 0.f) { error = "--strength must be above 0."; return false; }
    return true;
}

CommandOutcome Start(EditorCommandContext& context, const CommandArguments& arguments, std::shared_ptr<Stroke> stroke)
{
    std::string error;
    std::vector<glm::dvec3> points;
    const auto texts = arguments.Strings("points");
    if (!stroke->target.ReadPoints(texts, points, error)) return CommandResult::Failure(error, UsageError);
    if (points.empty()) return CommandResult::Failure("Give the stroke's points: 10,20 14,22.", UsageError);
    // Heights of their own (a cave's roof) count between the points too.
    const bool ownHeights = std::any_of(texts.begin(), texts.end(),
        [](const std::string& text) { return std::count(text.begin(), text.end(), ',') == 2; });
    auto& settings = stroke->settings;
    if (arguments.Has("height"))
    {
        const auto level = static_cast<float>(stroke->target.ToLocal({ 0., arguments.Number("height"), 0. }).y);
        for (auto& point : points) point.y = level;
    }
    // Spaced tools wait for their own distance, so a shorter step would lose dabs.
    const bool spaced = settings.tool == TerrainStrokeTool::Place || settings.tool >= TerrainStrokeTool::Rock;
    double step = arguments.Number("spacing", !stroke->scatter.prefab.empty() ? std::max(2.f, settings.radius)
        : TerrainBrushStroke::Spacing(settings));
    if (step <= 0.) return CommandResult::Failure("--spacing must be above 0.", UsageError);
    if (spaced && stroke->scatter.prefab.empty()) step = std::max(step, double(TerrainBrushStroke::Spacing(settings)));
    if (settings.tool == TerrainStrokeTool::MeshStamp) stroke->dabs = points;
    else stroke->dabs = Along(stroke->target, points, step, ownHeights || arguments.Has("height"));
    const int passes = std::clamp(arguments.Integer("passes", 1), 1, 1000);
    const size_t once = stroke->dabs.size();
    if (once * static_cast<size_t>(passes) > MaximumDabs)
        return CommandResult::Failure("That is more than " + std::to_string(MaximumDabs) +
            " dabs. Raise --spacing or --radius, or use 'engine terrain region'.", UsageError);
    stroke->dabs.reserve(once * static_cast<size_t>(passes));
    for (int pass = 1; pass < passes; ++pass)
        for (size_t index = 0; index < once; ++index) stroke->dabs.push_back(stroke->dabs[index]);
    stroke->generation = stroke->target.scene->CaptureSceneGeneration();
    stroke->begin = std::chrono::steady_clock::now();
    context.state.BeginSceneEdit();
    stroke->held = true;
    return CommandOutcome::Poll([stroke] { return stroke->Update(); });
}

CommandOutcome Sculpt(EditorCommandContext& context, const CommandArguments& arguments)
{
    auto stroke = std::make_shared<Stroke>(context, arguments);
    if (!stroke->target.Ok()) return CommandResult::Failure(stroke->target.error);
    std::string error;
    stroke->settings.tool = FindTool(SculptTools, arguments.String("tool"));
    if (!LoadBrush(context, arguments, *stroke, error) || !ReadStroke(arguments, *stroke, error))
        return CommandResult::Failure(error, UsageError);
    if (stroke->settings.tool == TerrainStrokeTool::Stamp && !stroke->settings.shape)
        return CommandResult::Failure("Stamp needs a --brush with a relief or a shaped tip.", UsageError);
    auto& settings = stroke->settings;
    settings.realignObjects = arguments.Flag("realign");
    settings.stampHeightScale = static_cast<float>(arguments.Number("stamp-height", 1.));
    if (arguments.Has("backed")) settings.stampBacked = arguments.Flag("backed");
    settings.operation.noiseAmplitude = static_cast<float>(arguments.Number("amplitude", settings.operation.noiseAmplitude));
    settings.operation.noiseScale = static_cast<float>(arguments.Number("scale", settings.operation.noiseScale));
    settings.operation.terraceStep = static_cast<float>(arguments.Number("step", settings.operation.terraceStep));
    settings.operation.talusDegrees = static_cast<float>(arguments.Number("talus", settings.operation.talusDegrees));
    stroke->what = "Terrain " + arguments.String("tool");
    return Start(context, arguments, stroke);
}

CommandOutcome PaintGround(EditorCommandContext& context, const CommandArguments& arguments)
{
    auto stroke = std::make_shared<Stroke>(context, arguments);
    if (!stroke->target.Ok()) return CommandResult::Failure(stroke->target.error);
    std::string error;
    stroke->settings.tool = TerrainStrokeTool::Paint;
    if (!LoadBrush(context, arguments, *stroke, error) || !ReadStroke(arguments, *stroke, error))
        return CommandResult::Failure(error, UsageError);
    const std::string layer = arguments.String("layer");
    const bool foliage = stroke->settings.brush && stroke->preset.terrain.foliage.Any();
    if (Lower(layer) == "foliage")
    {
        if (!foliage) return CommandResult::Failure("Painting foliage needs a --brush with a foliage section.", UsageError);
        if (!stroke->target.manager) return CommandResult::Failure("Foliage grows on a TerrainManager's cells only.");
    }
    else
    {
        // A Foliage brush paints its own layers whatever the tool's is.
        if (foliage) return CommandResult::Failure("This is a Foliage brush: name 'foliage' as the layer.", UsageError);
        stroke->settings.lushness = Lower(layer) == "lushness";
        if (!stroke->settings.lushness && !stroke->target.FindPaintLayer(layer, stroke->settings.layer, error))
            return CommandResult::Failure(error, UsageError);
    }
    stroke->what = (stroke->settings.invert ? "Erased " : "Painted ") + layer;
    return Start(context, arguments, stroke);
}

CommandOutcome Place(EditorCommandContext& context, const CommandArguments& arguments)
{
    auto stroke = std::make_shared<Stroke>(context, arguments);
    if (!stroke->target.Ok()) return CommandResult::Failure(stroke->target.error);
    std::string error;
    stroke->settings.tool = TerrainStrokeTool::Place;
    stroke->settings.strength = 1.f;
    if (!LoadBrush(context, arguments, *stroke, error) || !ReadStroke(arguments, *stroke, error))
        return CommandResult::Failure(error, UsageError);
    if (arguments.Has("prefab") == arguments.Has("brush"))
        return CommandResult::Failure("Give --prefab, or --brush with a placement section.", UsageError);
    if (arguments.Has("prefab"))
    {
        auto& scatter = stroke->scatter;
        scatter.prefab = ResolveAsset(context, arguments.String("prefab"), arguments.callerDirectory, error);
        if (scatter.prefab.empty()) return CommandResult::Failure(error);
        scatter.prefab = AssetReference(context, scatter.prefab);
        scatter.count = std::clamp(arguments.Integer("count", 1), 1, 64);
        scatter.alignToSurface = !arguments.Has("align") || arguments.Flag("align");
        scatter.randomYaw = !arguments.Has("random-yaw") || arguments.Flag("random-yaw");
        scatter.minScale = static_cast<float>(arguments.Number("min-scale", 1.));
        scatter.maxScale = static_cast<float>(arguments.Number("max-scale", scatter.minScale));
        scatter.layer = arguments.String("layer");
    }
    else if (!stroke->preset.terrain.placement.Any())
        return CommandResult::Failure("This brush has no placement section, so it places nothing.", UsageError);
    stroke->settings.objectLayer = arguments.String("layer");
    stroke->what = "Terrain objects";
    return Start(context, arguments, stroke);
}

CommandOutcome EditVolume(EditorCommandContext& context, const CommandArguments& arguments)
{
    auto stroke = std::make_shared<Stroke>(context, arguments);
    if (!stroke->target.Ok()) return CommandResult::Failure(stroke->target.error);
    if (!stroke->target.manager) return CommandResult::Failure("Volume edits need a TerrainManager; a single Terrain is heights only.");
    if (stroke->target.manager->cellDataDirectory.empty())
        return CommandResult::Failure("The TerrainManager keeps volume edits in files: set its cellDataDirectory first "
            "('engine component set " + ObjectPath(*stroke->target.root) + " TerrainManager.cellDataDirectory <folder>').");
    std::string error;
    auto& settings = stroke->settings;
    settings.tool = FindTool(VolumeTools, arguments.String("tool"));
    if (!LoadBrush(context, arguments, *stroke, error) || !ReadStroke(arguments, *stroke, error))
        return CommandResult::Failure(error, UsageError);
    settings.volumeDetail = arguments.Has("detail") ? std::atoi(arguments.String("detail").c_str()) : settings.volumeDetail;
    if (arguments.Has("mesh"))
    {
        settings.stampMesh = ResolveAsset(context, arguments.String("mesh"), arguments.callerDirectory, error);
        if (settings.stampMesh.empty()) return CommandResult::Failure(error);
        settings.stampMesh = AssetReference(context, settings.stampMesh);
    }
    if (arguments.Has("material"))
    {
        settings.stampMaterial = ResolveAsset(context, arguments.String("material"), arguments.callerDirectory, error);
        if (settings.stampMaterial.empty()) return CommandResult::Failure(error);
        settings.stampMaterial = AssetReference(context, settings.stampMaterial);
    }
    settings.stampScale = static_cast<float>(arguments.Number("scale", settings.stampScale));
    settings.stampSink = static_cast<float>(arguments.Number("sink", settings.stampSink));
    settings.stampBand = static_cast<float>(arguments.Number("band", settings.stampBand));
    if (arguments.Has("merge")) settings.stampMerge = arguments.Flag("merge");
    if (arguments.Has("carve")) settings.stampCarve = arguments.Flag("carve");
    if (settings.tool == TerrainStrokeTool::MeshStamp && settings.stampMesh.empty())
        return CommandResult::Failure("Which mesh? Give --mesh, or a --brush with one.", UsageError);
    stroke->what = "Terrain " + arguments.String("tool");
    return Start(context, arguments, stroke);
}

// ---- Regions ----------------------------------------------------------------
struct NamedOperation { const char* name; TerrainRegionOperation::Kind kind; };
constexpr NamedOperation Operations[]{ { "hydraulic", TerrainRegionOperation::Kind::Hydraulic },
    { "thermal", TerrainRegionOperation::Kind::Thermal }, { "smooth", TerrainRegionOperation::Kind::Smooth },
    { "noise", TerrainRegionOperation::Kind::Noise }, { "terrace", TerrainRegionOperation::Kind::Terrace },
    { "flatten", TerrainRegionOperation::Kind::Flatten }, { "raise", TerrainRegionOperation::Kind::Raise } };

bool ReadRegion(const CommandTerrain& target, const CommandArguments& arguments, TerrainRegionMask& mask, std::string& error)
{
    const auto local = [&](double x, double z)
    {
        const glm::dvec3 point = target.ToLocal({ x, 0., z });
        return glm::dvec2(point.x, point.z);
    };
    const float feather = static_cast<float>(std::max(0., arguments.Number("feather", 4.)));
    const int given = int(arguments.Has("rectangle")) + int(arguments.Has("ellipse")) + int(arguments.Has("circle")) +
        int(arguments.Has("polygon"));
    if (given != 1) { error = "Give one of --rectangle, --ellipse, --circle and --polygon."; return false; }
    std::vector<double> numbers;
    if (arguments.Has("circle"))
    {
        if (!ReadNumbers(arguments.String("circle"), 3, numbers) || numbers[2] <= 0.)
        { error = "--circle is its centre and radius: x,z,radius."; return false; }
        mask.shape = TerrainRegionMask::Shape::Circle;
        mask.center = local(numbers[0], numbers[1]);
        mask.halfSize = { numbers[2], numbers[2] };
        mask.feather = feather;
    }
    else if (arguments.Has("polygon"))
    {
        std::vector<glm::dvec2> points;
        for (const auto& word : SplitCommandLine(arguments.String("polygon")))
        {
            if (!ReadNumbers(word, 2, numbers)) { error = "--polygon is its corners: \"0,0 40,0 40,30\"."; return false; }
            points.push_back(local(numbers[0], numbers[1]));
        }
        if (points.size() < 3) { error = "--polygon needs three corners or more: \"0,0 40,0 40,30\"."; return false; }
        mask = TerrainRegionMask::Polygon(std::move(points), feather);
    }
    else
    {
        const bool ellipse = arguments.Has("ellipse");
        if (!ReadNumbers(arguments.String(ellipse ? "ellipse" : "rectangle"), 4, numbers))
        { error = "Two opposite corners: x1,z1,x2,z2."; return false; }
        mask = TerrainRegionMask::Box(local(numbers[0], numbers[1]), local(numbers[2], numbers[3]), ellipse, feather);
    }
    if (mask.Empty()) { error = "The region is empty."; return false; }
    return true;
}

CommandOutcome EditRegion(EditorCommandContext& context, const CommandArguments& arguments)
{
    Stroke stroke(context, arguments);      // for its target and brush; no dabs
    const CommandTerrain& target = stroke.target;
    if (!target.Ok()) return CommandResult::Failure(target.error);
    std::string error;
    TerrainRegionMask mask;
    if (!ReadRegion(target, arguments, mask, error) || !LoadBrush(context, arguments, stroke, error))
        return CommandResult::Failure(error, UsageError);
    const std::string name = arguments.String("operation");
    const auto strength = static_cast<float>(std::clamp(arguments.Number("strength", 1.), 0., 1.));
    const bool erase = arguments.Flag("erase");
    const auto* rules = stroke.settings.brush && stroke.preset.terrain.rules.Any() ? &stroke.preset.terrain.rules : nullptr;
    const auto begin = std::chrono::steady_clock::now();
    JsonValue data = JsonValue::MakeObject();
    bool changed = false;
    if (name == "place")
    {
        if (!stroke.settings.brush || !stroke.preset.terrain.placement.Any())
            return CommandResult::Failure("Placing needs a --brush with a placement section.", UsageError);
        uint32_t random = static_cast<uint32_t>(std::max(1, arguments.Integer("seed", 1))) * 0x9e3779b9u;
        const int objects = Engine::Components::ApplyPlacementRegion(*target.scene, target.manager, target.terrain,
            stroke.preset, mask, strength, arguments.String("layer"), erase, random);
        changed = objects > 0;
        data.Set("objects", JsonValue(objects));
    }
    else if (name == "paint")
    {
        int layer = Engine::Components::Terrain::LushnessLayer;
        if (Lower(arguments.String("layer")) != "lushness" && !target.FindPaintLayer(arguments.String("layer"), layer, error))
            return CommandResult::Failure(error, UsageError);
        changed = target.manager ? target.manager->PaintRegion(mask, strength, layer, erase, rules)
            : target.terrain->PaintRegion(mask, strength, layer, erase, 0., 0., rules);
    }
    else
    {
        TerrainRegionOperation operation;
        for (const auto& known : Operations) if (name == known.name) operation.kind = known.kind;
        const auto number = [&](const char* argument, float& value)
        { value = static_cast<float>(arguments.Number(argument, value)); };
        operation.strength = strength;
        number("amount", operation.amount);
        number("scale", operation.noiseScale);
        number("amplitude", operation.noiseAmplitude);
        number("step", operation.terraceStep);
        number("sharpness", operation.terraceSharpness);
        number("droplets", operation.dropletDensity);
        number("talus", operation.talusDegrees);
        operation.iterations = std::clamp(arguments.Integer("iterations", operation.iterations), 1, 200);
        operation.seed = static_cast<uint32_t>(std::max(1, arguments.Integer("seed", 1)));
        if (operation.kind == TerrainRegionOperation::Kind::Flatten)
        {
            if (!arguments.Has("height")) return CommandResult::Failure("Flatten to which --height?", UsageError);
            operation.height = static_cast<float>(target.ToLocal({ 0., arguments.Number("height"), 0. }).y);
        }
        const bool realign = arguments.Flag("realign");
        changed = target.manager ? target.manager->EditRegion(mask, operation, realign)
            : target.terrain->EditRegion(mask, operation, realign);
    }
    if (!changed) return CommandResult::Failure("Nothing changed: the region misses the terrain, is like that already, "
        "or a brush's rules keep it out.");
    const double milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
    data.Set("milliseconds", JsonValue(std::round(milliseconds)));
    const std::string count = data.Has("objects") ? ", " + Counted(static_cast<size_t>(data["objects"].AsInt()), "object") +
        (erase ? " removed" : " placed") : "";
    return FinishTerrainEdit(context, target, "Terrain region " + name + count + " on " + ObjectPath(*target.root),
        std::move(data));
}

std::vector<CommandArgument> StrokeArguments(std::vector<CommandArgument> arguments)
{
    for (CommandArgument argument : std::vector<CommandArgument>{
        { "points", ArgumentType::String, "the stroke's points in world metres: x,z on the ground, or x,y,z", true, true, true },
        TerrainArgument(),
        { "radius", ArgumentType::Number, "metres (3)" },
        { "strength", ArgumentType::Number, "per dab, 0 to 1 (0.25); raising, the metres at the centre" },
        { "hardness", ArgumentType::Number, "the share of the radius at full strength (0.5)" },
        { "falloff", ArgumentType::String, "past it (smooth)", false, false, false, { "hard", "linear", "smooth" } },
        { "brush", ArgumentType::String, "a .brush asset: its tip, rules and settings; the options here win" },
        { "yaw", ArgumentType::Number, "the brush's turn in degrees" },
        { "spacing", ArgumentType::Number, "metres between dabs (a quarter of the radius, or the brush's own)" },
        { "passes", ArgumentType::Integer, "how often the stroke is repeated (1)" },
        { "seed", ArgumentType::Integer, "for what is random; the same seed gives the same result (1)" } })
        arguments.push_back(std::move(argument));
    return arguments;
}
}

void RegisterTerrainStrokeCommands()
{
    Command command;
    command.name = "terrain.sculpt";
    command.help = "Draws a sculpting stroke along points, as the Scene View's brushes do. One undo step.";
    command.arguments = StrokeArguments({ { "tool", ArgumentType::String, "the brush", true, true, false, Names(SculptTools) } });
    for (CommandArgument argument : std::vector<CommandArgument>{
        { "height", ArgumentType::Number, "flatten, stamp: the level in world metres (the ground at the first point)" },
        { "realign", ArgumentType::Boolean, "tilt objects that stood along the ground to the new one" },
        { "stamp-height", ArgumentType::Number, "stamp: the relief's height times this" },
        { "backed", ArgumentType::Boolean, "stamp: build only against terrain behind the shape" },
        { "amplitude", ArgumentType::Number, "noise: metres (2)" },
        { "scale", ArgumentType::Number, "noise: the size of its bumps in metres (40)" },
        { "step", ArgumentType::Number, "terrace: the height of a step in metres (4)" },
        { "talus", ArgumentType::Number, "weather: the steepest slope that holds, in degrees (35)" } })
        command.arguments.push_back(std::move(argument));
    command.examples = { "terrain sculpt raise 10,20 18,24 --radius 6 --strength 0.5 --passes 4",
        "terrain sculpt flatten 40,-12 --radius 10 --strength 1 --height 3.5" };
    command.changesData = true;
    RegisterEditorCommand(command, Sculpt);

    command = {};
    command.name = "terrain.paint";
    command.help = "Paints a ground layer, lushness or a Foliage brush's plants along points. One undo step.";
    command.arguments = StrokeArguments({ { "layer", ArgumentType::String,
        "a layer's number or material, 'lushness', or 'foliage' with a Foliage brush", true, true } });
    command.arguments.push_back({ "erase", ArgumentType::Boolean, "take it away instead" });
    command.examples = { "terrain paint rock 10,20 30,25 --radius 4 --strength 1" };
    command.changesData = true;
    RegisterEditorCommand(command, PaintGround);

    command = {};
    command.name = "terrain.place";
    command.help = "Places objects on the ground along points, or removes them: a prefab, or a Place brush's assets.";
    command.arguments = StrokeArguments({});
    for (CommandArgument argument : std::vector<CommandArgument>{
        { "prefab", ArgumentType::String, "the prefab to place" },
        { "count", ArgumentType::Integer, "with --prefab: objects per dab, spread over the radius; a single one stands on the point (1)" },
        { "min-scale", ArgumentType::Number, "with --prefab (1)" },
        { "max-scale", ArgumentType::Number, "with --prefab (the same)" },
        { "align", ArgumentType::Boolean, "with --prefab: stand along the surface (yes)" },
        { "random-yaw", ArgumentType::Boolean, "with --prefab (yes)" },
        { "layer", ArgumentType::String, "the object layer (the prefab's, else Objects)" },
        { "erase", ArgumentType::Boolean, "remove the prefab, or thin the brush's assets" } })
        command.arguments.push_back(std::move(argument));
    command.examples = { "terrain place 10,20 40,20 --prefab Trees/oak.prefab --spacing 8 --max-scale 1.3",
        "terrain place 0,0 --brush Brushes/forest.brush --radius 25" };
    command.changesData = true;
    RegisterEditorCommand(command, Place);

    command = {};
    command.name = "terrain.volume";
    command.help = "Adds rock, carves, levels, refines or presses a mesh into the ground (caves, overhangs).";
    command.arguments = StrokeArguments({ { "tool", ArgumentType::String, "which tool", true, true, false, Names(VolumeTools) } });
    for (CommandArgument argument : std::vector<CommandArgument>{
        { "height", ArgumentType::Number, "the points' height in world metres (the ground)" },
        { "detail", ArgumentType::String, "how much finer it is sampled near the camera (1)", false, false, false, { "1", "2", "4" } },
        { "mesh", ArgumentType::String, "mesh: the mesh asset, one at each point" },
        { "material", ArgumentType::String, "mesh: its material (the one beside the mesh)" },
        { "scale", ArgumentType::Number, "mesh: its size times this (1)" },
        { "sink", ArgumentType::Number, "mesh: metres below the point (0)" },
        { "merge", ArgumentType::Boolean, "mesh: draw it and join the ground to its border (yes)" },
        { "band", ArgumentType::Number, "mesh: the width of that join in metres (1)" },
        { "carve", ArgumentType::Boolean, "mesh: cut its shape out instead" } })
        command.arguments.push_back(std::move(argument));
    command.examples = { "terrain volume carve 10,4,20 24,3,26 --radius 3",
        "terrain volume mesh 12,40 --mesh Rocks/arch.mesh --sink 0.5 --yaw 30" };
    command.changesData = true;
    RegisterEditorCommand(command, EditVolume);

    command = {};
    command.name = "terrain.region";
    command.help = "Runs an operation once over a region of the ground, as the Select tool's Apply does.";
    std::vector<std::string> operations;
    for (const auto& operation : Operations) operations.push_back(operation.name);
    operations.push_back("paint");
    operations.push_back("place");
    command.arguments = {
        { "operation", ArgumentType::String, "what to do", true, true, false, operations },
        TerrainArgument(),
        { "rectangle", ArgumentType::String, "x1,z1,x2,z2 in world metres" },
        { "ellipse", ArgumentType::String, "inside x1,z1,x2,z2" },
        { "circle", ArgumentType::String, "x,z,radius" },
        { "polygon", ArgumentType::String, "its corners: \"0,0 40,0 40,30\"" },
        { "feather", ArgumentType::Number, "the soft edge inside it, in metres (4)" },
        { "strength", ArgumentType::Number, "how much of the result replaces the ground, 0 to 1 (1)" },
        { "amount", ArgumentType::Number, "raise: metres, below 0 to lower (1)" },
        { "height", ArgumentType::Number, "flatten: the level in world metres" },
        { "iterations", ArgumentType::Integer, "smooth, thermal (4)" },
        { "scale", ArgumentType::Number, "noise: the size of its bumps in metres (40)" },
        { "amplitude", ArgumentType::Number, "noise: metres (2)" },
        { "step", ArgumentType::Number, "terrace: the height of a step in metres (4)" },
        { "sharpness", ArgumentType::Number, "terrace: 0 to 1 (0.7)" },
        { "droplets", ArgumentType::Number, "hydraulic: drops per square metre (0.5)" },
        { "talus", ArgumentType::Number, "thermal: the steepest slope that holds, in degrees (35)" },
        { "layer", ArgumentType::String, "paint: a layer or 'lushness'; place: the object layer" },
        { "brush", ArgumentType::String, "place: what to place; paint: whose rules limit it" },
        { "erase", ArgumentType::Boolean, "paint, place: take away instead" },
        { "realign", ArgumentType::Boolean, "tilt objects that stood along the ground to the new one" },
        { "seed", ArgumentType::Integer, "for what is random (1)" } };
    command.examples = { "terrain region raise --circle 20,30,15 --feather 8 --amount 5",
        "terrain region hydraulic --rectangle 0,0,120,90 --droplets 1",
        "terrain region paint --polygon \"0,0 40,0 40,30\" --layer rock" };
    command.changesData = true;
    RegisterEditorCommand(command, EditRegion);
}
}
