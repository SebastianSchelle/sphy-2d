#include "coll-avoidance.hpp"
#include "comp-collavoid.hpp"
#include "comp-ident.hpp"
#include "sys-collavoid.hpp"
#include "tight-path.hpp"
#include <algorithm>
#include <sys-safety.hpp>
#include <world.hpp>

#define CFG_PATH_MANEUVER "engine", "physics", "avoidance", "maneuver"

namespace ecs
{

static bool avoidanceEnabled = true;
static avoid::Params avoidParams;
static size_t maxObstacles = 48;
static bool tightSpacesEnabled = true;

/** Way through a tight space */
struct tight::Route
{
    Path path;
    size_t progress = 0;
    float restWay;  // from the end of the path to the target [m]
    vec2 target;    // changes of it end the route
    def::SectorPos sector;
};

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
    tightSpacesEnabled =
        CFG_FLOAT(config, 1.0f, CFG_PATH_MANEUVER, "tight-spaces") > 0.0f;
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

/** Faster objects are left to the normal avoidance [m/s] */
constexpr float kMaxRouteObstacleSpd = 3.0f;

/** Convex parts of the shape */
static std::vector<tight::Polygon>
readParts(const SafetyArgs& args, entt::entity entity, bool inWorld)
{
    const auto* collider = args.reg->try_get<Collider>(entity);
    const auto* def =
        collider ? collider->getColliderDef(args.ptrHandle->colliderLib)
                 : nullptr;
    const auto* tr = args.reg->try_get<Transform>(entity);
    const auto* trCache = args.reg->try_get<TransformCache>(entity);
    if (!def || !tr || !trCache)
    {
        return {};
    }
    auto parts = def->parts;
    if (inWorld)
    {
        for (auto& part : parts)
        {
            for (auto& v : part)
            {
                v = tr->pos + smath::rotateVec2(v, trCache->s, trCache->c);
            }
        }
    }
    return parts;
}

/** Searches a way with the real shapes, false if there is none */
static bool
planRoute(const SafetyArgs& args, const avoid::Ship& ship, CollAvoid& collAvoid)
{
    // The search takes up to 3 ms, the others have to wait for the next ticks
    constexpr uint32_t kMaxPlans = 1;
    constexpr uint32_t kPlanInterval = 120;
    constexpr size_t kMaxShapes = 300;
    static thread_local uint32_t planFrame = 0;
    static thread_local uint32_t numPlans = 0;
    static thread_local tight::Planner planner;
    const uint32_t frame = args.ptrHandle->frameCnt;
    if (planFrame != frame)
    {
        planFrame = frame;
        numPlans = 0;
    }
    if (numPlans >= kMaxPlans)
    {
        return collAvoid.route != nullptr;  // again in the next run
    }
    ++numPlans;
    collAvoid.nextPlanFrame = frame + kPlanInterval;

    const auto body =
        tight::Body::fromParts(readParts(args, args.entity, false));
    std::vector<std::pair<float, entt::entity>> others;
    con::AABB area{.lower = ship.pos, .upper = ship.pos};
    area.fatten(tight::Planner::calcRange(body) + body.radius);
    args.sector->queryBroadphase(
        area,
        [&](const world::BpUserData& data)
        {
            if (data.type != world::BpUserType::Ecs
                || data.data.ent == args.entity)
            {
                return;
            }
            if (const auto* tr = args.reg->try_get<Transform>(data.data.ent))
            {
                others.emplace_back(glm::distance(tr->pos, ship.pos),
                                    data.data.ent);
            }
        });
    // The nearest are the most important ones
    std::ranges::sort(others);
    std::vector<tight::Polygon> shapes;
    for (const auto& [dist, other] : others)
    {
        const auto* phy = args.reg->try_get<PhysicsBody>(other);
        if ((phy && glm::length(phy->vel) > kMaxRouteObstacleSpd)
            || !canCollide(*args.reg, args.entity, other, args.ptrHandle)
            || isFollowing(*args.reg, other, args.entity))
        {
            continue;
        }
        auto parts = readParts(args, other, true);
        std::ranges::move(parts, std::back_inserter(shapes));
        if (shapes.size() >= kMaxShapes)
        {
            break;
        }
    }
    auto path = planner.plan(
        body,
        {.pos = ship.pos, .rot = args.reg->get<Transform>(args.entity).rot},
        ship.target,
        ship.targetRadius,
        shapes,
        {});
    if (path.size() < 2)
    {
        collAvoid.route.reset();
        return false;
    }
    collAvoid.route = std::make_shared<tight::Route>(
        tight::Route{.path = std::move(path),
                     .restWay = planner.getRestWay(),
                     .target = ship.target,
                     .sector = args.reg->get<SectorId>(args.entity).coord});
    return true;
}

/** Sets the override, false if the route is finished or can not be used now */
static bool followRoute(const SafetyArgs& args,
                        const avoid::Ship& ship,
                        const std::vector<avoid::Obstacle>& obstacles,
                        CollAvoid& collAvoid)
{
    constexpr float kMaxTargetMove = 20.0f;    // [m]
    constexpr float kFastObstacleTime = 1.5f;  // [s]
    constexpr float kMaxSpd = 30.0f;           // [m/s]
    constexpr float kMinRestWay = 20.0f;       // [m]
    const uint32_t frame = args.ptrHandle->frameCnt;
    const auto coord = args.reg->get<SectorId>(args.entity).coord;
    if (!collAvoid.route)
    {
        return false;
    }
    if (collAvoid.route->sector != coord
        || glm::distance(collAvoid.route->target, ship.target) > kMaxTargetMove)
    {
        collAvoid.route.reset();
        return false;
    }
    // Others may have moved
    if (frame >= collAvoid.nextPlanFrame && !planRoute(args, ship, collAvoid))
    {
        return false;
    }
    for (const auto& obst : obstacles)
    {
        if (glm::length(obst.vel) > kMaxRouteObstacleSpd
            && con::AABB::timeToOverlap(
                ship.aabb, obst.aabb, obst.vel - ship.vel, kFastObstacleTime))
        {
            return false;
        }
    }
    // The path ends at the border of the searched area
    if (collAvoid.route->progress + 2 >= collAvoid.route->path.size()
        && collAvoid.route->restWay > ship.targetRadius + kMinRestWay
        && !planRoute(args, ship, collAvoid))
    {
        return false;
    }
    auto& route = *collAvoid.route;
    const float rot = args.reg->get<Transform>(args.entity).rot;
    const auto cmd = tight::follow(route.path,
                                   route.progress,
                                   ship.pos,
                                   rot,
                                   std::min(ship.maxAcc.x, ship.maxAcc.y),
                                   std::min(ship.maxSpd, kMaxSpd));
    // The rest is nearly straight: the normal avoidance is faster
    constexpr float kMaxDetour = 1.1f;
    float rest =
        route.restWay + glm::distance(route.path[route.progress].pos, ship.pos);
    float clearance = 1e9f;
    for (size_t i = route.progress; i < route.path.size(); ++i)
    {
        clearance = std::min(clearance, route.path[i].clearance);
        if (i > route.progress)
        {
            rest += glm::distance(route.path[i].pos, route.path[i - 1].pos);
        }
    }
    const bool isOpen =
        clearance > avoidParams.safetyDist
        && rest < kMaxDetour * glm::distance(ship.pos, ship.target)
                      + ship.targetRadius
        && avoid::chooseManeuver(ship, obstacles, avoidParams, {.active = true})
                   .type
               == avoid::Maneuver::Type::Direct;
    if (cmd.finished || isOpen)
    {
        collAvoid.route.reset();
        return false;
    }
    collAvoid.routeFrames += collAvoid.nextRunFrame - frame;
    args.moveCtrl.override = MoveCtrl::Override{
        .pos = {.pos = coord, .sectorPos = cmd.pos},
        .maxSpd = cmd.speed,
        .turn = false,
        .side = 0,
        .emergency = false,
        .endFrame = collAvoid.nextRunFrame + 30,
        .rot = cmd.rot,
    };
    return true;
}

/** True if the ship evades for a long time, but does not get closer */
static bool updateProgress(const SafetyArgs& args,
                           const avoid::Ship& ship,
                           CollAvoid& collAvoid)
{
    constexpr float kMaxTargetMove = 20.0f;  // [m]
    constexpr float kMinProgress = 2.0f;     // [m]
    constexpr uint32_t kMaxFrames = 180;
    const uint32_t frame = args.ptrHandle->frameCnt;
    const float dist = glm::distance(ship.pos, ship.target);
    const bool newTarget =
        glm::distance(ship.target, collAvoid.lastTarget) > kMaxTargetMove;
    if (newTarget)
    {
        collAvoid.routeFrames = 0;
        collAvoid.lastTarget = ship.target;
    }
    if (newTarget || dist < collAvoid.bestDist - kMinProgress
        || !args.moveCtrl.override)
    {
        collAvoid.bestDist = dist;
        collAvoid.bestFrame = frame;
    }
    return frame - collAvoid.bestFrame > kMaxFrames;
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
        collAvoid.route.reset();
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

    const bool isStuck = updateProgress(args, ship, collAvoid);
    if (followRoute(args, ship, obstacles, collAvoid))
    {
        collAvoid.canEvade = false;  // others have to evade
        return;
    }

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
    // Places in a formation and in a fight move all the time
    const bool isFixedTarget = moveCtrl.moveMode == MoveCtrl::MoveMode::MoveTo
                               || (moveCtrl.follow && !moveCtrl.follow->slot
                                   && !moveCtrl.follow->stance);
    if (tightSpacesEnabled && isFixedTarget && !collAvoid.route
        && frame >= collAvoid.nextPlanFrame
        && (!maneuver.safe || isStuck
            || maneuver.type == avoid::Maneuver::Type::Brake)
        && planRoute(args, ship, collAvoid)
        && followRoute(args, ship, obstacles, collAvoid))
    {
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
