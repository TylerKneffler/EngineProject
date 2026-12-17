#include "pch.h"
#include "Editor/ProjectLauncher.h"
#include "Editor/ProjectHub.h"
#include "Editor/UI/ImGui/ImGuiUiBackend.h"
#include "Core/Window.h"
#include "Core/ProjectLoader.h"
#include "Core/Renderers/RendererFactory.h"
#include "Core/Renderers/IEditorRenderer.h"
#include "imgui.h"
#include <commdlg.h>
#include <shobjidl.h>
#include <future>

#ifndef ENGINE_ROOT_PATH
#define ENGINE_ROOT_PATH "."
#endif

namespace Engine::Editor
{
extern LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace fs = std::filesystem;

namespace
{
std::string BrowseForProject(HWND owner)
{
    wchar_t fileName[MAX_PATH]{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFilter = L"Engine Projects (*.proj)\0*.proj\0All Files (*.*)\0*.*\0";
    dialog.lpstrFile = fileName;
    dialog.nMaxFile = MAX_PATH;
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&dialog))
        return {};
    return AbsoluteProjectPath(fs::path(fileName).string());
}

std::string BrowseForFolder(HWND owner)
{
    Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&dialog))))
        return {};
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    if (FAILED(dialog->Show(owner)))
        return {};
    Microsoft::WRL::ComPtr<IShellItem> item;
    if (FAILED(dialog->GetResult(&item)))
        return {};
    PWSTR path = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
        return {};
    std::string result = fs::path(path).string();
    CoTaskMemFree(path);
    return result;
}

std::string ChooseLauncherRenderer()
{
    for (const auto& option : ::Engine::Renderers::RendererFactory::GetRendererOptions())
        if (option.available && option.name == "DirectX11")
            return option.name;
    for (const auto& option : ::Engine::Renderers::RendererFactory::GetRendererOptions())
        if (option.available)
            return option.name;
    return {};
}

bool CanDeleteProjectDirectory(const std::string& projectFile)
{
    std::error_code error;
    const fs::path file = fs::weakly_canonical(projectFile, error);
    if (error || file.extension() != ".proj" || !fs::is_regular_file(file))
        return false;

    const fs::path root = file.parent_path();
    const fs::path engineRoot = fs::weakly_canonical(fs::path(ENGINE_ROOT_PATH), error);
    if (error || root.empty() || root == root.root_path() || root == engineRoot)
        return false;

    // Generated projects use a dedicated folder matching the .proj name. This
    // prevents a misplaced .proj file from offering to delete a broad parent
    // directory such as Documents or Downloads.
    return root.filename() == file.stem() &&
        fs::is_regular_file(root / "CMakeLists.txt") &&
        fs::is_directory(root / "Assets");
}
}

std::string ProjectLauncher::Run(HINSTANCE instance)
{
    const std::string api = ChooseLauncherRenderer();
    if (api.empty())
    {
        MessageBoxA(nullptr, "No supported renderer is available for the project launcher.",
            "Engine Project Launcher", MB_OK | MB_ICONERROR);
        return {};
    }

    Engine::Model::ProjectSettings settings{};
    settings.editorRenderingAPI = api;
    auto window = std::make_unique<::Engine::Core::Window>(instance, L"Engine Project Launcher", 960, 600);
    auto renderer = ::Engine::Renderers::RendererFactory::CreateEditorRenderer(settings);
    if (!renderer || !renderer->Init(window->GetHWND(), window->GetWidth(), window->GetHeight()))
        return {};
    auto uiBackend = std::make_unique<ImGuiUiBackend>();
    if (!uiBackend->Initialize(window->GetHWND(), *renderer))
        return {};
    renderer->SetUiRenderHooks({
        [&]() { uiBackend->BeginFrame(); },
        [&](void* commands) { uiBackend->Render(commands); },
        [&]() { uiBackend->EndFrame(); }
    });

    std::vector<std::string> projects = LoadRecentProjects();
    int selected = projects.empty() ? -1 : 0;
    char projectName[128] = "NewGame";
    char location[MAX_PATH]{};
    strncpy_s(location, DefaultProjectFolder().c_str(), _TRUNCATE);
    std::string status;
    std::string result;
    std::string pendingDeleteProject;
    bool building = false;
    bool creatingProject = false;
    bool openSetupPopup = false;
    std::shared_ptr<ProjectSetupProgress> setupProgress;
    std::future<ProjectBuildResult> buildFuture;

    auto openProject = [&](const std::string& projectFile)
    {
        if (building || projectFile.empty()) return;
        RememberProject(projectFile);
        const fs::path root = fs::path(projectFile).parent_path();
        const std::string executable = FindProjectEditor(projectFile);
        if (!executable.empty())
        {
            if (LaunchProjectEditor(executable, projectFile))
            { result.clear(); PostQuitMessage(0); }
            else
                status = "The project editor did not finish startup. See " +
                    (root / "editor-startup.log").string();
            return;
        }

        building = true;
        creatingProject = false;
        setupProgress = std::make_shared<ProjectSetupProgress>();
        setupProgress->Set(0.10f, ProjectSetupStage::Configuring);
        openSetupPopup = true;
        status = "Configuring and building the project editor...";
        buildFuture = std::async(std::launch::async, BuildProjectEditor, projectFile, setupProgress);
    };

    auto removeSelectedFromRecent = [&]()
    {
        if (selected < 0 || selected >= static_cast<int>(projects.size()))
            return;
        const std::string removed = projects[selected];
        projects.erase(projects.begin() + selected);
        SaveRecentProjects(projects);
        selected = projects.empty() ? -1 : std::min(selected, static_cast<int>(projects.size()) - 1);
        status = "Removed from recent projects: " + removed;
    };

    window->WndProcHook = [&](HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
        if (Engine::Core::Window::MessageRequestsRedraw(message))
            renderer->MarkDirty();
        return uiBackend->HandleMessage(hwnd, message, wParam, lParam);
    };
    window->OnInputBegin = [&]() { uiBackend->BeginInput(); };
    window->OnInputEnd = [&]() { uiBackend->EndInput(); };
    window->OnResize = [&](uint32_t width, uint32_t height) {
        renderer->Resize(width, height);
        uiBackend->Resize(width, height);
        renderer->MarkDirty();
    };
    window->OnUpdate = [&]()
    {
        bool stateChanged = false;
        if (building && buildFuture.valid() &&
            buildFuture.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
        {
            ProjectBuildResult buildResult = buildFuture.get();
            building = false;
            stateChanged = true;
            status = buildResult.message;
            if (!buildResult.projectFile.empty())
                RememberProject(buildResult.projectFile);
            if (buildResult.success)
            {
                if (setupProgress) setupProgress->Set(1.f, ProjectSetupStage::Launching);
                if (LaunchProjectEditor(buildResult.editorExecutable, buildResult.projectFile))
                { result.clear(); PostQuitMessage(0); }
                else
                    status = "The editor built successfully but did not finish startup. See " +
                        (fs::path(buildResult.projectFile).parent_path() / "editor-startup.log").string();
            }
        }

        if (building || stateChanged || uiBackend->NeedsContinuousRendering())
            renderer->MarkDirty();
        renderer->RenderIfNeeded([&]()
        {
            renderer->Clear(0.075f, 0.085f, 0.11f, 1.0f);
            const ImGuiViewport* viewport = ImGui::GetMainViewport();
            ImGui::SetNextWindowPos(viewport->WorkPos);
            ImGui::SetNextWindowSize(viewport->WorkSize);
            ImGui::Begin("Project Hub", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove);
            ImGui::SetCursorPos({ 36.f, 28.f });
            ImGui::BeginGroup();
            ImGui::Text("EngineProject");
            ImGui::TextDisabled("Open a recent project or create a new one");
            ImGui::Spacing(); ImGui::Separator(); ImGui::Spacing();

            ImGui::BeginGroup();
            ImGui::BeginChild("Recent", { 420.f, 390.f }, true);
            ImGui::Text("Recent Projects"); ImGui::Spacing();
            if (projects.empty()) ImGui::TextDisabled("No recent projects yet.");
            for (int i = 0; i < static_cast<int>(projects.size()); ++i)
            {
                const bool exists = fs::exists(projects[i]);
                ImGui::BeginDisabled(!exists);
                const fs::path path(projects[i]);
                std::string label = path.stem().string() + "\n" + path.parent_path().string();
                if (ImGui::Selectable(label.c_str(), selected == i, ImGuiSelectableFlags_AllowDoubleClick,
                    { 0.f, 48.f }))
                {
                    selected = i;
                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                        openProject(projects[i]);
                }
                ImGui::EndDisabled();
            }
            ImGui::EndChild();
            ImGui::BeginDisabled(building);
            if (ImGui::Button("Open Selected", { 130.f, 32.f }) && selected >= 0 && fs::exists(projects[selected]))
                openProject(projects[selected]);
            ImGui::SameLine();
            if (ImGui::Button("Browse...", { 110.f, 32.f }))
            {
                std::string chosen = BrowseForProject(window->GetHWND());
                if (!chosen.empty()) openProject(chosen);
            }
            ImGui::Spacing();
            const bool hasSelection = selected >= 0 && selected < static_cast<int>(projects.size());
            const std::string selectedProject = hasSelection ? projects[selected] : std::string{};
            ImGui::BeginDisabled(!hasSelection);
            if (ImGui::Button("Remove from Recent", { 150.f, 32.f }))
                removeSelectedFromRecent();
            ImGui::EndDisabled();
            ImGui::SameLine();
            const bool canDelete = hasSelection && CanDeleteProjectDirectory(selectedProject);
            ImGui::BeginDisabled(!canDelete);
            if (ImGui::Button("Delete Project...", { 135.f, 32.f }))
            {
                pendingDeleteProject = selectedProject;
                ImGui::OpenPopup("Delete Project?");
            }
            ImGui::EndDisabled();
            if (hasSelection && !canDelete && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("Permanent deletion is available only for generated project folders whose folder and .proj names match.");
            ImGui::EndDisabled();

            ImGui::EndGroup();
            ImGui::SameLine(); ImGui::BeginGroup();
            ImGui::BeginChild("Create", { 420.f, 390.f }, true);
            ImGui::Text("Create New Project"); ImGui::Spacing();
            ImGui::TextDisabled("Project Name"); ImGui::SetNextItemWidth(-1.f);
            ImGui::InputText("##ProjectName", projectName, sizeof(projectName));
            ImGui::Spacing(); ImGui::TextDisabled("Parent Directory");
            ImGui::SetNextItemWidth(-90.f); ImGui::InputText("##Location", location, sizeof(location));
            ImGui::SameLine();
            if (ImGui::Button("Browse##Folder"))
            {
                std::string folder = BrowseForFolder(window->GetHWND());
                if (!folder.empty()) strncpy_s(location, folder.c_str(), _TRUNCATE);
            }
            ImGui::Spacing();
            ImGui::TextWrapped("Starter scenes, meshes, and scripts are copied into the new project's Assets folder. The project references this engine installation.");
            if (!status.empty())
            { ImGui::Spacing(); ImGui::TextWrapped("%s", status.c_str()); }
            ImGui::EndChild();
            ImGui::BeginDisabled(building);
            if (ImGui::Button("Create Project", { 140.f, 32.f }))
            {
                const std::string requestedName = projectName;
                const std::string requestedLocation = location;
                building = true;
                creatingProject = true;
                openSetupPopup = true;
                setupProgress = std::make_shared<ProjectSetupProgress>();
                setupProgress->Set(0.01f, ProjectSetupStage::Validating);
                status = "Creating project...";
                buildFuture = std::async(std::launch::async,
                    [requestedName, requestedLocation, progress = setupProgress]()
                    {
                        ProjectBuildResult failure{};
                        const HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
                        try
                        {
                            const std::string projectFile =
                                CreateProject(requestedName, requestedLocation, progress);
                            ProjectBuildResult result = BuildProjectEditor(projectFile, progress);
                            if (SUCCEEDED(comResult)) CoUninitialize();
                            return result;
                        }
                        catch (const std::exception& error)
                        {
                            if (SUCCEEDED(comResult)) CoUninitialize();
                            failure.message = error.what();
                            return failure;
                        }
                    });
            }
            ImGui::EndDisabled();
            ImGui::EndGroup();
            ImGui::EndGroup();

            if (openSetupPopup)
            {
                ImGui::OpenPopup("Project Setup");
                openSetupPopup = false;
            }
            ImGui::SetNextWindowSize({ 500.f, 0.f }, ImGuiCond_Appearing);
            if (ImGui::BeginPopupModal("Project Setup", nullptr,
                ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove))
            {
                ImGui::Text("%s", creatingProject ? "Creating New Project" : "Preparing Project Editor");
                ImGui::Spacing();
                const float progress = setupProgress ? setupProgress->value.load() : 0.f;
                const ProjectSetupStage stage = setupProgress
                    ? setupProgress->stage.load() : ProjectSetupStage::Validating;
                ImGui::TextWrapped("%s", SetupStageLabel(stage));
                ImGui::Spacing();
                ImGui::ProgressBar(progress, { 450.f, 22.f });
                ImGui::Spacing();
                ImGui::TextDisabled("The launcher will open the Editor automatically when setup finishes.");
                if (!building)
                {
                    ImGui::CloseCurrentPopup();
                    setupProgress.reset();
                    creatingProject = false;
                }
                ImGui::EndPopup();
            }

            ImGui::SetNextWindowSize({ 560.f, 0.f }, ImGuiCond_Appearing);
            if (ImGui::BeginPopupModal("Delete Project?", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
            {
                const fs::path deleteRoot = fs::path(pendingDeleteProject).parent_path();
                ImGui::TextWrapped("Permanently delete this project and every file in its folder?");
                ImGui::Spacing();
                ImGui::TextWrapped("%s", deleteRoot.string().c_str());
                ImGui::Spacing();
                ImGui::TextColored({ 1.f, 0.45f, 0.35f, 1.f }, "This cannot be undone.");
                ImGui::Spacing();
                if (ImGui::Button("Delete Permanently", { 160.f, 32.f }))
                {
                    std::error_code deleteError;
                    fs::remove_all(deleteRoot, deleteError);
                    if (deleteError)
                        status = "Could not delete project: " + deleteError.message();
                    else
                    {
                        auto project = std::find(projects.begin(), projects.end(), pendingDeleteProject);
                        if (project != projects.end())
                            projects.erase(project);
                        SaveRecentProjects(projects);
                        selected = projects.empty() ? -1 : 0;
                        status = "Project deleted: " + deleteRoot.string();
                    }
                    pendingDeleteProject.clear();
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine();
                if (ImGui::Button("Cancel", { 100.f, 32.f }))
                {
                    pendingDeleteProject.clear();
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            ImGui::End();
        });

        if (!renderer->IsDirty() && !building &&
            !uiBackend->NeedsContinuousRendering())
            MsgWaitForMultipleObjectsEx(0, nullptr, 50, QS_ALLINPUT,
                MWMO_INPUTAVAILABLE);
    };

    window->Show();
    window->Run();
    // Destroying the window still sends it messages: none may reach the UI
    // and renderer released before it.
    window->WndProcHook = nullptr;
    window->OnResize = nullptr;
    uiBackend.reset();
    renderer.reset();
    window.reset();

    // Destroying the launcher window after its loop exits can enqueue another
    // WM_QUIT. Do not let that launcher-only message close the editor window
    // that is about to be created for the selected project.
    MSG message{};
    while (PeekMessageW(&message, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE)) {}

    if (!result.empty()) RememberProject(result);
    return result;
}
}
