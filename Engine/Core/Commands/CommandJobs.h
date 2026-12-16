#pragma once

#include "Core/Commands/CommandRegistry.h"

#include <atomic>
#include <chrono>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

// Work that outlasts one command: each piece has an id, so a caller can leave
// it running (--no-wait), ask how far it is, wait for it or stop it. Standard
// library and Json only, so tests compile it without the Engine library.
namespace Engine::Commands
{
enum class JobState { Running, Succeeded, Failed, Cancelled };
const char* JobStateName(JobState state);

struct Job
{
    int id = 0;
    std::string name;           // the command that does it: "landscape.generate"
    std::string label;          // for people: "Generate world.heights"
    std::string stage;          // what it is doing now; may be empty
    float fraction = -1.f;      // 0 to 1; negative when unknown
    JobState state = JobState::Running;
    bool canCancel = false, cancelRequested = false;
    std::chrono::system_clock::time_point started;
    double seconds = 0.;        // so far, or in all once it has ended
    CommandResult result;       // once it has ended
};
// "3  running  42 %  Generate world.heights: Eroding  (12 s)"
std::string DescribeJob(const Job& job);
JsonValue JobJson(const Job& job);

// `after` runs on the host's thread once the outcome is there and may change it.
CommandOutcome Then(CommandOutcome outcome, std::function<void(CommandResult&)> after);

// What a job's own thread reports and asks. Any thread.
class JobProgress
{
public:
    void Report(float fraction, const std::string& stage);
    // For work that cannot say how far it is.
    void ReportStage(const std::string& stage);
    bool IsCancelled() const { return m_cancelled; }
    // For functions that take a flag to watch.
    const std::atomic<bool>& CancelFlag() const { return m_cancelled; }
    // Work that keeps its own progress and cancel flag: read and called by the
    // host's thread until the job ends. What they use must live as long.
    void Attach(std::function<float()> fraction, std::function<void()> cancel);

private:
    friend class JobList;
    std::atomic<bool> m_cancelled{ false };
    std::mutex m_mutex;
    float m_fraction = -1.f;
    std::string m_stage;
    std::function<float()> m_readFraction;
    std::function<void()> m_cancel;
};

// Work the host already does in its own way, also when a button started it.
// All functions are called on the host's thread.
struct JobSource
{
    std::string name, label;
    std::function<bool()> running;
    std::function<CommandResult()> result;      // asked once, when it has ended
    std::function<float()> fraction;            // optional
    std::function<std::string()> stage;         // optional
    std::function<void()> cancel;               // without one it cannot be stopped
};

// The host's jobs. One thread (the host's) calls all of this.
class JobList
{
public:
    using Work = std::function<CommandResult(JobProgress&)>;

    JobList() = default;
    ~JobList() { Stop(); }
    JobList(const JobList&) = delete;
    JobList& operator=(const JobList&) = delete;

    // Runs `work` on a thread of its own. The outcome ends with the job.
    CommandOutcome Start(std::string name, std::string label, Work work);
    // From now on this work gets a job whenever it runs.
    void Watch(JobSource source);
    // After starting a watched source's work: the outcome ends with it.
    CommandOutcome Follow(const std::string& name);
    // Ends with the job; its exit code is the job's.
    CommandOutcome Wait(int id);
    // False with the reason when it cannot be stopped. It ends a little later.
    bool Cancel(int id, std::string& error);

    // Once per frame.
    void Update();
    // Cancels the threads' work and waits for it.
    void Stop();

    // Oldest first; the last MaximumFinished ended ones stay listed.
    const std::deque<std::shared_ptr<Job>>& All() const { return m_jobs; }
    const Job* Find(int id) const;
    // The newest running job, or null.
    const Job* Running() const;
    int LastId() const { return m_lastId; }

private:
    static constexpr size_t MaximumFinished = 50;
    struct Worker
    {
        std::shared_ptr<Job> job;
        std::shared_ptr<JobProgress> progress;
        std::shared_ptr<CommandResult> result;
        std::shared_ptr<std::atomic<bool>> done;
        std::thread thread;
    };
    struct Watched
    {
        JobSource source;
        std::shared_ptr<Job> job;       // while it runs
    };
    std::shared_ptr<Job> Add(std::string name, std::string label, bool canCancel);
    void Notice(Watched& watched);
    void Finish(Job& job, CommandResult result);

    std::deque<std::shared_ptr<Job>> m_jobs;
    std::vector<Worker> m_workers;
    std::vector<Watched> m_watched;
    int m_lastId = 0;
};
}
