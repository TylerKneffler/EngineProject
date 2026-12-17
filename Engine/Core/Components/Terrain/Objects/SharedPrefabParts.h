#pragma once

#include "Core/Components/Mesh/Mesh.h"

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace Engine::Scene { class Scene; }
namespace Engine::Core { class Object; }

namespace Engine::Components
{
// Shared prefab parts (.md/todo.md "Next" 1): one scene object per distinct
// prefab part configuration (source geometry, material, level, shadow role and
// mesh settings) for the whole scene, instead of one per part per streamed
// layer. Layers attach their placements as world-space blocks (Mesh instance
// blocks); the renderer culls blocks on the CPU and placements on the GPU, so
// cost follows distinct parts, and streaming a cell edits block lists without
// creating objects.
//
// Attach runs on the scene thread inside prefab preparation and creates the
// part's object the first time. A block draws once activated (when its layer
// has finished that asset, as the per-layer objects were enabled). Releasing
// the handle only queues the detach; Flush, once per frame on the scene thread,
// applies every change, so a handle may outlive the scene safely.
// On by default in running scenes; ENGINE_SHARED_PREFAB_PARTS=0 turns it off.
// While editing only the terrain's near and far blocks share parts (copies of
// the cells' placements, which picking maps back by InstanceData::
// placementLayers); other layers keep their own objects for gizmos.
class SharedPrefabParts
{
public:
    struct Part
    {
        std::string key, name;
        int projectLayer = 0;
        std::shared_ptr<Mesh> source;
        std::vector<Mesh::InstanceRange> ranges;
        int maximumLod = 0;
        // Sets the new object's mesh fields and adds its material.
        std::function<void(Engine::Core::Object&, Mesh&)> configure;
        // Metres (0: off): small blocks (MergeLimit placements or fewer) are merged per XZ cell of this size, so a part made of
        // thousands of tiny blocks (a road kit's furniture, one per road)
        // costs each pass a few hundred block tests instead of thousands.
        float mergeCell = 0.f;
        // Near listing (.md/city_notes.md "Hierarchical far city (C5)", stage 1). Metres (0: off):
        // with a reach (the part's cull distance), every placement goes into a merged block per
        // XZ cell of this size by its own position, and only cells within reach + nearMargin of
        // the game camera are in the mesh's block list (dropped past reach + 2 * nearMargin).
        // Placements past their cull distance are then neither block-tested nor sent to the GPU
        // cull. Replaces mergeCell for the part. ENGINE_SHARED_PARTS_NEAR=0: off (A/B).
        float nearCell = 0.f, nearReach = 0.f, nearMargin = 32.f;
    };
    static constexpr size_t MergeLimit = 64;
    // Near listing in effect (ENGINE_SHARED_PARTS_NEAR, and fair-visibility LOD, so cull
    // distances are world distances the listing can match).
    static bool NearListingEnabled();
    using Handle = std::shared_ptr<void>;

    static bool Enabled();
    static std::shared_ptr<SharedPrefabParts> For(Engine::Scene::Scene& scene);
    Handle Attach(Engine::Scene::Scene& scene, const Part& part, Mesh::InstanceBlock block);
    static void Activate(const Handle& handle);
    static void Flush(Engine::Scene::Scene& scene);

    // nearCells / nearListed: near-listed parts' cells and those in their block lists;
    // nearListedPlacements: the placements those listed cells hold.
    struct Statistics { size_t objects = 0, blocks = 0, placements = 0, nearCells = 0, nearListed = 0, nearListedPlacements = 0; };
    Statistics GetStatistics() const;

private:
    struct Block { Mesh::InstanceBlock block; bool active = false; };
    using Cell = std::pair<int, int>;
    // A cell's merged block and the blocks it was made from (sorted ids): kept
    // while the members stay the same, so the renderer keeps its placement records.
    struct Merged { std::vector<uint64_t> members; Mesh::InstanceBlock block; };
    // Who holds a slot of the mesh's block list: a loose block or a merged cell.
    struct Slot { bool cell = false; uint64_t id = 0; Cell at{}; };
    // Changes are applied incrementally: attaching, activating or detaching a
    // block records its id, and Apply moves only those blocks (and re-merges
    // only the cells they touch), so a part with thousands of blocks (a road
    // kit's cars across the city) costs its changes, not its size, per frame.
    struct Entry
    {
        uint64_t objectId = 0;
        std::map<uint64_t, Block> blocks;
        std::set<uint64_t> changed;     // blocks to place again at the next Apply
        bool dirty = false;
        bool full = false;              // the object was (re-)created: list every block
        float mergeCell = 0.f;
        std::map<Cell, Merged> merged;
        std::unordered_map<uint64_t, Cell> cellOf;   // merged block -> its cell
        std::set<Cell> dirtyCells;
        // The mesh's block list, who holds each slot, and the slot of each holder.
        std::vector<Mesh::InstanceBlock> list;
        std::vector<Slot> slots;
        std::unordered_map<uint64_t, size_t> looseSlot;
        std::map<Cell, size_t> cellSlot;
        // Near listing (Part::nearCell): cells by placement position. A cell's merged block is
        // built when it is first listed and dropped when a member changes; listed cells hold a
        // cell slot (cellSlot) as merged cells do.
        struct NearCell
        {
            std::vector<uint64_t> members;           // sorted ids of blocks with placements here
            glm::vec3 minimum{0.f}, maximum{0.f};    // its placements' world boxes (may only grow until rebuilt)
            bool hasBox = false, built = false, listed = false;
            Mesh::InstanceBlock block;
        };
        float nearCell = 0.f, nearReach = 0.f, nearMargin = 32.f;
        float sourceRadius = 0.f;                    // the source's farthest local extent
        float nearSpill = 0.f;                       // how far any cell's box reaches past its square
        std::map<Cell, NearCell> nearCells;
        std::unordered_map<uint64_t, std::vector<Cell>> nearOf;   // block -> cells it has placements in
        std::set<Cell> nearDirty;
        glm::vec3 nearEye{0.f};
        bool nearEvaluated = false;
        bool Near() const;
    };
    static void AddSlot(Entry& entry, const Mesh::InstanceBlock& block, const Slot& slot);
    static void RemoveSlot(Entry& entry, size_t index);
    static Mesh::InstanceBlock MergeBlocks(const Entry& entry, const std::vector<uint64_t>& members);
    // Near listing: a block's placements into their cells, a cell's merged block, and the
    // listing around the camera (eye null: no game camera, every cell listed). True when the
    // entry's block list changed.
    static void PlaceNear(Entry& entry, uint64_t id, const Mesh::InstanceBlock& block);
    static Mesh::InstanceBlock MergeNearCell(const Entry& entry, const Cell& cell, Entry::NearCell& nearCell);
    static bool ListNear(Entry& entry, const glm::vec3* eye);
    struct Token
    {
        std::weak_ptr<SharedPrefabParts> registry;
        std::string key;
        uint64_t id = 0;
        ~Token();
    };
    void Apply(Engine::Scene::Scene& scene);

    mutable std::mutex m_mutex;
    std::map<std::string, Entry> m_entries;
    uint64_t m_nextBlock = 1;
};
}
