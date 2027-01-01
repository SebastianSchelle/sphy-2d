#include "coll-avoidance.hpp"
#include <gtest/gtest.h>
#include <hit-and-run.hpp>
#include <random>

using namespace ecs;

namespace
{

constexpr float kDt = 1.0f / 60.0f;
constexpr float kGain = 25.0f;  // kp-thrust
constexpr avoid::Params kParams{.horizon = 5.0f, .safetyDist = 5.0f};

/** Same movement as in the game: thrust limits, rotation, no drag */
struct Sim
{
    vec2 pos;
    vec2 vel = vec2(0.0f);
    float rot = 0.0f;
    vec2 size = vec2(6.0f, 8.0f);  // half
    vec2 maxAcc = vec2(20.0f, 40.0f);
    float maxSpd = 200.0f;
    vec2 target;
    avoid::Maneuver maneuver;
    int8_t side = 0;
    bool active = false;
    bool emergency = false;
    int changes = 0;

    con::AABB box() const
    {
        const float s = std::fabs(std::sin(rot));
        const float c = std::fabs(std::cos(rot));
        const vec2 half(c * size.x + s * size.y, s * size.x + c * size.y);
        return {.lower = pos - half, .upper = pos + half};
    }

    avoid::Ship ship() const
    {
        return {.aabb = box(),
                .pos = pos,
                .vel = vel,
                .sinRot = std::sin(rot),
                .cosRot = std::cos(rot),
                .maxAcc = maxAcc,
                .maxRotAcc = 2.0f,
                .maxRotVel = 2.0f,
                .maxSpd = maxSpd,
                .target = target,
                .targetRadius = 0.0f};
    }

    void think(const std::vector<avoid::Obstacle>& obstacles)
    {
        emergency = (active && emergency)
                    || avoid::isEmergency(ship(), obstacles, kParams);
        maneuver = avoid::chooseManeuver(ship(),
                                         obstacles,
                                         kParams,
                                         {.active = active,
                                          .emergency = emergency,
                                          .steer = maneuver.steer,
                                          .side = side});
        const bool now = maneuver.type != avoid::Maneuver::Type::Direct;
        changes += now != active || maneuver.side * side < 0;
        active = now;
        side = maneuver.side;
    }

    /** Same as sysMoveCtrl without a safety function */
    void follow(const vec2& leader, const vec2& leaderVel, float dist)
    {
        const float s = std::sin(rot);
        const float c = std::cos(rot);
        const vec2 velLocal = smath::rotateVec2(vel, -s, c);
        const vec2 want = nav::calcFollowVel(
            {.toTarget = smath::rotateVec2(leader - pos, -s, c),
             .targetVel = smath::rotateVec2(leaderVel, -s, c),
             .dist = dist,
             .maxSpd = maxSpd},
            maxAcc);
        const vec2 acc = kGain * (nav::limitSlide(want, velLocal) - velLocal);
        const float scale = std::max(
            {1.0f, std::fabs(acc.x) / maxAcc.x, std::fabs(acc.y) / maxAcc.y});
        vel += smath::rotateVec2(acc / scale, s, c) * kDt;
        pos += vel * kDt;
        const vec2 dir = glm::length(want) > 8.0f
                             ? smath::rotateVec2(want, s, c)
                             : leader - pos;
        const float err = smath::angleError(std::atan2(-dir.x, dir.y), rot);
        rot += std::clamp(err, -1.5f * kDt, 1.5f * kDt);
    }

    void move(const nav::Leg* leg = nullptr)
    {
        const float s = std::sin(rot);
        const float c = std::cos(rot);
        const vec2 velLocal = smath::rotateVec2(vel, -s, c);
        vec2 to = target - pos;
        vec2 want(0.0f);
        if (active)
        {
            to = maneuver.node - pos;
            want = maneuver.type == avoid::Maneuver::Type::Brake
                       ? vec2(0.0f)
                       : maneuver.speed * glm::normalize(to);
            want = smath::rotateVec2(want, -s, c);
            if (maneuver.steer)
            {
                want = nav::limitSlide(want, velLocal);
            }
        }
        else if (glm::length(to) > 0.5f)
        {
            nav::Leg local = leg ? *leg : nav::Leg{};
            if (!leg)
            {
                local.posError = 10.0f;
                local.stop = true;
            }
            local.maxSpd = maxSpd;
            local.toNode = smath::rotateVec2(to, -s, c);
            if (local.toNext)
            {
                local.toNext = smath::rotateVec2(*local.toNext, -s, c);
            }
            want = nav::limitSlide(nav::calcLegVel(local, velLocal, maxAcc),
                                   velLocal);
        }
        vec2 acc = kGain * (want - velLocal);
        const float scale = std::max(
            {1.0f, std::fabs(acc.x) / maxAcc.x, std::fabs(acc.y) / maxAcc.y});
        vel += smath::rotateVec2(acc / scale, s, c) * kDt;
        pos += vel * kDt;
        if (!active || maneuver.steer)
        {
            const float err = smath::angleError(std::atan2(-to.x, to.y), rot);
            rot += std::clamp(err, -1.5f * kDt, 1.5f * kDt);
        }
    }
};

con::AABB boxAt(vec2 center, float half)
{
    return {.lower = center - half, .upper = center + half};
}

/** Returns the time to the target, or -1 after a collision or 120 s */
float fly(Sim& ship, std::vector<avoid::Obstacle> obstacles)
{
    for (int i = 0; i < 120 * 60; ++i)
    {
        if (i % 10 == 0)
        {
            ship.think(obstacles);
        }
        ship.move();
        for (auto& obst : obstacles)
        {
            obst.aabb.lower += obst.vel * kDt;
            obst.aabb.upper += obst.vel * kDt;
            if (ship.box().overlaps(obst.aabb))
            {
                return -1.0f;
            }
        }
        if (glm::distance(ship.pos, ship.target) < 10.0f)
        {
            return float(i) * kDt;
        }
    }
    return -1.0f;
}

nav::Leg flyby(float posError)
{
    return {
        .toNode = {}, .posError = posError, .stop = false, .maxSpd = 200.0f};
}

/** Flies through all nodes, returns the time and the lowest speed at a node */
std::pair<float, float> flyPath(const std::vector<vec2>& nodes, bool stop)
{
    Sim ship{.pos = vec2(0.0f)};
    size_t idx = 0;
    float minSpd = 1e9f;
    for (int i = 0; i < 300 * 60; ++i)
    {
        ship.target = nodes[idx];
        nav::Leg leg = flyby(10.0f);
        leg.stop = stop;
        if (idx + 1 < nodes.size())
        {
            leg.toNext = nodes[idx + 1] - nodes[idx];
        }
        ship.move(&leg);
        const float spd = glm::length(ship.vel);
        const bool reached =
            stop ? glm::distance(ship.pos, ship.target) < 10.0f && spd < 1.0f
                 : nav::hasPassed(ship.target - ship.pos, ship.vel, kDt, 10.0f);
        if (reached)
        {
            minSpd = std::min(minSpd, spd);
            if (++idx == nodes.size())
            {
                return {float(i) * kDt, minSpd};
            }
        }
    }
    return {-1.0f, 0.0f};
}

}  // namespace

TEST(Navigation, PassedBetweenTwoTicks)
{
    // 20 m per tick, the node is between both positions
    EXPECT_TRUE(nav::hasPassed({-8, 3}, {1200, 0}, kDt, 5.0f));
    EXPECT_FALSE(nav::hasPassed({-8, 6}, {1200, 0}, kDt, 5.0f));
    EXPECT_FALSE(nav::hasPassed({30, 0}, {1200, 0}, kDt, 5.0f));
    EXPECT_TRUE(nav::hasPassed({0, 1}, {0, 0}, kDt, 5.0f));
}

TEST(Navigation, FlybyIsFasterThanHalt)
{
    const std::vector<vec2> path = {
        {0, 500}, {150, 1000}, {0, 1500}, {0, 2000}};
    const auto [haltTime, haltSpd] = flyPath(path, true);
    const auto [flyTime, flySpd] = flyPath(path, false);
    ASSERT_GT(haltTime, 0.0f);
    ASSERT_GT(flyTime, 0.0f);
    EXPECT_LT(flyTime, 0.6f * haltTime);
    EXPECT_GT(flySpd, 50.0f);
}

TEST(Navigation, HitsNodesOfSharpTurns)
{
    for (const auto& path : std::vector<std::vector<vec2>>{
             {{0, 300}, {300, 300}, {300, 0}, {0, 0}},
             {{0, 800}, {0, 0}, {0, 800}},
             {{0, 300}, {30, 300}, {30, 260}, {-200, 260}}})
    {
        EXPECT_GT(flyPath(path, false).first, 0.0f);
    }
}

TEST(Navigation, TurnsBeforeAccelerating)
{
    // The target is beside or behind the ship
    for (const vec2 target : {vec2(600, 0), vec2(0, -600), vec2(-400, -400)})
    {
        Sim ship{.pos = vec2(0.0f), .target = target};
        int time = 0;
        for (; time < 60 * 60 && glm::distance(ship.pos, target) > 10.0f;
             ++time)
        {
            ship.move();
            const float spd = glm::length(ship.vel);
            const vec2 front(-std::sin(ship.rot), std::cos(ship.rot));
            if (spd > 15.0f)
            {
                // 45 deg
                ASSERT_GT(glm::dot(front, ship.vel), 0.7f * spd) << time;
            }
        }
        EXPECT_LT(time, 40 * 60);
    }
    // Existing speed is kept
    EXPECT_FLOAT_EQ(nav::limitSlide({50, 0}, {30, 0}).x, 30.0f);
    EXPECT_FLOAT_EQ(nav::limitSlide({0, 50}, {0, 0}).y, 50.0f);
}

TEST(Navigation, DoesNotCircleAroundNode)
{
    // Starts with a high speed across the direction to the node
    for (const float spd : {20.0f, 60.0f, 150.0f})
    {
        Sim ship{.pos = vec2(0.0f), .vel = vec2(spd, 0.0f)};
        ship.target = vec2(0.0f, 100.0f);
        const auto leg = flyby(5.0f);
        bool reached = false;
        for (int i = 0; i < 40 * 60 && !reached; ++i)
        {
            ship.move(&leg);
            reached = nav::hasPassed(
                ship.target - ship.pos, ship.vel, kDt, leg.posError);
        }
        EXPECT_TRUE(reached) << spd;
    }
}

TEST(Navigation, FollowKeepsDistance)
{
    constexpr float kDist = 50.0f;
    // Standing, moving away, to the side and towards the follower
    for (const vec2 vel : {vec2(0, 0), vec2(0, 60), vec2(60, 0), vec2(0, -4)})
    {
        Sim ship{.pos = vec2(0.0f)};
        vec2 leader(0, 600);
        float minDist = 1e9f;
        for (int i = 0; i < 60 * 60; ++i)
        {
            leader += vel * kDt;
            ship.follow(leader, vel, kDist);
            minDist = std::min(minDist, glm::distance(leader, ship.pos));
        }
        EXPECT_NEAR(glm::distance(leader, ship.pos), kDist, 5.0f) << vel.x;
        EXPECT_LT(glm::distance(ship.vel, vel), 1.0f) << vel.x;
        EXPECT_GT(minDist, kDist - 10.0f) << vel.x;
    }
}

TEST(Navigation, FollowTurningAndStoppingLeader)
{
    // Flies a circle and brakes
    Sim ship{.pos = vec2(0.0f)};
    vec2 leader(0, 100);
    for (int i = 0; i < 90 * 60; ++i)
    {
        const float time = float(i) * kDt;
        const float spd =
            std::clamp(50.0f - 20.0f * (time - 60.0f), 0.0f, 50.0f);
        const vec2 vel =
            spd * vec2(std::sin(0.15f * time), std::cos(0.15f * time));
        leader += vel * kDt;
        ship.follow(leader, vel, 50.0f);
        const float dist = glm::distance(leader, ship.pos);
        ASSERT_GT(dist, 30.0f) << time;
        // It catches up first
        ASSERT_TRUE(time < 20.0f || dist < 70.0f) << time << " " << dist;
    }
    EXPECT_LT(glm::length(ship.vel), 0.5f);
    EXPECT_NEAR(glm::distance(leader, ship.pos), 50.0f, 5.0f);
}

TEST(Navigation, FollowBacksOffSlowlyAndRespectsSpeed)
{
    const vec2 acc(20, 40);
    const vec2 tooClose = nav::calcFollowVel(
        {.toTarget = {0, 10}, .targetVel = {}, .dist = 80, .maxSpd = 200}, acc);
    EXPECT_LT(tooClose.y, 0.0f);
    EXPECT_GE(tooClose.y, -5.0f);
    const vec2 faster = nav::calcFollowVel({.toTarget = {0, 5000},
                                            .targetVel = {0, 300},
                                            .dist = 80,
                                            .maxSpd = 200},
                                           acc);
    EXPECT_NEAR(glm::length(faster), 200.0f, 0.01f);
    // Exactly at the same position
    const vec2 same = nav::calcFollowVel(
        {.toTarget = {}, .targetVel = {}, .dist = 80, .maxSpd = 200}, acc);
    EXPECT_TRUE(std::isfinite(same.x) && std::isfinite(same.y));
}

TEST(Navigation, ThrustFadesOutAtHighestSpeed)
{
    // The drag allows 100 m/s with this thrust: 1000 N / (100 kg * 0.1)
    const auto effect = [](const vec2& vel, float maxSpd)
    { return nav::calcThrustEffect({0, 1000}, vel, 100.0f, maxSpd, 0.1f); };
    EXPECT_EQ(effect({0, 0}, 1000), 1.0f);
    EXPECT_EQ(effect({0, 80}, 1000), 1.0f);
    EXPECT_GT(effect({0, 90}, 1000), 0.0f);
    EXPECT_LT(effect({0, 90}, 1000), 1.0f);
    EXPECT_EQ(effect({0, 99}, 1000), 0.0f);
    // Limited by the ship
    EXPECT_EQ(effect({0, 50}, 50), 0.0f);
    // Brakes or changes the direction
    EXPECT_EQ(effect({0, -99}, 1000), 1.0f);
    EXPECT_EQ(effect({99, 0}, 1000), 1.0f);
}

TEST(Navigation, HitAndRun)
{
    constexpr float kSize = 30.0f;
    constexpr float kRange = 400.0f;
    for (const vec2 targetVel : {vec2(0, 0), vec2(20, 10)})
    {
        for (const vec2 maxAcc : {vec2(50, 50), vec2(12, 12)})
        {
            Sim ship{.pos = vec2(0.0f), .maxAcc = maxAcc};
            vec2 target(0, 900);
            ai::HitAndRun tactics;
            ai::HitAndRun::Course course;
            auto last = tactics.getPhase();
            int passes = 0;
            float minDist = 1e9f;
            float maxDist = 0.0f;
            vec2 start = ship.pos;
            for (int i = 0; i < 180 * 60; ++i)
            {
                target += targetVel * kDt;
                if (i % 10 == 0)
                {
                    start = ship.pos;
                    course =
                        tactics.update({.toTarget = target - ship.pos,
                                        .targetVel = targetVel,
                                        .vel = ship.vel,
                                        .size = kSize,
                                        .range = kRange,
                                        .time = long(float(i) * kDt * 1e6f)});
                    const auto phase = tactics.getPhase();
                    if (phase != last && last == ai::HitAndRun::Phase::Attack)
                    {
                        ++passes;
                        // Close enough to hit it
                        EXPECT_LT(glm::distance(target, ship.pos), 200.0f);
                    }
                    last = phase;
                }
                ship.target = start + course.node;
                nav::Leg leg = flyby(course.posError);
                leg.toNext = course.next - course.node;
                ship.move(&leg);
                if (nav::hasPassed(
                        ship.target - ship.pos, ship.vel, kDt, course.posError))
                {
                    tactics.setNodeReached();
                }
                const float dist = glm::distance(target, ship.pos);
                minDist = std::min(minDist, dist);
                maxDist = std::max(maxDist, dist);
            }
            EXPECT_GE(passes, 4) << maxAcc.x;
            EXPECT_GT(minDist, kSize) << maxAcc.x;
            EXPECT_GT(maxDist, kRange) << maxAcc.x;
            EXPECT_LT(maxDist, 2000.0f) << maxAcc.x;
        }
    }
}

TEST(Avoidance, DoesNotEvadeFollowedShip)
{
    Sim ship{.pos = vec2(0.0f), .vel = vec2(0, 80), .target = vec2(0, 400)};
    avoid::Obstacle leader{.aabb = boxAt({0, 120}, 10), .vel = vec2(0, 30)};
    ship.think({leader});
    EXPECT_TRUE(ship.active);
    leader.followed = true;
    Sim follower{.pos = vec2(0.0f), .vel = vec2(0, 80), .target = vec2(0, 400)};
    follower.think({leader});
    EXPECT_FALSE(follower.active);
    // Others are still evaded, without hitting the followed one
    follower.think({leader, {.aabb = boxAt({0, 60}, 10), .vel = vec2(0.0f)}});
    EXPECT_TRUE(follower.active);
}

TEST(Avoidance, FreeWayIsDirect)
{
    Sim ship{.pos = vec2(0.0f), .vel = {0, 50}, .target = {0, 500}};
    ship.think({{boxAt({100, 200}, 20), vec2(0.0f)},
                {boxAt({0, 620}, 20), vec2(0.0f)}});  // behind the target
    EXPECT_FALSE(ship.active);
}

TEST(Avoidance, FliesAroundAsteroid)
{
    for (const float offset : {-25.0f, -5.0f, 0.0f, 12.0f})
    {
        Sim ship{.pos = vec2(0.0f), .target = {0, 800}};
        const float free = fly(ship, {});
        ship = {.pos = vec2(0.0f), .target = {0, 800}};
        const float time = fly(ship, {{boxAt({offset, 400}, 30), vec2(0.0f)}});
        ASSERT_GT(time, 0.0f) << offset;
        EXPECT_LT(time, 1.5f * free) << offset;
        EXPECT_LE(ship.changes, 6) << offset;  // does not flicker
    }
}

TEST(Avoidance, MovingAsteroids)
{
    for (const vec2 vel :
         {vec2(0, -80), vec2(60, 0), vec2(-40, -40), vec2(0, 20)})
    {
        // Arrives at (0, 300) at the same time as the ship
        Sim ship{.pos = vec2(0.0f), .vel = {0, 60}, .target = {0, 800}};
        EXPECT_GT(fly(ship, {{boxAt(vec2(0, 300) - vel * 4.5f, 20), vel}}),
                  0.0f)
            << vel.x << " " << vel.y;
    }
}

TEST(Avoidance, AsteroidField)
{
    int hits = 0;
    for (int seed = 0; seed < 50; ++seed)
    {
        std::mt19937 rng(seed);
        std::uniform_real_distribution<float> x(-400, 400), y(100, 900),
            r(8, 25), v(-8, 8);
        std::vector<avoid::Obstacle> field;
        for (int i = 0; i < 40; ++i)
        {
            field.push_back(
                {boxAt({x(rng), y(rng)}, r(rng)), vec2(v(rng), v(rng))});
        }
        Sim ship{.pos = vec2(0.0f), .target = {0, 1050}};
        hits += fly(ship, field) < 0.0f;
    }
    EXPECT_LE(hits, 1);
}

TEST(Avoidance, ShipsEvadeEachOther)
{
    struct Case
    {
        vec2 start;
        vec2 target;
    };
    for (const auto& other : {Case{{0, 800}, {0, 0}},         // head-on
                              Case{{-400, 400}, {400, 400}},  // crossing
                              Case{{6, 800}, {-6, 0}}})
    {
        Sim a{.pos = vec2(0.0f), .target = {0, 800}};
        Sim b{.pos = other.start, .target = other.target};
        bool hit = false;
        for (int i = 0; i < 60 * 60; ++i)
        {
            if (i % 10 == 0)
            {
                a.think({{b.box(), b.vel}});
            }
            if (i % 10 == 5)
            {
                b.think({{a.box(), a.vel}});
            }
            a.move();
            b.move();
            hit = hit || a.box().overlaps(b.box());
        }
        EXPECT_FALSE(hit) << other.start.x;
        EXPECT_LT(glm::distance(a.pos, a.target), 10.0f);
        EXPECT_LT(glm::distance(b.pos, b.target), 10.0f);
    }
}

TEST(Avoidance, MoreManeuverableGivesWay)
{
    for (const bool lightReacts : {true, false})
    {
        for (const vec2 start : {vec2(0, 900), vec2(-450, 450)})
        {
            Sim heavy{.pos = vec2(0.0f),
                      .vel = vec2(0, 60),
                      .size = vec2(15, 20),
                      .maxAcc = {8.0f, 12.0f},
                      .maxSpd = 60.0f,
                      .target = {0, 2500}};
            Sim light{.pos = start,
                      .vel = 60.0f * glm::normalize(vec2(0, 450) - start),
                      .maxSpd = 60.0f,
                      .target = vec2(0, 450) + 4.0f * (vec2(0, 450) - start)};
            light.rot = std::atan2(-light.vel.x, light.vel.y);
            ASSERT_TRUE(avoid::hasToGiveWay(light.ship(), heavy.ship()));
            ASSERT_FALSE(avoid::hasToGiveWay(heavy.ship(), light.ship()));
            ASSERT_FALSE(avoid::hasToGiveWay(light.ship(), light.ship()));
            bool hit = false;
            for (int i = 0; i < 60 * 60; ++i)
            {
                if (i % 10 == 0)
                {
                    heavy.think({{light.box(), light.vel, true}});
                }
                if (i % 10 == 5 && lightReacts)
                {
                    light.think({{heavy.box(), heavy.vel}});
                }
                heavy.move();
                light.move();
                hit = hit || heavy.box().overlaps(light.box());
            }
            // The heavy ship only reacts if the other one does not
            if (lightReacts)
            {
                EXPECT_FALSE(hit) << start.x;
                EXPECT_EQ(heavy.changes, 0) << start.x;
                EXPECT_GT(light.changes, 0) << start.x;
            }
            else
            {
                EXPECT_GT(heavy.changes, 0) << start.x;
            }
        }
    }
}

TEST(Avoidance, RespectsThrust)
{
    // Heavy ship, 2 s to the contact: it can not get around a wide object
    Sim ship{.pos = vec2(0.0f),
             .vel = {0, 60},
             .maxAcc = {0.5f, 1.0f},
             .target = {0, 800}};
    const std::vector<avoid::Obstacle> wall = {
        {boxAt({0, 200}, 60), vec2(0.0f)}};
    ship.think(wall);
    EXPECT_TRUE(ship.active);
    EXPECT_FALSE(ship.maneuver.safe);
    ship.maxAcc = {60.0f, 90.0f};
    ship.think(wall);
    EXPECT_TRUE(ship.maneuver.safe);
}

TEST(Avoidance, FastEnough)
{
    std::mt19937 rng(1);
    std::uniform_real_distribution<float> p(-400, 400);
    std::vector<avoid::Obstacle> field;
    for (int i = 0; i < 48; ++i)
    {
        field.push_back({boxAt({p(rng), p(rng)}, 15), vec2(0.0f)});
    }
    Sim ship{.pos = vec2(0, -500), .vel = {0, 80}, .target = {0, 800}};
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 1000; ++i)
    {
        ship.think(field);
    }
    const double us = std::chrono::duration<double, std::micro>(
                          std::chrono::steady_clock::now() - start)
                          .count()
                      / 1000.0;
    RecordProperty("us_per_ship", std::to_string(us));
    printf("%.1f us per ship\n", us);
    EXPECT_LT(us, 2000.0);  // debug build
}
