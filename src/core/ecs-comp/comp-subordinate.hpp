#ifndef COMP_SUBORDINATE_HPP
#define COMP_SUBORDINATE_HPP

#include "comp-ident.hpp"
#include <formation-def.hpp>
#include <optional>
#include <std-inc.hpp>

namespace ecs
{

/** What a subordinate does as long as it has no other orders */
enum class Occupation : uint8_t
{
    Idle,
    Escort,         // takes a position in the formation of its superior
    SectorMine,     // mines asteroids in the sector
    SectorCollect,  // collects items in the sector
    SectorPatrol,
    Hunt,            // attacks all enemies in the sector
    SectorSalvage,   // salvages wrecks in the sector
    SectorRepair,    // repairs ships in the sector, comrades first
    SectorResupply,  // as SectorRepair, delivers fuel
};

/** Reaction of an escort to enemies, it always shoots at the ones in range */
enum class EscortBehaviour : uint8_t
{
    Hold,       // never leaves the formation
    Defend,     // attacks enemies which get close to the superior
    Intercept,  // attacks enemies in the whole area the escorts can go to
};

struct Subordinate
{
    EntityId id;
    Occupation occupation = Occupation::Escort;
    EscortBehaviour behaviour = EscortBehaviour::Defend;
};

#define SER_SUBORDINATE                                                        \
    SOBJ(o.id);                                                                \
    S1b(o.occupation);                                                         \
    S1b(o.behaviour);
EXT_SER(Subordinate, SER_SUBORDINATE)
EXT_DES(Subordinate, SER_SUBORDINATE)

/**
 * For ships and stations. Only changed by the functions of subordinates.hpp,
 * which also keep the Superior of the other ships up to date.
 */
struct Subordinates
{
    static const uint16_t VERSION = 2;
    static constexpr string NAME = "subordinates";
    static constexpr float DEFAULT_MAX_DIST = 2000.0f;

    vector<Subordinate> list;
    def::Formation formation;  // its distances are calculated from margin
    float margin = 25.0f;      // between two ships of the formation [m]
    // Escorts which are farther away return to the formation [m]
    float maxDist = DEFAULT_MAX_DIST;

    const Subordinate* find(const EntityId& id) const
    {
        for (const auto& sub : list)
        {
            if (sub.id == id)
            {
                return &sub;
            }
        }
        return nullptr;
    }
    /** Escorts take the slots in the order of the list */
    std::optional<uint32_t> getSlot(const EntityId& id) const
    {
        uint32_t slot = 0;
        for (const auto& sub : list)
        {
            if (sub.occupation != Occupation::Escort)
            {
                continue;
            }
            if (sub.id == id)
            {
                return slot;
            }
            ++slot;
        }
        return std::nullopt;
    }
};

#define SER_SUBORDINATES                                                       \
    SOBJ(o.list);                                                              \
    S1b(o.formation.type);                                                     \
    S4b(o.formation.leadDist);                                                 \
    S4b(o.formation.spacing);                                                  \
    S4b(o.margin);                                                             \
    S4b(o.maxDist);
EXT_SER(Subordinates, SER_SUBORDINATES)
EXT_DES(Subordinates, SER_SUBORDINATES)

/** Part of each subordinate */
struct Superior
{
    static const uint16_t VERSION = 1;
    static constexpr string NAME = "superior";

    EntityId id;
};

#define SER_SUPERIOR SOBJ(o.id);
EXT_SER(Superior, SER_SUPERIOR)
EXT_DES(Superior, SER_SUPERIOR)

}  // namespace ecs

#endif
