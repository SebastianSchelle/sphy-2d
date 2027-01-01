#ifndef HIT_AND_RUN_HPP
#define HIT_AND_RUN_HPP

#include <algorithm>
#include <cmath>
#include <std-inc.hpp>

namespace ai
{

/**
 * Attack runs: flies closely past the target with high speed, leaves the range
 * of the weapons, turns and comes back. All positions are relative to the own
 * ship.
 */
class HitAndRun
{
  public:
    enum class Phase : uint8_t
    {
        Attack,
        Run,
    };
    struct Situation
    {
        vec2 toTarget;
        vec2 targetVel;
        vec2 vel;     // of the own ship
        float size;   // of both ships together [m]
        float range;  // of the own weapons [m]
        long time;    // [us]
    };
    /** Node to fly through and the following one */
    struct Course
    {
        vec2 node;
        vec2 next;
        float posError;
    };

    Course update(const Situation& s)
    {
        constexpr float kPassMargin = 30.0f;    // between both ships [m]
        constexpr long kMaxRunTime = 15000000;  // the target is faster [us]
        const float passDist = s.size + kPassMargin;
        const float runDist = passDist + 1.2f * s.range;
        const float dist = glm::length(s.toTarget);
        if (phase == Phase::Attack)
        {
            const bool isPassed =
                glm::dot(s.toTarget, s.vel - s.targetVel) <= 0.0f;
            if (nodeReached || (dist < 2.0f * passDist && isPassed))
            {
                startRun(s, dist);
            }
        }
        else if (nodeReached || dist > runDist
                 || s.time - runStart > kMaxRunTime)
        {
            phase = Phase::Attack;
            side = -side;
        }
        nodeReached = false;

        if (phase == Phase::Run)
        {
            return {.node = s.toTarget + (runDist + 100.0f) * runDir,
                    .next = s.toTarget,
                    .posError = 60.0f};
        }
        // Beside the place where the target will be
        const float spd = std::max(glm::length(s.vel), 50.0f);
        const vec2 aim = s.toTarget + s.targetVel * std::min(dist / spd, 4.0f);
        const float aimDist = glm::length(aim);
        const vec2 dir = aimDist > 1e-3f ? aim / aimDist : vec2(0.0f, 1.0f);
        const vec2 node = aim + side * passDist * vec2(-dir.y, dir.x);
        return {.node = node, .next = node + runDist * dir, .posError = 20.0f};
    }

    /** The ship has passed the node of the last course */
    void setNodeReached()
    {
        nodeReached = true;
    }
    Phase getPhase() const
    {
        return phase;
    }

  private:
    void startRun(const Situation& s, float dist)
    {
        constexpr float kTurn = 0.5f;  // the next run is from another side
        phase = Phase::Run;
        runStart = s.time;
        const float spd = glm::length(s.vel);
        const vec2 away = dist > 1e-3f ? s.toTarget / -dist : vec2(0.0f, 1.0f);
        runDir =
            spd > 10.0f ? smath::rotateVec2(s.vel / spd, side * kTurn) : away;
    }

    Phase phase = Phase::Attack;
    float side = 1.0f;
    vec2 runDir = vec2(0.0f, 1.0f);
    long runStart = 0;
    bool nodeReached = false;
};

}  // namespace ai

#endif
