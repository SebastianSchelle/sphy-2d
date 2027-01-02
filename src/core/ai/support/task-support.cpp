#include "task-support.hpp"
#include <algorithm>
#include <comp-phy.hpp>
#include <comp-struct.hpp>
#include <sector.hpp>
#include <world.hpp>

namespace ai
{

using support::Job;
using support::Kind;

constexpr uint32_t kInterval = 30;
constexpr uint32_t kOrderFrames = 3 * kInterval;

void SupportState::start(const ecs::EntityId& newTarget)
{
    target = newTarget;
    progress = {};
    level = 0.0f;
    watchdog.reset();
}

void SupportState::updateProgress(float newLevel, float way)
{
    if (newLevel > level)
    {
        ++progress.step;
    }
    level = newLevel;
    progress.value = -way;
}

/** nullptr if it is not in this sector */
static const ecs::EntMapSlot* findLocal(TaskFunArgs* args,
                                        const ecs::EntityId& id)
{
    const auto* reg = args->sector->getRegistry()->getRegistry();
    const auto* slot = args->ptrHandle->registryMapping->getEntity(id);
    return slot && slot->sectorId == args->sector->getId()
                   && reg->all_of<ecs::Transform, ecs::Hull>(slot->entity)
               ? slot
               : nullptr;
}

/** Flies to the target and helps as soon as it is in range */
static void work(TaskFunArgs* args,
                 const Job& job,
                 SupportState& state,
                 entt::entity target,
                 float range)
{
    auto* reg = args->sector->getRegistry()->getRegistry();
    reg->get<ecs::MoveCtrl>(args->entity)
        .startFollow(state.target, support::calcDist(args, target, range));
    const float way =
        std::max(0.0f, support::calcGap(args, target) - 0.9f * range);
    if (way <= 0.0f)
    {
        support::help(args,
                      reg->get<ecs::Hull>(args->entity),
                      job,
                      state.target,
                      kOrderFrames);
    }
    state.updateProgress(support::readLevel(args, job, target), way);
}

static TaskFunResult supportSector(TaskFunArgs* args,
                                   const Job& job,
                                   const taskdata::WorkArea& area,
                                   SupportState& state)
{
    constexpr uint32_t kWaitInterval = 120;
    auto* reg = args->sector->getRegistry()->getRegistry();
    auto* moveCtrl = reg->try_get<ecs::MoveCtrl>(args->entity);
    const auto* hull = reg->try_get<ecs::Hull>(args->entity);
    SCHED_NEXT(kInterval);
    if (!moveCtrl || !hull || !reg->all_of<ecs::Transform>(args->entity))
    {
        return TaskFunResult::EcsCompMissing;
    }
    const auto range = support::getRange(args, *hull, job);
    if (!range)
    {
        moveCtrl->stop();
        SCHED_NEXT(kWaitInterval);
        return TaskFunResult::Continue;
    }
    const auto search = [&](bool onlyComrades)
    {
        return support::find(
            args,
            job,
            [&](const ecs::EntityId& id, const vec2& pos, bool isComrade)
            {
                return id != state.skip
                       && (isComrade
                           || (!onlyComrades && area.contains(args, pos)));
            });
    };
    const auto* slot = findLocal(args, state.target);
    if (!slot || !support::needsHelp(args, job, slot->entity, true))
    {
        state.start(search(false));
    }
    else if (!support::isComrade(*reg, args->entity, slot->entity))
    {
        if (const auto comrade = search(true);
            comrade != ecs::EntityId::Invalid())
        {
            state.start(comrade);
        }
    }
    slot = findLocal(args, state.target);
    if (!slot)
    {
        state.skip = ecs::EntityId::Invalid();
        area.wait(args);
        SCHED_NEXT(kWaitInterval);
        return TaskFunResult::Continue;
    }
    work(args, job, state, slot->entity, *range);
    const long timeout = args->ptrHandle->taskTimeout;
    if (timeout > 0
        && !state.watchdog.update(
            state.progress, args->ptrHandle->simTime, timeout))
    {
        LG_D("Entity {} could not help {}", args->entityId, state.target);
        state.skip = state.target;
        state.start(ecs::EntityId::Invalid());
        SCHED_NEXT(1);
    }
    return TaskFunResult::Continue;
}

static TaskFunResult supportShip(TaskFunArgs* args,
                                 const Job& job,
                                 const ecs::EntityId& target,
                                 SupportState& state)
{
    auto* reg = args->sector->getRegistry()->getRegistry();
    auto* moveCtrl = reg->try_get<ecs::MoveCtrl>(args->entity);
    const auto* hull = reg->try_get<ecs::Hull>(args->entity);
    const auto* transform = reg->try_get<ecs::Transform>(args->entity);
    SCHED_NEXT(kInterval);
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
    const auto range = support::getRange(args, *hull, job);
    if (!range)
    {
        return finish(TaskFunResult::Failed);
    }
    const auto* anywhere = args->ptrHandle->registryMapping->getEntity(target);
    if (!anywhere)
    {
        return finish(TaskFunResult::Done);
    }
    if (state.target != target)
    {
        state.start(target);
    }
    if (anywhere->sectorId != args->sector->getId())
    {
        const auto info = state.tracker.update(args, target);
        if (!info)
        {
            SCHED_NEXT(1);
            return TaskFunResult::Continue;
        }
        moveCtrl->startFollow(target, info->size + 0.5f * *range);
        const vec2 diff =
            (info->pos.pos.toVec2() - args->sector->getCoords().toVec2())
                * args->ptrHandle->world->getWorldShape().sectorSize
            + info->pos.sectorPos - transform->pos;
        state.progress.value = -glm::length(diff);
        return TaskFunResult::Continue;
    }
    const auto* slot = findLocal(args, target);
    if (!slot || !support::needsHelp(args, job, slot->entity, true))
    {
        return finish(TaskFunResult::Done);
    }
    work(args, job, state, slot->entity, *range);
    return TaskFunResult::Continue;
}

namespace taskdata
{

TaskFunResult SectorRepair::function(TaskFunArgs* args)
{
    return supportSector(args, {.kind = Kind::Repair}, config.area, state);
}

TaskFunResult Repair::function(TaskFunArgs* args)
{
    return supportShip(args, {.kind = Kind::Repair}, config.target, state);
}

TaskProgress Repair::getProgress(TaskFunArgs*) const
{
    return state.progress;
}

TaskFunResult SectorResupply::function(TaskFunArgs* args)
{
    return supportSector(args,
                         {.kind = Kind::Resupply, .supplies = config.supplies},
                         config.area,
                         state);
}

TaskFunResult Resupply::function(TaskFunArgs* args)
{
    return supportShip(args,
                       {.kind = Kind::Resupply, .supplies = config.supplies},
                       config.target,
                       state);
}

TaskProgress Resupply::getProgress(TaskFunArgs*) const
{
    return state.progress;
}

}  // namespace taskdata
}  // namespace ai
