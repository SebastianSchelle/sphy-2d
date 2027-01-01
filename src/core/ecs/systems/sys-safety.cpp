#include "coll-avoidance.hpp"
#include "comp-collavoid.hpp"
#include "comp-ident.hpp"
#include "sys-collavoid.hpp"
#include <algorithm>
#include <sys-safety.hpp>
#include <world.hpp>

#define CFG_PATH_MANEUVER "engine", "physics", "avoidance", "maneuver"

namespace ecs
{

static bool avoidanceEnabled = true;
static avoid::Params avoidParams;
static size_t maxObstacles = 48;

void initSafety(const cfg::ConfigManager& config)
{
    avoidanceEnabled =
        CFG_FLOAT(config, 1.0f, CFG_PATH_MANEUVER, "enabled") > 0.0f;
    avoidParams = {
        .horizon = getSweepParams().timeHorizon,
        .safetyDist =
            CFG_FLOAT(config, 5.0f, CFG_PATH_MANEUVER, "safety-distance"),
        .emergencyTime =
            CFG_FLOAT(config, 2.0f, CFG_PATH_MANEUVER, "emergency-time"),
    };
    maxObstacles = std::max(
        1.0f, CFG_FLOAT(config, 48.0f, CFG_PATH_MANEUVER, "max-obstacles"));
}

/** Movement and limits without the target, false if it can not move itself */
static bool
readShip(const entt::registry& reg, entt::entity entity, avoid::Ship& ship)
{
    const auto* tr = reg.try_get<Transform>(entity);
    const auto* trCache = reg.try_get<TransformCache>(entity);
    const auto* phy = reg.try_get<PhysicsBody>(entity);
    const auto* thrust = reg.try_get<PhyThrust>(entity);
    const auto* bp = reg.try_get<Broadphase>(entity);
    if (!tr || !trCache || !phy || !thrust || !bp)
    {
        return false;
    }
    ship = {
        .aabb = bp->fatAABB,
        .pos = tr->pos,
        .vel = phy->vel,
        .sinRot = trCache->s,
        .cosRot = trCache->c,
        .maxAcc =
            vec2(thrust->thrustManeuverMax, thrust->thrustMainMax) / phy->mass,
        .maxRotAcc = thrust->maxTorque / phy->inertia,
        .maxRotVel = thrust->maxRotVel,
        .maxSpd = thrust->maxSpd,
        .target = tr->pos,
        .targetRadius = 0.0f,
    };
    return true;
}

/**
 * True if a ship follows another one. Then it keeps the distance on its own and
 * none of them evades. False if the leader flies towards its follower.
 */
static bool isFollowing(const entt::registry& reg,
                        entt::entity follower,
                        entt::entity leader)
{
    constexpr float kMaxApproachSpd = 5.0f;  // [m/s]
    const auto* moveCtrl = reg.try_get<MoveCtrl>(follower);
    const auto* leaderId = reg.try_get<EntityId>(leader);
    if (!moveCtrl || !leaderId
        || moveCtrl->moveMode != MoveCtrl::MoveMode::Follow
        || !moveCtrl->hasTarget() || moveCtrl->follow->target != *leaderId)
    {
        return false;
    }
    const auto* tr = reg.try_get<Transform>(follower);
    const auto* leaderTr = reg.try_get<Transform>(leader);
    const auto* leaderPhy = reg.try_get<PhysicsBody>(leader);
    if (!tr || !leaderTr)
    {
        return false;
    }
    const vec2 diff = tr->pos - leaderTr->pos;
    return !leaderPhy
           || glm::dot(leaderPhy->vel, diff)
                  <= kMaxApproachSpd * glm::length(diff);
}

/**
 * A ship only keeps the distance to its leader on its own if it is close to its
 * slot. On the way to it, the leader can be between them.
 */
static bool isInSlot(const entt::registry& reg, entt::entity follower)
{
    constexpr float kMaxDist = 20.0f;  // [m]
    const auto& follow = reg.get<MoveCtrl>(follower).follow;
    const auto* tr = reg.try_get<Transform>(follower);
    return !follow->slot
           || (tr
               && glm::distance(tr->pos, follow->getGoal().sectorPos)
                      < kMaxDist);
}

/** True if other runs the avoidance too and is the one which has to evade */
static bool
givesWay(const entt::registry& reg, entt::entity other, const avoid::Ship& ship)
{
    const auto* collAvoid = reg.try_get<CollAvoid>(other);
    const auto* moveCtrl = reg.try_get<MoveCtrl>(other);
    avoid::Ship otherShip;
    return collAvoid && collAvoid->active && collAvoid->canEvade && moveCtrl
           && moveCtrl->hasTarget() && readShip(reg, other, otherShip)
           && avoid::hasToGiveWay(otherShip, ship);
}

/** All objects which may be hit within the time horizon, nearest first */
static void findObstacles(const SafetyArgs& args,
                          const avoid::Ship& ship,
                          std::vector<avoid::Obstacle>& obstacles)
{
    struct Near
    {
        float time;
        entt::entity entity;
        avoid::Obstacle obst;
    };
    static thread_local std::vector<Near> found;
    const auto& self = ship.aabb;
    const float speed =
        glm::length(ship.vel) + std::max(ship.maxAcc.x, ship.maxAcc.y);
    found.clear();
    // The distance first, it is much cheaper than the relation of the ships
    const auto add = [&](entt::entity entity,
                         const con::AABB& aabb,
                         const vec2& vel,
                         auto&& isObstacle)
    {
        const vec2 gap =
            glm::max(glm::max(aabb.lower - self.upper, self.lower - aabb.upper),
                     vec2(0.0f));
        const float time =
            glm::length(gap) / std::max(speed + glm::length(vel), 1e-3f);
        if (time < avoidParams.horizon && isObstacle())
        {
            found.push_back({time, entity, {.aabb = aabb, .vel = vel}});
        }
    };

    const auto canHit = [&](entt::entity entity)
    {
        return canCollide(*args.reg, args.entity, entity, args.ptrHandle)
               && !isFollowing(*args.reg, entity, args.entity);
    };

    const auto entityId = args.reg->get<EntityId>(args.entity);
    const float cone = getSweepParams().cone;
    con::AABB area = self;
    area.fatten((speed + cone) * avoidParams.horizon);
    args.sector->queryBroadphase(
        area,
        [&](const world::BpUserData& data)
        {
            if (data.type != world::BpUserType::Ecs
                || data.data.ent == args.entity)
            {
                return;
            }
            const auto* bp = args.reg->try_get<Broadphase>(data.data.ent);
            const auto* phy = args.reg->try_get<PhysicsBody>(data.data.ent);
            const vec2 vel = phy ? phy->vel : vec2(0.0f);
            // Faster ones are added below
            if (bp && glm::dot(vel, vel) <= cone * cone)
            {
                add(data.data.ent,
                    bp->fatAABB,
                    vel,
                    [&]() { return canHit(data.data.ent); });
            }
        });
    con::AABB reachable = self;
    reachable.fatten(speed * avoidParams.horizon);
    args.sector->fastBodies.visit(
        reachable,
        [&](const world::FastBody& fast)
        {
            if (fast.id == entityId)
            {
                return;
            }
            const auto* id = args.reg->valid(fast.entity)
                                 ? args.reg->try_get<EntityId>(fast.entity)
                                 : nullptr;
            const bool exists = id && *id == fast.id;
            add(exists ? fast.entity : entt::null,
                fast.aabb,
                fast.vel,
                [&]() { return !exists || canHit(fast.entity); });
        });

    const size_t num = std::min(found.size(), maxObstacles);
    std::partial_sort(found.begin(),
                      found.begin() + ptrdiff_t(num),
                      found.end(),
                      [](const Near& a, const Near& b)
                      { return a.time < b.time; });
    obstacles.clear();
    for (size_t i = 0; i < num; ++i)
    {
        auto& obst = obstacles.emplace_back(found[i].obst);
        if (found[i].entity != entt::null)
        {
            obst.followed = isFollowing(*args.reg, args.entity, found[i].entity)
                            && isInSlot(*args.reg, args.entity);
            obst.givesWay =
                !obst.followed && givesWay(*args.reg, found[i].entity, ship);
        }
    }
}

/**
 * Distance at which the ship has to stop, because something is in the way at
 * the target itself when it arrives. 0 if the target is free.
 * @param targetVel  if the target moves
 */
static float calcBlockedRadius(const avoid::Ship& ship,
                               const vec2& targetVel,
                               const std::vector<avoid::Obstacle>& obstacles)
{
    const auto halfDiag = [](const con::AABB& box)
    { return 0.5f * glm::length(box.upper - box.lower); };
    const float selfRadius = halfDiag(ship.aabb) + avoidParams.safetyDist;
    const float arrival = glm::distance(ship.target, ship.pos)
                          / std::max(glm::length(ship.vel), 20.0f);
    if (arrival > avoidParams.horizon)
    {
        return 0.0f;
    }
    float radius = 0.0f;
    const vec2 target = ship.target + targetVel * arrival;
    con::AABB atTarget = ship.aabb.move(target - ship.pos);
    atTarget.fatten(avoidParams.safetyDist);
    for (const auto& obst : obstacles)
    {
        const con::AABB then = obst.aabb.move(obst.vel * arrival);
        if (!obst.followed && atTarget.overlaps(then))
        {
            radius = std::max(radius,
                              selfRadius + halfDiag(then)
                                  + glm::distance(target, then.center()));
        }
    }
    return radius;
}

static void avoidCollisions(const SafetyArgs& args)
{
    auto& moveCtrl = args.moveCtrl;
    auto* reg = args.reg;
    auto& collAvoid = reg->get<CollAvoid>(args.entity);
    const uint32_t frame = args.ptrHandle->frameCnt;
    const auto* sectorId = reg->try_get<SectorId>(args.entity);
    avoid::Ship ship;
    // The detection has just updated its predictions, else keep the override
    if (collAvoid.lastRunFrame != frame || !sectorId
        || !readShip(*reg, args.entity, ship))
    {
        return;
    }
    const bool active = moveCtrl.override.has_value();
    if (!collAvoid.active || (!active && collAvoid.numPredictions == 0))
    {
        moveCtrl.override.reset();
        moveCtrl.blockedRadius = 0.0f;
        collAvoid.canEvade = true;
        return;
    }

    const auto& ws = args.ptrHandle->world->getWorldShape();
    ship.target =
        (moveCtrl.spPos.pos.toVec2() - sectorId->coord.toVec2()) * ws.sectorSize
        + moveCtrl.spPos.sectorPos;
    static thread_local std::vector<avoid::Obstacle> obstacles;
    findObstacles(args, ship, obstacles);
    const vec2 targetVel = moveCtrl.moveMode == MoveCtrl::MoveMode::Follow
                               ? moveCtrl.follow->goalVel
                               : vec2(0.0f);
    moveCtrl.blockedRadius = calcBlockedRadius(ship, targetVel, obstacles);
    ship.targetRadius = moveCtrl.blockedRadius;
    // A moving target can not be reached now, look ahead
    ship.target += targetVel * avoidParams.horizon;

    const bool emergency = (active && moveCtrl.override->emergency)
                           || avoid::isEmergency(ship, obstacles, avoidParams);
    avoid::Running last{.active = active, .emergency = emergency};
    if (active)
    {
        last.steer = moveCtrl.override->turn;
        last.side = moveCtrl.override->side;
    }
    const auto maneuver =
        avoid::chooseManeuver(ship, obstacles, avoidParams, last);
    collAvoid.canEvade = maneuver.safe;
    if (maneuver.type == avoid::Maneuver::Type::Direct)
    {
        moveCtrl.override.reset();
        return;
    }
    moveCtrl.override = MoveCtrl::Override{
        .pos = {.pos = sectorId->coord, .sectorPos = maneuver.node},
        .maxSpd = maneuver.type == avoid::Maneuver::Type::Brake
                      ? 0.0f
                      : maneuver.speed,
        .turn = maneuver.steer,
        .side = maneuver.side,
        .emergency = emergency,
        // Not updated if something goes wrong, e.g. the sector gets inactive
        .endFrame = collAvoid.nextRunFrame + 30,
    };
}

/** Sorted by priority, the first one with an override wins */
static constexpr SafetyFunction kSafetyFunctions[] = {
    {.name = "collision avoidance",
     .applies = [](const entt::registry& reg, entt::entity entity)
     { return avoidanceEnabled && reg.all_of<CollAvoid>(entity); },
     .run = avoidCollisions},
};

void sysSafetyImpl(world::Sector* sector, float dt, PtrHandle* ptrHandle)
{
    auto* reg = sector->getRegistry()->getRegistry();
    reg->view<EntityId, MoveCtrl>().each(
        [&](auto entity, const EntityId&, MoveCtrl& moveCtrl)
        {
            auto& override = moveCtrl.override;
            if (!moveCtrl.hasTarget() || moveCtrl.nodePassed)
            {
                override.reset();
                moveCtrl.blockedRadius = 0.0f;
                return;
            }
            if (override && ptrHandle->frameCnt > override->endFrame)
            {
                override.reset();
            }
            for (size_t i = 0; i < std::size(kSafetyFunctions); ++i)
            {
                const auto& func = kSafetyFunctions[i];
                // A running function with a higher priority is not disturbed,
                // one with a lower priority starts again later
                if (!func.applies(*reg, entity)
                    || (override && override->function < i))
                {
                    continue;
                }
                if (override && override->function > i)
                {
                    const auto lower = override;
                    override.reset();
                    func.run({sector, reg, entity, ptrHandle, moveCtrl});
                    if (!override)
                    {
                        override = lower;
                        continue;
                    }
                }
                else
                {
                    func.run({sector, reg, entity, ptrHandle, moveCtrl});
                }
                if (override)
                {
                    override->function = uint8_t(i);
                    break;
                }
            }
        });
}

}  // namespace ecs
