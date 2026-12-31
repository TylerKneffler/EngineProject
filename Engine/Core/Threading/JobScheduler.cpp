#include "Core/Threading/JobScheduler.h"

#include <cstdlib>
#include <stdexcept>

namespace Engine::Threading
{
void JobScheduler::Run(const std::shared_ptr<State>& task,bool worker)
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

void JobScheduler::WakeFor(Loop& loop)
{
    for(int woken=0;woken<2;)
    {
        int budget=loop.wakeBudget.load(std::memory_order_relaxed);
        if(budget<=0) return;
        if(loop.wakeBudget.compare_exchange_weak(budget,budget-1)) { m_ready.notify_one(); ++woken; }
    }
}

void JobScheduler::RunLoop(Loop& loop,bool worker)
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

JobScheduler::Loop* JobScheduler::OpenLoop() const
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

bool JobScheduler::LoopsEnabled()
{
    // ENGINE_JOB_LOOPS=0: loops as one queued task per batch (A/B).
    static const bool enabled=[] { const char* value=std::getenv("ENGINE_JOB_LOOPS"); return !(value && value[0]=='0'); }();
    return enabled;
}

bool JobScheduler::CanHelp(const void* group) const
{
    return std::any_of(m_queue.begin(),m_queue.end(),[&](const auto& task) {
        return (!group || task->group==group) && (task->ownerThread==std::thread::id{} ||
            task->ownerThread==std::this_thread::get_id()) &&
            (task->allowCaller || s_worker==this || m_workers.empty());
    });
}

bool JobScheduler::Help(const void* group)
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

unsigned JobScheduler::DefaultWorkerCount()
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
#ifdef __EMSCRIPTEN__
    // Threads come from a pool of fixed size there (CMakeLists.txt, PTHREAD_POOL_SIZE).
    return hardware>2 ? std::min(hardware-2,6u):1;
#else
    return hardware>2 ? hardware-2:1;
#endif
}

JobScheduler::JobScheduler(unsigned workers)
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

JobScheduler::~JobScheduler()
{
    // Stop producers before destruction; finish the submitted graph first.
    for(;;)
    {
        { std::lock_guard lock(m_mutex); if(!m_pending) { m_stop=true; break; } }
        if(!Help()) { std::unique_lock lock(m_mutex); m_done.wait(lock,[&] { return !m_pending || CanHelp(); }); }
    }
    m_ready.notify_all(); for(auto& worker:m_workers) worker.join();
}

bool JobScheduler::IsComplete(const Handle& handle)
{
    if(!handle.state) return true;
    if(handle.state->owner!=this)
        throw std::invalid_argument("Job handle belongs to another scheduler");
    std::lock_guard lock(m_mutex);
    return handle.state->complete;
}

JobScheduler::Statistics JobScheduler::ReadStatistics()
{
    std::lock_guard lock(m_mutex);
    return {m_workerNs.load(),m_callerNs.load(),m_waitNs.load(),m_jobs.load(),m_workerTasks.load(),
        m_queueNs.load(),m_dependencyNs.load(),m_pending,m_peakPending.load(),WorkerCount()};
}

JobScheduler::Handle JobScheduler::ScheduleImpl(std::function<void()> function,
    const std::vector<Handle>& dependencies,bool allowCaller,std::thread::id ownerThread,const void* group)
{
    auto task=std::make_shared<State>(); task->function=std::move(function); task->owner=this;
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

void JobScheduler::Wait(const Handle& handle)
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

void JobScheduler::RunParallel(Loop& loop,size_t grain)
{
    const size_t count=loop.count;
    if(LoopsEnabled())
    {
        // Chunks are claimed as threads arrive, so they are smaller than a
        // thread's share: a worker that wakes late still finds work, and the
        // caller is not left with whole batches of sleeping workers.
        const size_t threads=std::min<size_t>(m_workers.size()+1,(count+grain-1)/grain);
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
        handles.push_back(ScheduleImpl([&loop,first=count*batch/batches,last=count*(batch+1)/batches] {
            loop.invoke(loop.body,first,last);
        },{},true,{},&handles)); }
    catch(...) { failure=std::current_exception(); }
    // Join every capture even if one batch fails. Cooperative waits allow
    // nested parallel loops to progress without exhausting the worker pool.
    for(const auto& handle:handles) try { Wait(handle); } catch(...) { if(!failure) failure=std::current_exception(); }
    if(failure) std::rethrow_exception(failure);
}
}
