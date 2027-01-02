#ifndef FUEL_HPP
#define FUEL_HPP

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <std-inc.hpp>

namespace ecs::fuel
{

/**
 * All thrusters have the same efficiency, so only the sum of their thrust
 * counts. The maneuver thrusters push along x, the main thrusters along y.
 * @param thrust  local [N]
 * @param rate    [units of fuel per s and MN]
 * @return        [units]
 */
inline float calcConsumption(const vec2& thrust, float rate, float dt)
{
    return (std::abs(thrust.x) + std::abs(thrust.y)) * 1e-6f * rate * dt;
}

/**
 * The storage only contains whole units, which are taken when they are needed.
 * @param reserve  rest of the unit which is used at the moment, 0..1
 * @param need     [units]
 * @param take     takes up to this number of units from the storage and returns
 *                 how many there were
 * @return         part of the thrust for which there is enough fuel, 0..1
 */
template <typename F> float burn(float& reserve, float need, F&& take)
{
    if (!(need > 0.0f))
    {
        return 1.0f;
    }
    if (reserve < need)
    {
        reserve += float(take((uint32_t)std::ceil(need - reserve)));
    }
    const float used = std::min(reserve, need);
    reserve -= used;
    return used / need;
}

}  // namespace ecs::fuel

#endif
