#ifndef DRONE_ORDERS_HPP
#define DRONE_ORDERS_HPP

#include <hangar-tool.hpp>
#include <sector.hpp>
#include <task-system.hpp>

namespace ai
{

/** True if the ship has drones of this type which are allowed to work */
inline bool canUseDrones(TaskFunArgs* args, def::DroneType type)
{
    const auto* hangar =
        args->sector->getRegistry()->getRegistry()->try_get<ecs::Hangar>(
            args->entity);
    return hangar && hangar->getBehaviour(type) == def::DroneBehaviour::Work
           && mod::hasDrones(*args->ptrHandle->modManager, *hangar, type);
}

/**
 * Drones choose their targets on their own, they start with this one as soon as
 * it is in range. Has to be repeated before the time is over.
 */
inline void
orderDrones(TaskFunArgs* args, const ecs::EntityId& target, uint32_t frames)
{
    if (auto* hangar =
            args->sector->getRegistry()->getRegistry()->try_get<ecs::Hangar>(
                args->entity))
    {
        hangar->preferred = target;
        hangar->preferredUntil = args->ptrHandle->frameCnt + frames;
    }
}

}  // namespace ai

#endif
