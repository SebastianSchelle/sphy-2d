#include "task-hunt.hpp"
#include <comp-ident.hpp>
#include <comp-phy.hpp>
#include <comp-struct.hpp>
#include <limits>
#include <sector.hpp>

namespace ai
{
namespace taskdata
{

TaskFunResult Hunt::function(TaskFunArgs* args)
{
    auto* moveCtrl =
        args->sector->getRegistry()->getRegistry()->try_get<ecs::MoveCtrl>(
            args->entity);
    SCHED_NEXT(DEFAULT_INTERVAL);
    if (!moveCtrl)
    {
        return TaskFunResult::EcsCompMissing;
    }
    if (!state.attack)
    {
        const auto target = findTarget(args);
        if (target == ecs::EntityId::Invalid())
        {
            moveCtrl->stop();
            return TaskFunResult::Continue;
        }
        state.attack =
            Attack{.config = {.target = target, .tactics = config.tactics}};
    }
    const auto result = state.attack->function(args);
    if (result != TaskFunResult::Continue)
    {
        state.attack.reset();
        // The next target at once, but not if the ship can not attack at all
        SCHED_NEXT(result == TaskFunResult::Done ? 1 : 600);
    }
    return TaskFunResult::Continue;
}

ecs::EntityId Hunt::findTarget(TaskFunArgs* args)
{
    const auto* reg = args->sector->getRegistry()->getRegistry();
    const auto* own = reg->try_get<ecs::FactionId>(args->entity);
    const auto* transform = reg->try_get<ecs::Transform>(args->entity);
    auto best = ecs::EntityId::Invalid();
    if (!own || !transform || own->faction == GenericHandle::Invalid())
    {
        return best;
    }
    float bestDist = std::numeric_limits<float>::max();
    // Wrecks have no faction
    for (const auto [entity, id, faction, hull, tr] :
         reg->view<ecs::EntityId, ecs::FactionId, ecs::Hull, ecs::Transform>()
             .each())
    {
        if (faction.faction == own->faction || hull.hp <= 0.0f
            || faction.faction == GenericHandle::Invalid())
        {
            continue;
        }
        // Different for each pair, so not all ships of a group choose the same
        const uint32_t hash =
            (id.index * 2654435761u) ^ (args->entityId.index * 2246822519u);
        const float factor = 1.0f + 0.5f * float(hash >> 24) / 255.0f;
        const float dist = factor * glm::distance(tr.pos, transform->pos);
        if (dist < bestDist)
        {
            bestDist = dist;
            best = id;
        }
    }
    return best;
}

}  // namespace taskdata
}  // namespace ai
