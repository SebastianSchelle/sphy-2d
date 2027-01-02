#include "enemy-search.hpp"
#include <comp-combat.hpp>
#include <comp-phy.hpp>
#include <comp-struct.hpp>
#include <sector.hpp>

namespace ai
{

ecs::EntityId findEnemy(TaskFunArgs* args,
                        const std::optional<SearchArea>& area,
                        std::optional<ecs::TargetPriority> priority)
{
    const auto* reg = args->sector->getRegistry()->getRegistry();
    const auto* own = reg->try_get<ecs::FactionId>(args->entity);
    const auto* transform = reg->try_get<ecs::Transform>(args->entity);
    if (!own || !transform || own->faction == GenericHandle::Invalid())
    {
        return ecs::EntityId::Invalid();
    }
    auto& targets = args->sector->getTaskSystem().getTargets();
    if (!targets.isCurrent(args->ptrHandle->frameCnt))
    {
        targets.rebuild(
            args->ptrHandle->frameCnt,
            [reg](vector<TargetList::Target>& list)
            {
                // Wrecks have no faction
                for (const auto [entity, id, faction, hull, tr] :
                     reg->view<ecs::EntityId,
                               ecs::FactionId,
                               ecs::Hull,
                               ecs::Transform>()
                         .each())
                {
                    if (hull.hp > 0.0f
                        && faction.faction != GenericHandle::Invalid())
                    {
                        list.push_back({.pos = tr.pos,
                                        .id = id,
                                        .faction = faction.faction,
                                        .strength = hull.hp + hull.shield});
                    }
                }
            });
    }
    if (!priority)
    {
        const auto* combat = reg->try_get<ecs::Combat>(args->entity);
        priority = combat ? combat->priority : ecs::Combat{}.priority;
    }
    const auto factor = [args](const ecs::EntityId& id)
    { return calcSpreadFactor(args->entityId, id.index); };
    const auto* target =
        *priority == ecs::TargetPriority::Nearest
            ? targets.findClosest(transform->pos, own->faction, area, factor)
            : targets.findBest(
                  own->faction,
                  area,
                  [&](const TargetList::Target& t)
                  {
                      return *priority == ecs::TargetPriority::Weakest
                                 ? factor(t.id) * t.strength
                                 : -t.strength / factor(t.id);
                  });
    return target ? target->id : ecs::EntityId::Invalid();
}

}  // namespace ai
