#include "pch.h"
#include "Editor/Commands/EditorCommandContext.h"

#include "Core/Renderers/IEditorRenderer.h"
#include "Core/Startup/LaunchActivation.h"
#include "Editor/Commands/EditorCommandScene.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/Core/View/Views/GameView.h"
#include "Editor/Core/View/Views/PreferencesView.h"
#include "Editor/State/EditorState.h"

#include <algorithm>

namespace Engine::Editor
{
Engine::Model::ProjectSettings EditorCommandContext::Settings() const
{
    return state.GetPreferences() ? state.GetPreferences()->GetSettings() : Engine::Model::ProjectSettings{};
}

void EditorCommandContext::Log(LogLevel level, const std::string& message)
{
    static_assert(static_cast<int>(LogLevel::Build) == static_cast<int>(ConsoleView::Level::Build));
    if (auto* console = state.GetConsole()) console->AddLog(static_cast<ConsoleView::Level>(level), message);
}

uint64_t EditorCommandContext::LogCursor() const
{
    return state.GetConsole() ? state.GetConsole()->GetLastSequence() : 0;
}

std::vector<ProjectCommandContext::LogEntry> EditorCommandContext::LogSince(uint64_t cursor) const
{
    std::vector<LogEntry> result;
    const auto* console = state.GetConsole();
    if (!console) return result;
    const auto& entries = console->GetEntries();
    auto entry = std::upper_bound(entries.begin(), entries.end(), cursor,
        [](uint64_t sequence, const ConsoleView::Entry& candidate) { return sequence < candidate.sequence; });
    for (; entry != entries.end(); ++entry)
        result.push_back({ entry->sequence, ConsoleView::LevelName(entry->level), entry->message });
    return result;
}

bool EditorCommandContext::AcceptsCommands() const
{
    // A hidden editor was started to take commands.
    return Engine::Core::IsHiddenLaunch() || !state.GetPreferences() || state.GetPreferences()->GetSettings().commandAccess;
}

void EditorCommandContext::BeforeCommands()
{
    if (auto* scene = state.GetScene()) input.Settle(*scene);
}

void EditorCommandContext::AfterCommands()
{
    if (const auto mouse = input.TakeMouse())
        for (const auto& panel : state.GetPanels())
            if (const auto* view = dynamic_cast<const GameView*>(panel.get()))
            { ShowPointer(*this, *view, mouse->x, mouse->y, mouse->down, mouse->pressed); break; }
    if (state.GetCommandPointer().IsVisible()) CommandsActive();
}

void EditorCommandContext::CommandsActive()
{
    if (auto* renderer = state.GetRenderer()) renderer->MarkDirty();
}

std::string EditorCommandContext::LostOnClose() const
{
    return state.HasUnsavedChanges() ? "The changes were not saved: this editor ends with the command."
        " 'engine editor open --headless' keeps one for several commands, 'scene save' among them." : std::string();
}
}
