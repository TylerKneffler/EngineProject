#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <tuple>
#include <map>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Engine::Graphics { class IGraphicsTexture; }
namespace Engine::Rendering
{
// Identities only: preparation never dereferences graphics or component objects.
using DrawBatchKey=std::tuple<const void*,const void*,const void*,
    std::array<const Graphics::IGraphicsTexture*,30>,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,bool,int,
    std::vector<std::pair<uint32_t,uint32_t>>,std::array<const void*,3>,const void*>;
class DrawBatchPreparation
{
public:
    struct Input { DrawBatchKey key; uint32_t slot=0,index=0; };
    struct Group { std::vector<uint32_t> members; };
    struct Result { std::vector<Group> groups; bool reused=false; uint64_t reusedKeys=0; double buildMs=0; };
    // Single owner, or one worker while the owner does independent work. Join
    // before reusing/destroying the cache or dereferencing result draw indexes.
    Result Prepare(std::vector<Input> input,bool allowReuse=true);
    // Retained input (80 fps plan 2.6): the caller rewrites Staging() in place
    // each view (its keys keep their capacity) and says whether any entry, or
    // the count, changed. Unchanged staging returns the last groups without
    // comparing keys. Same threading rule as Prepare: the owner does not touch
    // Staging() while a worker runs PrepareStaged.
    std::vector<Input>& Staging() noexcept { return m_staging; }
    Result PrepareStaged(std::size_t count,bool changed);
    std::size_t CachedSlotCount() const noexcept { return m_cachedSlots.size(); }
private:
    Result Build(const std::vector<Input>& input,std::size_t count,bool allowReuse);
    std::vector<Input> m_staging;
    // Staging() matches the input the last groups were built from.
    bool m_stagingBuilt=false;
    struct Compatibility { DrawBatchKey key; uint32_t references=0; };
    // Per slot (object index): its compatibility identity (UINT32_MAX none)
    // and the build that last saw it; the slots holding an identity.
    std::vector<uint32_t> m_slotIdentity;
    std::vector<uint64_t> m_slotStamp;
    std::vector<uint32_t> m_cachedSlots;
    // Per identity: the build that last grouped it, and its group there.
    std::vector<uint64_t> m_identityStamp;
    std::vector<uint32_t> m_identityGroup;
    uint64_t m_stamp=0;
    std::map<DrawBatchKey,uint32_t> m_lookup;
    std::vector<Compatibility> m_compatibility;
    std::vector<uint32_t> m_free;
    // Store identities and draw indices, never pointers to live draw data.
    std::vector<std::pair<uint32_t,uint32_t>> m_lastOrder;
    std::vector<Group> m_lastGroups;
    bool m_hasLastGroups=false;
};
}
