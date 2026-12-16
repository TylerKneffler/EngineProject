#include "Core/Commands/CommandJobs.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <utility>

namespace Engine::Commands
{
namespace
{
double SecondsSince(std::chrono::system_clock::time_point time)
{
    return std::max(0., std::chrono::duration<double>(std::chrono::system_clock::now() - time).count());
}
}

const char* JobStateName(JobState state)
{
    switch (state)
    {
    case JobState::Succeeded: return "done";
    case JobState::Failed: return "failed";
    case JobState::Cancelled: return "cancelled";
    default: return "running";
    }
}

std::string DescribeJob(const Job& job)
{
    std::string text = std::to_string(job.id) + "  " + JobStateName(job.state);
    const bool running = job.state == JobState::Running;
    if (running && job.fraction >= 0.f)
        text += "  " + std::to_string(static_cast<int>(std::lround(job.fraction * 100.f))) + " %";
    text += "  " + job.label;
    if (running && !job.stage.empty()) text += ": " + job.stage;
    text += "  (" + std::to_string(static_cast<int>(std::lround(job.seconds))) + " s)";
    if (running && job.cancelRequested) text += "  stopping";
    if (job.state == JobState::Failed) text += "  " + job.result.error;
    return text;
}

JsonValue JobJson(const Job& job)
{
    JsonValue item = JsonValue::MakeObject();
    item.Set("id", JsonValue(job.id));
    item.Set("name", JsonValue(job.name));
    item.Set("label", JsonValue(job.label));
    item.Set("state", JsonValue(JobStateName(job.state)));
    item.Set("stage", JsonValue(job.stage));
    item.Set("fraction", job.fraction < 0.f ? JsonValue() : JsonValue(job.fraction));
    item.Set("seconds", JsonValue(std::round(job.seconds * 10.) / 10.));
    item.Set("canCancel", JsonValue(job.canCancel));
    if (job.state != JobState::Running)
    {
        item.Set("exitCode", JsonValue(job.result.exitCode));
        item.Set("error", JsonValue(job.result.error));
        item.Set("text", JsonValue(job.result.text));
        item.Set("data", job.result.data);
    }
    return item;
}

CommandOutcome Then(CommandOutcome outcome, std::function<void(CommandResult&)> after)
{
    if (outcome.result) { after(*outcome.result); return outcome; }
    return CommandOutcome::Poll([poll = std::move(outcome.poll), after = std::move(after)]() -> std::optional<CommandResult>
    {
        std::optional<CommandResult> result = poll();
        if (result) after(*result);
        return result;
    });
}

// ---- JobProgress -----------------------------------------------------------
void JobProgress::Report(float fraction, const std::string& stage)
{
    std::lock_guard lock(m_mutex);
    m_fraction = std::clamp(fraction, 0.f, 1.f);
    m_stage = stage;
}

void JobProgress::ReportStage(const std::string& stage)
{
    std::lock_guard lock(m_mutex);
    m_stage = stage;
}

void JobProgress::Attach(std::function<float()> fraction, std::function<void()> cancel)
{
    bool cancelled = false;
    {
        std::lock_guard lock(m_mutex);
        m_readFraction = std::move(fraction);
        m_cancel = cancel;
        cancelled = m_cancelled;
    }
    // Cancelled before the work had a flag to set.
    if (cancelled && cancel) cancel();
}

// ---- JobList ---------------------------------------------------------------
std::shared_ptr<Job> JobList::Add(std::string name, std::string label, bool canCancel)
{
    auto job = std::make_shared<Job>();
    job->id = ++m_lastId;
    job->name = std::move(name);
    job->label = std::move(label);
    job->canCancel = canCancel;
    job->started = std::chrono::system_clock::now();
    m_jobs.push_back(job);
    size_t finished = static_cast<size_t>(std::count_if(m_jobs.begin(), m_jobs.end(),
        [](const auto& candidate) { return candidate->state != JobState::Running; }));
    for (auto candidate = m_jobs.begin(); candidate != m_jobs.end() && finished > MaximumFinished;)
        if ((*candidate)->state == JobState::Running) ++candidate;
        else { candidate = m_jobs.erase(candidate); --finished; }
    return job;
}

CommandOutcome JobList::Start(std::string name, std::string label, Work work)
{
    Worker worker;
    worker.job = Add(std::move(name), std::move(label), true);
    worker.progress = std::make_shared<JobProgress>();
    worker.result = std::make_shared<CommandResult>();
    worker.done = std::make_shared<std::atomic<bool>>(false);
    worker.thread = std::thread([work = std::move(work), progress = worker.progress,
        result = worker.result, done = worker.done]
    {
        try { *result = work(*progress); }
        catch (const std::exception& error) { *result = CommandResult::Failure(error.what()); }
        catch (...) { *result = CommandResult::Failure("The job failed."); }
        *done = true;
    });
    const int id = worker.job->id;
    m_workers.push_back(std::move(worker));
    return Wait(id);
}

void JobList::Watch(JobSource source)
{
    m_watched.push_back({ std::move(source), nullptr });
}

void JobList::Notice(Watched& watched)
{
    if (!watched.job && watched.source.running())
        watched.job = Add(watched.source.name, watched.source.label, static_cast<bool>(watched.source.cancel));
}

CommandOutcome JobList::Follow(const std::string& name)
{
    for (auto& watched : m_watched)
        if (watched.source.name == name)
        {
            Notice(watched);
            // Over already, or it did not start: its own words for why.
            return watched.job ? Wait(watched.job->id) : CommandOutcome(watched.source.result());
        }
    return CommandResult::Failure("There is no work named '" + name + "'.");
}

CommandOutcome JobList::Wait(int id)
{
    if (!Find(id)) return CommandResult::Failure("No job " + std::to_string(id) + ". 'engine job list' shows them.");
    return CommandOutcome::Poll([this, id]() -> std::optional<CommandResult>
    {
        const Job* job = Find(id);
        if (!job) return CommandResult::Failure("Job " + std::to_string(id) + " is no longer listed.");
        if (job->state == JobState::Running) return std::nullopt;
        CommandResult result = job->result;
        if (!result.data.IsObject()) result.data = JsonValue::MakeObject();
        result.data.Set("job", JsonValue(id));
        return result;
    });
}

bool JobList::Cancel(int id, std::string& error)
{
    const auto found = std::find_if(m_jobs.begin(), m_jobs.end(), [id](const auto& job) { return job->id == id; });
    if (found == m_jobs.end()) { error = "No job " + std::to_string(id) + ". 'engine job list' shows them."; return false; }
    Job& job = **found;
    if (job.state != JobState::Running)
    { error = "Job " + std::to_string(id) + " has already ended (" + JobStateName(job.state) + ")."; return false; }
    if (!job.canCancel) { error = "Job " + std::to_string(id) + " cannot be stopped."; return false; }
    if (std::exchange(job.cancelRequested, true)) return true;
    for (auto& worker : m_workers)
        if (worker.job.get() == &job)
        {
            worker.progress->m_cancelled = true;
            std::function<void()> cancel;
            {
                std::lock_guard lock(worker.progress->m_mutex);
                cancel = worker.progress->m_cancel;
            }
            if (cancel) cancel();
        }
    for (auto& watched : m_watched)
        if (watched.job.get() == &job) watched.source.cancel();
    return true;
}

void JobList::Update()
{
    // By index: what a callback starts is added at the end.
    for (size_t index = 0; index < m_workers.size();)
    {
        const auto job = m_workers[index].job;
        const auto progress = m_workers[index].progress;
        job->seconds = SecondsSince(job->started);
        {
            std::lock_guard lock(progress->m_mutex);
            job->stage = progress->m_stage;
            job->fraction = progress->m_readFraction ? progress->m_readFraction() : progress->m_fraction;
        }
        if (!*m_workers[index].done) { ++index; continue; }
        m_workers[index].thread.join();
        CommandResult result = std::move(*m_workers[index].result);
        m_workers.erase(m_workers.begin() + static_cast<std::ptrdiff_t>(index));
        Finish(*job, std::move(result));
    }
    for (size_t index = 0; index < m_watched.size(); ++index)
    {
        Notice(m_watched[index]);
        const auto job = m_watched[index].job;
        if (!job) continue;
        const JobSource& source = m_watched[index].source;
        job->seconds = SecondsSince(job->started);
        if (source.running())
        {
            if (source.fraction) job->fraction = source.fraction();
            if (source.stage) job->stage = source.stage();
            continue;
        }
        CommandResult result = source.result();
        m_watched[index].job.reset();
        Finish(*job, std::move(result));
    }
}

void JobList::Finish(Job& job, CommandResult result)
{
    // Cancelled too late: what it finished counts.
    job.state = result.Ok() ? JobState::Succeeded : job.cancelRequested ? JobState::Cancelled : JobState::Failed;
    if (job.state == JobState::Cancelled) result.error = "Cancelled.";
    if (result.Ok()) job.fraction = 1.f;
    job.result = std::move(result);
}

void JobList::Stop()
{
    std::string ignored;
    for (size_t index = 0; index < m_workers.size(); ++index) Cancel(m_workers[index].job->id, ignored);
    for (auto& worker : m_workers) if (worker.thread.joinable()) worker.thread.join();
    m_workers.clear();
    m_watched.clear();
}

const Job* JobList::Find(int id) const
{
    for (const auto& job : m_jobs) if (job->id == id) return job.get();
    return nullptr;
}

const Job* JobList::Running() const
{
    for (auto job = m_jobs.rbegin(); job != m_jobs.rend(); ++job)
        if ((*job)->state == JobState::Running) return job->get();
    return nullptr;
}
}
