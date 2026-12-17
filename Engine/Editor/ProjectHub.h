#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <vector>

// Creating, finding, building and starting projects: what the project launcher
// window and the `engine` terminal program share. No Engine library needed.
namespace Engine::Editor
{
enum class ProjectSetupStage
{
    Validating,
    CreatingFolders,
    CopyingAssets,
    WritingProjectFiles,
    CreatingShortcut,
    Configuring,
    Building,
    Launching
};

struct ProjectSetupProgress
{
    std::atomic<float> value{ 0.f };
    std::atomic<ProjectSetupStage> stage{ ProjectSetupStage::Validating };

    void Set(float newValue, ProjectSetupStage newStage)
    {
        stage.store(newStage);
        value.store(newValue);
    }
};

const char* SetupStageLabel(ProjectSetupStage stage);

struct ProjectBuildResult
{
    bool success = false;
    std::string projectFile;
    std::string editorExecutable;
    std::string message;
};

// The projects opened last, newest first.
// Without the projects that no longer exist.
std::vector<std::string> LoadRecentProjects();
void SaveRecentProjects(const std::vector<std::string>& projects);
void RememberProject(const std::string& projectFile);

std::string AbsoluteProjectPath(const std::string& path);
// Where a new project goes unless told otherwise (the user's Documents).
std::string DefaultProjectFolder();
// Creates <location>/<name> from the project template and returns its .proj
// file. Throws std::runtime_error. Needs COM (it writes a shortcut).
std::string CreateProject(const std::string& name, const std::string& location,
    const std::shared_ptr<ProjectSetupProgress>& progress = {});
// Configures and builds the project's own editor; waits for it.
ProjectBuildResult BuildProjectEditor(const std::string& projectFile,
    const std::shared_ptr<ProjectSetupProgress>& progress = {});
// The newest Editor.exe in a project's build folder, of any configuration;
// empty when there is none.
std::string FindProjectEditor(const std::string& projectFile);
// Starts it and waits for its window; tries DirectX 11 when it does not open.
bool LaunchProjectEditor(const std::string& executable, const std::string& projectFile);
// Opens the Project Hub in a process of its own; this editor stays open. Only
// for the editor: it starts the running program with --project-hub.
bool StartProjectHub(std::string& error);
}
