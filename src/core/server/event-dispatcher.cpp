#include "event-dispatcher.hpp"
#include <algorithm>
#include <comp-phy.hpp>
#include <protocol.hpp>
#include <ptr-handle.hpp>
#include <registry-mapping.hpp>
#include <sector.hpp>
#include <world.hpp>

namespace sphys
{

void EventDispatcher::pushLocal(const ecs::PtrHandle* ptrHandle,
                                uint32_t sectorId,
                                const vec2& pos,
                                float radius,
                                const event::Data& data)
{
    push({.event = {.time = ptrHandle->simTime,
                    .sectorId = sectorId,
                    .data = data},
          .area = EventArea{.pos = pos, .radius = radius}});
}

void EventDispatcher::dispatch(
    const vector<def::ClientInfoHandle>& activeClients,
    con::ItemLib<def::ClientInfo>& clientLib,
    ecs::PtrHandle* ptrHandle,
    ConcurrentQueue<net::CmdQueueData>& sendQueue)
{
    events.clear();
    OutgoingEvent tmp;
    while (queue.try_dequeue(tmp))
    {
        events.push_back(std::move(tmp));
    }
    if (events.empty())
    {
        return;
    }
    for (const auto& handle : activeClients)
    {
        const auto* client = clientLib.getItem(handle);
        if (!client)
        {
            continue;
        }
        // Reliable, a lost event would never be repeated
        prot::MsgComposer mc(net::SendType::TCP,
                             client->connectData.connection);
        for (const auto& ev : events)
        {
            if (ev.clients
                && std::find(ev.clients->begin(), ev.clients->end(), handle)
                       == ev.clients->end())
            {
                continue;
            }
            if (ev.area
                && !isInside(*client, ev.event.sectorId, *ev.area, ptrHandle))
            {
                continue;
            }
            if (!mc.hasData())
            {
                mc.startCommand(prot::cmd::GAME_EVENTS, 0);
            }
            event::writeEvent(*mc.ser, ev.event);
        }
        mc.execute(sendQueue);
    }
}

bool EventDispatcher::isInside(const def::ClientInfo& client,
                               uint32_t sectorId,
                               const EventArea& area,
                               ecs::PtrHandle* ptrHandle) const
{
    auto& world = *ptrHandle->world;
    auto isNear = [&area](const vec2& pos)
    {
        const vec2 d = pos - area.pos;
        return glm::dot(d, d) <= area.radius * area.radius;
    };

    // Distance to the controlled entity
    if (const auto* slot =
            ptrHandle->registryMapping->getEntity(client.activeEntity))
    {
        if (auto* sector = world.getSector(slot->sectorId))
        {
            const auto* tr =
                sector->getRegistry()->getRegistry()->try_get<ecs::Transform>(
                    slot->entity);
            if (tr
                && isNear(world.translateCoords(
                    tr->pos, slot->sectorId, sectorId)))
            {
                return true;
            }
        }
    }

    // Distance to the visible area, if objects are visible in detail
    const auto& view = client.clientViewRect;
    if (view.viewMode == gfx::GameViewMode::ThirdPerson
        || (view.viewMode == gfx::GameViewMode::Map
            && view.zoom > config.realtimeZoomThr))
    {
        const vec2 tl = world.translateCoords(
            view.tl.sectorPos, world.sectorCoordsToId(view.tl.pos), sectorId);
        const vec2 br = world.translateCoords(
            view.br.sectorPos, world.sectorCoordsToId(view.br.pos), sectorId);
        return isNear(glm::clamp(area.pos, glm::min(tl, br), glm::max(tl, br)));
    }
    return false;
}

}  // namespace sphys
