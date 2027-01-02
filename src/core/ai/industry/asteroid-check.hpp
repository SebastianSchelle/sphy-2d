#ifndef ASTEROID_CHECK_HPP
#define ASTEROID_CHECK_HPP

#include <comp-struct.hpp>
#include <lib-asteroid.hpp>
#include <mod-manager.hpp>

namespace ai
{

/** Big asteroids have to be broken up first, only their parts contain ore */
inline bool isParentAsteroid(const ecs::Asteroid& asteroid,
                             mod::ModManager& modManager)
{
    const auto* data = modManager.getAsteroidLib().getItem(
        gobj::AsteroidHandle(asteroid.asteroidHandle));
    return data && data->type == gobj::AsteroidType::Parent;
}

/**
 * Work without any ore, as a way [m] which can be added to the distance of the
 * asteroid. 0 for fragments, less for parents which are nearly broken up.
 */
inline float calcBreakupWay(const ecs::Asteroid& asteroid,
                            mod::ModManager& modManager)
{
    constexpr float kWayPerVolume = 1.0f;
    return isParentAsteroid(asteroid, modManager)
               ? kWayPerVolume * asteroid.volume
               : 0.0f;
}

}  // namespace ai

#endif
