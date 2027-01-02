#include "task-salvage.hpp"
#include "storage-check.hpp"
#include <algorithm>
#include <comp-phy.hpp>
#include <comp-struct.hpp>
#include <drone-orders.hpp>
#include <limits>
#include <mod-manager.hpp>
#include <sector.hpp>
#include <turret-orders.hpp>
#include <world.hpp>
#include <wreck.hpp>

namespace ai
{
namespace taskdata
{

constexpr float kMargin = 10.0f;  // to the wreck [m]

static bool isScrapStorageFull(TaskFunArgs* args)
{
    auto& items = args->ptrHandle->modManager->getItemLib();
    const auto* scrap =
        items.getItem(items.getHandle(args->ptrHandle->wreckScrapItem));
    return scrap
           && isStorageFull(args->sector->getRegistry()
                                ->getRegistry()
                                ->try_get<ecs::Storage>(args->entity),
                            scrap->storageType);
}

static bool canSalvage(TaskFunArgs* args, const ecs::Hull& hull)
{
    // Depends on the turret groups
    const auto range = getTurretRange(args, hull, TurretUse::Salvage);
    return (range && range->min > 0.0f)
           || canUseDrones(args, def::DroneType::Salvage);
}

static float calcStopDist(TaskFunArgs* args, entt::entity wreck)
{
    return TargetTracker::readSize(args->sector, args->entity, args->ptrHandle)
           + TargetTracker::readSize(args->sector, wreck, args->ptrHandle)
           + kMargin;
}

TaskFunResult SectorSalvage::function(TaskFunArgs* args)
{
    constexpr uint32_t kWaitInterval = 120;
    auto* reg = args->sector->getRegistry()->getRegistry();
    auto* moveCtrl = reg->try_get<ecs::MoveCtrl>(args->entity);
    const auto* hull = reg->try_get<ecs::Hull>(args->entity);
    const auto* transform = reg->try_get<ecs::Transform>(args->entity);
    SCHED_NEXT(DEFAULT_INTERVAL);
    if (!moveCtrl || !hull || !transform)
    {
        return TaskFunResult::EcsCompMissing;
    }
    if (!canSalvage(args, *hull) || isScrapStorageFull(args))
    {
        moveCtrl->stop();
        SCHED_NEXT(kWaitInterval);
        return TaskFunResult::Continue;
    }

    // Wrecks can also leave the sector, or disappear
    const auto getWreck = [&]() -> const ecs::EntMapSlot*
    {
        const auto* slot =
            args->ptrHandle->registryMapping->getEntity(state.wreck);
        const auto* wreck = slot && slot->sectorId == args->sector->getId()
                                ? reg->try_get<ecs::Wreck>(slot->entity)
                                : nullptr;
        return wreck && wreck->hp > 0.0f
                       && reg->all_of<ecs::Transform>(slot->entity)
                   ? slot
                   : nullptr;
    };
    const auto* slot = getWreck();
    if (!slot)
    {
        state.wreck = findWreck(args);
        state.watchdog.reset();
        slot = getWreck();
        if (!slot)
        {
            state.skip = ecs::EntityId::Invalid();
            config.area.wait(args);
            SCHED_NEXT(kWaitInterval);
            return TaskFunResult::Continue;
        }
        state.startHp = reg->get<ecs::Wreck>(slot->entity).hp;
    }

    const float stopDist = calcStopDist(args, slot->entity);
    const float way =
        std::max(0.0f,
                 glm::distance(reg->get<ecs::Transform>(slot->entity).pos,
                               transform->pos)
                     - stopDist);
    const float salvaged =
        state.startHp - reg->get<ecs::Wreck>(slot->entity).hp;
    const long timeout = args->ptrHandle->taskTimeout;
    if (timeout > 0
        && !state.watchdog.update(
            {.value = salvaged - way}, args->ptrHandle->simTime, timeout))
    {
        LG_D("Entity {} could not salvage {}", args->entityId, state.wreck);
        state.skip = state.wreck;
        state.wreck = ecs::EntityId::Invalid();
        SCHED_NEXT(1);
        return TaskFunResult::Continue;
    }
    // Also looks at the wreck, for turrets which only reach the front
    moveCtrl->startFollow(state.wreck, stopDist);
    orderTurretsSalvage(args, *hull, state.wreck, 3 * DEFAULT_INTERVAL);
    orderDrones(args, state.wreck, 3 * DEFAULT_INTERVAL);
    return TaskFunResult::Continue;
}

ecs::EntityId SectorSalvage::findWreck(TaskFunArgs* args) const
{
    const auto* reg = args->sector->getRegistry()->getRegistry();
    const vec2 pos = reg->get<ecs::Transform>(args->entity).pos;
    auto best = ecs::EntityId::Invalid();
    float bestDist = std::numeric_limits<float>::max();
    for (const auto [entity, id, wreck, tr] :
         reg->view<ecs::EntityId, ecs::Wreck, ecs::Transform>().each())
    {
        const float dist = calcSpreadFactor(args->entityId, id.index)
                           * glm::distance(tr.pos, pos);
        if (dist < bestDist && wreck.hp > 0.0f && id != state.skip
            && config.area.contains(args, tr.pos))
        {
            bestDist = dist;
            best = id;
        }
    }
    return best;
}

TaskFunResult Salvage::function(TaskFunArgs* args)
{
    auto* reg = args->sector->getRegistry()->getRegistry();
    auto* moveCtrl = reg->try_get<ecs::MoveCtrl>(args->entity);
    const auto* hull = reg->try_get<ecs::Hull>(args->entity);
    const auto* transform = reg->try_get<ecs::Transform>(args->entity);
    SCHED_NEXT(DEFAULT_INTERVAL);
    if (!moveCtrl || !hull || !transform)
    {
        return TaskFunResult::EcsCompMissing;
    }
    const auto finish = [&](TaskFunResult result)
    {
        moveCtrl->stop();
        SCHED_NEXT(1);
        return result;
    };
    if (!canSalvage(args, *hull))
    {
        return finish(TaskFunResult::Failed);
    }
    const auto* slot =
        args->ptrHandle->registryMapping->getEntity(config.wreck);
    if (!slot || isScrapStorageFull(args))
    {
        return finish(TaskFunResult::Done);
    }

    if (slot->sectorId != args->sector->getId())
    {
        const auto target = state.tracker.update(args, config.wreck);
        if (!target)
        {
            SCHED_NEXT(1);
            return TaskFunResult::Continue;
        }
        moveCtrl->startFollow(
            config.wreck,
            TargetTracker::readSize(args->sector, args->entity, args->ptrHandle)
                + target->size + kMargin);
        const vec2 diff =
            (target->pos.pos.toVec2() - args->sector->getCoords().toVec2())
                * args->ptrHandle->world->getWorldShape().sectorSize
            + target->pos.sectorPos - transform->pos;
        state.progress.value = -glm::length(diff);
        return TaskFunResult::Continue;
    }

    const auto* wreck = reg->try_get<ecs::Wreck>(slot->entity);
    const auto* target = reg->try_get<ecs::Transform>(slot->entity);
    if (!wreck || !target)
    {
        return finish(TaskFunResult::Failed);
    }
    if (wreck->hp <= 0.0f)
    {
        return finish(TaskFunResult::Done);  // removed in the next ticks
    }
    const float stopDist = calcStopDist(args, slot->entity);
    moveCtrl->startFollow(config.wreck, stopDist);
    orderTurretsSalvage(args, *hull, config.wreck, 3 * DEFAULT_INTERVAL);
    orderDrones(args, config.wreck, 3 * DEFAULT_INTERVAL);
    const float way =
        std::max(0.0f, glm::distance(target->pos, transform->pos) - stopDist);
    state.progress.value = -wreck->hp - way;
    return TaskFunResult::Continue;
}

TaskProgress Salvage::getProgress(TaskFunArgs*) const
{
    return state.progress;
}

}  // namespace taskdata
}  // namespace ai
