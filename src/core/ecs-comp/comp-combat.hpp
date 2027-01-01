#ifndef COMP_COMBAT_HPP
#define COMP_COMBAT_HPP

#include <std-inc.hpp>

namespace ecs
{

/** How a ship flies while it attacks another one */
enum class AttackTactics : uint8_t
{
    HitAndRun,  // fast passes, turns outside of the weapon range
    Strafe,     // circles in both directions, the front looks at the target
    KeepRange,  // stays where all turrets reach the target, moves rarely
    Broadside,  // circles and shows the side with most turrets
};

/** Position and direction while a target is attacked */
struct Stance
{
    float band = 0.0f;      // the distance can differ that much [m]
    float orbitSpd = 0.0f;  // counter-clockwise, 0: stand [m/s]
    // Of the target, relative to the front [rad]. Same direction as the
    // rotation of the ship.
    float bearing = 0.0f;
};

/** Settings of a ship, used by all tasks which attack */
struct Combat
{
    static const uint16_t VERSION = 1;
    static constexpr string NAME = "combat";

    AttackTactics tactics = AttackTactics::HitAndRun;
};

#define SER_COMBAT S1b(o.tactics);
EXT_SER(Combat, SER_COMBAT)
EXT_DES(Combat, SER_COMBAT)

}  // namespace ecs

#endif
