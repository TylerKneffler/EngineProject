#include "Core/Threading/ComponentUpdateScheduler.h"
#include "Core/Threading/JobScheduler.h"
#include <algorithm>
#include <stdexcept>
#include <string_view>
#include <typeindex>
#include <unordered_map>

namespace Engine::Threading
{

void ComponentUpdateScheduler::Run(const std::vector<Node>& nodes)
{
    const size_t count = nodes.size();
    if (count == 0) return;
    for (const auto& node : nodes)
        if (!node.component)
            throw std::invalid_argument("Component update node is null");
    // Conflicting access keeps the former serial order. Per shared name, a
    // reader waits for the last writer before it, and a writer for that writer
    // and every reader since: each conflicting pair stays ordered through that
    // chain, in time linear in the declarations (pairwise tests were quadratic:
    // 4000 sprite animations spent ~60 ms a frame here). Explicit prerequisites
    // can also point to a later node in the segment.
    std::vector<std::vector<size_t>> dependencies(count);
    struct NameState { size_t writer = SIZE_MAX; std::vector<size_t> readers; };
    std::unordered_map<std::string_view, NameState> names;
    std::unordered_map<std::type_index, std::vector<size_t>> byType;
    for (size_t current = 0; current < count; ++current)
    {
        const auto& access = nodes[current].access;
        auto& own = dependencies[current];
        for (const auto& name : access.reads)
        {
            auto& state = names[name];
            if (state.writer != SIZE_MAX) own.push_back(state.writer);
        }
        for (const auto& name : access.writes)
        {
            auto& state = names[name];
            if (state.writer != SIZE_MAX) own.push_back(state.writer);
            own.insert(own.end(), state.readers.begin(), state.readers.end());
        }
        for (const auto& name : access.reads)
        {
            auto& state = names[name];
            // A node that also writes the name is its writer, not a reader.
            if (std::find(access.writes.begin(), access.writes.end(), name) == access.writes.end())
                state.readers.push_back(current);
        }
        for (const auto& name : access.writes)
        {
            auto& state = names[name];
            state.writer = current;
            state.readers.clear();
        }
        byType[std::type_index(typeid(*nodes[current].component))].push_back(current);
    }
    for (size_t current = 0; current < count; ++current)
    {
        auto& own = dependencies[current];
        for (const auto& type : nodes[current].access.after)
            if (const auto found = byType.find(type); found != byType.end())
                for (size_t other : found->second)
                    if (other != current) own.push_back(other);
        std::sort(own.begin(), own.end());
        own.erase(std::unique(own.begin(), own.end()), own.end());
    }

    // Validate the whole graph before dispatching any updates.
    std::vector<size_t> order;
    std::vector<unsigned char> state(count, 0);
    const auto visit = [&](const auto& self, size_t index) -> void
    {
        if (state[index] == 2) return;
        if (state[index] == 1)
            throw std::logic_error("Component update dependency cycle");
        state[index] = 1;
        for (size_t dependency : dependencies[index]) self(self, dependency);
        state[index] = 2;
        order.push_back(index);
    };
    for (size_t index = 0; index < count; ++index) visit(visit, index);

    // Nodes that wait for nothing and that nothing waits for run in chunks,
    // not a job each (scheduling thousands of tiny jobs cost more than them).
    std::vector<unsigned char> needed(count, 0);
    for (size_t index = 0; index < count; ++index)
        for (size_t dependency : dependencies[index]) needed[dependency] = 1;
    std::vector<size_t> loose;
    for (size_t index : order)
        if (dependencies[index].empty() && !needed[index]) loose.push_back(index);

    auto& scheduler = JobScheduler::Get();
    std::vector<JobScheduler::Handle> handles(count);
    std::vector<JobScheduler::Handle> chunkHandles;
    std::exception_ptr failure;
    try
    {
        constexpr size_t kChunk = 64;
        for (size_t first = 0; first < loose.size(); first += kChunk)
        {
            const size_t last = std::min(loose.size(), first + kChunk);
            chunkHandles.push_back(scheduler.Schedule(
                [&nodes, &loose, first, last] {
                    for (size_t i = first; i < last; ++i) nodes[loose[i]].component->Update();
                }, {}, false));
        }
        for (size_t index : order)
        {
            if (dependencies[index].empty() && !needed[index]) continue;
            std::vector<JobScheduler::Handle> prior;
            prior.reserve(dependencies[index].size());
            for (size_t dependency : dependencies[index])
                prior.push_back(handles[dependency]);
            handles[index] = scheduler.Schedule(
                [component = nodes[index].component] { component->Update(); },
                prior, false);
        }
    }
    catch (...) { failure = std::current_exception(); }
    // All captured component pointers must be released before the scene can
    // mutate again, even if scheduling or one update failed.
    for (const auto& handle : chunkHandles)
        try { scheduler.Wait(handle); }
        catch (...) { if (!failure) failure = std::current_exception(); }
    for (const auto& handle : handles)
        try { scheduler.Wait(handle); }
        catch (...) { if (!failure) failure = std::current_exception(); }
    if (failure) std::rethrow_exception(failure);
    for (const auto& node : nodes)
        node.component->PublishUpdateOnOwner();
}
}
