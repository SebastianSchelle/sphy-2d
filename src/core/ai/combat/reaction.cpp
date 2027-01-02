#include "reaction.hpp"
#include <comp-combat.hpp>
#include <comp-phy.hpp>
#include <comp-struct.hpp>
#include <enemy-search.hpp>
#include <mod-manager.hpp>
#include <sector.hpp>
#include <task-system.hpp>
#include <turret-orders.hpp>

namespace ai
{

using ecs::EnemyReaction;

/** Has been ordered to fight, or has its own rules for it */
static bool isCombatTask(const taskdata::TaskData& task)
{
    return std::holds_alternative<taskdata::Attack>(task)
           || std::holds_alternative<taskdata::Hunt>(task)
           || std::holds_alternative<taskdata::Escort>(task)
           || std::holds_alternative<taskdata::Defend>(task);
}

bool mustRetreat(TaskFunArgs* args)
{
    const auto* reg = args->sector->getRegistry()->getRegistry();
    const auto* combat = reg->try_get<ecs::Combat>(args->entity);
    const auto* hull = reg->try_get<ecs::Hull>(args->entity);
    if (!combat || !hull || combat->retreatHull == 0)
    {
        return false;
    }
    const auto* data = args->ptrHandle->modManager->getHullLib().getItem(
        gobj::HullHandle(hull->hullHandle));
    return data
           && hull->hp < 0.01f * float(combat->retreatHull) * data->hullpoints;
}

void react(TaskFunArgs* args, ecs::Ai& ai, TaskStack& stack)
{
    constexpr uint32_t kInterval = 30;
    const uint32_t frame = args->ptrHandle->frameCnt;
    if (frame < ai.nextReaction)
    {
        return;
    }
    // Not all ships in the same tick
    ai.nextReaction =
        frame + kInterval
        + (ai.nextReaction == 0 ? args->entityId.index % kInterval : 0);
    const auto* reg = args->sector->getRegistry()->getRegistry();
    const auto* combat = reg->try_get<ecs::Combat>(args->entity);
    const auto* hull = reg->try_get<ecs::Hull>(args->entity);
    const auto* transform = reg->try_get<ecs::Transform>(args->entity);
    if (!combat || !hull || !transform
        || (combat->reaction == EnemyReaction::Ignore
            && combat->retreatHull == 0))
    {
        return;
    }
    const auto* started = stack.getCurrentTask();
    const auto& current = started ? *started : stack.getDefaultTask();
    if (std::holds_alternative<taskdata::Flee>(current))
    {
        return;
    }
    const bool fights = isCombatTask(current);
    const SearchArea area{.center = transform->pos, .radius = combat->radius};
    if (mustRetreat(args)
        || (combat->reaction == EnemyReaction::Flee && !fights))
    {
        if (findEnemy(args, area, ecs::TargetPriority::Nearest)
            != ecs::EntityId::Invalid())
        {
            stack.addTaskFirst(taskdata::Flee{});
            ai.nextRunFrame = frame;
        }
        return;
    }
    const bool attack = combat->reaction == EnemyReaction::Attack;
    if (fights || (!attack && combat->reaction != EnemyReaction::Shoot))
    {
        return;
    }
    const auto range = getTurretRange(args, *hull, TurretUse::Weapon);
    if (!range || range->max <= 0.0f)
    {
        return;
    }
    if (!attack)
    {
        const auto target = findEnemy(
            args, SearchArea{.center = transform->pos, .radius = range->max});
        if (target != ecs::EntityId::Invalid())
        {
            orderTurretsAttack(
                args, *hull, target, 3 * kInterval, TurretUse::Weapon);
        }
        return;
    }
    const auto target = findEnemy(args, area);
    if (target == ecs::EntityId::Invalid())
    {
        return;
    }
    const def::SectorCoords pos{.pos = args->sector->getCoords(),
                                .sectorPos = transform->pos};
    if (!started && std::holds_alternative<taskdata::Idle>(current))
    {
        // Nothing else would bring it back to its place
        stack.addTaskFirst(taskdata::Goto{
            .config = {.target = {.pos = pos, .allowedPosError = 50.0f}}});
    }
    stack.addTaskFirst(
        taskdata::Defend{.config = {.target = target, .start = pos}});
    ai.nextRunFrame = frame;
}

}  // namespace ai
