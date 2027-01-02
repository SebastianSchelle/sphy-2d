#include "sys-drone.hpp"
#include <algorithm>
#include <array>
#include <asteroid-check.hpp>
#include <cmath>
#include <comp-collect-filter.hpp>
#include <comp-hangar.hpp>
#include <comp-phy.hpp>
#include <comp-storage.hpp>
#include <comp-struct.hpp>
#include <event-dispatcher.hpp>
#include <hull-state.hpp>
#include <item-burst.hpp>
#include <limits>
#include <mod-manager.hpp>
#include <optional>
#include <rand-gen.hpp>
#include <target-tracker.hpp>
#include <world.hpp>
#include <wreck.hpp>

namespace ecs
{

using opool::Drone;
using State = Drone::State;

namespace
{

constexpr uint32_t kSearchInterval = 30;  // for targets and bays [frames]
constexpr float kBaySpeed = 6.0f;         // on the way in and out [m/s]
constexpr float kCaptureDist = 1.5f;      // to the outer end of the way [m]
constexpr float kCaptureSpeed = 5.0f;     // relative to the ship [m/s]
constexpr float kLandingDist = 40.0f;     // reserves a slot [m]
// Returning drones with less than this do not look for work again
constexpr float kMinBattery = 0.3f;
// Distance to the surface of the target, part of the range of the beam
constexpr float kWorkDist = 0.5f;

/** The one which launches the drones */
struct Ship
{
    EntityId id;
    Hangar& hangar;
    const gobj::Hull& hull;
    Transform transform;
    PhysicsBody body;
    GenericHandle faction;
    float size;                   // [m]
    Storage* storage;             // nullptr: none
    const CollectFilter* filter;  // nullptr: collects everything
};

struct Target
{
    vec2 pos;
    vec2 vel;
    float size;  // [m]
};

/** Of a launch slot, in the space of the ship */
struct BayWay
{
    vec2 from;   // inside of the ship, or above it
    vec2 to;     // outer end, here the drones are independent
    vec2 dir;    // unit vector, to the outer side
    bool below;  // vehicles are inside of the ship
};

/** Position of something with the front (+y) in the given direction */
float calcHeading(const vec2& dir)
{
    return std::atan2(-dir.x, dir.y);
}

const gobj::mdata::Hangar*
getBayData(PtrHandle* ptrHandle, const Ship& ship, size_t bay)
{
    const auto* module =
        bay < ship.hangar.bays.size()
            ? ptrHandle->modManager->getModuleLib().getItem(
                  gobj::ModuleHandle(ship.hangar.bays[bay].module))
            : nullptr;
    return module ? std::get_if<gobj::mdata::Hangar>(&module->data) : nullptr;
}

/** See mdata::Hangar */
std::optional<BayWay>
calcBayWay(PtrHandle* ptrHandle, const Ship& ship, size_t bay)
{
    const auto* data = getBayData(ptrHandle, ship, bay);
    const size_t slot = data ? ship.hangar.bays[bay].slot : 0;
    if (!data || slot >= ship.hull.slots.size())
    {
        return std::nullopt;
    }
    const auto& mount = ship.hull.slots[slot];
    BayWay way{.from = mount.pos, .below = data->isBay};
    if (data->isBay)
    {
        way.from += smath::rotateVec2(data->launchFrom, mount.rot);
        way.dir = smath::rotateVec2(vec2(1.0f, 0.0f), mount.rot);
    }
    else
    {
        way.dir = vec2(mount.pos.x < 0.0f ? -1.0f : 1.0f, 0.0f);
    }
    // To the bounding box of the hull
    const vec2 half = 0.5f * ship.hull.size;
    float inside = std::numeric_limits<float>::max();
    for (int i = 0; i < 2; ++i)
    {
        if (std::abs(way.dir[i]) > 1e-3f)
        {
            const float side = way.dir[i] > 0.0f ? half[i] : -half[i];
            inside = std::min(inside, (side - way.from[i]) / way.dir[i]);
        }
    }
    way.to =
        way.from + (std::max(inside, 0.0f) + data->launchDistance) * way.dir;
    return way;
}

vec2 toWorldPos(const Ship& ship, const vec2& pos)
{
    return ship.transform.pos + smath::rotateVec2(pos, ship.transform.rot);
}

/** Velocity of a point which is fixed to the ship */
vec2 calcPointVel(const Ship& ship, const vec2& worldPos)
{
    const vec2 arm = worldPos - ship.transform.pos;
    return ship.body.vel + ship.body.rotVel * vec2(-arm.y, arm.x);
}

/** Missing hit points of the hull, 0 for wrecks */
float calcDamage(PtrHandle* ptrHandle,
                 const entt::registry& reg,
                 entt::entity ship)
{
    const auto* hull = reg.try_get<Hull>(ship);
    const auto* data = hull ? ptrHandle->modManager->getHullLib().getItem(
                                  gobj::HullHandle(hull->hullHandle))
                            : nullptr;
    return data && hull->hp > 0.0f ? data->hullpoints - hull->hp : 0.0f;
}

std::optional<Target> readTarget(PtrHandle* ptrHandle,
                                 world::Sector* sector,
                                 const EntityId& id,
                                 def::DroneType type,
                                 const GenericHandle& faction)
{
    const auto* slot = ptrHandle->registryMapping->getEntity(id);
    if (!slot || slot->sectorId != sector->getId())
    {
        return std::nullopt;
    }
    const auto& reg = *sector->getRegistry()->getRegistry();
    const auto* transform = reg.try_get<Transform>(slot->entity);
    bool valid = false;
    switch (type)
    {
        case def::DroneType::Mining:
            valid = reg.all_of<Asteroid>(slot->entity);
            break;
        case def::DroneType::Salvage:
        {
            const auto* wreck = reg.try_get<Wreck>(slot->entity);
            valid = wreck && wreck->hp > 0.0f;
            break;
        }
        case def::DroneType::Combat:
        {
            // As the turrets. Wrecks have no faction
            const auto* hull = reg.try_get<Hull>(slot->entity);
            const auto other = getFaction(reg, slot->entity);
            valid = hull && hull->hp > 0.0f && other != faction
                    && other != GenericHandle::Invalid()
                    && faction != GenericHandle::Invalid();
            break;
        }
        case def::DroneType::Repair:
            valid = isFriendly(faction, getFaction(reg, slot->entity))
                    && calcDamage(ptrHandle, reg, slot->entity) > 0.0f;
            break;
        default:
            break;
    }
    if (!valid || !transform)
    {
        return std::nullopt;
    }
    const auto* body = reg.try_get<PhysicsBody>(slot->entity);
    return Target{
        .pos = transform->pos,
        .vel = body ? body->vel : vec2(0.0f),
        .size = ai::TargetTracker::readSize(sector, slot->entity, ptrHandle)};
}

/** Space between the ship and the target, without their size */
float calcGap(const Ship& ship, const Target& target)
{
    return glm::distance(ship.transform.pos, target.pos) - ship.size
           - target.size;
}

/** @param pos  of the drone, near targets are preferred */
EntityId findTarget(PtrHandle* ptrHandle,
                    world::Sector* sector,
                    const Ship& ship,
                    const gobj::Drone& data,
                    const vec2& pos)
{
    constexpr float kMaxTargetSpeed = 0.5f;
    // Drones should spread a bit, but attack together
    const float spread = data.type == def::DroneType::Combat ? 0.1f : 0.5f;
    const auto& reg = *sector->getRegistry()->getRegistry();
    const float range = ptrHandle->droneRange;
    EntityId best = EntityId::Invalid();
    float bestScore = std::numeric_limits<float>::max();
    const auto check = [&](const EntityId& id, entt::entity entity)
    {
        const auto target =
            readTarget(ptrHandle, sector, id, data.type, ship.faction);
        if (!target || calcGap(ship, *target) > range
            || glm::distance(target->vel, ship.body.vel)
                   > kMaxTargetSpeed * data.maxSpeed)
        {
            return;
        }
        if (id == ship.hangar.preferred
            && ptrHandle->frameCnt <= ship.hangar.preferredUntil)
        {
            best = id;
            bestScore = -1.0f;
            return;
        }
        int occupied = 0;
        for (const auto& active : ship.hangar.active)
        {
            const auto* other = active.sectorId == sector->getId()
                                    ? sector->dronePool.getObject(active.drone)
                                    : nullptr;
            occupied += other && other->target == id;
        }
        const auto* asteroid = reg.try_get<Asteroid>(entity);
        const float score =
            (glm::distance(pos, target->pos)
             + (asteroid ? ai::calcBreakupWay(*asteroid, *ptrHandle->modManager)
                         : 0.0f))
            * (1.0f + spread * float(occupied));
        if (score < bestScore)
        {
            bestScore = score;
            best = id;
        }
    };
    const vec2 area = vec2(range + ship.size);
    sector->queryBroadphase(con::AABB{.lower = ship.transform.pos - area,
                                      .upper = ship.transform.pos + area},
                            [&](const world::BpUserData& object)
                            {
                                if (object.type != world::BpUserType::Ecs)
                                {
                                    return;
                                }
                                const auto entity = object.data.ent;
                                if (const auto* id =
                                        reg.try_get<EntityId>(entity))
                                {
                                    check(*id, entity);
                                }
                            });
    return best;
}

/** Each bay has one launch slot */
bool isBayFree(world::Sector* sector, const Hangar& hangar, size_t bay)
{
    return std::ranges::none_of(
        hangar.active,
        [&](const Hangar::ActiveDrone& active)
        {
            const auto* drone = active.sectorId == sector->getId()
                                    ? sector->dronePool.getObject(active.drone)
                                    : nullptr;
            return drone && drone->bay == bay
                   && (drone->state == State::Launching
                       || drone->state == State::Landing
                       || drone->state == State::Docking);
        });
}

void switchOff(world::Sector* sector, Drone& drone)
{
    sector->beamPool.destroyObject(drone.beam);
    drone.beam = opool::BeamHandle::Invalid();
}

void turnTo(Drone& drone, float rot, float turnRate, float dt)
{
    const float error = smath::angleError(rot, drone.transform.rot);
    drone.transform.rot += std::clamp(error, -turnRate * dt, turnRate * dt);
}

/**
 * Flies to a position which moves with the given velocity
 * @param endSpeed  0: stops there [m/s]
 */
void flyTo(Drone& drone,
           const gobj::Drone& data,
           const vec2& pos,
           const vec2& vel,
           float endSpeed,
           float dt)
{
    const vec2 way = pos - drone.transform.pos;
    const float dist = glm::length(way);
    const float speed = std::min(
        data.maxSpeed,
        endSpeed + std::min(std::sqrt(data.accel * dist), 4.0f * dist));
    const vec2 desired = vel + (dist > 1e-3f ? way * (speed / dist) : vec2(0));
    const vec2 change = desired - drone.vel;
    const float maxChange = data.accel * dt;
    const float length = glm::length(change);
    drone.vel += length > maxChange ? change * (maxChange / length) : change;
    drone.transform.pos += drone.vel * dt;
}

/** Bounding box of a ship, station or asteroid, with a margin for the drone */
struct Obstacle
{
    vec2 center;
    float rot;
    vec2 half;
    vec2 vel;

    vec2 toLocal(const vec2& pos) const
    {
        return smath::rotateVec2(pos - center, -rot);
    }
    vec2 toWorld(const vec2& pos) const
    {
        return center + smath::rotateVec2(pos, rot);
    }
    bool isInside(const vec2& local) const
    {
        return std::abs(local.x) < half.x && std::abs(local.y) < half.y;
    }
    /** First intersection, 0..1. Start and end are local */
    std::optional<float> intersect(const vec2& start, const vec2& end) const
    {
        float enter = 0.0f;
        float leave = 1.0f;
        const vec2 way = end - start;
        for (int i = 0; i < 2; ++i)
        {
            if (std::abs(way[i]) < 1e-6f)
            {
                if (std::abs(start[i]) >= half[i])
                {
                    return std::nullopt;
                }
                continue;
            }
            const float t1 = (-half[i] - start[i]) / way[i];
            const float t2 = (half[i] - start[i]) / way[i];
            enter = std::max(enter, std::min(t1, t2));
            leave = std::min(leave, std::max(t1, t2));
        }
        return enter < leave ? std::optional(enter) : std::nullopt;
    }
    /** If something is on the direct way, but not at its end */
    std::optional<float> blocks(const vec2& start, const vec2& end) const
    {
        const vec2 goal = toLocal(end);
        return isInside(goal) ? std::nullopt : intersect(toLocal(start), goal);
    }
    /** Next corner on the shortest way around the box */
    vec2 calcDetour(const vec2& start, const vec2& end) const
    {
        constexpr float kBlocked = 1e6f;
        constexpr float kOutside = 1.0f;  // corners are free [m]
        const vec2 from = toLocal(start);
        const vec2 to = toLocal(end);
        const vec2 outer = half + vec2(kOutside);
        if (isInside(from))
        {
            // To the nearest side
            const vec2 gap = half - glm::abs(from);
            const vec2 side(from.x < 0.0f ? -1.0f : 1.0f,
                            from.y < 0.0f ? -1.0f : 1.0f);
            return toWorld(gap.x < gap.y ? vec2(side.x * outer.x, from.y)
                                         : vec2(from.x, side.y * outer.y));
        }
        const std::array<vec2, 4> corners{vec2(outer.x, outer.y),
                                          vec2(-outer.x, outer.y),
                                          vec2(-outer.x, -outer.y),
                                          vec2(outer.x, -outer.y)};
        const auto calcLength = [&](const vec2& a, const vec2& b)
        { return glm::distance(a, b) + (intersect(a, b) ? kBlocked : 0.0f); };
        vec2 best = corners[0];
        float bestLength = std::numeric_limits<float>::max();
        for (size_t i = 0; i < corners.size(); ++i)
        {
            const vec2& corner = corners[i];
            float rest = calcLength(corner, to);
            for (const size_t next : {(i + 1) % 4, (i + 3) % 4})
            {
                rest = std::min(rest,
                                calcLength(corner, corners[next])
                                    + calcLength(corners[next], to));
            }
            const float length = calcLength(from, corner) + rest;
            if (length < bestLength)
            {
                bestLength = length;
                best = corner;
            }
        }
        return toWorld(best);
    }
};

/** Empty if drones do not collide with it, see collision-layer-mat */
const gobj::Collider* getObstacleCollider(PtrHandle* ptrHandle,
                                          const entt::registry& reg,
                                          entt::entity entity)
{
    const auto* collider = reg.try_get<Collider>(entity);
    const auto* flags = reg.try_get<Flags>(entity);
    if (!collider || !reg.all_of<Transform>(entity)
        || (flags && flags->hasFlag(Flags::Flag::MovedOrDestroyed))
        || !ptrHandle->collisionLayerMat
                ->getInteraction(CollisionLayer::Drone, collider->colliderType)
                .enabled)
    {
        return nullptr;
    }
    const auto* def = collider->getColliderDef(ptrHandle->colliderLib);
    return def && !def->vertices.empty() ? def : nullptr;
}

std::optional<Obstacle> readObstacle(PtrHandle* ptrHandle,
                                     const entt::registry& reg,
                                     entt::entity entity,
                                     float radius)
{
    constexpr float kMargin = 2.0f;  // [m]
    const auto* collider = getObstacleCollider(ptrHandle, reg, entity);
    if (!collider)
    {
        return std::nullopt;
    }
    vec2 lower = collider->vertices.front();
    vec2 upper = lower;
    for (const vec2& vertex : collider->vertices)
    {
        lower = glm::min(lower, vertex);
        upper = glm::max(upper, vertex);
    }
    const auto& transform = reg.get<Transform>(entity);
    const auto* body = reg.try_get<PhysicsBody>(entity);
    return Obstacle{
        .center = transform.pos
                  + smath::rotateVec2(0.5f * (lower + upper), transform.rot),
        .rot = transform.rot,
        .half = 0.5f * (upper - lower) + vec2(radius + kMargin),
        .vel = body ? body->vel : vec2(0.0f)};
}

/** callback(entity) for all entities in the area */
template <typename Callback>
void visitEntities(world::Sector* sector,
                   const con::AABB& area,
                   const Callback& callback)
{
    sector->queryBroadphase(area,
                            [&callback](const world::BpUserData& object)
                            {
                                if (object.type == world::BpUserType::Ecs)
                                {
                                    callback(object.data.ent);
                                }
                            });
}

/** As flyTo(), around ships, stations and asteroids */
void navigateTo(PtrHandle* ptrHandle,
                world::Sector* sector,
                Drone& drone,
                opool::DroneHandle handle,
                const gobj::Drone& data,
                const vec2& pos,
                const vec2& vel,
                float dt)
{
    constexpr uint32_t kInterval = 10;     // [frames]
    constexpr float kLookahead = 100.0f;   // [m]
    constexpr float kCornerSpeed = 12.0f;  // does not stop there [m/s]
    const auto& reg = *sector->getRegistry()->getRegistry();
    const vec2 start = drone.transform.pos;
    if ((ptrHandle->frameCnt + handle.getIdx()) % kInterval == 0)
    {
        drone.obstacle = EntityId::Invalid();
        const vec2 way = pos - start;
        const float dist = glm::length(way);
        const vec2 end =
            dist > kLookahead ? start + way * (kLookahead / dist) : pos;
        const vec2 margin(data.radius + 3.0f);
        float first = std::numeric_limits<float>::max();
        visitEntities(
            sector,
            con::AABB{.lower = glm::min(start, end) - margin,
                      .upper = glm::max(start, end) + margin},
            [&](entt::entity entity)
            {
                const auto* id = reg.try_get<EntityId>(entity);
                const auto obstacle =
                    id ? readObstacle(ptrHandle, reg, entity, data.radius)
                       : std::nullopt;
                const auto hit =
                    obstacle ? obstacle->blocks(start, pos) : std::nullopt;
                if (hit && *hit < first)
                {
                    first = *hit;
                    drone.obstacle = *id;
                }
            });
    }
    const auto* slot = ptrHandle->registryMapping->getEntity(drone.obstacle);
    const auto obstacle =
        slot && slot->sectorId == sector->getId()
            ? readObstacle(ptrHandle, reg, slot->entity, data.radius)
            : std::nullopt;
    if (obstacle && obstacle->blocks(start, pos))
    {
        flyTo(drone,
              data,
              obstacle->calcDetour(start, pos),
              obstacle->vel,
              kCornerSpeed,
              dt);
        return;
    }
    flyTo(drone, data, pos, vel, 0.0f, dt);
}

/** Bounces off ships, stations and asteroids. These do not feel it */
void collide(PtrHandle* ptrHandle,
             world::Sector* sector,
             Drone& drone,
             const gobj::Drone& data)
{
    constexpr size_t kNumCorners = 8;  // nearly a circle
    const auto& reg = *sector->getRegistry()->getRegistry();
    const vec2 area(data.radius);
    drone.touches = false;
    visitEntities(
        sector,
        con::AABB{.lower = drone.transform.pos - area,
                  .upper = drone.transform.pos + area},
        [&](entt::entity entity)
        {
            const auto* collider = getObstacleCollider(ptrHandle, reg, entity);
            if (!collider)
            {
                return;
            }
            const auto& transform = reg.get<Transform>(entity);
            const float c = std::cos(transform.rot);
            const float s = std::sin(transform.rot);
            thread_local std::vector<vec2> shape;
            thread_local std::vector<vec2> part;
            shape.resize(kNumCorners);
            for (size_t i = 0; i < kNumCorners; ++i)
            {
                const float angle =
                    float(i) * (2.0f * M_PIf / float(kNumCorners));
                shape[i] =
                    drone.transform.pos
                    + data.radius * vec2(std::cos(angle), std::sin(angle));
            }
            // The deepest one, see collideCollidersWorld()
            vec2 normal(0.0f);  // to the other one
            float depth = 0.0f;
            for (const auto& vertices : collider->parts)
            {
                sat2d::translateVertices(vertices, part, transform.pos, c, s);
                vec2 partNormal;
                float partDepth;
                if (sat2d::convexConvexMTV(shape, part, partNormal, partDepth)
                    && partDepth > depth)
                {
                    normal = partNormal;
                    depth = partDepth;
                }
            }
            if (depth <= 0.0f)
            {
                return;
            }
            drone.touches = true;
            if (const auto* id = reg.try_get<EntityId>(entity);
                id && *id == drone.target)
            {
                constexpr float kContactTime = 0.2f;  // bounces a bit [s]
                drone.contactTime = kContactTime;
            }
            drone.transform.pos -= depth * normal;
            vec2 vel(0.0f);
            if (const auto* body = reg.try_get<PhysicsBody>(entity))
            {
                const vec2 arm = drone.transform.pos - transform.pos;
                vel = body->vel + body->rotVel * vec2(-arm.y, arm.x);
            }
            const float speed = glm::dot(drone.vel - vel, normal);
            if (speed > 0.0f)
            {
                drone.vel -= (1.0f + collider->restitution) * speed * normal;
            }
        });
}

/** Starts with the side of the target where the drone is */
void setTarget(Drone& drone,
               opool::DroneHandle handle,
               const gobj::Beam* beam,
               const EntityId& id,
               const Target& target)
{
    const vec2 dir = drone.transform.pos - target.pos;
    // Several drones should not be at the same position
    const float spread = float(int(handle.getIdx() * 7u % 11u) - 5) * 0.14f;
    drone.state = State::Working;
    drone.target = id;
    drone.angle = std::atan2(dir.y, dir.x) + spread;
    drone.standoff = target.size + (beam ? kWorkDist * beam->range : 0.0f);
    drone.weldTime = 0.0f;
}

bool isFriend(PtrHandle* ptrHandle,
              world::Sector* sector,
              const Ship& ship,
              const EntityId& other)
{
    const auto* slot = ptrHandle->registryMapping->getEntity(other);
    return slot && slot->sectorId == sector->getId()
           && isFriendly(
               ship.faction,
               getFaction(*sector->getRegistry()->getRegistry(), slot->entity));
}

void work(PtrHandle* ptrHandle,
          world::Sector* sector,
          const Ship& ship,
          Drone& drone,
          opool::DroneHandle handle,
          const gobj::Drone& data,
          const gobj::Beam& beamData,
          const Target& target,
          float dt)
{
    constexpr float kOrbit = 0.06f;         // around the target [rad/s]
    constexpr float kEvade = 0.6f;          // something is in the way [rad/s]
    constexpr float kApproachSpeed = 5.0f;  // along the beam [m/s]
    constexpr float kMaxPosError = 4.0f;    // [m]
    constexpr float kMaxRotError = 0.15f;   // [rad]
    constexpr float kCombatSpeed = 14.0f;   // around the target [m/s]

    auto* beam = sector->beamPool.getObject(drone.beam);
    const bool isCombat = data.type == def::DroneType::Combat;
    const float normalOrbit =
        isCombat ? kCombatSpeed / std::max(drone.standoff, kCombatSpeed)
                 : kOrbit;
    const float evadeOrbit = std::max(kEvade, normalOrbit);
    float orbit = normalOrbit;
    if (beam)
    {
        // The shape of the target is not known, so the beam measures its
        // distance
        const bool hits = beam->hitEntity == drone.target;
        const float dist = hits ? glm::distance(beam->origin.pos, beam->point2)
                                : beamData.range;
        drone.standoff +=
            std::clamp(kWorkDist * beamData.range - dist, -1.0f, 1.0f)
            * kApproachSpeed * dt;
        drone.standoff = std::clamp(
            drone.standoff, 1.0f, target.size + kWorkDist * beamData.range);
        if (!hits && beam->hitEntity != EntityId::Invalid())
        {
            orbit = evadeOrbit;
            if (isCombat && isFriend(ptrHandle, sector, ship, beam->hitEntity))
            {
                // Shoots again from another position
                constexpr float kChange = 0.5f;  // [rad]
                drone.angle += kChange;
                switchOff(sector, drone);
                beam = nullptr;
            }
        }
    }
    if (drone.touches)
    {
        // E.g. a ship is too close to the target, so the position is blocked
        orbit = evadeOrbit;
    }
    drone.angle = smath::angleError(drone.angle + orbit * dt, 0.0f);
    const vec2 dir(std::cos(drone.angle), std::sin(drone.angle));
    const vec2 pos = target.pos + drone.standoff * dir;
    // The position moves around the target
    const vec2 vel = target.vel + orbit * drone.standoff * vec2(-dir.y, dir.x);
    navigateTo(ptrHandle, sector, drone, handle, data, pos, vel, dt);
    const float rot = calcHeading(target.pos - drone.transform.pos);
    turnTo(drone, rot, data.turnRate, dt);

    const bool ready =
        glm::distance(pos, drone.transform.pos) < kMaxPosError
        && std::abs(smath::angleError(rot, drone.transform.rot)) < kMaxRotError;
    if (!ready)
    {
        switchOff(sector, drone);
        return;
    }
    const Transform exit{
        drone.transform.pos
            + smath::rotateVec2(data.beamExit, drone.transform.rot),
        drone.transform.rot};
    if (beam)
    {
        beam->origin = exit;
        return;
    }
    drone.beam = sector->spawnOpool<opool::Beam>(
        ptrHandle,
        opool::Beam{.origin = exit,
                    .point2 = exit.pos,
                    .collExcept = ship.id,
                    .beam = data.beam,
                    .startTime = ptrHandle->simTime,
                    .faction = ship.faction});
}

/** Point near the side of the hull, in the space of the ship */
vec2 chooseWeldPos(const gobj::Collider& collider,
                   const vec2& localPos,
                   misc::RandGen& random)
{
    constexpr int kTries = 3;
    constexpr float kDepth = 0.85f;  // inside, so the drone is pressed to it
    const auto& vertices = collider.vertices;
    vec2 best(0.0f);
    float bestDist = std::numeric_limits<float>::max();
    for (int i = 0; i < kTries; ++i)
    {
        const size_t idx =
            std::min(vertices.size() - 1,
                     (size_t)random.float_range(0.0f, float(vertices.size())));
        const vec2 pos = kDepth
                         * glm::mix(vertices[idx],
                                    vertices[(idx + 1) % vertices.size()],
                                    random.float_range(0.0f, 1.0f));
        // The way to the other side would be blocked by the ship
        const float dist = glm::distance(pos, localPos);
        if (dist < bestDist)
        {
            bestDist = dist;
            best = pos;
        }
    }
    return best;
}

/** Presses itself to the hull of the target and only repairs it there */
void repair(PtrHandle* ptrHandle,
            world::Sector* sector,
            Drone& drone,
            opool::DroneHandle handle,
            const gobj::Drone& data,
            float dt)
{
    constexpr uint32_t kStateFrames = 15;  // sent to the clients
    auto& reg = *sector->getRegistry()->getRegistry();
    const auto* slot = ptrHandle->registryMapping->getEntity(drone.target);
    const auto* collider =
        slot ? getObstacleCollider(ptrHandle, reg, slot->entity) : nullptr;
    if (!collider)
    {
        drone.target = EntityId::Invalid();
        return;
    }
    const auto& transform = reg.get<Transform>(slot->entity);
    drone.weldTime -= dt;
    drone.contactTime = std::max(0.0f, drone.contactTime - dt);
    if (drone.weldTime <= 0.0f)
    {
        misc::RandGen random(handle.getIdx() * 7919u
                             + (uint32_t)ptrHandle->frameCnt);
        drone.weldPos =
            chooseWeldPos(*collider,
                          smath::rotateVec2(drone.transform.pos - transform.pos,
                                            -transform.rot),
                          random);
        drone.weldTime = random.float_range(5.0f, 9.0f);
    }
    const vec2 arm = smath::rotateVec2(drone.weldPos, transform.rot);
    const vec2 pos = transform.pos + arm;
    vec2 vel(0.0f);
    if (const auto* body = reg.try_get<PhysicsBody>(slot->entity))
    {
        vel = body->vel + body->rotVel * vec2(-arm.y, arm.x);
    }
    navigateTo(ptrHandle, sector, drone, handle, data, pos, vel, dt);
    turnTo(drone, calcHeading(pos - drone.transform.pos), data.turnRate, dt);
    if (drone.contactTime <= 0.0f)
    {
        return;
    }
    auto& hull = reg.get<Hull>(slot->entity);
    const float damage = calcDamage(ptrHandle, reg, slot->entity);
    const float repaired = std::min(damage, data.repairRate * dt);
    hull.hp += repaired;
    if (repaired >= damage
        || (ptrHandle->frameCnt + handle.getIdx()) % kStateFrames == 0)
    {
        pushHullState(ptrHandle, sector, drone.target, hull);
    }
}

/** Flies around the ship, to random positions near its hull */
void waitAtShip(PtrHandle* ptrHandle,
                world::Sector* sector,
                const Ship& ship,
                Drone& drone,
                opool::DroneHandle handle,
                const gobj::Drone& data,
                float dt)
{
    constexpr float kMinDist = 6.0f;  // to the hull [m]
    constexpr float kMaxDist = 22.0f;
    const vec2 offset = drone.transform.pos - ship.transform.pos;
    drone.waitTime -= dt;
    if (drone.waitTime <= 0.0f || drone.touches
        || glm::distance(offset, drone.waitPos) < kCaptureDist)
    {
        misc::RandGen random(handle.getIdx() * 7919u
                             + (uint32_t)ptrHandle->frameCnt);
        // Most of them continue in the same direction, half of the drones
        // clockwise
        const float side = handle.getIdx() % 2 == 0 ? 1.0f : -1.0f;
        const float angle = std::atan2(offset.y, offset.x)
                            + side * random.float_range(-0.3f, 1.2f);
        drone.waitPos = (ship.size + random.float_range(kMinDist, kMaxDist))
                        * vec2(std::cos(angle), std::sin(angle));
        drone.waitTime = random.float_range(2.0f, 5.0f);
    }
    navigateTo(ptrHandle,
               sector,
               drone,
               handle,
               data,
               ship.transform.pos + drone.waitPos,
               ship.body.vel,
               dt);
    const vec2 vel = drone.vel - ship.body.vel;
    if (glm::length(vel) > 1.0f)
    {
        turnTo(drone, calcHeading(vel), data.turnRate, dt);
    }
}

/** Waits until a slot is free, reserves it and flies to the end of its way */
void returnToShip(PtrHandle* ptrHandle,
                  world::Sector* sector,
                  const Ship& ship,
                  Drone& drone,
                  opool::DroneHandle handle,
                  const gobj::Drone& data,
                  float dt)
{
    if (drone.state != State::Landing)
    {
        float bestDist = std::numeric_limits<float>::max();
        // Not too early, the slot is blocked for all others
        if (glm::distance(drone.transform.pos, ship.transform.pos)
            < ship.size + kLandingDist)
        {
            for (size_t bay = 0; bay < ship.hangar.bays.size(); ++bay)
            {
                const auto way = calcBayWay(ptrHandle, ship, bay);
                const float dist =
                    way ? glm::distance(toWorldPos(ship, way->to),
                                        drone.transform.pos)
                        : 0.0f;
                if (way && dist < bestDist
                    && isBayFree(sector, ship.hangar, bay))
                {
                    bestDist = dist;
                    drone.bay = (uint8_t)bay;
                    drone.state = State::Landing;
                }
            }
        }
        if (drone.state != State::Landing)
        {
            waitAtShip(ptrHandle, sector, ship, drone, handle, data, dt);
            return;
        }
    }

    const auto way = calcBayWay(ptrHandle, ship, drone.bay);
    const vec2 pos = way ? toWorldPos(ship, way->to) : vec2(0.0f);
    const vec2 diff = pos - drone.transform.pos;
    const float dist = glm::length(diff);
    if (!way || dist > 2.0f * (ship.size + kLandingDist))
    {
        // The bay does not exist anymore, or the ship is too fast
        drone.state = State::Returning;
        return;
    }
    const vec2 vel = calcPointVel(ship, pos);
    navigateTo(ptrHandle, sector, drone, handle, data, pos, vel, dt);
    // Into the bay with the front first
    constexpr float kTurnDist = 10.0f;  // [m]
    turnTo(drone,
           dist > kTurnDist ? calcHeading(diff)
                            : ship.transform.rot + calcHeading(-way->dir),
           data.turnRate,
           dt);
    if (dist < kCaptureDist && glm::distance(drone.vel, vel) < kCaptureSpeed)
    {
        drone.state = State::Docking;
        // Starts at its current position
        drone.bayPos = smath::rotateVec2(
            drone.transform.pos - ship.transform.pos, -ship.transform.rot);
    }
}

/** Fixed to the ship, @return true at the end of the way */
bool moveInBay(PtrHandle* ptrHandle,
               const Ship& ship,
               Drone& drone,
               const gobj::Drone& data,
               float dt)
{
    const auto bay = calcBayWay(ptrHandle, ship, drone.bay);
    if (!bay)
    {
        return true;
    }
    const bool inwards = drone.state == State::Docking;
    const vec2 way = (inwards ? bay->from : bay->to) - drone.bayPos;
    const float dist = glm::length(way);
    const float step = kBaySpeed * dt;
    const bool finished = dist <= step;
    drone.bayPos += finished ? way : way * (step / dist);
    drone.transform.pos = toWorldPos(ship, drone.bayPos);
    drone.vel = calcPointVel(ship, drone.transform.pos);
    drone.below = bay->below;
    if (inwards)
    {
        turnTo(drone,
               ship.transform.rot + calcHeading(-bay->dir),
               data.turnRate,
               dt);
    }
    else
    {
        drone.transform.rot = ship.transform.rot + calcHeading(bay->dir);
        if (finished)
        {
            // Does not stop at the end
            drone.vel +=
                kBaySpeed * smath::rotateVec2(bay->dir, ship.transform.rot);
        }
    }
    return finished;
}

/** Without the space in the storage */
bool canCollectItem(PtrHandle* ptrHandle,
                    const Ship& ship,
                    const opool::Item& item)
{
    return (!ship.filter
            || (ship.filter->drones
                && ship.filter->accepts(item.item.toGenericHandle())))
           && item.claim.canCollect(ship.id, ship.faction, ptrHandle->simTime);
}

float calcItemVolume(PtrHandle* ptrHandle, const gobj::ItemHandle& item)
{
    const auto* data = ptrHandle->modManager->getItemLib().getItem(item);
    return data ? data->volume : 0.0f;
}

float calcCargoVolume(PtrHandle* ptrHandle, const Drone& drone)
{
    float volume = 0.0f;
    for (const auto& entry : drone.cargo)
    {
        volume += float(entry.quantity) * calcItemVolume(ptrHandle, entry.item);
    }
    return volume;
}

/**
 * How much of the item the drone can take. Everything in the drones of the ship
 * also needs space in its storage.
 */
uint32_t calcLoad(PtrHandle* ptrHandle,
                  world::Sector* sector,
                  const Ship& ship,
                  const Drone& drone,
                  const gobj::Drone& data,
                  const gobj::ItemHandle& item)
{
    const auto* itemData = ptrHandle->modManager->getItemLib().getItem(item);
    if (!itemData || !ship.storage
        || itemData->storageType == gobj::ItemStorageType::ContainerL)
    {
        return 0;
    }
    uint32_t reserved = 0;
    for (const auto& active : ship.hangar.active)
    {
        const auto* other = active.sectorId == sector->getId()
                                ? sector->dronePool.getObject(active.drone)
                                : nullptr;
        for (size_t i = 0; other && i < other->cargo.size(); ++i)
        {
            const auto& entry = other->cargo[i];
            const auto* entryData =
                ptrHandle->modManager->getItemLib().getItem(entry.item);
            if (entryData && entryData->storageType == itemData->storageType)
            {
                reserved += (uint32_t)std::ceil(
                    float(entry.quantity) * entryData->volume
                    / std::max(itemData->volume, 1e-6f));
            }
        }
    }
    const uint32_t fitting = ship.storage->calcFittingQuantity(*itemData);
    const float space = data.cargo - calcCargoVolume(ptrHandle, drone);
    constexpr float kTolerance = 1e-3f;
    const auto own = (uint32_t)std::max(
        0.0f, (space + kTolerance) / std::max(itemData->volume, 1e-6f));
    return std::min(own, fitting - std::min(fitting, reserved));
}

/** Nearest item which this drone can collect, Invalid: none */
opool::ItemHandle findItem(PtrHandle* ptrHandle,
                           world::Sector* sector,
                           const Ship& ship,
                           const Drone& drone,
                           const gobj::Drone& data,
                           const vec2& pos)
{
    const float range = ptrHandle->droneRange + ship.size;
    auto best = opool::ItemHandle::Invalid();
    if (!ship.storage || (ship.filter && !ship.filter->drones))
    {
        return best;
    }
    float bestDist = std::numeric_limits<float>::max();
    sector->queryBroadphase(
        con::AABB{.lower = ship.transform.pos - vec2(range),
                  .upper = ship.transform.pos + vec2(range)},
        [&](const world::BpUserData& object)
        {
            if (object.type != world::BpUserType::Item)
            {
                return;
            }
            const opool::ItemHandle handle = object.data.itemHandle;
            const auto* item = sector->itemPool.getObject(handle);
            const float dist =
                item ? glm::distance(item->transform.pos, pos) : 0.0f;
            if (!item || dist >= bestDist || handle == drone.skipItem
                || item->claim.isGrabbed(ptrHandle->simTime)
                || !canCollectItem(ptrHandle, ship, *item)
                || glm::distance(item->transform.pos, ship.transform.pos)
                       > range
                || glm::distance(item->vel, ship.body.vel)
                       > 0.5f * data.maxSpeed
                || calcLoad(ptrHandle, sector, ship, drone, data, item->item)
                       == 0)
            {
                return;
            }
            // Each drone has its own one
            const bool occupied = std::ranges::any_of(
                ship.hangar.active,
                [&](const Hangar::ActiveDrone& active)
                {
                    const auto* other =
                        active.sectorId == sector->getId()
                            ? sector->dronePool.getObject(active.drone)
                            : nullptr;
                    return other && other != &drone && other->item == handle;
                });
            if (!occupied)
            {
                bestDist = dist;
                best = handle;
            }
        });
    return best;
}

/**
 * Flies to the items in range and takes them, one after the other
 * @return false if the drone is full or if there is nothing to collect
 */
bool collectItems(PtrHandle* ptrHandle,
                  world::Sector* sector,
                  const Ship& ship,
                  Drone& drone,
                  opool::DroneHandle handle,
                  const gobj::Drone& data,
                  float dt)
{
    constexpr float kRangeTolerance = 1.1f;
    constexpr float kGrabDist = 50.0f;  // others can not take it anymore [m]
    constexpr float kTakeDist = 3.0f;   // from the side of the drone [m]
    constexpr float kMaxTime = 30.0f;   // for one item [s]
    const long now = ptrHandle->simTime;
    auto* item = sector->itemPool.getObject(drone.item);
    drone.itemTime += dt;
    if (item && drone.itemTime > kMaxTime)
    {
        drone.skipItem = drone.item;
        item = nullptr;
    }
    if (item
        && (!canCollectItem(ptrHandle, ship, *item)
            || (!drone.grabsItem && item->claim.isGrabbed(now))
            || glm::distance(item->transform.pos, ship.transform.pos)
                   > kRangeTolerance * ptrHandle->droneRange + ship.size
            || calcLoad(ptrHandle, sector, ship, drone, data, item->item) == 0))
    {
        item = nullptr;
    }
    if (!item)
    {
        drone.item = opool::ItemHandle::Invalid();
        drone.itemTime = 0.0f;
        drone.grabsItem = false;
        // Returning drones also look for items, but not in each tick
        if (drone.state == State::Working
            || (ptrHandle->frameCnt + handle.getIdx()) % kSearchInterval == 0)
        {
            drone.item = findItem(
                ptrHandle, sector, ship, drone, data, drone.transform.pos);
            item = sector->itemPool.getObject(drone.item);
        }
        if (!item)
        {
            return false;
        }
    }
    drone.state = State::Working;
    const vec2 pos = item->transform.pos;
    const float dist = glm::distance(pos, drone.transform.pos);
    if (dist < kGrabDist)
    {
        item->claim.grab(ship.id, now);
        drone.grabsItem = true;
    }
    if (dist < data.radius + kTakeDist)
    {
        const uint32_t load = std::min(
            item->quantity,
            calcLoad(ptrHandle, sector, ship, drone, data, item->item));
        const auto entry =
            std::ranges::find(drone.cargo, item->item, &Drone::Cargo::item);
        if (entry != drone.cargo.end())
        {
            entry->quantity += load;
        }
        else
        {
            drone.cargo.push_back({.item = item->item, .quantity = load});
        }
        item->quantity -= load;
        item->claim.grabbedUntil = 0;
        if (item->quantity == 0)
        {
            sector->itemPool.destroyObject(drone.item);
        }
        drone.item = opool::ItemHandle::Invalid();
    }
    navigateTo(ptrHandle, sector, drone, handle, data, pos, vec2(0.0f), dt);
    const vec2 way = pos - drone.transform.pos;
    if (glm::length(way) > 1.0f)
    {
        turnTo(drone, calcHeading(way), data.turnRate, dt);
    }
    return true;
}

/** Everything in the drone is in space again */
void dropCargo(PtrHandle* ptrHandle, world::Sector* sector, Drone& drone)
{
    for (const auto& entry : drone.cargo)
    {
        itemburst::spawn(ptrHandle,
                         sector,
                         itemburst::calcEscape(drone.transform.pos,
                                               drone.transform.pos,
                                               drone.vel),
                         entry.item,
                         entry.quantity,
                         EntityId::Invalid());
    }
    drone.cargo.clear();
}

/** Into the storage of the ship, the rest is ejected if it is full now */
void unload(PtrHandle* ptrHandle,
            world::Sector* sector,
            const Ship& ship,
            Drone& drone)
{
    for (auto& entry : drone.cargo)
    {
        const auto* data =
            ptrHandle->modManager->getItemLib().getItem(entry.item);
        if (data && ship.storage)
        {
            entry.quantity -=
                ship.storage->tryAddItem(entry.item, *data, entry.quantity);
        }
    }
    std::erase_if(drone.cargo,
                  [](const Drone::Cargo& entry)
                  { return entry.quantity == 0; });
    dropCargo(ptrHandle, sector, drone);
}

/** @return true if the drone is inside of the ship */
bool updateDrone(PtrHandle* ptrHandle,
                 world::Sector* sector,
                 const Ship& ship,
                 Drone& drone,
                 opool::DroneHandle handle,
                 float dt)
{
    constexpr float kRangeTolerance = 1.1f;  // does not change all the time
    const auto* data = ptrHandle->modManager->getDroneLib().getItem(drone.type);
    const auto* beam =
        data ? ptrHandle->modManager->getBeamLib().getItem(data->beam)
             : nullptr;
    const bool isFreight = data && data->type == def::DroneType::Freight;
    if (!data || (!beam && def::usesBeam(data->type)))
    {
        return true;
    }
    if (drone.state == State::Docking)
    {
        return moveInBay(ptrHandle, ship, drone, *data, dt);
    }
    if (drone.state == State::Launching)
    {
        if (!moveInBay(ptrHandle, ship, drone, *data, dt))
        {
            return false;
        }
        // Undocked, all systems are on
        drone.below = false;
        drone.state = State::Working;
        if (isFreight)
        {
            return false;
        }
        if (const auto target = readTarget(
                ptrHandle, sector, drone.target, data->type, ship.faction))
        {
            setTarget(drone, handle, beam, drone.target, *target);
        }
        return false;
    }

    drone.battery = std::max(0.0f, drone.battery - dt / data->battery);
    if (drone.state == State::Landing)
    {
        returnToShip(ptrHandle, sector, ship, drone, handle, *data, dt);
        return false;
    }

    // The last reserve is only for the way back
    const bool mayWork =
        ship.hangar.getBehaviour(data->type) == def::DroneBehaviour::Work
        && drone.battery > (drone.state == State::Working ? 0.0f : kMinBattery);
    if (isFreight)
    {
        if (!mayWork
            || !collectItems(ptrHandle, sector, ship, drone, handle, *data, dt))
        {
            drone.state = State::Returning;
            drone.item = opool::ItemHandle::Invalid();
            returnToShip(ptrHandle, sector, ship, drone, handle, *data, dt);
        }
        return false;
    }
    auto target =
        mayWork && drone.state == State::Working
            ? readTarget(
                  ptrHandle, sector, drone.target, data->type, ship.faction)
            : std::nullopt;
    if (target
        && calcGap(ship, *target) > kRangeTolerance * ptrHandle->droneRange)
    {
        target.reset();
    }
    // Returning drones also look for work, but not in each tick
    if (!target && mayWork
        && (drone.state == State::Working
            || (ptrHandle->frameCnt + handle.getIdx()) % kSearchInterval == 0))
    {
        const auto id =
            findTarget(ptrHandle, sector, ship, *data, drone.transform.pos);
        target = readTarget(ptrHandle, sector, id, data->type, ship.faction);
        if (target)
        {
            switchOff(sector, drone);
            setTarget(drone, handle, beam, id, *target);
        }
    }
    if (target && data->type == def::DroneType::Repair)
    {
        repair(ptrHandle, sector, drone, handle, *data, dt);
        return false;
    }
    drone.contactTime = 0.0f;
    if (target)
    {
        work(ptrHandle, sector, ship, drone, handle, *data, *beam, *target, dt);
        return false;
    }
    switchOff(sector, drone);
    drone.state = State::Returning;
    drone.target = EntityId::Invalid();
    returnToShip(ptrHandle, sector, ship, drone, handle, *data, dt);
    return false;
}

/** One drone for each free bay */
void launchDrones(PtrHandle* ptrHandle, world::Sector* sector, const Ship& ship)
{
    auto& hangar = ship.hangar;
    for (size_t bay = 0; bay < hangar.bays.size(); ++bay)
    {
        const auto* bayData = getBayData(ptrHandle, ship, bay);
        if (!bayData || !isBayFree(sector, hangar, bay))
        {
            continue;
        }
        const auto way = calcBayWay(ptrHandle, ship, bay);
        const vec2 pos = way ? toWorldPos(ship, way->from) : vec2(0.0f);
        for (size_t i = 0; way && i < hangar.stock.size(); ++i)
        {
            const auto stock = hangar.stock[i];
            const gobj::DroneHandle type(stock.type);
            const auto* data =
                ptrHandle->modManager->getDroneLib().getItem(type);
            if (!data || hangar.countReady(stock.type) == 0
                || hangar.getBehaviour(data->type) != def::DroneBehaviour::Work)
            {
                continue;
            }
            const bool isFreight = data->type == def::DroneType::Freight;
            const auto item = isFreight ? findItem(ptrHandle,
                                                   sector,
                                                   ship,
                                                   Drone{.type = type},
                                                   *data,
                                                   pos)
                                        : opool::ItemHandle::Invalid();
            const auto target =
                isFreight ? EntityId::Invalid()
                          : findTarget(ptrHandle, sector, ship, *data, pos);
            if (!item.isValid() && target == EntityId::Invalid())
            {
                continue;
            }
            const auto handle = sector->spawnOpool<Drone>(
                ptrHandle,
                Drone{.transform = {pos,
                                    ship.transform.rot + calcHeading(way->dir)},
                      .vel = calcPointVel(ship, pos),
                      .type = type,
                      .mothership = ship.id,
                      .state = State::Launching,
                      .bay = (uint8_t)bay,
                      .bayPos = way->from,
                      .below = way->below,
                      .target = target,
                      .faction = ship.faction,
                      .health = data->health,
                      .race = ship.hull.race,
                      .item = item});
            hangar.launch(
                stock.type, sector->getId(), handle.toGenericHandle());
            break;
        }
    }
}

/** Collisions and the collider, off on the way into or out of a bay */
void updateCollider(PtrHandle* ptrHandle,
                    world::Sector* sector,
                    opool::DroneHandle handle,
                    Drone& drone)
{
    const auto* data = ptrHandle->modManager->getDroneLib().getItem(drone.type);
    const bool active = data && drone.state != State::Launching
                        && drone.state != State::Docking;
    if (active)
    {
        collide(ptrHandle, sector, drone, *data);
    }
    sector->updateDroneCollider(
        handle, drone, data ? data->radius : 0.0f, active);
}

/** From empty and destroyed to full and repaired: twice the charge time */
float calcServiceTime(PtrHandle* ptrHandle, const Drone& drone)
{
    const auto* data = ptrHandle->modManager->getDroneLib().getItem(drone.type);
    return data ? data->chargeTime
                      * (2.0f - drone.battery
                         - std::clamp(drone.health / data->health, 0.0f, 1.0f))
                : 0.0f;
}

/** The ship is in another sector now. Only between the updates */
void followShip(PtrHandle* ptrHandle,
                uint32_t sectorId,
                opool::DroneHandle handle)
{
    auto* sector = ptrHandle->world->getSector(sectorId);
    auto* drone = sector ? sector->dronePool.getObject(handle) : nullptr;
    const auto* slot =
        drone ? ptrHandle->registryMapping->getEntity(drone->mothership)
              : nullptr;
    auto* newSector =
        slot ? ptrHandle->world->getSector(slot->sectorId) : nullptr;
    auto* hangar =
        newSector ? newSector->getRegistry()->getRegistry()->try_get<Hangar>(
                        slot->entity)
                  : nullptr;
    if (!hangar || newSector == sector)
    {
        return;
    }
    switchOff(sector, *drone);
    Drone moved = *drone;
    // Of the old sector
    moved.proxyId = Drone::INVALID_PROXY_ID;
    moved.item = opool::ItemHandle::Invalid();
    moved.skipItem = opool::ItemHandle::Invalid();
    moved.transform.pos = ptrHandle->world->translateCoords(
        moved.transform.pos, sectorId, newSector->getId());
    const auto newHandle = newSector->spawnOpool<Drone>(ptrHandle, moved);
    if (!hangar->move(sectorId,
                      handle.toGenericHandle(),
                      newSector->getId(),
                      newHandle.toGenericHandle()))
    {
        newSector->dronePool.destroyObject(newHandle);
    }
    sector->dronePool.destroyObject(handle);
}

}  // namespace

void sysDroneImpl(world::Sector* sector, float dt, PtrHandle* ptrHandle)
{
    auto& reg = *sector->getRegistry()->getRegistry();
    const auto requestMove =
        [sector](uint32_t sectorId, opool::DroneHandle drone)
    {
        sector->addSingleThreadedTask(
            [sectorId, drone](PtrHandle* ptrHandle)
            { followShip(ptrHandle, sectorId, drone); });
    };

    sector->dronePool.foreach (
        [&](Drone& drone, opool::DroneHandle handle)
        {
            const auto* ship =
                ptrHandle->registryMapping->getEntity(drone.mothership);
            if (!ship)
            {
                switchOff(sector, drone);
                return con::FreeVecForeachRet::DESTROY;
            }
            if (ship->sectorId != sector->getId())
            {
                requestMove(sector->getId(), handle);
            }
            return con::FreeVecForeachRet::OK;
        });

    for (const auto [entity, id, hangar, hull, transform, body] :
         reg.view<EntityId, Hangar, Hull, Transform, PhysicsBody>().each())
    {
        const auto* hullData = ptrHandle->modManager->getHullLib().getItem(
            gobj::HullHandle(hull.hullHandle));
        if (!hullData || hull.hp <= 0.0f)
        {
            continue;
        }
        const Ship ship{
            .id = id,
            .hangar = hangar,
            .hull = *hullData,
            .transform = transform,
            .body = body,
            .faction = getFaction(reg, entity),
            .size = ai::TargetTracker::readSize(sector, entity, ptrHandle),
            .storage = reg.try_get<Storage>(entity),
            .filter = reg.try_get<CollectFilter>(entity)};
        hangar.charge(dt);
        // Drones are removed from the list when they dock
        for (size_t i = hangar.active.size(); i-- > 0;)
        {
            const auto active = hangar.active[i];
            if (active.sectorId != sector->getId())
            {
                // Also if the other sector is not active
                requestMove(active.sectorId, active.drone);
                continue;
            }
            auto* drone = sector->dronePool.getObject(active.drone);
            if (!drone)
            {
                hangar.active.erase(hangar.active.begin() + i);
                continue;
            }
            drone->faction = ship.faction;
            if (drone->health <= 0.0f)
            {
                switchOff(sector, *drone);
                ptrHandle->events->pushLocal(
                    ptrHandle,
                    sector->getId(),
                    drone->transform.pos,
                    ptrHandle->events->config.projectileHitRadius,
                    event::DroneDestroyed{.type = drone->type.toGenericHandle(),
                                          .pos = drone->transform.pos,
                                          .vel = drone->vel});
                dropCargo(ptrHandle, sector, *drone);
                sector->dronePool.destroyObject(active.drone);
                hangar.active.erase(hangar.active.begin() + i);
            }
            else if (updateDrone(
                         ptrHandle, sector, ship, *drone, active.drone, dt))
            {
                switchOff(sector, *drone);
                unload(ptrHandle, sector, ship, *drone);
                hangar.dock(sector->getId(),
                            active.drone,
                            calcServiceTime(ptrHandle, *drone));
                sector->dronePool.destroyObject(active.drone);
            }
            else
            {
                updateCollider(ptrHandle, sector, active.drone, *drone);
            }
        }
        if ((ptrHandle->frameCnt + id.index) % kSearchInterval == 0)
        {
            launchDrones(ptrHandle, sector, ship);
        }
    }
}

void destroyDrones(PtrHandle* ptrHandle, Hangar& hangar)
{
    for (const auto& active : hangar.active)
    {
        auto* sector = ptrHandle->world->getSector(active.sectorId);
        auto* drone =
            sector ? sector->dronePool.getObject(active.drone) : nullptr;
        if (drone)
        {
            switchOff(sector, *drone);
            dropCargo(ptrHandle, sector, *drone);
            sector->dronePool.destroyObject(active.drone);
        }
    }
    hangar.active.clear();
}

}  // namespace ecs
