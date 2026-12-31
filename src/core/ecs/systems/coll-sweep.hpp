#ifndef COLL_SWEEP_HPP
#define COLL_SWEEP_HPP

#include <aabb-tree.hpp>
#include <algorithm>
#include <std-inc.hpp>

namespace ecs
{

struct SweepParams
{
    float cone;         // max. speed of other objects covered by the sweep
    float overlap;      // step length, relative to the box size
    float minStep;      // min. duration covered by a box [s]
    float timeHorizon;  // [s]
};

constexpr int kMaxSweepBoxes = 10;

struct SweepBoxes
{
    con::AABB boxes[kMaxSweepBoxes];
    int count = 0;
};

/**
 * Covers the path of an object with boxes. Every object which is currently
 * outside of all boxes and not faster than params.cone cannot touch aabb within
 * the time horizon.
 *
 * Each box contains the object during the time interval [t0, t1], grown by the
 * distance others can travel until t1.
 */
inline SweepBoxes calculateSweep(const con::AABB& aabb,
                                 const vec2& vel,
                                 const SweepParams& params)
{
    SweepBoxes res;
    const float spd = glm::length(vel);
    const float size =
        std::max(aabb.upper.x - aabb.lower.x, aabb.upper.y - aabb.lower.y);
    const float relSpd = spd - params.overlap * params.cone;
    float t0 = 0.0f;
    while (t0 < params.timeHorizon)
    {
        // If the cone grows faster than the object moves there is no next box
        // to step to, a single box up to the horizon covers everything.
        float t1 = params.timeHorizon;
        if (relSpd > 1e-3f && res.count < kMaxSweepBoxes - 1)
        {
            t1 = std::max((spd * t0 + params.overlap * size) / relSpd,
                          t0 + std::max(params.minStep, 1e-3f));
            t1 = std::min(t1, params.timeHorizon);
        }
        const vec2 d0 = vel * t0;
        const vec2 d1 = vel * t1;
        const vec2 grow(params.cone * t1, params.cone * t1);
        res.boxes[res.count++] = {
            .lower = aabb.lower + con::minVec(d0, d1) - grow,
            .upper = aabb.upper + con::maxVec(d0, d1) + grow,
        };
        t0 = t1;
    }
    return res;
}

}  // namespace ecs

#endif
