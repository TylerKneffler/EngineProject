#pragma once

#include "Core/Serialization/Json.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <list>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// How the `engine` program talks to a running editor: one named pipe per
// editor, messages of a 4-byte length and UTF-8 JSON. Only the same Windows
// user can connect, and only from this computer.
//
// The client sends one request per connection:
//   { "protocol": 1, "words": ["scene", "open", "x.scene"] }       as typed, or
//   { "protocol": 1, "command": "scene.open", "arguments": {...} }  by name,
//   with optional "directory" (the caller's folder), "timeoutSeconds" and
//   "wait": false (answer once the command has started); or
//   { "protocol": 1, "ping": true }                                 who is there.
// The editor answers with any number of { "type": "log" | "status", ... }
// messages and one { "type": "result", "exitCode": 0, ... }.
namespace Engine::Commands
{
inline constexpr int CommandProtocolVersion = 1;
// Set for programs the editor starts (its Terminal panel): that editor's id.
inline constexpr const char* EditorProcessVariable = "ENGINE_EDITOR_PID";

std::wstring CommandPipeName(unsigned long processId);
// Process ids of the running editors that accept commands.
std::vector<unsigned long> FindCommandPipes();

class CommandConnection
{
public:
    enum class ReadResult { Message, Timeout, Closed };
    static constexpr unsigned long Forever = 0xffffffff;

    CommandConnection() = default;
    CommandConnection(void* pipe, void* stopEvent) : m_pipe(pipe), m_stop(stopEvent) {}
    ~CommandConnection() { Close(); }
    CommandConnection(const CommandConnection&) = delete;
    CommandConnection& operator=(const CommandConnection&) = delete;

    // Client side. False with a reason when the editor does not answer.
    bool Connect(unsigned long processId, unsigned long timeoutMs, std::string& error);
    ReadResult Read(Engine::Serialization::JsonValue& message, unsigned long timeoutMs);
    bool Write(const Engine::Serialization::JsonValue& message);
    bool IsOpen() const;        // false once the other side has closed
    void Close();

private:
    ReadResult ReadBytes(void* bytes, unsigned long count, unsigned long timeoutMs);

    void* m_pipe = nullptr;
    void* m_stop = nullptr;     // server side: ends waits when the server stops
};

class CommandPipeServer
{
public:
    using Handler = std::function<void(CommandConnection&)>;

    ~CommandPipeServer() { Stop(); }
    // The handler runs on a thread of its own for each connection.
    bool Start(Handler handler, std::string& error);
    // Ends waiting reads and writes, then joins the connection threads.
    void Stop();
    bool IsRunning() const { return m_listener.joinable(); }

private:
    struct Client
    {
        std::thread thread;
        std::atomic<bool> finished{ false };
    };
    void Listen(void* firstPipe);
    void CollectFinished(bool all);

    Handler m_handler;
    std::wstring m_name;
    void* m_stop = nullptr;
    std::thread m_listener;
    std::mutex m_mutex;
    std::list<Client> m_clients;
};
}
