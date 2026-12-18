#include "Core/Diagnostics/EngineLog.h"

#include <cstdio>
#include <deque>
#include <mutex>
#include <unordered_set>
#include <utility>

namespace Engine::Core
{
namespace
{
constexpr size_t MaxPending = 4096;

struct LogState
{
    std::mutex mutex;
    std::deque<std::pair<EngineLogLevel, std::string>> pending;
    std::unordered_set<std::string> onceKeys;
};

LogState& State()
{
    static LogState state;
    return state;
}
}

void EngineLog(EngineLogLevel level, const std::string& message)
{
    std::fprintf(level == EngineLogLevel::Info ? stdout : stderr, "%s\n", message.c_str());
    LogState& state = State();
    std::lock_guard lock(state.mutex);
    if (state.pending.size() >= MaxPending) state.pending.pop_front();
    state.pending.emplace_back(level, message);
}

void EngineLogOnce(EngineLogLevel level, const std::string& key, const std::string& message)
{
    {
        LogState& state = State();
        std::lock_guard lock(state.mutex);
        if (!state.onceKeys.insert(key).second) return;
    }
    EngineLog(level, message);
}

void ForgetEngineLogOnce(const std::string& key)
{
    LogState& state = State();
    std::lock_guard lock(state.mutex);
    state.onceKeys.erase(key);
}

void DrainEngineLog(const std::function<void(EngineLogLevel, const std::string&)>& sink)
{
    std::deque<std::pair<EngineLogLevel, std::string>> drained;
    {
        LogState& state = State();
        std::lock_guard lock(state.mutex);
        drained.swap(state.pending);
    }
    if (!sink) return;
    for (const auto& [level, message] : drained) sink(level, message);
}
}
