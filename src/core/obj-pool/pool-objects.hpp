#ifndef POOL_OBJECTS_HPP
#define POOL_OBJECTS_HPP

#include "comp-ident.hpp"
#include "comp-phy.hpp"
#include "comp-struct.hpp"
#include "free-vector.hpp"
#include "lib-drone.hpp"
#include "lib-projectile.hpp"
#include "std-inc.hpp"
#include <cmath>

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

/**
 * Drone in space, always in the sector of its mothership. Docked ones are only
 * a number in ecs::Hangar. Moved by sysDrone, which also handles collisions
 * with entities. Shots of other factions hit their collider.
 */
struct Drone
{
    enum class State : uint8_t
    {
        Launching,  // on the way out of the bay, its systems are off
        Working,
        Returning,  // flies around the ship until the slot of a bay is free
        Landing,    // flies to the outer end of the way, the slot is reserved
        Docking,    // as Launching, into the bay
    };

    ecs::Transform transform;
    vec2 vel = vec2(0.0f);
    gobj::DroneHandle type = gobj::DroneHandle::Invalid();
    ecs::EntityId mothership = ecs::EntityId::Invalid();
    State state = State::Launching;
    uint8_t bay = 0;           // index in ecs::Hangar::bays
    vec2 bayPos = vec2(0.0f);  // on the way, in the space of the ship [m]
    bool below = false;        // drawn below the ships
    ecs::EntityId target = ecs::EntityId::Invalid();
    float angle = 0.0f;     // of the position, seen from the target [rad]
    float standoff = 0.0f;  // to the center of the target [m]
    BeamHandle beam = BeamHandle::Invalid();
    GenericHandle faction = GenericHandle::Invalid();  // of the ship
    float health = 1.0f;   // hit points, destroyed by sysDrone at 0
    float battery = 1.0f;  // 0..1
    // Waits for a free slot: next position, relative to the ship [m]
    vec2 waitPos = vec2(0.0f);
    float waitTime = 0.0f;  // until the next one [s]
    // Flies around this one
    ecs::EntityId obstacle = ecs::EntityId::Invalid();
    bool touches = false;  // collided in the last update
    gobj::RaceHandle race = gobj::RaceHandle::Invalid();  // of the ship
    // Repair drones: point of the hull where it works, in the space of the
    // target, until it takes another one [s]
    vec2 weldPos = vec2(0.0f);
    float weldTime = 0.0f;
    float contactTime = 0.0f;  // > 0: touches the target [s]
    // Freight drones: the item it flies to, and how long it tries it [s]
    ItemHandle item = ItemHandle::Invalid();
    float itemTime = 0.0f;
    bool grabsItem = false;                       // it is close, see ItemClaim
    ItemHandle skipItem = ItemHandle::Invalid();  // could not be reached
    struct Cargo
    {
        gobj::ItemHandle item;
        uint32_t quantity;
    };
    vector<Cargo> cargo;
    // Collider, only while it is not on the way into or out of a bay
    static constexpr int32_t INVALID_PROXY_ID = -1;
    int32_t proxyId = INVALID_PROXY_ID;

    bool hasCollider() const
    {
        return proxyId > INVALID_PROXY_ID;
    }
    /**
     * Shot of another faction
     * @param way   of the shot
     * @param time  0..1, part of the way until it hits
     */
    bool isHit(const vec2& start,
               const vec2& way,
               float radius,
               const GenericHandle& shooter,
               float& time) const
    {
        if (!hasCollider() || health <= 0.0f || shooter == faction)
        {
            return false;
        }
        // Nearest intersection with a circle
        const vec2 diff = start - transform.pos;
        const float a = glm::dot(way, way);
        const float b = glm::dot(diff, way);
        const float c = glm::dot(diff, diff) - radius * radius;
        const float root = b * b - a * c;
        if (c <= 0.0f)
        {
            time = 0.0f;
            return true;
        }
        if (a <= 0.0f || root < 0.0f)
        {
            return false;
        }
        time = (-b - std::sqrt(root)) / a;
        return time >= 0.0f && time <= 1.0f;
    }
};
using DroneHandle = typename con::FreeVec<Drone>::Handle;

}  // namespace opool

#endif