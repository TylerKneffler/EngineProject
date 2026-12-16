#include "pch.h"
#include "Editor/Commands/EditorCommandHost.h"

#include "Core/Renderers/IEditorRenderer.h"
#include "Core/Window.h"
#include "Editor/Commands/EditorCommandContext.h"
#include "Editor/Commands/EditorCommandScene.h"
#include "Editor/Core/Importers/ImportExtensions.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/Core/View/Views/GameView.h"
#include "Editor/Core/View/Views/PreferencesView.h"
#include "Editor/State/EditorState.h"

#include <algorithm>
#include <cmath>

namespace Engine::Editor
{
using namespace Engine::Commands;

namespace
{
constexpr size_t MaximumHistory = 200;
// A long scene load blocks the main thread; an open dialog blocks it until
// somebody closes it.
constexpr auto BusyNotice = std::chrono::seconds(2);
constexpr auto DialogLimit = std::chrono::seconds(5);
constexpr auto StartLimit = std::chrono::seconds(120);

std::string Quoted(const std::string& word)
{
    if (!word.empty() && word.find_first_of(" \t\"") == std::string::npos) return word;
    std::string result = "\"";
    for (const char character : word) result += character == '"' ? std::string("\\\"") : std::string(1, character);
    return result + "\"";
}

std::string DescribeRequest(const JsonValue& message)
{
    std::string line;
    const JsonValue& words = message["words"];
    for (size_t index = 0; index < words.ArraySize(); ++index)
        if (words.ArrayAt(index).IsString())
            line += (line.empty() ? "" : " ") + Quoted(words.ArrayAt(index).AsString());
    if (!words.IsArray() && message["command"].IsString())
        line = message["command"].AsString() + " " + Engine::Serialization::JsonWriteCompact(message["arguments"]);
    return line;
}

JsonValue ResultMessage(const CommandResult& result)
{
    JsonValue message = JsonValue::MakeObject();
    message.Set("type", JsonValue("result"));
    message.Set("exitCode", JsonValue(result.exitCode));
    message.Set("text", JsonValue(result.text));
    message.Set("error", JsonValue(result.error));
    message.Set("data", result.data);
    return message;
}

JsonValue StatusMessage(const std::string& text)
{
    JsonValue message = JsonValue::MakeObject();
    message.Set("type", JsonValue("status"));
    message.Set("message", JsonValue(text));
    return message;
}

int EnvironmentAccess()     // -1: not set
{
    char value[8]{};
    const DWORD length = GetEnvironmentVariableA("ENGINE_EDITOR_COMMANDS", value, sizeof(value));
    return length == 0 || length >= sizeof(value) ? -1 : value[0] != '0';
}

bool& RegistrationStarted()
{
    static bool started = false;
    return started;
}

void RegisterEngineCommands()
{
    if (std::exchange(RegistrationStarted(), true)) return;
    RegisterInfoCommands();
    RegisterSceneCommands();
    RegisterPlayCommands();
    RegisterBuildCommands();
    RegisterSettingsCommands();
    RegisterObjectCommands();
    RegisterComponentCommands();
    RegisterPrefabCommands();
    RegisterAssetCommands();
    RegisterMaterialCommands();
    RegisterViewCommands();
    RegisterCaptureCommands();
    RegisterPreviewCommands();
    RegisterHistoryCommands();
}
}

void RegisterEditorCommand(Command command, EditorCommandHandler handler)
{
    // The engine's first, so a project's command of the same name replaces it.
    RegisterEngineCommands();
    if (handler)
        command.run = [handler = std::move(handler)](CommandContext& context, const CommandArguments& arguments)
        {
            auto* editor = dynamic_cast<EditorCommandContext*>(&context);
            return editor ? handler(*editor, arguments)
                : CommandOutcome(CommandResult::Failure("This command needs a running editor."));
        };
    CommandRegistry::Get().Register(std::move(command));
}

void EnsureEditorCommandsRegistered()
{
    RegisterEngineCommands();
    ImportExtensions::EnsureRegistered();   // runs RegisterProjectEditorExtensions
}

std::string EditorCommandContext::ResolvePath(const std::string& path, const std::string& callerDirectory) const
{
    namespace fs = std::filesystem;
    std::error_code error;
    const fs::path typed = fs::u8path(path);
    if (path.empty() || typed.is_absolute() || fs::exists(typed, error)) return typed.string();
    if (!callerDirectory.empty())
    {
        const fs::path local = (fs::u8path(callerDirectory) / typed).lexically_normal();
        if (fs::exists(local, error))
        {
            // Scenes and assets are stored relative to the project folder.
            const fs::path relative = fs::relative(local, fs::current_path(error), error);
            return error || relative.empty() || *relative.begin() == ".." ? local.string() : relative.generic_string();
        }
    }
    return typed.string();
}

EditorCommandHost::EditorCommandHost(EditorCommandContext& context)
    : m_context(context)
    , m_window(context.window.GetHWND())
{
    EnsureEditorCommandsRegistered();

    // The Terminal panel's shell finds `engine`, and `engine` finds this editor.
    const std::string processId = std::to_string(GetCurrentProcessId());
    SetEnvironmentVariableA(EditorProcessVariable, processId.c_str());
    wchar_t executable[MAX_PATH]{};
    GetModuleFileNameW(nullptr, executable, MAX_PATH);
    const std::filesystem::path executablePath(executable);
    std::wstring search(GetEnvironmentVariableW(L"PATH", nullptr, 0), L'\0');
    search.resize(search.empty() ? 0 : GetEnvironmentVariableW(L"PATH", search.data(), static_cast<DWORD>(search.size())));
    SetEnvironmentVariableW(L"PATH", (search + L";" + executablePath.parent_path().wstring()).c_str());

    m_identity = JsonValue::MakeObject();
    m_identity.Set("type", JsonValue("editor"));
    m_identity.Set("protocol", JsonValue(CommandProtocolVersion));
    m_identity.Set("processId", JsonValue(static_cast<double>(GetCurrentProcessId())));
    m_identity.Set("project", JsonValue(context.projectName));
    m_identity.Set("projectFile", JsonValue(context.projectFile));
    m_identity.Set("directory", JsonValue(std::filesystem::current_path().u8string()));
    m_identity.Set("executable", JsonValue(executablePath.u8string()));
    UpdateAccess();
}

EditorCommandHost::~EditorCommandHost()
{
    m_stopping = true;
    for (const auto& request : m_running)
        Finish(*request, CommandResult::Failure("The editor closed before the command finished.", NoEditor));
    m_running.clear();
    m_changed.notify_all();
    // Let the connections pass on their answers.
    for (int attempt = 0; attempt < 100 && m_connections > 0; ++attempt) Sleep(10);
    m_server.Stop();
}

void EditorCommandHost::UpdateAccess()
{
    const int forced = EnvironmentAccess();
    const bool allowed = forced >= 0 ? forced != 0
        : !m_context.state.GetPreferences() || m_context.state.GetPreferences()->GetSettings().commandAccess;
    if (!allowed) m_accessFailed = false;
    if (allowed == m_server.IsRunning() || (allowed && m_accessFailed)) return;
    auto* console = m_context.state.GetConsole();
    if (!allowed)
    {
        // The command that turned it off still gets its answer.
        if (!m_running.empty() || m_connections > 0) return;
        m_server.Stop();
        if (console) console->AddLog("[Command] The editor no longer accepts commands.");
        return;
    }
    std::string error;
    m_accessFailed = !m_server.Start([this](CommandConnection& connection)
    {
        ++m_connections;
        try { Serve(connection); } catch (...) {}
        --m_connections;
    }, error);
    if (m_accessFailed && console)
        console->AddLog(ConsoleView::Level::Warning, "[Command] Commands are not available: " + error);
}

// ---- Connection threads ----------------------------------------------------
void EditorCommandHost::Serve(CommandConnection& connection)
{
    JsonValue received;
    if (connection.Read(received, 10000) != CommandConnection::ReadResult::Message) return;
    const JsonValue& message = received;
    if (message["protocol"].AsInt() != CommandProtocolVersion)
    {
        connection.Write(ResultMessage(CommandResult::Failure("This editor uses command protocol " +
            std::to_string(CommandProtocolVersion) + "; build 'engine' and the editor from the same source.")));
        return;
    }
    if (message["ping"].IsBool())
    {
        connection.Write(m_identity);
        return;
    }

    const bool wait = !message["wait"].IsBool() || message["wait"].AsBool();
    const double timeoutSeconds = message["timeoutSeconds"].IsNumber() ? message["timeoutSeconds"].AsDouble() : 0.;
    auto request = std::make_shared<Request>();
    request->line = DescribeRequest(message);
    request->message = message;
    {
        std::lock_guard lock(m_mutex);
        m_queue.push_back(request);
    }
    // Ends the idle wait of the main loop.
    PostMessageW(static_cast<HWND>(m_window), WM_NULL, 0, 0);

    const auto begin = Clock::now();
    bool noticed = false;
    while (true)
    {
        std::vector<JsonValue> outgoing;
        std::optional<JsonValue> answer;
        bool started = false;
        {
            std::unique_lock lock(m_mutex);
            m_changed.wait_for(lock, std::chrono::milliseconds(100), [&]
            { return request->answer || !request->outgoing.empty() || m_stopping; });
            outgoing.swap(request->outgoing);
            answer = request->answer;
            started = request->started;
            const auto elapsed = Clock::now() - begin;
            if (!answer)
            {
                // A dialog (file picker, message box) disables the main window.
                const bool dialog = !IsWindowEnabled(static_cast<HWND>(m_window));
                if (m_stopping)
                    answer = ResultMessage(CommandResult::Failure("The editor is closing.", NoEditor));
                else if (!started && elapsed > (dialog ? DialogLimit : StartLimit))
                    answer = ResultMessage(CommandResult::Failure(dialog
                        ? "The editor is waiting on an open dialog. Close it and try again; the command did not run."
                        : "The editor did not respond. The command did not run.", TimedOut));
                else if (timeoutSeconds > 0. && elapsed > std::chrono::duration<double>(timeoutSeconds))
                    answer = ResultMessage(CommandResult::Failure(started
                        ? request->changesData ? "Timed out; the command is still running in the editor." : "Timed out."
                        : "Timed out; the command did not run.", TimedOut));
                else if (!wait && started)
                    answer = ResultMessage(CommandResult::Success("Started."));
                else if (!started && !noticed && elapsed > BusyNotice)
                {
                    noticed = true;
                    outgoing.push_back(StatusMessage(dialog ? "The editor has a dialog open..." : "The editor is busy..."));
                }
                if (answer) request->abandoned = true;
            }
        }
        for (const auto& entry : outgoing)
            if (!connection.Write(entry)) { answer.reset(); break; }
        if (answer) { connection.Write(*answer); return; }
        if (!connection.IsOpen())
        {
            std::lock_guard lock(m_mutex);
            request->abandoned = true;
            return;
        }
    }
}

// ---- Main thread -----------------------------------------------------------
void EditorCommandHost::Update()
{
    ++m_context.frame;
    if (auto* scene = m_context.state.GetScene()) m_context.input.Settle(*scene);

    std::vector<std::shared_ptr<Request>> queue;
    {
        std::lock_guard lock(m_mutex);
        for (auto& request : m_queue)
            if (!request->abandoned) { request->started = true; queue.push_back(std::move(request)); }
        m_queue.clear();
    }
    for (const auto& request : queue) Begin(request);

    // By index: a command can start only from the pipe, but may end any other.
    for (size_t index = 0; index < m_running.size();)
    {
        Request& request = *m_running[index];
        if (!request.changesData)
        {
            // Nobody waits for the answer, and there is nothing else to it.
            bool abandoned = false;
            {
                std::lock_guard lock(m_mutex);
                abandoned = request.abandoned;
            }
            if (abandoned)
            {
                request.poll = nullptr;
                m_running.erase(m_running.begin() + static_cast<std::ptrdiff_t>(index));
                continue;
            }
        }
        std::optional<CommandResult> result = request.poll();
        ForwardLog(request);
        if (!result) { ++index; continue; }
        Finish(request, std::move(*result));
        m_running.erase(m_running.begin() + static_cast<std::ptrdiff_t>(index));
    }
    if (const auto mouse = m_context.input.TakeMouse())
        for (const auto& panel : m_context.state.GetPanels())
            if (const auto* view = dynamic_cast<const GameView*>(panel.get()))
            { ShowPointer(m_context, *view, mouse->x, mouse->y, mouse->down, mouse->pressed); break; }
    if (!queue.empty() || !m_running.empty() || m_context.state.GetCommandPointer().IsVisible())
        if (auto* renderer = m_context.state.GetRenderer()) renderer->MarkDirty();
    UpdateAccess();
}

void EditorCommandHost::Begin(const std::shared_ptr<Request>& request)
{
    request->begin = Clock::now();
    CommandRegistry& registry = CommandRegistry::Get();
    const JsonValue& message = request->message;
    std::vector<std::string> words;
    for (size_t index = 0; index < message["words"].ArraySize(); ++index)
        words.push_back(message["words"].ArrayAt(index).AsString());
    const auto invocation = message["command"].IsString()
        ? registry.Bind(message["command"].AsString(), message["arguments"])
        : registry.Parse(words);

    auto* console = m_context.state.GetConsole();
    request->changesData = invocation.command && invocation.command->changesData &&
        !invocation.help && invocation.error.empty();
    if (request->changesData && console) console->AddLog("[Command] " + request->line);
    request->logSequence = console ? console->GetLastSequence() : 0;

    CommandOutcome outcome = registry.Run(invocation, m_context,
        message["directory"].IsString() ? message["directory"].AsString() : std::string());
    if (outcome.poll)
    {
        request->poll = std::move(outcome.poll);
        m_running.push_back(request);
        return;
    }
    ForwardLog(*request);
    Finish(*request, outcome.result ? std::move(*outcome.result)
        : CommandResult::Failure("The command returned no result."));
}

void EditorCommandHost::ForwardLog(Request& request)
{
    const auto* console = m_context.state.GetConsole();
    if (!console || console->GetLastSequence() == request.logSequence) return;
    const auto& entries = console->GetEntries();
    const auto first = std::upper_bound(entries.begin(), entries.end(), request.logSequence,
        [](uint64_t sequence, const ConsoleView::Entry& entry) { return sequence < entry.sequence; });
    std::vector<JsonValue> messages;
    for (auto entry = first; entry != entries.end(); ++entry)
    {
        JsonValue message = JsonValue::MakeObject();
        message.Set("type", JsonValue("log"));
        message.Set("level", JsonValue(ConsoleView::LevelName(entry->level)));
        message.Set("message", JsonValue(entry->message));
        message.Set("sequence", JsonValue(static_cast<double>(entry->sequence)));
        messages.push_back(std::move(message));
    }
    request.logSequence = console->GetLastSequence();
    {
        std::lock_guard lock(m_mutex);
        if (request.abandoned) return;
        std::move(messages.begin(), messages.end(), std::back_inserter(request.outgoing));
    }
    m_changed.notify_all();
}

void EditorCommandHost::Finish(Request& request, CommandResult result)
{
    // What the command holds cleans up here: the connection thread may be the
    // last to release the request, and views and scenes are main thread only.
    request.poll = nullptr;
    const double milliseconds = std::chrono::duration<double, std::milli>(Clock::now() - request.begin).count();
    m_context.history.push_back({ std::chrono::system_clock::now(), request.line, result.error,
        result.exitCode, milliseconds });
    if (m_context.history.size() > MaximumHistory) m_context.history.pop_front();

    auto* console = m_context.state.GetConsole();
    bool abandoned = false;
    JsonValue answer = ResultMessage(result);
    answer.Set("milliseconds", JsonValue(std::round(milliseconds)));
    answer.Set("logCursor", JsonValue(static_cast<double>(console ? console->GetLastSequence() : 0)));
    {
        std::lock_guard lock(m_mutex);
        abandoned = request.abandoned;
        request.answer = std::move(answer);
    }
    m_changed.notify_all();
    // Nobody is waiting for it: the Console has the outcome instead.
    if (console && (abandoned || request.changesData) && !result.Ok())
        console->AddLog("[Command] Failed: " + request.line + ": " + result.error);
    else if (console && abandoned)
        console->AddLog("[Command] Finished: " + request.line);
}
}
