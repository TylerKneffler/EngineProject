#include "Core/Physics/Dynamics/BoundsTree.h"

namespace Engine::Dynamics
{
namespace
{
Aabb Joined(const Aabb& a, const Aabb& b) { Aabb result = a; result.Add(b); return result; }
}

int BoundsTree::Allocate()
{
    if (m_free == None) { m_nodes.emplace_back(); return int(m_nodes.size()) - 1; }
    const int index = m_free;
    m_free = m_nodes[index].parent;
    m_nodes[index] = {};
    return index;
}
int BoundsTree::Insert(const Aabb& box, uint32_t user)
{
    const int leaf = Allocate();
    m_nodes[leaf].box = box;
    m_nodes[leaf].user = user;
    InsertLeaf(leaf);
    return leaf;
}
void BoundsTree::Remove(int leaf)
{
    RemoveLeaf(leaf);
    m_nodes[leaf] = {};
    m_nodes[leaf].parent = m_free;
    m_free = leaf;
}
void BoundsTree::Move(int leaf, const Aabb& box)
{
    RemoveLeaf(leaf);
    m_nodes[leaf].box = box;
    InsertLeaf(leaf);
}

void BoundsTree::InsertLeaf(int leaf)
{
    m_nodes[leaf].parent = None;
    if (m_root == None) { m_root = leaf; return; }
    // Down the side that grows least.
    const Aabb box = m_nodes[leaf].box;
    int at = m_root;
    while (!m_nodes[at].Leaf())
    {
        const Node& node = m_nodes[at];
        const float joined = Joined(node.box, box).Area();
        const float here = 2.f * joined, below = 2.f * (joined - node.box.Area());
        const auto cost = [&](int child)
        {
            const Node& c = m_nodes[child];
            const float area = Joined(c.box, box).Area();
            return (c.Leaf() ? area : area - c.box.Area()) + below;
        };
        const float left = cost(node.left), right = cost(node.right);
        if (here < left && here < right) break;
        at = left <= right ? node.left : node.right;
    }
    const int parent = Allocate(), above = m_nodes[at].parent;
    m_nodes[parent].parent = above;
    m_nodes[parent].left = at;
    m_nodes[parent].right = leaf;
    m_nodes[at].parent = parent;
    m_nodes[leaf].parent = parent;
    if (above == None) m_root = parent;
    else (m_nodes[above].left == at ? m_nodes[above].left : m_nodes[above].right) = parent;
    Refit(parent);
}
void BoundsTree::RemoveLeaf(int leaf)
{
    if (leaf == m_root) { m_root = None; return; }
    const int parent = m_nodes[leaf].parent, above = m_nodes[parent].parent;
    const int sibling = m_nodes[parent].left == leaf ? m_nodes[parent].right : m_nodes[parent].left;
    m_nodes[sibling].parent = above;
    if (above == None) m_root = sibling;
    else (m_nodes[above].left == parent ? m_nodes[above].left : m_nodes[above].right) = sibling;
    m_nodes[parent] = {};
    m_nodes[parent].parent = m_free;
    m_free = parent;
    if (above != None) Refit(above);
}
void BoundsTree::Refit(int index)
{
    while (index != None)
    {
        index = Balance(index);
        Node& node = m_nodes[index];
        node.height = 1 + std::max(m_nodes[node.left].height, m_nodes[node.right].height);
        node.box = Joined(m_nodes[node.left].box, m_nodes[node.right].box);
        index = node.parent;
    }
}
int BoundsTree::Balance(int a)
{
    if (m_nodes[a].Leaf()) return a;
    const int b = m_nodes[a].left, c = m_nodes[a].right;
    const int lean = m_nodes[c].height - m_nodes[b].height;
    if (lean >= -1 && lean <= 1) return a;
    const int up = lean > 1 ? c : b;      // the higher child takes a's place
    const int stay = lean > 1 ? b : c;
    int high = m_nodes[up].left, low = m_nodes[up].right;
    if (m_nodes[high].height < m_nodes[low].height) std::swap(high, low);
    m_nodes[up].parent = m_nodes[a].parent;
    if (m_nodes[up].parent == None) m_root = up;
    else
    {
        Node& above = m_nodes[m_nodes[up].parent];
        (above.left == a ? above.left : above.right) = up;
    }
    m_nodes[up].left = a;
    m_nodes[up].right = high;
    m_nodes[a].parent = up;
    m_nodes[high].parent = up;
    m_nodes[a].left = stay;
    m_nodes[a].right = low;
    m_nodes[low].parent = a;
    m_nodes[a].height = 1 + std::max(m_nodes[stay].height, m_nodes[low].height);
    m_nodes[a].box = Joined(m_nodes[stay].box, m_nodes[low].box);
    return up;
}
}
