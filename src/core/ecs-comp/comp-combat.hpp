#ifndef COMP_COMBAT_HPP
#define COMP_COMBAT_HPP

#include <comp-turret-groups.hpp>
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

/** To the target, all tactics but HitAndRun. Part of the weapon range. */
enum class AttackDistance : uint8_t
{
    Close,
    Medium,
    Far,
};

/** To close enemies, while the ship does something else than fighting */
enum class EnemyReaction : uint8_t
{
    Ignore,
    Shoot,   // goes on with its task, the turrets fire at enemies in range
    Attack,  // attacks them and goes on with its task afterwards
    Flee,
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
    static const uint16_t VERSION = 2;
    static constexpr string NAME = "combat";
    static constexpr float kMinRadius = 100.0f;
    static constexpr float kMaxRadius = 10000.0f;

    AttackTactics tactics = AttackTactics::HitAndRun;
    AttackDistance distance = AttackDistance::Medium;
    TargetPriority priority = TargetPriority::Nearest;  // not for orders
    EnemyReaction reaction = EnemyReaction::Ignore;
    float radius = 1000.0f;  // enemies inside are close [m]
    // Flees from close enemies and does not attack anymore if the hull points
    // are below, 0: never [%]
    uint8_t retreatHull = 0;

    bool isValid() const
    {
        return tactics <= AttackTactics::Broadside
               && distance <= AttackDistance::Far
               && priority < TargetPriority::Count
               && reaction <= EnemyReaction::Flee && radius >= kMinRadius
               && radius <= kMaxRadius && retreatHull <= 100;
    }
    bool operator==(const Combat&) const = default;
};

#define SER_COMBAT                                                             \
    S1b(o.tactics);                                                            \
    S1b(o.distance);                                                           \
    S1b(o.priority);                                                           \
    S1b(o.reaction);                                                           \
    S4b(o.radius);                                                             \
    S1b(o.retreatHull);
EXT_SER(Combat, SER_COMBAT)
EXT_DES(Combat, SER_COMBAT)

}  // namespace ecs

#endif
