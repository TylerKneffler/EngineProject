#include "Core/Components/Terrain/Objects/SharedPrefabParts.h"

#include "Core/Components/Camera/Camera.h"
#include "Core/Rendering/Lod/ScreenCoverage.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace Engine::Components
{
bool SharedPrefabParts::NearListingEnabled()
{
    // ENGINE_SHARED_PARTS_NEAR=0: every cell listed, merged per mergeCell as before (A/B).
    static const bool enabled = [] {
        const char* value = std::getenv("ENGINE_SHARED_PARTS_NEAR");
        return !(value && value[0] == '0');
    }();
    // Without fair-visibility LOD the renderer scales cull distances by quality, detail
    // budget and zoom, which the listing does not know: list everything then.
    return enabled && Engine::Rendering::FairVisibilityLod();
}

bool SharedPrefabParts::Entry::Near() const
{
    return nearCell > 0.f && nearReach > 0.f && NearListingEnabled();
}

namespace
{
using NearCellKey = std::pair<int, int>;
NearCellKey NearCellOf(const Mesh::InstanceTransform& transform, float cell)
{
    return {int(std::floor(transform.rows[0].w / cell)), int(std::floor(transform.rows[2].w / cell))};
}
// A placement's world box from its source's local box (as MeshInstanceBatchBuilder bounds a batch).
void PlacementBox(const Mesh::InstanceTransform& transform, const glm::vec3& localMinimum,
    const glm::vec3& localMaximum, glm::vec3& minimum, glm::vec3& maximum)
{
    const glm::vec3 center = (localMinimum + localMaximum) * .5f, extents = (localMaximum - localMinimum) * .5f;
    for (int row = 0; row < 3; ++row)
    {
        const glm::vec4& r = transform.rows[row];
        const float c = r.x * center.x + r.y * center.y + r.z * center.z + r.w;
        const float e = std::abs(r.x) * extents.x + std::abs(r.y) * extents.y + std::abs(r.z) * extents.z;
        minimum[row] = c - e;
        maximum[row] = c + e;
    }
}
float BoxDistance(const glm::vec3& eye, const glm::vec3& minimum, const glm::vec3& maximum)
{
    return glm::length(glm::max(glm::max(minimum - eye, eye - maximum), glm::vec3(0.f)));
}
}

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
        // It never moves (placements are in its blocks): static, so frame
        // preparation tests its cached item on the workers even in frames
        // whose transform hierarchy was not prepared (todo.md C2).
        object->isStatic = true;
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
    // Near listing: a changed cell size, reach or margin places every block again.
    const float nearCell = part.nearReach > 0.f ? std::max(part.nearCell, 0.f) : 0.f;
    const float nearReach = nearCell > 0.f ? part.nearReach : 0.f;
    const float nearMargin = std::max(part.nearMargin, 1.f);
    if (nearCell != entry.nearCell || nearReach != entry.nearReach || nearMargin != entry.nearMargin)
    {
        entry.nearCell = nearCell;
        entry.nearReach = nearReach;
        entry.nearMargin = nearMargin;
        if (!entry.blocks.empty()) entry.dirty = entry.full = true;
    }
    if (part.source && part.source->HasBounds())
        entry.sourceRadius = std::max(entry.sourceRadius, glm::length(glm::max(
            glm::abs(part.source->GetBoundsMin()), glm::abs(part.source->GetBoundsMax()))));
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
        data->placementLayers.insert(data->placementLayers.end(), source.placementLayers.begin(), source.placementLayers.end());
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

void SharedPrefabParts::PlaceNear(Entry& entry, uint64_t id, const Mesh::InstanceBlock& block)
{
    const auto& data = *block.data;
    const float size = entry.nearCell;
    auto& cells = entry.nearOf[id];
    cells.clear();
    for (const auto& transform : data.transforms)
    {
        const Cell cell = NearCellOf(transform, size);
        glm::vec3 minimum, maximum;
        if (data.hasLodBounds) PlacementBox(transform, data.lodMinimum, data.lodMaximum, minimum, maximum);
        else
        {
            // No local box: the source's reach times the placement's norm around its origin.
            float squares = 0.f;
            for (int row = 0; row < 3; ++row)
                squares += glm::dot(glm::vec3(transform.rows[row]), glm::vec3(transform.rows[row]));
            const glm::vec3 origin(transform.rows[0].w, transform.rows[1].w, transform.rows[2].w);
            const float radius = entry.sourceRadius > 0.f ? entry.sourceRadius * std::sqrt(squares)
                : glm::length(block.maximum - block.minimum);
            minimum = origin - glm::vec3(radius);
            maximum = origin + glm::vec3(radius);
        }
        auto& square = entry.nearCells[cell];
        square.minimum = square.hasBox ? glm::min(square.minimum, minimum) : minimum;
        square.maximum = square.hasBox ? glm::max(square.maximum, maximum) : maximum;
        square.hasBox = true;
        entry.nearSpill = std::max({entry.nearSpill, cell.first * size - square.minimum.x,
            square.maximum.x - (cell.first + 1) * size, cell.second * size - square.minimum.z,
            square.maximum.z - (cell.second + 1) * size});
        if (std::find(cells.begin(), cells.end(), cell) != cells.end()) continue;
        cells.push_back(cell);
        auto& members = square.members;
        if (const auto at = std::lower_bound(members.begin(), members.end(), id); at == members.end() || *at != id)
            members.insert(at, id);
        square.built = false;
        square.block = {};
        entry.nearDirty.insert(cell);
    }
}

Mesh::InstanceBlock SharedPrefabParts::MergeNearCell(const Entry& entry, const Cell& cell, Entry::NearCell& square)
{
    auto data = std::make_shared<Mesh::InstanceData>();
    Mesh::InstanceBlock result{data, glm::vec3(0.f), glm::vec3(0.f)};
    bool ids = true, first = true;
    const float size = entry.nearCell;
    for (const uint64_t id : square.members)
    {
        const auto found = entry.blocks.find(id);
        if (found == entry.blocks.end() || !found->second.block.data) continue;
        const auto& block = found->second.block;
        const auto& source = *block.data;
        const bool sourceIds = source.placementIds.size() == source.transforms.size();
        ids = ids && sourceIds;
        data->maximumLod = std::max(data->maximumLod, source.maximumLod);
        data->traceSource = source.traceSource;
        if (source.hasLodBounds)
        {
            data->lodMinimum = data->hasLodBounds ? glm::min(data->lodMinimum, source.lodMinimum) : source.lodMinimum;
            data->lodMaximum = data->hasLodBounds ? glm::max(data->lodMaximum, source.lodMaximum) : source.lodMaximum;
            data->hasLodBounds = true;
        }
        for (size_t i = 0; i < source.transforms.size(); ++i)
        {
            const auto& transform = source.transforms[i];
            if (NearCellOf(transform, size) != cell) continue;
            data->transforms.push_back(transform);
            if (ids) data->placementIds.push_back(source.placementIds[i]);
            if (i < source.placementLayers.size()) data->placementLayers.push_back(source.placementLayers[i]);
            glm::vec3 minimum = block.minimum, maximum = block.maximum;
            if (source.hasLodBounds) PlacementBox(transform, source.lodMinimum, source.lodMaximum, minimum, maximum);
            result.minimum = first ? minimum : glm::min(result.minimum, minimum);
            result.maximum = first ? maximum : glm::max(result.maximum, maximum);
            first = false;
        }
    }
    if (!ids) data->placementIds.clear();
    if (!first)
    {
        // The exact box now (a removed member's placements no longer count).
        square.minimum = result.minimum;
        square.maximum = result.maximum;
        square.hasBox = true;
    }
    square.block = result;
    square.built = true;
    return result;
}

bool SharedPrefabParts::ListNear(Entry& entry, const glm::vec3* eye)
{
    bool changed = false;
    const float listReach = entry.nearReach + entry.nearMargin;           // listed within
    const float keepReach = entry.nearReach + 2.f * entry.nearMargin;     // dropped beyond
    const auto distance = [&](const Entry::NearCell& square) {
        return eye && square.hasBox ? BoxDistance(*eye, square.minimum, square.maximum) : 0.f;
    };
    const auto list = [&](const Cell& cell, Entry::NearCell& square) {
        if (square.members.empty()) return;
        const auto block = square.built ? square.block : MergeNearCell(entry, cell, square);
        if (!block.data || block.data->transforms.empty()) return;
        entry.cellSlot[cell] = entry.list.size();
        AddSlot(entry, block, Slot{true, 0, cell});
        square.listed = true;
        changed = true;
    };
    // Cells whose members changed: emptied ones go, listed ones are merged again.
    for (const Cell& cell : entry.nearDirty)
    {
        const auto found = entry.nearCells.find(cell);
        if (found == entry.nearCells.end()) continue;
        auto& square = found->second;
        if (square.listed)
        {
            const auto slot = entry.cellSlot.find(cell);
            if (square.members.empty())
            {
                if (slot != entry.cellSlot.end())
                {
                    const size_t index = slot->second;
                    entry.cellSlot.erase(slot);
                    RemoveSlot(entry, index);
                }
                square.listed = false;
                changed = true;
            }
            else if (slot != entry.cellSlot.end())
            {
                const auto block = MergeNearCell(entry, cell, square);
                entry.list[slot->second] = block;
                changed = true;
            }
        }
        if (square.members.empty()) { entry.nearCells.erase(found); continue; }
        if (!square.listed && distance(square) <= listReach) list(cell, square);
    }
    entry.nearDirty.clear();
    const bool evaluate = !eye || !entry.nearEvaluated ||
        glm::distance(*eye, entry.nearEye) > entry.nearMargin * .5f;
    if (!evaluate) return changed;
    if (!eye)
    {
        for (auto& [cell, square] : entry.nearCells)
            if (!square.listed) list(cell, square);
    }
    else
    {
        // Listed cells now past the keep distance leave the list...
        for (auto it = entry.cellSlot.begin(); it != entry.cellSlot.end(); )
        {
            const auto square = entry.nearCells.find(it->first);
            if (square != entry.nearCells.end() && distance(square->second) <= keepReach) { ++it; continue; }
            const size_t index = it->second;
            if (square != entry.nearCells.end()) square->second.listed = false;
            it = entry.cellSlot.erase(it);
            RemoveSlot(entry, index);
            changed = true;
        }
        // ...and cells within reach join it (only the squares around the camera are looked up).
        const float size = entry.nearCell;
        const float radius = listReach + entry.nearSpill;
        const int x0 = int(std::floor((eye->x - radius) / size)), x1 = int(std::floor((eye->x + radius) / size));
        const int z0 = int(std::floor((eye->z - radius) / size)), z1 = int(std::floor((eye->z + radius) / size));
        if (int64_t(x1 - x0 + 1) * int64_t(z1 - z0 + 1) > int64_t(entry.nearCells.size()))
        {
            for (auto& [cell, square] : entry.nearCells)
                if (!square.listed && distance(square) <= listReach) list(cell, square);
        }
        else
            for (int z = z0; z <= z1; ++z)
                for (int x = x0; x <= x1; ++x)
                {
                    const auto found = entry.nearCells.find({x, z});
                    if (found != entry.nearCells.end() && !found->second.listed && distance(found->second) <= listReach)
                        list(found->first, found->second);
                }
        entry.nearEye = *eye;
    }
    entry.nearEvaluated = true;
    return changed;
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
            size_t nearCells = 0, nearListed = 0, nearPlacements = 0, listed = 0;
            for (const auto& [entryKey, entry] : m_entries)
            {
                listed += entry.list.size();
                nearCells += entry.nearCells.size();
                for (const auto& [cell, square] : entry.nearCells)
                    if (square.listed)
                    {
                        ++nearListed;
                        if (square.block.data) nearPlacements += square.block.data->transforms.size();
                    }
            }
            std::fprintf(stderr, "[SharedParts] %zu frames: %zu part applies, %zu blocks listed, %zu entries; "
                "%zu blocks in lists, near cells %zu listed of %zu (%zu placements)\n",
                logFrames, applies, blocks, m_entries.size(), listed, nearListed, nearCells, nearPlacements);
            for (size_t i = 0; i < top.size() && i < 8; ++i)
                std::fprintf(stderr, "  %zu blocks (%zu applies) %s\n", top[i].first, logged[top[i].second].first,
                    top[i].second.c_str());
            logged.clear();
            logFrames = 0;
            logStart = now;
        }
    }
    // Near listing follows the game camera (none: every near cell listed); in Edit mode the
    // scene view camera (a component may share parts there too).
    glm::vec3 eyeValue(0.f);
    const glm::vec3* eye = nullptr;
    if (!scene.HasStarted())
    {
        eyeValue = glm::vec3(scene.editorCamera.transform.GetWorldPositionD());
        eye = &eyeValue;
    }
    else if (auto* camera = scene.FindGameCamera(); camera && camera->Owner)
    {
        eyeValue = glm::vec3(camera->GetWorldPose().eye);
        eye = &eyeValue;
    }
    for (auto& [key, entry] : m_entries)
    {
        const bool nearListing = entry.Near();
        // A near-listed part whose camera moved half its margin lists again.
        const bool moved = nearListing && (!entry.nearEvaluated ||
            (eye && glm::distance(*eye, entry.nearEye) > entry.nearMargin * .5f));
        if (!entry.dirty && !moved) continue;
        const bool wasDirty = entry.dirty;
        entry.dirty = false;
        if (log && wasDirty) { auto& value = logged[key]; ++value.first; value.second += entry.changed.size(); }
        auto* object = entry.objectId ? scene.FindObjectById(entry.objectId) : nullptr;
        auto* mesh = object ? object->GetComponent<Mesh>() : nullptr;
        if (!mesh) continue;
        const bool wasFull = entry.full;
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
            entry.nearCells.clear();
            entry.nearOf.clear();
            entry.nearDirty.clear();
            entry.nearSpill = 0.f;
            entry.nearEvaluated = false;
            for (const auto& [id, block] : entry.blocks) entry.changed.insert(id);
        }
        if (nearListing)
        {
            bool listChanged = wasFull;   // the list was emptied
            for (const uint64_t id : entry.changed)
            {
                if (const auto loose = entry.looseSlot.find(id); loose != entry.looseSlot.end())
                {
                    const size_t index = loose->second;
                    entry.looseSlot.erase(loose);
                    RemoveSlot(entry, index);
                    listChanged = true;
                }
                if (const auto cells = entry.nearOf.find(id); cells != entry.nearOf.end())
                {
                    for (const Cell& cell : cells->second)
                        if (const auto found = entry.nearCells.find(cell); found != entry.nearCells.end())
                        {
                            auto& members = found->second.members;
                            if (const auto at = std::lower_bound(members.begin(), members.end(), id);
                                at != members.end() && *at == id)
                                members.erase(at);
                            found->second.built = false;
                            found->second.block = {};
                            entry.nearDirty.insert(cell);
                        }
                    entry.nearOf.erase(cells);
                }
                const auto found = entry.blocks.find(id);
                if (found == entry.blocks.end() || !found->second.active) continue;
                const auto& block = found->second.block;
                if (block.data && !block.data->transforms.empty()) PlaceNear(entry, id, block);
            }
            entry.changed.clear();
            listChanged = ListNear(entry, eye) || listChanged;
            if (listChanged)
            {
                object->enabled = !entry.list.empty();
                mesh->SetInstanceBlocks(entry.list);
            }
            continue;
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
        statistics.nearCells += entry.nearCells.size();
        for (const auto& [cell, square] : entry.nearCells)
            if (square.listed)
            {
                ++statistics.nearListed;
                if (square.block.data) statistics.nearListedPlacements += square.block.data->transforms.size();
            }
    }
    return statistics;
}
}
