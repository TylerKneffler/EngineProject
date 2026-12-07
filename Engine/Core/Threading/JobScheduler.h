#pragma once
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <stdexcept>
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
    void Run(const std::shared_ptr<State>& task,bool worker)
    {
        const auto started=Clock::now(); m_queueNs+=Ns(started-task->ready);
        auto* previous=s_executing; s_executing=this;
        const void* previousContext=std::exchange(s_context,task->context);
        std::exception_ptr failure;
        try { if(task->dependencyError) std::rethrow_exception(task->dependencyError); task->function(); }
        catch(...) { failure=std::current_exception(); }
        s_context=previousContext;
        s_executing=previous;
        if(worker) ++m_workerTasks;
        if(previous!=this)
        { if(worker) m_workerNs+=Ns(Clock::now()-started); else m_callerNs+=Ns(Clock::now()-started); }
        size_t readied=0;
        {
            std::lock_guard lock(m_mutex);
            task->error=failure; task->complete=true; task->function={};
            for(auto& next:task->dependents)
            {
                if(failure && !next->dependencyError) next->dependencyError=failure;
                if(--next->pending==0)
                { next->ready=Clock::now(); m_dependencyNs+=Ns(next->ready-next->submitted); Enqueue(next); ++readied; }
            }
            task->dependents.clear();
            if(failure) task->promise.set_exception(failure); else task->promise.set_value();
            --m_pending;
        }
        while(readied--) m_ready.notify_one();
        m_done.notify_all();
    }
    void WakeFor(Loop& loop)
    {
        for(int woken=0;woken<2;)
        {
            int budget=loop.wakeBudget.load(std::memory_order_relaxed);
            if(budget<=0) return;
            if(loop.wakeBudget.compare_exchange_weak(budget,budget-1)) { m_ready.notify_one(); ++woken; }
        }
    }
    void RunLoop(Loop& loop,bool worker)
    {
        if(loop.next.load(std::memory_order_relaxed)>=loop.chunks) return;
        WakeFor(loop);
        const auto started=Clock::now();
        auto* previous=s_executing; s_executing=this;
        const void* previousContext=std::exchange(s_context,loop.context);
        for(;;)
        {
            const size_t chunk=loop.next.fetch_add(1,std::memory_order_relaxed);
            if(chunk>=loop.chunks) break;
            const size_t first=chunk*loop.chunk;
            try { loop.invoke(loop.body,first,std::min(loop.count,first+loop.chunk)); }
            catch(...) { std::lock_guard lock(m_mutex); if(!loop.failure) loop.failure=std::current_exception(); }
        }
        s_context=previousContext;
        s_executing=previous;
        if(worker) ++m_workerTasks;
        if(previous!=this)
        { if(worker) m_workerNs+=Ns(Clock::now()-started); else m_callerNs+=Ns(Clock::now()-started); }
    }
    // The loop a free worker joins (under m_mutex): an urgent one first,
    // otherwise the open loop with the fewest workers inside, so loops that
    // run at once share the workers. Taking the first listed loop sent every
    // worker woken for the update's loops (beside the recording, todo.md B2a)
    // into the recording's longer loops, and the update ran its own alone.
    // ENGINE_JOB_LOOP_FAIR=0: the first listed loop (A/B).
    Loop* OpenLoop() const
    {
        static const bool fair=[] { const char* v=std::getenv("ENGINE_JOB_LOOP_FAIR"); return !(v && v[0]=='0'); }();
        Loop* best=nullptr;
        for(Loop* loop:m_loops)
        {
            if(loop->next.load(std::memory_order_relaxed)>=loop->chunks) continue;
            if(!fair || loop->urgent) return loop;
            if(!best || loop->inside.load(std::memory_order_relaxed)<best->inside.load(std::memory_order_relaxed))
                best=loop;
        }
        return best;
    }
    static bool LoopsEnabled()
    {
        // ENGINE_JOB_LOOPS=0: loops as one queued task per batch (A/B).
        static const bool enabled=[] { const char* value=std::getenv("ENGINE_JOB_LOOPS"); return !(value && value[0]=='0'); }();
        return enabled;
    }
    bool CanHelp(const void* group=nullptr) const
    {
        return std::any_of(m_queue.begin(),m_queue.end(),[&](const auto& task) {
            return (!group || task->group==group) && (task->ownerThread==std::thread::id{} ||
                task->ownerThread==std::this_thread::get_id()) &&
                (task->allowCaller || s_worker==this || m_workers.empty());
        });
    }
    bool Help(const void* group=nullptr)
    {
        std::shared_ptr<State> task;
        { std::lock_guard lock(m_mutex);
          auto eligible=std::find_if(m_queue.begin(),m_queue.end(),[&](const auto& entry) {
              return (!group || entry->group==group) && (entry->ownerThread==std::thread::id{} ||
                  entry->ownerThread==std::this_thread::get_id()) &&
                  (entry->allowCaller || s_worker==this || m_workers.empty());
          });
          if(eligible==m_queue.end()) return false;
          task=std::move(*eligible); m_queue.erase(eligible); }
        Run(task,s_worker==this); return true;
    }
public:
    static unsigned DefaultWorkerCount()
    {
#if defined(_MSC_VER)
        char* environmentValue = nullptr;
        size_t environmentLength = 0;
        const errno_t environmentResult = _dupenv_s(&environmentValue,
            &environmentLength, "ENGINE_WORKER_COUNT");
        if(environmentResult == 0 && environmentValue)
        {
            char* end = nullptr;
            const auto count = std::strtoul(environmentValue, &end, 10);
            const bool valid = end != environmentValue && !*end && count <= 128;
            std::free(environmentValue);
            if(valid) return unsigned(count);
        }
#else
        if(const char* text=std::getenv("ENGINE_WORKER_COUNT"))
        {
            char* end=nullptr; const auto count=std::strtoul(text,&end,10);
            if(end!=text && !*end && count<=128) return unsigned(count);
        }
#endif
        const unsigned hardware=std::thread::hardware_concurrency();
        return hardware>2 ? hardware-2:1;
    }
    explicit JobScheduler(unsigned workers=DefaultWorkerCount())
    {
        try { for(unsigned index=0;index<workers;++index) m_workers.emplace_back([this] {
            s_worker=this;
            for(;;)
            {
                std::shared_ptr<State> task;
                Loop* loop=nullptr;
                {
                    std::unique_lock lock(m_mutex);
                    // No idle spin before sleeping. Every worker spinning (200 and
                    // 500 us) took the Midtown frame 19.0 -> 21.1 / 22.4 ms, and
                    // with at most 3 or 6 spinning at once (300 us) it was still
                    // 0-0.3 / 0.5 ms slower (2026-12-06): busy cores take clock
                    // from the simulation thread on this machine.
                    for(;;)
                    {
                        // Urgent tasks, then loops (a thread is waiting on each),
                        // then the other tasks in order.
                        auto eligible=std::find_if(m_queue.begin(),m_queue.end(),
                            [](const auto& queued) { return queued->ownerThread==std::thread::id{}; });
                        const bool urgentTask=eligible!=m_queue.end() && (*eligible)->urgent;
                        if(!urgentTask && (loop=OpenLoop())) { loop->inside.fetch_add(1); break; }
                        if(eligible!=m_queue.end()) { task=std::move(*eligible); m_queue.erase(eligible); break; }
                        if(m_stop) return;
                        m_ready.wait(lock);
                    }
                }
                if(loop)
                {
                    RunLoop(*loop,true);
                    // The loop record may be gone once `inside` reaches zero.
                    if(loop->inside.fetch_sub(1)==1) { std::lock_guard lock(m_mutex); m_loopDone.notify_all(); }
                    continue;
                }
                Run(task,true);
            }
        }); }
        catch(...)
        {
            { std::lock_guard lock(m_mutex); m_stop=true; }
            m_ready.notify_all(); for(auto& worker:m_workers) worker.join();
            throw;
        }
    }
    JobScheduler(const JobScheduler&)=delete;
    JobScheduler& operator=(const JobScheduler&)=delete;
    ~JobScheduler()
    {
        // Stop producers before destruction; finish the submitted graph first.
        for(;;)
        {
            { std::lock_guard lock(m_mutex); if(!m_pending) { m_stop=true; break; } }
            if(!Help()) { std::unique_lock lock(m_mutex); m_done.wait(lock,[&] { return !m_pending || CanHelp(); }); }
        }
        m_ready.notify_all(); for(auto& worker:m_workers) worker.join();
    }
    unsigned WorkerCount() const { return unsigned(m_workers.size()); }
    bool IsComplete(const Handle& handle)
    {
        if(!handle.state) return true;
        if(handle.state->owner!=this)
            throw std::invalid_argument("Job handle belongs to another scheduler");
        std::lock_guard lock(m_mutex);
        return handle.state->complete;
    }
    // Change at frame boundaries for profiling. Async Submit jobs retain worker
    // affinity; disabling parallel loops never moves background IO onto the UI.
    bool ParallelForEnabled() const { return m_parallelFor.load(); }
    void SetParallelForEnabled(bool enabled) { m_parallelFor=enabled; }
    Statistics ReadStatistics()
    {
        std::lock_guard lock(m_mutex);
        return {m_workerNs.load(),m_callerNs.load(),m_waitNs.load(),m_jobs.load(),m_workerTasks.load(),
            m_queueNs.load(),m_dependencyNs.load(),m_pending,m_peakPending.load(),WorkerCount()};
    }
    template<class F> Handle ScheduleImpl(F&& function,const std::vector<Handle>& dependencies,
        bool allowCaller,std::thread::id ownerThread,const void* group=nullptr)
    {
        auto task=std::make_shared<State>(); task->function=std::forward<F>(function); task->owner=this;
        task->group=group; task->urgent=s_urgent; task->context=s_context;
        task->allowCaller=allowCaller; task->ownerThread=ownerThread;
        {
            std::lock_guard lock(m_mutex);
            if(m_stop) throw std::runtime_error("Job scheduler is stopping");
            for(const auto& dependency:dependencies)
                if(dependency.state && dependency.state->owner!=this)
                    throw std::invalid_argument("Job dependencies must use the same scheduler");
            for(const auto& dependency:dependencies) if(dependency.state)
            {
                if(dependency.state->complete)
                { if(dependency.state->error) task->dependencyError=dependency.state->error; }
                else { ++task->pending; dependency.state->dependents.push_back(task); }
            }
            ++m_jobs; ++m_pending; m_peakPending=std::max(m_peakPending.load(),m_pending);
            if(!task->pending) { task->ready=Clock::now(); Enqueue(task); }
        }
        m_ready.notify_one(); Handle result(task);
        if(m_workers.empty()) { try { Wait(result); } catch(...) {} }
        return result;
    }
    template<class F> Handle Schedule(F&& function,const std::vector<Handle>& dependencies={},bool allowCaller=true)
    { return ScheduleImpl(std::forward<F>(function),dependencies,allowCaller,{}); }
    // Jobs touching live scene or native physics are queued with their owner.
    // Workers may run their dependencies but never execute these callbacks.
    template<class F> Handle ScheduleOnOwner(F&& function,const std::vector<Handle>& dependencies={})
    { return ScheduleImpl(std::forward<F>(function),dependencies,true,std::this_thread::get_id()); }
    void Wait(const Handle& handle)
    {
        if(!handle.state) return;
        if(handle.state->owner!=this) throw std::invalid_argument("Job handle belongs to another scheduler");
        const void* group=handle.state->group;
        while(handle.state->completion.wait_for(std::chrono::seconds(0))!=std::future_status::ready)
        {
            if(!Help(group))
            {
                const auto started=Clock::now();
                std::unique_lock lock(m_mutex); m_done.wait(lock,[&] { return handle.state->complete || CanHelp(group); });
                m_waitNs+=Ns(Clock::now()-started);
            }
        }
        handle.state->completion.get();
    }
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
        if(LoopsEnabled())
        {
            // Chunks are claimed as threads arrive, so they are smaller than a
            // thread's share: a worker that wakes late still finds work, and the
            // caller is not left with whole batches of sleeping workers.
            const size_t threads=std::min<size_t>(m_workers.size()+1,(count+grain-1)/grain);
            Loop loop;
            loop.body=const_cast<void*>(static_cast<const void*>(&function));
            loop.invoke=[](void* body,size_t first,size_t last)
            { auto& call=*static_cast<std::remove_reference_t<F>*>(body); for(size_t i=first;i<last;++i) call(i); };
            loop.count=count; loop.context=s_context; loop.urgent=s_urgent;
            loop.chunk=std::max(grain,(count+threads*4-1)/(threads*4));
            loop.chunks=(count+loop.chunk-1)/loop.chunk;
            loop.wakeBudget=int(std::min<size_t>(loop.chunks-1,m_workers.size()));
            {
                std::lock_guard lock(m_mutex);
                if(m_stop) throw std::runtime_error("Job scheduler is stopping");
                if(s_urgent) m_loops.insert(m_loops.begin(),&loop); else m_loops.push_back(&loop);
                m_jobs+=loop.chunks;
            }
            RunLoop(loop,s_worker==this);
            { std::lock_guard lock(m_mutex); m_loops.erase(std::find(m_loops.begin(),m_loops.end(),&loop)); }
            // Workers inside are finishing their last chunk: a short spin, then sleep.
            for(int spin=0;spin<2000 && loop.inside.load(std::memory_order_acquire);++spin) std::this_thread::yield();
            if(loop.inside.load(std::memory_order_acquire))
            {
                const auto started=Clock::now();
                std::unique_lock lock(m_mutex); m_loopDone.wait(lock,[&] { return loop.inside.load()==0; });
                m_waitNs+=Ns(Clock::now()-started);
            }
            if(loop.failure) std::rethrow_exception(loop.failure);
            return;
        }
        const size_t batches=std::min<size_t>(m_workers.size()+1,(count+grain-1)/grain);
        std::vector<Handle> handles; handles.reserve(batches);
        std::exception_ptr failure;
        try { for(size_t batch=0;batch<batches;++batch)
            handles.push_back(ScheduleImpl([&,first=count*batch/batches,last=count*(batch+1)/batches] {
                for(size_t i=first;i<last;++i) function(i);
            },{},true,{},&handles)); }
        catch(...) { failure=std::current_exception(); }
        // Join every capture even if one batch fails. Cooperative waits allow
        // nested parallel loops to progress without exhausting the worker pool.
        for(const auto& handle:handles) try { Wait(handle); } catch(...) { if(!failure) failure=std::current_exception(); }
        if(failure) std::rethrow_exception(failure);
    }
    static JobScheduler& Get() { static JobScheduler scheduler; return scheduler; }
};
}
