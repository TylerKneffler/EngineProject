#pragma once
#include <chrono>
#include <condition_variable>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace Engine::Threading
{
// Work a frame runs on a thread beside it and waits for in the same frame or the next: what
// std::async(std::launch::async) does. That keeps its threads on Windows; elsewhere it makes
// a new one for every call, and in a browser a frame that comes while the threads in reserve
// are taken waits up to 0.3 s for it (measured 2026-12-30). These threads are kept for the
// next frame.
class FrameJob
{
    std::future<void> m_done;

#ifndef _WIN32
    struct Helper
    {
        std::mutex mutex;
        std::condition_variable called;
        std::packaged_task<void()> work;
    };
    struct Helpers
    {
        std::mutex mutex;
        std::vector<Helper*> idle;
    };
    static Helpers& All() { static auto* helpers = new Helpers; return *helpers; }   // outlives the threads
    static void Serve(Helper* helper)
    {
        for (;;)
        {
            std::packaged_task<void()> work;
            {
                std::unique_lock lock(helper->mutex);
                helper->called.wait(lock, [helper] { return helper->work.valid(); });
                work = std::move(helper->work);
            }
            work();
            work = {};
            std::lock_guard lock(All().mutex);
            All().idle.push_back(helper);
        }
    }
#endif

public:
    FrameJob() = default;
    template <class Work> explicit FrameJob(Work&& work)
    {
#ifdef _WIN32
        m_done = std::async(std::launch::async, std::forward<Work>(work));
#else
        std::packaged_task<void()> task(std::forward<Work>(work));
        m_done = task.get_future();
        Helper* helper = nullptr;
        {
            std::lock_guard lock(All().mutex);
            if (!All().idle.empty()) { helper = All().idle.back(); All().idle.pop_back(); }
        }
        if (!helper)
        {
            helper = new Helper;
            std::thread(Serve, helper).detach();
        }
        std::lock_guard lock(helper->mutex);
        helper->work = std::move(task);
        helper->called.notify_one();
#endif
    }
    FrameJob(FrameJob&&) = default;
    FrameJob& operator=(FrameJob&& other)
    {
        if (this != &other) { Wait(); m_done = std::move(other.m_done); }
        return *this;
    }
    ~FrameJob() { Wait(); }

    bool Valid() const { return m_done.valid(); }
    bool Ready() const { return m_done.wait_for(std::chrono::seconds(0)) == std::future_status::ready; }
    void Wait() const { if (m_done.valid()) m_done.wait(); }
    // Waits, and throws what the work threw.
    void Get() { m_done.get(); }
};
}
