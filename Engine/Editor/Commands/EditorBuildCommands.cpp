#include "pch.h"
#include "Editor/Commands/EditorCommandContext.h"

#include "Core/Rendering/ShaderSourceCache.h"
#include "Editor/BuildTreeLock.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/GameBuildManager.h"
#include "Editor/HotReload/EditorHotReload.h"
#include "Editor/State/EditorState.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <set>

#ifndef ENGINE_BUILD_DIR
#define ENGINE_BUILD_DIR "build/Debug"
#endif
#ifndef ENGINE_EDITOR_BUILD_CONFIG
#define ENGINE_EDITOR_BUILD_CONFIG "Debug"
#endif

namespace Engine::Editor
{
using namespace Engine::Commands;

namespace
{
// A console program whose output goes to the Console line by line. It and
// everything it started end with this object.
class ConsoleProcess
{
public:
    ~ConsoleProcess() { Close(); }

    bool Start(const std::string& commandLine)
    {
        Close();
        SECURITY_ATTRIBUTES inherit{ sizeof(inherit), nullptr, TRUE };
        HANDLE write = nullptr;
        if (!CreatePipe(&m_pipe, &write, &inherit, 0)) return false;
        SetHandleInformation(m_pipe, HANDLE_FLAG_INHERIT, 0);
        STARTUPINFOA startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdOutput = startup.hStdError = write;
        PROCESS_INFORMATION process{};
        std::string mutableLine = commandLine;
        const bool started = CreateProcessA(nullptr, mutableLine.data(), nullptr, nullptr, TRUE,
            CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &startup, &process) != FALSE;
        CloseHandle(write);
        if (!started) { Close(); return false; }
        m_process = process.hProcess;
        m_job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        const bool isolated = m_job && SetInformationJobObject(m_job, JobObjectExtendedLimitInformation,
            &limits, sizeof(limits)) && AssignProcessToJobObject(m_job, m_process);
        if (isolated) ResumeThread(process.hThread);
        else TerminateProcess(m_process, 1);
        CloseHandle(process.hThread);
        if (!isolated) Close();
        return isolated;
    }

    // Passes on what it printed; its exit code once it has ended.
    std::optional<int> Poll(ConsoleView* console)
    {
        const bool ended = WaitForSingleObject(m_process, 0) != WAIT_TIMEOUT;
        DWORD available = 0;
        while (PeekNamedPipe(m_pipe, nullptr, 0, nullptr, &available, nullptr) && available)
        {
            char buffer[4096];
            DWORD read = 0;
            if (!ReadFile(m_pipe, buffer, std::min<DWORD>(available, sizeof(buffer)), &read, nullptr) || !read) break;
            for (DWORD index = 0; index < read; ++index)
                if (buffer[index] == '\n') Flush(console);
                else if (buffer[index] != '\r') m_line += buffer[index];
        }
        if (!ended) return std::nullopt;
        Flush(console);
        DWORD code = 1;
        GetExitCodeProcess(m_process, &code);
        Close();
        return static_cast<int>(code);
    }

private:
    void Flush(ConsoleView* console)
    {
        if (console && !m_line.empty()) console->AddLog(ConsoleView::Level::Build, m_line);
        m_line.clear();
    }
    void Close()
    {
        for (HANDLE* handle : { &m_job, &m_process, &m_pipe })
            if (*handle) { CloseHandle(*handle); *handle = nullptr; }
    }

    HANDLE m_process = nullptr, m_pipe = nullptr, m_job = nullptr;
    std::string m_line;
};

// The test run in progress, so build.cancel can end it.
struct TestRun
{
    ConsoleProcess process;
    BuildTreeLock lock;
    std::string buildLine, testLine;
    bool building = false, testing = false, cancelled = false;
};
std::weak_ptr<TestRun> currentTestRun;

// Adds the errors that appeared since `since` to a result.
CommandResult BuildResult(EditorCommandContext& context, bool succeeded, const std::string& text, uint64_t since)
{
    JsonValue errors = JsonValue::MakeArray();
    const auto* console = context.state.GetConsole();
    if (const auto* store = console ? console->GetProblemStore().get() : nullptr)
        for (const auto& problem : store->GetProblems())
            if (problem.sequence > since && problem.severity == EditorProblemSeverity::Error && errors.ArraySize() < 100)
                errors.Push(JsonValue(problem.message));
    const size_t count = errors.ArraySize();
    JsonValue data = JsonValue::MakeObject();
    data.Set("succeeded", JsonValue(succeeded));
    data.Set("errors", std::move(errors));
    CommandResult result = CommandResult::Success(text, std::move(data));
    if (!succeeded)
    {
        result.exitCode = Failed;
        result.error = text + (count ? " " + std::to_string(count) + " error lines; 'engine problems --errors' lists them." : "");
        result.text.clear();
    }
    return result;
}

uint64_t ProblemCursor(const EditorCommandContext& context)
{
    const auto* console = context.state.GetConsole();
    return console && console->GetProblemStore() ? console->GetProblemStore()->Revision() : 0;
}

CommandOutcome Build(EditorCommandContext& context, PostBuildAction action)
{
    const PlayState play = context.build.GetPlayState();
    if (play == PlayState::Playing || play == PlayState::Paused)
        return CommandResult::Failure("Stop Play mode first: 'engine play stop'.");
    if (context.build.IsBuilding())
        return CommandResult::Failure("A build is already running. 'engine wait' waits for it, 'engine build cancel' stops it.");
    const uint64_t since = ProblemCursor(context), before = context.finishedBuilds;
    context.build.StartBuild(action);
    return CommandOutcome::Poll([&context, since, before, action]() -> std::optional<CommandResult>
    {
        if (context.finishedBuilds == before)
        {
            if (context.build.IsBuilding()) return std::nullopt;
            return CommandResult::Failure("The build was cancelled.");
        }
        return BuildResult(context, context.lastBuildSucceeded, !context.lastBuildSucceeded ? "The build failed."
            : action == PostBuildAction::PlayInEditor ? "Built; playing in the editor."
            : action == PostBuildAction::LaunchStandalone ? "Built; started the game."
            : "Built.", since);
    });
}

CommandOutcome CompileScripts(EditorCommandContext& context, const CommandArguments&)
{
    if (context.hotReload.IsBusy()) return CommandResult::Failure("Scripts are already compiling. 'engine wait' waits for them.");
    const uint64_t since = ProblemCursor(context), before = context.hotReload.GetFinishedReloads();
    context.hotReload.RequestCompile();
    return CommandOutcome::Poll([&context, since, before]() -> std::optional<CommandResult>
    {
        if (context.hotReload.GetFinishedReloads() == before) return std::nullopt;
        const bool succeeded = context.hotReload.LastReloadSucceeded();
        return BuildResult(context, succeeded, succeeded ? "Scripts compiled and loaded."
            : "The scripts did not compile; the last working ones stay active.", since);
    });
}

// ctest name -> CMake target (the test program's name), from the build tree.
std::map<std::string, std::string> FindTests()
{
    std::map<std::string, std::string> tests;
    std::ifstream file(std::filesystem::path(ENGINE_BUILD_DIR) / "CTestTestfile.cmake");
    const std::string configuration = "/" ENGINE_EDITOR_BUILD_CONFIG "/", nameEnd = "]=] \"";
    for (std::string line; std::getline(file, line);)
    {
        const size_t nameBegin = line.find("add_test([=[");
        if (nameBegin == std::string::npos) continue;
        const size_t begin = nameBegin + 12, end = line.find(nameEnd, begin);
        if (end == std::string::npos) continue;
        const size_t programBegin = end + nameEnd.size(), programEnd = line.find('"', programBegin);
        const std::string program = line.substr(programBegin, programEnd - programBegin);
        if (program.find(configuration) != std::string::npos)
            tests[line.substr(begin, end - begin)] = std::filesystem::path(program).stem().string();
    }
    return tests;
}

bool MatchesName(const std::string& text, const std::string& name)
{
    return text.size() == name.size() && std::equal(text.begin(), text.end(), name.begin(),
        [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
}

CommandOutcome Test(EditorCommandContext& context, const CommandArguments& arguments)
{
    const auto tests = FindTests();
    const auto names = arguments.Strings("names");
    if (tests.empty())
        return CommandResult::Failure("There are no tests in " ENGINE_BUILD_DIR " (they are in the engine's own build tree, not a project's).");
    if (names.empty() && !arguments.Flag("all"))
    {
        JsonValue list = JsonValue::MakeArray();
        std::string text;
        for (const auto& [name, target] : tests)
        {
            JsonValue item = JsonValue::MakeObject();
            item.Set("name", JsonValue(name));
            item.Set("target", JsonValue(target));
            list.Push(std::move(item));
            text += name + "  (" + target + ")\n";
        }
        JsonValue data = JsonValue::MakeObject();
        data.Set("tests", std::move(list));
        return CommandResult::Success(text + "Name the ones to run, or use --all.", std::move(data));
    }
    if (const auto running = currentTestRun.lock())
        return CommandResult::Failure("Tests are already running. 'engine build cancel' stops them.");

    std::set<std::string> targets, selected;
    for (const auto& [name, target] : tests)
        if (names.empty() || std::any_of(names.begin(), names.end(),
            [&](const std::string& wanted) { return MatchesName(name, wanted) || MatchesName(target, wanted); }))
        { selected.insert(name); targets.insert(target); }
    for (const auto& wanted : names)
        if (std::none_of(tests.begin(), tests.end(), [&](const auto& test)
            { return MatchesName(test.first, wanted) || MatchesName(test.second, wanted); }))
            return CommandResult::Failure("No test '" + wanted + "'. 'engine build test' lists them.", UsageError);

    auto run = std::make_shared<TestRun>();
    run->buildLine = "cmake --build \"" ENGINE_BUILD_DIR "\" --config " ENGINE_EDITOR_BUILD_CONFIG " --target";
    for (const auto& target : targets) run->buildLine += " " + target;
    run->testLine = "ctest --test-dir \"" ENGINE_BUILD_DIR "\" -C " ENGINE_EDITOR_BUILD_CONFIG " --output-on-failure";
    if (!names.empty())
    {
        std::string pattern;
        for (const auto& name : selected) pattern += (pattern.empty() ? "" : "|") + name;
        run->testLine += " -R \"^(" + pattern + ")$\"";
    }
    currentTestRun = run;
    const uint64_t since = ProblemCursor(context);
    return CommandOutcome::Poll([&context, run, since, count = selected.size()]() -> std::optional<CommandResult>
    {
        ConsoleView* console = context.state.GetConsole();
        if (run->cancelled) return CommandResult::Failure("The tests were cancelled.");
        if (!run->building && !run->testing)
        {
            // The game build and the script compiler use the same build tree.
            if (!run->lock.TryAcquire(ENGINE_BUILD_DIR)) return std::nullopt;
            if (!run->process.Start(run->buildLine)) return CommandResult::Failure("Could not start cmake.");
            run->building = true;
        }
        const auto code = run->process.Poll(console);
        if (!code) return std::nullopt;
        if (run->building)
        {
            run->building = false;
            run->lock.Release();
            if (*code) return BuildResult(context, false, "The tests did not build.", since);
            if (!run->process.Start(run->testLine)) return CommandResult::Failure("Could not start ctest.");
            run->testing = true;
            return std::nullopt;
        }
        return BuildResult(context, *code == 0, *code ? "Tests failed; the log above names them."
            : std::to_string(count) + (count == 1 ? " test passed." : " tests passed."), since);
    });
}

CommandOutcome Cancel(EditorCommandContext& context, const CommandArguments&)
{
    if (const auto run = currentTestRun.lock(); run && !run->cancelled)
    {
        run->cancelled = true;      // its command ends it, and its processes with it
        return CommandResult::Success("Cancelled the tests.");
    }
    if (!context.build.IsBuilding()) return CommandResult::Failure("Nothing is building.");
    context.build.CancelBuild();
    return CommandResult::Success("Cancelled the build.");
}
}

void RegisterBuildCommands()
{
    Command command;
    command.name = "build.build";
    command.help = "Builds the standalone game and waits for it.";
    command.aliases = { "build" };
    command.changesData = true;
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments&)
    { return Build(context, PostBuildAction::Nothing); });

    command = {};
    command.name = "build.play";
    command.help = "Builds the game, then plays the scene in the editor.";
    command.changesData = command.needsWindow = true;
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments&)
    { return Build(context, PostBuildAction::PlayInEditor); });

    command = {};
    command.name = "build.standalone";
    command.help = "Builds the game and starts it in its own window.";
    command.changesData = command.needsWindow = true;
    RegisterEditorCommand(command, [](EditorCommandContext& context, const CommandArguments&)
    { return Build(context, PostBuildAction::LaunchStandalone); });

    command = {};
    command.name = "build.cancel";
    command.help = "Stops the running build or test run.";
    command.changesData = true;
    RegisterEditorCommand(command, Cancel);

    command = {};
    command.name = "build.scripts";
    command.help = "Compiles the scene scripts and loads them into the editor. Stops Play mode.";
    command.changesData = true;
    RegisterEditorCommand(command, CompileScripts);

    command = {};
    command.name = "build.shaders";
    command.help = "Reads all material shaders again; they compile as the scene draws with them.";
    command.changesData = true;
    RegisterEditorCommand(command, [](EditorCommandContext&, const CommandArguments&) -> CommandOutcome
    {
        Engine::Rendering::ShaderSourceCache::RequestReload();
        return CommandResult::Success("Reloading. Shader errors appear in 'engine problems'.");
    });

    command = {};
    command.name = "build.test";
    command.help = "Builds and runs tests; without names, lists them.";
    command.arguments = {
        { "names", ArgumentType::String, "test or target names", false, true, true },
        { "all", ArgumentType::Boolean, "run every test" } };
    command.examples = { "build test", "build test JsonWriterTests" };
    RegisterEditorCommand(command, Test);
}
}
