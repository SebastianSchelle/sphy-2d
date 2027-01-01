#ifndef MOVE_NAV_HPP
#define MOVE_NAV_HPP

#include <algorithm>
#include <cmath>
#include <optional>
#include <std-inc.hpp>

/** Calculations of the move controller, all vectors are in ship space */
namespace ecs::nav
{

/** Part of the possible speed which is used, the rest is the safety margin */
constexpr float kVelMargin = 0.5f;

/**
 * Maximum acceleration into a direction.
 * @param maxAcc  of the maneuver (x) and the main thrusters (y)
 */
inline float accAlong(const vec2& dir, const vec2& maxAcc)
{
    const float x = maxAcc.x / std::max(std::fabs(dir.x), 1e-4f);
    const float y = maxAcc.y / std::max(std::fabs(dir.y), 1e-4f);
    return std::max(std::min(x, y) * glm::length(dir), 1e-3f);
}

/** Way to a node */
struct Leg
{
    vec2 toNode;
    float posError;              // the node is reached within this distance
    bool stop;                   // halt at the node, else fly through it
    std::optional<vec2> toNext;  // from the node to the following one
    bool nextStop = false;
    float maxSpd;
};

/** Highest speed from which the ship can stop within dist */
inline float calcHaltSpeed(float dist, float acc)
{
    return kVelMargin * std::sqrt(2.0f * acc * std::max(0.0f, dist));
}

/** Desired velocity, the node has to be at least 1 mm away */
inline vec2 calcLegVel(const Leg& leg, const vec2& vel, const vec2& maxAcc)
{
    const float dist = glm::length(leg.toNode);
    vec2 dir = leg.toNode / dist;
    const float acc = accAlong(dir, maxAcc);
    const float haltSpd = std::min(calcHaltSpeed(dist, acc), leg.maxSpd);
    if (leg.stop)
    {
        return haltSpd * dir;
    }

    // A circle with the radius r = v^2 / acc through the ship, which starts
    // with a wrong direction, hits a point at: dist = 2 * r * sin(angle)
    const float accSide = accAlong(vec2(-dir.y, dir.x), maxAcc);
    const auto turnSpd = [accSide](float d, float sinAngle)
    { return std::sqrt(accSide * d / (2.0f * std::max(sinAngle, 1e-4f))); };

    // Not faster than possible to get to the following node
    float nodeSpd = leg.maxSpd;
    const float nextDist = leg.toNext ? glm::length(*leg.toNext) : 0.0f;
    if (nextDist > 1e-3f)
    {
        const vec2 nextDir = *leg.toNext / nextDist;
        const float sinAngle =
            glm::dot(dir, nextDir) > 0.0f
                ? std::fabs(dir.x * nextDir.y - dir.y * nextDir.x)
                : 1.0f;
        nodeSpd = std::min(nodeSpd, turnSpd(nextDist, sinAngle));
        if (leg.nextStop)
        {
            nodeSpd = std::min(nodeSpd, calcHaltSpeed(nextDist, acc));
        }
    }
    const float brake = calcHaltSpeed(dist, acc);
    float spd =
        std::min(leg.maxSpd, std::sqrt(nodeSpd * nodeSpd + brake * brake));

    const float curSpd = glm::length(vel);
    if (curSpd > 1.0f)
    {
        const vec2 velDir = vel / curSpd;
        const float miss =
            std::fabs(velDir.x * leg.toNode.y - velDir.y * leg.toNode.x);
        if (glm::dot(velDir, dir) <= 0.0f)
        {
            spd = std::min(spd, haltSpd);
        }
        else if (miss > 0.5f * leg.posError)
        {
            // Otherwise the ship would circle around the node
            spd = std::min(spd, turnSpd(dist, miss / dist));
        }
        else if (dist < curSpd)
        {
            // Good enough, do not correct the direction in the last second
            dir = velDir;
        }
    }
    return spd * dir;
}

/**
 * How much a thrust still accelerates, 0..1. Ships get close to their highest
 * speed only slowly, because of the drag. There it fades out.
 */
inline float calcThrustEffect(const vec2& thrust,
                              const vec2& vel,
                              float mass,
                              float maxSpd,
                              float linDrag)
{
    constexpr float fadeStart = 0.85f;  // part of the highest speed
    constexpr float fadeEnd = 0.97f;
    const float size = glm::length(thrust);
    if (size < 1e-3f)
    {
        return 1.0f;
    }
    if (linDrag > 0.0f)
    {
        maxSpd = std::min(maxSpd, size / (mass * linDrag));
    }
    const float part = glm::dot(vel, thrust) / size / std::max(maxSpd, 1e-3f);
    return std::clamp((fadeEnd - part) / (fadeEnd - fadeStart), 0.0f, 1.0f);
}

/**
 * Takes away the part of a thrust which would make the ship faster than maxSpd.
 * What is needed to hold the speed against the drag stays. So the speed gets to
 * the limit smoothly, the thrust is not switched on and off there.
 */
inline vec2 limitThrust(const vec2& thrust,
                        const vec2& vel,
                        float mass,
                        float maxSpd,
                        float linDrag,
                        float dt)
{
    const float spd = glm::length(vel);
    if (spd < 1e-3f || dt <= 0.0f)
    {
        return thrust;
    }
    const vec2 dir = vel / spd;
    const float along = glm::dot(thrust, dir);
    const float allowed =
        std::max(0.0f, mass * ((maxSpd - spd) / dt + linDrag * spd));
    return along > allowed ? thrust - (along - allowed) * dir : thrust;
}

/** Everything which is needed to follow a moving object */
struct FollowLeg
{
    vec2 toTarget;  // its center
    vec2 targetVel;
    float dist;  // to keep between the centers
    float maxSpd;
    float blocked = 0.0f;  // stop earlier, something is in the way
};

/** Desired velocity: the one of the target, plus the correction of the gap */
inline vec2 calcFollowVel(const FollowLeg& leg, const vec2& maxAcc)
{
    constexpr float deadband = 2.0f;       // [m]
    constexpr float maxBackOffSpd = 5.0f;  // [m/s]
    const float dist = glm::length(leg.toTarget);
    const vec2 dir = dist > 1e-3f ? leg.toTarget / dist : vec2(0.0f, 1.0f);
    const float acc = accAlong(dir, maxAcc);
    const float gap = dist - leg.dist;
    float spd = 0.0f;
    if (gap > 0.0f)
    {
        spd = calcHaltSpeed(gap - deadband - leg.blocked, acc);
    }
    else
    {
        spd = -std::min(calcHaltSpeed(-gap - deadband, acc), maxBackOffSpd);
    }
    const vec2 want = leg.targetVel + spd * dir;
    const float wantSpd = glm::length(want);
    return wantSpd > leg.maxSpd ? want * (leg.maxSpd / wantSpd) : want;
}

/**
 * Desired velocity while fighting: stays at the distance and circles around the
 * target, or nearly stands still.
 * @param band      no correction of the distance within dist +- band [m]
 * @param orbitSpd  positive: counter-clockwise, 0: does not circle [m/s]
 */
inline vec2 calcStanceVel(const FollowLeg& leg,
                          float band,
                          float orbitSpd,
                          const vec2& maxAcc)
{
    const float dist = glm::length(leg.toTarget);
    const vec2 dir = dist > 1e-3f ? leg.toTarget / dist : vec2(0.0f, 1.0f);
    const float gap = dist - leg.dist;
    const float spd =
        calcHaltSpeed(std::fabs(gap) - band, accAlong(dir, maxAcc));
    vec2 want = std::copysign(spd, gap) * dir;
    if (orbitSpd != 0.0f)
    {
        want += leg.targetVel + orbitSpd * vec2(-dir.y, dir.x);
    }
    else
    {
        // Only follows as far as needed to stay in the band
        const float away = glm::dot(leg.targetVel, dir);
        const float part = std::clamp(
            2.0f * std::fabs(gap) / std::max(band, 1e-3f) - 1.0f, 0.0f, 1.0f);
        want += away * gap > 0.0f ? part * away * dir : vec2(0.0f, 0.0f);
    }
    const float wantSpd = glm::length(want);
    return wantSpd > leg.maxSpd ? want * (leg.maxSpd / wantSpd) : want;
}

/**
 * Ships shall fly forwards: speed in another direction than the front (+y) is
 * only built up slowly, until the ship has turned. Existing speed in the
 * wanted direction is kept.
 */
inline vec2 limitSlide(const vec2& want, const vec2& vel)
{
    constexpr float fullCos = 0.94f;   // 20 deg, no limit
    constexpr float slideCos = 0.64f;  // 50 deg, only slideSpd
    constexpr float slideSpd = 5.0f;   // [m/s]
    const float spd = glm::length(want);
    if (spd <= slideSpd)
    {
        return want;
    }
    const float cosFront = want.y / spd;
    if (cosFront >= fullCos)
    {
        return want;
    }
    const float part =
        std::max(0.0f, (cosFront - slideCos) / (fullCos - slideCos));
    const float limit =
        std::max(slideSpd + part * (spd - slideSpd), glm::dot(vel, want) / spd);
    return want * std::min(1.0f, limit / spd);
}

/** True if the node was closer than posError at any time during the last dt */
inline bool
hasPassed(const vec2& toNode, const vec2& vel, float dt, float posError)
{
    const vec2 move = vel * dt;
    const vec2 before = toNode + move;
    const float len2 = glm::dot(move, move);
    const float t = len2 > 1e-9f
                        ? std::clamp(glm::dot(before, move) / len2, 0.0f, 1.0f)
                        : 1.0f;
    return glm::length(before - move * t) <= posError;
}

}  // namespace ecs::nav

#endif
