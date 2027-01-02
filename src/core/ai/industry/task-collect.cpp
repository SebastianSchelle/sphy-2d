#include "task-collect.hpp"
#include <comp-storage.hpp>
#include <limits>
#include <mod-manager.hpp>
#include <sector.hpp>

namespace ai
{
namespace taskdata
{

TaskFunResult SectorCollect::function(TaskFunArgs* args)
{
    auto* reg = args->sector->getRegistry()->getRegistry();
    auto* moveCtrl = reg->try_get<ecs::MoveCtrl>(args->entity);
    SCHED_NEXT(DEFAULT_INTERVAL);
    if (!moveCtrl || !reg->all_of<ecs::Transform, ecs::Storage>(args->entity))
    {
        return TaskFunResult::EcsCompMissing;
    }
    if (!state.collect)
    {
        state.collect = findItem(args);
        state.watchdog.reset();
        if (!state.collect)
        {
            state.skip = GenericHandle32::Invalid();
            config.area.wait(args);
            return TaskFunResult::Continue;
        }
    }
    if (state.collect->function(args) != TaskFunResult::Continue)
    {
        // The next one at once
        state.collect.reset();
        SCHED_NEXT(1);
        return TaskFunResult::Continue;
    }
    const long timeout = args->ptrHandle->taskTimeout;
    if (timeout > 0
        && !state.watchdog.update(state.collect->getProgress(args),
                                  args->ptrHandle->simTime,
                                  timeout))
    {
        LG_D("Entity {} could not reach an item", args->entityId);
        state.skip = state.collect->config.item;
        state.collect.reset();
        SCHED_NEXT(1);
    }
    return TaskFunResult::Continue;
}

std::optional<CollectItem> SectorCollect::findItem(TaskFunArgs* args) const
{
    const auto* reg = args->sector->getRegistry()->getRegistry();
    const vec2 pos = reg->get<ecs::Transform>(args->entity).pos;
    const auto& storage = reg->get<ecs::Storage>(args->entity);
    const auto* filter = config.filter
                             ? &*config.filter
                             : reg->try_get<ecs::CollectFilter>(args->entity);
    auto& itemLib = args->ptrHandle->modManager->getItemLib();
    const auto faction = ecs::getFaction(*reg, args->entity);
    std::optional<CollectItem> best;
    float bestDist = std::numeric_limits<float>::max();
    args->sector->foreachOpool<opool::Item>(
        [&](opool::Item& item, opool::ItemHandle handle)
        {
            const float dist = calcSpreadFactor(args->entityId, handle.getIdx())
                               * glm::distance(item.transform.pos, pos);
            const GenericHandle32 itemHandle(handle.toGenericHandle());
            if (dist >= bestDist || itemHandle == state.skip
                || (filter && !filter->accepts(item.item.toGenericHandle()))
                || !config.area.contains(args, item.transform.pos)
                || !item.claim.canCollect(
                    args->entityId, faction, args->ptrHandle->simTime))
            {
                return con::FreeVecForeachRet::OK;
            }
            const auto* data = itemLib.getItem(item.item);
            if (data && storage.calcFittingQuantity(*data) > 0)
            {
                bestDist = dist;
                best = CollectItem{
                    .config = {.sectorId = args->sector->getId(),
                               .item = itemHandle,
                               .pos = {.pos = args->sector->getCoords(),
                                       .sectorPos = item.transform.pos}}};
            }
            return con::FreeVecForeachRet::OK;
        });
    return best;
}

}  // namespace taskdata
}  // namespace ai
