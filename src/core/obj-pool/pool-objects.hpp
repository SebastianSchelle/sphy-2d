#ifndef POOL_OBJECTS_HPP
#define POOL_OBJECTS_HPP

#include "comp-ident.hpp"
#include "comp-phy.hpp"
#include "comp-struct.hpp"
#include "free-vector.hpp"
#include "lib-projectile.hpp"
#include "std-inc.hpp"

namespace opool
{

struct Projectile
{
    ecs::Transform transform;
    ecs::EntityId collExcept;
    gobj::ProjectileHandle proj;
    vec2 vel;
    float lifetimeMax;
    float lifetime = 0.0f;
    // Of the shooter, which may not exist anymore when something is hit
    GenericHandle faction = GenericHandle::Invalid();
};
using ProjectileHandle = typename con::FreeVec<Projectile>::Handle;

/** Who is allowed to collect an item. Times are server times [us]. */
struct ItemClaim
{
    // A beam has to grab the item again within this time. So nobody has to
    // release it, e.g. if the ship is destroyed or leaves the sector.
    static constexpr long kGrabTime = 500000;

    GenericHandle faction = GenericHandle::Invalid();
    long reservedUntil = 0;
    ecs::EntityId grabbedBy = ecs::EntityId::Invalid();
    long grabbedUntil = 0;
    long blockedUntil = 0;
    // Is pushed to this ship by the beam of another one, see ecs::Collector
    ecs::EntityId recipient = ecs::EntityId::Invalid();
    long recipientUntil = 0;

    /** For a faction, e.g. because it has mined the item */
    void reserve(const GenericHandle& forFaction, long now, long duration)
    {
        if (forFaction != GenericHandle::Invalid() && duration > 0)
        {
            faction = forFaction;
            reservedUntil = now + duration;
        }
    }
    /** By the tractor beam of a ship, has to be repeated */
    void grab(const ecs::EntityId& ship, long now)
    {
        grabbedBy = ship;
        grabbedUntil = now + kGrabTime;
    }
    /** For everyone, e.g. ejected cargo would be collected again at once */
    void block(long now, long duration)
    {
        blockedUntil = now + duration;
    }
    bool isReserved(long now) const
    {
        return now < reservedUntil;
    }
    bool isGrabbed(long now) const
    {
        return now < grabbedUntil;
    }
    /** As grab(), only this ship can take it. Ignores its collect filter */
    void deliver(const ecs::EntityId& ship, long now)
    {
        recipient = ship;
        recipientUntil = now + kGrabTime;
    }
    void endDelivery()
    {
        recipientUntil = 0;
        grabbedUntil = 0;
    }
    bool isDeliveredTo(const ecs::EntityId& ship, long now) const
    {
        return now < recipientUntil && ship == recipient;
    }
    bool canCollect(const ecs::EntityId& ship,
                    const GenericHandle& shipFaction,
                    long now) const
    {
        if (now < recipientUntil)
        {
            return ship == recipient;
        }
        return (!isReserved(now) || shipFaction == faction)
               && (!isGrabbed(now) || ship == grabbedBy) && now >= blockedUntil;
    }
};

struct Item
{
    static constexpr float kDrag = 5.0f;        // [m/s^2]
    static constexpr float kDriftDrag = 0.05f;  // below driftSpd
    static constexpr int32_t INVALID_PROXY_ID = -1;
    static constexpr float ITEM_TEX_SIZE = 0.5f * 15.0f * gfx::kTexturePixelToWorld;
    static constexpr vec2 HalfSize = vec2(ITEM_TEX_SIZE, ITEM_TEX_SIZE);

    ecs::Transform transform;
    gobj::ItemHandle item;
    uint32_t quantity;
    vec2 vel;
    ecs::EntityId collExcept;
    float lifetimeMax;
    float lifetime = 0.0f;
    int32_t proxyId = INVALID_PROXY_ID;
    ItemClaim claim;
    // Slower items drift for a long time, e.g. ejected cargo [m/s]
    float driftSpd = 0.0f;
};
using ItemHandle = typename con::FreeVec<Item>::Handle;

struct Beam
{
    ecs::Transform origin;
    vec2 point2;
    ecs::EntityId collExcept;
    gobj::BeamHandle beam;
    // Currently hit entity
    ecs::EntityId hitEntity = ecs::EntityId::Invalid();
    // Module library handle of the turret and the server time [us] when the
    // beam was switched on. Invalid for beams without turret (collectors).
    GenericHandle turret = {0, 0};
    long startTime = 0;
    GenericHandle faction = GenericHandle::Invalid();  // of the ship
};
using BeamHandle = typename con::FreeVec<Beam>::Handle;

}  // namespace opool

#endif