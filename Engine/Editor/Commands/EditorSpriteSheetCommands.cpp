#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/Rendering/Sprites/SpriteSheetAsset.h"
#include "Core/Rendering/Sprites/SpriteSheetSlicer.h"
#include "Core/Rendering/Sprites/SpriteSheetEditing.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/State/EditorState.h"

#include <filesystem>
#include <sstream>

namespace Engine::Editor
{
using namespace Engine::Commands;
namespace fs = std::filesystem;

namespace
{
void Log(EditorCommandContext& context, ConsoleView::Level level, const std::string& text)
{
    if (ConsoleView* console = context.state.GetConsole()) console->AddLog(level, "[Sprite] " + text);
}

bool ParseSize(const std::string& text, int& width, int& height)
{
    char separator = 0;
    std::istringstream stream(text);
    if (!(stream >> width)) return false;
    if (stream.peek() == EOF) { height = width; return width > 0; }
    return static_cast<bool>(stream >> separator >> height) && (separator == 'x' || separator == ',') &&
        stream.peek() == EOF && width > 0 && height > 0;
}

CommandOutcome GetSheet(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string error;
    const std::string path = ResolveAsset(context, arguments.String("sheet"), arguments.callerDirectory, error);
    if (path.empty()) return CommandResult::Failure(error);
    Engine::Rendering::SpriteSheetAsset sheet;
    if (!sheet.Load(path)) return CommandResult::Failure(path + " is not a sprite sheet, or has no frames.");
    std::string text = AssetReference(context, path) + "\n";
    JsonValue animations = JsonValue::MakeArray();
    for (const auto& animation : sheet.GetAnimations())
    {
        text += "  " + animation.name + ": " + std::to_string(animation.frames.size()) + " frames" +
            (animation.loop ? ", loops" : "") + "\n";
        JsonValue entry = JsonValue::MakeObject();
        entry.Set("name", JsonValue(animation.name));
        JsonValue frames = JsonValue::MakeArray();
        for (const auto& frame : animation.frames)
        {
            if (arguments.Flag("frames"))
                text += "    " + std::to_string(int(frame.x)) + "," + std::to_string(int(frame.y)) + " " +
                    std::to_string(int(frame.width)) + "x" + std::to_string(int(frame.height)) +
                    (frame.event.empty() ? std::string() : "  event " + frame.event) + "\n";
            JsonValue rect = JsonValue::MakeArray();
            rect.Push(JsonValue(frame.x)).Push(JsonValue(frame.y)).Push(JsonValue(frame.width)).Push(JsonValue(frame.height));
            frames.Push(std::move(rect));
        }
        entry.Set("frames", std::move(frames));
        animations.Push(std::move(entry));
    }
    JsonValue data = JsonValue::MakeObject();
    data.Set("animations", std::move(animations));
    return CommandResult::Success(text, std::move(data));
}

std::string Seconds(double value)
{
    char text[32];
    std::snprintf(text, sizeof(text), "%g s", value);
    return text;
}

CommandOutcome EditFrames(EditorCommandContext& context, const CommandArguments& arguments)
{
    namespace Editing = Engine::Rendering::SpriteSheetEditing;
    std::string error;
    const std::string path = ResolveAsset(context, arguments.String("sheet"), arguments.callerDirectory, error);
    if (path.empty()) return CommandResult::Failure(error);
    const std::string animation = arguments.String("animation");
    const bool all = !arguments.Has("frame");
    const int frame = arguments.Integer("frame", -1);
    std::vector<std::string> done;
    if (arguments.Has("duration"))
    {
        if (!Editing::SetFrameDuration(path, animation, all ? -1 : frame, float(arguments.Number("duration")), error))
            return CommandResult::Failure(error);
        done.push_back((all ? std::string("every frame") : "frame " + std::to_string(frame)) + " lasts " +
            Seconds(arguments.Number("duration")));
    }
    if (arguments.Has("event"))
    {
        if (all) return CommandResult::Failure("--event needs a frame: spritesheet frames <sheet> <animation> <frame> --event <name>.");
        if (!Editing::SetFrameEvent(path, animation, frame, arguments.String("event"), error)) return CommandResult::Failure(error);
        done.push_back(arguments.String("event").empty() ? "frame " + std::to_string(frame) + " has no event"
            : "frame " + std::to_string(frame) + " sends '" + arguments.String("event") + "'");
    }
    if (arguments.Has("loop"))
    {
        if (!Editing::SetLoop(path, animation, arguments.Flag("loop"), error)) return CommandResult::Failure(error);
        done.push_back(arguments.Flag("loop") ? "loops" : "plays once");
    }
    if (!all && arguments.Has("move-to"))
    {
        if (!Editing::MoveFrame(path, animation, frame, arguments.Integer("move-to"), error)) return CommandResult::Failure(error);
        done.push_back("frame " + std::to_string(frame) + " moved to " + std::to_string(arguments.Integer("move-to")));
    }
    if (!all && arguments.Flag("duplicate"))
    {
        if (!Editing::DuplicateFrame(path, animation, frame, error)) return CommandResult::Failure(error);
        done.push_back("frame " + std::to_string(frame) + " duplicated");
    }
    if (!all && arguments.Flag("delete"))
    {
        if (!Editing::DeleteFrame(path, animation, frame, error)) return CommandResult::Failure(error);
        done.push_back("frame " + std::to_string(frame) + " deleted");
    }
    if (done.empty())
        return CommandResult::Failure("Nothing to change: give --duration, --loop/--no-loop, or with a frame --move-to, "
            "--duplicate or --delete.", UsageError);
    const std::string text = AssetReference(context, path) + " > " + animation + ": " + Joined(done);
    Log(context, ConsoleView::Level::Info, text);
    return CommandResult::Success(text);
}

CommandOutcome Slice(EditorCommandContext& context, const CommandArguments& arguments)
{
    std::string error;
    const std::string image = ResolveAsset(context, arguments.String("image"), arguments.callerDirectory, error);
    if (image.empty()) return CommandResult::Failure(error);
    Engine::Rendering::SpriteSliceSettings settings;
    if (arguments.Has("grid") && !ParseSize(arguments.String("grid"), settings.cellWidth, settings.cellHeight))
        return CommandResult::Failure("--grid is a cell size: 16, or 16x24.", UsageError);
    settings.margin = arguments.Integer("margin", 0);
    settings.spacing = arguments.Integer("spacing", 0);
    settings.skipEmpty = !arguments.Flag("keep-empty");
    settings.alphaThreshold = arguments.Integer("alpha", 0);
    settings.merge = arguments.Integer("merge", 1);
    settings.minimumSize = arguments.Integer("min-size", 2);
    std::vector<Engine::Rendering::SpriteSliceRect> frames;
    int width = 0, height = 0;
    if (!Engine::Rendering::SpriteSheetSlicer::SliceFile(image, settings, frames, error, &width, &height))
        return CommandResult::Failure(error);

    fs::path sheet = arguments.Has("sheet")
        ? fs::u8path(ResolveAsset(context, arguments.String("sheet"), arguments.callerDirectory, error))
        : fs::u8path(image).replace_extension(".spritesheet");
    if (sheet.empty())
    {
        // A sheet that does not exist yet: beside the folder it names.
        const fs::path typed = fs::u8path(arguments.String("sheet"));
        const std::string folder = typed.has_parent_path()
            ? ResolveAsset(context, typed.parent_path().u8string(), arguments.callerDirectory, error)
            : fs::u8path(image).parent_path().u8string();
        if (folder.empty()) return CommandResult::Failure(error);
        sheet = fs::u8path(folder) / typed.filename();
    }
    if (sheet.extension() != ".spritesheet") sheet += ".spritesheet";
    const std::string animation = arguments.String("animation", "Default");
    const float duration = static_cast<float>(std::max(arguments.Number("duration", 0.1), 0.001));
    if (!arguments.Flag("dry-run") &&
        !Engine::Rendering::SpriteSheetSlicer::WriteAnimation(sheet.u8string(), image, animation, frames, duration,
            !arguments.Flag("no-loop"), error))
        return CommandResult::Failure(error);

    const std::string reference = fs::u8path(AssetReference(context, sheet.u8string())).generic_u8string();
    std::string text = (arguments.Flag("dry-run") ? "Would write " : "Wrote ") + std::to_string(frames.size()) +
        " frames of " + std::to_string(width) + "x" + std::to_string(height) + " " +
        (settings.cellWidth > 0 ? "grid cells" : "opaque areas") + " as " + reference + " > " + animation + "\n";
    JsonValue rects = JsonValue::MakeArray();
    for (size_t index = 0; index < frames.size(); ++index)
    {
        const auto& frame = frames[index];
        if (index < 40)
            text += "  " + std::to_string(frame.x) + "," + std::to_string(frame.y) + " " + std::to_string(frame.width) +
                "x" + std::to_string(frame.height) + "\n";
        JsonValue rect = JsonValue::MakeArray();
        rect.Push(JsonValue(frame.x)).Push(JsonValue(frame.y)).Push(JsonValue(frame.width)).Push(JsonValue(frame.height));
        rects.Push(std::move(rect));
    }
    if (frames.size() > 40) text += "  ... " + std::to_string(frames.size() - 40) + " more (--json)\n";
    if (!arguments.Flag("dry-run"))
        Log(context, ConsoleView::Level::Info, "Sliced " + AssetReference(context, image) + " into " +
            std::to_string(frames.size()) + " frames: " + reference + " > " + animation);
    JsonValue data = JsonValue::MakeObject();
    data.Set("sheet", JsonValue(reference));
    data.Set("animation", JsonValue(animation));
    data.Set("frames", std::move(rects));
    return CommandResult::Success(text, std::move(data));
}
}

void RegisterSpriteSheetCommands()
{
    Command command;
    command.name = "spritesheet.get";
    command.help = "A sprite sheet's animations and their frames.";
    command.arguments = { { "sheet", ArgumentType::String, "the .spritesheet", true, true },
        { "frames", ArgumentType::Boolean, "list every frame's rectangle" } };
    RegisterEditorCommand(command, GetSheet);

    command = {};
    command.name = "spritesheet.frames";
    command.help = "Changes a sprite sheet animation's frames, as the inspector's Frame Timeline does: durations, order, "
        "copies, deletions, looping. Without a frame, --duration sets every frame's.";
    command.arguments = { { "sheet", ArgumentType::String, "the .spritesheet", true, true },
        { "animation", ArgumentType::String, "the animation", true, true },
        { "frame", ArgumentType::Integer, "the frame, from 0", false, true },
        { "duration", ArgumentType::Number, "seconds the frame (or every frame) shows" },
        { "move-to", ArgumentType::Integer, "the frame's new place" },
        { "duplicate", ArgumentType::Boolean, "put a copy after it" },
        { "delete", ArgumentType::Boolean, "remove it" },
        { "event", ArgumentType::String, "a name the frame sends to the object's scripts when shown (\"\" removes it)" },
        { "loop", ArgumentType::Boolean, "--loop or --no-loop" } };
    command.examples = { "spritesheet frames slime.spritesheet Idle 3 --duration 0.3", "spritesheet frames slime.spritesheet Idle --no-loop",
        "spritesheet frames hero.spritesheet Run 2 --event Footstep" };
    RegisterEditorCommand(command, EditFrames);

    command = {};
    command.name = "spritesheet.slice";
    command.help = "Cuts an image into frames, by a grid or around its opaque areas (without --grid), and writes them as "
        "an animation of a .spritesheet (beside the image, named after it, without --sheet); its other animations stay.";
    command.arguments = { { "image", ArgumentType::String, "the image", true, true },
        { "grid", ArgumentType::String, "cell size, 16 or 16x24; without it the opaque areas are found" },
        { "margin", ArgumentType::Integer, "grid: pixels before the first cell" },
        { "spacing", ArgumentType::Integer, "grid: pixels between cells" },
        { "keep-empty", ArgumentType::Boolean, "grid: keep cells without a visible pixel" },
        { "alpha", ArgumentType::Integer, "pixels with alpha above this are visible (0)" },
        { "merge", ArgumentType::Integer, "areas this many pixels apart or closer are one frame (1)" },
        { "min-size", ArgumentType::Integer, "areas smaller than this are left out (2 pixels)" },
        { "sheet", ArgumentType::String, "the .spritesheet to write" },
        { "animation", ArgumentType::String, "the animation's name (Default); replaced if it exists" },
        { "duration", ArgumentType::Number, "seconds a frame (0.1)" },
        { "no-loop", ArgumentType::Boolean, "play once" },
        { "dry-run", ArgumentType::Boolean, "only list the frames" } };
    command.examples = { "spritesheet slice Sprites/hero.png --grid 32 --animation Run",
        "spritesheet slice Sprites/items.png --dry-run" };
    RegisterEditorCommand(command, Slice);
}
}
