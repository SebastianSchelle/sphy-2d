#include "coll-sweep.hpp"
#include "debug-draw.hpp"
#include <gtest/gtest.h>
#include <random>

using con::AABB;

static const ecs::SweepParams PARAMS{
    .cone = 50.0f, .overlap = 1.0f, .minStep = 0.1f, .timeHorizon = 5.0f};

static AABB box(vec2 center, float halfSize)
{
    return {.lower = center - vec2(halfSize), .upper = center + vec2(halfSize)};
}

static bool sweepFinds(const ecs::SweepBoxes& sweep, const AABB& other)
{
    for (int i = 0; i < sweep.count; ++i)
    {
        if (sweep.boxes[i].overlaps(other))
        {
            return true;
        }
    }
    return false;
}

TEST(TimeToOverlap, Basics)
{
    const AABB a = box({0, 0}, 1);
    EXPECT_FLOAT_EQ(*AABB::timeToOverlap(a, box({1, 1}, 1), {0, 0}, 5), 0);
    EXPECT_FLOAT_EQ(*AABB::timeToOverlap(a, box({12, 0}, 1), {-5, 0}, 5), 2);
    EXPECT_FALSE(AABB::timeToOverlap(a, box({12, 0}, 1), {5, 0}, 5));
    EXPECT_FALSE(AABB::timeToOverlap(a, box({12, 0}, 1), {-1, 0}, 5));
    EXPECT_FALSE(AABB::timeToOverlap(a, box({12, 9}, 1), {-5, 0}, 5));
    // Passes through completely between two fixed steps of 0.1 s
    EXPECT_TRUE(AABB::timeToOverlap(a, box({150, 0}, 1), {-2000, 0}, 5));
}

// Whatever hits the ship and is not faster than the cone must be found
TEST(Sweep, FindsAllCollisionsUpToConeSpeed)
{
    std::mt19937 gen(1);
    std::uniform_real_distribution<float> uni(0.0f, 1.0f);
    auto dir = [&]()
    {
        const float a = uni(gen) * 6.2831853f;
        return vec2(std::cos(a), std::sin(a));
    };
    int collisions = 0;
    for (int i = 0; i < 200000; ++i)
    {
        const vec2 vel = dir() * uni(gen) * uni(gen) * 1000.0f;
        const vec2 velOther = dir() * uni(gen) * PARAMS.cone;
        const AABB self = box({0, 0}, 2.0f + 50.0f * uni(gen));
        // Placed around the path to get a useful number of collisions
        const vec2 pos = vel * uni(gen) * PARAMS.timeHorizon
                         + dir() * uni(gen) * 300.0f;
        const AABB other = box(pos, 2.0f + 50.0f * uni(gen));
        const auto sweep = ecs::calculateSweep(self, vel, PARAMS);
        ASSERT_GT(sweep.count, 0);
        ASSERT_LE(sweep.count, ecs::kMaxSweepBoxes);
        if (AABB::timeToOverlap(
                self, other, velOther - vel, PARAMS.timeHorizon * 0.9999f))
        {
            ++collisions;
            ASSERT_TRUE(sweepFinds(sweep, other)) << "case " << i;
        }
    }
    EXPECT_GT(collisions, 10000);
}

TEST(AabbTree, CreateProxyKeepsArgument)
{
    con::DynamicAABBTree<int> tree;
    AABB a = box({0, 0}, 1);
    tree.createProxy(a, 1);
    EXPECT_EQ(a.lower, vec2(-1, -1));
}

TEST(AabbTree, VisitNodesMatchesQuery)
{
    con::DynamicAABBTree<int> tree;
    std::mt19937 gen(2);
    std::uniform_real_distribution<float> pos(-1000.0f, 1000.0f);
    for (int i = 0; i < 1000; ++i)
    {
        tree.createProxy(box({pos(gen), pos(gen)}, 5), i);
    }
    const AABB area = box({100, 50}, 300);
    int queried = 0;
    int leaves = 0;
    int nodes = 0;
    tree.query(area, [&](int) { ++queried; });
    tree.visitNodes(area,
                    [&](const AABB& b, bool isLeaf)
                    {
                        EXPECT_TRUE(b.overlaps(area));
                        ++(isLeaf ? leaves : nodes);
                    });
    EXPECT_GT(queried, 0);
    EXPECT_EQ(queried, leaves);
    EXPECT_GT(nodes, 0);
}

TEST(DebugDraw, Quantizer)
{
    const AABB area{.lower = {-2500, 100}, .upper = {2500, 5100}};
    const dbgdraw::Quantizer quant(area);
    const vec2 p(-1234.5f, 777.7f);
    const vec2 q = quant.dec(quant.encX(p.x), quant.encY(p.y));
    EXPECT_NEAR(p.x, q.x, 0.05f);
    EXPECT_NEAR(p.y, q.y, 0.05f);
    // Outside is clamped, must not wrap around
    EXPECT_EQ(quant.encX(1e6f), 65535);
    EXPECT_EQ(quant.encX(-1e6f), 0);
}
