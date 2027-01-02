#ifndef HULL_STATE_HPP
#define HULL_STATE_HPP

#include <comp-struct.hpp>
#include <event-dispatcher.hpp>
#include <ptr-handle.hpp>
#include <sector.hpp>

namespace ecs
{

/** Sends the hull and shield points of a ship to the clients */
inline void pushHullState(PtrHandle* ptrHandle,
                          world::Sector* sector,
                          const EntityId& entityId,
                          const Hull& hull)
{
    ptrHandle->events->push(
        {.event = {.time = ptrHandle->simTime,
                   .sectorId = sector->getId(),
                   .data = event::HullState{.entity = entityId,
                                            .hp = hull.hp,
                                            .shield = hull.shield}}});
}

}  // namespace ecs

#endif
