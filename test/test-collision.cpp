#include "aabb-tree.hpp"
#include "asteroid-mining.hpp"
#include "coll-solver.hpp"
#include "comp-phy.hpp"
#include <gtest/gtest.h>
#include <random>

using namespace ecs;
using con::AABB;
using Poly = std::vector<vec2>;

static Poly box(vec2 center, vec2 half)
{
    return {center + vec2(-half.x, -half.y),
            center + vec2(half.x, -half.y),
            center + vec2(half.x, half.y),
            center + vec2(-half.x, half.y)};
}

static Poly moved(Poly poly, vec2 move)
{
    for (auto& v : poly)
    {
        v += move;
    }
    return poly;
}

struct RigidBody
{
    vec2 pos;
    vec2 vel;
    float rotVel = 0.0f;
    float mass = 1.0f;
    float inertia = 1.0f;

    solver::Body body()
    {
        return solver::Body::dynamic(pos, vel, rotVel, mass, inertia);
    }
    float energy() const
    {
        return 0.5f * (mass * glm::dot(vel, vel) + inertia * rotVel * rotVel);
    }
    float angularMomentum() const
    {
        return mass * solver::cross(pos, vel) + inertia * rotVel;
    }
};

static void collide(const Poly& a,
                    const Poly& b,
                    const solver::Body& bodyA,
                    const solver::Body& bodyB,
                    float restitution,
                    const solver::Params& params = {})
{
    vec2 normal;
    float pen;
    ASSERT_TRUE(sat2d::convexConvexMTV(a, b, normal, pen));
    std::vector<solver::Constraint> constraints;
    constraints.emplace_back(bodyA,
                             bodyB,
                             normal,
                             sat2d::convexContactPoints(a, b, normal),
                             restitution,
                             params);
    solver::solve(constraints);
}

TEST(Sat, SmallPolygonInsideLargeOneIsPushedOut)
{
    vec2 normal;
    float pen;
    // 2 m from the right side, 4 m have to be moved to be outside
    ASSERT_TRUE(sat2d::convexConvexMTV(
        box({0, 0}, {10, 50}), box({7, 0}, {1, 1}), normal, pen));
    EXPECT_NEAR(normal.x, 1.0f, 1e-5f);
    EXPECT_NEAR(pen, 4.0f, 1e-4f);
    // Normal points from the first to the second polygon
    ASSERT_TRUE(sat2d::convexConvexMTV(
        box({7, 0}, {1, 1}), box({0, 0}, {10, 50}), normal, pen));
    EXPECT_NEAR(normal.x, -1.0f, 1e-5f);
}

TEST(Sat, ConvexHull)
{
    // Clockwise, with a dent, a duplicate and a vertex inside of an edge
    const Poly hull = sat2d::convexHull(
        {{0, 0}, {0, 4}, {2, 3}, {4, 4}, {4, 4}, {4, 2}, {4, 0}});
    ASSERT_EQ(hull.size(), 4);
    EXPECT_FLOAT_EQ(sat2d::convexPolygonArea(hull), 16.0f);
    EXPECT_TRUE(sat2d::pointInConvex({2, 3.5f}, hull));
    EXPECT_FALSE(sat2d::pointInConvex({2, 4.1f}, hull));
}

/** Like a U, open to the top: 20 m wide with walls of 4 m */
static gobj::Collider cave()
{
    gobj::Collider collider;
    collider.parts = {
        box({0, -8}, {10, 2}), box({-8, 0}, {2, 10}), box({8, 0}, {2, 10})};
    Poly all;
    for (const auto& part : collider.parts)
    {
        all.insert(all.end(), part.begin(), part.end());
    }
    collider.vertices = sat2d::convexHull(all);
    return collider;
}

static std::optional<Contact>
touch(const gobj::Collider& a, const gobj::Collider& b, vec2 pos)
{
    return collideCollidersWorld(
        {}, &a, {{5, 7}, 0}, {}, {}, &b, {vec2(5, 7) + pos, 0}, {});
}

TEST(ColliderParts, OtherCanBeInsideOfDent)
{
    const auto shape = cave();
    gobj::Collider small;
    small.vertices = box({0, 0}, {2, 2});
    small.parts = {small.vertices};
    EXPECT_FALSE(touch(shape, small, {0, 0}));
    EXPECT_FALSE(touch(small, shape, {0, 0}));
    // At the wall and at the ground of the dent
    auto contact = touch(shape, small, {4.5f, 0});
    ASSERT_TRUE(contact);
    EXPECT_NEAR(contact->normal.x, -1.0f, 1e-5f);
    EXPECT_NEAR(contact->penetration, 0.5f, 1e-4f);
    contact = touch(shape, small, {0, -4.3f});
    ASSERT_TRUE(contact);
    EXPECT_NEAR(contact->normal.y, 1.0f, 1e-5f);
    // Outside, next to the seam of two parts: not along the surface
    contact = touch(shape, small, {-9.9f, -11.5f});
    ASSERT_TRUE(contact);
    EXPECT_NEAR(contact->normal.y, -1.0f, 1e-5f);
}

TEST(ColliderParts, PointAndRay)
{
    const auto shape = cave();
    EXPECT_FALSE(sat2d::pointInParts({0, 0}, shape.vertices, shape.parts));
    EXPECT_TRUE(sat2d::pointInParts({7, 0}, shape.vertices, shape.parts));
    float time;
    vec2 point;
    // Through the opening to the ground
    ASSERT_TRUE(sat2d::rayVsParts(
        {0, 20}, {0, -1}, 100, shape.vertices, shape.parts, time, point));
    EXPECT_NEAR(point.y, -6.0f, 1e-4f);
    // The nearest wall, independent of the order
    ASSERT_TRUE(sat2d::rayVsParts(
        {20, 2}, {-1, 0}, 100, shape.vertices, shape.parts, time, point));
    EXPECT_NEAR(time, 10.0f, 1e-4f);
    ASSERT_TRUE(sat2d::rayVsParts(
        {-20, 2}, {1, 0}, 100, shape.vertices, shape.parts, time, point));
    EXPECT_NEAR(time, 10.0f, 1e-4f);
    EXPECT_FALSE(sat2d::rayVsParts(
        {0, 20}, {0, -1}, 25, shape.vertices, shape.parts, time, point));
}

TEST(ContactPoints, EdgeAndCorner)
{
    // Edges lie on each other from y = -1 to 2, independent of the winding
    const Poly a = box({0, 0}, {5, 2});
    Poly b = box({9.9f, 4}, {5, 5});
    for (int i = 0; i < 2; ++i)
    {
        const auto edge = sat2d::convexContactPoints(a, b, {1, 0});
        ASSERT_EQ(edge.count, 2);
        EXPECT_NEAR(edge.points[0].x, 4.95f, 0.06f);
        EXPECT_NEAR(std::min(edge.points[0].y, edge.points[1].y), -1, 1e-3f);
        EXPECT_NEAR(std::max(edge.points[0].y, edge.points[1].y), 2, 1e-3f);
        std::reverse(b.begin(), b.end());
    }
    const Poly diamond = {{4.9f, 1}, {7, -1}, {9, 1}, {7, 3}};
    const auto corner = sat2d::convexContactPoints(a, diamond, {1, 0});
    ASSERT_EQ(corner.count, 1);
    EXPECT_NEAR(corner.points[0].x, 4.9f, 1e-3f);
    EXPECT_NEAR(corner.points[0].y, 1.0f, 1e-3f);
}

TEST(Solver, OffCenterHitRotates)
{
    // b moves left and hits the upper end of a
    RigidBody a{.pos = {0, 0}, .mass = 10, .inertia = 300};
    RigidBody b{.pos = {5.9f, 8}, .vel = {-10, 0}, .mass = 1, .inertia = 2};
    collide(box(a.pos, {4, 10}), box(b.pos, {2, 1}), a.body(), b.body(), 0.1f);
    EXPECT_LT(a.vel.x, 0.0f);
    EXPECT_GT(a.rotVel, 0.01f);  // counterclockwise
}

TEST(Solver, CentralHitDoesNotRotate)
{
    RigidBody a{.pos = {0, 0}, .mass = 10, .inertia = 300};
    RigidBody b{.pos = {5.9f, 0}, .vel = {-10, 0}, .mass = 10, .inertia = 300};
    collide(box(a.pos, {4, 10}), box(b.pos, {2, 10}), a.body(), b.body(), 1.0f);
    EXPECT_NEAR(a.rotVel, 0.0f, 1e-3f);
    EXPECT_NEAR(b.rotVel, 0.0f, 1e-3f);
    // Fully elastic with the same mass: velocities are swapped
    EXPECT_NEAR(a.vel.x, -10.0f, 0.01f);
    EXPECT_NEAR(b.vel.x, 0.0f, 0.01f);
}

TEST(Solver, ImmovableBodyAndSpinLimit)
{
    RigidBody b{.pos = {5.9f, 14}, .vel = {-100, 0}, .mass = 1, .inertia = 1};
    const vec2 start = b.vel;
    collide(box({0, 0}, {4, 10}),
            box(b.pos, {2, 5}),
            solver::Body{.pos = {0, 0}},
            b.body(),
            0.0f,
            {.friction = 0.2f, .maxRotVel = 3.0f});
    EXPECT_NE(b.vel.x, start.x);
    EXPECT_FLOAT_EQ(std::abs(b.rotVel), 3.0f);
}

// Checks geometry and conservation laws for random overlapping polygons
TEST(Solver, RandomPolygons)
{
    std::mt19937 gen(1);
    std::uniform_real_distribution<float> uni(0.0f, 1.0f);
    const auto randVec = [&](float size)
    { return size * vec2(uni(gen) * 2 - 1, uni(gen) * 2 - 1); };
    const auto randPoly = [&](vec2 center)
    {
        const int n = 3 + (int)(uni(gen) * 7);
        const vec2 size(2 + 20 * uni(gen), 2 + 20 * uni(gen));
        const float rot = uni(gen) * 6.2831853f;
        Poly poly;
        for (int i = 0; i < n; ++i)
        {
            const float ang = (i + 0.7f * uni(gen)) * 6.2831853f / n;
            poly.push_back(center
                           + smath::rotateVec2(
                               size * vec2(std::cos(ang), std::sin(ang)), rot));
        }
        return poly;
    };
    const auto depthInside = [](vec2 p, const Poly& poly)
    {
        // counterclockwise: negative if outside
        float depth = 1e9f;
        for (size_t i = 0; i < poly.size(); ++i)
        {
            const vec2 a = poly[i];
            const vec2 edge = glm::normalize(poly[(i + 1) % poly.size()] - a);
            depth = std::min(depth, solver::cross(edge, p - a));
        }
        return depth;
    };
    int hits = 0;
    int spins = 0;
    for (int i = 0; i < 100000; ++i)
    {
        RigidBody a{.pos = randVec(20),
                   .vel = randVec(50),
                   .rotVel = uni(gen) * 4 - 2,
                   .mass = 1 + 100 * uni(gen)};
        RigidBody b{.pos = randVec(20),
                   .vel = randVec(50),
                   .rotVel = uni(gen) * 4 - 2,
                   .mass = 1 + 100 * uni(gen)};
        a.inertia = a.mass * (10 + 50 * uni(gen));
        b.inertia = b.mass * (10 + 50 * uni(gen));
        const Poly pa = randPoly(a.pos);
        const Poly pb = randPoly(b.pos);
        vec2 n;
        float pen;
        if (!sat2d::convexConvexMTV(pa, pb, n, pen))
        {
            continue;
        }
        ++hits;
        vec2 dummy;
        float rest = 0;
        if (sat2d::convexConvexMTV(pa, moved(pb, n * pen), dummy, rest))
        {
            ASSERT_LT(rest, 1e-3f) << "case " << i;
        }
        const auto contact = sat2d::convexContactPoints(pa, pb, n);
        ASSERT_GE(contact.count, 1);
        if (pen < 1.0f)
        {
            for (int k = 0; k < contact.count; ++k)
            {
                ASSERT_GT(depthInside(contact.points[k], pa), -1.01f) << i;
                ASSERT_GT(depthInside(contact.points[k], pb), -1.01f) << i;
            }
        }

        const float energy = a.energy() + b.energy();
        const vec2 momentum = a.mass * a.vel + b.mass * b.vel;
        const float angular = a.angularMomentum() + b.angularMomentum();
        const float rotBefore = a.rotVel;
        // With friction, bouncing close to 1 could add energy (not used)
        const float restitution = 0.5f * uni(gen);
        collide(pa,
                pb,
                a.body(),
                b.body(),
                restitution,
                {.maxRotVel = 1e9f});
        const vec2 diff = a.mass * a.vel + b.mass * b.vel - momentum;
        ASSERT_LT(glm::length(diff), 0.1f) << i;
        ASSERT_NEAR(a.angularMomentum() + b.angularMomentum(),
                    angular,
                    2.0f + 1e-4f * std::abs(angular))
            << i;
        ASSERT_LT(a.energy() + b.energy(), energy * 1.001f + 0.1f) << i;
        spins += std::abs(a.rotVel - rotBefore) > 0.01f;
    }
    EXPECT_GT(hits, 10000);
    EXPECT_GT(spins, 5000);
}

TEST(Solver, OverlapIsRemovedByMass)
{
    vec2 posA(0, 0);
    vec2 posB(3, 0);
    for (int i = 0; i < 60; ++i)
    {
        vec2 n;
        float pen;
        if (!sat2d::convexConvexMTV(
                box(posA, {2, 2}), box(posB, {2, 2}), n, pen))
        {
            break;
        }
        vec2 moveA;
        vec2 moveB;
        solver::separate(0.01f, 1.0f, n, pen, moveA, moveB);
        posA += moveA;
        posB += moveB;
    }
    EXPECT_NEAR(posB.x - posA.x, 4.0f, 0.03f);
    EXPECT_LT(std::abs(posA.x), 0.02f);  // 100 times heavier
}

// Projectile hits create ore and destroy asteroids inside of the callback
TEST(AabbTree, CallbackMayChangeTree)
{
    con::DynamicAABBTree<int> tree;
    std::mt19937 gen(3);
    std::uniform_real_distribution<float> pos(-500.0f, 500.0f);
    const auto randBox = [&]()
    {
        const vec2 p(pos(gen), pos(gen));
        return AABB{.lower = p - vec2(5), .upper = p + vec2(5)};
    };
    std::map<int, std::pair<int, AABB>> alive;  // id -> proxy, box
    int nextId = 0;
    const auto add = [&]()
    {
        const AABB b = randBox();
        alive[nextId] = {tree.createProxyNoFat(b, nextId), b};
        ++nextId;
    };
    for (int i = 0; i < 500; ++i)
    {
        add();
    }
    for (int i = 0; i < 200; ++i)
    {
        AABB area = randBox();
        area.fatten(150.0f);
        std::set<int> expected;
        for (const auto& [id, entry] : alive)
        {
            if (entry.second.overlaps(area))
            {
                expected.insert(id);
            }
        }
        std::set<int> found;
        tree.query(area,
                   [&](int id)
                   {
                       EXPECT_TRUE(found.insert(id).second);
                       if (id % 2)
                       {
                           tree.destroyProxy(alive[id].first);
                           alive.erase(id);
                           add();
                       }
                   });
        ASSERT_EQ(found, expected);
    }
}

TEST(Mining, SmallDamageAddsUp)
{
    // 0.0008 per tick would vanish in such a large volume
    float volume = 100000.0f;
    float progress = 0.0f;
    uint32_t units = 0;
    for (int i = 0; i < 50000; ++i)
    {
        units += ecs::mineVolume(volume, progress, 0.0008f);
    }
    EXPECT_NEAR(float(units) * 10.0f + progress, 40.0f, 0.1f);
    EXPECT_FLOAT_EQ(volume, 100000.0f - 10.0f * float(units));
}

TEST(Mining, Destroyed)
{
    float volume = 25.0f;
    float progress = 0.0f;
    EXPECT_EQ(ecs::mineVolume(volume, progress, 24.0f), 2u);
    EXPECT_GT(volume, 0.0f);
    EXPECT_EQ(ecs::mineVolume(volume, progress, 1.5f), 0u);
    EXPECT_EQ(volume, 0.0f);

    // Much more damage than volume
    volume = 25.0f;
    progress = 0.0f;
    EXPECT_EQ(ecs::mineVolume(volume, progress, 1e6f), 3u);
    EXPECT_EQ(volume, 0.0f);
}
