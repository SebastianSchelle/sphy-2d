#ifndef COMBAT_STANCE_HPP
#define COMBAT_STANCE_HPP

#include <algorithm>
#include <cmath>
#include <comp-combat.hpp>
#include <std-inc.hpp>

namespace ai
{

/** Angles in which a turret can shoot, relative to the front of the ship */
struct TurretArc
{
    float mount;  // rotation of the turret at the angle 0 [rad]
    float min;    // [rad]
    float max;

    bool covers(float bearing) const
    {
        constexpr float kMargin = 0.1f;  // [rad], the ship is never exact
        return smath::isFullCircle(min, max)
               || (smath::angleInLimits(bearing - kMargin - mount, min, max)
                   && smath::angleInLimits(
                       bearing + kMargin - mount, min, max));
    }
};

/**
 * Direction to show to the target, so that most turrets can shoot.
 * @param preferred  used if several ones are equal [rad], 0 is the front
 * @param maxOffset  how far it can differ from preferred [rad]
 */
inline float
chooseBearing(const vector<TurretArc>& arcs, float preferred, float maxOffset)
{
    constexpr float kStep = M_PIf / 12.0f;
    float best = preferred;
    ptrdiff_t bestNum = -1;
    for (float offset = 0.0f; offset <= maxOffset + 1e-3f; offset += kStep)
    {
        for (const float bearing : {preferred + offset, preferred - offset})
        {
            const auto num =
                std::ranges::count_if(arcs,
                                      [bearing](const TurretArc& arc)
                                      { return arc.covers(bearing); });
            if (num > bestNum)
            {
                bestNum = num;
                best = bearing;
            }
        }
    }
    return best;
}

/** Chooses distance, direction and movement for all tactics but HitAndRun */
class CombatStance
{
  public:
    struct Situation
    {
        vec2 toTarget;  // from the ship
        float rot;      // of the ship
        float size;     // of both ships together [m]
        float range;    // of the turret with the shortest one [m]
        vec2 maxAcc;    // maneuver and main thrusters [m/s^2]
        long time;      // [us]
        ecs::AttackDistance distance = ecs::AttackDistance::Medium;
    };
    struct Result
    {
        float dist;  // between the centers [m]
        ecs::Stance stance;
    };

    /** @param seed  different for each ship */
    Result update(ecs::AttackTactics tactics,
                  const Situation& s,
                  const vector<TurretArc>& arcs,
                  uint32_t seed)
    {
        using ecs::AttackTactics;
        constexpr float kHalfPi = 0.5f * M_PIf;
        constexpr float kMargin = 30.0f;  // between both ships [m]
        const bool keepRange = tactics == AttackTactics::KeepRange;
        const float band = (keepRange ? 0.15f : 0.05f) * s.range;
        Result result{.dist = std::max(getRangePart(s.distance) * s.range,
                                       s.size + kMargin + band),
                      .stance = {.band = band}};
        auto& stance = result.stance;
        if (keepRange)
        {
            stance.bearing = chooseBearing(arcs, 0.0f, M_PIf);
            return result;
        }
        if (side == 0.0f)
        {
            // Broadside: the side which is closer to the target already
            const float current = smath::angleError(
                std::atan2(-s.toTarget.x, s.toTarget.y), s.rot);
            side = tactics == AttackTactics::Broadside
                       ? (current >= 0.0f ? 1.0f : -1.0f)
                       : (seed % 2 ? 1.0f : -1.0f);
            random = seed;
        }
        if (tactics == AttackTactics::Broadside)
        {
            const float left = chooseBearing(arcs, kHalfPi, 0.25f * M_PIf);
            const float right = chooseBearing(arcs, -kHalfPi, 0.25f * M_PIf);
            const auto count = [&arcs](float bearing)
            {
                return std::ranges::count_if(arcs,
                                             [bearing](const TurretArc& arc)
                                             { return arc.covers(bearing); });
            };
            const auto diff = count(left) - count(right);
            if (diff != 0)
            {
                side = diff > 0 ? 1.0f : -1.0f;
            }
            stance.bearing = side > 0.0f ? left : right;
            // Forwards, the maneuver thrusters hold the ship on the circle
            stance.orbitSpd =
                -side * calcOrbitSpd(s.maxAcc.x, result.dist, 40.0f);
            return result;
        }
        // The other direction from time to time, so it is hard to hit
        if (s.time >= nextChange)
        {
            random = random * 1664525u + 1013904223u;
            side = nextChange == 0 ? side : -side;
            constexpr long kMinTime = 5000000;  // [us]
            constexpr long kRandomTime = 6000000;
            nextChange =
                s.time + kMinTime + long(random >> 16) * kRandomTime / 65536;
        }
        stance.bearing = chooseBearing(arcs, 0.0f, 0.25f * M_PIf);
        stance.orbitSpd = side * calcOrbitSpd(s.maxAcc.y, result.dist, 60.0f);
        return result;
    }

  private:
    /** Part of the weapon range, the band of the tactics has to fit into it */
    static float getRangePart(ecs::AttackDistance distance)
    {
        switch (distance)
        {
            case ecs::AttackDistance::Close:
                return 0.45f;
            case ecs::AttackDistance::Far:
                return 0.85f;
            default:
                return 0.75f;
        }
    }

    /** With enough thrust left to correct the distance */
    static float calcOrbitSpd(float acc, float dist, float maxSpd)
    {
        return std::min(maxSpd, std::sqrt(0.3f * acc * dist));
    }

    float side = 0.0f;  // not chosen yet
    uint32_t random = 0;
    long nextChange = 0;  // [us]
};

}  // namespace ai

#endif
