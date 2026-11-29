#include "Core/Scene/SceneCounters.h"


namespace Engine::Scene
{
void SceneCounters::Reset()
{
    for (auto& counter : m_counters) counter.value = 0;
    ++m_frame;
}

SceneCounter& SceneCounters::Declare(std::string_view key, std::string_view group,
    std::string_view label, CounterUnit unit)
{
    // Looked up through a reused string: a new std::string per Add was
    // ~0.4 % of the simulation thread in allocations (2026-11-28); the map
    // takes a copy only when a counter is first declared.
    static thread_local std::string lookup;
    lookup.assign(key.data(), key.size());
    if (const auto found = m_index.find(lookup); found != m_index.end())
        return m_counters[found->second];
    m_index.emplace(lookup, m_counters.size());
    m_counters.push_back({ std::string(key), std::string(group), std::string(label), unit, 0 });
    return m_counters.back();
}

void SceneCounters::Add(std::string_view key, std::string_view group,
    std::string_view label, CounterUnit unit, double value)
{
    Declare(key, group, label, unit).value += value;
}

void SceneCounters::Add(const std::vector<SceneCounter>& values)
{
    for (const auto& counter : values)
        Add(counter.key, counter.group, counter.label, counter.unit, counter.value);
}
}
