// `engine`: runs commands in an open editor from a terminal, and starts
// editors. Everything the editor can do is registered there
// (Engine/Editor/Commands); this program passes the words on and prints what
// comes back, so new commands need no change here.
#include "Core/Commands/CommandPipe.h"
#include "Core/Commands/CommandRegistry.h"
#include "Editor/ProjectHub.h"

#include <Windows.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#ifndef ENGINE_ROOT_PATH
#define ENGINE_ROOT_PATH "."
#endif

namespace
{
using namespace Engine::Commands;
namespace fs = std::filesystem;

const char* const GlobalHelp =
    "\nOptions for every command:\n"
    "  --json              print the result as JSON (data, error, exitCode, log)\n"
    "  --instance <which>  the editor to use: its process id or project name\n"
    "  --timeout <s>       give up after this many seconds (exit code 4)\n"
    "  --no-wait           return once the command has started; long work names its job\n"
    "  --headless[=scene]  without an open editor: one that nobody sees runs the command\n"
    "                      and ends ('editor open --headless' keeps it for several)\n"
    "  --verbose           also print the editor's Info log while it runs\n"
    "  --quiet             print no log\n"
    "Exit codes: 0 done, 1 failed, 2 wrong usage, 3 no editor, 4 timed out.\n";

struct Options
{
    bool json = false, verbose = false, quiet = false, wait = true, follow = false, headless = false;
    double timeout = 0.;
    std::string instance, scene;
};

std::string Utf8(const std::wstring& text)
{
    if (text.empty()) return {};
    std::string result(static_cast<size_t>(WideCharToMultiByte(CP_UTF8, 0, text.data(),
        static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(),
        static_cast<int>(result.size()), nullptr, nullptr);
    return result;
}

std::string Lower(std::string text)
{
    for (char& character : text) character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    return text;
}

void PrintLine(FILE* stream, const std::string& text)
{
    if (text.empty()) return;
    std::fwrite(text.data(), 1, text.size(), stream);
    if (text.back() != '\n') std::fputc('\n', stream);
    std::fflush(stream);
}

std::string CurrentDirectory()
{
    std::error_code error;
    return fs::current_path(error).u8string();
}

// ---- Running editors -------------------------------------------------------
struct Instance
{
    unsigned long processId = 0;
    std::string project, projectFile, directory;
    bool answers = false, headless = false, oneShot = false;
};

Instance Ask(unsigned long processId)
{
    Instance instance;
    instance.processId = processId;
    CommandConnection connection;
    std::string error;
    JsonValue ping = JsonValue::MakeObject(), reply;
    ping.Set("protocol", JsonValue(CommandProtocolVersion));
    ping.Set("ping", JsonValue(true));
    if (connection.Connect(processId, 2000, error) && connection.Write(ping) &&
        connection.Read(reply, 3000) == CommandConnection::ReadResult::Message)
    {
        const JsonValue& answer = reply;
        instance.answers = true;
        instance.project = answer["project"].AsString();
        instance.projectFile = answer["projectFile"].AsString();
        instance.directory = answer["directory"].AsString();
        instance.headless = answer["headless"].IsBool() && answer["headless"].AsBool();
        instance.oneShot = answer["oneShot"].IsBool() && answer["oneShot"].AsBool();
    }
    return instance;
}

std::vector<Instance> FindInstances()
{
    std::vector<Instance> instances;
    for (const unsigned long processId : FindCommandPipes()) instances.push_back(Ask(processId));
    return instances;
}

std::string DescribeInstances(const std::vector<Instance>& instances)
{
    std::string text;
    for (const auto& instance : instances)
        text += std::to_string(instance.processId) + "  " + (instance.answers ? instance.project : "(does not answer)") +
            "  " + (instance.projectFile.empty() ? instance.directory : instance.projectFile) +
            (instance.oneShot ? "  (headless, one command)" : instance.headless ? "  (headless)" : "") + "\n";
    return text;
}

bool Contains(const std::string& folder, const std::string& path)
{
    std::error_code error;
    const fs::path base = fs::weakly_canonical(fs::u8path(folder), error);
    const fs::path inside = fs::weakly_canonical(fs::u8path(path), error);
    const std::string relative = inside.lexically_relative(base).generic_string();
    return !folder.empty() && !relative.empty() && relative != ".." && relative.rfind("../", 0) != 0;
}

// The editor a command is for: the named one, the one whose Terminal panel
// this is, the only one, or the one whose project the caller is in.
std::optional<Instance> Choose(const Options& options, std::string& error)
{
    char variable[32]{};
    GetEnvironmentVariableA(EditorProcessVariable, variable, sizeof(variable));
    const auto pipes = FindCommandPipes();
    const unsigned long own = std::strtoul(variable, nullptr, 10);
    if (options.instance.empty() && own && std::find(pipes.begin(), pipes.end(), own) != pipes.end())
        return Instance{ own };
    auto instances = FindInstances();
    // Another caller's headless run is no editor to send commands to.
    if (options.instance.empty())
        instances.erase(std::remove_if(instances.begin(), instances.end(),
            [](const Instance& instance) { return instance.oneShot; }), instances.end());
    if (options.instance.empty() && instances.size() == 1) return instances.front();
    if (instances.empty())
    {
        error = "No editor is running, or it does not allow commands (Project Preferences > Editor)."
            " 'engine editor open' starts one.";
        return std::nullopt;
    }
    std::vector<Instance> matches;
    for (const auto& instance : instances)
        if (options.instance.empty() ? Contains(instance.directory, CurrentDirectory())
            : std::to_string(instance.processId) == options.instance ||
                Lower(instance.project) == Lower(options.instance)) matches.push_back(instance);
    if (matches.size() == 1) return matches.front();
    error = (matches.empty() ? options.instance.empty() ? "Several editors are running" : "No editor matches '" + options.instance + "'"
        : std::string("Several editors match")) + ". Choose one with --instance <process id>:\n" + DescribeInstances(instances);
    return std::nullopt;
}

// ---- Asking an editor ------------------------------------------------------
struct Reply
{
    CommandResult result;
    JsonValue log = JsonValue::MakeArray();
    double milliseconds = 0., logCursor = 0.;
};

Reply Send(const Instance& instance, const Options& options, JsonValue request)
{
    Reply reply;
    CommandConnection connection;
    std::string error;
    request.Set("protocol", JsonValue(CommandProtocolVersion));
    request.Set("directory", JsonValue(CurrentDirectory()));
    request.Set("timeoutSeconds", JsonValue(options.timeout));
    request.Set("wait", JsonValue(options.wait));
    if (!connection.Connect(instance.processId, 10000, error) || !connection.Write(request))
    {
        reply.result = CommandResult::Failure("The editor does not answer" + (error.empty() ? "." : ": " + error), NoEditor);
        return reply;
    }
    while (true)
    {
        JsonValue received;
        if (connection.Read(received, CommandConnection::Forever) != CommandConnection::ReadResult::Message)
        {
            reply.result = CommandResult::Failure("The editor closed before it answered.", NoEditor);
            return reply;
        }
        const JsonValue& message = received;
        const std::string type = message["type"].AsString();
        if (type == "result")
        {
            reply.result.exitCode = message["exitCode"].AsInt();
            reply.result.text = message["text"].AsString();
            reply.result.error = message["error"].AsString();
            reply.result.data = message["data"];
            reply.milliseconds = message["milliseconds"].AsDouble();
            reply.logCursor = message["logCursor"].AsDouble();
            return reply;
        }
        if (options.quiet) continue;
        if (type == "status") { PrintLine(stderr, message["message"].AsString()); continue; }
        const std::string level = message["level"].AsString();
        const bool problem = level == "Warning" || level == "Error";
        if (options.json)
        {
            if (!problem && !options.verbose) continue;
            JsonValue entry = JsonValue::MakeObject();
            entry.Set("level", message["level"]);
            entry.Set("message", message["message"]);
            reply.log.Push(std::move(entry));
        }
        else if (problem) PrintLine(stderr, "[" + level + "] " + message["message"].AsString());
        else if (level == "Build" || options.verbose) PrintLine(stderr, message["message"].AsString());
    }
}

int Print(const Reply& reply, const Options& options)
{
    const CommandResult& result = reply.result;
    if (options.json)
    {
        JsonValue output = JsonValue::MakeObject();
        output.Set("exitCode", JsonValue(result.exitCode));
        output.Set("error", JsonValue(result.error));
        output.Set("text", JsonValue(result.text));
        output.Set("data", result.data);
        output.Set("log", reply.log);
        output.Set("milliseconds", JsonValue(reply.milliseconds));
        output.Set("logCursor", JsonValue(reply.logCursor));
        PrintLine(stdout, Engine::Serialization::JsonWrite(output));
        return result.exitCode;
    }
    if (result.text.empty() && result.Ok() && result.data.ObjectSize())
        PrintLine(stdout, Engine::Serialization::JsonWrite(result.data));
    PrintLine(stdout, result.text);
    if (!result.error.empty()) PrintLine(stderr, "Error: " + result.error);
    return result.exitCode;
}

// `log --follow`: the Console as it grows, until Ctrl+C or the editor closes.
int Follow(const Instance& instance, const Options& options, std::vector<std::string> words)
{
    double cursor = -1.;
    while (true)
    {
        JsonValue list = JsonValue::MakeArray(), request = JsonValue::MakeObject();
        for (const auto& word : words) list.Push(JsonValue(word));
        if (cursor >= 0.)
        {
            list.Push(JsonValue("--since"));
            list.Push(JsonValue(std::to_string(static_cast<long long>(cursor))));
            list.Push(JsonValue("--limit"));
            list.Push(JsonValue("0"));
        }
        request.Set("words", std::move(list));
        const Reply reply = Send(instance, options, std::move(request));
        if (!reply.result.Ok()) return Print(reply, options);
        if (cursor < 0.)
        {
            // From here on --since and --limit are this loop's own.
            std::vector<std::string> kept;
            for (size_t index = 0; index < words.size(); ++index)
                if (words[index] == "--since" || words[index] == "--limit") ++index;
                else if (words[index].rfind("--since=", 0) != 0 && words[index].rfind("--limit=", 0) != 0) kept.push_back(words[index]);
            words = std::move(kept);
        }
        const JsonValue& data = reply.result.data;
        cursor = data["cursor"].AsDouble();
        for (size_t index = 0; index < data["entries"].ArraySize(); ++index)
        {
            const JsonValue& entry = data["entries"].ArrayAt(index);
            PrintLine(stdout, options.json ? Engine::Serialization::JsonWriteCompact(entry)
                : entry["time"].AsString() + " [" + entry["level"].AsString() + "] " + entry["message"].AsString());
        }
        Sleep(500);
    }
}

// ---- Commands of this program ----------------------------------------------
struct CliContext : CommandContext
{
    Options options;
};

std::string ExecutableFolder()
{
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    return fs::path(path).parent_path().string();
}

// A .proj file, or the folder of one. Empty without.
std::string ProjectIn(const fs::path& path)
{
    std::error_code error;
    if (fs::is_regular_file(path, error) && path.extension() == ".proj")
        return Engine::Editor::AbsoluteProjectPath(path.string());
    std::vector<fs::path> found;
    for (const auto& entry : fs::directory_iterator(path, error))
        if (entry.path().extension() == ".proj") found.push_back(entry.path());
    return found.size() == 1 ? Engine::Editor::AbsoluteProjectPath(found.front().string()) : std::string();
}

// A path, a folder, or the name of a project opened before.
std::string FindProject(const std::string& name)
{
    if (const std::string project = ProjectIn(fs::u8path(name)); !project.empty()) return project;
    for (const auto& recent : Engine::Editor::LoadRecentProjects())
        if (Lower(fs::path(recent).stem().string()) == Lower(name)) return recent;
    return {};
}

std::string ProjectAroundCaller()
{
    std::error_code error;
    for (fs::path folder = fs::current_path(error); !folder.empty(); folder = folder.parent_path())
    {
        if (const std::string project = ProjectIn(folder); !project.empty()) return project;
        if (folder == folder.root_path()) break;
    }
    return {};
}

// So that the started program reads the same argument back.
std::wstring QuotedArgument(const std::string& text)
{
    const std::wstring value = fs::u8path(text).wstring();
    if (!value.empty() && value.find_first_of(L" \t\"") == std::wstring::npos) return value;
    std::wstring result = L"\"";
    size_t backslashes = 0;
    for (const wchar_t character : value)
    {
        if (character == L'\\') { ++backslashes; continue; }
        // Backslashes are doubled only before a quote.
        result.append(character == L'"' ? backslashes * 2 + 1 : backslashes, L'\\');
        backslashes = 0;
        result += character;
    }
    return result.append(backslashes * 2, L'\\') + L"\"";
}

struct StartedEditor
{
    HANDLE process = nullptr;
    unsigned long processId = 0;
    std::string executable;
    fs::path directory;

    StartedEditor() = default;
    StartedEditor(const StartedEditor&) = delete;
    StartedEditor& operator=(const StartedEditor&) = delete;
    ~StartedEditor() { if (process) CloseHandle(process); }
};

fs::path ProjectDirectory(const std::string& project)
{
    return project.empty() ? fs::path(ENGINE_ROOT_PATH) : fs::path(project).parent_path();
}

// Starts the project's editor (empty: the Engine Sandbox) with these arguments.
// False with the reason in error.
bool StartEditor(const std::string& project, const std::wstring& arguments, bool background,
    StartedEditor& started, std::string& error)
{
    std::error_code ignored;
    started.directory = ProjectDirectory(project);
    started.executable = project.empty()
        ? (fs::path(ExecutableFolder()) / "Editor.exe").string() : Engine::Editor::FindProjectEditor(project);
    if (started.executable.empty() || !fs::exists(started.executable, ignored))
    {
        error = project.empty() ? "There is no Editor.exe beside this program. Build the Editor target."
            : "The project's editor is not built yet. 'engine hub build \"" + project + "\"' builds it.";
        return false;
    }
    std::wstring line = L"\"" + fs::path(started.executable).wstring() + L"\"";
    if (!project.empty()) line += L" \"" + fs::path(project).wstring() + L"\"";
    line += arguments;
    // Starts without taking the focus (Core/Startup/LaunchActivation.h).
    if (background) SetEnvironmentVariableW(L"ENGINE_LAUNCH_BACKGROUND", L"1");
    SetEnvironmentVariableA(EditorProcessVariable, nullptr);

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    if (background) { startup.dwFlags = STARTF_USESHOWWINDOW; startup.wShowWindow = SW_SHOWNOACTIVATE; }
    PROCESS_INFORMATION process{};
    // No inherited handles: a caller reading this program's output must not
    // wait for the editor to close.
    if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr,
            started.directory.wstring().c_str(), &startup, &process))
    {
        error = "Could not start " + started.executable + ".";
        return false;
    }
    CloseHandle(process.hThread);
    started.process = process.hProcess;
    started.processId = process.dwProcessId;
    return true;
}

// Until it takes commands. False with the reason in failure.
bool WaitForEditor(const StartedEditor& started, double seconds, CommandResult& failure)
{
    const ULONGLONG begin = GetTickCount64();
    while (static_cast<double>(GetTickCount64() - begin) < seconds * 1000.)
    {
        if (WaitForSingleObject(started.process, 100) == WAIT_OBJECT_0)
        {
            DWORD code = 0;
            GetExitCodeProcess(started.process, &code);
            failure = CommandResult::Failure("The editor ended while starting (exit code " + std::to_string(code) +
                "). See " + (started.directory / "editor-startup.log").string() + ".");
            return false;
        }
        const auto pipes = FindCommandPipes();
        if (std::find(pipes.begin(), pipes.end(), started.processId) != pipes.end()) return true;
    }
    failure = CommandResult::Failure("The editor (process " + std::to_string(started.processId) + ") started but does not take"
        " commands yet. It may still be loading, show a message, or not allow commands (Project Preferences > Editor).", TimedOut);
    return false;
}

// Adds "--scene <file>"; false with the reason when there is no such file.
bool AddScene(const std::string& typed, const std::string& project, std::wstring& line, std::string& error)
{
    std::error_code ignored;
    fs::path scene = fs::u8path(typed);
    if (fs::exists(scene, ignored)) scene = fs::absolute(scene, ignored);
    else if (!fs::exists(ProjectDirectory(project) / scene, ignored)) { error = "Scene file not found: " + typed; return false; }
    line += L" --scene \"" + scene.wstring() + L"\"";
    return true;
}

CommandOutcome OpenEditor(CommandContext& context, const CommandArguments& arguments)
{
    const Options& options = static_cast<CliContext&>(context).options;
    const std::string wanted = arguments.String("project");
    std::string project = arguments.Flag("sandbox") ? std::string() : wanted.empty() ? ProjectAroundCaller() : FindProject(wanted);
    if (!wanted.empty() && project.empty())
        return CommandResult::Failure("No project '" + wanted + "'. 'engine hub list' shows the ones opened before.");
    std::error_code error;
    if (!arguments.Flag("new"))
        for (const auto& instance : FindInstances())
            if (instance.answers && !instance.oneShot && instance.headless == options.headless && (project.empty() ? instance.projectFile.empty()
                : fs::equivalent(fs::u8path(instance.projectFile), project, error)))
                return CommandResult::Success(instance.project + " is already open (process " +
                    std::to_string(instance.processId) + "). --new starts another.");

    std::wstring line;
    std::string problem;
    const std::string scene = arguments.String("scene", options.scene);
    if (!scene.empty() && !AddScene(scene, project, line, problem)) return CommandResult::Failure(problem);
    if (arguments.Has("renderer")) line += L" --editor-renderer " + fs::path(arguments.String("renderer")).wstring();
    if (options.headless) line += L" --headless";
    StartedEditor editor;
    if (!StartEditor(project, line, arguments.Flag("background") || options.headless, editor, problem))
        return CommandResult::Failure(problem);
    JsonValue data = JsonValue::MakeObject();
    data.Set("processId", JsonValue(static_cast<double>(editor.processId)));
    data.Set("executable", JsonValue(editor.executable));
    data.Set("project", JsonValue(project));
    const std::string started = "process " + std::to_string(editor.processId);
    if (!options.wait) return CommandResult::Success("Started, " + started + ".", data);

    CommandResult result;
    if (WaitForEditor(editor, options.timeout > 0. ? options.timeout : 300., result))
        return CommandResult::Success("Opened " + Ask(editor.processId).project + " (" + started +
            (options.headless ? ", headless: 'engine editor close' ends it)." : ")."), data);
    result.data = data;
    return result;
}

void RegisterLocalCommands()
{
    auto& registry = CommandRegistry::Get();
    Command command;
    command.name = "editor.list";
    command.help = "The running editors that take commands.";
    command.run = [](CommandContext&, const CommandArguments&) -> CommandOutcome
    {
        const auto instances = FindInstances();
        JsonValue list = JsonValue::MakeArray();
        for (const auto& instance : instances)
        {
            JsonValue item = JsonValue::MakeObject();
            item.Set("processId", JsonValue(static_cast<double>(instance.processId)));
            item.Set("project", JsonValue(instance.project));
            item.Set("projectFile", JsonValue(instance.projectFile));
            item.Set("directory", JsonValue(instance.directory));
            item.Set("answers", JsonValue(instance.answers));
            item.Set("headless", JsonValue(instance.headless));
            list.Push(std::move(item));
        }
        JsonValue data = JsonValue::MakeObject();
        data.Set("editors", std::move(list));
        return CommandResult::Success(instances.empty() ? "No editor is running." : DescribeInstances(instances), std::move(data));
    };
    registry.Register(command);

    const std::vector<CommandArgument> openOptions = {
        { "scene", ArgumentType::Path, "open this scene instead of the last one" },
        { "renderer", ArgumentType::String, "DirectX11, DirectX12 or Vulkan for this run" },
        { "background", ArgumentType::Boolean, "start without taking the focus" },
        { "new", ArgumentType::Boolean, "start another even if it is already open" } };
    command = {};
    command.name = "editor.open";
    command.help = "Starts an editor and waits until it takes commands: the project you are in, or the Engine Sandbox.";
    command.arguments = { { "project", ArgumentType::String, "a .proj file, its folder, or a recent project's name", false, true } };
    command.arguments.insert(command.arguments.end(), openOptions.begin(), openOptions.end());
    command.arguments.push_back({ "sandbox", ArgumentType::Boolean, "the Engine Sandbox, also from inside a project" });
    command.examples = { "editor open", "editor open MyGame --scene Assets/Scenes/level.scene", "editor open --background", "editor open --headless" };
    command.run = OpenEditor;
    registry.Register(command);

    command = {};
    command.name = "hub.list";
    command.help = "The projects opened last.";
    command.run = [](CommandContext&, const CommandArguments&) -> CommandOutcome
    {
        JsonValue list = JsonValue::MakeArray();
        std::string text;
        for (const auto& project : Engine::Editor::LoadRecentProjects())
        {
            std::error_code error;
            const bool exists = fs::exists(project, error);
            const std::string editor = Engine::Editor::FindProjectEditor(project);
            JsonValue item = JsonValue::MakeObject();
            item.Set("name", JsonValue(fs::path(project).stem().string()));
            item.Set("projectFile", JsonValue(project));
            item.Set("exists", JsonValue(exists));
            item.Set("editor", JsonValue(editor));
            list.Push(std::move(item));
            text += fs::path(project).stem().string() + "  " + project +
                (!exists ? "  (missing)" : editor.empty() ? "  (editor not built)" : "") + "\n";
        }
        JsonValue data = JsonValue::MakeObject();
        data.Set("projects", std::move(list));
        return CommandResult::Success(text.empty() ? "No projects yet." : text, std::move(data));
    };
    registry.Register(command);

    command = {};
    command.name = "hub.open";
    command.help = "Opens a project: editor open with its name.";
    command.arguments = { { "project", ArgumentType::String, "a recent project's name, a .proj file or its folder", true, true } };
    command.arguments.insert(command.arguments.end(), openOptions.begin(), openOptions.end());
    command.run = OpenEditor;
    registry.Register(command);

    const auto build = [](const std::string& project) -> CommandResult
    {
        PrintLine(stderr, "Configuring and building; this takes minutes. Output: " +
            (fs::path(project).parent_path() / "project-build.log").string());
        const auto result = Engine::Editor::BuildProjectEditor(project);
        JsonValue data = JsonValue::MakeObject();
        data.Set("projectFile", JsonValue(project));
        data.Set("editor", JsonValue(result.editorExecutable));
        return result.success ? CommandResult::Success("Built " + result.editorExecutable, std::move(data))
            : CommandResult::Failure(result.message);
    };
    command = {};
    command.name = "hub.create";
    command.help = "Creates a project from the template.";
    command.arguments = {
        { "name", ArgumentType::String, "letters, digits, '_' and '-'", true, true },
        { "location", ArgumentType::Path, "the folder to create it in (default: Documents)", false, true },
        { "build", ArgumentType::Boolean, "also build its editor" } };
    command.examples = { "hub create MyGame C:/Projects --build" };
    command.run = [build](CommandContext&, const CommandArguments& arguments) -> CommandOutcome
    {
        const std::string location = arguments.Has("location")
            ? fs::absolute(fs::u8path(arguments.String("location"))).string() : Engine::Editor::DefaultProjectFolder();
        const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const std::string project = Engine::Editor::CreateProject(arguments.String("name"), location);
        if (SUCCEEDED(com)) CoUninitialize();
        Engine::Editor::RememberProject(project);
        if (arguments.Flag("build")) return build(project);
        JsonValue data = JsonValue::MakeObject();
        data.Set("projectFile", JsonValue(project));
        return CommandResult::Success("Created " + project, std::move(data));
    };
    registry.Register(command);

    command = {};
    command.name = "hub.build";
    command.help = "Configures and builds a project's editor, as the project launcher does.";
    command.arguments = { { "project", ArgumentType::String, "a recent project's name, a .proj file or its folder", true, true } };
    command.run = [build](CommandContext&, const CommandArguments& arguments) -> CommandOutcome
    {
        const std::string project = FindProject(arguments.String("project"));
        if (project.empty()) return CommandResult::Failure("No project '" + arguments.String("project") + "'.");
        return build(project);
    };
    registry.Register(command);
}

// Help for what is here and what the editor has.
int Help(const Options& options, const std::vector<std::string>& words)
{
    std::string topic;
    for (const auto& word : words)
        if (word.rfind("-", 0) != 0) topic += (topic.empty() ? "" : ".") + word;
    const auto& registry = CommandRegistry::Get();
    const bool local = registry.HasTopic(topic);
    JsonValue commands = registry.HelpJson(topic)["commands"];
    std::string text = local ? registry.HelpText(topic) : std::string(), error;
    if (const auto instance = Choose(options, error))
    {
        JsonValue list = JsonValue::MakeArray(), request = JsonValue::MakeObject();
        list.Push(JsonValue("help"));
        for (const auto& word : words) if (word.rfind("-", 0) != 0) list.Push(JsonValue(word));
        request.Set("words", std::move(list));
        const Reply reply = Send(*instance, options, std::move(request));
        if (!reply.result.Ok() && !local) return Print(reply, options);
        if (reply.result.Ok())
        {
            text = reply.result.text + (local ? "\n" + text : "");
            const JsonValue& more = reply.result.data["commands"];
            for (size_t index = 0; index < more.ArraySize(); ++index) commands.Push(more.ArrayAt(index));
        }
    }
    else if (!local) { PrintLine(stderr, "Error: " + error); return NoEditor; }
    else if (topic.empty()) text += "\nMore commands are listed while an editor is open: 'engine editor open'.\n";
    if (topic.empty()) text += GlobalHelp;
    Reply reply;
    reply.result.text = text;
    reply.result.data.Set("commands", std::move(commands));
    return Print(reply, options);
}

// `--headless`: an editor of its own for one command. A command that needs only
// the project runs in it without a window or a graphics device.
int RunHeadless(const Options& options, const std::vector<std::string>& words)
{
    Reply reply;
    const std::string project = ProjectAroundCaller();
    std::wstring line;
    std::string error;
    if (!options.scene.empty() && !AddScene(options.scene, project, line, error))
    {
        reply.result = CommandResult::Failure(error, UsageError);
        return Print(reply, options);
    }
    line += L" --headless";
    for (const auto& word : words) line += L" " + QuotedArgument(word);
    StartedEditor editor;
    if (!StartEditor(project, line, true, editor, error)) reply.result = CommandResult::Failure(error);
    else if (WaitForEditor(editor, 300., reply.result))
    {
        JsonValue list = JsonValue::MakeArray(), request = JsonValue::MakeObject();
        for (const auto& word : words) list.Push(JsonValue(word));
        request.Set("words", std::move(list));
        Instance instance;
        instance.processId = editor.processId;
        reply = Send(instance, options, std::move(request));
        // Its files are closed once it has ended. A job left running keeps it.
        if (options.wait && reply.result.exitCode != TimedOut) WaitForSingleObject(editor.process, 30000);
    }
    return Print(reply, options);
}

int Run(std::vector<std::string> words)
{
    Options options;
    for (size_t index = 0; index < words.size();)
    {
        const std::string word = words[index];
        if (word == "--") { words.erase(words.begin() + static_cast<std::ptrdiff_t>(index)); break; }
        const auto flag = [&](const char* name, bool& target, bool value)
        {
            if (word != name) return false;
            target = value;
            words.erase(words.begin() + static_cast<std::ptrdiff_t>(index));
            return true;
        };
        if (flag("--json", options.json, true) || flag("--verbose", options.verbose, true) ||
            flag("--quiet", options.quiet, true) || flag("--no-wait", options.wait, false) ||
            flag("--follow", options.follow, true) || flag("--headless", options.headless, true)) continue;
        if (word.rfind("--headless=", 0) == 0)
        {
            options.headless = true;
            options.scene = word.substr(11);
            words.erase(words.begin() + static_cast<std::ptrdiff_t>(index));
            continue;
        }
        std::string value;
        const bool timeout = word.rfind("--timeout", 0) == 0, instance = word.rfind("--instance", 0) == 0;
        if (!timeout && !instance) { ++index; continue; }
        const size_t equals = word.find('=');
        size_t count = 1;
        if (equals != std::string::npos) value = word.substr(equals + 1);
        else if (index + 1 < words.size()) { value = words[index + 1]; count = 2; }
        char* end = nullptr;
        if (instance) options.instance = value;
        else options.timeout = std::strtod(value.c_str(), &end);
        if (value.empty() || (timeout && (*end || options.timeout <= 0.)))
        {
            PrintLine(stderr, timeout ? "Error: --timeout needs a number of seconds." : "Error: --instance needs a process id or project name.");
            return UsageError;
        }
        words.erase(words.begin() + static_cast<std::ptrdiff_t>(index), words.begin() + static_cast<std::ptrdiff_t>(index + count));
    }

    RegisterLocalCommands();
    // `engine --headless help` asks a run of its own for the full list.
    if (words.empty() || (!options.headless &&
        (words.front() == "--help" || words.front() == "-h" || words.front() == "help")))
        return Help(options, words.empty() ? words : std::vector<std::string>(words.begin() + 1, words.end()));
    const auto& registry = CommandRegistry::Get();
    const auto invocation = registry.Parse(words);
    if (invocation.command)
    {
        CliContext context;
        context.options = options;
        const CommandOutcome outcome = registry.Run(invocation, context, CurrentDirectory());
        Reply reply;
        reply.result = outcome.result ? *outcome.result : CommandResult::Failure("The command returned no result.");
        return Print(reply, options);
    }
    if (options.headless) return RunHeadless(options, words);
    if (invocation.help && words.size() == 1) return Help(options, words);

    std::string error;
    const auto instance = Choose(options, error);
    if (!instance)
    {
        Reply reply;
        reply.result = CommandResult::Failure(error, NoEditor);
        return Print(reply, options);
    }
    if (options.follow && words.front() == "log") return Follow(*instance, options, words);
    JsonValue list = JsonValue::MakeArray(), request = JsonValue::MakeObject();
    for (const auto& word : words) list.Push(JsonValue(word));
    request.Set("words", std::move(list));
    // "Closed" should mean closed: a build can replace Editor.exe after it.
    HANDLE process = NormalizeCommandName(words.front()) == "editor.close" || (words.size() > 1 && words[0] == "editor" && words[1] == "close")
        ? OpenProcess(SYNCHRONIZE, FALSE, instance->processId) : nullptr;
    const Reply reply = Send(*instance, options, std::move(request));
    if (process)
    {
        if (reply.result.Ok() && options.wait) WaitForSingleObject(process, 60000);
        CloseHandle(process);
    }
    return Print(reply, options);
}
}

int wmain(int count, wchar_t** values)
{
    std::vector<std::string> words;
    for (int index = 1; index < count; ++index) words.push_back(Utf8(values[index]));
    const UINT codePage = GetConsoleOutputCP();
    SetConsoleOutputCP(CP_UTF8);
    int result = Failed;
    try { result = Run(std::move(words)); }
    catch (const std::exception& error) { PrintLine(stderr, std::string("Error: ") + error.what()); }
    if (codePage) SetConsoleOutputCP(codePage);
    return result;
}
