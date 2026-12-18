#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/Components/Sprite/Tilemap.h"
#include "Core/Rendering/Sprites/TilesetAsset.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/Core/View/Views/PropertiesView.h"
#include "Editor/Core/View/Views/SceneView.h"
#include "Editor/State/EditorState.h"

#include <algorithm>
#include <filesystem>
#include <sstream>

namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Components::Tilemap;
using Engine::Core::Object;
namespace fs = std::filesystem;

namespace
{
void Log(EditorCommandContext& context, ConsoleView::Level level, const std::string& text)
{
    if (ConsoleView* console = context.state.GetConsole()) console->AddLog(level, "[Tilemap] " + text);
}

// The object's Tilemap, or the reason there is none.
Tilemap* FindTilemap(EditorCommandContext& context, const std::string& name, Object*& object, std::string& error)
{
    Engine::Scene::Scene* scene = CommandScene(context, error);
    object = scene ? FindObject(*scene, name, error) : nullptr;
    if (!object) return nullptr;
    auto* tilemap = object->GetComponent<Tilemap>();
    if (!tilemap)
        error = ObjectPath(*object) + " has no Tilemap. 'engine component add " + ObjectPath(*object) +
            " Tilemap' adds one, 'engine object create Tilemap' makes a new object with one.";
    return tilemap;
}

// "3,4" as a cell.
bool ParseCell(const std::string& text, glm::ivec2& cell)
{
    char comma = 0;
    std::istringstream stream(text);
    return static_cast<bool>(stream >> cell.x >> comma >> cell.y) && comma == ',' && stream.peek() == EOF;
}

std::string Describe(const Tilemap& tilemap)
{
    std::string text = std::to_string(tilemap.GetTileCount()) + " tiles in " +
        std::to_string(tilemap.GetChunkCount()) + " chunks";
    glm::ivec2 minimum, maximum;
    if (tilemap.GetTileBounds(minimum, maximum))
        text += ", cells " + std::to_string(minimum.x) + "," + std::to_string(minimum.y) + " to " +
            std::to_string(maximum.x) + "," + std::to_string(maximum.y);
    const glm::ivec2 grid = tilemap.GetTilesetGrid();
    text += "; tileset " + (tilemap.tileset.empty() ? std::string("(none)") : tilemap.tileset);
    if (grid.x > 0) text += " (" + std::to_string(grid.x) + " x " + std::to_string(grid.y) + " tiles, 0 to " +
        std::to_string(grid.x * grid.y - 1) + ")";
    else if (!tilemap.tileset.empty()) text += " (not loaded yet, or it failed: see 'engine problems')";
    return text;
}

CommandOutcome CreateTileset(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string error;
    const std::string image = ResolveAsset(context, arguments.String("image"), arguments.callerDirectory, error);
    if (image.empty()) return CommandResult::Failure(error);
    const fs::path typed = fs::u8path(arguments.String("path"));
    // Only a name: beside the image.
    const std::string folder = typed.has_parent_path()
        ? ResolveAsset(context, typed.parent_path().string(), arguments.callerDirectory, error)
        : fs::u8path(image).parent_path().u8string();
    if (folder.empty()) return CommandResult::Failure(error);
    fs::path path = fs::u8path(folder) / typed.filename();
    if (path.extension() != ".tileset") path += ".tileset";
    if (fs::exists(path) && !arguments.Flag("overwrite"))
        return CommandResult::Failure(path.u8string() + " exists; --overwrite replaces it.");

    Engine::Rendering::TilesetAsset tileset;
    std::error_code relativeError;
    const fs::path relative = fs::relative(fs::u8path(image), path.parent_path(), relativeError);
    tileset.image = relativeError || relative.empty() ? image : relative.generic_u8string();
    tileset.tileWidth = arguments.Integer("tile-width", 16);
    tileset.tileHeight = arguments.Integer("tile-height", tileset.tileWidth);
    tileset.margin = arguments.Integer("margin", 0);
    tileset.spacing = arguments.Integer("spacing", 0);
    if (tileset.tileWidth < 1 || tileset.tileHeight < 1 || tileset.margin < 0 || tileset.spacing < 0)
        return CommandResult::Failure("Tiles need a size of at least 1 pixel; margin and spacing 0 or more.", UsageError);
    if (!tileset.SaveAs(path.u8string())) return CommandResult::Failure("Could not write " + path.u8string());
    const std::string reference = fs::u8path(AssetReference(context, path.u8string())).generic_u8string();
    const std::string text = "Wrote " + reference + ": " + tileset.image + " in " +
        std::to_string(tileset.tileWidth) + " x " + std::to_string(tileset.tileHeight) + " pixel tiles";
    Log(context, ConsoleView::Level::Info, text);
    JsonValue data = JsonValue::MakeObject();
    data.Set("path", JsonValue(reference));
    return CommandResult::Success(text + "\n'engine component set <object> Tilemap.tileset " + reference + "' uses it.",
        std::move(data));
}

// A .tileset of the project, loaded; empty with the reason in error.
bool LoadTileset(EditorCommandContext& context, const CommandArguments& arguments, Engine::Rendering::TilesetAsset& tileset,
    std::string& error)
{
    const std::string path = ResolveAsset(context, arguments.String("tileset"), arguments.callerDirectory, error);
    if (path.empty()) return false;
    if (!tileset.Load(path)) { error = path + " is not a tileset."; return false; }
    return true;
}

std::string DescribeTileset(EditorCommandContext& context, const Engine::Rendering::TilesetAsset& tileset, JsonValue& data)
{
    using Engine::Rendering::TilesetAsset;
    std::string text = AssetReference(context, tileset.GetPath()) + ": " + tileset.image + ", " +
        std::to_string(tileset.tileWidth) + " x " + std::to_string(tileset.tileHeight) + " pixel tiles, margin " +
        std::to_string(tileset.margin) + ", spacing " + std::to_string(tileset.spacing) + "\n";
    JsonValue animations = JsonValue::MakeArray(), groups = JsonValue::MakeArray();
    for (const auto& animation : tileset.animations)
    {
        const std::string frames = TilesetAsset::FormatTiles(animation.frames.data(), animation.frames.size());
        char fps[32];
        std::snprintf(fps, sizeof(fps), "%g", animation.fps);
        text += "  animation: tile " + std::to_string(animation.tile) + " shows " + frames + " at " + fps + " fps\n";
        JsonValue entry = JsonValue::MakeObject();
        entry.Set("tile", JsonValue(animation.tile));
        entry.Set("frames", JsonValue(frames));
        entry.Set("fps", JsonValue(animation.fps));
        animations.Push(std::move(entry));
    }
    for (const auto& group : tileset.autoTiles)
    {
        const std::string tiles = TilesetAsset::FormatTiles(group.tiles.data(), group.tiles.size());
        text += "  auto-tile " + group.name + (group.corners ? " (47, with corners): " : " (16, by sides): ") + tiles + "\n";
        JsonValue entry = JsonValue::MakeObject();
        entry.Set("name", JsonValue(group.name));
        entry.Set("tiles", JsonValue(tiles));
        groups.Push(std::move(entry));
    }
    data.Set("image", JsonValue(tileset.image));
    data.Set("tileWidth", JsonValue(tileset.tileWidth));
    data.Set("tileHeight", JsonValue(tileset.tileHeight));
    data.Set("animations", std::move(animations));
    data.Set("autoTiles", std::move(groups));
    return text;
}

CommandOutcome GetTileset(EditorCommandContext& context, const CommandArguments& arguments)
{
    Engine::Rendering::TilesetAsset tileset;
    std::string error;
    if (!LoadTileset(context, arguments, tileset, error)) return CommandResult::Failure(error);
    JsonValue data = JsonValue::MakeObject();
    return CommandResult::Success(DescribeTileset(context, tileset, data), std::move(data));
}

CommandOutcome SetTilesetAnimation(EditorCommandContext& context, const CommandArguments& arguments)
{
    Engine::Rendering::TilesetAsset tileset;
    std::string error;
    if (!LoadTileset(context, arguments, tileset, error)) return CommandResult::Failure(error);
    const int tile = arguments.Integer("tile");
    auto found = std::find_if(tileset.animations.begin(), tileset.animations.end(),
        [&](const auto& animation) { return animation.tile == tile; });
    std::string what;
    if (arguments.Flag("remove"))
    {
        if (found == tileset.animations.end()) return CommandResult::Failure("Tile " + std::to_string(tile) + " has no animation.");
        tileset.animations.erase(found);
        what = "Removed the animation of tile " + std::to_string(tile);
    }
    else
    {
        std::vector<int> frames;
        if (!Engine::Rendering::TilesetAsset::ParseTiles(arguments.String("frames"), frames) || frames.empty())
            return CommandResult::Failure("Frames are tile numbers separated by commas, like 4,5,6,7.", UsageError);
        if (found == tileset.animations.end()) found = tileset.animations.emplace(tileset.animations.end());
        found->tile = tile;
        found->frames = frames;
        found->fps = static_cast<float>(std::max(arguments.Number("fps", found->fps), 0.01));
        what = "Tile " + std::to_string(tile) + " shows " + arguments.String("frames");
    }
    if (!tileset.Save()) return CommandResult::Failure("Could not write " + tileset.GetPath());
    Log(context, ConsoleView::Level::Info, AssetReference(context, tileset.GetPath()) + ": " + what);
    JsonValue data = JsonValue::MakeObject();
    return CommandResult::Success(what + "\n" + DescribeTileset(context, tileset, data), std::move(data));
}

// The blob set's order: for each index, the neighbours of the group (TilesetAsset::BlobMask).
CommandOutcome ListBlobMasks(EditorCommandContext&, const CommandArguments&)
{
    static constexpr const char* names[8] = { "up", "up-right", "right", "down-right", "down", "down-left", "left", "up-left" };
    std::string text = "The 47 tiles of a blob auto-tile group (a corner counts only when both sides beside it do):\n";
    JsonValue list = JsonValue::MakeArray();
    for (int index = 0; index < Engine::Rendering::TilesetAsset::BlobTileCount; ++index)
    {
        const int mask = Engine::Rendering::TilesetAsset::BlobMask(index);
        std::string around;
        for (int bit = 0; bit < 8; ++bit)
            if (mask & (1 << bit)) around += (around.empty() ? "" : ", ") + std::string(names[bit]);
        text += "  " + std::to_string(index) + " (mask " + std::to_string(mask) + "): " + (around.empty() ? "alone" : around) + "\n";
        JsonValue entry = JsonValue::MakeObject();
        entry.Set("index", JsonValue(index));
        entry.Set("mask", JsonValue(mask));
        entry.Set("neighbours", JsonValue(around));
        list.Push(std::move(entry));
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("masks", std::move(list));
    return CommandResult::Success(text, std::move(data));
}

CommandOutcome SetTilesetAutoTile(EditorCommandContext& context, const CommandArguments& arguments)
{
    Engine::Rendering::TilesetAsset tileset;
    std::string error;
    if (!LoadTileset(context, arguments, tileset, error)) return CommandResult::Failure(error);
    const std::string name = arguments.String("name");
    const int index = tileset.FindAutoTileGroup(name);
    std::string what;
    if (arguments.Flag("remove"))
    {
        if (index < 0) return CommandResult::Failure("The tileset has no auto-tile group '" + name + "'.");
        tileset.autoTiles.erase(tileset.autoTiles.begin() + index);
        what = "Removed the auto-tile group " + name;
    }
    else
    {
        std::vector<int> tiles;
        if (!Engine::Rendering::TilesetAsset::ParseTiles(arguments.String("tiles"), tiles) || tiles.empty() ||
            tiles.size() > Engine::Rendering::TilesetAsset::BlobTileCount)
            return CommandResult::Failure("Give 1 to 16 tiles, by which neighbours are of the group: up 1 + right 2 + down 4 "
                "+ left 8 (index 0 alone, 15 surrounded), or up to 47 for the blob set with corners (--corners; "
                "`tileset masks` lists its order); -1 for one another tile stands in for.", UsageError);
        Engine::Rendering::TilesetAsset::AutoTileGroup group;
        group.name = name;
        group.Assign(tiles, arguments.Flag("corners"));
        if (index < 0) tileset.autoTiles.push_back(group);
        else tileset.autoTiles[size_t(index)] = group;
        what = "Auto-tile group " + name + " has " + std::to_string(tiles.size()) + " tiles" +
            (group.corners ? " (blob set, with corners)" : " (by sides)");
    }
    if (!tileset.Save()) return CommandResult::Failure("Could not write " + tileset.GetPath());
    Log(context, ConsoleView::Level::Info, AssetReference(context, tileset.GetPath()) + ": " + what);
    JsonValue data = JsonValue::MakeObject();
    return CommandResult::Success(what + "\n" + DescribeTileset(context, tileset, data), std::move(data));
}

CommandOutcome SetTiles(EditorCommandContext& context, const CommandArguments& arguments)
{
    Object* object = nullptr;
    std::string error;
    Tilemap* tilemap = FindTilemap(context, arguments.String("object"), object, error);
    if (!tilemap) return CommandResult::Failure(error);
    glm::ivec2 from, to;
    if (!ParseCell(arguments.String("cell"), from))
        return CommandResult::Failure("A cell is x,y, like 3,-2.", UsageError);
    to = from;
    if (arguments.Has("to") && !ParseCell(arguments.String("to"), to))
        return CommandResult::Failure("--to is a cell, x,y.", UsageError);
    const int tile = arguments.Integer("tile", -1);
    int group = -1;
    if (arguments.Has("auto"))
    {
        const auto& tileset = tilemap->GetTilesetAsset();
        group = tileset.FindAutoTileGroup(arguments.String("auto"));
        if (group < 0)
        {
            std::vector<std::string> names;
            for (const auto& entry : tileset.autoTiles) names.push_back(entry.name);
            return CommandResult::Failure("The tileset has no auto-tile group '" + arguments.String("auto") + "'." +
                (names.empty() ? std::string(" It has none: 'engine tileset autotile' adds one.") : " It has " + Joined(names) + "."));
        }
    }
    else if (!arguments.Has("tile"))
        return CommandResult::Failure("Give a tile, or --auto with an auto-tile group.", UsageError);
    const glm::ivec2 low = glm::min(from, to), high = glm::max(from, to);
    const int64_t area = int64_t(high.x - low.x + 1) * (high.y - low.y + 1);
    if (area > 1000000) return CommandResult::Failure("That is more than a million cells.", UsageError);
    const glm::ivec2 grid = tilemap->GetTilesetGrid();
    if (tile >= 0 && grid.x > 0 && tile >= grid.x * grid.y)
        Log(context, ConsoleView::Level::Warning, ObjectPath(*object) + ": tile " + std::to_string(tile) +
            " is past the tileset's last (" + std::to_string(grid.x * grid.y - 1) + ") and is not drawn");
    // -1 with --auto erases and refits the group's neighbours (the tile tool's Erase does the same).
    const bool autoErase = group >= 0 && arguments.Has("tile") && tile < 0;
    size_t changed = 0;
    for (int y = low.y; y <= high.y; ++y)
        for (int x = low.x; x <= high.x; ++x)
            changed += (group >= 0 ? tilemap->SetAutoTile(x, y, autoErase ? -1 : group) : tilemap->SetTile(x, y, tile)) ? 1u : 0u;
    const std::string what = (group < 0 && tile < 0) || autoErase ? "Erased " : "Set ";
    const std::string text = ObjectPath(*object) + ": " + what + std::to_string(changed) + " of " +
        std::to_string(area) + " cells" + (group >= 0 ? (autoErase ? " refitting auto-tile " : " with auto-tile ") + arguments.String("auto") : tile < 0 ? "" : " to tile " + std::to_string(tile)) + "; " + Describe(*tilemap);
    if (!changed) return CommandResult::Success(text);
    tilemap->MarkConfigurationDirty();
    if (PropertiesView* properties = context.state.GetProperties()) properties->NotifyEdited(*object);
    Log(context, ConsoleView::Level::Info, text);
    return FinishEdit(context, text);
}

CommandOutcome GetTiles(EditorCommandContext& context, const CommandArguments& arguments)
{
    Object* object = nullptr;
    std::string error;
    Tilemap* tilemap = FindTilemap(context, arguments.String("object"), object, error);
    if (!tilemap) return CommandResult::Failure(error);
    JsonValue data = JsonValue::MakeObject();
    if (arguments.Has("cell"))
    {
        glm::ivec2 cell;
        if (!ParseCell(arguments.String("cell"), cell)) return CommandResult::Failure("A cell is x,y, like 3,-2.", UsageError);
        const int tile = tilemap->GetTile(cell.x, cell.y);
        data.Set("tile", JsonValue(tile));
        return CommandResult::Success(tile < 0 ? "No tile there." : "Tile " + std::to_string(tile), std::move(data));
    }
    auto tiles = tilemap->GetTiles();
    std::sort(tiles.begin(), tiles.end(), [](const auto& a, const auto& b)
        { return a.first.y != b.first.y ? a.first.y > b.first.y : a.first.x < b.first.x; });
    std::string text = ObjectPath(*object) + ": " + Describe(*tilemap) + "\n";
    JsonValue cells = JsonValue::MakeArray();
    const size_t shown = std::min<size_t>(tiles.size(), 200);
    for (size_t index = 0; index < tiles.size(); ++index)
    {
        const auto& [cell, tile] = tiles[index];
        JsonValue entry = JsonValue::MakeArray();
        entry.Push(JsonValue(cell.x));
        entry.Push(JsonValue(cell.y));
        entry.Push(JsonValue(tile));
        cells.Push(std::move(entry));
        if (index < shown) text += "  " + std::to_string(cell.x) + "," + std::to_string(cell.y) + " = " + std::to_string(tile) + "\n";
    }
    if (shown < tiles.size()) text += "  ... " + std::to_string(tiles.size() - shown) + " more (--json has them all)\n";
    data.Set("count", JsonValue(static_cast<double>(tiles.size())));
    data.Set("chunks", JsonValue(static_cast<double>(tilemap->GetChunkCount())));
    data.Set("tiles", std::move(cells));
    return CommandResult::Success(text, std::move(data));
}

// "0.5,0.25": a point of the view, 0,0 at its top left and 1,1 at its bottom right.
bool ParsePoint(const std::string& text, glm::vec2& point)
{
    char comma = 0;
    std::istringstream stream(text);
    return static_cast<bool>(stream >> point.x >> comma >> point.y) && comma == ',' && stream.peek() == EOF;
}

CommandOutcome SetTool(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string error;
    SceneView* view = CommandSceneView(context, error);
    if (!view) return CommandResult::Failure(error);
    SceneTilemapTool& tool = view->GetTilemapTool();
    if (arguments.Has("mode"))
    {
        const auto mode = SceneTilemapTool::ModeFromName(arguments.String("mode"));
        if (!mode) return CommandResult::Failure("The modes are select, brush, rectangle, fill, erase and pick.", UsageError);
        tool.SetMode(*mode);
    }
    if (arguments.Has("tile")) tool.SetTile(arguments.Integer("tile"));
    if (arguments.Has("auto")) tool.SetAutoTile(Lower(arguments.String("auto")) == "none" ? std::string() : arguments.String("auto"));
    JsonValue data = JsonValue::MakeObject();
    data.Set("mode", JsonValue(std::string(SceneTilemapTool::ModeName(tool.GetMode()))));
    data.Set("tile", JsonValue(tool.GetTile()));
    data.Set("auto", JsonValue(tool.GetAutoTile()));
    return CommandResult::Success(std::string("Tile tool: ") + SceneTilemapTool::ModeName(tool.GetMode()) +
        (tool.GetAutoTile().empty() ? ", tile " + std::to_string(tool.GetTile()) : ", auto-tile " + tool.GetAutoTile()) + " (it shows while an object with a Tilemap is selected)", std::move(data));
}

CommandOutcome Stroke(EditorCommandContext& context, const CommandArguments& arguments)
{
    Object* object = nullptr;
    std::string error;
    Tilemap* tilemap = FindTilemap(context, arguments.String("object"), object, error);
    if (!tilemap) return CommandResult::Failure(error);
    SceneView* view = CommandSceneView(context, error);
    if (!view) return CommandResult::Failure(error);
    SceneTilemapTool& tool = view->GetTilemapTool();
    if (tool.GetMode() == SceneTilemapTool::Mode::Select)
        return CommandResult::Failure("The tile tool is on Select: 'engine tilemap tool brush' (or rectangle, fill, erase, pick) first.");
    glm::vec2 from, to;
    if (!ParsePoint(arguments.String("from"), from))
        return CommandResult::Failure("A point of the view is x,y from 0,0 (top left) to 1,1 (bottom right).", UsageError);
    to = from;
    if (arguments.Has("to") && !ParsePoint(arguments.String("to"), to))
        return CommandResult::Failure("--to is a point of the view, x,y from 0 to 1.", UsageError);
    Engine::Scene::Scene* scene = CommandScene(context, error);
    if (!scene) return CommandResult::Failure(error);
    const glm::vec2 size(view->GetWidth(), view->GetHeight());
    glm::ivec2 first, last;
    if (!SceneTilemapTool::CellAt(*scene, *object, *tilemap, from * size, size, first) ||
        !SceneTilemapTool::CellAt(*scene, *object, *tilemap, to * size, size, last))
        return CommandResult::Failure("The view does not show the tilemap's plane there.");
    ShowPointer(context, *view, from.x, from.y, true);
    ShowPointer(context, *view, to.x, to.y, false, true);
    const size_t changed = tool.Apply(*tilemap, first, last);
    const std::string mode = SceneTilemapTool::ModeName(tool.GetMode());
    std::string text = ObjectPath(*object) + ": " + mode + " from cell " + std::to_string(first.x) + "," +
        std::to_string(first.y) + " to " + std::to_string(last.x) + "," + std::to_string(last.y) + ", " +
        std::to_string(changed) + " cells changed";
    if (tool.GetMode() == SceneTilemapTool::Mode::Pick) text += "; the tool's tile is now " + std::to_string(tool.GetTile());
    JsonValue data = JsonValue::MakeObject();
    data.Set("changed", JsonValue(static_cast<double>(changed)));
    data.Set("tile", JsonValue(tool.GetTile()));
    if (!changed) return CommandResult::Success(text, std::move(data));
    if (PropertiesView* properties = context.state.GetProperties()) properties->NotifyEdited(*object);
    Log(context, ConsoleView::Level::Info, text);
    return FinishEdit(context, text, std::move(data));
}

CommandOutcome ClearTiles(EditorCommandContext& context, const CommandArguments& arguments)
{
    Object* object = nullptr;
    std::string error;
    Tilemap* tilemap = FindTilemap(context, arguments.String("object"), object, error);
    if (!tilemap) return CommandResult::Failure(error);
    const size_t count = tilemap->GetTileCount();
    if (!count) return CommandResult::Success(ObjectPath(*object) + " has no tiles.");
    tilemap->ClearTiles();
    if (PropertiesView* properties = context.state.GetProperties()) properties->NotifyEdited(*object);
    const std::string text = ObjectPath(*object) + ": erased " + std::to_string(count) + " tiles";
    Log(context, ConsoleView::Level::Info, text);
    return FinishEdit(context, text);
}
}

void RegisterTilemapCommands()
{
    const CommandArgument object = ObjectArgument();
    Command command;
    command.name = "tileset.create";
    command.help = "Writes a .tileset: an image cut into equal tiles, numbered from 0 left to right, then top to bottom.";
    command.arguments = { { "path", ArgumentType::String, "its name, or a folder and a name (beside the image without one)", true, true },
        { "image", ArgumentType::String, "the image", true, true },
        { "tile-width", ArgumentType::Integer, "a tile's width in pixels (16)" },
        { "tile-height", ArgumentType::Integer, "a tile's height in pixels (the width)" },
        { "margin", ArgumentType::Integer, "pixels round the tiles (0)" },
        { "spacing", ArgumentType::Integer, "pixels between tiles (0)" },
        { "overwrite", ArgumentType::Boolean, "replace a file that exists" } };
    command.examples = { "tileset create ground Assets/Sprites/ground.png --tile-width 16" };
    RegisterEditorCommand(command, CreateTileset);

    const CommandArgument tilesetArgument{ "tileset", ArgumentType::String, "the .tileset", true, true };
    command = {};
    command.name = "tileset.get";
    command.help = "A tileset's image, tile size, animations and auto-tile groups.";
    command.arguments = { tilesetArgument };
    RegisterEditorCommand(command, GetTileset);

    command = {};
    command.name = "tileset.animation";
    command.help = "Makes a tile of a tileset show other tiles in turn, in every tilemap that uses it; --remove stops it.";
    command.arguments = { tilesetArgument, { "tile", ArgumentType::Integer, "the tile that moves", true, true },
        { "frames", ArgumentType::String, "the tiles it shows in turn, like 4,5,6,7", false, true },
        { "fps", ArgumentType::Number, "frames a second (8)" }, { "remove", ArgumentType::Boolean, "remove the animation" } };
    command.examples = { "tileset animation water.tileset 4 4,5,6,7 --fps 6" };
    RegisterEditorCommand(command, SetTilesetAnimation);

    command = {};
    command.name = "tileset.autotile";
    command.help = "Adds or replaces an auto-tile group: 16 tiles, by which of the four neighbours are of the group "
        "(up 1 + right 2 + down 4 + left 8: index 0 alone, 15 surrounded), or 47 with --corners (the blob set: corners "
        "count when both sides beside them do; `tileset masks` lists which neighbours each index stands for). --remove deletes it.";
    command.arguments = { tilesetArgument, { "name", ArgumentType::String, "the group's name", true, true },
        { "tiles", ArgumentType::String, "16 tiles separated by commas; -1 where the last one stands in", false, true },
        { "corners", ArgumentType::Boolean, "a 47-tile blob group (also when more than 16 tiles are given)" },
        { "remove", ArgumentType::Boolean, "remove the group" } };
    command.examples = { "tileset autotile ground.tileset Grass 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15" };
    RegisterEditorCommand(command, SetTilesetAutoTile);

    command = {};
    command.name = "tileset.masks";
    command.help = "Lists the 47 tiles of a blob auto-tile group in order: which neighbours of the group each stands for "
        "(bits clockwise from up: up 1, up-right 2, right 4, down-right 8, down 16, down-left 32, left 64, up-left 128).";
    command.examples = { "tileset masks" };
    RegisterEditorCommand(command, ListBlobMasks);

    command = {};
    command.name = "tilemap.set";
    command.help = "Sets one cell of a Tilemap, or every cell of a rectangle with --to; tile -1 erases. 'edit undo' takes it back.";
    command.arguments = { object, { "cell", ArgumentType::String, "x,y", true, true },
        { "tile", ArgumentType::Integer, "the tile's number in the tileset; -1 erases", false, true },
        { "to", ArgumentType::String, "the rectangle's other corner, x,y" },
        { "auto", ArgumentType::String, "paint with this auto-tile group of the tileset instead of a tile; with tile -1, erase and refit the group's neighbours" } };
    command.examples = { "tilemap set Ground 0,0 5", "tilemap set Ground -8,-1 1 --to 8,-1", "tilemap set Ground 2,3 -1",
        "tilemap set Ground 0,0 --auto Grass --to 5,2" };
    command.changesData = true;
    RegisterEditorCommand(command, SetTiles);

    command = {};
    command.name = "tilemap.get";
    command.help = "A Tilemap's tiles, chunks and tileset, or the tile in one cell.";
    command.aliases = { "tilemap.list" };
    command.arguments = { object, { "cell", ArgumentType::String, "x,y: only this cell", false, true } };
    RegisterEditorCommand(command, GetTiles);

    command = {};
    command.name = "tilemap.tool";
    command.help = "The Scene View's tile tool: its mode and tile. It shows while an object with a Tilemap is selected.";
    command.arguments = { { "mode", ArgumentType::String, "select, brush, rectangle, fill, erase or pick", false, true },
        { "tile", ArgumentType::Integer, "the tile it paints" },
        { "auto", ArgumentType::String, "an auto-tile group to paint with instead; none for a tile" } };
    command.examples = { "tilemap tool brush --tile 4", "tilemap tool brush --auto Grass", "tilemap tool select" };
    RegisterEditorCommand(command, SetTool);

    command = {};
    command.name = "tilemap.stroke";
    command.help = "Drags the tile tool across the Scene View, as the mouse does: from one point of the view to another "
        "(0,0 its top left, 1,1 its bottom right). One undo step.";
    command.arguments = { object, { "from", ArgumentType::String, "x,y in the view, 0 to 1", true, true },
        { "to", ArgumentType::String, "where the drag ends (where it starts without one)" } };
    command.examples = { "tilemap stroke Ground 0.2,0.8 --to 0.6,0.8" };
    command.changesData = true;
    RegisterEditorCommand(command, Stroke);

    command = {};
    command.name = "tilemap.clear";
    command.help = "Erases every cell of a Tilemap. 'edit undo' brings them back.";
    command.arguments = { object };
    command.changesData = true;
    RegisterEditorCommand(command, ClearTiles);
}
}
