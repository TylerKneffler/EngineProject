#include "Core/Commands/CommandPipe.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <sddl.h>

#include <algorithm>
#include <cstring>
#include <string_view>

#pragma comment(lib, "advapi32.lib")

namespace Engine::Commands
{
using Engine::Serialization::JsonValue;

namespace
{
constexpr wchar_t PipePrefix[] = L"EngineProject-Editor-";
constexpr DWORD MaximumMessage = 64u * 1024u * 1024u;
constexpr DWORD BufferSize = 64u * 1024u;

// Full access for the current user and nobody else (administrators included:
// they can take it anyway, and do not need it).
class CurrentUserSecurity
{
public:
    CurrentUserSecurity()
    {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return;
        DWORD size = 0;
        GetTokenInformation(token, TokenUser, nullptr, 0, &size);
        std::vector<unsigned char> user(size);
        LPWSTR sid = nullptr;
        if (size && GetTokenInformation(token, TokenUser, user.data(), size, &size) &&
            ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid, &sid))
        {
            const std::wstring descriptor = std::wstring(L"D:P(A;;GA;;;") + sid + L")";
            LocalFree(sid);
            if (ConvertStringSecurityDescriptorToSecurityDescriptorW(descriptor.c_str(),
                SDDL_REVISION_1, &m_descriptor, nullptr))
                m_attributes = { sizeof(SECURITY_ATTRIBUTES), m_descriptor, FALSE };
        }
        CloseHandle(token);
    }
    ~CurrentUserSecurity() { if (m_descriptor) LocalFree(m_descriptor); }
    // Null when the user could not be read: then there is no pipe, not an open one.
    SECURITY_ATTRIBUTES* Get() { return m_descriptor ? &m_attributes : nullptr; }

private:
    PSECURITY_DESCRIPTOR m_descriptor = nullptr;
    SECURITY_ATTRIBUTES m_attributes{};
};

HANDLE CreateInstance(const std::wstring& name, bool first, SECURITY_ATTRIBUTES* security)
{
    return CreateNamedPipeW(name.c_str(),
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0),
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        PIPE_UNLIMITED_INSTANCES, BufferSize, BufferSize, 0, security);
}

struct Overlapped
{
    OVERLAPPED value{};
    Overlapped() { value.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr); }
    ~Overlapped() { if (value.hEvent) CloseHandle(value.hEvent); }
    Overlapped(const Overlapped&) = delete;
    Overlapped& operator=(const Overlapped&) = delete;
};

enum class WaitOutcome { Done, Timeout, Failed };

// Finishes an operation that was started: never returns while the system still
// owns its buffer.
WaitOutcome Complete(HANDLE pipe, Overlapped& operation, HANDLE stop, DWORD timeoutMs, DWORD& transferred)
{
    HANDLE handles[] = { operation.value.hEvent, stop };
    const DWORD waited = WaitForMultipleObjects(stop ? 2 : 1, handles, FALSE, timeoutMs);
    if (waited != WAIT_OBJECT_0)
    {
        CancelIoEx(pipe, &operation.value);
        // It can have completed just before the cancel.
        if (GetOverlappedResult(pipe, &operation.value, &transferred, TRUE) && transferred) return WaitOutcome::Done;
        return waited == WAIT_TIMEOUT ? WaitOutcome::Timeout : WaitOutcome::Failed;
    }
    return GetOverlappedResult(pipe, &operation.value, &transferred, FALSE)
        ? WaitOutcome::Done : WaitOutcome::Failed;
}
}

std::wstring CommandPipeName(unsigned long processId)
{
    return std::wstring(L"\\\\.\\pipe\\") + PipePrefix + std::to_wstring(processId);
}

std::vector<unsigned long> FindCommandPipes()
{
    std::vector<unsigned long> result;
    WIN32_FIND_DATAW found{};
    const HANDLE search = FindFirstFileW(L"\\\\.\\pipe\\*", &found);
    if (search == INVALID_HANDLE_VALUE) return result;
    do
    {
        const std::wstring_view name(found.cFileName);
        constexpr size_t prefixLength = std::size(PipePrefix) - 1;
        if (name.size() <= prefixLength || name.substr(0, prefixLength) != PipePrefix) continue;
        result.push_back(wcstoul(found.cFileName + prefixLength, nullptr, 10));
    } while (FindNextFileW(search, &found));
    FindClose(search);
    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}

// ---- CommandConnection -----------------------------------------------------
bool CommandConnection::Connect(unsigned long processId, unsigned long timeoutMs, std::string& error)
{
    Close();
    const std::wstring name = CommandPipeName(processId);
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    while (true)
    {
        // Identification only: the other side may see who we are, not act as us.
        const HANDLE pipe = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
            OPEN_EXISTING, FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (pipe != INVALID_HANDLE_VALUE) { m_pipe = pipe; return true; }
        const DWORD code = GetLastError();
        const ULONGLONG now = GetTickCount64();
        if (code == ERROR_PIPE_BUSY && now < deadline)
        {
            WaitNamedPipeW(name.c_str(), static_cast<DWORD>(deadline - now));
            continue;
        }
        error = code == ERROR_FILE_NOT_FOUND
            ? "No editor with process id " + std::to_string(processId) + " accepts commands."
            : "Could not connect to the editor (Windows error " + std::to_string(code) + ").";
        return false;
    }
}

CommandConnection::ReadResult CommandConnection::ReadBytes(void* bytes, unsigned long count, unsigned long timeoutMs)
{
    auto* target = static_cast<unsigned char*>(bytes);
    while (count)
    {
        Overlapped operation;
        DWORD transferred = 0;
        if (!ReadFile(m_pipe, target, count, nullptr, &operation.value) && GetLastError() != ERROR_IO_PENDING)
            return ReadResult::Closed;
        const WaitOutcome outcome = Complete(m_pipe, operation, m_stop, timeoutMs, transferred);
        if (outcome == WaitOutcome::Timeout) return ReadResult::Timeout;
        if (outcome == WaitOutcome::Failed || !transferred) return ReadResult::Closed;
        target += transferred;
        count -= transferred;
    }
    return ReadResult::Message;
}

CommandConnection::ReadResult CommandConnection::Read(JsonValue& message, unsigned long timeoutMs)
{
    if (!m_pipe) return ReadResult::Closed;
    uint32_t length = 0;
    // The timeout is for a message to begin; its bytes then follow at once.
    const ReadResult header = ReadBytes(&length, sizeof(length), timeoutMs);
    if (header != ReadResult::Message) return header;
    if (length > MaximumMessage) return ReadResult::Closed;
    std::string text(length, '\0');
    if (length && ReadBytes(text.data(), length, 30000) != ReadResult::Message) return ReadResult::Closed;
    try { message = Engine::Serialization::JsonParse(text); }
    catch (const std::exception&) { return ReadResult::Closed; }
    return ReadResult::Message;
}

bool CommandConnection::Write(const JsonValue& message)
{
    if (!m_pipe) return false;
    const std::string text = Engine::Serialization::JsonWriteCompact(message);
    if (text.size() > MaximumMessage) return false;
    const uint32_t length = static_cast<uint32_t>(text.size());
    std::string bytes(sizeof(length), '\0');
    std::memcpy(bytes.data(), &length, sizeof(length));
    bytes += text;
    for (size_t offset = 0; offset < bytes.size();)
    {
        Overlapped operation;
        DWORD transferred = 0;
        if (!WriteFile(m_pipe, bytes.data() + offset, static_cast<DWORD>(bytes.size() - offset),
            nullptr, &operation.value) && GetLastError() != ERROR_IO_PENDING) return false;
        // A client that stopped reading must not hold the editor's thread forever.
        if (Complete(m_pipe, operation, m_stop, 30000, transferred) != WaitOutcome::Done || !transferred) return false;
        offset += transferred;
    }
    return true;
}

bool CommandConnection::IsOpen() const
{
    DWORD available = 0;
    return m_pipe && PeekNamedPipe(m_pipe, nullptr, 0, nullptr, &available, nullptr);
}

void CommandConnection::Close()
{
    if (m_pipe) CloseHandle(m_pipe);
    m_pipe = nullptr;
}

// ---- CommandPipeServer -----------------------------------------------------
bool CommandPipeServer::Start(Handler handler, std::string& error)
{
    Stop();
    CurrentUserSecurity security;
    if (!security.Get()) { error = "Could not read the current Windows user."; return false; }
    m_name = CommandPipeName(GetCurrentProcessId());
    // First instance only: someone else's pipe of this name is an error.
    const HANDLE pipe = CreateInstance(m_name, true, security.Get());
    if (pipe == INVALID_HANDLE_VALUE)
    {
        error = "Could not create the command pipe (Windows error " + std::to_string(GetLastError()) + ").";
        return false;
    }
    m_handler = std::move(handler);
    m_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    m_listener = std::thread([this, pipe] { Listen(pipe); });
    return true;
}

void CommandPipeServer::Listen(void* firstPipe)
{
    CurrentUserSecurity security;
    HANDLE pipe = firstPipe;
    while (pipe != INVALID_HANDLE_VALUE)
    {
        Overlapped operation;
        DWORD transferred = 0;
        bool connected = true;
        if (!ConnectNamedPipe(pipe, &operation.value))
        {
            const DWORD code = GetLastError();
            if (code == ERROR_IO_PENDING)
                connected = Complete(pipe, operation, m_stop, INFINITE, transferred) == WaitOutcome::Done;
            else connected = code == ERROR_PIPE_CONNECTED;
        }
        if (WaitForSingleObject(m_stop, 0) == WAIT_OBJECT_0) { CloseHandle(pipe); return; }
        // Listen again before serving, so another client never finds no pipe.
        const HANDLE next = CreateInstance(m_name, false, security.Get());
        if (!connected) CloseHandle(pipe);
        else
        {
            CollectFinished(false);
            std::lock_guard lock(m_mutex);
            Client& client = m_clients.emplace_back();
            client.thread = std::thread([this, pipe, &client]
            {
                {
                    CommandConnection connection(pipe, m_stop);
                    try { m_handler(connection); }
                    catch (const std::exception&) {}
                    // Closing drops bytes the client has not read yet: let it
                    // hang up first.
                    JsonValue ignored;
                    connection.Read(ignored, 5000);
                }
                client.finished = true;
            });
        }
        pipe = next;
    }
}

void CommandPipeServer::CollectFinished(bool all)
{
    std::list<Client> finished;
    {
        std::lock_guard lock(m_mutex);
        for (auto client = m_clients.begin(); client != m_clients.end();)
        {
            const auto current = client++;
            if (all || current->finished) finished.splice(finished.end(), m_clients, current);
        }
    }
    for (auto& client : finished) client.thread.join();
}

void CommandPipeServer::Stop()
{
    if (!m_listener.joinable()) return;
    SetEvent(m_stop);
    m_listener.join();
    CollectFinished(true);
    CloseHandle(m_stop);
    m_stop = nullptr;
}
}
