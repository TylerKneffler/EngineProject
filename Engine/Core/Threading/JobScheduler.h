#pragma once
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace Engine::Threading
{
// CPU jobs over owned/immutable inputs. Live scene and graphics operations keep
// their owning threads. Dependencies never consume workers while waiting.
class JobScheduler
{
    using Clock=std::chrono::steady_clock;
    struct State
    {
        std::function<void()> function;
        std::promise<void> promise;
        std::shared_future<void> completion=promise.get_future().share();
        std::vector<std::shared_ptr<State>> dependents;
        size_t pending=0;
        bool complete=false;
        bool allowCaller=true;
        std::thread::id ownerThread{};
        std::exception_ptr error,dependencyError;
        Clock::time_point submitted=Clock::now(),ready=submitted;
        JobScheduler* owner=nullptr;
        // The parallel loop (For call) the task belongs to, or null. A thread
        // waiting on a loop helps only with that loop's tasks, so two threads
        // running loops at once (camera and shadow recording) do not take on
        // each other's work while their own is done.
        const void* group=nullptr;
        // Scheduled inside an UrgentScope: queued at the front.
        bool urgent=false;
        // The scheduling thread's Context(), restored while the task runs.
        const void* context=nullptr;
    };
    void Enqueue(const std::shared_ptr<State>& task)
    { if(task->urgent) m_queue.push_front(task); else m_queue.push_back(task); }
    inline static thread_local bool s_urgent=false;
    inline static thread_local const void* s_context=nullptr;
    // A parallel loop (For): one record on the caller's stack. Threads claim
    // chunks of the index range from `next`; nothing is allocated or queued
    // per chunk. Workers enter through m_loops (under m_mutex, counted in
    // `inside`), so the caller can leave once it took the loop off the list
    // and `inside` is back to zero.
    struct Loop
    {
        void (*invoke)(void*,size_t,size_t)=nullptr;
        void* body=nullptr;
        size_t count=0,chunk=1,chunks=0;
        std::atomic<size_t> next{0};
        // Workers still to wake for this loop. The caller wakes two and starts
        // on the loop itself; each worker that joins wakes two more.
        std::atomic<int> wakeBudget{0};
        std::atomic<int> inside{0};
        std::exception_ptr failure;
        const void* context=nullptr;
        // Started inside an UrgentScope (listed first, taken first).
        bool urgent=false;
    };
public:
    // Work some thread is about to wait on (the camera pass's occlusion
    // buffer): every task scheduled on this thread while the scope is open,
    // including a For's batches, goes ahead of the queued ones. Plain FIFO
    // left the build's batches behind the shadow and camera passes' loops,
    // so its waiting thread ran most of them alone (2026-12-06).
    class UrgentScope
    {
        bool m_previous;
    public:
        UrgentScope():m_previous(s_urgent) { s_urgent=true; }
        ~UrgentScope() { s_urgent=m_previous; }
        UrgentScope(const UrgentScope&)=delete;
        UrgentScope& operator=(const UrgentScope&)=delete;
    };
    // An inherited context pointer: what a thread sets in a ContextScope, the
    // tasks and loop chunks it schedules see as Context() on whichever thread
    // runs them (and so on, transitively). The renderer passes the frame being
    // recorded this way, so worker jobs of a pass read that frame's constants
    // while another thread prepares the next frame.
    static const void* Context() { return s_context; }
    class ContextScope
    {
        const void* m_previous;
    public:
        explicit ContextScope(const void* context):m_previous(s_context) { s_context=context; }
        ~ContextScope() { s_context=m_previous; }
        ContextScope(const ContextScope&)=delete;
        ContextScope& operator=(const ContextScope&)=delete;
    };
    class Handle
    {
        friend class JobScheduler;
        std::shared_ptr<State> state;
        explicit Handle(std::shared_ptr<State> value):state(std::move(value)) {}
    public:
        Handle()=default;
        bool Valid() const { return bool(state); }
    };
    struct Statistics
    {
        uint64_t workerNs=0,callerNs=0,waitNs=0,jobs=0,workerTasks=0;
        uint64_t queueNs=0,dependencyNs=0,pending=0,peakPending=0;
        unsigned workers=0;
    };
private:
    std::mutex m_mutex;
    std::condition_variable m_ready,m_done,m_loopDone;
    std::deque<std::shared_ptr<State>> m_queue;
    // Loops with chunks left to claim, urgent ones first (under m_mutex).
    std::vector<Loop*> m_loops;
    std::vector<std::thread> m_workers;
    bool m_stop=false;
    std::atomic<bool> m_parallelFor{true};
    inline static thread_local JobScheduler* s_worker=nullptr;
    inline static thread_local JobScheduler* s_executing=nullptr;
    uint64_t m_pending=0;
    std::atomic<uint64_t> m_workerNs{0},m_callerNs{0},m_waitNs{0},m_jobs{0},m_workerTasks{0};
    std::atomic<uint64_t> m_queueNs{0},m_dependencyNs{0},m_peakPending{0};
    static uint64_t Ns(Clock::duration value)
    { return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(value).count()); }
    void Run(const std::shared_ptr<State>& task,bool worker);
    void WakeFor(Loop& loop);
    void RunLoop(Loop& loop,bool worker);
    // The loop a free worker joins (under m_mutex): an urgent one first,
    // otherwise the open loop with the fewest workers inside, so loops that
    // run at once share the workers. Taking the first listed loop sent every
    // worker woken for the update's loops (beside the recording, todo.md B2a)
    // into the recording's longer loops, and the update ran its own alone.
    // ENGINE_JOB_LOOP_FAIR=0: the first listed loop (A/B).
    Loop* OpenLoop() const;
    // For's loop over the workers and the calling thread, `count`, `body` and `invoke` set.
    void RunParallel(Loop& loop,size_t grain);
    static bool LoopsEnabled();
    bool CanHelp(const void* group=nullptr) const;
    bool Help(const void* group=nullptr);
public:
    static unsigned DefaultWorkerCount();
    explicit JobScheduler(unsigned workers=DefaultWorkerCount());
    JobScheduler(const JobScheduler&)=delete;
    JobScheduler& operator=(const JobScheduler&)=delete;
    ~JobScheduler();
    unsigned WorkerCount() const { return unsigned(m_workers.size()); }
    bool IsComplete(const Handle& handle);
    // Change at frame boundaries for profiling. Async Submit jobs retain worker
    // affinity; disabling parallel loops never moves background IO onto the UI.
    bool ParallelForEnabled() const { return m_parallelFor.load(); }
    void SetParallelForEnabled(bool enabled) { m_parallelFor=enabled; }
    Statistics ReadStatistics();
    Handle ScheduleImpl(std::function<void()> function,const std::vector<Handle>& dependencies,
        bool allowCaller,std::thread::id ownerThread,const void* group=nullptr);
    template<class F> Handle Schedule(F&& function,const std::vector<Handle>& dependencies={},bool allowCaller=true)
    { return ScheduleImpl(std::forward<F>(function),dependencies,allowCaller,{}); }
    // Jobs touching live scene or native physics are queued with their owner.
    // Workers may run their dependencies but never execute these callbacks.
    template<class F> Handle ScheduleOnOwner(F&& function,const std::vector<Handle>& dependencies={})
    { return ScheduleImpl(std::forward<F>(function),dependencies,true,std::this_thread::get_id()); }
    void Wait(const Handle& handle);
    template<class F> auto Submit(F&& function)
    {
        using Result=std::invoke_result_t<F>;
        auto task=std::make_shared<std::packaged_task<Result()>>(std::forward<F>(function));
        // Async producers (asset IO, for example) must not be stolen onto the
        // main thread by a cooperative render wait. Serial mode is explicit.
        auto result=task->get_future(); Schedule([task] { (*task)(); },{},false); return result;
    }
    template<class F> void For(size_t count,size_t minimumBatch,F&& function)
    {
        const size_t grain=std::max<size_t>(1,std::min<size_t>(minimumBatch,64));
        // SIZE_MAX is an explicit opt-out used by thread-affine render paths.
        if(!m_parallelFor.load() || minimumBatch==SIZE_MAX || count<grain*2 || m_workers.empty())
        {
            const auto started=Clock::now(); for(size_t i=0;i<count;++i) function(i);
            if(s_executing!=this)
            { if(s_worker==this) m_workerNs+=Ns(Clock::now()-started); else m_callerNs+=Ns(Clock::now()-started); }
            return;
        }
        Loop loop;
        loop.body=const_cast<void*>(static_cast<const void*>(&function));
        loop.invoke=[](void* body,size_t first,size_t last)
        { auto& call=*static_cast<std::remove_reference_t<F>*>(body); for(size_t i=first;i<last;++i) call(i); };
        loop.count=count; loop.context=s_context; loop.urgent=s_urgent;
        RunParallel(loop,grain);
    }
    static JobScheduler& Get() { static JobScheduler scheduler; return scheduler; }
};
}
