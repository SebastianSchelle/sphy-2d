#ifndef COMP_TURRET_GROUPS_HPP
#define COMP_TURRET_GROUPS_HPP

#include <std-inc.hpp>

namespace ecs
{

/** What the turrets of a group do */
enum class TurretBehaviour : uint8_t
{
    Auto,    // orders of the current task of the ship, or the player aims
    Attack,  // all enemies in range, the target of the ship first
    Mine,    // all asteroids in range
    Hold,    // does not fire
    Salvage,  // all wrecks in range
    Repair,   // all damaged friends in range
    Count,
};

/** Which enemy is attacked first */
enum class TargetPriority : uint8_t
{
    Nearest,
    Weakest,  // hull and shield
    Strongest,
    Count,
};

struct TurretGroup
{
    static constexpr uint8_t kMinRange = 10;

    TurretBehaviour behaviour = TurretBehaviour::Auto;
    TargetPriority priority = TargetPriority::Nearest;  // only Attack
    // Part of the range which is used, not for Auto and Hold [%]
    uint8_t range = 100;

    bool isValid() const
    {
        return behaviour < TurretBehaviour::Count
               && priority < TargetPriority::Count && range >= kMinRange
               && range <= 100;
    }
    bool operator==(const TurretGroup&) const = default;
};

#define SER_TURRET_GROUP                                                       \
    S1b(o.behaviour);                                                          \
    S1b(o.priority);                                                           \
    S1b(o.range);
EXT_SER(TurretGroup, SER_TURRET_GROUP)
EXT_DES(TurretGroup, SER_TURRET_GROUP)

/**
 * Part of ships whose turret groups were changed, without it all turrets are
 * in the first group and automatic. Only changed by turret-groups.hpp.
 */
struct TurretGroups
{
    static const uint16_t VERSION = 1;
    static constexpr string NAME = "turret-groups";
    static constexpr size_t kMaxGroups = 5;

    struct Slot
    {
        uint8_t group = 0;
        uint8_t autoMode = 0;  // ai::taskdata::Turret::Mode without a group
    };

    std::array<TurretGroup, kMaxGroups> groups;
    vector<Slot> slots;  // same index as Hull::modules

    const TurretGroup& getGroup(size_t module) const
    {
        const size_t idx = module < slots.size() ? slots[module].group : 0;
        return groups[idx < kMaxGroups ? idx : 0];
    }
};

#define SER_TURRET_GROUPS_SLOT                                                 \
    S1b(o.group);                                                              \
    S1b(o.autoMode);
EXT_SER(TurretGroups::Slot, SER_TURRET_GROUPS_SLOT)
EXT_DES(TurretGroups::Slot, SER_TURRET_GROUPS_SLOT)

#define SER_TURRET_GROUPS                                                      \
    for (auto& group : o.groups)                                               \
    {                                                                          \
        SOBJ(group);                                                           \
    }                                                                          \
    SOBJ(o.slots);
EXT_SER(TurretGroups, SER_TURRET_GROUPS)
EXT_DES(TurretGroups, SER_TURRET_GROUPS)

}  // namespace ecs

#endif
