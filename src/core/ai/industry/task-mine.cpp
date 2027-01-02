#include "task-mine.hpp"
#include "asteroid-check.hpp"
#include "storage-check.hpp"
#include <algorithm>
#include <comp-phy.hpp>
#include <comp-struct.hpp>
#include <drone-orders.hpp>
#include <lib-asteroid.hpp>
#include <limits>
#include <mod-manager.hpp>
#include <sector.hpp>
#include <target-tracker.hpp>
#include <turret-orders.hpp>
#include <world.hpp>

namespace ai
{
namespace taskdata
{

/** Also true if the ore is in the parts of a big asteroid */
static bool containsOre(gobj::AsteroidHandle handle,
                        const gobj::ItemHandle& ore,
                        mod::ModManager& modManager,
                        int depth = 0)
{
    const auto* data = modManager.getAsteroidLib().getItem(handle);
    if (!data || depth > 4)
    {
        return false;
    }
    if (const auto* parent =
            std::get_if<gobj::AsteroidParentdata>(&data->content))
    {
        return std::ranges::any_of(
            parent->children,
            [&](const gobj::AsteroidChildSpawn& child)
            { return containsOre(child.first, ore, modManager, depth + 1); });
    }
    const auto& fragment = std::get<gobj::AsteroidFragmentdata>(data->content);
    return std::ranges::any_of(
        fragment.composition,
        [&ore](const auto& part)
        { return part.first == ore && part.second > 0.0f; });
}

static bool hasOre(TaskFunArgs* args,
                   const ecs::Asteroid& asteroid,
                   const gobj::ItemHandle& ore)
{
    return !ore.isValid()
           || containsOre(gobj::AsteroidHandle(asteroid.asteroidHandle),
                          ore,
                          *args->ptrHandle->modManager);
}

constexpr float kMargin = 10.0f;  // to the asteroid [m]

static bool canMine(TaskFunArgs* args, const ecs::Hull& hull)
{
    // Depends on the turret groups
    const auto range = getTurretRange(args, hull, TurretUse::Mine);
    return (range && range->min > 0.0f)
           || canUseDrones(args, def::DroneType::Mining);
}

TaskFunResult SectorMine::function(TaskFunArgs* args)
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
    if (!canMine(args, *hull)
        || isStorageFull(reg->try_get<ecs::Storage>(args->entity),
                         gobj::ItemStorageType::Bulk))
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
            config.area.wait(args);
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
    orderTurretsMine(args, *hull, state.asteroid, 3 * DEFAULT_INTERVAL);
    orderDrones(args, state.asteroid, 3 * DEFAULT_INTERVAL);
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
        const float dist =
            calcSpreadFactor(args->entityId, id.index)
            * (glm::distance(tr.pos, pos)
               + calcBreakupWay(asteroid, *args->ptrHandle->modManager));
        if (dist < bestDist && id != state.skip
            && config.area.contains(args, tr.pos)
            && hasOre(args, asteroid, config.item))
        {
            bestDist = dist;
            best = id;
        }
    }
    return best;
}

TaskFunResult Mine::function(TaskFunArgs* args)
{
    auto* reg = args->sector->getRegistry()->getRegistry();
    auto* mapping = args->ptrHandle->registryMapping;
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
    if (!canMine(args, *hull))
    {
        return finish(TaskFunResult::Failed);
    }
    if (isStorageFull(reg->try_get<ecs::Storage>(args->entity),
                      gobj::ItemStorageType::Bulk))
    {
        return finish(TaskFunResult::Done);
    }
    if (!state.initialized)
    {
        state.initialized = true;
        state.current = config.asteroid;
    }

    if (!mapping->getEntity(state.current))
    {
        if (!state.searchParts)
        {
            // The parts may not exist before the next frames
            constexpr uint32_t kSpawnFrames = 5;
            state.searchParts = true;
            SCHED_NEXT(kSpawnFrames);
            return TaskFunResult::Continue;
        }
        addParts(args);
        if (!startNextPart(args))
        {
            return finish(TaskFunResult::Done);
        }
    }
    const auto* slot = mapping->getEntity(state.current);
    if (!slot)
    {
        return TaskFunResult::Continue;
    }

    const float ownSize =
        TargetTracker::readSize(args->sector, args->entity, args->ptrHandle);
    if (slot->sectorId != args->sector->getId())
    {
        const auto target = state.tracker.update(args, state.current);
        if (!target)
        {
            SCHED_NEXT(1);
            return TaskFunResult::Continue;
        }
        moveCtrl->startFollow(state.current, ownSize + target->size + kMargin);
        const vec2 diff =
            (target->pos.pos.toVec2() - args->sector->getCoords().toVec2())
                * args->ptrHandle->world->getWorldShape().sectorSize
            + target->pos.sectorPos - transform->pos;
        state.progress.value = -glm::length(diff);
        return TaskFunResult::Continue;
    }

    const auto* asteroid = reg->try_get<ecs::Asteroid>(slot->entity);
    const auto* target = reg->try_get<ecs::Transform>(slot->entity);
    if (!asteroid || !target)
    {
        return finish(TaskFunResult::Failed);
    }
    state.type = gobj::AsteroidHandle(asteroid->asteroidHandle);
    state.pos = target->pos;
    state.size =
        TargetTracker::readSize(args->sector, slot->entity, args->ptrHandle);
    const float stopDist = ownSize + state.size + kMargin;
    moveCtrl->startFollow(state.current, stopDist);
    orderTurretsMine(args, *hull, state.current, 3 * DEFAULT_INTERVAL);
    orderDrones(args, state.current, 3 * DEFAULT_INTERVAL);
    const float way =
        std::max(0.0f, glm::distance(target->pos, transform->pos) - stopDist);
    state.progress.value = asteroid->harvestProgress - asteroid->volume - way;
    return TaskFunResult::Continue;
}

TaskProgress Mine::getProgress(TaskFunArgs*) const
{
    return state.progress;
}

void Mine::addParts(TaskFunArgs* args)
{
    constexpr float kMaxDrift = 10.0f;  // since the asteroid broke up [m]
    const auto* data =
        args->ptrHandle->modManager->getAsteroidLib().getItem(state.type);
    const auto* parent =
        data ? std::get_if<gobj::AsteroidParentdata>(&data->content) : nullptr;
    if (!parent)
    {
        return;
    }
    const auto* reg = args->sector->getRegistry()->getRegistry();
    for (const auto [entity, id, asteroid, tr] :
         reg->view<ecs::EntityId, ecs::Asteroid, ecs::Transform>().each())
    {
        const gobj::AsteroidHandle type(asteroid.asteroidHandle);
        if (glm::distance(tr.pos, state.pos) < state.size + kMaxDrift
            && std::ranges::contains(
                parent->children, type, &gobj::AsteroidChildSpawn::first)
            && !std::ranges::contains(state.parts, id))
        {
            state.parts.push_back(id);
        }
    }
}

bool Mine::startNextPart(TaskFunArgs* args)
{
    const auto* reg = args->sector->getRegistry()->getRegistry();
    const vec2 pos = reg->get<ecs::Transform>(args->entity).pos;
    auto best = ecs::EntityId::Invalid();
    float bestDist = std::numeric_limits<float>::max();
    // Also removes those mined by others, or which have left the sector
    std::erase_if(
        state.parts,
        [&](const ecs::EntityId& id)
        {
            const auto* slot = args->ptrHandle->registryMapping->getEntity(id);
            const auto* tr = slot && slot->sectorId == args->sector->getId()
                                 ? reg->try_get<ecs::Transform>(slot->entity)
                                 : nullptr;
            const auto* asteroid =
                tr ? reg->try_get<ecs::Asteroid>(slot->entity) : nullptr;
            if (!asteroid)
            {
                return true;
            }
            const float dist =
                glm::distance(tr->pos, pos)
                + calcBreakupWay(*asteroid, *args->ptrHandle->modManager);
            if (dist < bestDist)
            {
                bestDist = dist;
                best = id;
            }
            return false;
        });
    if (best == ecs::EntityId::Invalid())
    {
        return false;
    }
    std::erase(state.parts, best);
    state.current = best;
    state.searchParts = false;
    state.type = gobj::AsteroidHandle::Invalid();
    ++state.progress.step;
    return true;
}

}  // namespace taskdata
}  // namespace ai
