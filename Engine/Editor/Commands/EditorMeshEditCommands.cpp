#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/Components/Materials/Material.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Renderers/IEditorRenderer.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Editor/Commands/EditorCommandTerrain.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/Mesh/MeshEditGeometry.h"
#include "Editor/Core/Paint/ImagePaint.h"
#include "Editor/Core/Paint/MaterialPaintSlot.h"
#include "Editor/Core/Paint/MeshUvUnwrap.h"
#include "Editor/Core/Paint/SurfaceTextureStroke.h"
#include "Editor/Core/Paint/VertexColorStroke.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/GameBuildManager.h"
#include "Editor/State/EditorState.h"
#include "Editor/State/EditorViewState.h"
#include "Editor/State/EditorStateDocuments.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <numeric>

// Mesh mode: selecting vertices, edges and faces, the modelling tools, UV
// unwrap, vertex colours and texture paint. Positions are in the mesh's own space. Elements
// are numbered from 0, as in Mesh mode's Element slider.
namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Components::Mesh;
using Engine::Core::Object;

// Mesh mode of the document with focus. A friend of EditorState, whose mesh
// sessions are private to its panels; each edit is an undo step of the mesh.
struct MeshEditing
{
    EditorState& state;
    Engine::Scene::Scene* scene = nullptr;
    EditorState::MeshEditSession* session = nullptr;
    Mesh* mesh = nullptr;
    std::string error;

    // Enters Mesh mode on the named object when there is one; else the mesh
    // that is being edited.
    MeshEditing(const EditorCommandContext& context, const CommandArguments& arguments) : state(context.state)
    {
        const PlayState play = context.build.GetPlayState();
        if (play != PlayState::Stopped && play != PlayState::BuildFailed) { error = "Stop Play mode first."; return; }
        if (state.m_activeAnimationDocument) { error = "An animation editor has focus. Close it with 'engine animation close', or click the scene."; return; }
        scene = CommandScene(context, error);
        if (!scene) return;
        session = state.ActiveMeshEditSession();
        if (arguments.Has("object"))
        {
            Object* object = FindObject(*scene, arguments.String("object"), error);
            if (!object) return;
            if (!state.ResolveMeshForSelection(object)) { error = ObjectPath(*object) + " has no mesh, and neither has anything below it."; return; }
            state.SelectObject(object);
            if (!session->enabled)
            {
                if (auto* skeleton = state.ActiveSkeletonEditSession(); skeleton && skeleton->enabled)
                    state.SetSkeletonEditMode(scene, *skeleton, *session, false);
                state.SetMeshEditMode(scene, *session, true);
            }
        }
        if (!session->enabled) { error = "No mesh is being edited. 'engine mesh edit <object>' starts."; return; }
        state.SyncMeshEditSelection(scene, *session);
        mesh = session->activeMesh;
        if (!mesh) error = "The selected object has no mesh. Name one: 'engine mesh edit <object>'.";
    }
    bool Ok() const { return error.empty(); }

    size_t Count(int mode) const
    {
        const size_t corners = mesh->GetIndices().empty() ? mesh->GetVertices().size() : mesh->GetIndices().size();
        return mode == 0 ? mesh->GetVertices().size() : mode == 1 ? Edges().size() : corners / 3;
    }
    const std::vector<std::pair<uint32_t, uint32_t>>& Edges() const { return state.CachedMeshEdges(*session, *mesh); }
    // Undo steps back texture strokes while Mesh mode paints textures.
    void LeaveTexturePaint() const
    {
        if (!session->vertexPaintMode || session->paintTarget != 1) return;
        state.FinishTexturePaintStroke(*session);
        session->vertexPaintMode = false;
    }
    void Select(int mode, std::vector<uint32_t> elements) const
    {
        LeaveTexturePaint();
        session->selectionMode = mode;
        session->selectedElement = elements.empty() ? 0 : elements.front();
        session->selectedElements = std::move(elements);
        session->gizmoDragging = false;
        session->gizmoStartPositions.clear();
        session->toolError.clear();
        if (auto* renderer = state.GetRenderer()) renderer->MarkDirty();
    }
    bool Apply(MeshEditGeometry&& geometry) const { LeaveTexturePaint(); return state.ApplyMeshEditGeometry(*session, std::move(geometry)); }
    // The material slot's texture, its pixels in the session; null with the
    // reason in the session's toolError.
    std::shared_ptr<Engine::Components::Texture> OpenTexture(int slot, int& uvSet) const
    {
        state.FinishVertexPaintStroke(*session);
        state.FinishTexturePaintStroke(*session);
        session->toolError.clear();
        const int last = std::exchange(session->textureSlot, slot);
        auto texture = state.OpenPaintTexture(*session, *mesh, uvSet);
        if (!texture) session->textureSlot = last;
        return texture;
    }
    // Saves the painted pixels as one stroke. False with the reason in toolError.
    bool FinishTexture(std::vector<uint8_t>&& before) const
    {
        session->vertexPaintMode = true;
        session->paintTarget = 1;
        session->texturePainting = session->textureStrokeChanged = true;
        session->textureStrokeBefore = std::move(before);
        state.FinishTexturePaintStroke(*session);
        return session->toolError.empty();
    }
    bool Save() const { return state.SaveMeshEditSession(*session); }
    void Leave() const { state.SetMeshEditMode(scene, *session, false); }
};

namespace
{
const std::vector<std::string> Modes{ "vertex", "edge", "face" };
const std::vector<std::string> Plurals{ "vertices", "edges", "faces" };
const std::vector<std::string> Falloffs{ "smooth", "sphere", "linear", "sharp" };
const std::vector<std::string> Axes{ "x", "y", "z" };

int IndexOf(const std::vector<std::string>& names, const std::string& name)
{
    const auto found = std::find(names.begin(), names.end(), name);
    return found == names.end() ? -1 : static_cast<int>(found - names.begin());
}

std::string Elements(size_t count, int mode)
{
    return std::to_string(count) + " " + (count == 1 ? Modes : Plurals)[static_cast<size_t>(mode)];
}

glm::vec3 Position(const Mesh::Vertex& vertex) { return { vertex.pos[0], vertex.pos[1], vertex.pos[2] }; }
std::array<float, 3> Array(const glm::dvec3& value)
{ return { static_cast<float>(value.x), static_cast<float>(value.y), static_cast<float>(value.z) }; }
JsonValue Rounded(const glm::vec3& value) { return Vector(glm::round(glm::dvec3(value) * 1e4) / 1e4); }

// x,y,z of an argument, or the fallback. False with the reason in error.
bool ReadVector(const CommandArguments& arguments, const char* name, glm::dvec3& value, std::string& error)
{
    if (!arguments.Has(name) || ParseVector(arguments.String(name), value)) return true;
    error = "--" + std::string(name) + " needs three numbers: 0,1,0.";
    return false;
}

JsonValue Describe(const MeshEditing& target)
{
    glm::vec3 low(INFINITY), high(-INFINITY);
    for (const auto& vertex : target.mesh->GetVertices()) { low = glm::min(low, Position(vertex)); high = glm::max(high, Position(vertex)); }
    JsonValue data = JsonValue::MakeObject();
    data.Set("object", JsonValue(target.mesh->Owner ? ObjectPath(*target.mesh->Owner) : std::string()));
    data.Set("file", JsonValue(target.session->savePath));
    for (int mode = 0; mode < 3; ++mode) data.Set(Plurals[static_cast<size_t>(mode)], JsonValue(static_cast<int>(target.Count(mode))));
    data.Set("low", Rounded(low));
    data.Set("high", Rounded(high));
    data.Set("morphTargets", JsonValue(target.mesh->HasMorphTargets()));
    data.Set("selection", JsonValue(Modes[static_cast<size_t>(target.session->selectionMode)]));
    JsonValue selected = JsonValue::MakeArray();
    for (const uint32_t id : target.session->selectedElements) selected.Push(JsonValue(static_cast<int>(id)));
    data.Set("selected", std::move(selected));
    data.Set("unsaved", JsonValue(target.session->dirty));
    data.Set("undoSteps", JsonValue(static_cast<int>(target.session->undo.size())));
    return data;
}

CommandResult Finish(const MeshEditing& target, const std::string& text)
{
    if (auto* console = target.state.GetConsole())
        console->AddLog(ConsoleView::Level::Info, "[Mesh] " + text + (target.mesh->Owner ? " (" + ObjectPath(*target.mesh->Owner) + ")" : ""));
    return CommandResult::Success(text + (target.session->dirty ? " Not saved yet: 'engine mesh save'." : ""), Describe(target));
}

CommandOutcome Edit(EditorCommandContext& context, const CommandArguments& arguments)
{
    const MeshEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const JsonValue data = Describe(target);
    std::string text = data["object"].AsString() + "  " + (target.session->savePath.empty() ? "(no file yet)" : target.session->savePath) +
        (target.session->dirty ? " (unsaved)" : "") + "\n";
    for (int mode = 0; mode < 3; ++mode) text += (mode ? ", " : "") + Elements(target.Count(mode), mode);
    text += "; from " + ValueText(data["low"]) + " to " + ValueText(data["high"]) + (target.mesh->HasMorphTargets()
        ? "\nIt has morph targets: only transform, paint and select work." : "") +
        "\nSelected: " + Elements(target.session->selectedElements.size(), target.session->selectionMode);
    return CommandResult::Success(text, data);
}

CommandOutcome Save(EditorCommandContext& context, const CommandArguments& arguments)
{
    const MeshEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const bool dirty = target.session->dirty;
    if (dirty && !target.Save()) return CommandResult::Failure("The mesh could not be saved. 'engine problems' may say why.");
    return CommandResult::Success(dirty ? "Saved " + target.session->savePath + ". Every object that uses the file shows it."
        : "No unsaved mesh edits.");
}

CommandOutcome Close(EditorCommandContext& context, const CommandArguments& arguments)
{
    const MeshEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    if (arguments.Flag("save") && target.session->dirty && !target.Save())
        return CommandResult::Failure("The mesh could not be saved. 'engine problems' may say why.");
    const bool dirty = target.session->dirty;
    target.Leave();
    return CommandResult::Success(std::string("Left Mesh mode.") + (dirty ? " The mesh is unsaved; saving the scene saves it." : ""));
}

// ---- Selecting -------------------------------------------------------------------

CommandOutcome Select(EditorCommandContext& context, const CommandArguments& arguments)
{
    const MeshEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const int mode = IndexOf(Modes, arguments.String("what"));
    const size_t count = target.Count(mode);
    const auto geometry = MeshEditGeometry::FromMesh(*target.mesh);
    std::string error;
    std::vector<uint32_t> found;
    const bool listed = arguments.Has("ids");
    if (!ReadRanges(arguments.Strings("ids"), count, found, error)) return CommandResult::Failure(error, UsageError);

    std::vector<double> box, sphere;
    glm::dvec3 facing(0.);
    if (arguments.Has("box") && !ReadNumbers(arguments.String("box"), 6, box)) return CommandResult::Failure("--box needs x1,y1,z1,x2,y2,z2.", UsageError);
    if (arguments.Has("sphere") && !ReadNumbers(arguments.String("sphere"), 4, sphere)) return CommandResult::Failure("--sphere needs x,y,z,radius.", UsageError);
    if (!ReadVector(arguments, "facing", facing, error)) return CommandResult::Failure(error, UsageError);
    if (arguments.Has("facing") && (mode != 2 || glm::length(facing) < 1e-6)) return CommandResult::Failure("--facing needs a direction, and is for faces.", UsageError);
    if (arguments.Flag("boundary") && mode != 1) return CommandResult::Failure("--boundary is for edges.", UsageError);
    const double angle = arguments.Number("angle", 30.);
    const bool tested = !box.empty() || !sphere.empty() || arguments.Has("facing") || arguments.Flag("boundary");
    if (!listed && !tested && !arguments.Flag("all") && !arguments.Flag("invert") && !arguments.Flag("none"))
        return CommandResult::Failure("Say which: numbers, --all, --none, --box, --sphere, --facing, --boundary or --invert.", UsageError);

    std::map<std::pair<uint32_t, uint32_t>, int> uses;
    if (arguments.Flag("boundary"))
        for (size_t face = 0; face + 2 < geometry.indices.size(); face += 3)
            for (size_t corner = 0; corner < 3; ++corner)
            {
                const uint32_t a = geometry.indices[face + corner], b = geometry.indices[face + (corner + 1) % 3];
                ++uses[{ std::min(a, b), std::max(a, b) }];
            }
    const auto edges = mode == 1 ? geometry.EdgeList() : std::vector<std::pair<uint32_t, uint32_t>>{};
    if (tested || arguments.Flag("all"))
        for (uint32_t id = 0; id < count; ++id)
        {
            // Each test must hold; an edge or face is inside with all its vertices.
            std::array<uint32_t, 3> corners{ id, id, id };
            if (mode == 1) corners = { edges[id].first, edges[id].second, edges[id].second };
            if (mode == 2) corners = { geometry.indices[id * 3], geometry.indices[id * 3 + 1], geometry.indices[id * 3 + 2] };
            bool fits = true;
            for (const uint32_t corner : corners)
            {
                const glm::dvec3 point(Position(geometry.vertices[corner]));
                for (int axis = 0; axis < 3 && !box.empty(); ++axis)
                    fits = fits && point[axis] >= std::min(box[axis], box[axis + 3]) - 1e-5 && point[axis] <= std::max(box[axis], box[axis + 3]) + 1e-5;
                if (!sphere.empty()) fits = fits && glm::distance(point, glm::dvec3(sphere[0], sphere[1], sphere[2])) <= sphere[3] + 1e-5;
            }
            if (fits && arguments.Has("facing"))
            {
                const glm::vec3 a = Position(geometry.vertices[corners[0]]);
                const glm::dvec3 normal(glm::cross(Position(geometry.vertices[corners[1]]) - a, Position(geometry.vertices[corners[2]]) - a));
                const double length = glm::length(normal);
                fits = length > 1e-12 && glm::dot(normal / length, glm::normalize(facing)) >= std::cos(glm::radians(angle)) - 1e-6;
            }
            if (fits && arguments.Flag("boundary"))
                fits = uses[{ std::min(edges[id].first, edges[id].second), std::max(edges[id].first, edges[id].second) }] == 1;
            if (fits) found.push_back(id);
        }

    const auto& current = target.session->selectedElements;
    std::vector<char> chosen(count, 0);
    if (mode == target.session->selectionMode && (arguments.Flag("add") || arguments.Flag("remove") || (arguments.Flag("invert") && !listed && !tested)))
        for (const uint32_t id : current) if (id < count) chosen[id] = 1;
    for (const uint32_t id : found) chosen[id] = arguments.Flag("remove") ? 0 : 1;
    if (arguments.Flag("invert")) for (char& value : chosen) value = !value;
    std::vector<uint32_t> selected;
    for (uint32_t id = 0; id < count; ++id) if (chosen[id]) selected.push_back(id);
    const std::string text = "Selected " + Elements(selected.size(), mode) + " of " + std::to_string(count) + ".";
    target.Select(mode, std::move(selected));
    return CommandResult::Success(text, Describe(target));
}

// The selected elements, each with its points.
CommandOutcome List(EditorCommandContext& context, const CommandArguments& arguments)
{
    const MeshEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const int mode = target.session->selectionMode;
    const size_t limit = static_cast<size_t>(std::max(1, arguments.Integer("limit", 50)));
    const auto geometry = MeshEditGeometry::FromMesh(*target.mesh);
    std::string text = "Selected " + Elements(target.session->selectedElements.size(), mode) + ":";
    JsonValue list = JsonValue::MakeArray();
    for (const uint32_t id : target.session->selectedElements)
    {
        if (list.ArraySize() >= limit) { text += "\n(more; raise --limit)"; break; }
        JsonValue item = JsonValue::MakeObject(), vertices = JsonValue::MakeArray(), points = JsonValue::MakeArray();
        text += "\n" + std::to_string(id) + " ";
        for (const uint32_t vertex : geometry.SelectionVertices(mode, { id }))
        {
            const auto& stored = geometry.vertices[vertex];
            vertices.Push(JsonValue(static_cast<int>(vertex)));
            points.Push(Rounded(Position(stored)));
            text += " " + ValueText(Rounded(Position(stored)));
            if (mode == 0)
            {
                JsonValue color = JsonValue::MakeArray();
                for (const float value : stored.color) color.Push(JsonValue(std::round(value * 1e3) / 1e3));
                text += "  colour " + ValueText(color);
                item.Set("color", std::move(color));
            }
        }
        item.Set("id", JsonValue(static_cast<int>(id)));
        item.Set("vertices", std::move(vertices));
        item.Set("points", std::move(points));
        list.Push(std::move(item));
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("selection", JsonValue(Modes[static_cast<size_t>(mode)]));
    data.Set("elements", std::move(list));
    return CommandResult::Success(text, std::move(data));
}

// ---- Editing ----------------------------------------------------------------------

// What a tool works on and why it may refuse, as the Mesh Tools panel has them.
struct Tool
{
    const char* name;
    const char* does;       // "Extruded" 1 face
    int mode;               // -1: any selection
    bool one;               // exactly one element
    const char* problem;
};
const Tool Tools[]{
    { "move", "Moved", -1, false, "The scale must be above 0." },
    { "extrude", "Extruded", 2, true, "It needs a face with an area and an --amount that is not 0." },
    { "inset", "Inset", 2, true, "It needs an --amount between 0 and 1." },
    { "split", "Split", 1, true, "Select an edge to split." },
    { "bevel", "Bevelled", 1, true, "It needs an inner edge between two faces, and an --amount below 0.5." },
    { "loop-cut", "Cut a loop through", 1, true, "It needs an edge of a strip of flat quads." },
    { "fill", "Filled the hole between", 1, false, "It needs one flat, convex loop of open edges ('mesh select edge --boundary')." },
    { "bridge", "Bridged", 1, false, "It needs two loops of open edges with as many edges each." },
    { "weld", "Welded", 0, false, "It needs two vertices or more, and a face that remains." },
    { "duplicate", "Duplicated", 2, false, "Select faces to duplicate." },
    { "delete", "Deleted", -1, false, "At least one face must remain." },
    { "subdivide", "Subdivided", 2, false, "Select faces to subdivide." },
    { "dissolve", "Dissolved", -2, false, "It needs inner vertices, or edges between two faces, in a roughly flat area." },
    { "mirror", "Mirrored", 2, false, "Select faces to mirror." },
    { "smooth", "Smoothed", -1, false, "Select inner vertices; open edges stay unless --no-keep-boundary." },
    { "bisect", "Cut", -3, false, "The plane misses the mesh, or a side would be empty." } };

CommandOutcome RunTool(EditorCommandContext& context, const CommandArguments& arguments)
{
    const MeshEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const std::string name = arguments.String("tool");
    const Tool& tool = *std::find_if(std::begin(Tools), std::end(Tools), [&](const Tool& candidate) { return name == candidate.name; });
    auto& session = *target.session;
    const int mode = session.selectionMode;
    const auto selected = session.selectedElements;
    if (target.mesh->HasMorphTargets() && name != "move")
        return CommandResult::Failure("The mesh has morph targets: its vertices and faces cannot be added or removed.");
    if (tool.mode >= 0 && mode != tool.mode)
        return CommandResult::Failure(name + " works on " + Plurals[static_cast<size_t>(tool.mode)] + ". Select some with 'engine mesh select " + Modes[static_cast<size_t>(tool.mode)] + "'.");
    if (tool.mode == -2 && mode == 2) return CommandResult::Failure("dissolve works on vertices or edges.");
    if (tool.mode != -3 && selected.empty()) return CommandResult::Failure("Nothing is selected. 'engine mesh select' chooses.");
    if (tool.one && selected.size() != 1) return CommandResult::Failure(name + " works on one element; " + std::to_string(selected.size()) + " are selected.");

    std::string error;
    glm::dvec3 move(0.), rotate(0.), scale(1.), pivot(0.), normal(0., 1., 0.), point(0.);
    if (!ReadVector(arguments, "by", move, error) || !ReadVector(arguments, "rotate", rotate, error) || !ReadVector(arguments, "pivot", pivot, error) ||
        !ReadVector(arguments, "normal", normal, error) || !ReadVector(arguments, "point", point, error))
        return CommandResult::Failure(error, UsageError);
    if (arguments.Has("scale") && !ParseVector(arguments.String("scale"), scale))
    {
        std::vector<double> all;
        if (!ReadNumbers(arguments.String("scale"), 1, all)) return CommandResult::Failure("--scale needs one number or three: 1,2,1.", UsageError);
        scale = glm::dvec3(all.front());
    }
    const auto amount = [&](double fallback) { return static_cast<float>(arguments.Number("amount", fallback)); };
    auto geometry = MeshEditGeometry::FromMesh(*target.mesh);
    glm::vec3 centre(0.f);
    const auto vertices = geometry.SelectionVertices(mode, selected);
    for (const uint32_t id : vertices) centre += Position(geometry.vertices[id]) / static_cast<float>(vertices.size());
    const uint32_t first = selected.empty() ? 0 : selected.front();

    bool done = false;
    if (name == "move")
    {
        // The session's own numbers stay what the panel's fields show.
        const MeshEditGeometry::SoftSelection soft{ static_cast<float>(std::max(0., arguments.Number("soft"))),
            std::max(0, IndexOf(Falloffs, arguments.String("falloff"))), IndexOf(Axes, arguments.String("symmetry")) };
        done = geometry.TransformSelection(mode, selected, Array(move), Array(rotate), Array(scale),
            arguments.Has("pivot") ? 3 : 0, Array(pivot), 0.f, 0.f, 0.f, &soft);
    }
    else if (name == "extrude") done = geometry.ExtrudeFace(first, amount(.25));
    else if (name == "inset") done = geometry.InsetFace(first, amount(.2));
    else if (name == "split") done = geometry.SplitEdge(first);
    else if (name == "bevel") done = geometry.BevelEdge(first, amount(.15));
    else if (name == "loop-cut") done = geometry.LoopCut(first);
    else if (name == "fill") done = geometry.FillBoundary(selected);
    else if (name == "bridge") done = geometry.BridgeBoundaries(selected);
    else if (name == "weld") done = geometry.WeldVertices(selected);
    else if (name == "duplicate") done = geometry.DuplicateFaces(selected, Array(move));
    else if (name == "delete") done = geometry.DeleteSelection(mode, selected);
    else if (name == "subdivide") done = geometry.Subdivide(selected);
    else if (name == "dissolve") done = mode == 0 ? geometry.DissolveVertices(selected) : geometry.DissolveEdges(selected);
    else if (name == "mirror")
        done = geometry.MirrorFaces(selected, std::max(0, IndexOf(Axes, arguments.String("axis"))), Array(pivot),
            !arguments.Has("weld") || arguments.Flag("weld"));
    else if (name == "smooth")
        done = geometry.Smooth(mode, selected, amount(.5), std::clamp(arguments.Integer("iterations", 3), 1, 50), arguments.Flag("relax"),
            !arguments.Has("keep-boundary") || arguments.Flag("keep-boundary"));
    else if (name == "bisect")
    {
        if (glm::length(normal) < 1e-6) return CommandResult::Failure("--normal needs a direction.", UsageError);
        const std::string keep = arguments.String("keep");
        const bool faces = arguments.Flag("selected");
        if (faces && (mode != 2 || selected.empty() || (!keep.empty() && keep != "both")))
            return CommandResult::Failure("--selected cuts selected faces and keeps both sides.", UsageError);
        done = geometry.Bisect(Array(arguments.Has("point") || !faces ? point : glm::dvec3(centre)), Array(glm::normalize(normal)),
            keep == "front" ? 1 : keep == "back" ? 2 : 0, !arguments.Has("fill") || arguments.Flag("fill"), faces ? &selected : nullptr);
    }
    const std::string before = std::to_string(target.Count(0)) + " vertices and " + std::to_string(target.Count(2)) + " faces";
    if (!done || !target.Apply(std::move(geometry))) return CommandResult::Failure(name + " did not work. " + tool.problem);
    session.toolError.clear();
    const std::string after = std::to_string(target.Count(0)) + " vertices and " + std::to_string(target.Count(2)) + " faces";
    return Finish(target, std::string(tool.does) + " " + (tool.mode == -3 && !arguments.Flag("selected") ? std::string("the mesh") : Elements(selected.size(), mode)) +
        (before == after ? "." : ": " + before + " are now " + after + ". Elements may have new numbers."));
}

CommandOutcome Unwrap(EditorCommandContext& context, const CommandArguments& arguments)
{
    const MeshEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    if (target.mesh->HasMorphTargets()) return CommandResult::Failure("The mesh has morph targets: unwrapping would add vertices.");
    const int set = arguments.Integer("uv-set");
    const double angle = arguments.Number("angle", 65.);
    if (set < 0 || set > 1 || !(angle >= 1.) || angle > 180.) return CommandResult::Failure("--uv-set is 0 or 1, --angle 1 to 180.", UsageError);
    std::vector<std::pair<uint32_t, uint32_t>> seams;
    if (arguments.Flag("seams"))
    {
        if (target.session->selectionMode != 1) return CommandResult::Failure("--seams cuts at the selected edges; select some with 'engine mesh select edge'.");
        for (const uint32_t id : target.session->selectedElements) if (id < target.Edges().size()) seams.push_back(target.Edges()[id]);
    }
    auto geometry = MeshEditGeometry::FromMesh(*target.mesh);
    if (!Paint::UnwrapMeshUv(geometry.vertices, geometry.indices, set, static_cast<float>(angle), seams) || !target.Apply(std::move(geometry)))
        return CommandResult::Failure("Could not unwrap this mesh. Check for faces without an area.");
    target.session->toolError.clear();
    return Finish(target, "Unwrapped UV " + std::to_string(set) + ".");
}

CommandOutcome PaintColors(EditorCommandContext& context, const CommandArguments& arguments)
{
    const MeshEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    std::vector<double> channels;
    if (!ReadNumbers(arguments.String("color"), 4, channels) && !ReadNumbers(arguments.String("color"), 3, channels))
        return CommandResult::Failure("--color needs r,g,b or r,g,b,a from 0 to 1.", UsageError);
    Paint::VertexColorBrush brush;
    brush.alpha = channels.size() == 4;
    for (size_t channel = 0; channel < channels.size(); ++channel) brush.color[channel] = static_cast<float>(std::clamp(channels[channel], 0., 1.));
    brush.radius = static_cast<float>(arguments.Number("radius", .1));
    brush.strength = static_cast<float>(std::clamp(arguments.Number("strength", 1.), 0., 1.));
    brush.hardness = static_cast<float>(std::clamp(arguments.Number("hardness", .5), 0., 1.));
    brush.falloff = std::max(0, IndexOf({ "hard", "linear", "smooth" }, arguments.Has("falloff") ? arguments.String("falloff") : "smooth"));
    brush.mirrorX = arguments.Flag("mirror-x");
    if (!(brush.radius > 0.f)) return CommandResult::Failure("--radius is above 0.", UsageError);
    std::string error;
    std::vector<glm::vec3> points;
    if (!ParsePoints(arguments.Strings("points"), points, error)) return CommandResult::Failure(error, UsageError);
    const bool masked = points.empty() || arguments.Flag("selected");
    auto geometry = MeshEditGeometry::FromMesh(*target.mesh);
    std::vector<char> mask;
    if (masked)
    {
        mask.assign(geometry.vertices.size(), 0);
        for (const uint32_t id : geometry.SelectionVertices(target.session->selectionMode, target.session->selectedElements)) mask[id] = 1;
    }
    const size_t painted = points.empty() ? Paint::FillVertexColors(geometry.vertices, brush, mask)
        : Paint::StrokeVertexColors(geometry.vertices, brush, points, mask);
    if (!painted) return CommandResult::Failure(points.empty() ? "The selection has that colour already, or nothing is selected."
        : "No vertex is within --radius of the stroke" + std::string(masked ? " and selected." : "."));
    if (!target.Apply(std::move(geometry))) return CommandResult::Failure("The colours could not be set on this mesh.");
    return Finish(target, "Painted " + Elements(painted, 0) + ".");
}

// ---- Texture paint ---------------------------------------------------------------

const std::vector<std::string> Slots{ "base-color", "metallic-roughness", "normal", "occlusion", "emissive", "height" };

CommandOutcome ListTextures(EditorCommandContext& context, const CommandArguments& arguments)
{
    const MeshEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const auto* material = target.mesh->Owner ? target.mesh->Owner->GetComponent<Engine::Components::Material>() : nullptr;
    if (!material) return CommandResult::Failure("The mesh's object has no Material.");
    std::string text;
    JsonValue list = JsonValue::MakeArray();
    for (size_t slot = 0; slot < Slots.size(); ++slot)
    {
        int uvSet = 0;
        const auto texture = Paint::PaintTextureForSlot(*material, static_cast<int>(slot), uvSet);
        const std::string file = texture ? texture->GetFilePath() : std::string();
        const bool paintable = std::filesystem::path(file).extension() == ".png" && (uvSet == 0 || uvSet == 1);
        JsonValue item = JsonValue::MakeObject();
        item.Set("slot", JsonValue(Slots[slot]));
        item.Set("file", JsonValue(file));
        item.Set("uvSet", JsonValue(uvSet));
        item.Set("paintable", JsonValue(paintable));
        text += (text.empty() ? "" : "\n") + Slots[slot] + std::string(20 - Slots[slot].size(), ' ') + (file.empty() ? "(none)" : file + "  UV " + std::to_string(uvSet));
        if (paintable && texture->Load())
        {
            item.Set("width", JsonValue(static_cast<int>(texture->GetWidth())));
            item.Set("height", JsonValue(static_cast<int>(texture->GetHeight())));
            text += "  " + std::to_string(texture->GetWidth()) + " x " + std::to_string(texture->GetHeight());
        }
        else if (!file.empty()) text += "  (not paintable: painting needs a PNG and UV 0 or 1)";
        list.Push(std::move(item));
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("textures", std::move(list));
    data.Set("undoSteps", JsonValue(static_cast<int>(target.session->textureUndo.size())));
    return CommandResult::Success(text, std::move(data));
}

CommandOutcome PaintTexture(EditorCommandContext& context, const CommandArguments& arguments)
{
    const MeshEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    const bool erase = arguments.Flag("erase"), fill = arguments.Flag("fill");
    std::vector<double> channels;
    if (!erase && !ReadNumbers(arguments.String("color"), 4, channels) && !ReadNumbers(arguments.String("color"), 3, channels))
        return CommandResult::Failure("--color needs r,g,b or r,g,b,a from 0 to 1; or use --erase.", UsageError);
    Paint::SurfaceTextureBrush brush;
    for (size_t channel = 0; channel < channels.size(); ++channel)
        brush.color[channel] = static_cast<uint8_t>(std::lround(std::clamp(channels[channel], 0., 1.) * 255.));
    brush.radius = static_cast<float>(arguments.Number("radius", .1));
    brush.strength = static_cast<float>(std::clamp(arguments.Number("strength", 1.), 0., 1.));
    brush.hardness = static_cast<float>(std::clamp(arguments.Number("hardness", .5), 0., 1.));
    brush.falloff = std::max(0, IndexOf({ "hard", "linear", "smooth" }, arguments.Has("falloff") ? arguments.String("falloff") : "smooth"));
    brush.erase = erase;
    brush.alphaLock = arguments.Flag("alpha-lock");
    if (!(brush.radius > 0.f)) return CommandResult::Failure("--radius is above 0.", UsageError);
    std::string error;
    std::vector<glm::vec3> points;
    if (!ParsePoints(arguments.Strings("points"), points, error)) return CommandResult::Failure(error, UsageError);
    if (fill && (erase || brush.alphaLock || arguments.Flag("mirror-x") || points.empty()))
        return CommandResult::Failure("--fill needs points, and goes without --erase, --alpha-lock and --mirror-x.", UsageError);

    auto& session = *target.session;
    std::vector<char> mask;
    if (points.empty() || arguments.Flag("selected"))
    {
        if (session.selectionMode != 2 || session.selectedElements.empty())
            return CommandResult::Failure("Without points, and with --selected, the selected faces are painted. 'engine mesh select face' chooses.");
        mask.assign(target.Count(2), 0);
        for (const uint32_t id : session.selectedElements) if (id < mask.size()) mask[id] = 1;
    }
    const int slot = arguments.Has("slot") ? IndexOf(Slots, arguments.String("slot")) : session.textureSlot;
    const auto texture = target.OpenTexture(slot, brush.uvSet);
    if (!texture) return CommandResult::Failure(session.toolError + " 'engine mesh textures' lists them.");
    auto& pixels = session.texturePaintPixels;
    std::vector<uint8_t> before = pixels;
    const uint32_t width = session.texturePaintWidth, height = session.texturePaintHeight;
    const Paint::TextureFaces<Mesh::Vertex> faces{ target.mesh->GetVertices(), target.mesh->GetIndices(), brush.uvSet };
    bool touched = points.empty(), changed = false;
    if (fill)
        for (const glm::vec3& point : points)
        {
            const auto surface = Paint::NearestSurface(faces, point, brush.radius);
            if (!surface || (!mask.empty() && !mask[surface->face])) continue;
            const size_t texel = Paint::TexelAt(surface->uv, width, height);
            touched = true;
            changed |= Paint::Fill(pixels, width, height, static_cast<uint32_t>(texel % width), static_cast<uint32_t>(texel / width),
                static_cast<float>(arguments.Number("tolerance", .05)), brush.color);
        }
    else
    {
        std::unordered_map<size_t, float> coverage;
        if (points.empty()) Paint::CoverTextureFaces(faces, width, height, brush, mask, coverage);
        else touched = Paint::CoverTextureStroke(faces, width, height, points, brush, mask, coverage);
        if (arguments.Flag("mirror-x"))
        {
            for (glm::vec3& point : points) point.x = -point.x;
            touched = Paint::CoverTextureStroke(faces, width, height, points, brush, mask, coverage) || touched;
        }
        changed = Paint::BlendTextureCoverage(pixels, coverage, brush.color, brush.erase, brush.alphaLock);
    }
    if (!touched) return CommandResult::Failure("No point is within --radius of the mesh. Points are in its own space: 'engine mesh list' shows where elements are.");
    if (!changed) return CommandResult::Failure("No pixel changed: they have that colour already, or the stroke is smaller than one.");
    size_t count = 0;
    for (size_t offset = 0; offset < pixels.size(); offset += 4) count += std::memcmp(&pixels[offset], &before[offset], 4) != 0;
    if (!target.FinishTexture(std::move(before))) return CommandResult::Failure(session.toolError);
    const std::string text = "Painted " + std::to_string(count) + " of " + std::to_string(pixels.size() / 4) + " pixels of " + session.texturePaintPath +
        " (" + Slots[static_cast<size_t>(slot)] + ") and saved it.";
    if (auto* console = context.state.GetConsole()) console->AddLog(ConsoleView::Level::Info, "[Mesh] " + text);
    JsonValue data = JsonValue::MakeObject();
    data.Set("file", JsonValue(session.texturePaintPath));
    data.Set("slot", JsonValue(Slots[static_cast<size_t>(slot)]));
    data.Set("pixels", JsonValue(static_cast<double>(count)));
    data.Set("undoSteps", JsonValue(static_cast<int>(session.textureUndo.size())));
    return CommandResult::Success(text + " 'engine edit undo' takes it back.", std::move(data));
}

CommandOutcome TextureColor(EditorCommandContext& context, const CommandArguments& arguments)
{
    const MeshEditing target(context, arguments);
    if (!target.Ok()) return CommandResult::Failure(target.error);
    std::string error, text;
    std::vector<glm::vec3> points;
    if (!ParsePoints(arguments.Strings("points"), points, error)) return CommandResult::Failure(error, UsageError);
    auto& session = *target.session;
    int uvSet = 0;
    const int slot = arguments.Has("slot") ? IndexOf(Slots, arguments.String("slot")) : session.textureSlot;
    if (!target.OpenTexture(slot, uvSet)) return CommandResult::Failure(session.toolError + " 'engine mesh textures' lists them.");
    const Paint::TextureFaces<Mesh::Vertex> faces{ target.mesh->GetVertices(), target.mesh->GetIndices(), uvSet };
    JsonValue list = JsonValue::MakeArray();
    for (const glm::vec3& point : points)
    {
        const auto surface = Paint::NearestSurface(faces, point, INFINITY);
        if (!surface) return CommandResult::Failure("The mesh has no face with UVs.");
        const size_t texel = Paint::TexelAt(surface->uv, session.texturePaintWidth, session.texturePaintHeight);
        JsonValue color = JsonValue::MakeArray(), item = JsonValue::MakeObject();
        for (size_t channel = 0; channel < 4; ++channel) color.Push(JsonValue(std::round(session.texturePaintPixels[texel * 4 + channel] / 255. * 1e3) / 1e3));
        item.Set("point", Vector(glm::dvec3(point)));
        item.Set("face", JsonValue(static_cast<int>(surface->face)));
        item.Set("x", JsonValue(static_cast<int>(texel % session.texturePaintWidth)));
        item.Set("y", JsonValue(static_cast<int>(texel / session.texturePaintWidth)));
        text += (text.empty() ? "" : "\n") + ValueText(item["point"]) + "  colour " + ValueText(color) + "  face " + std::to_string(surface->face) +
            ", pixel " + std::to_string(item["x"].AsInt()) + "," + std::to_string(item["y"].AsInt());
        item.Set("color", std::move(color));
        list.Push(std::move(item));
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("file", JsonValue(session.texturePaintPath));
    data.Set("points", std::move(list));
    return CommandResult::Success(text, std::move(data));
}

void Add(const char* name, const char* help, std::vector<CommandArgument> arguments, EditorCommandHandler handler, std::vector<std::string> examples, bool changes)
{
    arguments.push_back({ "object", ArgumentType::String, "the object to edit (the one being edited)" });
    Command command;
    command.name = name;
    command.help = help;
    command.arguments = std::move(arguments);
    command.examples = std::move(examples);
    command.changesData = changes;
    RegisterEditorCommand(std::move(command), std::move(handler));
}
}

void RegisterMeshEditCommands()
{
    Command edit;
    edit.name = "mesh.edit";
    edit.help = "Starts Mesh mode on an object and shows its mesh; without one, shows the mesh being edited.";
    edit.arguments = { { "object", ArgumentType::String, "its path, name or #id", false, true } };
    edit.examples = { "mesh edit Crate" };
    RegisterEditorCommand(edit, Edit);

    Add("mesh.save", "Saves the mesh's file.", {}, Save, {}, true);
    Add("mesh.close", "Leaves Mesh mode. Undo then steps through scene edits again.",
        { { "save", ArgumentType::Boolean, "save the mesh first" } }, Close, {}, false);
    Add("mesh.select", "Selects vertices, edges or faces by number or by place, in the mesh's own space.",
        { { "what", ArgumentType::String, "which elements", true, true, false, Modes },
            { "ids", ArgumentType::String, "numbers from 0, or ranges like 4-9", false, true, true },
            { "all", ArgumentType::Boolean, "every one" }, { "none", ArgumentType::Boolean, "no one" },
            { "box", ArgumentType::String, "wholly inside x1,y1,z1,x2,y2,z2" }, { "sphere", ArgumentType::String, "wholly inside x,y,z,radius" },
            { "facing", ArgumentType::String, "faces that look in the direction x,y,z" },
            { "angle", ArgumentType::Number, "how far from --facing, in degrees (30)" },
            { "boundary", ArgumentType::Boolean, "edges of one face only: holes and borders" },
            { "add", ArgumentType::Boolean, "keep what is selected" }, { "remove", ArgumentType::Boolean, "take them out of the selection" },
            { "invert", ArgumentType::Boolean, "the others instead" } }, Select,
        { "mesh select face --facing 0,1,0 --angle 10", "mesh select vertex --box -1,0,-1,1,0.2,1", "mesh select edge --boundary" }, false);
    Add("mesh.list", "Shows the selected elements and their points.", { { "limit", ArgumentType::Integer, "how many (50)" } }, List, {}, false);
    std::vector<std::string> tools;
    for (const Tool& tool : Tools) tools.push_back(tool.name);
    Add("mesh.tool", "Runs a modelling tool on the selection, as its button in Mesh mode does.",
        { { "tool", ArgumentType::String, "which tool", true, true, false, tools },
            { "by", ArgumentType::String, "move, duplicate: x,y,z" }, { "rotate", ArgumentType::String, "move: x,y,z in degrees" },
            { "scale", ArgumentType::String, "move: one number or x,y,z" },
            { "pivot", ArgumentType::String, "move: x,y,z (the selection's middle); mirror: a point of the plane (0,0,0)" },
            { "soft", ArgumentType::Number, "move: vertices this near follow" },
            { "falloff", ArgumentType::String, "move: how they follow", false, false, false, Falloffs },
            { "symmetry", ArgumentType::String, "move: the other side moves too", false, false, false, Axes },
            { "amount", ArgumentType::Number, "extrude: distance (0.25); inset (0.2); bevel: width (0.15); smooth: strength (0.5)" },
            { "axis", ArgumentType::String, "mirror: across which axis (x)", false, false, false, Axes },
            { "weld", ArgumentType::Boolean, "mirror: join the seam (yes)" },
            { "iterations", ArgumentType::Integer, "smooth: 1 to 50 (3)" }, { "relax", ArgumentType::Boolean, "smooth: even the spacing, keep the shape" },
            { "keep-boundary", ArgumentType::Boolean, "smooth: leave open edges (yes)" },
            { "normal", ArgumentType::String, "bisect: the plane's direction (0,1,0)" },
            { "point", ArgumentType::String, "bisect: a point of the plane (0,0,0; with --selected, the selection's middle)" },
            { "keep", ArgumentType::String, "bisect: which side stays (both)", false, false, false, { "both", "front", "back" } },
            { "fill", ArgumentType::Boolean, "bisect: close the cut (yes)" },
            { "selected", ArgumentType::Boolean, "bisect: cut only the selected faces, as the knife does" } }, RunTool,
        { "mesh tool extrude --amount 0.5", "mesh tool move --by 0,0.2,0 --soft 1 --symmetry x", "mesh tool bisect --normal 1,0,0 --point 0,0,0 --keep front" }, true);
    Add("mesh.unwrap", "Unwraps the mesh's UVs and packs the islands.",
        { { "uv-set", ArgumentType::Integer, "0 or 1 (0)" }, { "angle", ArgumentType::Number, "cut where faces bend more than this, in degrees (65)" },
            { "seams", ArgumentType::Boolean, "cut at the selected edges too" } }, Unwrap, { "mesh unwrap --uv-set 1 --angle 50" }, true);
    Add("mesh.paint", "Paints vertex colours along points in the mesh's own space, or fills the selection.",
        { { "color", ArgumentType::String, "r,g,b or r,g,b,a, each 0 to 1", true }, { "radius", ArgumentType::Number, "the brush's, in mesh units (0.1)" },
            { "strength", ArgumentType::Number, "0 to 1 (1)" }, { "hardness", ArgumentType::Number, "the part of the radius at full strength (0.5)" },
            { "falloff", ArgumentType::String, "its edge (smooth)", false, false, false, { "hard", "linear", "smooth" } },
            { "mirror-x", ArgumentType::Boolean, "paint the other side too" }, { "selected", ArgumentType::Boolean, "only selected elements" },
            { "points", ArgumentType::String, "the stroke: x,y,z ...; none fills the selection", false, true, true } }, PaintColors,
        { "mesh paint 0,1,0 0.5,1,0 --color 1,0,0 --radius 0.3", "mesh paint --color 0.2,0.2,0.2" }, true);
    const CommandArgument slot{ "slot", ArgumentType::String, "the material's texture (the last one used, else base-color)", false, false, false, Slots };
    Add("mesh.textures", "Lists the material's textures and which of them can be painted.", {}, ListTextures, {}, false);
    Add("mesh.texture-color", "Shows a texture's colour on the surface nearest to points in the mesh's own space.",
        { { "points", ArgumentType::String, "x,y,z ...", true, true, true }, slot }, TextureColor, { "mesh texture-color 0,1,0" }, false);
    Add("mesh.texture-paint", "Paints a texture along points in the mesh's own space, or over the selected faces, and saves its file.",
        { { "color", ArgumentType::String, "r,g,b or r,g,b,a, each 0 to 1" }, { "erase", ArgumentType::Boolean, "take the alpha away instead" }, slot,
            { "radius", ArgumentType::Number, "the brush's, in mesh units (0.1)" }, { "strength", ArgumentType::Number, "0 to 1 (1)" },
            { "hardness", ArgumentType::Number, "the part of the radius at full strength (0.5)" },
            { "falloff", ArgumentType::String, "its edge (smooth)", false, false, false, { "hard", "linear", "smooth" } },
            { "mirror-x", ArgumentType::Boolean, "paint the other side too" }, { "alpha-lock", ArgumentType::Boolean, "keep the alpha, and leave clear pixels" },
            { "selected", ArgumentType::Boolean, "only selected faces" }, { "fill", ArgumentType::Boolean, "fill the like-coloured area of the image at each point" },
            { "tolerance", ArgumentType::Number, "fill: how alike, 0 to 1 (0.05)" },
            { "points", ArgumentType::String, "the stroke: x,y,z ...; none paints the selected faces", false, true, true } }, PaintTexture,
        { "mesh texture-paint 0,1,0 0.5,1,0 --color 1,0,0 --radius 0.2", "mesh texture-paint --color 0.5,0.5,0.5" }, true);
}
}
