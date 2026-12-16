#include "pch.h"
#include "Editor/Commands/EditorCommandContext.h"

#include "Core/Serialization/SceneSerializer.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Commands/SceneChanges.h"
#include "Editor/GameBuildManager.h"
#include "Editor/State/EditorState.h"

#include <algorithm>

namespace Engine::Editor
{
using namespace Engine::Commands;

namespace
{
// Comparing two scenes parses both; a larger one would hold the editor up.
constexpr size_t LargestComparedScene = 32u * 1024u * 1024u;

bool IsPlaying(const EditorCommandContext& context)
{
    const PlayState play = context.build.GetPlayState();
    return play != PlayState::Stopped && play != PlayState::BuildFailed;
}

// The changes from one snapshot of the history to another, one per line.
std::vector<std::string> Changes(const std::string& before, const std::string& after)
{
    if (before == after) return {};
    if (before.empty()) return { "Opened" };
    if (before.size() > LargestComparedScene || after.size() > LargestComparedScene)
        return { "An edit (the scene is too large to compare)" };
    using Engine::Serialization::SceneSerializer;
    try
    {
        auto lines = DescribeSceneChanges(SceneSerializer::ParseSceneText(before), SceneSerializer::ParseSceneText(after));
        if (lines.empty()) lines.push_back("An edit without a visible difference");
        return lines;
    }
    catch (const std::exception& error) { return { std::string("An edit that could not be compared: ") + error.what() }; }
}

std::string Shortened(const std::vector<std::string>& lines, size_t limit, const std::string& indent)
{
    std::string text;
    for (size_t index = 0; index < lines.size() && index < limit; ++index)
        text += (text.empty() ? "" : "\n" + indent) + lines[index];
    if (lines.size() > limit) text += "\n" + indent + "and " + std::to_string(lines.size() - limit) + " more";
    return text;
}

JsonValue Lines(const std::vector<std::string>& lines)
{
    JsonValue list = JsonValue::MakeArray();
    for (const auto& line : lines) list.Push(JsonValue(line));
    return list;
}

CommandOutcome UndoOrRedo(EditorCommandContext& context, bool undo)
{
    EditorState& state = context.state;
    if (IsPlaying(context)) return CommandResult::Failure("Stop Play mode first.");
    if (undo ? !state.CanUndo() : !state.CanRedo()) return CommandResult::Failure(undo ? "Nothing to undo." : "Nothing to redo.");
    // What the step is, looked up before it moves the history.
    const auto before = state.GetHistoryStates();
    std::vector<std::string> changes;
    const size_t last = undo ? before.current : before.current + 1;
    if (last > 0 && last < before.snapshots.size())
        changes = Changes(*before.snapshots[last - 1], *before.snapshots[last]);
    if (undo) state.Undo();
    else state.Redo();
    const size_t moved = state.GetHistoryStates().current;
    // A paint stroke or a mesh edit has its own history.
    if (moved + (undo ? 1 : 0) != before.current + (undo ? 0 : 1)) changes.clear();
    JsonValue data = JsonValue::MakeObject();
    data.Set("changes", Lines(changes));
    return CommandResult::Success((undo ? "Undone" : "Redone") +
        (changes.empty() ? std::string(".") : ": " + Shortened(changes, 8, "  ")), std::move(data));
}

CommandOutcome ListHistory(EditorCommandContext& context, const CommandArguments& arguments)
{
    if (IsPlaying(context)) return CommandResult::Failure("Stop Play mode first.");
    const auto states = context.state.GetHistoryStates();
    if (states.snapshots.empty()) return CommandResult::Failure("The focused document keeps no scene history.");
    const size_t limit = static_cast<size_t>(std::max(1, arguments.Integer("limit", 10)));
    const size_t steps = states.snapshots.size() - 1;
    std::string text;
    JsonValue list = JsonValue::MakeArray();
    for (size_t step = steps > limit ? steps - limit + 1 : 1; step <= steps; ++step)
    {
        const auto changes = Changes(*states.snapshots[step - 1], *states.snapshots[step]);
        const bool undone = step > states.current;
        const bool saved = states.saved && *states.saved == *states.snapshots[step];
        text += std::to_string(step) + (undone ? " (undone)" : "") + (step == states.current ? " (now)" : "") +
            (saved ? " (saved)" : "") + "  " + Shortened(changes, 5, "     ") + "\n";
        JsonValue item = JsonValue::MakeObject();
        item.Set("step", JsonValue(static_cast<int>(step)));
        item.Set("undone", JsonValue(undone));
        item.Set("saved", JsonValue(saved));
        item.Set("changes", Lines(changes));
        list.Push(std::move(item));
    }
    if (steps > limit) text = std::to_string(steps - limit) + " earlier steps; raise --limit.\n" + text;
    JsonValue data = JsonValue::MakeObject();
    data.Set("current", JsonValue(static_cast<int>(states.current)));
    data.Set("steps", std::move(list));
    return CommandResult::Success(text.empty() ? "No edits yet." : text, std::move(data));
}

CommandOutcome ListChanges(EditorCommandContext& context, const CommandArguments& arguments)
{
    if (IsPlaying(context)) return CommandResult::Failure("Stop Play mode first.");
    const auto states = context.state.GetHistoryStates();
    if (states.snapshots.empty() || !states.saved) return CommandResult::Failure("The focused document keeps no scene history.");
    if (states.saved->empty()) return CommandResult::Success("The scene was not saved yet.");
    const auto changes = Changes(*states.saved, *states.snapshots[states.current]);
    JsonValue data = JsonValue::MakeObject();
    data.Set("changes", Lines(changes));
    return CommandResult::Success(changes.empty() ? "No changes since the last save."
        : Shortened(changes, static_cast<size_t>(std::max(1, arguments.Integer("limit", 100))), ""), std::move(data));
}
}

void RegisterHistoryCommands()
{
    Command command;
    command.name = "edit.undo";
    command.help = "Undoes the last edit, as Ctrl+Z does, and says what it was.";
    command.changesData = true;
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments&) { return UndoOrRedo(context, true); });

    command = {};
    command.name = "edit.redo";
    command.help = "Redoes the last undone edit, as Ctrl+Y does.";
    command.changesData = true;
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments&) { return UndoOrRedo(context, false); });

    command = {};
    command.name = "edit.history";
    command.help = "Lists the undo steps of the focused scene or prefab and what each changed.";
    command.arguments = { { "limit", ArgumentType::Integer, "the last N steps (default 10)" } };
    RegisterEditorCommand(command, ListHistory);

    command = {};
    command.name = "scene.changes";
    command.help = "What differs from the saved file, in the focused scene or prefab.";
    command.arguments = { { "limit", ArgumentType::Integer, "how many lines (default 100)" } };
    RegisterEditorCommand(command, ListChanges);
}
}
