#include "task-defend.hpp"
#include <comp-ai.hpp>
#include <comp-combat.hpp>
#include <comp-phy.hpp>
#include <comp-struct.hpp>
#include <enemy-search.hpp>
#include <reaction.hpp>
#include <sector.hpp>
#include <task-basic.hpp>
#include <turret-orders.hpp>
#include <world.hpp>

namespace ai
{
namespace taskdata
{

TaskFunResult Defend::function(TaskFunArgs* args)
{
    constexpr float kMaxPursuit = 1.5f;      // part of the radius
    constexpr uint32_t kReturnFrames = 600;  // until the next reaction
    auto* reg = args->sector->getRegistry()->getRegistry();
    const auto* combat = reg->try_get<ecs::Combat>(args->entity);
    const auto* transform = reg->try_get<ecs::Transform>(args->entity);
    auto* moveCtrl = reg->try_get<ecs::MoveCtrl>(args->entity);
    if (!combat || !transform || !moveCtrl)
    {
        return TaskFunResult::EcsCompMissing;
    }
    const vec2 way =
        (args->sector->getCoords().toVec2() - config.start.pos.toVec2())
            * args->ptrHandle->world->getWorldShape().sectorSize
        + transform->pos - config.start.sectorPos;
    const bool tooFar = glm::length(way) > kMaxPursuit * combat->radius;
    if (tooFar)
    {
        // Else it would turn around at once
        reg->get<ecs::Ai>(args->entity).nextReaction =
            args->ptrHandle->frameCnt + kReturnFrames;
    }
    if (tooFar || combat->reaction != ecs::EnemyReaction::Attack)
    {
        moveCtrl->stop();
        SCHED_NEXT(1);
        return TaskFunResult::Done;
    }
    if (!state.attack)
    {
        state.attack = Attack{.config = {.target = config.target}};
    }
    return state.attack->function(args);
}

TaskFunResult Flee::function(TaskFunArgs* args)
{
    constexpr float kSafeDist = 1.5f;     // part of the radius
    constexpr float kWayPoint = 1000.0f;  // [m]
    auto* reg = args->sector->getRegistry()->getRegistry();
    const auto* combat = reg->try_get<ecs::Combat>(args->entity);
    const auto* transform = reg->try_get<ecs::Transform>(args->entity);
    const auto* hull = reg->try_get<ecs::Hull>(args->entity);
    auto* moveCtrl = reg->try_get<ecs::MoveCtrl>(args->entity);
    SCHED_NEXT(DEFAULT_INTERVAL);
    if (!combat || !transform || !hull || !moveCtrl)
    {
        return TaskFunResult::EcsCompMissing;
    }
    const auto findNearest = [&](float radius)
    {
        return findEnemy(args,
                         SearchArea{.center = transform->pos, .radius = radius},
                         ecs::TargetPriority::Nearest);
    };
    const bool needed =
        combat->reaction == ecs::EnemyReaction::Flee || mustRetreat(args);
    state.enemy = needed ? findNearest(kSafeDist * combat->radius)
                         : ecs::EntityId::Invalid();
    const auto* slot = args->ptrHandle->registryMapping->getEntity(state.enemy);
    const auto* enemy =
        slot ? reg->try_get<ecs::Transform>(slot->entity) : nullptr;
    if (!enemy)
    {
        moveCtrl->stop();
        SCHED_NEXT(1);
        return TaskFunResult::Done;
    }
    // The turrets still defend the ship
    const auto range = getTurretRange(args, *hull, TurretUse::Weapon);
    if (range && glm::distance(enemy->pos, transform->pos) < range->max)
    {
        orderTurretsAttack(
            args, *hull, state.enemy, 3 * DEFAULT_INTERVAL, TurretUse::Weapon);
    }
    const vec2 diff = transform->pos - enemy->pos;
    const float dist = glm::length(diff);
    const vec2 dir = dist > 1e-3f ? diff / dist : vec2(0.0f, 1.0f);
    // Positions outside of the world are moved to its border
    const auto toCoords = [&](float way)
    {
        return args->ptrHandle->world->translateOOBCoords(
            {.pos = args->sector->getCoords(),
             .sectorPos = transform->pos + way * dir});
    };
    applyMoveToTarget(moveCtrl,
                      {.spPos = toCoords(kWayPoint),
                       .allowedPosError = 60.0f,
                       .allowedRotError = 2.0f * M_PIf,
                       .arrive = ArriveMode::Flyby,
                       .hasNext = true,
                       .nextPos = toCoords(2.0f * kWayPoint),
                       .nextStop = false});
    return TaskFunResult::Continue;
}

}  // namespace taskdata
}  // namespace ai
