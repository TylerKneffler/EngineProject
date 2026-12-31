#include "pch.h"
#include "Core/Platform/WinApi.h"
#include "Editor/Tools/ToolProcess.h"

#include <algorithm>

namespace Engine::Editor
{
namespace fs = std::filesystem;

bool RunToolProcess(const std::wstring& commandLine, const fs::path& directory, const std::atomic<bool>& cancelled,
    const std::function<void(const std::string&)>& onLine, int& exitCode, std::string& error)
{
    struct Handles
    {
        HANDLE pipe = nullptr, process = nullptr, job = nullptr;
        // Closing the job ends what still runs in it.
        ~Handles() { for (HANDLE handle : { job, process, pipe }) if (handle) CloseHandle(handle); }
    } handles;
    SECURITY_ATTRIBUTES inherit{ sizeof(inherit), nullptr, TRUE };
    HANDLE write = nullptr;
    if (!CreatePipe(&handles.pipe, &write, &inherit, 0)) { error = "Could not create the output pipe."; return false; }
    SetHandleInformation(handles.pipe, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = startup.hStdError = write;
    PROCESS_INFORMATION process{};
    std::wstring line = commandLine;
    const bool started = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW | CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS, nullptr, directory.wstring().c_str(),
        &startup, &process) != FALSE;
    CloseHandle(write);
    if (!started) { error = "Could not start " + fs::path(commandLine).u8string() + "."; return false; }
    handles.process = process.hProcess;
    handles.job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    const bool contained = handles.job && SetInformationJobObject(handles.job, JobObjectExtendedLimitInformation,
        &limits, sizeof(limits)) && AssignProcessToJobObject(handles.job, handles.process);
    if (contained) ResumeThread(process.hThread);
    else TerminateProcess(handles.process, 1);
    CloseHandle(process.hThread);
    if (!contained) { error = "Could not contain the started program."; return false; }

    std::string text;
    const auto flush = [&] { if (!text.empty()) onLine(text); text.clear(); };
    while (true)
    {
        // Asked before reading, so what it printed last is not missed.
        const bool ended = WaitForSingleObject(handles.process, 50) != WAIT_TIMEOUT;
        DWORD available = 0;
        while (PeekNamedPipe(handles.pipe, nullptr, 0, nullptr, &available, nullptr) && available)
        {
            char buffer[4096];
            DWORD read = 0;
            if (!ReadFile(handles.pipe, buffer, std::min<DWORD>(available, sizeof(buffer)), &read, nullptr) || !read) break;
            for (DWORD index = 0; index < read; ++index)
                if (buffer[index] == '\n') flush();
                else if (buffer[index] != '\r') text += buffer[index];
        }
        if (ended) break;
        if (cancelled) { TerminateJobObject(handles.job, 1); error = "Cancelled."; return false; }
    }
    flush();
    DWORD code = 1;
    GetExitCodeProcess(handles.process, &code);
    exitCode = static_cast<int>(code);
    return true;
}

std::wstring QuoteToolArgument(const std::wstring& value)
{
    if (!value.empty() && value.find_first_of(L" \t\"") == std::wstring::npos) return value;
    std::wstring result = L"\"";
    size_t backslashes = 0;
    for (const wchar_t character : value)
    {
        if (character == L'\\') { ++backslashes; continue; }
        result.append(character == L'"' ? backslashes * 2 + 1 : backslashes, L'\\');
        backslashes = 0;
        result += character;
    }
    return result.append(backslashes * 2, L'\\') + L"\"";
}

std::vector<fs::path> FilesWrittenSince(const fs::path& root, fs::file_time_type since)
{
    std::vector<fs::path> files;
    std::error_code error;
    since -= std::chrono::seconds(2);
    for (fs::recursive_directory_iterator entry(root, fs::directory_options::skip_permission_denied, error), end;
        !error && entry != end; entry.increment(error))
    {
        std::error_code ignored;
        if (entry->is_regular_file(ignored) && entry->last_write_time(ignored) >= since && !ignored) files.push_back(entry->path());
    }
    return files;
}
}
