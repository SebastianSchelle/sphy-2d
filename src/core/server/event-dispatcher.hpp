#ifndef EVENT_DISPATCHER_HPP
#define EVENT_DISPATCHER_HPP

#include <client-def.hpp>
#include <concurrentqueue.h>
#include <game-event.hpp>
#include <item-lib.hpp>
#include <net-shared.hpp>
#include <optional>
#include <std-inc.hpp>

namespace ecs
{
struct PtrHandle;
}

namespace sphys
{

/** Restricts an event to clients close to pos (in the sector of the event) */
struct EventArea
{
    vec2 pos;
    float radius;
};

struct OutgoingEvent
{
    event::Event event;
    // Local event if set, global event otherwise
    std::optional<EventArea> area;
    // Only these clients if set, broadcast otherwise
    std::optional<vector<def::ClientInfoHandle>> clients;
};

/** Collects events during a tick and sends them bundled to the clients */
class EventDispatcher
{
  public:
    struct Config
    {
        float projectileHitRadius = 1000.0f;
        float beamHitRadius = 1000.0f;
        float turretFireRadius = 1000.0f;  // also for all data of beams
        float thrusterRadius = 1000.0f;  // for ships with active thrusters
        float collisionRadius = 1000.0f;
        float realtimeZoomThr = 0.05f;
    };
    Config config;

    /** May be called from any thread */
    void push(const OutgoingEvent& ev)
    {
        queue.enqueue(ev);
    }
    /** Event for all clients close to pos, at the current server time */
    void pushLocal(const ecs::PtrHandle* ptrHandle,
                   uint32_t sectorId,
                   const vec2& pos,
                   float radius,
                   const event::Data& data);
    /** Sends and removes all events, one message per client */
    void dispatch(const vector<def::ClientInfoHandle>& activeClients,
                  con::ItemLib<def::ClientInfo>& clientLib,
                  ecs::PtrHandle* ptrHandle,
                  ConcurrentQueue<net::CmdQueueData>& sendQueue);

  private:
    bool isInside(const def::ClientInfo& client,
                  uint32_t sectorId,
                  const EventArea& area,
                  ecs::PtrHandle* ptrHandle) const;

    ConcurrentQueue<OutgoingEvent> queue;
    vector<OutgoingEvent> events;
};

}  // namespace sphys

#endif
