#include "Editor/ProjectHub.h"

#include "Core/Serialization/Json.h"

#include "Core/Platform/WinApi.h"
#include <shobjidl.h>
#include <wrl/client.h>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <stdexcept>

#ifndef ENGINE_ROOT_PATH
#define ENGINE_ROOT_PATH "."
#endif
#ifndef ENGINE_ASSETS_PATH
#define ENGINE_ASSETS_PATH "Engine/Core/Assets/"
#endif

namespace Engine::Editor
{
namespace fs = std::filesystem;

namespace
{
std::string EnvironmentVariable(const char* name)
{
    char* value = nullptr;
    size_t length = 0;
    if (_dupenv_s(&value, &length, name) != 0 || !value)
        return {};
    std::string result(value);
    free(value);
    return result;
}

fs::path RecentProjectsFile()
{
    const std::string localAppData = EnvironmentVariable("LOCALAPPDATA");
    fs::path directory = !localAppData.empty() ? fs::path(localAppData) / "EngineProject"
                                              : fs::temp_directory_path() / "EngineProject";
    std::error_code error;
    fs::create_directories(directory, error);
    return directory / "recent-projects.txt";
}

std::string ReadText(const fs::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw std::runtime_error("Could not read template: " + path.string());
    return { std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>() };
}

void ReplaceAll(std::string& text, const std::string& from, const std::string& to)
{
    size_t offset = 0;
    while ((offset = text.find(from, offset)) != std::string::npos)
    {
        text.replace(offset, from.size(), to);
        offset += to.size();
    }
}

void WriteTemplate(const fs::path& source, const fs::path& destination,
    const std::string& projectName)
{
    std::string content = ReadText(source);
    std::error_code engineRootError;
    const fs::path resolvedEngineRoot = fs::weakly_canonical(
        fs::path(ENGINE_ROOT_PATH), engineRootError);
    std::string engineRoot = (engineRootError
        ? fs::absolute(fs::path(ENGINE_ROOT_PATH))
        : resolvedEngineRoot).generic_string();
    ReplaceAll(content, "{{PROJECT_NAME}}", projectName);
    ReplaceAll(content, "{{ENGINE_ROOT}}", engineRoot);
    std::ofstream output(destination, std::ios::binary | std::ios::trunc);
    if (!output)
        throw std::runtime_error("Could not create: " + destination.string());
    output << content;
}

void CreateEditorShortcut(const fs::path& projectRoot, const fs::path& projectFile,
    const std::string& projectName)
{
    // Where the template's devoptimized preset builds it.
    const fs::path editorExecutable =
        projectRoot / "build" / "Debug" / "RelWithDebInfo" / "Editor.exe";
    const fs::path shortcutPath = projectRoot / ("Open " + projectName + " Editor.lnk");

    Microsoft::WRL::ComPtr<IShellLinkW> shortcut;
    HRESULT result = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&shortcut));
    if (FAILED(result))
        throw std::runtime_error("Could not create the project editor shortcut.");

    const std::wstring arguments = L"\"" + projectFile.wstring() + L"\"";
    const std::wstring description = L"Open " + fs::path(projectName).wstring() +
        L" in EngineProject Editor";
    if (FAILED(shortcut->SetPath(editorExecutable.c_str())) ||
        FAILED(shortcut->SetArguments(arguments.c_str())) ||
        FAILED(shortcut->SetWorkingDirectory(projectRoot.c_str())) ||
        FAILED(shortcut->SetDescription(description.c_str())) ||
        FAILED(shortcut->SetIconLocation(editorExecutable.c_str(), 0)))
    {
        throw std::runtime_error("Could not configure the project editor shortcut.");
    }

    Microsoft::WRL::ComPtr<IPersistFile> persistFile;
    if (FAILED(shortcut.As(&persistFile)) ||
        FAILED(persistFile->Save(shortcutPath.c_str(), TRUE)))
    {
        throw std::runtime_error("Could not save the project editor shortcut: " +
            shortcutPath.string());
    }
}

// The engine's assets a new project starts with: all but those listed in
// not_in_new_projects.txt (large demo content and asset features), which its
// scenes still find in the engine (Mesh::ResolveFilePath).
void CopyTemplateAssets(const fs::path& source, const fs::path& target)
{
    constexpr const char* ListName = "not_in_new_projects.txt";
    std::set<std::string> skipped{ListName};
    std::ifstream list(source / ListName);
    for (std::string line; std::getline(list, line);)
    {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '/')) line.pop_back();
        if (!line.empty() && line.front() != '#') skipped.insert(line);
    }
    fs::create_directories(target);
    for (auto entry = fs::recursive_directory_iterator(source); entry != fs::recursive_directory_iterator(); ++entry)
    {
        const fs::path relative = entry->path().lexically_relative(source);
        if (skipped.count(relative.generic_string()))
        {
            entry.disable_recursion_pending();
            continue;
        }
        if (entry->is_directory()) fs::create_directories(target / relative);
        else fs::copy_file(entry->path(), target / relative);
    }
}

bool RunCommand(const std::wstring& command, const fs::path& workingDirectory,
    const fs::path& logFile)
{
    HANDLE log = CreateFileW(logFile.c_str(), FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (log == INVALID_HANDLE_VALUE)
        return false;

    SetHandleInformation(log, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = log;
    startup.hStdError = log;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION process{};
    std::vector<wchar_t> mutableCommand(command.begin(), command.end());
    mutableCommand.push_back(L'\0');

    const BOOL created = CreateProcessW(nullptr, mutableCommand.data(), nullptr, nullptr,
        TRUE, CREATE_NO_WINDOW, nullptr, workingDirectory.c_str(), &startup, &process);
    CloseHandle(log);
    if (!created)
        return false;

    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD exitCode = 1;
    GetExitCodeProcess(process.hProcess, &exitCode);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return exitCode == 0;
}

struct EditorPresets
{
    std::string configure, build;
};

// The project's presets for its editor: optimized with symbols where there is
// one (the projects in their own repositories), else Debug (the template's),
// else the first. Throws when the project has none.
EditorPresets ChooseEditorPresets(const fs::path& projectRoot)
{
    const auto file = Serialization::JsonParseFile((projectRoot / "CMakePresets.json").string());
    const auto& presets = file["buildPresets"];
    EditorPresets chosen;
    int chosenRank = 3;
    for (size_t index = 0; index < presets.ArraySize(); ++index)
    {
        const auto& preset = presets.ArrayAt(index);
        if (!preset["name"].IsString() || !preset["configurePreset"].IsString() || preset["hidden"].AsBool())
            continue;
        const std::string& name = preset["name"].AsString();
        const int rank = name == "devoptimized" ? 0 : name == "debug" ? 1 : 2;
        if (rank >= chosenRank) continue;
        chosen = { preset["configurePreset"].AsString(), name };
        chosenRank = rank;
    }
    if (chosen.build.empty())
        throw std::runtime_error("CMakePresets.json has no build preset with a configurePreset.");
    return chosen;
}
}

const char* SetupStageLabel(ProjectSetupStage stage)
{
    switch (stage)
    {
    case ProjectSetupStage::Validating: return "Validating project settings...";
    case ProjectSetupStage::CreatingFolders: return "Creating project folders...";
    case ProjectSetupStage::CopyingAssets: return "Copying starter assets...";
    case ProjectSetupStage::WritingProjectFiles: return "Writing project and Visual Studio files...";
    case ProjectSetupStage::CreatingShortcut: return "Creating the Editor shortcut...";
    case ProjectSetupStage::Configuring: return "Configuring the project with CMake...";
    case ProjectSetupStage::Building: return "Building the project Editor...";
    case ProjectSetupStage::Launching: return "Starting the project Editor...";
    }
    return "Preparing project...";
}

std::vector<std::string> LoadRecentProjects()
{
    std::vector<std::string> projects;
    std::ifstream input(RecentProjectsFile());
    std::string line;
    while (std::getline(input, line))
    {
        if (line.empty()) continue;
        // Deleted projects leave the list; one on a drive that is not
        // connected now stays.
        std::error_code error;
        const fs::path project(line);
        if (fs::exists(project, error) || !fs::exists(project.root_path(), error))
            projects.push_back(line);
    }
    return projects;
}

void SaveRecentProjects(const std::vector<std::string>& projects)
{
    std::ofstream output(RecentProjectsFile(), std::ios::trunc);
    for (const auto& project : projects)
        output << project << '\n';
}

std::string AbsoluteProjectPath(const std::string& path)
{
    std::error_code error;
    const fs::path absolute = fs::weakly_canonical(fs::absolute(fs::path(path)), error);
    return (error ? fs::absolute(fs::path(path)) : absolute).string();
}

std::string DefaultProjectFolder()
{
    const std::string userProfile = EnvironmentVariable("USERPROFILE");
    return userProfile.empty() ? std::string() : (fs::path(userProfile) / "Documents").string();
}

std::string CreateProject(const std::string& name, const std::string& location,
    const std::shared_ptr<ProjectSetupProgress>& progress)
{
    if (progress) progress->Set(0.03f, ProjectSetupStage::Validating);
    if (name.empty())
        throw std::runtime_error("Enter a project name.");
    if (!std::isalpha(static_cast<unsigned char>(name.front())))
        throw std::runtime_error("Project names must begin with a letter.");
    for (char character : name)
        if (!std::isalnum(static_cast<unsigned char>(character)) && character != '_' && character != '-')
            throw std::runtime_error("Project names may contain only letters, numbers, '_' and '-'.");
    if (location.empty())
        throw std::runtime_error("Choose a parent directory.");

    const fs::path projectRoot = fs::path(location) / name;
    if (fs::exists(projectRoot))
        throw std::runtime_error("The project directory already exists: " + projectRoot.string());

    const fs::path templateRoot = fs::path(ENGINE_ROOT_PATH) / "ProjectTemplate";
    try
    {
        if (progress) progress->Set(0.10f, ProjectSetupStage::CreatingFolders);
        fs::create_directories(projectRoot / ".vscode");
        if (progress) progress->Set(0.18f, ProjectSetupStage::CopyingAssets);
        CopyTemplateAssets(fs::path(ENGINE_ASSETS_PATH), projectRoot / "Assets");
        if (progress) progress->Set(0.35f, ProjectSetupStage::WritingProjectFiles);
        WriteTemplate(templateRoot / "CMakeLists.txt.in", projectRoot / "CMakeLists.txt", name);
        WriteTemplate(templateRoot / "CMakePresets.json.in", projectRoot / "CMakePresets.json", name);
        WriteTemplate(templateRoot / "Project.proj.in", projectRoot / (name + ".proj"), name);
        WriteTemplate(templateRoot / "tasks.json.in", projectRoot / ".vscode" / "tasks.json", name);
        WriteTemplate(templateRoot / "launch.json.in", projectRoot / ".vscode" / "launch.json", name);
        WriteTemplate(templateRoot / "gitignore.in", projectRoot / ".gitignore", name);
        if (progress) progress->Set(0.48f, ProjectSetupStage::CreatingShortcut);
        CreateEditorShortcut(projectRoot, projectRoot / (name + ".proj"), name);
    }
    catch (...)
    {
        std::error_code ignored;
        fs::remove_all(projectRoot, ignored);
        throw;
    }
    return AbsoluteProjectPath((projectRoot / (name + ".proj")).string());
}

ProjectBuildResult BuildProjectEditor(const std::string& projectFile,
    const std::shared_ptr<ProjectSetupProgress>& progress)
{
    ProjectBuildResult result{};
    result.projectFile = projectFile;
    const fs::path projectRoot = fs::path(projectFile).parent_path();
    const fs::path logFile = projectRoot / "project-build.log";
    EditorPresets presets;
    try
    {
        presets = ChooseEditorPresets(projectRoot);
    }
    catch (const std::exception& error)
    {
        result.message = "Cannot build the editor of " + projectRoot.string() + ": " + error.what();
        return result;
    }
    const auto quoted = [](const std::string& name) { return L"\"" + fs::u8path(name).wstring() + L"\""; };

    std::ofstream(logFile, std::ios::trunc)
        << "Configuring and building the EngineProject editor for " << projectRoot.string()
        << " (configure preset " << presets.configure << ", build preset " << presets.build << ")\n";

    if (progress) progress->Set(0.55f, ProjectSetupStage::Configuring);
    const std::wstring configure = L"cmake --preset " + quoted(presets.configure);
    if (!RunCommand(configure, projectRoot, logFile))
    {
        result.message = "Project configuration failed. See " + logFile.string();
        return result;
    }

    if (progress) progress->Set(0.70f, ProjectSetupStage::Building);
    const std::wstring build = L"cmake --build --preset " + quoted(presets.build) + L" --target Editor --parallel";
    if (RunCommand(build, projectRoot, logFile))
        result.editorExecutable = FindProjectEditor(projectFile);
    if (result.editorExecutable.empty())
    {
        result.message = "Editor build failed. See " + logFile.string();
        return result;
    }

    result.success = true;
    result.message = "Editor build completed.";
    if (progress) progress->Set(0.95f, ProjectSetupStage::Launching);
    return result;
}

bool LaunchProjectEditor(const std::string& executable, const std::string& projectFile)
{
    const fs::path projectRoot = fs::path(projectFile).parent_path();
    auto launch = [&](const std::wstring& extraArguments) -> bool
    {
        std::wstring command = L"\"" + fs::path(executable).wstring() + L"\" \"" +
            fs::path(projectFile).wstring() + L"\"" + extraArguments;
        std::vector<wchar_t> mutableCommand(command.begin(), command.end());
        mutableCommand.push_back(L'\0');
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        const BOOL created = CreateProcessW(fs::path(executable).c_str(), mutableCommand.data(),
            nullptr, nullptr, FALSE, 0, nullptr, projectRoot.c_str(), &startup, &process);
        if (!created)
            return false;

        // A process can remain alive while a renderer error dialog is open. Only
        // close the hub after the real editor window has finished initializing
        // and become visible.
        bool editorReady = false;
        for (int attempt = 0; attempt < 50 && !editorReady; ++attempt)
        {
            if (WaitForSingleObject(process.hProcess, 0) == WAIT_OBJECT_0)
                break;

            struct WindowSearch
            {
                DWORD processId;
                bool found;
            } search{ process.dwProcessId, false };
            EnumWindows([](HWND hwnd, LPARAM parameter) -> BOOL
            {
                auto* search = reinterpret_cast<WindowSearch*>(parameter);
                DWORD windowProcessId = 0;
                GetWindowThreadProcessId(hwnd, &windowProcessId);
                if (windowProcessId != search->processId || !IsWindowVisible(hwnd))
                    return TRUE;

                wchar_t title[128]{};
                GetWindowTextW(hwnd, title, static_cast<int>(std::size(title)));
                if (std::wstring(title).rfind(L"Engine Editor", 0) == 0)
                {
                    search->found = true;
                    return FALSE;
                }
                return TRUE;
            }, reinterpret_cast<LPARAM>(&search));
            editorReady = search.found;
            if (!editorReady)
                Sleep(100);
        }

        if (!editorReady && WaitForSingleObject(process.hProcess, 0) == WAIT_TIMEOUT)
        {
            TerminateProcess(process.hProcess, 1);
            WaitForSingleObject(process.hProcess, 1000);
        }
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        return editorReady;
    };

    if (launch(L""))
        return true;

    // A fresh process avoids reusing partially initialized graphics state.
    return launch(L" --editor-renderer DirectX11");
}

std::string FindProjectEditor(const std::string& projectFile)
{
    const fs::path build = fs::path(projectFile).parent_path() / "build";
    std::string newest;
    fs::file_time_type newestTime{};
    // Any configuration and preset: build/<config>/Editor.exe in a tree of its
    // own, build/<preset>/<config>/Editor.exe in a generated project.
    constexpr int deepest = 3;
    std::error_code error;
    fs::recursive_directory_iterator entry(build, fs::directory_options::skip_permission_denied, error);
    for (; !error && entry != fs::recursive_directory_iterator(); entry.increment(error))
    {
        std::error_code ignored;
        const fs::path& path = entry->path();
        if (entry->is_directory(ignored))
        {
            // Object files and downloaded sources: large, and no editor in them.
            if (entry.depth() >= deepest || path.extension() == ".dir" ||
                path.filename() == "_deps" || path.filename() == "CMakeFiles")
                entry.disable_recursion_pending();
            continue;
        }
        if (path.filename() != "Editor.exe") continue;
        const auto time = entry->last_write_time(ignored);
        if (ignored || (!newest.empty() && time <= newestTime)) continue;
        newest = path.string();
        newestTime = time;
    }
    return newest;
}

bool StartProjectHub(std::string& error)
{
    wchar_t executable[MAX_PATH]{};
    GetModuleFileNameW(nullptr, executable, MAX_PATH);
    // Not in the project's folder: the hub would replace its editor-startup.log.
    const fs::path folder = fs::path(executable).parent_path();
    std::wstring command = L"\"" + std::wstring(executable) + L"\" --project-hub";
    // An editor started in the background still opens the hub where the user
    // sees it; Core/Startup/LaunchActivation.h decides without the variable.
    wchar_t background[8]{};
    const bool hadBackground = GetEnvironmentVariableW(L"ENGINE_LAUNCH_BACKGROUND", background,
        static_cast<DWORD>(std::size(background))) > 0;
    if (hadBackground) SetEnvironmentVariableW(L"ENGINE_LAUNCH_BACKGROUND", nullptr);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    const BOOL created = CreateProcessW(executable, command.data(), nullptr, nullptr, FALSE, 0,
        nullptr, folder.c_str(), &startup, &process);
    const DWORD code = created ? 0 : GetLastError();
    if (hadBackground) SetEnvironmentVariableW(L"ENGINE_LAUNCH_BACKGROUND", background);
    if (!created)
    {
        error = "Could not start the Project Hub (Windows error " + std::to_string(code) + ").";
        return false;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}

void RememberProject(const std::string& projectFile)
{
    if (projectFile.empty()) return;
    const std::string absolute = AbsoluteProjectPath(projectFile);
    auto projects = LoadRecentProjects();
    projects.erase(std::remove(projects.begin(), projects.end(), absolute), projects.end());
    projects.insert(projects.begin(), absolute);
    if (projects.size() > 12) projects.resize(12);
    SaveRecentProjects(projects);
}
}
