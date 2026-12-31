#include "Core/Platform/WindowThread.h"

#ifdef __EMSCRIPTEN__
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <emscripten/em_asm.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/proxying.h>
#include <emscripten/threading.h>
#include <exception>
#include <memory>
#include <mutex>
#include <pthread.h>
#include <thread>
#endif

namespace Engine::Core
{
#ifdef __EMSCRIPTEN__
namespace
{
pthread_t g_windowThread{};
thread_local bool t_isWindowThread = false;

void RunOn(pthread_t thread, const std::function<void()>& work)
{
    struct Call { const std::function<void()>* work; std::exception_ptr failure; } call{ &work, nullptr };
    emscripten_proxy_sync(emscripten_proxy_get_system_queue(), thread, [](void* argument)
    {
        auto& asked = *static_cast<Call*>(argument);
        try { (*asked.work)(); }
        catch (...) { asked.failure = std::current_exception(); }
    }, &call);
    if (call.failure) std::rethrow_exception(call.failure);
}

void RunWhatOthersAsked() { emscripten_proxy_execute_queue(emscripten_proxy_get_system_queue()); }
}

void RunOnWindowThread(const std::function<void()>& work)
{
    if (t_isWindowThread) work();
    else RunOn(g_windowThread, work);
}

void RunLaterOnWindowThread(std::function<void()> work)
{
    if (t_isWindowThread) work();
    else emscripten_proxy_async(emscripten_proxy_get_system_queue(), g_windowThread, [](void* argument)
    {
        const std::unique_ptr<std::function<void()>> asked(static_cast<std::function<void()>*>(argument));
        (*asked)();
    }, new std::function<void()>(std::move(work)));
}

void RunOnPageThread(const std::function<void()>& work)
{
    if (emscripten_is_main_runtime_thread()) work();
    else RunOn(emscripten_main_runtime_thread_id(), work);
}

void RunLongOnWindowThread(const std::function<void()>& work)
{
    if (t_isWindowThread)
    {
        work();
        return;
    }
    struct Call
    {
        const std::function<void()>& work;
        std::exception_ptr failure;
        bool done = false;
        std::mutex mutex;
        std::condition_variable finished;
    } call{ work };
    RunOnWindowThread([&]
    {
        // As a task of its own, outside the queue RunOnWindowThread uses.
        emscripten_set_timeout([](void* argument)
        {
            auto& asked = *static_cast<Call*>(argument);
            std::exception_ptr failure;
            try { asked.work(); }
            catch (...) { failure = std::current_exception(); }
            std::lock_guard lock(asked.mutex);
            asked.failure = failure;
            asked.done = true;
            asked.finished.notify_one();
        }, 0, &call);
    });
    std::unique_lock lock(call.mutex);
    call.finished.wait(lock, [&] { return call.done; });
    if (call.failure) std::rethrow_exception(call.failure);
}

void StartBesidePage(void (*game)())
{
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
    emscripten_pthread_attr_settransferredcanvases(&attributes, "#canvas");
    pthread_create(&g_windowThread, &attributes, [](void* start) -> void*
    {
        g_windowThread = pthread_self();
        t_isWindowThread = true;
        std::thread(reinterpret_cast<void (*)()>(start)).detach();
        emscripten_exit_with_live_runtime();    // from here on it runs what it is sent
    }, reinterpret_cast<void*>(game));
    pthread_attr_destroy(&attributes);
}

void LeavePage(int exitCode)
{
    MAIN_THREAD_EM_ASM({ if (Module['onGameEnd']) Module['onGameEnd']($0); }, exitCode);
    while (true) std::this_thread::sleep_for(std::chrono::hours(1));
}
#else
void RunOnWindowThread(const std::function<void()>& work) { work(); }
void RunLaterOnWindowThread(std::function<void()> work) { work(); }
void RunLongOnWindowThread(const std::function<void()>& work) { work(); }
void RunOnPageThread(const std::function<void()>& work) { work(); }
#endif
}

#ifdef __EMSCRIPTEN__
// A frame waits for jobs, and a job may need this thread to make a texture for it. So every
// wait of the window's thread, also one inside the standard library or a script, stops now
// and then to do what others asked (linked in by --wrap, CMakeLists.txt). For the caller that
// is a wakeup without a reason, which a condition variable may always have.
namespace
{
constexpr long RoundNanoseconds = 200'000;

timespec NextRound()
{
    timespec time{};
    clock_gettime(CLOCK_REALTIME, &time);
    time.tv_nsec += RoundNanoseconds;
    if (time.tv_nsec >= 1'000'000'000) { time.tv_nsec -= 1'000'000'000; ++time.tv_sec; }
    return time;
}
bool Before(const timespec& one, const timespec& other)
{ return one.tv_sec != other.tv_sec ? one.tv_sec < other.tv_sec : one.tv_nsec < other.tv_nsec; }
}

extern "C"
{
int __real_pthread_cond_wait(pthread_cond_t*, pthread_mutex_t*);
int __real_pthread_cond_timedwait(pthread_cond_t*, pthread_mutex_t*, const timespec*);
int __real_pthread_mutex_lock(pthread_mutex_t*);

int __wrap_pthread_cond_timedwait(pthread_cond_t* condition, pthread_mutex_t* mutex, const timespec* until)
{
    if (!Engine::Core::t_isWindowThread) return __real_pthread_cond_timedwait(condition, mutex, until);
    const timespec round = NextRound();
    if (until && Before(*until, round)) return __real_pthread_cond_timedwait(condition, mutex, until);
    const int result = __real_pthread_cond_timedwait(condition, mutex, &round);
    if (result != ETIMEDOUT) return result;
    pthread_mutex_unlock(mutex);
    Engine::Core::RunWhatOthersAsked();
    __real_pthread_mutex_lock(mutex);
    return 0;
}

int __wrap_pthread_cond_wait(pthread_cond_t* condition, pthread_mutex_t* mutex)
{
    return Engine::Core::t_isWindowThread ? __wrap_pthread_cond_timedwait(condition, mutex, nullptr)
        : __real_pthread_cond_wait(condition, mutex);
}

int __wrap_pthread_mutex_lock(pthread_mutex_t* mutex)
{
    if (!Engine::Core::t_isWindowThread) return __real_pthread_mutex_lock(mutex);
    for (;;)
    {
        const timespec round = NextRound();
        const int result = pthread_mutex_timedlock(mutex, &round);
        if (result != ETIMEDOUT) return result;
        Engine::Core::RunWhatOthersAsked();
    }
}
}
#endif
