// JobScheduler: parallel loops from several threads at once, nested loops,
// and errors. A thread waiting on its loop helps only with that loop's tasks
// (2026-12-06), so these check that loops still finish in every arrangement.
#include "Core/Threading/JobScheduler.h"
#include <atomic>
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
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::printf("JobSchedulerTests passed\n");
    return 0;
}
