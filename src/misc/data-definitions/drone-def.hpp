#ifndef DRONE_DEF_HPP
#define DRONE_DEF_HPP

#include <magic_enum/magic_enum.hpp>
#include <std-inc.hpp>

namespace def
{

/** What a drone is made for. Each ship has one behaviour per type. */
enum class DroneType : uint8_t
{
    Mining,   // asteroids
    Salvage,  // wrecks
    Combat,   // ships of other factions
    Freight,  // items in space, for the storage of the ship
    Repair,   // ships of the same faction, also its own one. Has to touch them
    NumDroneTypes,
};

/** Others have tools which need contact */
inline bool usesBeam(DroneType type)
{
    return type != DroneType::Freight && type != DroneType::Repair;
}

/** Set by the mothership for all of its drones of a type */
enum class DroneBehaviour : uint8_t
{
    Work,  // leave the ship as soon as there is something to do in range
    Dock,  // return to the ship and stay there
    Count,
};

}  // namespace def

EXT_FMT(def::DroneType, "{}", magic_enum::enum_name(o));
EXT_FMT(def::DroneBehaviour, "{}", magic_enum::enum_name(o));

#endif
