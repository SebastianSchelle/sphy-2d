#include "task-basic.hpp"
#include <comp-phy.hpp>
#include <comp-storage.hpp>
#include <mod-manager.hpp>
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
        moveCtrl->stop();
    }
    return true;
}

/** Manhattan distance, higher is closer */
static TaskProgress calcMoveProgress(TaskFunArgs* args,
                                     const def::SectorCoords& target,
                                     uint32_t step = 0)
{
    auto* reg = args->sector->getRegistry()->getRegistry();
    const auto* transform = reg->try_get<ecs::Transform>(args->entity);
    if (!transform)
    {
        return {.step = step};
    }
    const vec2 diff = (target.pos.toVec2() - args->sector->getCoords().toVec2())
                          * args->ptrHandle->world->getWorldShape().sectorSize
                      + target.sectorPos - transform->pos;
    return {.step = step, .value = -(std::fabs(diff.x) + std::fabs(diff.y))};
}

vec2 WorkArea::getCenter(TaskFunArgs* args) const
{
    return (center.pos.toVec2() - args->sector->getCoords().toVec2())
               * args->ptrHandle->world->getWorldShape().sectorSize
           + center.sectorPos;
}

bool WorkArea::contains(TaskFunArgs* args, const vec2& pos) const
{
    return !isLimited() || glm::distance(getCenter(args), pos) <= radius;
}

void WorkArea::wait(TaskFunArgs* args) const
{
    auto* reg = args->sector->getRegistry()->getRegistry();
    auto& moveCtrl = reg->get<ecs::MoveCtrl>(args->entity);
    const auto* transform = reg->try_get<ecs::Transform>(args->entity);
    if (!transform || contains(args, transform->pos))
    {
        moveCtrl.stop();
        return;
    }
    applyMoveToTarget(&moveCtrl,
                      {.spPos = center,
                       .allowedPosError = std::min(100.0f, 0.5f * radius),
                       .allowedRotError = 2.0f * M_PIf});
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
    ++state.numTargets;
    state.randomPos.pos.x = (rand() % (int)worldShape.numSectorX);
    state.randomPos.pos.y = (rand() % (int)worldShape.numSectorY);
}

TaskProgress UniversePatrol::getProgress(TaskFunArgs* args) const
{
    return calcMoveProgress(args, state.randomPos, state.numTargets);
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

void SectorPatrol::makeRandomPos(TaskFunArgs* args)
{
    auto& worldShape = args->ptrHandle->world->getWorldShape();
    ++state.numTargets;
    if (config.area.isLimited())
    {
        // Uniformly distributed in the circle
        const float angle = float(rand() % 3600) / 1800.0f * M_PIf;
        const float dist =
            config.area.radius * std::sqrt(float(rand() % 1000) / 1000.0f);
        const auto& center = config.area.center;
        state.randomPos = args->ptrHandle->world->translateOOBCoords(
            {.pos = center.pos,
             .sectorPos = center.sectorPos
                          + dist * vec2(std::cos(angle), std::sin(angle))});
        return;
    }
    state.randomPos = {.pos = args->sector->getCoords(),
                       .sectorPos = 0.9f
                                    * vec2((rand() % (int)worldShape.sectorSize)
                                               - worldShape.sectorSize / 2,
                                           (rand() % (int)worldShape.sectorSize)
                                               - worldShape.sectorSize / 2)};
}

TaskProgress SectorPatrol::getProgress(TaskFunArgs* args) const
{
    return calcMoveProgress(args, state.randomPos, state.numTargets);
}

TaskProgress Patrol::getProgress(TaskFunArgs* args) const
{
    const size_t idx = state.currentWayPointIndex;
    return idx < config.wayPoints.size()
               ? calcMoveProgress(args, config.wayPoints[idx].pos, idx)
               : TaskProgress{};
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

TaskProgress Goto::getProgress(TaskFunArgs* args) const
{
    return calcMoveProgress(args, config.target.pos);
}

CollectItem::ItemInfo CollectItem::readItem(world::Sector* sector,
                                            GenericHandle32 handle)
{
    const auto* item =
        sector ? sector->itemPool.getObject(opool::ItemHandle(handle))
               : nullptr;
    if (!item)
    {
        return {.exists = false};
    }
    return {.exists = true,
            .pos = item->transform.pos,
            .type = item->item,
            .claim = item->claim};
}

std::optional<CollectItem::ItemInfo>
CollectItem::requestRemoteItem(TaskFunArgs* args)
{
    std::optional<ItemInfo> info;
    if (state.remote)
    {
        info = *state.remote;
    }
    // Not shared with the last request or with a copy of this task
    state.remote = std::make_shared<ItemInfo>(
        info.value_or(ItemInfo{.pos = config.pos.sectorPos}));
    args->sector->addSingleThreadedTask(
        [answer = state.remote, sectorId = config.sectorId, item = config.item](
            ecs::PtrHandle* ptrHandle)
        { *answer = readItem(ptrHandle->world->getSector(sectorId), item); });
    return info;
}

TaskFunResult CollectItem::function(TaskFunArgs* args)
{
    // The item is put into the storage from this distance on
    constexpr float kPickUpRange = 10.0f;
    constexpr float kNearRange = 200.0f;
    constexpr uint32_t kNearInterval = 10;

    auto* reg = args->sector->getRegistry()->getRegistry();
    auto* transform = reg->try_get<ecs::Transform>(args->entity);
    auto* moveCtrl = reg->try_get<ecs::MoveCtrl>(args->entity);
    auto* storage = reg->try_get<ecs::Storage>(args->entity);
    SCHED_NEXT(DEFAULT_INTERVAL);
    if (!transform || !moveCtrl || !storage)
    {
        return TaskFunResult::EcsCompMissing;
    }

    const auto finish = [&](TaskFunResult result)
    {
        moveCtrl->stop();
        SCHED_NEXT(1);
        return result;
    };
    const bool isLocal = args->sector->getId() == config.sectorId;
    const auto info =
        isLocal ? readItem(args->sector, config.item) : requestRemoteItem(args);
    if (info)
    {
        if (!info->exists)
        {
            // Maybe already in the storage: picked up when touched
            return finish(TaskFunResult::Done);
        }
        config.pos.sectorPos = info->pos;
        const auto* itemData =
            args->ptrHandle->modManager->getItemLib().getItem(info->type);
        if (info->type.isValid()
            && (!itemData || storage->calcFittingQuantity(*itemData) == 0))
        {
            return finish(TaskFunResult::Failed);
        }
        if (!info->claim.canCollect(args->entityId,
                                    ecs::getFaction(*reg, args->entity),
                                    args->ptrHandle->simTime))
        {
            return finish(TaskFunResult::Failed);
        }
        if (isLocal && itemData)
        {
            const float dist = glm::distance(info->pos, transform->pos);
            if (dist <= kPickUpRange)
            {
                const opool::ItemHandle handle(config.item);
                auto* item = args->sector->itemPool.getObject(handle);
                item->quantity -=
                    storage->tryAddItem(info->type, *itemData, item->quantity);
                if (item->quantity == 0)
                {
                    args->sector->itemPool.destroyObject(handle);
                }
                return finish(TaskFunResult::Done);
            }
            if (dist < kNearRange)
            {
                SCHED_NEXT(kNearInterval);
            }
        }
    }
    applyMoveToTarget(moveCtrl,
                      {.spPos = config.pos,
                       .allowedPosError = 0.5f * kPickUpRange,
                       .allowedRotError = 2.0f * M_PIf});
    return TaskFunResult::Continue;
}

TaskProgress CollectItem::getProgress(TaskFunArgs* args) const
{
    return calcMoveProgress(args, config.pos);
}

TaskFunResult Follow::function(TaskFunArgs* args)
{
    auto* moveCtrl =
        args->sector->getRegistry()->getRegistry()->try_get<ecs::MoveCtrl>(
            args->entity);
    SCHED_NEXT(DEFAULT_INTERVAL);
    if (!moveCtrl)
    {
        return TaskFunResult::EcsCompMissing;
    }
    if (config.target == args->entityId
        || !args->ptrHandle->registryMapping->getEntity(config.target))
    {
        moveCtrl->stop();
        SCHED_NEXT(1);
        return TaskFunResult::Done;
    }
    if (!state.dist)
    {
        const auto target = state.tracker.update(args, config.target);
        if (!target)
        {
            SCHED_NEXT(1);
            return TaskFunResult::Continue;
        }
        state.dist =
            TargetTracker::readSize(args->sector, args->entity, args->ptrHandle)
            + target->size + config.margin;
    }
    moveCtrl->startFollow(config.target, *state.dist);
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
