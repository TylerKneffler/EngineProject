// JobScheduler: parallel loops from several threads at once, nested loops,
// and errors. A thread waiting on its loop helps only with that loop's tasks
// (2026-12-06), so these check that loops still finish in every arrangement.
#include "Core/Threading/JobScheduler.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

namespace
{
int failures = 0;
void Check(bool condition, const char* what)
{
    if (!condition) { ++failures; std::fprintf(stderr, "FAIL: %s\n", what); }
}
}

int main()
{
    using Engine::Threading::JobScheduler;
    for (unsigned workers : {0u, 1u, 3u, 8u})
    {
        JobScheduler scheduler(workers);
        // A plain loop covers every index once.
        {
            std::vector<std::atomic<int>> hits(1000);
            scheduler.For(hits.size(), 8, [&](size_t i) { ++hits[i]; });
            bool once = true;
            for (auto& hit : hits) once &= hit.load() == 1;
            Check(once, "plain loop runs each index once");
        }
        // Nested loops: each outer task waits on its own inner loop.
        {
            std::atomic<size_t> total{0};
            scheduler.For(16, 1, [&](size_t) {
                scheduler.For(64, 4, [&](size_t) { ++total; });
            });
            Check(total.load() == 16 * 64, "nested loops finish");
        }
        // Two threads run loops at once (camera and shadow recording).
        {
            std::atomic<size_t> a{0}, b{0};
            std::thread other([&] {
                for (int round = 0; round < 50; ++round)
                    scheduler.For(256, 8, [&](size_t) { ++b; });
            });
            for (int round = 0; round < 50; ++round)
                scheduler.For(256, 8, [&](size_t) { ++a; });
            other.join();
            Check(a.load() == 50 * 256 && b.load() == 50 * 256, "concurrent loops from two threads finish");
        }
        // A loop whose tasks wait on scheduled jobs.
        {
            std::atomic<int> done{0};
            scheduler.For(8, 1, [&](size_t) {
                auto handle = scheduler.Schedule([&] { ++done; });
                scheduler.Wait(handle);
            });
            Check(done.load() == 8, "loop tasks waiting on jobs finish");
        }
        // An error in one task reaches the caller after every task joined.
        {
            std::atomic<int> ran{0};
            bool thrown = false;
            try
            {
                scheduler.For(64, 1, [&](size_t i) {
                    ++ran;
                    if (i == 17) throw std::runtime_error("task");
                });
            }
            catch (const std::runtime_error&) { thrown = true; }
            Check(thrown, "loop rethrows a task error");
        }
    }
    // UrgentScope: a task scheduled inside it runs before tasks queued earlier.
    {
        JobScheduler scheduler(1);
        std::atomic<bool> release{false}, started{false};
        std::mutex orderMutex;
        std::vector<int> order;
        const auto record = [&](int value) { std::lock_guard lock(orderMutex); order.push_back(value); };
        // Occupies the only worker until every task below is queued.
        auto gate = scheduler.Schedule([&] { started = true; while (!release) std::this_thread::yield(); }, {}, false);
        while (!started) std::this_thread::yield();
        std::vector<JobScheduler::Handle> handles;
        for (int i = 0; i < 3; ++i) handles.push_back(scheduler.Schedule([&, i] { record(i); }, {}, false));
        {
            JobScheduler::UrgentScope urgent;
            handles.push_back(scheduler.Schedule([&] { record(99); }, {}, false));
        }
        handles.push_back(scheduler.Schedule([&] { record(3); }, {}, false));
        release = true;
        scheduler.Wait(gate);
        for (const auto& handle : handles) scheduler.Wait(handle);
        Check(order.size() == 5 && order.front() == 99, "urgent task runs before earlier queued tasks");
        Check(order.size() == 5 && order[1] == 0 && order[4] == 3, "other tasks keep their order");
    }
    // Loops claim chunks from a shared counter (2026-12-06): four threads loop
    // at once while tasks are queued, every index still runs exactly once.
    {
        JobScheduler scheduler(6);
        std::atomic<size_t> total{0}, tasks{0};
        std::vector<std::thread> threads;
        for (int t = 0; t < 4; ++t)
            threads.emplace_back([&] {
                for (int round = 0; round < 300; ++round)
                {
                    auto handle = scheduler.Schedule([&] { ++tasks; });
                    std::vector<std::atomic<int>> hits(97 + round % 7);
                    scheduler.For(hits.size(), 1 + round % 5, [&](size_t i) { ++hits[i]; ++total; });
                    for (auto& hit : hits) if (hit.load() != 1) { Check(false, "stress loop index ran once"); break; }
                    scheduler.Wait(handle);
                }
            });
        size_t expected = 0;
        for (int round = 0; round < 300; ++round) expected += 4 * (97 + round % 7);
        for (auto& thread : threads) thread.join();
        Check(total.load() == expected && tasks.load() == 1200, "stress loops and tasks finish");
    }
    // An urgent loop while the workers are busy with an ordinary one.
    {
        JobScheduler scheduler(3);
        std::atomic<size_t> slow{0}, urgentTotal{0};
        std::thread other([&] { scheduler.For(64, 1, [&](size_t) { std::this_thread::yield(); ++slow; }); });
        {
            JobScheduler::UrgentScope urgent;
            scheduler.For(64, 1, [&](size_t) { ++urgentTotal; });
        }
        other.join();
        Check(slow.load() == 64 && urgentTotal.load() == 64, "urgent loop beside an ordinary loop");
    }
    // ContextScope: tasks and loop chunks see the scheduling thread's context,
    // nested schedules inherit it, and threads outside the scope do not.
    {
        JobScheduler scheduler(3);
        int frameA = 0, frameB = 0;
        std::atomic<size_t> loopHits{0}, taskHits{0}, nestedHits{0}, otherHits{0};
        std::thread other([&] {
            JobScheduler::ContextScope scope(&frameB);
            scheduler.For(256, 1, [&](size_t) { if (JobScheduler::Context() == &frameB) ++otherHits; });
        });
        {
            JobScheduler::ContextScope scope(&frameA);
            scheduler.For(256, 1, [&](size_t) { if (JobScheduler::Context() == &frameA) ++loopHits; });
            auto handle = scheduler.Schedule([&] {
                if (JobScheduler::Context() == &frameA) ++taskHits;
                scheduler.For(64, 1, [&](size_t) { if (JobScheduler::Context() == &frameA) ++nestedHits; });
            });
            scheduler.Wait(handle);
        }
        other.join();
        Check(loopHits.load() == 256 && taskHits.load() == 1 && nestedHits.load() == 64 &&
            otherHits.load() == 256 && JobScheduler::Context() == nullptr, "inherited job context");
    }
    // Timing (information only): a short loop's cost, as the frame runs dozens.
    {
        JobScheduler scheduler;
        std::vector<float> values(4096, 1.f);
        const int rounds = 2000;
        const auto start = std::chrono::steady_clock::now();
        for (int round = 0; round < rounds; ++round)
            scheduler.For(values.size(), 16, [&](size_t i) { for (int k = 0; k < 40; ++k) values[i] = values[i] * 1.0001f + 0.0001f; });
        const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count() / rounds;
        const auto serialStart = std::chrono::steady_clock::now();
        for (int round = 0; round < rounds; ++round)
            for (size_t i = 0; i < values.size(); ++i) for (int k = 0; k < 40; ++k) values[i] = values[i] * 1.0001f + 0.0001f;
        const double serialUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - serialStart).count() / rounds;
        std::printf("short loop: %.1f us parallel, %.1f us serial (%u workers, checksum %g)\n", us, serialUs, scheduler.WorkerCount(), double(values[7]));
    }
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::printf("JobSchedulerTests passed\n");
    return 0;
}
