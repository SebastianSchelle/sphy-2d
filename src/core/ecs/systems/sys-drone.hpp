#ifndef SYS_DRONE_HPP
#define SYS_DRONE_HPP

#include "sys-defs.hpp"
#include <sector.hpp>

namespace ecs
{

struct Hangar;

/**
 * Launches, moves and docks the drones of all ships with an ecs::Hangar. Each
 * ship controls its own drones, they are always in the pool of its sector.
 *
 * Has to run between the movement of the ships and sysBeamPhysics.
 */
void sysDroneImpl(world::Sector* sector, float dt, PtrHandle* ptrHandle);

const System sysDrone = {.name = "sysDrone",
                         .sysFlags = SystemFlags::ActiveSector,
                         .function = sysDroneImpl};

/** All drones in space are lost. Only between the updates of the sectors */
void destroyDrones(PtrHandle* ptrHandle, Hangar& hangar);

}  // namespace ecs

#endif
