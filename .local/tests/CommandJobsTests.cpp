#include "Core/Commands/CommandJobs.h"

#include <cstdio>
#include <stdexcept>
#include <string>

using namespace Engine::Commands;

static int failures = 0;
#define CHECK(condition) \
    do { if (!(condition)) { ++failures; std::printf("FAILED %s:%d  %s\n", __FILE__, __LINE__, #condition); } } while (false)

// As a host does it: update, then ask.
static CommandResult Finish(JobList& jobs, const CommandOutcome& outcome)
{
    if (outcome.result) return *outcome.result;
    for (int attempt = 0; attempt < 5000; ++attempt)
    {
        jobs.Update();
        if (auto result = outcome.poll()) return *result;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return CommandResult::Failure("The job did not end.", TimedOut);
}

static void TestThreads()
{
    JobList jobs;
    const auto done = jobs.Start("test.work", "Work", [](JobProgress& progress) -> CommandResult
    {
        progress.Report(.5f, "Half");
        return CommandResult::Success("ready");
    });
    const CommandResult result = Finish(jobs, done);
    const JsonValue& data = result.data;
    CHECK(result.Ok() && result.text == "ready" && data["job"].AsInt() == 1);
    CHECK(jobs.Find(1) && jobs.Find(1)->state == JobState::Succeeded && jobs.Find(1)->stage == "Half");
    // Waiting for one that has ended answers at once.
    CHECK(Finish(jobs, jobs.Wait(1)).text == "ready");
    CHECK(!Finish(jobs, jobs.Wait(7)).Ok());

    const auto thrown = Finish(jobs, jobs.Start("test.throw", "Throw", [](JobProgress&) -> CommandResult
    { throw std::runtime_error("broken"); }));
    CHECK(thrown.exitCode == Failed && thrown.error == "broken" && jobs.Find(2)->state == JobState::Failed);
}

static void TestCancel()
{
    JobList jobs;
    std::string error;
    const auto endless = [](JobProgress& progress) -> CommandResult
    {
        while (!progress.IsCancelled()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return CommandResult::Failure("stopped");
    };
    const auto outcome = jobs.Start("test.endless", "Endless", endless);
    jobs.Update();
    CHECK(jobs.Running() && jobs.Running()->id == 1);
    CHECK(jobs.Cancel(1, error));
    CHECK(Finish(jobs, outcome).error == "Cancelled." && jobs.Find(1)->state == JobState::Cancelled);
    CHECK(!jobs.Cancel(1, error) && !jobs.Running());
    // Closing the host ends what still runs.
    jobs.Start("test.endless", "Endless", endless);
    jobs.Stop();
}

static void TestWatched()
{
    JobList jobs;
    bool running = false, cancelled = false;
    JobSource source;
    source.name = "test.bake";
    source.label = "Bake";
    source.running = [&] { return running; };
    source.result = [&] { return cancelled ? CommandResult::Failure("gone") : CommandResult::Success("baked"); };
    source.cancel = [&] { cancelled = true; running = false; };
    jobs.Watch(source);
    jobs.Update();
    CHECK(jobs.LastId() == 0);
    // A button started it: it gets a job all the same, and a command joins it.
    running = true;
    jobs.Update();
    CHECK(jobs.LastId() == 1);
    const auto joined = jobs.Follow("test.bake");
    CHECK(jobs.LastId() == 1 && joined.poll);
    running = false;
    CHECK(Finish(jobs, joined).text == "baked");
    running = true;
    const auto again = jobs.Follow("test.bake");
    std::string error;
    CHECK(jobs.Cancel(2, error));
    CHECK(Finish(jobs, again).error == "Cancelled.");
    CHECK(!Finish(jobs, jobs.Follow("test.unknown")).Ok());
}

int main()
{
    TestThreads();
    TestCancel();
    TestWatched();
    std::printf(failures ? "%d checks failed\n" : "All job tests passed\n", failures);
    return failures ? 1 : 0;
}
