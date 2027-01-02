#include "task-attack.hpp"
#include <comp-phy.hpp>
#include <comp-struct.hpp>
#include <reaction.hpp>
#include <sector.hpp>
#include <task-basic.hpp>
#include <turret-orders.hpp>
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
    if (config.target == args->entityId || mustRetreat(args))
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
    const float range =
        orderTurretsAttack(args, *hull, config.target, 3 * DEFAULT_INTERVAL);
    if (range <= 0.0f)
    {
        LG_D("Entity {} can not attack, it has no turrets", args->entityId);
        return finish(TaskFunResult::Failed);
    }
    const auto* combat = reg->try_get<ecs::Combat>(args->entity);
    const auto settings = combat ? *combat : ecs::Combat{};
    if (settings.tactics == ecs::AttackTactics::HitAndRun)
    {
        flyHitAndRun(args, *target, range);
    }
    else
    {
        flyStance(args, *target, settings);
    }
    return TaskFunResult::Continue;
}

vec2 Attack::calcToTarget(TaskFunArgs* args, const TargetInfo& target)
{
    return (target.pos.pos.toVec2() - args->sector->getCoords().toVec2())
               * args->ptrHandle->world->getWorldShape().sectorSize
           + target.pos.sectorPos
           - args->sector->getRegistry()
                 ->getRegistry()
                 ->get<ecs::Transform>(args->entity)
                 .pos;
}

void Attack::flyStance(TaskFunArgs* args,
                       const TargetInfo& target,
                       const ecs::Combat& combat)
{
    auto* reg = args->sector->getRegistry()->getRegistry();
    const auto& hull = reg->get<ecs::Hull>(args->entity);
    const auto* thrust = reg->try_get<ecs::PhyThrust>(args->entity);
    const auto range = getTurretRange(args, hull, TurretUse::Attack);
    if (!thrust || !range)
    {
        return;
    }
    const auto course = state.stance.update(
        combat.tactics,
        {.toTarget = calcToTarget(args, target),
         .rot = reg->get<ecs::Transform>(args->entity).rot,
         .size = target.size
                 + TargetTracker::readSize(
                     args->sector, args->entity, args->ptrHandle),
         .range = range->min,
         .maxAcc = vec2(thrust->thrustManeuverMax, thrust->thrustMainMax)
                   / reg->get<ecs::PhysicsBody>(args->entity).mass,
         .time = args->ptrHandle->simTime,
         .distance = combat.distance},
        getTurretArcs(args, hull),
        args->entityId.index);
    reg->get<ecs::MoveCtrl>(args->entity)
        .startFollow(config.target, course.dist, std::nullopt, course.stance);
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
        {.toTarget = calcToTarget(args, target),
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
