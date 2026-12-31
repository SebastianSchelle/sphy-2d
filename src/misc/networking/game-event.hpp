#ifndef GAME_EVENT_HPP
#define GAME_EVENT_HPP

#include <comp-ident.hpp>
#include <std-inc.hpp>
#include <variant>

/**
 * Game events, shared between server and client.
 *
 * An event is something that happens at an exact point in server time, e.g. a
 * projectile hit. All events of a server tick are sent in one GAME_EVENTS
 * command per client:
 *
 *   n * (u8 type | i64 server time | u32 sector id | type specific data)
 *
 * The client delays them until their time is rendered, see event-queue.hpp.
 */
namespace event
{

struct ProjectileHit
{
    GenericHandle32 handle;  // projectile in the object pool of the sector
    GenericHandle proj;      // projectile library
    vec2 pos;
    vec2 vel;
    ecs::EntityId hitEntity;
};

struct BeamHitStart
{
    GenericHandle32 handle;  // beam in the object pool of the sector
    GenericHandle beam;      // beam library
    vec2 pos;
    ecs::EntityId hitEntity;
};

/** The beam does not hit the entity anymore, or does not exist anymore */
struct BeamHitStop
{
    GenericHandle32 handle;
    GenericHandle beam;
    vec2 pos;  // last hit position
    ecs::EntityId hitEntity;
    long startTime;  // time of the related BeamHitStart
};

/** The index is the type sent to the client, only append */
using Data = std::variant<ProjectileHit, BeamHitStart, BeamHitStop>;

struct Event
{
    long time = 0;  // server time [us]
    uint32_t sectorId = 0;
    Data data;
};

#define SER_EVENT_PROJECTILE_HIT                                               \
    SOBJ(o.handle);                                                            \
    SOBJ(o.proj);                                                              \
    SOBJ(o.pos);                                                               \
    SOBJ(o.vel);                                                               \
    SOBJ(o.hitEntity);
EXT_SER(ProjectileHit, SER_EVENT_PROJECTILE_HIT)
EXT_DES(ProjectileHit, SER_EVENT_PROJECTILE_HIT)

#define SER_EVENT_BEAM_HIT_START                                               \
    SOBJ(o.handle);                                                            \
    SOBJ(o.beam);                                                              \
    SOBJ(o.pos);                                                               \
    SOBJ(o.hitEntity);
EXT_SER(BeamHitStart, SER_EVENT_BEAM_HIT_START)
EXT_DES(BeamHitStart, SER_EVENT_BEAM_HIT_START)

#define SER_EVENT_BEAM_HIT_STOP                                                \
    SOBJ(o.handle);                                                            \
    SOBJ(o.beam);                                                              \
    SOBJ(o.pos);                                                               \
    SOBJ(o.hitEntity);                                                         \
    s.value8b(o.startTime);
EXT_SER(BeamHitStop, SER_EVENT_BEAM_HIT_STOP)
EXT_DES(BeamHitStop, SER_EVENT_BEAM_HIT_STOP)

template <typename S> void writeEvent(S& ser, const Event& ev)
{
    ser.value1b((uint8_t)ev.data.index());
    ser.value8b(ev.time);
    ser.value4b(ev.sectorId);
    std::visit([&ser](const auto& data) { ser.object(data); }, ev.data);
}

template <typename D, size_t I = 0>
bool readEventData(D& des, uint8_t type, Data& data)
{
    if constexpr (I < std::variant_size_v<Data>)
    {
        if (type != I)
        {
            return readEventData<D, I + 1>(des, type, data);
        }
        des.object(data.emplace<I>());
        return true;
    }
    return false;
}

/** Returns false for unknown types, the remaining data is unusable then */
template <typename D> bool readEvent(D& des, Event& ev)
{
    uint8_t type;
    des.value1b(type);
    des.value8b(ev.time);
    des.value4b(ev.sectorId);
    return readEventData(des, type, ev.data);
}

}  // namespace event

#endif
