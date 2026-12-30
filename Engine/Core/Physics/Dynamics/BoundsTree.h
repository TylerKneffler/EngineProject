#pragma once

#include "Core/Physics/Dynamics/DynamicsMath.h"
#include <vector>

namespace Engine::Dynamics
{
// A balanced binary tree of boxes that can be added, moved and removed at
// any time. Queries only read and may run on many threads.
class BoundsTree
{
public:
    static constexpr int None = -1;
    int Insert(const Aabb& box, uint32_t user);
    void Remove(int leaf);
    void Move(int leaf, const Aabb& box);
    const Aabb& Box(int leaf) const { return m_nodes[leaf].box; }

    template <class F> void Query(const Aabb& box, F&& visit) const
    {
        Walk([&](const Aabb& node) { return node.Overlaps(box); }, visit);
    }
    template <class F> void QuerySegment(const Vec3& from, const Vec3& delta, float grow, F&& visit) const
    {
        const Vec3 inverse = SafeInverse(delta);
        Walk([&](const Aabb& node) { return SegmentHitsBox(from, inverse, 1.f, node.Grown(grow)); }, visit);
    }

private:
    struct Node
    {
        Aabb box;
        int parent = None, left = None, right = None;   // parent: next free node when unused
        int height = 0;
        uint32_t user = 0;
        bool Leaf() const { return left == None; }
    };
    template <class Test, class F> void Walk(Test&& test, F&& visit) const
    {
        if (m_root == None) return;
        int stack[128];
        int size = 0;
        stack[size++] = m_root;
        while (size)
        {
            const Node& node = m_nodes[stack[--size]];
            if (!test(node.box)) continue;
            if (node.Leaf()) visit(node.user);
            else { stack[size++] = node.right; stack[size++] = node.left; }
        }
    }
    int Allocate();
    void InsertLeaf(int leaf);
    void RemoveLeaf(int leaf);
    void Refit(int index);
    int Balance(int index);
    std::vector<Node> m_nodes;
    int m_root = None, m_free = None;
};
}
