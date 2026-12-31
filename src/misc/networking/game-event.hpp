#ifndef GAME_EVENT_HPP
#define GAME_EVENT_HPP

#include <comp-ident.hpp>
#include <comp-phy.hpp>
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

/** A turret fired a projectile. Beams have BeamStart and BeamStop instead. */
struct TurretFire
{
    GenericHandle turret;  // module library
    vec2 pos;              // barrel exit
    vec2 dir;              // unit vector
};

/** A turret switched on a beam */
struct BeamStart
{
    GenericHandle32 handle;  // beam in the object pool of the sector
    GenericHandle turret;    // module library
    vec2 pos;                // barrel exit
    vec2 dir;                // unit vector
};

/** The beam was switched off or its ship does not exist anymore */
struct BeamStop
{
    GenericHandle32 handle;
    GenericHandle turret;
    vec2 pos;
    vec2 dir;
    long startTime;  // time of the related BeamStart
};

/** Two objects (ships, asteroids, stations, ...) started to touch */
struct Collision
{
    ecs::EntityId ent1;
    ecs::EntityId ent2;
    // The client may not know the entities, so their types are sent, too
    ecs::CollisionLayer type1 = ecs::CollisionLayer::All;
    ecs::CollisionLayer type2 = ecs::CollisionLayer::All;
    vec2 pos;
    float speed;   // approaching speed of the surfaces [m/s]
    float energy;  // kinetic energy of this movement
};

/** The index is the type sent to the client, only append */
using Data = std::variant<ProjectileHit,
                          BeamHitStart,
                          BeamHitStop,
                          TurretFire,
                          BeamStart,
                          BeamStop,
                          Collision>;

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

#define SER_EVENT_TURRET_FIRE                                                  \
    SOBJ(o.turret);                                                            \
    SOBJ(o.pos);                                                               \
    SOBJ(o.dir);
EXT_SER(TurretFire, SER_EVENT_TURRET_FIRE)
EXT_DES(TurretFire, SER_EVENT_TURRET_FIRE)

#define SER_EVENT_BEAM_START                                                   \
    SOBJ(o.handle);                                                            \
    SOBJ(o.turret);                                                            \
    SOBJ(o.pos);                                                               \
    SOBJ(o.dir);
EXT_SER(BeamStart, SER_EVENT_BEAM_START)
EXT_DES(BeamStart, SER_EVENT_BEAM_START)

#define SER_EVENT_BEAM_STOP                                                    \
    SOBJ(o.handle);                                                            \
    SOBJ(o.turret);                                                            \
    SOBJ(o.pos);                                                               \
    SOBJ(o.dir);                                                               \
    s.value8b(o.startTime);
EXT_SER(BeamStop, SER_EVENT_BEAM_STOP)
EXT_DES(BeamStop, SER_EVENT_BEAM_STOP)

#define SER_EVENT_COLLISION                                                    \
    SOBJ(o.ent1);                                                              \
    SOBJ(o.ent2);                                                              \
    s.value1b(o.type1);                                                        \
    s.value1b(o.type2);                                                        \
    SOBJ(o.pos);                                                               \
    S4b(o.speed);                                                              \
    S4b(o.energy);
EXT_SER(Collision, SER_EVENT_COLLISION)
EXT_DES(Collision, SER_EVENT_COLLISION)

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
