#pragma once
#include "pch.h"
#include "Editor/BuildTreeLock.h"
#include "Editor/HotReload/ScriptFileWatcher.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Core/Scene/Scene.h"
#include "Core/Threading/ScriptModuleJobs.h"
#include <future>

namespace Engine::Editor
{
class EditorState;

class EditorHotReload
{
public:
    EditorHotReload(EditorState& editorState, ConsoleView* console,
        std::string scriptsDirectory, std::string buildDirectory,
        std::string modulePath);
    ~EditorHotReload();

    void Update(bool editorFocused);
    bool PublishPending();
    // Compiles and loads the scripts now, whether or not one changed and
    // whether or not the editor has focus.
    void RequestCompile() { m_dirty = m_requested = true; }
    // Finished attempts, and how the last one ended.
    uint64_t GetFinishedReloads() const { return m_finishedReloads; }
    bool LastReloadSucceeded() const { return m_lastReloadSucceeded; }
    bool IsBusy() const
    {
        return m_process != nullptr || m_staging.valid() ||
            !m_stagedModule.empty() || m_applying ||
            (m_dirty && m_waitingForBuildTree);
    }
    std::function<void()> BeforeApply;

private:
    using ScriptTypeCount = int (*)();
    using ScriptTypeName = const char* (*)(int);
    using CreateScript = Engine::Core::Component* (*)(const char*);
    using SetJobHost = void (*)(Engine::Threading::IScriptModuleJobs*);

    void StartCompile();
    void FinishReload(bool succeeded) { ++m_finishedReloads; m_lastReloadSucceeded = succeeded; m_requested = false; }
    void DrainOutput();
    void PollCompile();
    void PollStaging();
    bool ApplyModule(const std::filesystem::path& candidatePath);
    bool LoadModule(const std::filesystem::path& path, HMODULE& module,
        std::vector<std::string>& types, CreateScript& createFunction,
        SetJobHost& setJobHost, Engine::Threading::IScriptModuleJobs* jobs);
    void Log(ConsoleView::Level level, const std::string& line);

    EditorState& m_editorState;
    ConsoleView* m_console = nullptr;
    ScriptFileWatcher m_watcher;
    std::filesystem::path m_buildDirectory;
    std::filesystem::path m_modulePath;
    HANDLE m_process = nullptr;
    HANDLE m_pipe = nullptr;
    HANDLE m_processJob = nullptr;
    BuildTreeLock m_buildTreeLock;
    std::string m_lineBuffer;
    HMODULE m_module = nullptr;
    std::filesystem::path m_loadedModulePath;
    std::vector<std::string> m_registeredTypes;
    CreateScript m_createScript = nullptr;
    SetJobHost m_setJobHost = nullptr;
    std::unique_ptr<Engine::Threading::ScriptModuleJobs> m_moduleJobs;
    struct StagedModule
    {
        std::filesystem::path path;
        std::string symbolsError;
    };
    std::future<StagedModule> m_staging;
    std::filesystem::path m_stagedModule;
    uint64_t m_generation = 0;
    bool m_dirty = false;
    bool m_requested = false;
    uint64_t m_finishedReloads = 0;
    bool m_lastReloadSucceeded = false;
    bool m_applying = false;
    bool m_waitingForBuildTree = false;
};
}
