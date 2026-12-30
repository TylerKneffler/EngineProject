#pragma once
#include "pch.h"
#include "Editor/Core/View/IEditorPanel.h"
#include "Editor/Core/View/Views/ProblemsView.h"
#include <chrono>
#include <cstdint>

namespace Engine::Editor
{
class PerformanceRecording;
// ---------------------------------------------------------------------------
// ConsoleView — editor Console panel
//
// Displays log messages from builds, the engine, and scripts.
// Messages can be added from anywhere via AddLog().
//
// Usage:
//   consoleView.AddLog(ConsoleView::Level::Build, "cmake output...");
//   consoleView.DrawPanel();
// ---------------------------------------------------------------------------
class ConsoleView : public IEditorPanel
{
public:
    enum class Level { Info, Warning, Error, Build };
    struct Entry
    {
        Level level;
        std::string message;
        // Counts up from 1 and is never reused, also after Clear.
        uint64_t sequence = 0;
        std::chrono::system_clock::time_point time{};
    };

    ConsoleView();
    ~ConsoleView() = default;

    // Appends a message at the given severity level.
    void AddLog(Level level, const std::string& message);
    void AddLog(const std::string& message) { AddLog(Level::Info, message); }

    // Clears all log entries.
    void Clear();
    void SetProblemStore(std::shared_ptr<EditorProblemStore> store)
    {
        m_problemStore = std::move(store);
    }

    // Defines the package-neutral Console panel.
    void DrawPanel(IEditorUi& ui) override;
    // Commands and other panels work through it (EditorState), also while it is closed.
    bool KeepWhenClosed() const override { return true; }
    const std::vector<Entry>& GetEntries() const { return m_entries; }
    uint64_t GetLastSequence() const { return m_lastSequence; }
    const std::shared_ptr<EditorProblemStore>& GetProblemStore() const { return m_problemStore; }
    static const char* LevelName(Level level);
    void SetPerformanceRecording(std::shared_ptr<PerformanceRecording> recording)
    { m_performanceRecording = std::move(recording); }

private:
    std::vector<Entry> m_entries;
    uint64_t m_lastSequence = 0;
    std::string m_textBlock;
    bool m_autoScroll     = true;
    bool m_scrollToBottom = false;
    std::shared_ptr<EditorProblemStore> m_problemStore;
    std::shared_ptr<PerformanceRecording> m_performanceRecording;
};
}
