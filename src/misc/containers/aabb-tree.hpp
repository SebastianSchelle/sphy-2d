#ifndef AABB_TREE_HPP
#define AABB_TREE_HPP

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <glm/glm.hpp>
#include <limits>
#include <optional>
#include <std-inc.hpp>
#include <type_traits>
#include <vector>

namespace con
{

// =====================
// Basic math
// =====================

inline glm::vec2 minVec(const glm::vec2& a, const glm::vec2& b)
{
    return glm::vec2(a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y);
}
inline glm::vec2 maxVec(const glm::vec2& a, const glm::vec2& b)
{
    return glm::vec2(a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y);
}

// =====================
// AABB
// =====================
struct AABB
{
    glm::vec2 lower;
    glm::vec2 upper;

    float perimeter() const
    {
        float wx = upper.x - lower.x;
        float wy = upper.y - lower.y;
        return 2.0f * (wx + wy);
    }

    bool overlaps(const AABB& other) const
    {
        if (upper.x < other.lower.x || lower.x > other.upper.x)
            return false;
        if (upper.y < other.lower.y || lower.y > other.upper.y)
            return false;
        return true;
    }

    static AABB combine(const AABB& a, const AABB& b)
    {
        return {minVec(a.lower, b.lower), maxVec(a.upper, b.upper)};
    }

    /** Covers the movement of this box with vel for the given time */
    AABB sweep(const glm::vec2& vel, float time) const
    {
        return combine(*this, move(vel * time));
    }

    void fatten(float margin)
    {
        lower.x -= margin;
        lower.y -= margin;
        upper.x += margin;
        upper.y += margin;
    }

    bool contains(const AABB& other) const
    {
        if (other.lower.x < lower.x || other.upper.x > upper.x)
            return false;
        if (other.lower.y < lower.y || other.upper.y > upper.y)
            return false;
        return true;
    }

    bool containsPoint(const vec2& point) const
    {
        if (upper.x < point.x || lower.x > point.x)
            return false;
        if (upper.y < point.y || lower.y > point.y)
            return false;
        return true;
    }

    static AABB move(const AABB& aabb, vec2 trans)
    {
        return AABB{.lower = aabb.lower + trans, .upper = aabb.upper + trans};
    }

    AABB move(vec2 trans) const
    {
        return AABB{.lower = lower + trans, .upper = upper + trans};
    }
    vec2 center() const
    {
        return vec2((lower.x + upper.x) / 2.0f, (lower.y + upper.y) / 2.0f);
    }

    /**
     * First time in [0, tMax] at which a and b touch, if b moves with relVel
     * relative to a.
     */
    static std::optional<float> timeToOverlap(const AABB& a,
                                              const AABB& b,
                                              const vec2& relVel,
                                              float tMax)
    {
        float tEnter = 0.0f;
        float tExit = tMax;
        for (int i = 0; i < 2; ++i)
        {
            // Overlap on this axis: distLo <= relVel * t <= distHi
            const float distLo = a.lower[i] - b.upper[i];
            const float distHi = a.upper[i] - b.lower[i];
            if (std::abs(relVel[i]) < 1e-6f)
            {
                if (distLo > 0.0f || distHi < 0.0f)
                {
                    return std::nullopt;
                }
                continue;
            }
            const float t1 = distLo / relVel[i];
            const float t2 = distHi / relVel[i];
            tEnter = std::max(tEnter, std::min(t1, t2));
            tExit = std::min(tExit, std::max(t1, t2));
        }
        if (tEnter > tExit)
        {
            return std::nullopt;
        }
        return tEnter;
    }
};


// =====================
// Dynamic Tree
// =====================
template <typename T> class DynamicAABBTree
{
    struct Node
    {
        AABB box;
        int parent = -1;
        int left = -1;
        int right = -1;
        int height = 0;
        T id;  // user data

        bool isLeaf() const
        {
            return left == -1;
        }
    };

  public:
    DynamicAABBTree()
    {
        nodes.reserve(1024);
        allocateNode();  // root placeholder
    }

    int createProxy(AABB box, const T& id)
    {
        box.fatten(fatMargin);
        int node = allocateNode();
        nodes[node].box = box;
        nodes[node].id = id;
        nodes[node].height = 0;

        insertLeaf(node);
        return node;
    }

    int createProxyNoFat(const AABB& box, const T& id)
    {
        int node = allocateNode();
        nodes[node].box = box;
        nodes[node].id = id;
        nodes[node].height = 0;

        insertLeaf(node);
        return node;
    }

    void destroyProxy(int node)
    {
        if (node <= 0 || node >= (int)nodes.size())
        {
            return;
        }
        removeLeaf(node);
        freeNode(node);
    }

    void moveProxy(int node, AABB newBox)
    {
        if (node <= 0 || node >= (int)nodes.size())
        {
            return;
        }
        if (nodes[node].box.contains(newBox))
        {
            return;
        }
        newBox.fatten(fatMargin);
        removeLeaf(node);
        nodes[node].box = newBox;
        insertLeaf(node);
    }

    void moveProxyNoFat(int node, const AABB& newBox)
    {
        if (node <= 0 || node >= (int)nodes.size())
        {
            return;
        }
        if (nodes[node].box.contains(newBox))
        {
            return;
        }
        removeLeaf(node);
        nodes[node].box = newBox;
        insertLeaf(node);
    }

    /**
     * Calls cb(const T&) for every proxy which overlaps box. cb is allowed to
     * create, move and destroy proxies, the result is from before the query.
     */
    template <typename Callback>
    void query(const AABB& box, Callback&& cb) const
    {
        queryIf([&box](const AABB& node) { return node.overlaps(box); }, cb);
    }

    /** See query */
    template <typename Callback>
    void queryPoint(const vec2& point, Callback&& cb) const
    {
        queryIf([&point](const AABB& node)
                { return node.containsPoint(point); },
                cb);
    }

    /** Like query, but visits inner nodes too: cb(const AABB&, bool isLeaf) */
    template <typename Callback>
    void visitNodes(const AABB& box, Callback cb) const
    {
        if (root == -1)
            return;

        std::vector<int> stack{root};
        while (!stack.empty())
        {
            const Node& node = nodes[stack.back()];
            stack.pop_back();

            if (!node.box.overlaps(box))
                continue;

            cb(node.box, node.isLeaf());
            if (!node.isLeaf())
            {
                stack.push_back(node.left);
                stack.push_back(node.right);
            }
        }
    }

  private:
    /** Does not allocate for the usual number of elements */
    template <typename E, size_t N> class InlineStack
    {
      public:
        void push(const E& element)
        {
            if (count < N)
            {
                std::memcpy(at(count), &element, sizeof(E));
            }
            else
            {
                overflow.push_back(element);
            }
            ++count;
        }
        E pop()
        {
            --count;
            if (count < N)
            {
                return *at(count);
            }
            const E element = overflow.back();
            overflow.pop_back();
            return element;
        }
        const E& operator[](size_t i) const
        {
            return i < N ? *at(i) : overflow[i - N];
        }
        size_t size() const
        {
            return count;
        }

      private:
        static_assert(std::is_trivially_copyable_v<E>);
        E* at(size_t i)
        {
            return reinterpret_cast<E*>(local) + i;
        }
        const E* at(size_t i) const
        {
            return reinterpret_cast<const E*>(local) + i;
        }

        // Not initialized, a query usually only needs a few of them
        alignas(E) std::byte local[N * sizeof(E)];
        std::vector<E> overflow;
        size_t count = 0;
    };

    template <typename Overlaps, typename Callback>
    void queryIf(const Overlaps& overlaps, Callback& cb) const
    {
        if (root == -1 || !overlaps(nodes[root].box))
            return;

        InlineStack<int, 64> stack;
        InlineStack<T, 64> found;
        stack.push(root);
        while (stack.size() > 0)
        {
            const Node& node = nodes[stack.pop()];
            if (node.isLeaf())
            {
                found.push(node.id);
                continue;
            }
            if (overlaps(nodes[node.left].box))
            {
                stack.push(node.left);
            }
            if (overlaps(nodes[node.right].box))
            {
                stack.push(node.right);
            }
        }
        // Only now, the callback may change the tree
        for (size_t i = 0; i < found.size(); ++i)
        {
            cb(found[i]);
        }
    }

    std::vector<Node> nodes;
    int root = -1;
    int freeList = -1;
    const float fatMargin = 10.0f;

    int allocateNode()
    {
        if (freeList != -1)
        {
            int n = freeList;
            freeList = nodes[n].parent;
            nodes[n] = Node{};
            return n;
        }
        nodes.push_back(Node{});
        return (int)nodes.size() - 1;
    }

    void freeNode(int n)
    {
        nodes[n].parent = freeList;
        freeList = n;
    }

    void insertLeaf(int leaf)
    {
        if (root == -1)
        {
            root = leaf;
            nodes[root].parent = -1;
            return;
        }

        int index = root;
        AABB leafBox = nodes[leaf].box;

        while (!nodes[index].isLeaf())
        {
            int left = nodes[index].left;
            int right = nodes[index].right;

            float area = nodes[index].box.perimeter();
            AABB combined = AABB::combine(nodes[index].box, leafBox);
            float cost = 2.0f * combined.perimeter();

            float inheritanceCost = 2.0f * (combined.perimeter() - area);

            float costLeft;
            if (nodes[left].isLeaf())
            {
                AABB a = AABB::combine(leafBox, nodes[left].box);
                costLeft = a.perimeter() + inheritanceCost;
            }
            else
            {
                AABB a = AABB::combine(leafBox, nodes[left].box);
                float oldArea = nodes[left].box.perimeter();
                float newArea = a.perimeter();
                costLeft = (newArea - oldArea) + inheritanceCost;
            }

            float costRight;
            if (nodes[right].isLeaf())
            {
                AABB a = AABB::combine(leafBox, nodes[right].box);
                costRight = a.perimeter() + inheritanceCost;
            }
            else
            {
                AABB a = AABB::combine(leafBox, nodes[right].box);
                float oldArea = nodes[right].box.perimeter();
                float newArea = a.perimeter();
                costRight = (newArea - oldArea) + inheritanceCost;
            }

            if (cost < costLeft && cost < costRight)
                break;

            index = (costLeft < costRight) ? left : right;
        }

        int sibling = index;

        int oldParent = nodes[sibling].parent;
        int newParent = allocateNode();
        nodes[newParent].parent = oldParent;
        nodes[newParent].box = AABB::combine(leafBox, nodes[sibling].box);
        nodes[newParent].height = nodes[sibling].height + 1;
        nodes[newParent].left = sibling;
        nodes[newParent].right = leaf;

        nodes[sibling].parent = newParent;
        nodes[leaf].parent = newParent;

        if (oldParent == -1)
        {
            root = newParent;
        }
        else
        {
            if (nodes[oldParent].left == sibling)
                nodes[oldParent].left = newParent;
            else
                nodes[oldParent].right = newParent;
        }

        fixUpwards(newParent);
    }

    void removeLeaf(int leaf)
    {
        if (leaf == root)
        {
            root = -1;
            return;
        }

        int parent = nodes[leaf].parent;
        int grandParent = nodes[parent].parent;
        int sibling = (nodes[parent].left == leaf) ? nodes[parent].right
                                                   : nodes[parent].left;

        if (grandParent != -1)
        {
            if (nodes[grandParent].left == parent)
                nodes[grandParent].left = sibling;
            else
                nodes[grandParent].right = sibling;

            nodes[sibling].parent = grandParent;
            freeNode(parent);

            fixUpwards(grandParent);
        }
        else
        {
            root = sibling;
            nodes[sibling].parent = -1;
            freeNode(parent);
        }
    }

    void fixUpwards(int index)
    {
        while (index != -1)
        {
            if (index <= 0 || index >= (int)nodes.size()
                || nodes[index].isLeaf())
            {
                break;
            }
            index = balance(index);
            if (index <= 0 || index >= (int)nodes.size()
                || nodes[index].isLeaf())
            {
                break;
            }

            int left = nodes[index].left;
            int right = nodes[index].right;

            nodes[index].height =
                1 + std::max(nodes[left].height, nodes[right].height);
            nodes[index].box = AABB::combine(nodes[left].box, nodes[right].box);

            index = nodes[index].parent;
        }
    }

    int balance(int iA)
    {
        Node& A = nodes[iA];
        if (A.isLeaf() || A.height < 2)
            return iA;

        int iB = A.left;
        int iC = A.right;
        Node& B = nodes[iB];
        Node& C = nodes[iC];

        int balance = C.height - B.height;

        if (balance > 1)
        {
            int iF = C.left;
            int iG = C.right;
            Node& F = nodes[iF];
            Node& G = nodes[iG];

            C.left = iA;
            C.parent = A.parent;
            A.parent = iC;

            if (C.parent != -1)
            {
                if (nodes[C.parent].left == iA)
                    nodes[C.parent].left = iC;
                else
                    nodes[C.parent].right = iC;
            }
            else
                root = iC;

            if (F.height > G.height)
            {
                C.right = iF;
                A.right = iG;
                G.parent = iA;
            }
            else
            {
                C.right = iG;
                A.right = iF;
                F.parent = iA;
            }

            A.box = AABB::combine(nodes[A.left].box, nodes[A.right].box);
            C.box = AABB::combine(A.box, nodes[C.right].box);

            A.height =
                1 + std::max(nodes[A.left].height, nodes[A.right].height);
            C.height = 1 + std::max(A.height, nodes[C.right].height);

            return iC;
        }

        if (balance < -1)
        {
            int iD = B.left;
            int iE = B.right;
            Node& D = nodes[iD];
            Node& E = nodes[iE];

            B.left = iA;
            B.parent = A.parent;
            A.parent = iB;

            if (B.parent != -1)
            {
                if (nodes[B.parent].left == iA)
                    nodes[B.parent].left = iB;
                else
                    nodes[B.parent].right = iB;
            }
            else
                root = iB;

            if (D.height > E.height)
            {
                B.right = iD;
                A.left = iE;
                E.parent = iA;
            }
            else
            {
                B.right = iE;
                A.left = iD;
                D.parent = iA;
            }

            A.box = AABB::combine(nodes[A.left].box, nodes[A.right].box);
            B.box = AABB::combine(A.box, nodes[B.right].box);

            A.height =
                1 + std::max(nodes[A.left].height, nodes[A.right].height);
            B.height = 1 + std::max(A.height, nodes[B.right].height);

            return iB;
        }

        return iA;
    }
};

#define SER_AABB                                                               \
    SOBJ(o.lower);                                                             \
    SOBJ(o.upper);
EXT_SER(AABB, SER_AABB)
EXT_DES(AABB, SER_AABB)

}  // namespace con

#endif