#pragma once
#include "pch.h"
#include "Editor/Core/View/IEditorPanel.h"
#include "Editor/Core/View/Views/ProblemsView.h"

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
    const std::vector<Entry>& GetEntries() const { return m_entries; }
    void SetPerformanceRecording(std::shared_ptr<PerformanceRecording> recording)
    { m_performanceRecording = std::move(recording); }

private:
    std::vector<Entry> m_entries;
    std::string m_textBlock;
    bool m_autoScroll     = true;
    bool m_scrollToBottom = false;
    std::shared_ptr<EditorProblemStore> m_problemStore;
    std::shared_ptr<PerformanceRecording> m_performanceRecording;
};
}
