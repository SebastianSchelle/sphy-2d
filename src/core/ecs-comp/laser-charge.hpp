#ifndef LASER_CHARGE_HPP
#define LASER_CHARGE_HPP

#include <algorithm>

namespace ecs
{

/** Used while a laser fires, regenerates as soon as it does not */
struct LaserCharge
{
    // Needed to start [of the full charge], so the beam does not only flicker
    static constexpr float MIN_START = 0.1f;

    /**
     * @param trigger  the laser should fire
     * @param onTime   it can fire with a full charge [s]
     * @param offTime  from empty to full [s], 0: never gets empty
     * @return true if it fires
     */
    bool update(bool trigger, float onTime, float offTime, float dt)
    {
        if (offTime <= 1e-4f)
        {
            *this = {.firing = trigger};
            return firing;
        }
        if (firing)
        {
            used += dt;
            empty = trigger && used >= onTime;
            firing = trigger && !empty;
            return firing;
        }
        used = std::max(0.0f, used - dt * onTime / offTime);
        empty = empty && trigger && used > 0.0f;
        firing = trigger && !empty && used <= (1.0f - MIN_START) * onTime;
        return firing;
    }

    float used = 0.0f;  // fire time since the charge was full [s]
    bool firing = false;
    // Fired until it was empty. Waits for the full charge as long as the
    // trigger is held.
    bool empty = false;
};

}  // namespace ecs

#endif
