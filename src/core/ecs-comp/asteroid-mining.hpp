#ifndef ASTEROID_MINING_HPP
#define ASTEROID_MINING_HPP

#include <cstdint>

namespace ecs
{

/** Volume which is harvested at once */
constexpr float kHarvestUnit = 10.0f;

/**
 * Removes dmg from the volume of an asteroid, 0: it is destroyed.
 *
 * The damage of a single tick is often too small to be subtracted from a large
 * volume (float precision). So it is collected in progress and only removed in
 * whole units.
 * @return number of harvested units
 */
inline uint32_t mineVolume(float& volume, float& progress, float dmg)
{
    progress += dmg;
    uint32_t units = 0;
    while (progress >= kHarvestUnit && volume > 0.0f)
    {
        progress -= kHarvestUnit;
        volume -= kHarvestUnit;
        ++units;
    }
    if (volume <= progress)
    {
        volume = 0.0f;
    }
    return units;
}

}  // namespace ecs

#endif
