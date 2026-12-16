#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/Mesh/ObjectCombine.h"
#include "Editor/Core/View/Views/HierarchyView.h"
#include "Editor/State/EditorState.h"

namespace Engine::Editor
{
using namespace Engine::Commands;

namespace
{
// Both tools work on the Hierarchy selection, in its order. Empty when done,
// else why not.
std::string SelectNamed(EditorCommandContext& context, const CommandArguments& arguments)
{
    if (!arguments.Has("objects")) return {};
    std::string error;
    auto* scene = CommandScene(context, error);
    if (!scene) return error;
    auto objects = FindObjects(*scene, arguments.Strings("objects"), error);
    if (objects.empty()) return error;
    if (!context.state.GetHierarchy()) return "This editor has no Hierarchy.";
    context.state.GetHierarchy()->SetSelectedObjects(std::move(objects));
    return {};
}

CommandOutcome Finished(EditorCommandContext& context, const CommandArguments& arguments,
    const Engine::Core::Object* root, const std::string& report)
{
    if (!root) return CommandResult::Failure(report);
    JsonValue data = JsonValue::MakeObject();
    data.Set("object", JsonValue(ObjectPath(*root)));
    return SaveAfter(context, FinishEdit(context, report, std::move(data)), arguments.Flag("save"));
}

CommandOutcome Combine(EditorCommandContext& context, const CommandArguments& arguments)
{
    if (const std::string problem = SelectNamed(context, arguments); !problem.empty()) return CommandResult::Failure(problem);
    if (arguments.Flag("preview"))
    {
        const auto preview = context.state.PreviewMeshCombine();
        if (!preview.problem.empty()) return CommandResult::Failure(preview.problem);
        JsonValue data = JsonValue::MakeObject();
        data.Set("parts", JsonValue(static_cast<double>(preview.parts)));
        data.Set("materials", JsonValue(static_cast<double>(preview.materials)));
        data.Set("mergedMaterials", JsonValue(static_cast<double>(preview.mergedMaterials)));
        data.Set("triangles", JsonValue(static_cast<double>(preview.triangles)));
        data.Set("levels", JsonValue(static_cast<double>(preview.levels)));
        data.Set("skipped", JsonValue(static_cast<double>(preview.skipped)));
        return CommandResult::Success(Counted(preview.parts, "mesh part") + ", " + Counted(preview.materials, "material") + " (" +
            std::to_string(preview.mergedMaterials) + " with --merge-materials), " + Counted(preview.triangles, "triangle") + ", " +
            Counted(preview.levels, "LOD level") + ", " + std::to_string(preview.skipped) + " skipped", std::move(data));
    }
    EditorState::MeshCombineSettings settings;
    settings.name = arguments.String("name");
    if (arguments.Flag("delete-originals")) settings.originals = ObjectCombineSettings::Originals::Delete;
    const std::string pivot = arguments.String("pivot");
    if (pivot == "first") settings.pivot = ObjectCombineSettings::Pivot::FirstSelected;
    if (pivot == "world") settings.pivot = ObjectCombineSettings::Pivot::WorldOrigin;
    if (arguments.Has("weld")) settings.geometry.weldVertices = arguments.Flag("weld");
    settings.geometry.weldDistance = static_cast<float>(arguments.Number("weld-distance", settings.geometry.weldDistance));
    if (arguments.Has("remove-hidden-faces")) settings.geometry.removeHiddenFaces = arguments.Flag("remove-hidden-faces");
    if (arguments.Has("colliders")) settings.keepColliders = arguments.Flag("colliders");
    if (arguments.Has("lods")) settings.combineLods = arguments.Flag("lods");
    settings.mergeMaterials = arguments.Flag("merge-materials");
    settings.atlas.maxAtlasSize = arguments.Integer("atlas-size", settings.atlas.maxAtlasSize);
    settings.atlas.maxCellSize = arguments.Integer("cell-size", settings.atlas.maxCellSize);
    settings.atlas.padding = arguments.Integer("padding", settings.atlas.padding);
    std::string report;
    const auto* root = context.state.CombineSelectionIntoMesh(settings, report);
    return Finished(context, arguments, root, report);
}

CommandOutcome Boolean(EditorCommandContext& context, const CommandArguments& arguments)
{
    if (const std::string problem = SelectNamed(context, arguments); !problem.empty()) return CommandResult::Failure(problem);
    EditorState::MeshBooleanSettings settings;
    const std::string operation = arguments.String("operation");
    settings.operation = operation == "union" ? MeshBooleanOperation::Union
        : operation == "intersect" ? MeshBooleanOperation::Intersect : MeshBooleanOperation::Difference;
    settings.geometry.cutFacesUseTargetMaterial = arguments.Flag("target-material");
    if (arguments.Flag("delete-originals")) settings.originals = ObjectCombineSettings::Originals::Delete;
    settings.name = arguments.String("name");
    std::string report;
    const auto* root = context.state.BooleanSelection(settings, report);
    return Finished(context, arguments, root, report);
}
}

void RegisterMeshCommands()
{
    const CommandArgument name{ "name", ArgumentType::String, "the result's name (default: the first object's)" };
    const CommandArgument remove{ "delete-originals", ArgumentType::Boolean, "delete the originals instead of disabling them" };
    const CommandArgument save{ "save", ArgumentType::Boolean, "save the scene afterwards" };
    Command command;
    command.name = "mesh.combine";
    command.help = "Combines objects into one mesh per material, written next to the scene (Tools > Combine into mesh).";
    command.arguments = {
        { "objects", ArgumentType::String, "by name or path (default: the selection)", false, true, true },
        { "preview", ArgumentType::Boolean, "only say what would be combined" }, name, remove,
        { "pivot", ArgumentType::String, "the result's origin (default: bottom)", false, false, false, { "bottom", "first", "world" } },
        { "merge-materials", ArgumentType::Boolean, "merge materials that differ only in colours and textures" },
        { "weld", ArgumentType::Boolean, "merge equal corners (--no-weld)" },
        { "weld-distance", ArgumentType::Number, "in metres (default 0.0005)" },
        { "remove-hidden-faces", ArgumentType::Boolean, "drop faces between touching parts (--no-remove-hidden-faces)" },
        { "colliders", ArgumentType::Boolean, "copy the parts' colliders (--no-colliders)" },
        { "lods", ArgumentType::Boolean, "a LOD level per level of the parts (--no-lods)" },
        { "atlas-size", ArgumentType::Integer, "largest atlas side in pixels (default 2048)" },
        { "cell-size", ArgumentType::Integer, "largest share of one material (default 1024)" },
        { "padding", ArgumentType::Integer, "pixels around each cell (default 4)" }, save };
    command.examples = { "mesh combine Wall1 Wall2 Roof --name House", "mesh combine --preview" };
    command.changesData = true;
    RegisterEditorCommand(command, Combine);

    command = {};
    command.name = "mesh.boolean";
    command.help = "Union, difference or intersect of objects; the first is the target (Tools > Mesh boolean).";
    command.arguments = {
        { "operation", ArgumentType::String, "what to do", true, true, false, { "union", "difference", "intersect" } },
        { "objects", ArgumentType::String, "the target, then the others (default: the selection)", false, true, true },
        { "target-material", ArgumentType::Boolean, "cut faces take the target's material" }, name, remove, save };
    command.examples = { "mesh boolean difference Wall Door" };
    command.changesData = true;
    RegisterEditorCommand(command, Boolean);
}
}
