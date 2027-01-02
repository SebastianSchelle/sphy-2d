#include "sys-shield.hpp"
#include <algorithm>
#include <comp-struct.hpp>
#include <event-dispatcher.hpp>
#include <mod-manager.hpp>

namespace ecs
{

void sysShieldImpl(world::Sector* sector, float dt, PtrHandle* ptrHandle)
{
    // Each step is sent to the clients, not all ships in the same tick
    constexpr uint32_t kInterval = 30;
    if (ptrHandle->shieldRecharge <= 0.0f)
    {
        return;
    }
    sector->getRegistry()->getRegistry()->view<EntityId, Hull>().each(
        [&](const EntityId& id, Hull& hull)
        {
            if ((ptrHandle->frameCnt + id.index) % kInterval != 0
                || hull.hp <= 0.0f
                || ptrHandle->simTime - hull.lastHit < ptrHandle->shieldDelay)
            {
                return;
            }
            const auto* data = ptrHandle->modManager->getHullLib().getItem(
                gobj::HullHandle(hull.hullHandle));
            if (!data || hull.shield >= data->shieldpoints)
            {
                return;
            }
            hull.shield =
                std::min(data->shieldpoints,
                         hull.shield
                             + data->shieldpoints * ptrHandle->shieldRecharge
                                   * dt * float(kInterval));
            ptrHandle->events->push(
                {.event = {.time = ptrHandle->simTime,
                           .sectorId = sector->getId(),
                           .data = event::HullState{.entity = id,
                                                    .hp = hull.hp,
                                                    .shield = hull.shield}}});
        });
}

}  // namespace ecs
