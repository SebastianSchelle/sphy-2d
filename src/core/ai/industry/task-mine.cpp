#include "task-mine.hpp"
#include <comp-phy.hpp>
#include <comp-storage.hpp>
#include <comp-struct.hpp>
#include <limits>
#include <sector.hpp>
#include <target-tracker.hpp>
#include <turret-orders.hpp>

namespace ai
{
namespace taskdata
{

/** Ships without storage for ore can always mine */
static bool isOreStorageFull(const ecs::Storage* storage)
{
    constexpr float kMinFree = 0.01f;  // part of the capacity
    if (!storage)
    {
        return false;
    }
    const auto& bulk =
        storage->cargo[static_cast<size_t>(gobj::ItemStorageType::Bulk)];
    return bulk.capacity > 0.0f
           && bulk.capacity - bulk.used < kMinFree * bulk.capacity;
}

TaskFunResult SectorMine::function(TaskFunArgs* args)
{
    constexpr uint32_t kWaitInterval = 120;
    constexpr float kMargin = 10.0f;  // to the asteroid [m]
    auto* reg = args->sector->getRegistry()->getRegistry();
    auto* moveCtrl = reg->try_get<ecs::MoveCtrl>(args->entity);
    const auto* hull = reg->try_get<ecs::Hull>(args->entity);
    const auto* transform = reg->try_get<ecs::Transform>(args->entity);
    SCHED_NEXT(DEFAULT_INTERVAL);
    if (!moveCtrl || !hull || !transform)
    {
        return TaskFunResult::EcsCompMissing;
    }
    if (!state.minRange)
    {
        const auto range = getTurretRange(args, *hull);
        state.minRange = range ? range->min : 0.0f;
    }
    if (*state.minRange <= 0.0f
        || isOreStorageFull(reg->try_get<ecs::Storage>(args->entity)))
    {
        moveCtrl->stop();
        SCHED_NEXT(kWaitInterval);
        return TaskFunResult::Continue;
    }

    // Asteroids can also leave the sector
    const auto getAsteroid = [&]() -> const ecs::EntMapSlot*
    {
        const auto* slot =
            args->ptrHandle->registryMapping->getEntity(state.asteroid);
        return slot && slot->sectorId == args->sector->getId()
                       && reg->all_of<ecs::Asteroid, ecs::Transform>(
                           slot->entity)
                   ? slot
                   : nullptr;
    };
    const auto* slot = getAsteroid();
    if (!slot)
    {
        state.asteroid = findAsteroid(args);
        state.watchdog.reset();
        slot = getAsteroid();
        if (!slot)
        {
            state.skip = ecs::EntityId::Invalid();
            moveCtrl->stop();
            SCHED_NEXT(kWaitInterval);
            return TaskFunResult::Continue;
        }
        state.startVolume = reg->get<ecs::Asteroid>(slot->entity).volume;
    }

    const auto& asteroid = reg->get<ecs::Asteroid>(slot->entity);
    const vec2 pos = reg->get<ecs::Transform>(slot->entity).pos;
    const float stopDist =
        TargetTracker::readSize(args->sector, args->entity, args->ptrHandle)
        + TargetTracker::readSize(args->sector, slot->entity, args->ptrHandle)
        + kMargin;
    const float mined =
        state.startVolume - asteroid.volume + asteroid.harvestProgress;
    const float way =
        std::max(0.0f, glm::distance(pos, transform->pos) - stopDist);
    const long timeout = args->ptrHandle->taskTimeout;
    if (timeout > 0
        && !state.watchdog.update(
            {.value = mined - way}, args->ptrHandle->simTime, timeout))
    {
        LG_D("Entity {} could not mine asteroid {}",
             args->entityId,
             state.asteroid);
        state.skip = state.asteroid;
        state.asteroid = ecs::EntityId::Invalid();
        SCHED_NEXT(1);
        return TaskFunResult::Continue;
    }
    // Also looks at the asteroid, for turrets which only reach the front
    moveCtrl->startFollow(state.asteroid, stopDist);
    orderTurretsMine(args, *hull, 3 * DEFAULT_INTERVAL);
    return TaskFunResult::Continue;
}

ecs::EntityId SectorMine::findAsteroid(TaskFunArgs* args) const
{
    const auto* reg = args->sector->getRegistry()->getRegistry();
    const vec2 pos = reg->get<ecs::Transform>(args->entity).pos;
    auto best = ecs::EntityId::Invalid();
    float bestDist = std::numeric_limits<float>::max();
    for (const auto [entity, id, asteroid, tr] :
         reg->view<ecs::EntityId, ecs::Asteroid, ecs::Transform>().each())
    {
        const float dist = calcSpreadFactor(args->entityId, id.index)
                           * glm::distance(tr.pos, pos);
        if (dist < bestDist && id != state.skip)
        {
            bestDist = dist;
            best = id;
        }
    }
    return best;
}

}  // namespace taskdata
}  // namespace ai
