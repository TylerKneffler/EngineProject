#include "Core/Components/Terrain/Objects/SharedPrefabParts.h"

#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace Engine::Components
{
bool SharedPrefabParts::Enabled()
{
    static const bool enabled = [] {
        // On by default for running scenes (2026-11-22); =0 keeps per-layer objects.
        const char* value = std::getenv("ENGINE_SHARED_PREFAB_PARTS");
        return !(value && value[0] == '0');
    }();
    return enabled;
}

std::shared_ptr<SharedPrefabParts> SharedPrefabParts::For(Engine::Scene::Scene& scene)
{
    auto registry = std::static_pointer_cast<SharedPrefabParts>(scene.sharedPrefabParts);
    if (!registry)
    {
        registry = std::make_shared<SharedPrefabParts>();
        scene.sharedPrefabParts = registry;
    }
    return registry;
}

SharedPrefabParts::Handle SharedPrefabParts::Attach(Engine::Scene::Scene& scene,
    const Part& part, Mesh::InstanceBlock block)
{
    std::lock_guard lock(m_mutex);
    auto& entry = m_entries[part.key];
    if (part.mergeCell > 0.f) entry.mergeCell = part.mergeCell;
    auto* object = entry.objectId ? scene.FindObjectById(entry.objectId) : nullptr;
    if (!object)
    {
        // World-space blocks: the object stays at the origin, unparented.
        object = scene.AddObject("Shared prefab part: " + part.name);
        object->runtimeOnly = true;
        object->layer = part.projectLayer;
        object->enabled = false;
        object->transform.position = {0, 0, 0};
        object->transform.rotation = {0, 0, 0};
        object->transform.scale = {1, 1, 1};
        auto* mesh = object->AddComponent<Mesh>();
        if (part.configure) part.configure(*object, *mesh);
        mesh->SetInstanceBlocks(part.source, {}, part.ranges, part.maximumLod);
        entry.objectId = scene.GetObjectId(object);
        // A re-created object must get every block that is still attached.
        entry.dirty = entry.full = true;
    }
    const uint64_t id = m_nextBlock++;
    entry.blocks[id] = Block{std::move(block), false};
    auto token = std::make_shared<Token>();
    token->registry = std::static_pointer_cast<SharedPrefabParts>(scene.sharedPrefabParts);
    token->key = part.key;
    token->id = id;
    return token;
}

void SharedPrefabParts::Activate(const Handle& handle)
{
    const auto* token = static_cast<const Token*>(handle.get());
    if (!token) return;
    const auto registry = token->registry.lock();
    if (!registry) return;
    std::lock_guard lock(registry->m_mutex);
    const auto entry = registry->m_entries.find(token->key);
    if (entry == registry->m_entries.end()) return;
    const auto block = entry->second.blocks.find(token->id);
    if (block == entry->second.blocks.end() || block->second.active) return;
    block->second.active = true;
    entry->second.changed.insert(token->id);
    entry->second.dirty = true;
}

SharedPrefabParts::Token::~Token()
{
    // Only the registry is touched: the scene may be gone. The mesh keeps the
    // block's placements alive until Flush replaces its list.
    const auto owner = registry.lock();
    if (!owner) return;
    std::lock_guard lock(owner->m_mutex);
    const auto entry = owner->m_entries.find(key);
    if (entry == owner->m_entries.end()) return;
    if (entry->second.blocks.erase(id))
    {
        entry->second.changed.insert(id);
        entry->second.dirty = true;
    }
}

void SharedPrefabParts::Flush(Engine::Scene::Scene& scene)
{
    if (auto registry = std::static_pointer_cast<SharedPrefabParts>(scene.sharedPrefabParts))
        registry->Apply(scene);
}

Mesh::InstanceBlock SharedPrefabParts::MergeBlocks(const Entry& entry, const std::vector<uint64_t>& members)
{
    auto data = std::make_shared<Mesh::InstanceData>();
    Mesh::InstanceBlock result{data, glm::vec3(0.f), glm::vec3(0.f)};
    bool ids = true, first = true;
    for (const uint64_t id : members)
    {
        const auto& block = entry.blocks.at(id).block;
        const auto& source = *block.data;
        data->transforms.insert(data->transforms.end(), source.transforms.begin(), source.transforms.end());
        ids = ids && source.placementIds.size() == source.transforms.size();
        if (ids) data->placementIds.insert(data->placementIds.end(), source.placementIds.begin(), source.placementIds.end());
        data->maximumLod = std::max(data->maximumLod, source.maximumLod);
        data->traceSource = source.traceSource;
        if (source.hasLodBounds)
        {
            data->lodMinimum = data->hasLodBounds ? glm::min(data->lodMinimum, source.lodMinimum) : source.lodMinimum;
            data->lodMaximum = data->hasLodBounds ? glm::max(data->lodMaximum, source.lodMaximum) : source.lodMaximum;
            data->hasLodBounds = true;
        }
        result.minimum = first ? block.minimum : glm::min(result.minimum, block.minimum);
        result.maximum = first ? block.maximum : glm::max(result.maximum, block.maximum);
        first = false;
    }
    if (!ids) data->placementIds.clear();
    return result;
}

void SharedPrefabParts::Apply(Engine::Scene::Scene& scene)
{
    std::lock_guard lock(m_mutex);
    // ENGINE_SHARED_PARTS_LOG=1: once a second, the parts applied and their changed blocks (diagnostic).
    static const bool log = [] { const char* v = std::getenv("ENGINE_SHARED_PARTS_LOG"); return v && v[0] == '1'; }();
    static std::map<std::string, std::pair<size_t, size_t>> logged;   // key: (applies, blocks)
    static auto logStart = std::chrono::steady_clock::now();
    static size_t logFrames = 0;
    if (log)
    {
        ++logFrames;
        const auto now = std::chrono::steady_clock::now();
        if (now - logStart > std::chrono::seconds(1))
        {
            std::vector<std::pair<size_t, std::string>> top;
            size_t applies = 0, blocks = 0;
            for (const auto& [key, value] : logged)
                applies += value.first, blocks += value.second, top.push_back({value.second, key});
            std::sort(top.rbegin(), top.rend());
            std::fprintf(stderr, "[SharedParts] %zu frames: %zu part applies, %zu blocks listed, %zu entries\n",
                logFrames, applies, blocks, m_entries.size());
            for (size_t i = 0; i < top.size() && i < 8; ++i)
                std::fprintf(stderr, "  %zu blocks (%zu applies) %s\n", top[i].first, logged[top[i].second].first,
                    top[i].second.c_str());
            logged.clear();
            logFrames = 0;
            logStart = now;
        }
    }
    for (auto& [key, entry] : m_entries)
    {
        if (!entry.dirty) continue;
        entry.dirty = false;
        if (log) { auto& value = logged[key]; ++value.first; value.second += entry.changed.size(); }
        auto* object = entry.objectId ? scene.FindObjectById(entry.objectId) : nullptr;
        auto* mesh = object ? object->GetComponent<Mesh>() : nullptr;
        if (!mesh) continue;
        if (entry.full)
        {
            // Start over: every attached block is placed again.
            entry.full = false;
            entry.merged.clear();
            entry.cellOf.clear();
            entry.dirtyCells.clear();
            entry.list.clear();
            entry.slots.clear();
            entry.looseSlot.clear();
            entry.cellSlot.clear();
            entry.changed.clear();
            for (const auto& [id, block] : entry.blocks) entry.changed.insert(id);
        }
        for (const uint64_t id : entry.changed)
        {
            // Take the block out of where it was...
            if (const auto loose = entry.looseSlot.find(id); loose != entry.looseSlot.end())
            {
                const size_t index = loose->second;
                entry.looseSlot.erase(loose);
                RemoveSlot(entry, index);
            }
            if (const auto member = entry.cellOf.find(id); member != entry.cellOf.end())
            {
                auto& members = entry.merged[member->second].members;
                if (const auto at = std::lower_bound(members.begin(), members.end(), id);
                    at != members.end() && *at == id)
                    members.erase(at);
                entry.dirtyCells.insert(member->second);
                entry.cellOf.erase(member);
            }
            // ...and place it again while it is attached and active.
            const auto found = entry.blocks.find(id);
            if (found == entry.blocks.end() || !found->second.active) continue;
            const auto& block = found->second.block;
            if (entry.mergeCell > 0.f && block.data && block.data->transforms.size() <= MergeLimit)
            {
                const glm::vec3 centre = (block.minimum + block.maximum) * .5f;
                const Cell cell{int(std::floor(centre.x / entry.mergeCell)), int(std::floor(centre.z / entry.mergeCell))};
                auto& members = entry.merged[cell].members;
                members.insert(std::lower_bound(members.begin(), members.end(), id), id);
                entry.cellOf[id] = cell;
                entry.dirtyCells.insert(cell);
            }
            else
            {
                entry.looseSlot[id] = entry.list.size();
                AddSlot(entry, block, Slot{false, id, {}});
            }
        }
        entry.changed.clear();
        // Cells whose members changed: merged again (one member: its own block).
        for (const Cell& cell : entry.dirtyCells)
        {
            if (const auto slot = entry.cellSlot.find(cell); slot != entry.cellSlot.end())
            {
                const size_t index = slot->second;
                entry.cellSlot.erase(slot);
                RemoveSlot(entry, index);
            }
            const auto merged = entry.merged.find(cell);
            if (merged == entry.merged.end()) continue;
            if (merged->second.members.empty())
            {
                entry.merged.erase(merged);
                continue;
            }
            const auto& members = merged->second.members;
            merged->second.block = members.size() == 1 ? entry.blocks.at(members.front()).block
                                                       : MergeBlocks(entry, members);
            entry.cellSlot[cell] = entry.list.size();
            AddSlot(entry, merged->second.block, Slot{true, 0, cell});
        }
        entry.dirtyCells.clear();
        // An emptied part stays (disabled) for the next cell that needs it.
        object->enabled = !entry.list.empty();
        mesh->SetInstanceBlocks(entry.list);
    }
}

void SharedPrefabParts::AddSlot(Entry& entry, const Mesh::InstanceBlock& block, const Slot& slot)
{
    entry.list.push_back(block);
    entry.slots.push_back(slot);
}

void SharedPrefabParts::RemoveSlot(Entry& entry, size_t index)
{
    // The last slot moves into the gap (the order does not matter to the renderer).
    const size_t last = entry.list.size() - 1;
    if (index != last)
    {
        entry.list[index] = std::move(entry.list[last]);
        entry.slots[index] = entry.slots[last];
        const Slot& moved = entry.slots[index];
        if (moved.cell) entry.cellSlot[moved.at] = index;
        else entry.looseSlot[moved.id] = index;
    }
    entry.list.pop_back();
    entry.slots.pop_back();
}

SharedPrefabParts::Statistics SharedPrefabParts::GetStatistics() const
{
    std::lock_guard lock(m_mutex);
    Statistics statistics;
    for (const auto& [key, entry] : m_entries)
    {
        if (entry.blocks.empty()) continue;
        ++statistics.objects;
        statistics.blocks += entry.blocks.size();
        for (const auto& [id, block] : entry.blocks)
            if (block.block.data) statistics.placements += block.block.data->transforms.size();
    }
    return statistics;
}
}
