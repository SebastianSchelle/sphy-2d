#include "objb-recipes.hpp"
#include "pool-objects.hpp"
#include "ptr-handle.hpp"
#include "sector.hpp"
#include <algorithm>
#include <cmath>
#include <coll-solver.hpp>
#include <comp-ai.hpp>
#include <comp-collect-filter.hpp>
#include <comp-ident.hpp>
#include <comp-phy.hpp>
#include <comp-storage.hpp>
#include <comp-struct.hpp>
#include <config-manager/config-manager.hpp>
#include <engine.hpp>
#include <event-dispatcher.hpp>
#include <fuel.hpp>
#include <item-burst.hpp>
#include <move-nav.hpp>
#include <optional>
#include <sys-collavoid.hpp>
#include <sys-phy.hpp>

#define CFG_PATH_COLLISION "engine", "physics", "collision"

namespace ecs
{

const float velMargin = nav::kVelMargin;
const float haltVel = 1.0f;       // [m/s] slower: has stopped
const float alignRotVel = 0.05f;  // [rad/s]
constexpr uint32_t kRotatingQueryInterval = 8;  // [ticks]
const float posDeadband = 0.1f;
const float velDeadband = 0.04f;
const float rotDeadband = 0.03f;
const float rotVelDeadband = 0.03f;

static solver::Params solverParams;
static float collisionEventMinSpeed = 1.0f;

void initCollisions(const cfg::ConfigManager& config)
{
    const solver::Params defaults;
    solverParams = {
        .friction = CFG_FLOAT(
            config, defaults.friction, CFG_PATH_COLLISION, "friction"),
        .maxRotVel = CFG_FLOAT(
            config, defaults.maxRotVel, CFG_PATH_COLLISION, "max-rot-vel"),
    };
    collisionEventMinSpeed =
        CFG_FLOAT(config, 1.0f, CFG_PATH_COLLISION, "event-min-speed");
}

/** Only for entities of this sector, or if no sector is updated */
static void readFollowTarget(MoveCtrl::Follow& follow,
                             world::Sector* sector,
                             entt::entity target)
{
    const auto* reg = sector->getRegistry()->getRegistry();
    const auto* transform = reg->try_get<Transform>(target);
    const auto* physicsBody = reg->try_get<PhysicsBody>(target);
    follow.known = transform != nullptr;
    if (transform)
    {
        follow.pos = {.pos = sector->getCoords(), .sectorPos = transform->pos};
        follow.rot = transform->rot;
        // Nothing moves in inactive sectors
        follow.vel = physicsBody && sector->isActive() ? physicsBody->vel
                                                       : vec2(0.0f, 0.0f);
    }
}

/** Updates position and velocity, returns false if the target is gone */
static bool updateFollow(MoveCtrl::Follow& follow,
                         EntityId self,
                         world::Sector* sector,
                         float dt,
                         PtrHandle* ptrHandle)
{
    constexpr uint32_t kRemoteInterval = 6;  // [ticks]
    const auto* slot = ptrHandle->registryMapping->getEntity(follow.target);
    if (!slot)
    {
        follow.known = false;
        return false;
    }
    if (slot->sectorId == sector->getId())
    {
        readFollowTarget(follow, sector, slot->entity);
        return true;
    }
    // Other sectors can only be read between the updates
    follow.pos.sectorPos += follow.vel * dt;
    if (!follow.known || ptrHandle->frameCnt >= follow.nextRequestFrame)
    {
        follow.nextRequestFrame = ptrHandle->frameCnt + kRemoteInterval;
        sector->addSingleThreadedTask(
            [sector, self, target = follow.target](PtrHandle* ptrHandle)
            {
                auto* mapping = ptrHandle->registryMapping;
                const auto* selfSlot = mapping->getEntity(self);
                const auto* targetSlot = mapping->getEntity(target);
                auto* targetSector =
                    targetSlot
                        ? ptrHandle->world->getSector(targetSlot->sectorId)
                        : nullptr;
                if (!selfSlot || selfSlot->sectorId != sector->getId()
                    || !targetSector)
                {
                    return;
                }
                auto* moveCtrl =
                    sector->getRegistry()->getRegistry()->try_get<MoveCtrl>(
                        selfSlot->entity);
                if (moveCtrl && moveCtrl->follow
                    && moveCtrl->follow->target == target)
                {
                    readFollowTarget(
                        *moveCtrl->follow, targetSector, targetSlot->entity);
                }
            });
    }
    return true;
}

void sysMoveCtrlImpl(world::Sector* sector, float dt, PtrHandle* ptrHandle)
{
    auto* reg = sector->getRegistry()->getRegistry();
    reg->view<EntityId,
              SectorId,
              MoveCtrl,
              Transform,
              TransformCache,
              PhysicsBody,
              PhyThrust>()
        .each(
            [ptrHandle, reg, sector, dt](auto entity,
                                         const EntityId& entityId,
                                         auto& sectorId,
                                         auto& moveCtrl,
                                         auto& transform,
                                         auto& transformCache,
                                         auto& physicsBody,
                                         auto& phyThrust)
            {
                vec2 d_w;
                vec2 d_l;
                float d_l_mag;
                bool calcLocalSpaceVectorsDone = false;
                const float s = transformCache.s;
                const float c = transformCache.c;

                auto calcLocalSpaceVectors = [&](def::SectorCoords trgt)
                {
                    vec2 relTargetPos =
                        (trgt.pos.toVec2() - sectorId.coord.toVec2())
                            * ptrHandle->world->getWorldShape().sectorSize
                        + trgt.sectorPos;
                    d_w = relTargetPos - transform.pos;
                    d_l = smath::rotateVec2(d_w, -s, c);
                    d_l_mag = glm::length(d_l);
                    calcLocalSpaceVectorsDone = true;
                };

                auto toLocal = [&](const def::SectorCoords& trgt)
                {
                    calcLocalSpaceVectors(trgt);
                    return d_l;
                };

                // Desired velocity of a safety function
                auto calcOverrideVel = [&](const vec2& v_vel_l)
                {
                    const auto& over = *moveCtrl.override;
                    const vec2 toNode = toLocal(over.pos);
                    if (over.maxSpd <= 0.0f || d_l_mag <= 1e-2f)
                    {
                        return vec2(0.0f, 0.0f);
                    }
                    const vec2 v_des_l = over.maxSpd * toNode / d_l_mag;
                    return over.turn ? nav::limitSlide(v_des_l, v_vel_l)
                                     : v_des_l;
                };

                // Thrust control =====================
                const bool isMoveTo =
                    moveCtrl.moveMode == MoveCtrl::MoveMode::MoveTo;
                const bool isFlyby =
                    moveCtrl.arriveMode == MoveCtrl::ArriveMode::Flyby;
                bool isAtTarget = false;
                auto ctrlPos = [&]()
                {
                    const float m = physicsBody.mass;
                    const vec2 v_vel_l =
                        smath::rotateVec2(physicsBody.vel, -s, c);
                    const float v = glm::length(v_vel_l);
                    const vec2 maxAcc = vec2(phyThrust.thrustManeuverMax,
                                             phyThrust.thrustMainMax)
                                        / m;

                    // Is the target of the task reached? Also checked while it
                    // is overridden, the ship may still pass it.
                    nav::Leg leg{.toNode = toLocal(moveCtrl.spPos),
                                 .posError = moveCtrl.allowedPosError
                                             + moveCtrl.blockedRadius,
                                 .stop = !isFlyby,
                                 .maxSpd = phyThrust.maxSpd};
                    const float dist = d_l_mag;
                    isAtTarget = dist < leg.posError;
                    if (isFlyby)
                    {
                        moveCtrl.rotReached = true;
                        moveCtrl.posReached = nav::hasPassed(
                            leg.toNode, v_vel_l, dt, leg.posError);
                        moveCtrl.nodePassed = moveCtrl.posReached;
                        if (moveCtrl.posReached)
                        {
                            return;
                        }
                    }
                    else
                    {
                        moveCtrl.posReached = isAtTarget && v < haltVel;
                    }

                    vec2 v_des_l = vec2(0.0f, 0.0f);
                    if (moveCtrl.override)
                    {
                        v_des_l = calcOverrideVel(v_vel_l);
                    }
                    else if (!isAtTarget)
                    {
                        if (moveCtrl.blockedRadius > 0.0f)
                        {
                            // Stop in front of the object
                            leg.stop = true;
                            leg.toNode *=
                                (dist - moveCtrl.blockedRadius) / dist;
                        }
                        else if (isFlyby && moveCtrl.nextPos)
                        {
                            leg.toNext =
                                toLocal(*moveCtrl.nextPos) - leg.toNode;
                            leg.nextStop = moveCtrl.nextStop;
                            toLocal(moveCtrl.spPos);
                        }
                        v_des_l = nav::limitSlide(
                            nav::calcLegVel(leg, v_vel_l, maxAcc), v_vel_l);
                    }

                    const bool inPosDeadzone = !moveCtrl.override
                                               && dist < posDeadband
                                               && v < velDeadband;
                    if (inPosDeadzone)
                    {
                        phyThrust.setThrustNone();
                    }
                    else
                    {
                        const vec2 err = v_des_l - v_vel_l;
                        const vec2 thrust = ptrHandle->kpThrust * m * err;
                        phyThrust.setThrustLocal(thrust, s, c);
                    }
                };

                auto ctrlVelLoc = [&](vec2 trgt)
                {
                    const float m = physicsBody.mass;
                    const vec2 v_vel = physicsBody.vel;
                    const vec2 v_vel_l = smath::rotateVec2(v_vel, -s, c);
                    const vec2 err = trgt - v_vel_l;
                    const vec2 thrust = ptrHandle->kpThrust * m * err;
                    phyThrust.setThrustLocal(thrust, s, c);
                };

                // Direction of the front while following, in the world
                std::optional<vec2> followDir;
                auto ctrlFollow = [&]()
                {
                    auto& follow = *moveCtrl.follow;
                    const vec2 v_vel_l =
                        smath::rotateVec2(physicsBody.vel, -s, c);
                    const vec2 maxAcc = vec2(phyThrust.thrustManeuverMax,
                                             phyThrust.thrustMainMax)
                                        / physicsBody.mass;
                    // A slot of a formation can be outside of the world
                    const auto goal =
                        follow.slot ? ptrHandle->world->translateOOBCoords(
                                          follow.getGoal())
                                    : follow.pos;
                    const vec2 toTarget = toLocal(goal);
                    const vec2 toTargetWorld = d_w;
                    follow.goalVel = follow.vel;
                    if (follow.slot)
                    {
                        moveCtrl.spPos = goal;
                    }
                    else if (d_l_mag > 1e-2f)
                    {
                        // Also used by the collision avoidance
                        moveCtrl.spPos = {.pos = follow.pos.pos,
                                          .sectorPos =
                                              follow.pos.sectorPos
                                              - d_w / d_l_mag * follow.dist};
                    }
                    const nav::FollowLeg leg{
                        .toTarget = toTarget,
                        .targetVel = smath::rotateVec2(follow.vel, -s, c),
                        .dist = follow.slot ? 0.0f : follow.dist,
                        .maxSpd = phyThrust.maxSpd,
                        .blocked = moveCtrl.blockedRadius};
                    vec2 stanceVel(0.0f, 0.0f);
                    if (follow.stance)
                    {
                        // Flies there forwards, starts to turn when it arrives
                        const float enter = follow.dist + follow.stance->band;
                        const float dist = glm::length(toTarget);
                        follow.inStance =
                            dist < (follow.inStance ? 1.3f : 1.0f) * enter;
                        stanceVel = nav::calcStanceVel(leg,
                                                       follow.stance->band,
                                                       follow.stance->orbitSpd,
                                                       maxAcc);
                    }
                    const bool inStance = follow.stance && follow.inStance;
                    if (inStance)
                    {
                        // Where it will be soon, for the collision avoidance
                        constexpr float lookAhead = 2.0f;  // [s]
                        const vec2 vel_w = smath::rotateVec2(stanceVel, s, c);
                        follow.goalVel = follow.stance->orbitSpd != 0.0f
                                             ? follow.vel
                                             : vec2(0.0f, 0.0f);
                        moveCtrl.spPos = ptrHandle->world->translateOOBCoords(
                            {.pos = sectorId.coord,
                             .sectorPos =
                                 transform.pos
                                 + (vel_w - follow.goalVel) * lookAhead});
                    }
                    if (moveCtrl.override)
                    {
                        ctrlVelLoc(calcOverrideVel(v_vel_l));
                        return;
                    }
                    if (inStance)
                    {
                        // Slides, the turrets need the direction to the target
                        ctrlVelLoc(stanceVel);
                        const float bearing = follow.stance->bearing;
                        followDir = smath::rotateVec2(
                            toTargetWorld, sinf(-bearing), cosf(-bearing));
                        return;
                    }
                    const vec2 want = nav::calcFollowVel(leg, maxAcc);
                    // If there is no need to fly: look at the target or into
                    // the direction of the formation
                    constexpr float minTurnSpd = 8.0f;  // [m/s]
                    const vec2 idleDir =
                        follow.slot
                            ? smath::rotateVec2(vec2(0.0f, 1.0f), follow.rot)
                            : toTargetWorld;
                    followDir = glm::length(want) > minTurnSpd
                                    ? smath::rotateVec2(want, s, c)
                                    : idleDir;
                    ctrlVelLoc(nav::limitSlide(want, v_vel_l));
                };

                auto ctrlVelLocMain = [&](float trgt)
                {
                    const float m = physicsBody.mass;
                    const vec2 v_vel = physicsBody.vel;
                    const float v_vel_l_main =
                        smath::rotateVec2(v_vel, -s, c).y;
                    const float err = trgt - v_vel_l_main;
                    const float thrust = ptrHandle->kpThrust * m * err;
                    phyThrust.setThrustLocalMain(thrust, s, c);
                };

                auto ctrlVelLocManeuver = [&](float trgt)
                {
                    const float m = physicsBody.mass;
                    const vec2 v_vel = physicsBody.vel;
                    const float v_vel_l_maneuver =
                        smath::rotateVec2(v_vel, -s, c).x;
                    const float err = trgt - v_vel_l_maneuver;
                    const float thrust = ptrHandle->kpThrust * m * err;
                    phyThrust.setThrustLocalManeuver(thrust, s, c);
                };

                const bool isFollow =
                    moveCtrl.moveMode == MoveCtrl::MoveMode::Follow;
                if (isFollow
                    && (!moveCtrl.follow
                        || !updateFollow(
                            *moveCtrl.follow, entityId, sector, dt, ptrHandle)))
                {
                    // Nothing to follow anymore, the task has to react
                    if (auto* ai = reg->template try_get<Ai>(entity))
                    {
                        ai->nextRunFrame = ptrHandle->frameCnt;
                    }
                }

                switch (moveCtrl.moveMode)
                {
                    case MoveCtrl::MoveMode::Follow:
                    {
                        if (moveCtrl.hasTarget())
                        {
                            ctrlFollow();
                        }
                        else
                        {
                            ctrlVelLoc(vec2(0.0f, 0.0f));
                        }
                        break;
                    }
                    case MoveCtrl::MoveMode::MoveTo:
                    {
                        if (!moveCtrl.nodePassed)
                        {
                            ctrlPos();
                        }
                        break;
                    }
                    case MoveCtrl::MoveMode::Brake:
                    {
                        ctrlVelLoc(vec2(0.0f, 0.0f));
                        break;
                    }
                    case MoveCtrl::MoveMode::BrakeMain:
                    {
                        ctrlVelLocMain(0.0f);
                        break;
                    }
                    case MoveCtrl::MoveMode::BrakeManeuver:
                    {
                        ctrlVelLocManeuver(0.0f);
                        break;
                    }
                    default:
                        break;
                }

                // Torque control =====================
                auto ctrlAngle = [&](float trgt)
                {
                    const float angleErr =
                        smath::angleError(trgt, transform.rot);
                    moveCtrl.rotReached =
                        std::abs(angleErr) < moveCtrl.allowedRotError;
                    const float maxAngAcc =
                        phyThrust.maxTorque / physicsBody.inertia;
                    const float desWMag =
                        velMargin
                        * std::sqrt(std::max(
                            0.0f, 2.0f * maxAngAcc * std::abs(angleErr)));
                    const float maxRotVel = std::max(0.0f, phyThrust.maxRotVel);
                    float desW = std::min(desWMag, maxRotVel);
                    desW *= glm::sign(angleErr);
                    const bool inRotDeadzone =
                        std::abs(angleErr) < rotDeadband
                        && std::abs(physicsBody.rotVel) < rotVelDeadband;
                    if (inRotDeadzone)
                    {
                        phyThrust.setTorque(0.0f);
                    }
                    else
                    {
                        const float werr = desW - physicsBody.rotVel;
                        float trq =
                            ptrHandle->kpTurn * werr * physicsBody.inertia;
                        phyThrust.setTorque(trq);
                    }
                };

                auto ctrlW = [&](float trgt)
                {
                    const float werr = trgt - physicsBody.rotVel;
                    float trq = ptrHandle->kpTurn * werr * physicsBody.inertia;
                    phyThrust.setTorque(trq);
                };

                const bool align =
                    isMoveTo && isAtTarget && !moveCtrl.override
                    && moveCtrl.arriveMode == MoveCtrl::ArriveMode::Align;
                auto turnMode = moveCtrl.turnMode;
                if (align || (isMoveTo && moveCtrl.nodePassed))
                {
                    turnMode = MoveCtrl::TurnMode::None;
                }
                else if ((isMoveTo || isFollow) && moveCtrl.override
                         && moveCtrl.override->rot)
                {
                    turnMode = MoveCtrl::TurnMode::None;
                    moveCtrl.spRot = *moveCtrl.override->rot;
                    ctrlAngle(moveCtrl.spRot);
                }
                else if ((isMoveTo || isFollow) && moveCtrl.override
                         && !moveCtrl.override->turn)
                {
                    // Strafe
                    turnMode = MoveCtrl::TurnMode::Brake;
                }
                else if (followDir)
                {
                    turnMode = MoveCtrl::TurnMode::None;
                    if (glm::length(*followDir) > 1e-2f)
                    {
                        moveCtrl.spRot = atan2f(-followDir->x, followDir->y);
                    }
                    ctrlAngle(moveCtrl.spRot);
                }
                else if (isFollow && !moveCtrl.hasTarget())
                {
                    turnMode = MoveCtrl::TurnMode::Brake;
                }
                switch (turnMode)
                {
                    case MoveCtrl::TurnMode::Forward:
                    {
                        if (!calcLocalSpaceVectorsDone)
                        {
                            calcLocalSpaceVectors(moveCtrl.spPos);
                        }
                        const float minFFDist =
                            std::get<MoveCtrl::MCForwardData>(
                                moveCtrl.faceDirData)
                                .minFaceForwardDist;
                        if (d_l_mag > minFFDist)
                        {
                            // World is Y-down; sprites use local +Y as forward.
                            // After CW rotation by `rot`, local +Y maps to
                            // (-sin(rot), cos(rot)) in world — align that with
                            // dir.
                            moveCtrl.spRot = atan2f(-d_w.x, d_w.y);
                        }
                        ctrlAngle(moveCtrl.spRot);
                    }
                    break;
                    case MoveCtrl::TurnMode::TargetPoint:
                    {
                        vec2 tgtDir = vec2(moveCtrl.lookAt.x - transform.pos.x,
                                           moveCtrl.lookAt.y - transform.pos.y);
                        if (fabs(tgtDir.x) + fabs(tgtDir.y)
                            > ptrHandle->minFaceTargetDist)
                        {
                            moveCtrl.spRot = atan2f(-tgtDir.x, tgtDir.y);
                        }
                        ctrlAngle(moveCtrl.spRot);
                    }
                    break;
                    case MoveCtrl::TurnMode::Brake:
                    {
                        ctrlW(0.0f);
                    }
                    break;
                    default:
                        break;
                }
                if (align)
                {
                    moveCtrl.spRot = moveCtrl.alignRot;
                    ctrlAngle(moveCtrl.alignRot);
                    moveCtrl.rotReached =
                        moveCtrl.rotReached
                        && std::abs(physicsBody.rotVel) < alignRotVel;
                }
                else if (isMoveTo
                         && moveCtrl.arriveMode == MoveCtrl::ArriveMode::Align)
                {
                    // Only the final rotation counts
                    moveCtrl.rotReached = false;
                }

                // Tasks run rarely, but the next node is needed now
                if (isMoveTo && moveCtrl.isReached())
                {
                    if (auto* ai = reg->template try_get<Ai>(entity))
                    {
                        ai->nextRunFrame = ptrHandle->frameCnt;
                    }
                }
            });
}


void sysPhyThrustImpl(world::Sector* sector, float dt, PtrHandle* ptrHandle)
{
    auto* reg = sector->getRegistry()->getRegistry();
    auto& itemLib = ptrHandle->modManager->getItemLib();
    const auto fuelHandle = itemLib.getHandle(ptrHandle->fuelItem);
    const auto* fuelItem = itemLib.getItem(fuelHandle);
    const float fuelRate =
        ptrHandle->fuelConsumption * ptrHandle->volumeMultiplier
        / (fuelItem ? std::max(fuelItem->volume, 1e-6f) : 1.0f);
    // The fuel is in the storage, without it there is no thrust
    reg->view<PhysicsBody, PhyThrust, TransformCache, Storage>().each(
        [ptrHandle, dt, &fuelHandle, fuelItem, fuelRate](auto entity,
                                                         auto& physicsBody,
                                                         auto& phyThrust,
                                                         const auto& cache,
                                                         auto& storage)
        {
            if (physicsBody.rotVel > phyThrust.maxRotVel
                && phyThrust.torque > 0)
            {
                phyThrust.torque = 0.0;
            }
            else if (physicsBody.rotVel < -phyThrust.maxRotVel
                     && phyThrust.torque < 0)
            {
                phyThrust.torque = 0.0;
            }
            physicsBody.rotAcc += phyThrust.torque / physicsBody.inertia;

            vec2 thrustApply = nav::limitThrust(phyThrust.thrustGlobal,
                                                physicsBody.vel,
                                                physicsBody.mass,
                                                phyThrust.maxSpd,
                                                ptrHandle->linDrag,
                                                dt);
            if (!std::isfinite(thrustApply.x) || !std::isfinite(thrustApply.y))
            {
                LG_W("PhyThrust1 thrustApply is invalid");
                exit(1);
            }
            const float fuelPart = fuel::burn(
                phyThrust.fuelReserve,
                fuel::calcConsumption(
                    smath::rotateVec2(thrustApply, -cache.s, cache.c),
                    fuelRate,
                    dt),
                [&](uint32_t units)
                {
                    return fuelItem ? storage.removeItem(
                                          fuelHandle, *fuelItem, units)
                                    : 0u;
                });
            thrustApply *= fuelPart;
            physicsBody.acc += thrustApply / physicsBody.mass;

            // Reset thrust after each update cycle
            // Only the part which makes the ship faster is shown. The rest
            // holds the speed against the drag.
            phyThrust.thrustApplied =
                fuelPart * phyThrust.thrustLocal
                * nav::calcThrustEffect(phyThrust.thrustGlobal,
                                        physicsBody.vel,
                                        physicsBody.mass,
                                        phyThrust.maxSpd,
                                        ptrHandle->linDrag);
            phyThrust.torque = 0.0f;
            phyThrust.thrustGlobal = vec2(0.0f);
            phyThrust.thrustLocal = vec2(0.0f);

            // LG_D("PhyThrust update for entity: {} PhyThrust: {}", entity,
            // *phyThrust);
        });
}


void sysPhysicsImpl(world::Sector* sector, float dt, PtrHandle* ptrHandle)
{
    auto* reg = sector->getRegistry()->getRegistry();
    const float fastSpd = getSweepParams().cone;
    const float horizon = getSweepParams().timeHorizon;
    // Rebuilt every frame, read by sysCollAvoid in the next one
    sector->fastBodies.clear();
    reg->view<EntityId,
              SectorId,
              Transform,
              TransformCache,
              PhysicsBody,
              Broadphase>()
        .each(
            [ptrHandle, dt, reg, sector, fastSpd, horizon](auto entity,
                                                           auto& entityId,
                                                           auto& sectorId,
                                                           auto& transform,
                                                           auto& transformCache,
                                                           auto& physicsBody,
                                                           auto& broadphase)
            {
                physicsBody.acc += -ptrHandle->linDrag * physicsBody.vel;
                physicsBody.rotAcc +=
                    -ptrHandle->angDrag
                    * (physicsBody.rotVel - physicsBody.naturalRotation);
                physicsBody.vel += physicsBody.acc * dt;
                physicsBody.rotVel += physicsBody.rotAcc * dt;
                bool hasSignificantSpd =
                    (fabsf(physicsBody.vel.x) + fabsf(physicsBody.vel.y)
                     > 1e-6f);
                bool hasSignificantRotSpd = (fabsf(physicsBody.rotVel) > 1e-5f);
                if (hasSignificantRotSpd)
                {
                    transform.rot += physicsBody.rotVel * dt;
                    if (transform.rot < 0.0f)
                    {
                        transform.rot += 2.0f * M_PIf;
                    }
                    else if (transform.rot >= 2.0f * M_PIf)
                    {
                        transform.rot -= 2.0f * M_PIf;
                    }
                    transformCache.c = cosf(transform.rot);
                    transformCache.s = sinf(transform.rot);
                }
                if (hasSignificantSpd)
                {
                    transform.pos += physicsBody.vel * dt;
                }

                auto* collider = reg->try_get<Collider>(entity);
                if (collider && (hasSignificantSpd || hasSignificantRotSpd))
                {
                    const gobj::Collider* colliderDef =
                        collider->getColliderDef(ptrHandle->colliderLib);
                    con::AABB newAabb =
                        calculateAABB(transform, transformCache, colliderDef);
                    if (broadphase.proxyId > Broadphase::INVALID_PROXY_ID)
                    {
                        sector->moveAabbProxy(broadphase.proxyId, newAabb);
                    }
                    broadphase.fatAABB = newAabb;
                    // Everything which flies into an object that only rotates
                    // is found by its own query. So this is only needed for two
                    // objects which do not move, a short delay is fine.
                    if (hasSignificantSpd
                        || (ptrHandle->frameCnt + entityId.index)
                                   % kRotatingQueryInterval
                               == 0)
                    {
                        sector->addBroadphaseQueryEntity(entity);
                    }
                    if (glm::dot(physicsBody.vel, physicsBody.vel)
                        > fastSpd * fastSpd)
                    {
                        sector->fastBodies.add(
                            {.id = entityId,
                             .entity = entity,
                             .aabb = newAabb,
                             .path = newAabb.sweep(physicsBody.vel, horizon),
                             .vel = physicsBody.vel},
                            horizon);
                    }
                }

                // Check for sector switch
                ptrHandle->world->checkSectorSwitchAfterMove(
                    entityId, entity, &sectorId, &transform, ptrHandle);

                // Reset acceleration after game update
                physicsBody.acc = {0, 0};
                physicsBody.rotAcc = 0;

                /*
                    1.check AABB bounds and recalculate if needed
                    2. if recalculated fatAABB, moveProxy in aabbTree
                    3. broad phase query for object
                    4. SAT for broadphase results
                */

                // LG_D("PhysicsBody update for entity: {} PhysicsBody: {}",
                // entity, *physicsBody); LG_D("Transform update for entity: {}
                // Transform:
                // {}", entity, *transform);
            });
    sector->fastBodies.sort();
}

struct ColResolveParams
{
    PtrHandle* ptrHandle;
    world::Sector* sector;
    const Contact& contact;
    const std::pair<entt::entity, entt::entity>& collision;
    entt::entity actionEnt;
    entt::entity otherEnt;
};

namespace
{
constexpr float kGoldenAngleRad = 2.39996323f;

static float parentBreakupSpreadRadius(PtrHandle* ptrHandle,
                                       const gobj::Asteroid& parentDef)
{
    if (!parentDef.collider.isValid())
    {
        return 1.0f;
    }
    const gobj::Collider* collider =
        ptrHandle->modManager->getColliderLib().getItem(parentDef.collider);
    if (collider == nullptr || collider->vertices.empty())
    {
        return 1.0f;
    }
    const vec2 ext = smath::colliderLocalExtents(collider->vertices);
    return std::max(0.35f, 0.45f * std::max(ext.x, ext.y));
}

static void
spawnParentAsteroidChildren(PtrHandle* ptrHandle,
                            world::Sector* sector,
                            const Transform& parentTransform,
                            const gobj::AsteroidParentdata& parentData,
                            const gobj::Asteroid& parentDef)
{
    std::vector<gobj::AsteroidHandle> children;
    for (const auto& [handle, count] : parentData.children)
    {
        if (handle.isValid())
        {
            const auto num =
                size_t(count + itemburst::randomFloat(0.0f, 0.9999f));
            children.insert(children.end(), num, handle);
        }
    }
    const size_t totalSpawns = children.size();
    if (totalSpawns == 0)
    {
        return;
    }

    const float spreadRadius = parentBreakupSpreadRadius(ptrHandle, parentDef);
    const vec2 center = parentTransform.pos;
    size_t spawnIndex = 0;

    for (const gobj::AsteroidHandle& child : children)
    {
        vec2 offset = vec2(0.0f, 0.0f);
        if (totalSpawns > 1)
        {
            const float ring = std::sqrt((static_cast<float>(spawnIndex) + 0.5f)
                                         / static_cast<float>(totalSpawns));
            const float theta =
                static_cast<float>(spawnIndex) * kGoldenAngleRad;
            offset =
                vec2(std::cos(theta), std::sin(theta)) * spreadRadius * ring;
        }

        Transform childTransform = parentTransform;
        childTransform.pos = center + offset;
        if (offset.x != 0.0f || offset.y != 0.0f)
        {
            childTransform.rot = std::atan2(offset.x, offset.y);
        }

        objb::AsteroidRecipe rec2(child);
        // todo: add natural rotation, but first setup global random
        // generator
        rec2.spawn({.ptrHandle = ptrHandle,
                    .sector = sector,
                    .pos = childTransform.pos,
                    .rot = childTransform.rot,
                    .naturalRot = 0.0f});
        ++spawnIndex;
    }
}

}  // namespace


void damageAndMine(ecs::Asteroid& asteroid,
                   PtrHandle* ptrHandle,
                   world::Sector* sector,
                   float dmg,
                   entt::entity ast,
                   const vec2& collPos,
                   const GenericHandle& faction)
{
    auto reg = sector->getRegistry()->getRegistry();
    asteroid.damage(
        ptrHandle,
        dmg,
        [sector, reg, ptrHandle, ast, collPos, faction](gobj::ItemHandle handle,
                                                        uint32_t quantity)
        {
            gobj::Item* item =
                ptrHandle->modManager->getItemLib().getItem(handle);
            if (!item)
            {
                return;
            }
            ecs::EntityId otherEntId = reg->get<ecs::EntityId>(ast);
            const Transform& astTransform = reg->get<Transform>(ast);
            opool::ItemClaim claim;
            claim.reserve(
                faction, ptrHandle->simTime, ptrHandle->itemReservation);
            itemburst::spawn(ptrHandle,
                             sector,
                             itemburst::calcEscape(astTransform.pos, collPos),
                             handle,
                             quantity,
                             otherEntId,
                             claim);
        });
    if (asteroid.volume <= 0.0f)
    {
        auto* asteroidData = ptrHandle->modManager->getAsteroidLib().getItem(
            gobj::AsteroidHandle(asteroid.asteroidHandle));
        if (asteroidData)
        {
            if (asteroidData->type == gobj::AsteroidType::Parent)
            {
                auto& parentData =
                    std::get<gobj::AsteroidParentdata>(asteroidData->content);
                auto transform = reg->get<Transform>(ast);
                spawnParentAsteroidChildren(
                    ptrHandle, sector, transform, parentData, *asteroidData);
            }
        }
        ecs::EntityId otherEntId = reg->get<ecs::EntityId>(ast);
        sector->markEntityForDestruction(ptrHandle, otherEntId);
    }
}

static inline bool
colliderAction(PtrHandle* ptrHandle,
               world::Sector* sector,
               const Contact& contact,
               const Collider& collider1,
               const Collider& collider2,
               const std::pair<entt::entity, entt::entity>& collision)
{
    auto reg = sector->getRegistry()->getRegistry();
    ColResolveParams p{.ptrHandle = ptrHandle,
                       .sector = sector,
                       .contact = contact,
                       .collision = collision};

    switch (collider1.colliderType)
    {
        default:
            break;
    }
    switch (collider2.colliderType)
    {
        default:
            break;
    }
    return false;
}

static inline void collideWithItem(ecs::PtrHandle* ptrHandle,
                                   world::Sector* sector,
                                   entt::entity entity,
                                   opool::ItemHandle itemHandle)
{
    auto reg = sector->getRegistry()->getRegistry();
    auto coll = reg->get<Collider>(entity);
    auto trc = reg->get<TransformCache>(entity);
    auto tr = reg->get<Transform>(entity);
    if (coll.colliderType == CollisionLayer::Ship)
    {
        auto item = sector->itemPool.getObject(itemHandle);
        if (item)
        {
            if (coll.isPointInsideWorld(
                    item->transform.pos,
                    tr,
                    trc,
                    &ptrHandle->modManager->getColliderLib()))
            {
                auto* storage = reg->try_get<Storage>(entity);
                auto* itemData =
                    ptrHandle->modManager->getItemLib().getItem(item->item);
                const auto* filter = reg->try_get<CollectFilter>(entity);
                if (storage && itemData
                    && (!filter
                        || filter->accepts(item->item.toGenericHandle()))
                    && item->claim.canCollect(reg->get<EntityId>(entity),
                                              getFaction(*reg, entity),
                                              ptrHandle->simTime))
                {
                    uint32_t amountAdded = storage->tryAddItem(
                        item->item, *itemData, item->quantity);
                    item->quantity -= amountAdded;
                    if (item->quantity <= 0)
                    {
                        sector->itemPool.destroyObject(itemHandle);
                    }
                }
            }
        }
    }
}

/** Pairs which could collide: bounding boxes overlap, layers interact */
static void findCollisionPairs(world::Sector* sector, PtrHandle* ptrHandle)
{
    auto* reg = sector->getRegistry()->getRegistry();
    auto& pairs = sector->broadphaseCollisions;
    pairs.clear();

    sector->applyBroadphaseQueryNextTick();
    // Entities can be added twice: moved and still overlapping from last tick
    auto& queryEntities = sector->broadphaseQueryEntities;
    std::sort(queryEntities.begin(), queryEntities.end());
    queryEntities.erase(std::unique(queryEntities.begin(), queryEntities.end()),
                        queryEntities.end());

    for (auto entity : queryEntities)
    {
        if (!reg->valid(entity)
            || !reg->all_of<Broadphase, Collider, Flags>(entity))
        {
            continue;
        }
        const auto& broadphase = reg->get<Broadphase>(entity);
        if (broadphase.proxyId <= Broadphase::INVALID_PROXY_ID
            || reg->get<Flags>(entity).hasFlag(Flags::Flag::MovedOrDestroyed))
        {
            continue;
        }
        const auto layer = reg->get<Collider>(entity).colliderType;
        const con::AABB aabb = broadphase.fatAABB;
        sector->queryBroadphase(
            aabb,
            [sector, entity, reg, ptrHandle, layer, &aabb, &pairs](
                const world::BpUserData& data)
            {
                if (data.type == world::BpUserType::Item)
                {
                    collideWithItem(
                        ptrHandle, sector, entity, data.data.itemHandle);
                    return;
                }
                if (data.type != world::BpUserType::Ecs)
                {
                    return;  // sysDrone handles the drones
                }
                const auto other = data.data.ent;
                if (entity == other || !reg->valid(other)
                    || !reg->all_of<Broadphase, Collider, Flags>(other))
                {
                    return;
                }
                // The boxes in the tree are larger than the objects
                if (!reg->get<Broadphase>(other).fatAABB.overlaps(aabb)
                    || reg->get<Flags>(other).hasFlag(
                        Flags::Flag::MovedOrDestroyed)
                    || !ptrHandle->collisionLayerMat
                            ->getInteraction(
                                layer, reg->get<Collider>(other).colliderType)
                            .enabled)
                {
                    return;
                }
                pairs.push_back(std::minmax(entity, other));
            });
    }
    // Pairs are found twice if both objects moved
    std::sort(pairs.begin(), pairs.end());
    pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
}

static solver::Body makeSolverBody(entt::registry* reg, entt::entity entity)
{
    const auto& transform = reg->get<Transform>(entity);
    if (auto* phy = reg->try_get<PhysicsBody>(entity))
    {
        return solver::Body::dynamic(
            transform.pos, phy->vel, phy->rotVel, phy->mass, phy->inertia);
    }
    return {.pos = transform.pos};
}

/** Moves an overlapping body, its velocity does not change */
static void
moveBody(world::Sector* sector, entt::entity entity, const vec2& move)
{
    if (move == vec2(0.0f, 0.0f))
    {
        return;
    }
    auto* reg = sector->getRegistry()->getRegistry();
    reg->get<Transform>(entity).pos += move;
    auto& broadphase = reg->get<Broadphase>(entity);
    broadphase.fatAABB = broadphase.fatAABB.move(move);
    sector->moveAabbProxy(broadphase.proxyId, broadphase.fatAABB);
    // Continue in the next tick, even if both bodies do not move
    sector->addBroadphaseQueryNextTick(entity);
}

/** Creates events for new contacts, but not while objects keep touching */
static void
pushCollisionEvents(world::Sector* sector,
                    const vector<solver::Constraint>& constraints,
                    PtrHandle* ptrHandle)
{
    // Bouncing edges are still the same collision
    constexpr long kSeparatedTime = 250000;
    const long now = ptrHandle->simTime;
    auto* reg = sector->getRegistry()->getRegistry();
    auto& lastContacts = sector->lastContacts;
    for (size_t i = 0; i < constraints.size(); ++i)
    {
        const auto& info = sector->contactInfos[i];
        const auto [a, b] = std::minmax(entt::to_integral(info.ent1),
                                        entt::to_integral(info.ent2));
        const auto [it, isNew] =
            lastContacts.try_emplace(((uint64_t)a << 32) | b, now);
        const bool touching = !isNew && now - it->second < kSeparatedTime;
        const float speed = constraints[i].getImpactSpeed();
        if (!touching && speed < collisionEventMinSpeed)
        {
            // A soft touch must not hide a following collision
            lastContacts.erase(it);
            continue;
        }
        it->second = now;
        const auto& contact = info.contact.contact;
        if (touching || contact.count == 0)
        {
            continue;
        }
        const vec2 pos =
            contact.count == 1
                ? contact.points[0]
                : 0.5f * (contact.points[0] + contact.points[1]);
        const auto* id1 = reg->try_get<EntityId>(info.ent1);
        const auto* id2 = reg->try_get<EntityId>(info.ent2);
        ptrHandle->events->pushLocal(
            ptrHandle,
            sector->getId(),
            pos,
            ptrHandle->events->config.collisionRadius,
            event::Collision{
                .ent1 = id1 ? *id1 : EntityId::Invalid(),
                .ent2 = id2 ? *id2 : EntityId::Invalid(),
                .type1 = reg->get<Collider>(info.ent1).colliderType,
                .type2 = reg->get<Collider>(info.ent2).colliderType,
                .pos = pos,
                .speed = speed,
                .energy = constraints[i].getImpactEnergy()});
    }
    if (lastContacts.size() > 64)
    {
        std::erase_if(lastContacts,
                      [now](const auto& c)
                      { return now - c.second >= kSeparatedTime; });
    }
}

static void resolveContacts(world::Sector* sector, PtrHandle* ptrHandle)
{
    auto* reg = sector->getRegistry()->getRegistry();
    thread_local vector<solver::Constraint> constraints;
    constraints.clear();
    for (const auto& info : sector->contactInfos)
    {
        constraints.emplace_back(makeSolverBody(reg, info.ent1),
                                 makeSolverBody(reg, info.ent2),
                                 info.contact.normal,
                                 info.contact.contact,
                                 info.restitution,
                                 solverParams);
    }
    pushCollisionEvents(sector, constraints, ptrHandle);
    solver::solve(constraints);

    for (const auto& info : sector->contactInfos)
    {
        const auto* phy1 = reg->try_get<PhysicsBody>(info.ent1);
        const auto* phy2 = reg->try_get<PhysicsBody>(info.ent2);
        vec2 move1;
        vec2 move2;
        solver::separate(phy1 ? 1.0f / phy1->mass : 0.0f,
                         phy2 ? 1.0f / phy2->mass : 0.0f,
                         info.contact.normal,
                         info.contact.penetration,
                         move1,
                         move2);
        moveBody(sector, info.ent1, move1);
        moveBody(sector, info.ent2, move2);
    }
}

void sysCollisionDetectionImpl(world::Sector* sector,
                               float dt,
                               PtrHandle* ptrHandle)
{
    auto* reg = sector->getRegistry()->getRegistry();
    sector->contactInfos.clear();
    findCollisionPairs(sector, ptrHandle);
    for (const auto& collision : sector->broadphaseCollisions)
    {
        auto* collider1 = reg->try_get<Collider>(collision.first);
        auto* collider2 = reg->try_get<Collider>(collision.second);

        const ecs::EntityId* exceptEntity1 =
            (ecs::EntityId*)&collider1->exceptEntity;
        if (*exceptEntity1 != ecs::EntityId::Invalid())
        {
            auto except = ptrHandle->registryMapping->getEntity(*exceptEntity1);
            if (except && except->sectorId == sector->getId()
                && except->entity == collision.second)
            {
                continue;
            }
        }
        const ecs::EntityId* exceptEntity2 =
            (ecs::EntityId*)&collider2->exceptEntity;
        if (*exceptEntity2 != ecs::EntityId::Invalid())
        {
            auto except = ptrHandle->registryMapping->getEntity(*exceptEntity2);
            if (except && except->sectorId == sector->getId()
                && except->entity == collision.first)
            {
                continue;
            }
        }

        auto& transform1 = reg->get<Transform>(collision.first);
        auto& transform2 = reg->get<Transform>(collision.second);
        auto& transformCache1 = reg->get<TransformCache>(collision.first);
        auto& transformCache2 = reg->get<TransformCache>(collision.second);
        const gobj::Collider* colliderDef1 =
            collider1->getColliderDef(ptrHandle->colliderLib);
        const gobj::Collider* colliderDef2 =
            collider2->getColliderDef(ptrHandle->colliderLib);

        const std::optional<Contact> contact =
            ::ecs::collideCollidersWorld(*collider1,
                                         colliderDef1,
                                         transform1,
                                         transformCache1,
                                         *collider2,
                                         colliderDef2,
                                         transform2,
                                         transformCache2);
        if (contact)
        {
            bool skipContactSolver = colliderAction(
                ptrHandle, sector, *contact, *collider1, *collider2, collision);
            if (!skipContactSolver)
            {
                sector->contactInfos.push_back(
                    {*contact,
                     collision.first,
                     collision.second,
                     std::fmin(collider1->getRestitution(colliderDef1),
                               collider2->getRestitution(colliderDef2))});
            }
        }
    }
    resolveContacts(sector, ptrHandle);
}

void sysAnchorFixedImpl(world::Sector* sector, float dt, PtrHandle* ptrHandle)
{
    auto* reg = sector->getRegistry()->getRegistry();
    auto* regMap = ptrHandle->registryMapping;
    reg->view<EntityId, AnchorFixed, Transform, SectorId>().each(
        [ptrHandle, sector, regMap, reg](auto entity,
                                         auto& entityId,
                                         auto& anchorFixed,
                                         auto& transform,
                                         auto& sectorId)
        {
            auto parent = regMap->getEntity(anchorFixed.ref);
            if (!parent)
            {
                LG_W("AnchorFixed parent not found for entity {}", entityId);
                sector->markEntityForDestruction(ptrHandle, entityId);
                return;
            }

            if (parent->sectorId != sector->getId())
            {
                sector->addSectorMoveRequest(
                    ptrHandle,
                    world::SectorMoveRequest{entityId, parent->sectorId});
            }
            else
            {
                const auto& parentTransform =
                    reg->get<Transform>(parent->entity);
                const auto& parentTransformCache =
                    reg->get<TransformCache>(parent->entity);
                vec2 anchorFixedPos = smath::rotateVec2(anchorFixed.pos,
                                                        parentTransformCache.s,
                                                        parentTransformCache.c);
                transform.pos = parentTransform.pos + anchorFixedPos;
                transform.rot = parentTransform.rot + anchorFixed.rot;
            }
        });
}

}  // namespace ecs
