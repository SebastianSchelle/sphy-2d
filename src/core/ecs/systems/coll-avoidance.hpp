#ifndef COLL_AVOIDANCE_HPP
#define COLL_AVOIDANCE_HPP

#include "move-nav.hpp"
#include <aabb-tree.hpp>
#include <vector>

/**
 * Finds a way around other objects.
 *
 * A few velocities around the direction to the target are tested. Each one is
 * simulated in a few straight parts: turning the ship, changing the velocity
 * with the available thrust and flying on. So maneuvers which take too long
 * are not chosen. Others are expected to keep their velocity.
 */
namespace ecs::avoid
{

struct Obstacle
{
    con::AABB aabb;
    vec2 vel;
    // It is more maneuverable and evades, so the own course is kept
    bool givesWay = false;
    // The ship follows it and keeps the distance on its own
    bool followed = false;
};

struct Ship
{
    con::AABB aabb;
    vec2 pos;
    vec2 vel;
    float sinRot;
    float cosRot;
    vec2 maxAcc;      // maneuver, main
    float maxRotAcc;  // [rad/s^2]
    float maxRotVel;  // [rad/s]
    float maxSpd;
    vec2 target;
    float targetRadius;  // the target is reached at this distance
};

struct Params
{
    float horizon;     // [s]
    float safetyDist;  // to others [m]
    // Others which do not give way until then are evaded too [s]
    float emergencyTime = 2.0f;
};

struct Maneuver
{
    enum class Type : uint8_t
    {
        Direct,  // the way to the target is free
        Flyby,   // fly through the node
        Brake,
    };
    Type type = Type::Direct;
    vec2 node = vec2(0.0f);
    float speed = 0.0f;
    bool steer = false;  // turn to the node, else strafe
    int8_t side = 0;     // of the direction to the target, -1, 0, 1
    bool safe = true;    // false: no collision-free maneuver was found
};

/** Movement with the changes of the velocity which are possible */
struct Path
{
    static constexpr int kAccParts = 3;  // approximate the curve
    static constexpr int kParts = kAccParts + 2;

    vec2 vel[kParts];
    float end[kParts];

    /** Until the final velocity is reached */
    float timeToVel() const
    {
        return end[kAccParts];
    }
};

/** Direction to the front, up to which ships strafe instead of turning */
constexpr float kSlideCos = 0.97f;  // 14 deg

inline float calcTurnTime(float angle, const Ship& ship)
{
    if (ship.maxRotAcc < 1e-4f || ship.maxRotVel < 1e-4f)
    {
        return 1e6f;
    }
    // The controller only uses a part of the possible speed
    angle = std::fabs(angle);
    return std::max(2.0f * std::sqrt(angle / ship.maxRotAcc) / nav::kVelMargin
                        * 0.7f,
                    angle / ship.maxRotVel);
}

inline Path calcPath(const Ship& ship, const vec2& vel, bool steer)
{
    float s = ship.sinRot;
    float c = ship.cosRot;
    float delay = 0.0f;
    const float spd = glm::length(vel);
    if (steer && spd > 1e-3f)
    {
        // The front is local +y: (-s, c)
        const vec2 front(-s, c);
        const vec2 dir = vel / spd;
        delay = calcTurnTime(
            std::atan2(front.x * dir.y - front.y * dir.x, glm::dot(front, dir)),
            ship);
        s = -dir.x;
        c = dir.y;
    }
    const vec2 change = vel - ship.vel;
    const float size = glm::length(change);
    float duration = 0.0f;
    if (size > 1e-3f)
    {
        const vec2 dir = smath::rotateVec2(change / size, -s, c);
        duration = size / nav::accAlong(dir, ship.maxAcc);
    }
    Path path;
    path.vel[0] = ship.vel;
    path.end[0] = delay;
    for (int i = 0; i < Path::kAccParts; ++i)
    {
        const float done = (float(i) + 0.5f) / float(Path::kAccParts);
        path.vel[i + 1] = ship.vel + done * change;
        path.end[i + 1] =
            delay + duration * float(i + 1) / float(Path::kAccParts);
    }
    path.vel[Path::kParts - 1] = vel;
    path.end[Path::kParts - 1] = 1e9f;
    return path;
}

/**
 * Time of the first contact, tMax if there is none until then
 * @param margin  around the ship, included in self
 * @param minTime  earlier contacts are not interesting, their time is not exact
 */
inline float calcHitTime(const con::AABB& self,
                         float margin,
                         const vec2& pos,
                         const Path& path,
                         const std::vector<Obstacle>& obstacles,
                         float tMax,
                         bool skipGiveWay = false,
                         bool skipFollowed = false,
                         float minTime = -1.0f)
{
    for (const auto& obst : obstacles)
    {
        if (tMax < minTime)
        {
            return tMax;
        }
        if ((skipGiveWay && obst.givesWay) || (skipFollowed && obst.followed))
        {
            continue;
        }
        float start = 0.0f;
        vec2 selfPos(0.0f);
        // Already too close: everything which moves away is fine, as long as
        // the ship itself does not hit it before
        const bool inside = self.overlaps(obst.aabb);
        con::AABB box = self;
        if (inside)
        {
            box.fatten(-margin);
            if (box.overlaps(obst.aabb))
            {
                box = {.lower = vec2(1e9f), .upper = vec2(1e9f)};
            }
        }
        for (int i = 0; i < Path::kParts && start < tMax; ++i)
        {
            const float end = std::min(path.end[i], tMax);
            if (end <= start)
            {
                continue;
            }
            const vec2 relVel = obst.vel - path.vel[i];
            if (inside && end >= tMax
                && glm::dot(relVel, pos - obst.aabb.center()) > 0.0f)
            {
                // Would stay too close
                tMax = 0.0f;
                break;
            }
            const vec2 offset = selfPos - obst.vel * start;
            const con::AABB moved = box.move(offset);
            if (const auto t = con::AABB::timeToOverlap(
                    moved, obst.aabb, relVel, end - start))
            {
                tMax = std::min(tMax, start + *t);
                break;
            }
            selfPos += path.vel[i] * (end - start);
            start = end;
        }
    }
    return tMax;
}

/** Distance to the side which can be reached in a few seconds [m] */
inline float calcAgility(const Ship& ship)
{
    constexpr float time = 3.0f;
    const float mainTime =
        std::max(0.0f, time - calcTurnTime(0.5f * M_PIf, ship));
    return 0.5f
           * std::max(ship.maxAcc.x * time * time,
                      ship.maxAcc.y * mainTime * mainTime);
}

/**
 * The more maneuverable ship evades, the other one keeps its course. Both
 * evade if they are similar.
 */
inline bool hasToGiveWay(const Ship& ship, const Ship& to)
{
    return calcAgility(ship) > 1.1f * calcAgility(to);
}

/** True if a ship which has to give way does not, and it gets too late */
inline bool isEmergency(const Ship& ship,
                        const std::vector<Obstacle>& obstacles,
                        const Params& params)
{
    return std::any_of(obstacles.begin(),
                       obstacles.end(),
                       [&](const Obstacle& obst)
                       {
                           return obst.givesWay
                                  && con::AABB::timeToOverlap(
                                      ship.aabb,
                                      obst.aabb,
                                      obst.vel - ship.vel,
                                      params.emergencyTime);
                       });
}

/** The running maneuver, changes of it are avoided */
struct Running
{
    bool active = false;     // it is stopped a bit later
    bool emergency = false;  // do not rely on others which have to give way
    bool steer = false;
    int8_t side = 0;
};

inline Maneuver chooseManeuver(const Ship& ship,
                               const std::vector<Obstacle>& obstacles,
                               const Params& params,
                               const Running& last)
{
    const float halfX = 0.5f * (ship.aabb.upper.x - ship.aabb.lower.x);
    const float halfY = 0.5f * (ship.aabb.upper.y - ship.aabb.lower.y);
    const auto makeBox = [&](bool turns, float dist)
    {
        const float maxHalf = std::max(halfX, halfY);
        const vec2 half =
            (turns ? vec2(maxHalf) : vec2(halfX, halfY)) + vec2(dist);
        const vec2 center = ship.aabb.center();
        return con::AABB{.lower = center - half, .upper = center + half};
    };

    const vec2 toTarget = ship.target - ship.pos;
    const float dist = glm::length(toTarget);
    const float curSpd = glm::length(ship.vel);
    const vec2 dir = dist > 1e-3f     ? toTarget / dist
                     : curSpd > 1e-3f ? ship.vel / curSpd
                                      : vec2(-ship.sinRot, ship.cosRot);
    const vec2 dirLocal = smath::rotateVec2(dir, -ship.sinRot, ship.cosRot);
    // A ship which just starts will be faster soon
    const float spd = std::min(
        ship.maxSpd,
        std::max({curSpd, nav::accAlong(dirLocal, ship.maxAcc), 1.0f}));

    float directHit = 0.0f;
    // Direct way, objects behind the target do not matter
    {
        const bool turn = dirLocal.y < kSlideCos;
        const Path path = calcPath(ship, dir * spd, turn);
        const float tEnd =
            std::max(0.0f, dist - ship.targetRadius) / spd + path.timeToVel();
        const float tMax = std::min(params.horizon, tEnd);
        const float margin = params.safetyDist * (last.active ? 1.5f : 1.0f);
        const auto box = makeBox(false, margin);
        directHit = calcHitTime(box,
                                margin,
                                ship.pos,
                                path,
                                obstacles,
                                tMax,
                                !last.emergency,
                                true);
        if (directHit >= tMax)
        {
            return {};
        }
    }

    constexpr float kDeg = M_PIf / 180.0f;
    constexpr float kAngles[] = {
        0, 8, 16, 24, 32, 40, 50, 60, 75, 90, 110, 135, 160};
    const con::AABB boxes[2] = {makeBox(false, params.safetyDist),
                                makeBox(true, params.safetyDist)};
    Maneuver best;
    float bestCost = 1e9f;
    float bestHit = -1.0f;
    const vec2 front(-ship.sinRot, ship.cosRot);
    const float slideCost =
        0.5f * std::clamp((directHit - 1.0f) / 1.5f, 0.0f, 1.0f);
    const auto test = [&](const vec2& vel, bool steer, int8_t side, float cost)
    {
        if (last.active && steer != last.steer)
        {
            cost += 0.15f;
        }
        // Flying sideways looks odd, only if there is no time to turn
        const float velSpd = glm::length(vel);
        if (!steer && velSpd > 5.0f
            && glm::dot(vel, front) < kSlideCos * velSpd)
        {
            cost += slideCost;
        }
        if (bestHit >= params.horizon && cost >= bestCost)
        {
            return;
        }
        const Path path = calcPath(ship, vel, steer);
        cost += 0.2f * std::min(1.0f, path.timeToVel() / params.horizon);
        if (bestHit >= params.horizon && cost >= bestCost)
        {
            return;
        }
        const float hit = calcHitTime(boxes[steer],
                                      params.safetyDist,
                                      ship.pos,
                                      path,
                                      obstacles,
                                      params.horizon,
                                      false,
                                      false,
                                      bestHit);
        // The latest collision is the best choice if there is no way out
        if (hit < bestHit || (hit == bestHit && cost >= bestCost))
        {
            return;
        }
        const float len = glm::length(vel);
        best = {.type =
                    len < 1e-3f ? Maneuver::Type::Brake : Maneuver::Type::Flyby,
                .node = ship.pos + vel * (0.6f * params.horizon),
                .speed = len,
                .steer = steer,
                .side = side,
                .safe = hit >= params.horizon};
        bestCost = cost;
        bestHit = hit;
    };

    for (const float degrees : kAngles)
    {
        for (const int8_t side : {int8_t(1), int8_t(-1)})
        {
            if (degrees == 0.0f && side < 0)
            {
                continue;
            }
            const float angle = degrees * kDeg * float(side);
            const vec2 velDir = smath::rotateVec2(dir, angle);
            float cost = degrees / 180.0f;
            if (degrees > 0.0f)
            {
                // Ships which meet head-on have to choose the same side
                cost += side < 0 ? 0.02f : 0.0f;
                cost += last.side != 0 && last.side != side ? 0.15f : 0.0f;
            }
            for (const float part : {1.0f, 0.5f})
            {
                const float partCost = cost + (1.0f - part) * 0.4f;
                test(velDir * spd * part,
                     false,
                     degrees > 0.0f ? side : int8_t(0),
                     partCost);
                test(velDir * spd * part,
                     true,
                     degrees > 0.0f ? side : int8_t(0),
                     partCost);
            }
        }
    }
    test(vec2(0.0f), false, 0, 0.75f);
    return best;
}

}  // namespace ecs::avoid

#endif
