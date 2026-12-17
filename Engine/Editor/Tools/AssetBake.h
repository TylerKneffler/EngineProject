#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <mutex>
#include <string>
#include <vector>

namespace Engine::Editor
{
class EditorState;
namespace Bake { class Context; }

// One bake of assets at a time (Tools/Bake: impostors, foliage lighting, tree
// coverage, card crowns), off the main thread. What it wrote is reloaded when it
// ends, also after a failure. Started by Tools > Bake impostors, Tools > Tree
// tools, `impostor bake` and the `foliage` commands; EditorState owns the only one.
class AssetBake
{
public:
    // Returns the summary; throws std::runtime_error with the reason it failed.
    using Work = std::function<std::string(Bake::Context&)>;

    ~AssetBake();

    // False with the reason in error.
    bool Start(EditorState& state, std::string label, Work work, std::string& error);
    // Every frame.
    void Update(EditorState& state);
    void Cancel() { m_cancel = true; }

    bool IsRunning() const { return m_job.valid(); }
    const std::string& GetLabel() const { return m_label; }
    double Seconds() const { return std::chrono::duration<double>(std::chrono::steady_clock::now() - m_started).count(); }
    float Fraction() const { return m_fraction; }
    std::string Stage() const;
    // Counts up as a bake ends.
    uint64_t GetFinished() const { return m_finished; }
    bool Succeeded() const { return m_succeeded; }
    const std::string& GetMessage() const { return m_message; }
    const std::vector<std::filesystem::path>& GetWritten() const { return m_written; }

private:
    std::future<bool> m_job;        // sets m_message and m_written
    std::atomic<bool> m_cancel{ false };
    std::atomic<float> m_fraction{ 0.f };
    mutable std::mutex m_mutex;
    std::string m_stage;
    std::vector<std::string> m_lines;
    std::string m_label, m_message;
    std::vector<std::filesystem::path> m_written;
    std::chrono::steady_clock::time_point m_started;
    uint64_t m_finished = 0;
    bool m_succeeded = false;
};
}
