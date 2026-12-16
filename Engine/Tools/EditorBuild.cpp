#include "Tools/EditorBuild.h"
#include "Editor/BuildTreeLock.h"

#include <TlHelp32.h>
#include <algorithm>
#include <cctype>

namespace Engine::Tools
{
namespace fs = std::filesystem;

namespace
{
// The tools write UTF-8 or the console's code page.
std::string ToUtf8(const std::string& text)
{
    if (text.empty() || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0))
        return text;
    std::wstring wide(static_cast<size_t>(MultiByteToWideChar(CP_OEMCP, 0, text.data(), static_cast<int>(text.size()), nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_OEMCP, 0, text.data(), static_cast<int>(text.size()), wide.data(), static_cast<int>(wide.size()));
    return fs::path(wide).u8string();
}

// The build links this program too (engine.exe belongs to the Editor target).
// Windows lets a running program be renamed, not replaced: it goes on under
// another name, with a copy in its place that the linker can write.
void MakeOwnProgramReplaceable(const fs::path& tree)
{
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    const fs::path own = path;
    std::error_code error;
    if (!fs::equivalent(FindBuildTree(own), tree, error)) return;
    const std::wstring stem = (own.parent_path() / own.stem()).wstring();
    std::wstring previous = stem + L".previous.exe";
    if (!DeleteFileW(previous.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND)
        previous = stem + L".previous-" + std::to_wstring(GetCurrentProcessId()) + L".exe";
    if (MoveFileW(own.c_str(), previous.c_str()) && !CopyFileW(previous.c_str(), own.c_str(), TRUE))
        MoveFileW(previous.c_str(), own.c_str());
}

// Reads what a log has gained and hands on its whole lines.
class LogReader
{
public:
    LogReader(HANDLE file, const std::function<void(const std::string&)>& onLine) : m_file(file), m_onLine(onLine) {}
    void Read(bool ended)
    {
        char buffer[8192];
        DWORD count = 0;
        OVERLAPPED at{};
        while (at.Offset = static_cast<DWORD>(output.size()), ReadFile(m_file, buffer, sizeof(buffer), &count, &at) && count)
            output.append(buffer, count);
        for (size_t end; (end = output.find('\n', m_line)) != std::string::npos; m_line = end + 1)
            Line(output.substr(m_line, end - m_line));
        if (ended && m_line < output.size()) { Line(output.substr(m_line)); m_line = output.size(); }
    }
    std::string output;

private:
    void Line(std::string line)
    {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (m_onLine && !line.empty()) m_onLine(ToUtf8(line));
    }
    HANDLE m_file;
    const std::function<void(const std::string&)>& m_onLine;
    size_t m_line = 0;
};

struct Handle
{
    HANDLE value = nullptr;
    ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};
}

fs::path FindBuildTree(const fs::path& executable)
{
    std::error_code error;
    for (fs::path folder = executable.parent_path(); !folder.empty() && folder != folder.root_path(); folder = folder.parent_path())
        if (fs::exists(folder / "CMakeCache.txt", error)) return folder;
    return {};
}

fs::path ProcessExecutable(unsigned long processId)
{
    Handle process{ OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId) };
    wchar_t path[MAX_PATH]{};
    DWORD length = MAX_PATH;
    return process.value && QueryFullProcessImageNameW(process.value, 0, path, &length) ? fs::path(path) : fs::path();
}

std::vector<unsigned long> ProcessesOf(const fs::path& executable)
{
    std::vector<unsigned long> found;
    Handle snapshot{ CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0) };
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    const std::wstring name = executable.filename().wstring();
    for (BOOL more = Process32FirstW(snapshot.value, &entry); more; more = Process32NextW(snapshot.value, &entry))
    {
        std::error_code error;
        if (_wcsicmp(entry.szExeFile, name.c_str()) == 0 && fs::equivalent(ProcessExecutable(entry.th32ProcessID), executable, error))
            found.push_back(entry.th32ProcessID);
    }
    return found;
}

std::vector<std::string> BuildErrors(const std::string& output)
{
    std::vector<std::string> errors;
    for (size_t begin = 0; begin < output.size();)
    {
        const size_t end = std::min(output.find('\n', begin), output.size());
        std::string line = output.substr(begin, end - begin);
        begin = end + 1;
        // "file(1,2): error C2065: ...", "LINK : fatal error LNK1104: ...", "CMake Error at ..."
        if (line.find(" error ") == std::string::npos && line.rfind("CMake Error", 0) != 0) continue;
        if (line.find(": error ") == std::string::npos && line.find(": fatal error ") == std::string::npos &&
            line.rfind("CMake Error", 0) != 0) continue;
        if (const size_t project = line.rfind(" ["); project != std::string::npos && line.find("proj]", project) != std::string::npos)
            line.resize(project);
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.pop_back();
        line.erase(0, std::min(line.find_first_not_of(" \t"), line.size()));
        line = ToUtf8(line);
        if (!line.empty() && std::find(errors.begin(), errors.end(), line) == errors.end()) errors.push_back(line);
    }
    return errors;
}

EditorBuildResult BuildEditor(const fs::path& tree, const fs::path& executable, double timeoutSeconds,
    const std::function<void(const std::string&)>& onLine)
{
    EditorBuildResult result;
    result.log = tree / "engine-restart-build.log";
    const ULONGLONG begin = GetTickCount64();
    const auto expired = [&](double seconds) { return static_cast<double>(GetTickCount64() - begin) > seconds * 1000.; };

    // An editor of a project or a script compile may still use the tree.
    Engine::Editor::BuildTreeLock lock;
    while (!lock.TryAcquire(tree))
    {
        if (expired(timeoutSeconds > 0. ? timeoutSeconds : 300.))
        {
            result.timedOut = true;
            result.message = "Another build uses " + tree.u8string() + ".";
            return result;
        }
        Sleep(200);
    }
    MakeOwnProgramReplaceable(tree);

    // A file, not a pipe: the compiler's helper processes outlive the build and
    // would keep a pipe open.
    SECURITY_ATTRIBUTES inherit{ sizeof(inherit), nullptr, TRUE };
    Handle log{ CreateFileW(result.log.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        &inherit, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr) };
    Handle reading{ CreateFileW(result.log.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr) };
    Handle input{ CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr) };
    if (log.value == INVALID_HANDLE_VALUE || reading.value == INVALID_HANDLE_VALUE)
    { result.message = "Could not write " + result.log.u8string() + "."; return result; }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = input.value;
    startup.hStdOutput = startup.hStdError = log.value;
    PROCESS_INFORMATION started{};
    std::wstring line = L"cmake --build \"" + tree.wstring() + L"\" --config " +
        executable.parent_path().filename().wstring() + L" --target Editor --parallel";
    if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &startup, &started))
    { result.message = "Could not start cmake. Is it on the PATH?"; return result; }
    Handle process{ started.hProcess }, thread{ started.hThread };
    // Ctrl+C or a timeout ends the compilers as well.
    Handle job{ CreateJobObjectW(nullptr, nullptr) };
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    AssignProcessToJobObject(job.value, process.value);
    ResumeThread(thread.value);

    LogReader reader(reading.value, onLine);
    while (WaitForSingleObject(process.value, 200) == WAIT_TIMEOUT)
    {
        reader.Read(false);
        if (timeoutSeconds <= 0. || !expired(timeoutSeconds)) continue;
        result.timedOut = true;
        TerminateJobObject(job.value, 1);
        WaitForSingleObject(process.value, 10000);
        break;
    }
    reader.Read(true);
    // The compiler's helpers may stay for the next build.
    limits.BasicLimitInformation.LimitFlags = 0;
    SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    DWORD code = 1;
    GetExitCodeProcess(process.value, &code);
    result.succeeded = !result.timedOut && code == 0;
    result.errors = BuildErrors(reader.output);
    if (!result.succeeded)
        result.message = (result.timedOut ? "The build was stopped: --timeout passed." : "The build failed.") +
            std::string(" Output: ") + result.log.u8string();
    return result;
}
}
