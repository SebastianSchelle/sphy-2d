#include "task-attack.hpp"
#include <comp-ai.hpp>
#include <comp-phy.hpp>
#include <comp-struct.hpp>
#include <mod-manager.hpp>
#include <sector.hpp>
#include <task-basic.hpp>
#include <task-system.hpp>
#include <world.hpp>

namespace ai
{
namespace taskdata
{

TaskFunResult Attack::function(TaskFunArgs* args)
{
    auto* reg = args->sector->getRegistry()->getRegistry();
    auto* moveCtrl = reg->try_get<ecs::MoveCtrl>(args->entity);
    const auto* hull = reg->try_get<ecs::Hull>(args->entity);
    SCHED_NEXT(DEFAULT_INTERVAL);
    if (!moveCtrl || !hull
        || !reg->all_of<ecs::Transform, ecs::PhysicsBody>(args->entity))
    {
        return TaskFunResult::EcsCompMissing;
    }
    const auto finish = [&](TaskFunResult result)
    {
        moveCtrl->stop();
        SCHED_NEXT(1);
        return result;
    };
    if (config.target == args->entityId)
    {
        return finish(TaskFunResult::Failed);
    }
    const auto target = state.tracker.update(args, config.target);
    if (!target)
    {
        SCHED_NEXT(1);
        return TaskFunResult::Continue;
    }
    if (!target->alive)
    {
        return finish(TaskFunResult::Done);
    }
    const float range = commandTurrets(args, *hull);
    if (range <= 0.0f)
    {
        LG_D("Entity {} can not attack, it has no turrets", args->entityId);
        return finish(TaskFunResult::Failed);
    }
    switch (config.tactics)
    {
        case AttackTactics::HitAndRun:
            flyHitAndRun(args, *target, range);
            return TaskFunResult::Continue;
        case AttackTactics::StrafeAndShoot:
        case AttackTactics::Broadside:
            break;
    }
    LG_W("Attack tactics {} is not implemented", int(config.tactics));
    return finish(TaskFunResult::Failed);
}

float Attack::commandTurrets(TaskFunArgs* args, const ecs::Hull& hull) const
{
    // Renewed by each run, so the turrets stop if this task is removed
    constexpr uint32_t kOrderFrames = 3 * DEFAULT_INTERVAL;
    auto* reg = args->sector->getRegistry()->getRegistry();
    const Turret::ConfigAttack order{.target = config.target,
                                     .endFrame = args->ptrHandle->frameCnt
                                                 + kOrderFrames};
    float range = 0.0f;
    for (const auto& module : hull.modules)
    {
        const auto* slot =
            args->ptrHandle->registryMapping->getEntity(module.entityId);
        if (module.slotType != gobj::ModuleType::Turret || !slot
            || slot->sectorId != args->sector->getId())
        {
            continue;
        }
        const auto* comp = reg->try_get<ecs::Module>(slot->entity);
        const auto* item =
            comp ? args->ptrHandle->modManager->getModuleLib().getItem(
                       gobj::ModuleHandle(comp->moduleHandle))
                 : nullptr;
        const auto* data =
            item ? std::get_if<gobj::mdata::Turret>(&item->data) : nullptr;
        auto* ai = reg->try_get<ecs::Ai>(slot->entity);
        auto* stack = ai ? args->sector->getTaskSystem().getTaskStack(
                               TaskStackHandle(ai->stackHandle))
                         : nullptr;
        if (!data || !stack)
        {
            continue;
        }
        range = std::max(range, data->range);
        auto* task = stack->getCurrentTask();
        auto* current = task ? std::get_if<Turret>(task) : nullptr;
        if (current && current->config.mode == Turret::Mode::Attack)
        {
            current->config.configData = order;
            continue;
        }
        stack->addTaskFirst(Turret{
            .config = {.mode = Turret::Mode::Attack, .configData = order}});
        ai->nextRunFrame = args->ptrHandle->frameCnt;
    }
    return range;
}

void Attack::flyHitAndRun(TaskFunArgs* args,
                          const TargetInfo& target,
                          float range)
{
    auto* reg = args->sector->getRegistry()->getRegistry();
    auto& moveCtrl = reg->get<ecs::MoveCtrl>(args->entity);
    const vec2 pos = reg->get<ecs::Transform>(args->entity).pos;
    auto* world = args->ptrHandle->world;
    const auto sectorPos = args->sector->getCoords();

    if (moveCtrl.moveMode == ecs::MoveCtrl::MoveMode::MoveTo
        && moveCtrl.nodePassed)
    {
        state.hitAndRun.setNodeReached();
    }
    const auto course = state.hitAndRun.update(
        {.toTarget = (target.pos.pos.toVec2() - sectorPos.toVec2())
                         * world->getWorldShape().sectorSize
                     + target.pos.sectorPos - pos,
         .targetVel = target.vel,
         .vel = reg->get<ecs::PhysicsBody>(args->entity).vel,
         .size = target.size
                 + TargetTracker::readSize(
                     args->sector, args->entity, args->ptrHandle),
         .range = range,
         .time = args->ptrHandle->simTime});
    // Nodes outside of the world are moved to its border
    const auto toCoords = [&](const vec2& relative)
    {
        return world->translateOOBCoords(
            {.pos = sectorPos, .sectorPos = pos + relative});
    };
    if (applyMoveToTarget(&moveCtrl,
                          {.spPos = toCoords(course.node),
                           .allowedPosError = course.posError,
                           .allowedRotError = 2.0f * M_PIf,
                           .arrive = ArriveMode::Flyby,
                           .hasNext = true,
                           .nextPos = toCoords(course.next),
                           .nextStop = false}))
    {
        state.hitAndRun.setNodeReached();
        SCHED_NEXT(1);
    }
}

}  // namespace taskdata
}  // namespace ai
