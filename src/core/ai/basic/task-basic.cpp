#include "task-basic.hpp"
#include <comp-phy.hpp>
#include <sector.hpp>
#include <world.hpp>

namespace ai
{
namespace taskdata
{

bool applyMoveToTarget(ecs::MoveCtrl* moveCtrl, const MoveToTarget& target)
{
    using MoveCtrl = ecs::MoveCtrl;
    const bool sameTarget = moveCtrl->moveMode == MoveCtrl::MoveMode::MoveTo
                            && moveCtrl->spPos == target.spPos
                            && moveCtrl->arriveMode == target.arrive;
    if (!sameTarget || !moveCtrl->isReached())
    {
        moveCtrl->posReached = false;
        moveCtrl->rotReached = false;
    }
    moveCtrl->nodePassed = false;
    moveCtrl->moveMode = MoveCtrl::MoveMode::MoveTo;
    moveCtrl->spPos = target.spPos;
    moveCtrl->allowedPosError = target.allowedPosError;
    moveCtrl->allowedRotError = target.allowedRotError;
    moveCtrl->turnMode = MoveCtrl::TurnMode::Forward;
    moveCtrl->faceDirData = MoveCtrl::MCForwardData{target.minFaceForwardDist};
    moveCtrl->arriveMode = target.arrive;
    moveCtrl->alignRot = target.rot;
    moveCtrl->nextPos = target.nextPos;
    moveCtrl->nextStop = target.nextStop;
    if (!moveCtrl->isReached())
    {
        return false;
    }

    moveCtrl->posReached = false;
    moveCtrl->rotReached = false;
    if (target.arrive == ArriveMode::Flyby && target.hasNext)
    {
        // Keep the speed until the next node is set
        moveCtrl->nodePassed = true;
    }
    else
    {
        moveCtrl->moveMode = MoveCtrl::MoveMode::Brake;
        moveCtrl->turnMode = MoveCtrl::TurnMode::Brake;
    }
    return true;
}

static MoveToTarget toTarget(const Waypoint& waypoint)
{
    return {.spPos = waypoint.pos,
            .allowedPosError = waypoint.allowedPosError,
            .allowedRotError = waypoint.arrive == ArriveMode::Align
                                   ? kAlignRotError
                                   : 2.0f * M_PIf,
            .arrive = waypoint.arrive,
            .rot = waypoint.rot};
}

TaskFunResult Idle::function(TaskFunArgs* args)
{
    return TaskFunResult::Done;
}

TaskFunResult UniversePatrol::function(TaskFunArgs* args)
{
    auto* reg = args->sector->getRegistry()->getRegistry();
    auto* transform = reg->try_get<ecs::Transform>(args->entity);
    auto* sectorId = reg->try_get<ecs::SectorId>(args->entity);
    auto* moveCtrl = reg->try_get<ecs::MoveCtrl>(args->entity);
    if (!transform || !sectorId || !moveCtrl)
    {
        SCHED_NEXT(DEFAULT_INTERVAL);
        LG_D("SectorPatrol: EcsCompMissing");
        return TaskFunResult::EcsCompMissing;
    }
    if (!state.initialized)
    {
        makeRandomPos(args);
        state.initialized = true;
    }
    if (applyMoveToTarget(moveCtrl,
                          {.spPos = state.randomPos,
                           .allowedPosError = config.allowedPosError,
                           .allowedRotError = config.allowedRotError}))
    {
        makeRandomPos(args);
    }
    SCHED_NEXT(DEFAULT_INTERVAL);
    return TaskFunResult::Continue;
}

void UniversePatrol::makeRandomPos(TaskFunArgs* args)
{
    auto& worldShape = args->ptrHandle->world->getWorldShape();
    state.randomPos.sectorPos =
        0.9f
        * vec2(
            (rand() % (int)worldShape.sectorSize) - worldShape.sectorSize / 2,
            (rand() % (int)worldShape.sectorSize) - worldShape.sectorSize / 2);
    state.randomPos.pos.x = (rand() % (int)worldShape.numSectorX);
    state.randomPos.pos.y = (rand() % (int)worldShape.numSectorY);
}

TaskFunResult SectorPatrol::function(TaskFunArgs* args)
{
    auto* reg = args->sector->getRegistry()->getRegistry();
    auto* transform = reg->try_get<ecs::Transform>(args->entity);
    auto* sectorId = reg->try_get<ecs::SectorId>(args->entity);
    auto* moveCtrl = reg->try_get<ecs::MoveCtrl>(args->entity);
    if (!transform || !sectorId || !moveCtrl)
    {
        SCHED_NEXT(DEFAULT_INTERVAL);
        LG_D("SectorPatrol: EcsCompMissing");
        return TaskFunResult::EcsCompMissing;
    }
    if (!state.initialized)
    {
        makeRandomPos(args);
        state.initialized = true;
    }
    if (applyMoveToTarget(
            moveCtrl,
            {.spPos = {.pos = sectorId->coord, .sectorPos = state.randomPos},
             .allowedPosError = config.allowedPosError,
             .allowedRotError = config.allowedRotError}))
    {
        makeRandomPos(args);
    }
    SCHED_NEXT(DEFAULT_INTERVAL);
    return TaskFunResult::Continue;
}

void SectorPatrol::makeRandomPos(TaskFunArgs* args)
{
    auto& worldShape = args->ptrHandle->world->getWorldShape();
    state.randomPos =
        0.9f
        * vec2(
            (rand() % (int)worldShape.sectorSize) - worldShape.sectorSize / 2,
            (rand() % (int)worldShape.sectorSize) - worldShape.sectorSize / 2);
}

TaskFunResult Patrol::function(TaskFunArgs* args)
{
    if (state.currentWayPointIndex >= config.wayPoints.size())
    {
        SCHED_NEXT(DEFAULT_INTERVAL);
        return TaskFunResult::Done;
    }
    auto* reg = args->sector->getRegistry()->getRegistry();
    auto* transform = reg->try_get<ecs::Transform>(args->entity);
    auto* sectorId = reg->try_get<ecs::SectorId>(args->entity);
    auto* moveCtrl = reg->try_get<ecs::MoveCtrl>(args->entity);
    if (!transform || !sectorId || !moveCtrl)
    {
        SCHED_NEXT(DEFAULT_INTERVAL);
        return TaskFunResult::EcsCompMissing;
    }
    // The next waypoint is set at once, so the ship does not lose speed
    for (size_t i = 0; i < config.wayPoints.size(); ++i)
    {
        MoveToTarget target =
            toTarget(config.wayPoints[state.currentWayPointIndex]);
        const size_t nextIdx = state.currentWayPointIndex + 1;
        if (nextIdx < config.wayPoints.size() || config.loop)
        {
            const auto& next =
                config.wayPoints[nextIdx % config.wayPoints.size()];
            // A single waypoint can not be passed again and again
            target.hasNext = config.wayPoints.size() > 1;
            target.nextPos = next.pos;
            target.nextStop = next.arrive != ArriveMode::Flyby;
        }
        else
        {
            target.hasNext = args->hasNext;
            target.nextPos = args->nextPos;
            target.nextStop = args->nextStop;
        }
        if (!applyMoveToTarget(moveCtrl, target))
        {
            break;
        }
        state.currentWayPointIndex =
            config.loop ? nextIdx % config.wayPoints.size() : nextIdx;
        if (state.currentWayPointIndex >= config.wayPoints.size())
        {
            return TaskFunResult::Done;
        }
    }
    SCHED_NEXT(DEFAULT_INTERVAL);
    return TaskFunResult::Continue;
}

TaskFunResult Goto::function(TaskFunArgs* args)
{
    auto* reg = args->sector->getRegistry()->getRegistry();
    auto* transform = reg->try_get<ecs::Transform>(args->entity);
    auto* sectorId = reg->try_get<ecs::SectorId>(args->entity);
    auto* moveCtrl = reg->try_get<ecs::MoveCtrl>(args->entity);
    if (!transform || !sectorId || !moveCtrl)
    {
        SCHED_NEXT(DEFAULT_INTERVAL);
        return TaskFunResult::EcsCompMissing;
    }
    MoveToTarget target = toTarget(config.target);
    target.hasNext = args->hasNext;
    target.nextPos = args->nextPos;
    target.nextStop = args->nextStop;
    if (applyMoveToTarget(moveCtrl, target))
    {
        SCHED_NEXT(DEFAULT_INTERVAL);
        return TaskFunResult::Done;
    }
    SCHED_NEXT(DEFAULT_INTERVAL);
    return TaskFunResult::Continue;
}

TaskFunResult DebugLog::function(TaskFunArgs* args)
{
    long now = tim::nowU();
    LG_D("DebugLog: {} from entity {} at {} s",
         config.message,
         args->entityId,
         now / TIM_1S);
    SCHED_NEXT(DEFAULT_INTERVAL);
    return TaskFunResult::Done;
}

}  // namespace taskdata
}  // namespace ai