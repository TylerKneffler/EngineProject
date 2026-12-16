#pragma once

#include "Core/Commands/CommandPipe.h"
#include "Core/Commands/CommandRegistry.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace Engine::Editor
{
struct EditorCommandContext;

// Takes commands from the `engine` terminal program and runs them on the main
// thread between frames. Owns the pipe; off when the project setting
// commandAccess is (ENGINE_EDITOR_COMMANDS=0 or 1 overrides it for a run).
class EditorCommandHost
{
public:
    explicit EditorCommandHost(EditorCommandContext& context);
    ~EditorCommandHost();       // answers what is still waiting
    EditorCommandHost(const EditorCommandHost&) = delete;
    EditorCommandHost& operator=(const EditorCommandHost&) = delete;

    // Between frames: starts new commands and continues the running ones.
    void Update();

private:
    using JsonValue = Engine::Serialization::JsonValue;
    using Clock = std::chrono::steady_clock;

    // Shared with the connection's thread; m_mutex guards what both use.
    struct Request
    {
        JsonValue message;
        std::string line;                   // as typed, for the log and history
        std::vector<JsonValue> outgoing;    // log messages to pass on
        std::optional<JsonValue> answer;
        bool started = false;
        bool abandoned = false;             // nobody waits for it any more
        // Main thread only.
        Engine::Commands::CommandOutcome::Poll poll;
        Clock::time_point begin;
        uint64_t logSequence = 0;
        bool changesData = false;
    };

    void UpdateAccess();
    void Serve(Engine::Commands::CommandConnection& connection);
    void Begin(const std::shared_ptr<Request>& request);
    void ForwardLog(Request& request);
    void Finish(Request& request, Engine::Commands::CommandResult result);

    EditorCommandContext& m_context;
    Engine::Commands::CommandPipeServer m_server;
    void* m_window = nullptr;
    JsonValue m_identity;                   // fixed at startup: read by any thread
    bool m_accessFailed = false;
    std::atomic<bool> m_stopping{ false };
    std::atomic<int> m_connections{ 0 };

    std::mutex m_mutex;
    std::condition_variable m_changed;
    std::vector<std::shared_ptr<Request>> m_queue;
    std::vector<std::shared_ptr<Request>> m_running;    // main thread only
};
}
